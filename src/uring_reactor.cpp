#include "uring_reactor.h"
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <cstring>
#include <iostream>

UringReactor::UringReactor(const std::string& ip, int port,
                           const std::string& root_dir,
                           ProcessFn process_fn,
                           int reactor_id)
    : ip_(ip), port_(port), root_dir_(root_dir),
      process_fn_(std::move(process_fn)), reactor_id_(reactor_id)
{
    listen_fd_ = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
    if (listen_fd_ < 0)
        throw std::runtime_error("socket failed");

    int opt = 1;
    setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEPORT, &opt, sizeof(opt));

    struct sockaddr_in addr{};
    addr.sin_family      = AF_INET;
    addr.sin_port        = htons(port_);
    addr.sin_addr.s_addr = inet_addr(ip_.c_str());

    if (bind(listen_fd_, (struct sockaddr*)&addr, sizeof(addr)) < 0)
        throw std::runtime_error("bind failed: " + std::string(strerror(errno)));
    if (listen(listen_fd_, SOMAXCONN) < 0)
        throw std::runtime_error("listen failed");

    if (io_uring_queue_init(512, &ring_, 0) < 0)
        throw std::runtime_error("io_uring_queue_init failed");
}

UringReactor::~UringReactor() {
    if (listen_fd_ >= 0) close(listen_fd_);
    io_uring_queue_exit(&ring_);
}

// ============ SQE 提交 ============

void UringReactor::submit_accept() {
    struct io_uring_sqe* sqe = io_uring_get_sqe(&ring_);
    if (!sqe) return;

    static thread_local struct sockaddr_in acc_addr;
    static thread_local socklen_t acc_len = sizeof(acc_addr);

    io_uring_prep_accept(sqe, listen_fd_,
                         (struct sockaddr*)&acc_addr, &acc_len, 0);
    io_uring_sqe_set_data64(sqe, UDATA_ACCEPT);
    ++pending_sqes_;
}

void UringReactor::submit_recv(Conn& c) {
    struct io_uring_sqe* sqe = io_uring_get_sqe(&ring_);
    if (!sqe) return;

    io_uring_prep_recv(sqe, c.fd, c.recv_buf, sizeof(c.recv_buf), 0);
    io_uring_sqe_set_data64(sqe, static_cast<uint64_t>(c.fd));
    c.state = Conn::RECV_WAIT;
    ++pending_sqes_;
}

void UringReactor::submit_send(Conn& c) {
    struct io_uring_sqe* sqe = io_uring_get_sqe(&ring_);
    if (!sqe) return;

    size_t remain = c.send_len - c.send_done;
    io_uring_prep_send(sqe, c.fd, c.send_buf + c.send_done, remain, 0);
    io_uring_sqe_set_data64(sqe, static_cast<uint64_t>(c.fd));
    c.state = Conn::SEND_WAIT;
    ++pending_sqes_;
}

void UringReactor::submit_openat(Conn& c) {
    struct io_uring_sqe* sqe = io_uring_get_sqe(&ring_);
    if (!sqe) return;

    io_uring_prep_openat(sqe, AT_FDCWD, c.file_path, O_RDONLY, 0);
    io_uring_sqe_set_data64(sqe, static_cast<uint64_t>(c.fd));
    c.state = Conn::FILE_OPEN_WAIT;
    ++pending_sqes_;
}

void UringReactor::submit_read(Conn& c) {
    struct io_uring_sqe* sqe = io_uring_get_sqe(&ring_);
    if (!sqe) return;

    io_uring_prep_read(sqe, c.file_fd, c.file_buf, sizeof(c.file_buf), 0);
    io_uring_sqe_set_data64(sqe, static_cast<uint64_t>(c.fd));
    c.state = Conn::FILE_READ_WAIT;
    ++pending_sqes_;
}

void UringReactor::submit_close(Conn& c) {
    struct io_uring_sqe* sqe = io_uring_get_sqe(&ring_);
    if (!sqe) return;

    if (c.file_fd >= 0) {
        ::close(c.file_fd);
        c.file_fd = -1;
    }

    io_uring_prep_close(sqe, c.fd);
    io_uring_sqe_set_data64(sqe, static_cast<uint64_t>(c.fd));
    c.state = Conn::CLOSE_WAIT;
    ++pending_sqes_;
}

// ============ 事件处理 ============

void UringReactor::handle_accept(int client_fd) {
    int opt = 1;
    setsockopt(client_fd, IPPROTO_TCP, TCP_NODELAY, &opt, sizeof(opt));

    auto conn = std::make_unique<Conn>();
    conn->fd    = client_fd;
    conn->state = Conn::ACCEPT_WAIT;

    submit_recv(*conn);
    conns_[client_fd] = std::move(conn);
}

void UringReactor::handle_recv(Conn& c, int nread) {
    if (nread <= 0) {
        submit_close(c);
        return;
    }

    bool done = c.parser.parse(c.recv_buf, nread, c.request);

    if (c.parser.state() == HttpParser::ERROR) {
        build_response(c, 400, "text/html", 0);
        const char* body = "<h1>400 Bad Request</h1>";
        int body_len = strlen(body);
        c.send_len = snprintf(c.send_buf, sizeof(c.send_buf),
            "HTTP/1.1 400 Bad Request\r\n"
            "Content-Type: text/html\r\n"
            "Content-Length: %d\r\n"
            "Connection: close\r\n\r\n%s",
            body_len, body);
        c.send_done = 0;
        c.keep_alive = false;
        submit_send(c);
        return;
    }

    if (!done) {
        submit_recv(c);
        return;
    }

    // 解析完成
    c.keep_alive = c.request.headers.count("connection")
        ? (c.request.headers["connection"] == "keep-alive")
        : (c.request.version == "HTTP/1.1");

    // === GET/HEAD 请求 → 异步文件服务 ===
    if (c.request.method == "GET" || c.request.method == "HEAD") {
        // 构建文件路径
        std::string path = root_dir_ + c.request.path;
        if (!path.empty() && path.back() == '/')
            path.pop_back();

        // 先 stat 检查（同步，但文件在 page cache 里极快）
        struct stat st;
        if (stat(path.c_str(), &st) < 0 || !S_ISREG(st.st_mode)) {
            const char* body = "<h1>404 Not Found</h1>";
            int body_len = strlen(body);
            c.send_len = snprintf(c.send_buf, sizeof(c.send_buf),
                "HTTP/1.1 404 Not Found\r\n"
                "Content-Type: text/html; charset=utf-8\r\n"
                "Content-Length: %d\r\n"
                "Connection: %s\r\n\r\n%s",
                body_len, body,
                c.keep_alive ? "keep-alive" : "close");
            c.send_done = 0;
            submit_send(c);
            return;
        }

        // 记录路径 + MIME，发起异步 openat
        strncpy(c.file_path, path.c_str(), sizeof(c.file_path) - 1);
        c.file_path[sizeof(c.file_path) - 1] = '\0';
        c.file_mime = HttpResponse::get_mime(path);
        c.file_size = st.st_size;
        c.file_read = 0;

        submit_openat(c);
        return;
    }

    // === 非 GET/HEAD 请求 → process_fn 回调 ===
    c.state = Conn::PROCESS;
    process_fn_(c, root_dir_);
    c.send_done = 0;
    submit_send(c);
}

void UringReactor::handle_openat(Conn& c, int fd) {
    if (fd < 0) {
        // 打开失败 → 404
        const char* body = "<h1>404 Not Found</h1>";
        int body_len = strlen(body);
        c.send_len = snprintf(c.send_buf, sizeof(c.send_buf),
            "HTTP/1.1 404 Not Found\r\n"
            "Content-Type: text/html; charset=utf-8\r\n"
            "Content-Length: %d\r\n"
            "Connection: %s\r\n\r\n%s",
            body_len, body,
            c.keep_alive ? "keep-alive" : "close");
        c.send_done = 0;
        submit_send(c);
        return;
    }

    c.file_fd = fd;
    submit_read(c);
}

void UringReactor::handle_read(Conn& c, int nread) {
    if (nread < 0) {
        ::close(c.file_fd);
        c.file_fd = -1;
        // 读失败 → 500
        const char* body = "<h1>500 Internal Error</h1>";
        int body_len = strlen(body);
        c.send_len = snprintf(c.send_buf, sizeof(c.send_buf),
            "HTTP/1.1 500 Internal Error\r\n"
            "Content-Length: %d\r\n"
            "Connection: close\r\n\r\n%s",
            body_len, body);
        c.send_done = 0;
        c.keep_alive = false;
        submit_send(c);
        return;
    }

    c.file_read = nread;
    ::close(c.file_fd);
    c.file_fd = -1;

    // === HEAD 请求：只发头，不发 body ===
    int body_len = (c.request.method == "HEAD") ? 0 : c.file_read;

    // 构建 HTTP 响应：头 + 文件内容
    int header_len = snprintf(c.send_buf, sizeof(c.send_buf),
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: %s\r\n"
        "Content-Length: %d\r\n"
        "Connection: %s\r\n"
        "\r\n",
        c.file_mime.c_str(), body_len,
        c.keep_alive ? "keep-alive" : "close");

    // 追加文件内容（非 HEAD 请求）
    if (c.request.method != "HEAD" && header_len + c.file_read < (int)sizeof(c.send_buf)) {
        memcpy(c.send_buf + header_len, c.file_buf, c.file_read);
        c.send_len = header_len + c.file_read;
    } else {
        c.send_len = header_len;
    }

    c.send_done = 0;
    submit_send(c);
}

void UringReactor::handle_send(Conn& c, int nsent) {
    if (nsent < 0) {
        submit_close(c);
        return;
    }

    c.send_done += nsent;

    if (c.send_done >= c.send_len) {
        if (c.keep_alive) {
            c.parser.reset();
            c.request.clear();
            c.send_len = 0;
            c.send_done = 0;
            memset(c.file_path, 0, sizeof(c.file_path));
            submit_recv(c);
        } else {
            submit_close(c);
        }
    } else {
        submit_send(c);
    }
}

void UringReactor::build_response(Conn&, int, const char*, int) {
    // 占位
}

// ============ CQE 分发 ============

void UringReactor::process_cqe(struct io_uring_cqe* cqe) {
    uint64_t ud = io_uring_cqe_get_data64(cqe);
    int res = cqe->res;

    if (ud == UDATA_ACCEPT) {
        if (res >= 0) handle_accept(res);
        submit_accept();
        return;
    }

    int fd = static_cast<int>(ud);
    auto it = conns_.find(fd);
    if (it == conns_.end()) return;

    Conn& c = *it->second;

    switch (c.state) {
    case Conn::RECV_WAIT:       handle_recv(c, res);   break;
    case Conn::SEND_WAIT:       handle_send(c, res);   break;
    case Conn::FILE_OPEN_WAIT:  handle_openat(c, res); break;
    case Conn::FILE_READ_WAIT:  handle_read(c, res);   break;
    case Conn::CLOSE_WAIT:
        conns_.erase(fd);
        break;
    default: break;
    }
}

// ============ 主循环 ============

void UringReactor::run() {
    running_ = true;

    std::cerr << "[uring-r" << reactor_id_ << "] async I/O started" << std::endl;

    submit_accept();
    io_uring_submit(&ring_);
    pending_sqes_ = 0;

    while (running_) {
        struct io_uring_cqe* cqe = nullptr;

        int ret = io_uring_wait_cqe(&ring_, &cqe);
        if (ret < 0) {
            if (ret == -EINTR) continue;
            break;
        }

        // 批量收割 CQE
        unsigned head;
        unsigned count = 0;
        io_uring_for_each_cqe(&ring_, head, cqe) {
            process_cqe(cqe);
            ++count;
        }
        io_uring_cq_advance(&ring_, count);

        // 批量提交 SQE
        if (pending_sqes_ > 0) {
            io_uring_submit(&ring_);
            pending_sqes_ = 0;
        }
    }

    std::cerr << "[uring-r" << reactor_id_ << "] stopped" << std::endl;
}

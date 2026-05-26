#include "server.h"
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <unistd.h>
#include <cstring>
#include <iostream>

Server::Server(const std::string& ip, int port,
               const std::string& root_dir, int thread_num)
    : ip_(ip), port_(port), root_dir_(root_dir), pool_(thread_num)
{
    init_listen_socket();
}

Server::~Server() {
    if (listen_fd_ >= 0) close(listen_fd_);
}

void Server::init_listen_socket() {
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
        throw std::runtime_error("bind failed");
    if (listen(listen_fd_, SOMAXCONN) < 0)
        throw std::runtime_error("listen failed");

    epoller_.add_fd(listen_fd_, EPOLLIN, false);

    std::cout << "[mini-httpd] listening on " << ip_ << ":" << port_
              << " root=" << root_dir_
              << " threads=" << pool_.worker_count() << std::endl;
}

void Server::handle_accept() {
    while (true) {
        struct sockaddr_in client_addr;
        socklen_t len = sizeof(client_addr);
        int client_fd = accept4(listen_fd_,
                                (struct sockaddr*)&client_addr, &len,
                                SOCK_NONBLOCK | SOCK_CLOEXEC);

        if (client_fd < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) break;
            break;
        }

        int opt = 1;
        setsockopt(client_fd, IPPROTO_TCP, TCP_NODELAY, &opt, sizeof(opt));

        connections_.emplace(client_fd,
            std::make_unique<HttpConnection>(client_fd, root_dir_));

        epoller_.add_fd(client_fd, EPOLLIN, true);

        timer_.add_timer(client_fd, 60000, [this, client_fd] {
            close_connection(client_fd);
        });
    }
}

void Server::handle_read(int fd) {
    auto it = connections_.find(fd);
    if (it == connections_.end()) return;

    auto& conn = it->second;
    bool need_process = conn->handle_read();

    if (conn->should_close()) {
        close_connection(fd);
        return;
    }

    if (need_process) {
        pool_.submit([this, fd] {
            auto it = connections_.find(fd);
            if (it != connections_.end()) {
                it->second->process();
                notify_ready(fd);
            }
        });
    } else {
        epoller_.mod_fd(fd, EPOLLIN, true);
    }
}

void Server::handle_write(int fd) {
    auto it = connections_.find(fd);
    if (it == connections_.end()) return;

    auto& conn = it->second;
    bool done = conn->handle_write();

    if (conn->should_close()) {
        close_connection(fd);
    } else if (done) {
        epoller_.mod_fd(fd, EPOLLIN, true);
        timer_.refresh(fd, 60000);
    } else {
        epoller_.mod_fd(fd, EPOLLOUT, true);
    }
}

void Server::close_connection(int fd) {
    epoller_.remove_fd(fd);
    timer_.remove_timer(fd);
    connections_.erase(fd);
}

void Server::notify_ready(int fd) {
    auto it = connections_.find(fd);
    if (it != connections_.end() && it->second->want_write()) {
        epoller_.mod_fd(fd, EPOLLOUT, true);
    }
}

void Server::start() {
    running_ = true;

    while (running_) {
        int timeout = timer_.next_timeout_ms();
        int n = epoller_.wait(timeout);

        if (n < 0) {
            if (errno == EINTR) continue;
            std::cerr << "[mini-httpd] epoll_wait error: " << strerror(errno) << std::endl;
            break;
        }

        for (int i = 0; i < n; ++i) {
            int fd = epoller_.get_fd(i);

            if (fd == listen_fd_) {
                handle_accept();
            } else {
                if (epoller_.is_error(i) || epoller_.is_eof(i)) {
                    close_connection(fd);
                    continue;
                }
                if (epoller_.is_readable(i)) {
                    handle_read(fd);
                }
                if (epoller_.is_writable(i)) {
                    handle_write(fd);
                }
            }
        }

        timer_.tick();
    }

    std::cout << "[mini-httpd] event loop exited" << std::endl;
}

void Server::shutdown() {
    running_ = false;
}

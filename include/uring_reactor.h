#pragma once

#include "http_parser.h"
#include "http_response.h"
#include <liburing.h>
#include <string>
#include <unordered_map>
#include <vector>
#include <thread>
#include <atomic>
#include <functional>

/**
 * UringReactor — 纯 io_uring 驱动的 Reactor（全链路异步）
 *
 * 异步文件服务链路：
 *   RECV → parse → OPENAT → READ → build response → SEND
 *
 * vs epoll 关键区别：
 *   epoll:  wait(就绪) → syscall(read) → syscall(write) → wait...
 *   uring:  submit(批量SQE) → wait(批量CQE) → 处理 → submit...
 */
class UringReactor {
public:
    struct Conn {
        int fd = -1;
        enum State {
            ACCEPT_WAIT, RECV_WAIT, PROCESS,
            FILE_OPEN_WAIT, FILE_READ_WAIT,
            SEND_WAIT, CLOSE_WAIT
        };
        State state = ACCEPT_WAIT;

        // 网络 I/O 缓冲区
        char recv_buf[8192];
        int  recv_len = 0;

        char send_buf[32768];
        int  send_len  = 0;
        int  send_done = 0;

        // HTTP 解析
        HttpParser parser;
        HttpRequest request;
        bool keep_alive = false;

        // 异步文件读取
        char file_path[512];
        int  file_fd   = -1;
        char file_buf[65536];   // 文件内容缓冲区
        int  file_size  = 0;
        int  file_read  = 0;    // 已读字节
        std::string file_mime;
    };

    using ProcessFn = std::function<void(Conn&, const std::string& root_dir)>;

    UringReactor(const std::string& ip, int port,
                 const std::string& root_dir,
                 ProcessFn process_fn,
                 int reactor_id = 0);
    ~UringReactor();

    UringReactor(const UringReactor&) = delete;
    UringReactor& operator=(const UringReactor&) = delete;

    void run();
    void stop() { running_ = false; }

private:
    // SQE 提交
    void submit_accept();
    void submit_recv(Conn& c);
    void submit_send(Conn& c);
    void submit_openat(Conn& c);
    void submit_read(Conn& c);
    void submit_close(Conn& c);

    // 事件处理
    void process_cqe(struct io_uring_cqe* cqe);
    void handle_accept(int client_fd);
    void handle_recv(Conn& c, int nread);
    void handle_openat(Conn& c, int fd);
    void handle_read(Conn& c, int nread);
    void handle_send(Conn& c, int nsent);

    // 构建 HTTP 响应头
    void build_response(Conn& c, int status, const char* mime, int body_len);

    std::string ip_;
    int         port_;
    std::string root_dir_;
    ProcessFn   process_fn_;
    int         reactor_id_;
    std::atomic<bool> running_{false};

    int listen_fd_ = -1;
    struct io_uring ring_;

    std::unordered_map<int, std::unique_ptr<Conn>> conns_;

    int pending_sqes_ = 0;
    static constexpr int BATCH_SIZE = 32;
    static constexpr uint64_t UDATA_ACCEPT = ~0ULL;
};

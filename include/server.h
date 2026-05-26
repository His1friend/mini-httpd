#pragma once

#include "epoller.h"
#include "thread_pool.h"
#include "timer.h"
#include "http_connection.h"
#include <string>
#include <memory>
#include <unordered_map>

/**
 * Server — 主服务器（Reactor 模式）
 *
 * 架构设计：
 *   ┌────────────────────────────────────────┐
 *   │  Main Thread (Reactor)                 │
 *   │  ┌──────────┐  ┌──────────┐           │
 *   │  │ listener │  │ epoll    │           │
 *   │  │ (accept) │──│ (I/O)    │           │
 *   │  └──────────┘  └──────────┘           │
 *   │       │              │                 │
 *   │       │         ┌────┴────┐           │
 *   │       │         │ Timer   │           │
 *   │       │         │ (超时)   │           │
 *   │       │         └─────────┘           │
 *   │       │                               │
 *   │       └────────> ThreadPool           │
 *   │         (submit)  │    │    │         │
 *   │                   Worker threads      │
 *   │                   (HTTP处理+文件I/O)   │
 *   └────────────────────────────────────────┘
 *
 * 事件循环（主线程）：
 *   1. epoll_wait 等待事件（附带定时器超时）
 *   2. 处理可读事件（accept 新连接 / 收到数据）
 *   3. 处理可写事件（发送响应）
 *   4. 处理超时事件（关闭空闲连接）
 *   5. 回到第 1 步
 */
class Server {
public:
    Server(const std::string& ip, int port,
           const std::string& root_dir,
           int thread_num = 4);

    ~Server();

    Server(const Server&)            = delete;
    Server& operator=(const Server&) = delete;

    // 启动事件循环（阻塞）
    void start();

    // 优雅关闭
    void shutdown();

    // 工作线程完成处理后调用：注册 EPOLLOUT
    void notify_ready(int fd);

    // 线程池的引用（供 HttpConnection::process 使用）
    ThreadPool& pool() { return pool_; }
    const std::string& root_dir() const { return root_dir_; }

private:
    void init_listen_socket();
    void handle_accept();
    void handle_read(int fd);
    void handle_write(int fd);
    void close_connection(int fd);

    std::string ip_;
    int         port_;
    std::string root_dir_;        // 静态文件根目录
    int         listen_fd_ = -1;

    Epoller     epoller_;
    ThreadPool  pool_;
    TimerHeap   timer_;

    bool        running_ = false;

    // fd -> HttpConnection 映射
    std::unordered_map<int, std::unique_ptr<HttpConnection>> connections_;
};

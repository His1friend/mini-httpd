#pragma once

#include <sys/epoll.h>
#include <unistd.h>
#include <vector>
#include <stdexcept>

/**
 * Epoller — epoll 的 RAII 封装
 *
 * 核心概念：
 *   EPOLLIN  — 数据可读（包括对端 close）
 *   EPOLLOUT — 可写（发送缓冲区有空余）
 *   EPOLLET  — 边缘触发（只通知一次，必须读到 EAGAIN）
 *   EPOLLONESHOT — 触发一次后自动移除，需手动重新添加
 *
 * ET（边缘触发）vs LT（水平触发）：
 *   LT：只要缓冲区有数据就通知，简单但可能重复通知
 *   ET：状态变化时只通知一次，要求一次读完所有数据，效率更高
 */
class Epoller {
public:
    explicit Epoller(int max_events = 1024);
    ~Epoller();

    Epoller(const Epoller&)            = delete;
    Epoller& operator=(const Epoller&) = delete;

    // 添加 fd，默认使用 ET 模式 + oneshot
    void add_fd(int fd, uint32_t events, bool oneshot = true);

    // 修改已有 fd 的监听事件
    void mod_fd(int fd, uint32_t events, bool oneshot = true);

    // 删除 fd
    void remove_fd(int fd);

    // 等待事件，返回就绪的 fd 数量
    // timeout_ms: -1 表示阻塞等待
    int wait(int timeout_ms = -1);

    // 获取第 i 个就绪事件（wait 之后使用）
    int   get_fd(size_t i)      const { return events_[i].data.fd; }
    bool  is_readable(size_t i) const { return events_[i].events & EPOLLIN; }
    bool  is_writable(size_t i) const { return events_[i].events & EPOLLOUT; }
    bool  is_error(size_t i)    const { return events_[i].events & (EPOLLERR | EPOLLHUP); }
    bool  is_eof(size_t i)      const { return events_[i].events & EPOLLRDHUP; }

private:
    int epoll_fd_;
    std::vector<epoll_event> events_;
};

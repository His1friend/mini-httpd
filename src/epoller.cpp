#include "epoller.h"
#include <iostream>

Epoller::Epoller(int max_events)
    : events_(max_events)
{
    // TODO: 创建 epoll 实例
    // epoll_create1(0) 等价于 epoll_create(size)，但 flags=0 无特殊标志
    // 也可以用 EPOLL_CLOEXEC 防止 fd 泄漏到子进程
    epoll_fd_ = epoll_create1(0);

    if (epoll_fd_ < 0) {
        throw std::runtime_error("epoll_create1 failed");
    }
}

Epoller::~Epoller() {
    // TODO: 关闭 epoll fd
    if (epoll_fd_ >= 0) {
        close(epoll_fd_);
    }
}

void Epoller::add_fd(int fd, uint32_t events, bool oneshot) {
    // TODO: 添加 fd 到 epoll
    //
    // struct epoll_event ev;
    // ev.data.fd = fd;
    // ev.events = events | EPOLLET | EPOLLRDHUP;
    // if (oneshot) ev.events |= EPOLLONESHOT;
    // epoll_ctl(epoll_fd_, EPOLL_CTL_ADD, fd, &ev);
    //
    // 提示：ET 模式下，accept 要循环直到返回 -1（errno=EAGAIN）
    struct epoll_event ev;
    ev.data.fd = fd;
    ev.events = events | EPOLLET | EPOLLRDHUP;
    if (oneshot) {
        ev.events |= EPOLLONESHOT;
    }
    if(epoll_ctl(epoll_fd_, EPOLL_CTL_ADD, fd, &ev) < 0) {
        throw std::runtime_error("epoll_ctl ADD failed");
    }
}

void Epoller::mod_fd(int fd, uint32_t events, bool oneshot) {
    // TODO: 修改 fd 的监听事件
    struct epoll_event ev;
    ev.data.fd = fd;
    ev.events = events | EPOLLET | EPOLLRDHUP;
    if (oneshot) {
        ev.events |= EPOLLONESHOT;
    }
    if(epoll_ctl(epoll_fd_, EPOLL_CTL_MOD, fd, &ev) < 0) {
        throw std::runtime_error("epoll_ctl MOD failed");
    }
}

void Epoller::remove_fd(int fd) {
    // TODO: 从 epoll 中移除 fd
    struct epoll_event ev;
    ev.data.fd = fd;
    if(epoll_ctl(epoll_fd_, EPOLL_CTL_DEL, fd, &ev) < 0) {
        throw std::runtime_error("epoll_ctl DEL failed");
    }
}

int Epoller::wait(int timeout_ms) {
    // TODO: 调用 epoll_wait，返回就绪事件数
    int num_events;
    do{num_events = epoll_wait(epoll_fd_, events_.data(), events_.size(), timeout_ms);} while(num_events < 0 && errno == EINTR);
    return num_events;
}

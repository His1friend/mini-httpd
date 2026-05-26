#include "timer.h"
#include <sys/time.h>

static int64_t now_ms() {
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    return static_cast<int64_t>(tv.tv_sec) * 1000 + tv.tv_usec / 1000;
}

void TimerHeap::add_timer(int fd, int64_t timeout_ms, TimeoutCallback cb) {
    size_t version = ++version_map_[fd];
    callbacks_[fd] = std::move(cb);  // 存下回调，供 refresh 复用

    TimerNode node;
    node.expire_ms = now_ms() + timeout_ms;
    node.fd        = fd;
    node.version   = version;
    node.cb        = callbacks_[fd];
    heap_.push(std::move(node));
}

void TimerHeap::refresh(int fd, int64_t new_timeout_ms) {
    // 递增版本号使旧节点失效（惰性删除），添加新节点
    size_t version = ++version_map_[fd];

    TimerNode node;
    node.expire_ms = now_ms() + new_timeout_ms;
    node.fd        = fd;
    node.version   = version;
    node.cb        = callbacks_[fd];  // 复用 add_timer 时设置的回调
    heap_.push(std::move(node));
}

void TimerHeap::remove_timer(int fd) {
    version_map_.erase(fd);
    callbacks_.erase(fd);
}

void TimerHeap::tick() {
    int64_t now = now_ms();

    while (!heap_.empty() && heap_.top().expire_ms <= now) {
        const TimerNode& node = heap_.top();
        auto it = version_map_.find(node.fd);

        if (it != version_map_.end() && it->second == node.version) {
            // 版本匹配 → 真正到期
            // 先清理 maps，再执行回调
            // （因为回调里可能 close_connection → remove_timer，先清理避免重复）
            version_map_.erase(node.fd);
            callbacks_.erase(node.fd);
            node.cb();
        }
        // 版本不匹配 或 fd 已删除 → 惰性删除，跳过

        heap_.pop();
    }
}

int TimerHeap::next_timeout_ms() {
    // 清理堆顶的惰性删除节点
    while (!heap_.empty()) {
        const TimerNode& top = heap_.top();
        auto it = version_map_.find(top.fd);
        if (it == version_map_.end() || it->second != top.version) {
            heap_.pop();
        } else {
            break;
        }
    }

    if (heap_.empty()) return -1;  // 无定时器，无限等待

    int64_t delta = heap_.top().expire_ms - now_ms();
    return delta < 0 ? 0 : static_cast<int>(delta);
}

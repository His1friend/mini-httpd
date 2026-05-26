#pragma once

#include <sys/time.h>
#include <cstdint>
#include <queue>
#include <vector>
#include <unordered_map>
#include <functional>

/**
 * Timer — 定时器（连接超时管理）
 *
 * 为什么需要定时器？
 *   高并发服务器必须处理：
 *   1. 空闲连接（客户端挂了但没发 FIN）
 *   2. 慢速攻击（slowloris：每秒只发一个字节）
 *   3. 长连接超时（Keep-Alive 到期）
 *
 * 实现选择：
 *   时间堆：O(log n) 增删，适合大量定时器
 *   时间轮：O(1) 增删，适合超时精度要求不高的场景
 *   这里用最小堆实现，简单且性能足够
 */
using TimeoutCallback = std::function<void()>;

struct TimerNode {
    int64_t  expire_ms;   // 绝对过期时间（毫秒）
    int      fd;          // 关联的文件描述符
    size_t   version;     // 惰性删除：版本号不匹配则跳过
    TimeoutCallback cb;   // 超时回调

    bool operator<(const TimerNode& other) const {
        return expire_ms > other.expire_ms;  // 最小堆：过期早的在上
    }
};

class TimerHeap {
public:
    // 添加定时器
    void add_timer(int fd, int64_t timeout_ms, TimeoutCallback cb);

    // 刷新定时器（有活动时重置超时）
    void refresh(int fd, int64_t new_timeout_ms);

    // 移除定时器
    void remove_timer(int fd);

    // 处理所有已到期的定时器（在 epoll wait 之后调用）
    void tick();

    // 下一个定时器的到期时间（用于 epoll_wait 超时参数）
    // 返回 ms，-1 表示无定时器
    int next_timeout_ms();

private:
    std::priority_queue<TimerNode>     heap_;
    std::unordered_map<int, size_t>    version_map_;  // fd → 当前版本号
    std::unordered_map<int, TimeoutCallback> callbacks_;  // fd → 超时回调（refresh 复用）
};

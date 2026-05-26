#pragma once

#include <thread>
#include <vector>
#include <queue>
#include <mutex>
#include <condition_variable>
#include <functional>
#include <future>

/**
 * ThreadPool — 固定大小线程池
 *
 * 核心概念：
 *   1. N 个工作线程，共享一个任务队列
 *   2. 使用 std::function<void()> 作为任务类型
 *   3. 线程在析构时优雅退出
 *   4. 支持 submit() 提交任务并获取 future
 *
 * 关键问题：
 *   - 为什么用 condition_variable 而不用 busy-wait？
 *     busy-wait 浪费 CPU，条件变量让线程在无任务时休眠
 *   - 任务队列为什么加锁？
 *     多生产者（主线程提交）多消费者（worker 执行）
 */
class ThreadPool {
public:
    explicit ThreadPool(size_t num_threads);
    ~ThreadPool();

    ThreadPool(const ThreadPool&)            = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    // 提交任务，返回 future 以便获取结果
    template<typename F, typename... Args>
    auto submit(F&& f, Args&&... args)
        -> std::future<typename std::invoke_result_t<F, Args...>>;

    size_t worker_count() const { return workers_.size(); }

private:
    std::vector<std::thread>          workers_;
    std::queue<std::function<void()>> tasks_;
    std::mutex                        mutex_;
    std::condition_variable           cv_;
    bool                              stop_ = false;
};

template<typename F, typename... Args>
auto ThreadPool::submit(F&& f, Args&&... args)
    -> std::future<typename std::invoke_result_t<F, Args...>>
{
    using return_type = typename std::invoke_result_t<F, Args...>;

    auto task = std::make_shared<std::packaged_task<return_type()>>(
        std::bind(std::forward<F>(f), std::forward<Args>(args)...)
    );

    std::future<return_type> result = task->get_future();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stop_) throw std::runtime_error("ThreadPool is stopped");
        tasks_.emplace([task]() { (*task)(); });
    }
    cv_.notify_one();
    return result;
}

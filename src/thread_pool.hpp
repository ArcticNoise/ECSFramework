#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

namespace ecs::detail
{
    class ThreadPool
    {
    public:
        struct Task
        {
            void (*fn)(void*) = nullptr;
            void* user = nullptr;
        };

        explicit ThreadPool(std::uint32_t worker_count);
        ThreadPool(const ThreadPool&) = delete;
        ThreadPool& operator=(const ThreadPool&) = delete;
        ~ThreadPool();

        void run(Task* tasks, std::size_t count);

        [[nodiscard]] std::uint32_t worker_count() const
        {
            return static_cast<std::uint32_t>(workers_.size());
        }

        [[nodiscard]] bool busy() const
        {
            return remaining_.load(std::memory_order_acquire) != 0;
        }

    private:
        void worker_loop();

        std::vector<std::thread> workers_;
        std::mutex mutex_;
        std::condition_variable cv_work_;
        std::condition_variable cv_done_;
        Task* tasks_ = nullptr;
        std::size_t task_count_ = 0;
        std::atomic<std::size_t> next_{0};
        std::atomic<std::size_t> remaining_{0};
        bool stop_ = false;
    };
} // namespace ecs::detail

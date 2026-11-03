#include "thread_pool.hpp"

namespace
{
    thread_local bool t_in_pool_worker = false;
}

namespace ecs::detail
{
    bool in_pool_worker()
    {
        return t_in_pool_worker;
    }

    ThreadPool::ThreadPool(std::uint32_t worker_count)
    {
        workers_.reserve(worker_count);

        for (std::uint32_t i = 0; i < worker_count; ++i)
        {
            workers_.emplace_back(
                [this]()
                {
                    worker_loop();
                });
        }
    }

    ThreadPool::~ThreadPool()
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stop_ = true;
        }
        cv_work_.notify_all();

        for (std::thread& worker : workers_)
        {
            if (worker.joinable())
            {
                worker.join();
            }
        }
    }

    void ThreadPool::run(Task* tasks, std::size_t count)
    {
        if (tasks == nullptr || count == 0)
        {
            return;
        }

        if (workers_.empty())
        {
            for (std::size_t i = 0; i < count; ++i)
            {
                if (tasks[i].fn != nullptr)
                {
                    tasks[i].fn(tasks[i].user);
                }
            }

            return;
        }

        {
            std::lock_guard<std::mutex> lock(mutex_);
            tasks_ = tasks;
            task_count_ = count;
            next_.store(0);
            remaining_.store(count);
        }
        cv_work_.notify_all();
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_done_.wait(lock,
                          [this]()
                          {
                              return remaining_.load() == 0;
                          });
            tasks_ = nullptr;
            task_count_ = 0;
        }
    }

    void ThreadPool::worker_loop()
    {
        for (;;)
        {
            Task task{};
            {
                std::unique_lock<std::mutex> lock(mutex_);
                cv_work_.wait(lock,
                              [this]()
                              {
                                  return stop_ || (tasks_ != nullptr && next_.load() < task_count_);
                              });

                if (stop_ && (tasks_ == nullptr || next_.load() >= task_count_))
                {
                    return;
                }

                const std::size_t i = next_.fetch_add(1);

                if (i >= task_count_ || tasks_ == nullptr)
                {
                    continue;
                }

                task = tasks_[i];
            }

            if (task.fn != nullptr)
            {
                t_in_pool_worker = true;
                task.fn(task.user);
                t_in_pool_worker = false;
            }

            const std::size_t prev = remaining_.fetch_sub(1);

            if (prev == 1)
            {
                std::lock_guard<std::mutex> lock(mutex_);
                cv_done_.notify_all();
            }
        }
    }
} // namespace ecs::detail

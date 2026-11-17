#pragma once

#include <atomic>
#include <cstdint>

namespace ecs::detail
{
    [[nodiscard]] inline std::atomic<std::uint32_t>& array_user_count() noexcept
    {
        static std::atomic<std::uint32_t> count{0};
        return count;
    }

    [[nodiscard]] inline bool arrays_engaged() noexcept
    {
        return array_user_count().load(std::memory_order_relaxed) != 0;
    }

    inline void arrays_user_inc() noexcept
    {
        array_user_count().fetch_add(1, std::memory_order_relaxed);
    }

    inline void arrays_user_dec() noexcept
    {
        array_user_count().fetch_sub(1, std::memory_order_relaxed);
    }
} // namespace ecs::detail

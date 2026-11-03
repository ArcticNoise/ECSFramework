#pragma once

#include <cstdint>

namespace ecs
{
    struct ObserverId
    {
        std::uint32_t index = 0;
        std::uint32_t generation = 0;

        [[nodiscard]] constexpr bool is_null() const
        {
            return index == 0;
        }

        [[nodiscard]] constexpr bool operator==(const ObserverId&) const noexcept = default;
    };

    inline constexpr ObserverId kNullObserver{};
} // namespace ecs

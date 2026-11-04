#pragma once

#include <cstdint>

namespace ecs
{
    struct PrefabId
    {
        std::uint32_t index = 0;
        std::uint32_t generation = 0;

        [[nodiscard]] constexpr bool is_null() const
        {
            return index == 0;
        }

        [[nodiscard]] constexpr bool operator==(const PrefabId&) const = default;
    };

    inline constexpr PrefabId kNullPrefab{};
} // namespace ecs

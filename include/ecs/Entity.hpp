#pragma once

#include <ecs/EntityGeneration.hpp>
#include <ecs/EntityIndex.hpp>

namespace ecs
{

    struct Entity
    {
        EntityIndex index = 0; // 0 is null
        EntityGeneration generation = 0;
        [[nodiscard]] constexpr bool is_null() const
        {
            return index == 0;
        }
        [[nodiscard]] constexpr bool operator==(const Entity&) const noexcept = default;
        [[nodiscard]] constexpr bool operator<(const Entity& other) const noexcept
        {
            return index < other.index || (index == other.index && generation < other.generation);
        }
    };

    inline constexpr Entity kNullEntity{};

} // namespace ecs

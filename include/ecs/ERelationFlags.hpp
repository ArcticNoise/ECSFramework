#pragma once

#include <cstdint>

namespace ecs
{
    enum class ERelationFlags : std::uint8_t
    {
        None = 0,
        Exclusive = 1 << 0,
    };

    [[nodiscard]] constexpr bool has_relation_flag(ERelationFlags value, ERelationFlags flag)
    {
        return (static_cast<std::uint8_t>(value) & static_cast<std::uint8_t>(flag)) != 0;
    }
} // namespace ecs

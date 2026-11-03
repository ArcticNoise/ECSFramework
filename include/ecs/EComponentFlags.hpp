#pragma once

#include <cstdint>

namespace ecs
{

    enum class EComponentFlags : std::uint8_t
    {
        None = 0,
        OneFrame = 1 << 0,
        Singleton = 1 << 1,
    };

    [[nodiscard]] constexpr bool has_flag(EComponentFlags value, EComponentFlags flag)
    {
        return (static_cast<std::uint8_t>(value) & static_cast<std::uint8_t>(flag)) != 0;
    }

} // namespace ecs

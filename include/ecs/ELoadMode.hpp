#pragma once

#include <cstdint>

namespace ecs
{
    enum class ELoadMode : std::uint8_t
    {
        RestoreIds = 0,
        Append = 1,
    };
} // namespace ecs

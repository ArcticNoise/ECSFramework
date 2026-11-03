#pragma once

#include <cstdint>

namespace ecs
{
    enum class ERelationCleanup : std::uint8_t
    {
        RemoveLink = 0,
        DestroySource = 1,
    };
} // namespace ecs

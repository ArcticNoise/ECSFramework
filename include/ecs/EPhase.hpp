#pragma once

#include <cstdint>

namespace ecs
{

    enum class EPhase : std::uint8_t
    {
        Early = 0,
        Update = 1,
        Late = 2,
    };

} // namespace ecs

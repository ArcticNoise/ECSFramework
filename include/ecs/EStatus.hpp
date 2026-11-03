#pragma once

#include <cstdint>

namespace ecs
{

    enum class EStatus : std::uint8_t
    {
        Ok = 0,
        InvalidEntity,
        InvalidComponent,
        InvalidSystem,
        AlreadyExists,
        NotFound,
        CapacityExceeded,
        CycleDetected,
        AccessConflict, // strict_unspecified_conflicts
        DuplicateRegistration,
        NotSingleton,
        IsSingleton,
        WorldNotBuilt, // update() before bake, or register_* after the first successful build()
        Internal,
    };

} // namespace ecs

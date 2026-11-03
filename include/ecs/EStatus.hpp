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
        AccessConflict, // unspecified conflict, undeclared access, or a system each/mutation on
                        // another World
        DuplicateRegistration,
        NotSingleton,
        IsSingleton,
        WorldNotBuilt, // update() before bake, or register_* after the first successful build()
        Internal,
        CorruptData, // blob magic, version, length, or encoding is not a readable world
    };
} // namespace ecs

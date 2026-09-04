#pragma once

#include <ecs/config.hpp>

// Member macros for system structs. No static constructors / registration side effects.
#define ECS_SYSTEM_NAME(Type) static constexpr const char* ecs_name = #Type

#define ECS_SYSTEM(Type, PhaseExpr)                                                                \
    static constexpr const char* ecs_name = #Type;                                                 \
    static constexpr ecs::Phase phase = (PhaseExpr)

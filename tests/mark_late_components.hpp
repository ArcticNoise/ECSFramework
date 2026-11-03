#pragma once

#include <ecs/macros.hpp>

struct LateA
{
    int v;
};
ECS_COMPONENT(LateA);

struct LateB
{
    int v;
};
ECS_COMPONENT(LateB);

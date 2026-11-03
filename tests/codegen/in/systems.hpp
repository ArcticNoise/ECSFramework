#pragma once

#include <ecs/ecs.hpp>

struct AlphaSys
{
    ECS_SYSTEM_NAME(AlphaSys);
    void update(ecs::SystemContext& ctx)
    {
        (void)ctx;
    }
};

struct MidSys
{
    static constexpr const char* ecs_name = "MidSys";
    static constexpr ecs::EPhase phase = ecs::EPhase::Update;
    void update(ecs::SystemContext& ctx)
    {
        (void)ctx;
    }
};

struct ZebraSys
{
    ECS_SYSTEM(ZebraSys, ecs::EPhase::Late);
    void update(ecs::SystemContext& ctx)
    {
        (void)ctx;
    }
};

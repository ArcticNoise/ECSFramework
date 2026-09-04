#pragma once

#include <ecs/ecs.hpp>

struct AlphaSys {
    ECS_SYSTEM_NAME(AlphaSys);
    void update(ecs::SystemContext& ctx) { (void)ctx; }
};

struct MidSys {
    static constexpr const char* ecs_name = "MidSys";
    static constexpr ecs::Phase phase = ecs::Phase::Update;
    void update(ecs::SystemContext& ctx) { (void)ctx; }
};

struct ZebraSys {
    ECS_SYSTEM(ZebraSys, ecs::Phase::Late);
    void update(ecs::SystemContext& ctx) { (void)ctx; }
};

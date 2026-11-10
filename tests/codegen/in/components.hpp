#pragma once

#include <ecs/ecs.hpp>

struct Position
{
    float x, y;
};
ECS_COMPONENT(Position);

struct Health
{
    int hp;
};
ECS_COMPONENT(Health);

struct OneFrameNote
{
    int v;
};
ECS_COMPONENT_ONEFRAME(OneFrameNote);

struct WorldClock
{
    float t;
};
ECS_COMPONENT_SINGLETON(WorldClock);

struct FrameTick
{
    int n;
};
ECS_COMPONENT_ONEFRAME_SINGLETON(FrameTick);

struct ExtraTag
{
    int v;
};
ECS_COMPONENT_EX(ExtraTag, ecs::EComponentFlags::None);

struct HitNote
{
    int dmg;
};
ECS_MESSAGE(HitNote);

// ECS_COMPONENT(CommentedOut);

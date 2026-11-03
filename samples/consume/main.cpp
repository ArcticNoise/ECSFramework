#include <ecs/ecs.hpp>

struct Position
{
    float x;
    float y;
};
ECS_COMPONENT(Position);

struct Bounce
{
    ECS_SYSTEM_NAME(Bounce);
    using Writes = ecs::Writes<Position>;
    void update(ecs::SystemContext& ctx)
    {
        ctx.each(
            [&](ecs::Entity, Position& p)
            {
                p.x += ctx.dt();
            });
    }
};

int main()
{
    ecs::World world;

    if (world.register_component<Position>() != ecs::EStatus::Ok)
    {
        return 1;
    }

    if (world.register_system<Bounce>() != ecs::EStatus::Ok)
    {
        return 2;
    }

    if (world.build() != ecs::EStatus::Ok)
    {
        return 3;
    }

    const ecs::Entity e = world.create();

    if (!world.alive(e))
    {
        return 4;
    }

    if (world.add<Position>(e, {1.0f, 2.0f}) != ecs::EStatus::Ok)
    {
        return 5;
    }

    if (world.update(0.5f) != ecs::EStatus::Ok)
    {
        return 6;
    }

    const Position* p = world.get<Position>(e);

    if (p == nullptr || p->x != 1.5f || p->y != 2.0f)
    {
        return 7;
    }

    if (ecs::kLibraryName[0] == '\0')
    {
        return 8;
    }

    return 0;
}

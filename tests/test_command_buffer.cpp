#include "command_buffer.hpp"

#include <ecs/CommandSink.hpp>
#include <ecs/World.hpp>
#include <ecs/WorldConfig.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

struct Position
{
    float x, y, z;
};
ECS_COMPONENT(Position);
struct Velocity
{
    float x, y, z;
};
ECS_COMPONENT(Velocity);
struct Time
{
    float dt;
};
ECS_COMPONENT_SINGLETON(Time);

static ecs::World make()
{
    ecs::World w;
    w.register_component<Position>();
    w.register_component<Velocity>();
    w.register_component<Time>();
    w.build();
    return w;
}

TEST(CommandBuffer, PlaybackOrderIsRecordOrder)
{
    auto w = make();
    const auto e = w.create();
    const auto f = w.create();
    const auto pos_id = w.component_id<Position>().value();
    const auto vel_id = w.component_id<Velocity>().value();
    const auto time_id = w.component_id<Time>().value();
    const Position pos{1.f, 2.f, 3.f};
    const Velocity vel{4.f, 5.f, 6.f};
    const Time time{0.16f};

    ecs::detail::CommandBuffer buf;
    const auto spawned = buf.create(w);
    EXPECT_FALSE(w.alive(spawned));
    EXPECT_EQ(w.living_count(), 2u);
    buf.add(e, pos_id, &pos, static_cast<std::uint32_t>(sizeof(pos)));
    buf.add(e, vel_id, &vel, static_cast<std::uint32_t>(sizeof(vel)));
    buf.set_singleton(time_id, &time, static_cast<std::uint32_t>(sizeof(time)));
    buf.remove(e, pos_id);
    buf.destroy(f);
    buf.remove_singleton(time_id);

    ecs::World::CommandSink sink{w};
    ASSERT_EQ(buf.playback(sink), ecs::EStatus::Ok);
    ASSERT_EQ(buf.size(), 7u);

    for (std::size_t i = 0; i < buf.size(); ++i)
    {
        EXPECT_EQ(buf.status_at(i), ecs::EStatus::Ok) << i;
    }

    EXPECT_TRUE(w.alive(e));
    EXPECT_TRUE(w.alive(spawned));
    EXPECT_FALSE(w.has<Position>(e));
    ASSERT_NE(w.get<Velocity>(e), nullptr);
    EXPECT_EQ(w.get<Velocity>(e)->x, 4.f);
    EXPECT_EQ(w.get<Velocity>(e)->y, 5.f);
    EXPECT_EQ(w.get<Velocity>(e)->z, 6.f);
    EXPECT_FALSE(w.alive(f));
    EXPECT_FALSE(w.has_singleton<Time>());
    EXPECT_EQ(w.living_count(), 2u);
}

TEST(CommandBuffer, AddThenRemoveSameFrameNetZero)
{
    auto w = make();
    const auto e = w.create();
    const auto pos_id = w.component_id<Position>().value();
    const Position pos{1.f, 2.f, 3.f};

    ecs::detail::CommandBuffer buf;
    buf.add(e, pos_id, &pos, static_cast<std::uint32_t>(sizeof(pos)));
    buf.remove(e, pos_id);

    ecs::World::CommandSink sink{w};
    ASSERT_EQ(buf.playback(sink), ecs::EStatus::Ok);
    EXPECT_EQ(buf.status_at(0), ecs::EStatus::Ok);
    EXPECT_EQ(buf.status_at(1), ecs::EStatus::Ok);
    EXPECT_TRUE(w.alive(e));
    EXPECT_FALSE(w.has<Position>(e));
    EXPECT_EQ(w.get<Position>(e), nullptr);
}

TEST(CommandBuffer, DestroyInvalidatesLaterAddOnSameHandle)
{
    auto w = make();
    const auto e = w.create();
    const auto pos_id = w.component_id<Position>().value();
    const Position pos{1.f, 2.f, 3.f};

    ecs::detail::CommandBuffer buf;
    buf.destroy(e);
    buf.add(e, pos_id, &pos, static_cast<std::uint32_t>(sizeof(pos)));

    ecs::World::CommandSink sink{w};
    EXPECT_EQ(buf.playback(sink), ecs::EStatus::InvalidEntity);
    EXPECT_EQ(buf.status_at(0), ecs::EStatus::Ok);
    EXPECT_EQ(buf.status_at(1), ecs::EStatus::InvalidEntity);
    EXPECT_FALSE(w.alive(e));
    EXPECT_FALSE(w.has<Position>(e));
    EXPECT_EQ(w.living_count(), 0u);
}

TEST(SystemContext, UsesWorldPublicApi)
{
    auto w = make();
    ecs::SystemContext ctx{w, 0.5f};
    EXPECT_FLOAT_EQ(ctx.dt(), 0.5f);
    EXPECT_EQ(ctx.frame(), 0u);
    EXPECT_EQ(&ctx.world(), &w);
    const ecs::Entity e = ctx.create();
    ASSERT_FALSE(e.is_null());
    EXPECT_TRUE(w.alive(e));
    ASSERT_EQ(ctx.add<Position>(e, {1.f, 2.f, 3.f}), ecs::EStatus::Ok);
    EXPECT_TRUE(w.has<Position>(e));
    ASSERT_EQ(ctx.remove<Position>(e), ecs::EStatus::Ok);
    EXPECT_FALSE(w.has<Position>(e));
    ASSERT_EQ(ctx.destroy(e), ecs::EStatus::Ok);
    EXPECT_FALSE(w.alive(e));
}

TEST(WorldUpdate, EmptyIncrementsFrame)
{
    ecs::World w;
    EXPECT_EQ(w.frame(), 0u);
    EXPECT_EQ(w.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(w.frame(), 1u);
    EXPECT_EQ(w.update(0.f), ecs::EStatus::Ok);
    EXPECT_EQ(w.frame(), 2u);
}

TEST(WorldUpdate, UpdateWithoutBuildCallsBuild)
{
    ecs::World w;
    ASSERT_EQ(w.register_component<Position>(), ecs::EStatus::Ok);
    EXPECT_FALSE(w.component_id<Position>().has_value());
    ASSERT_EQ(w.update(0.016f), ecs::EStatus::Ok);
    ASSERT_TRUE(w.component_id<Position>().has_value());
    EXPECT_EQ(w.frame(), 1u);
}

TEST(CommandBuffer, CreateRejectsWhenPendingWouldExceedCapacity)
{
    ecs::WorldConfig cfg{};
    cfg.max_entities = 4;
    ecs::World w{cfg};
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);
    ASSERT_FALSE(w.create().is_null());
    ASSERT_FALSE(w.create().is_null());
    EXPECT_EQ(w.living_count(), 2u);

    ecs::detail::CommandBuffer buf;
    const auto first = buf.create(w);
    const auto second = buf.create(w);
    EXPECT_FALSE(first.is_null());
    EXPECT_TRUE(second.is_null());
    EXPECT_EQ(buf.size(), 1u);
    EXPECT_EQ(w.living_count(), 2u);
}

TEST(WorldUpdate, StructuralOpsOutsideUpdateStayImmediate)
{
    auto w = make();
    const auto e = w.create();
    EXPECT_TRUE(w.alive(e));
    ASSERT_EQ(w.add<Position>(e, {1.f, 2.f, 3.f}), ecs::EStatus::Ok);
    EXPECT_TRUE(w.has<Position>(e));
    ASSERT_EQ(w.update(0.016f), ecs::EStatus::Ok);
    EXPECT_TRUE(w.alive(e));
    EXPECT_TRUE(w.has<Position>(e));
    ASSERT_NE(w.get<Position>(e), nullptr);
    EXPECT_EQ(w.get<Position>(e)->x, 1.f);
}

#include "command_buffer.hpp"

#include <ecs/CommandSink.hpp>
#include <ecs/DependsOn.hpp>
#include <ecs/World.hpp>
#include <ecs/WorldConfig.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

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

struct PendMark
{
    int value;
};
ECS_COMPONENT(PendMark);

struct PendLink
{
    ecs::Entity target;
    int value;
};
ECS_COMPONENT(PendLink);

struct PendSlot
{
    int value;
};
ECS_COMPONENT(PendSlot);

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

namespace
{
    struct AaPending
    {
        ECS_SYSTEM_NAME(AaPending);
        static ecs::Entity made;

        void update(ecs::SystemContext& ctx)
        {
            made = ctx.create();
        }
    };

    ecs::Entity AaPending::made{};

    struct BbPending
    {
        ECS_SYSTEM_NAME(BbPending);
        using DependsOn = ecs::DependsOn<AaPending>;
        using Writes = ecs::Writes<PendMark, PendLink>;
        static ecs::Entity made;
        static ecs::Entity foreign_holder;
        static ecs::Entity local_holder;

        void update(ecs::SystemContext& ctx)
        {
            made = ctx.create();
            static_cast<void>(ctx.add<PendMark>(AaPending::made, {22}));
            static_cast<void>(ctx.add<PendMark>(made, {33}));
            static_cast<void>(ctx.add<PendLink>(foreign_holder, {AaPending::made, 1}));
            static_cast<void>(ctx.add<PendLink>(local_holder, {made, 2}));
        }
    };

    ecs::Entity BbPending::made{};
    ecs::Entity BbPending::foreign_holder{};
    ecs::Entity BbPending::local_holder{};

    void note_link(ecs::detail::CommandBuffer& buf)
    {
        const auto offset = static_cast<std::uint32_t>(offsetof(PendLink, target));
        buf.note_pending_fields(0, std::span<const std::uint32_t>(&offset, 1));
    }

    void expect_holder(ecs::World& world, ecs::Entity holder, ecs::Entity live)
    {
        const PendSlot* slot = world.get<PendSlot>(holder);
        const PendLink* link = world.get<PendLink>(holder);
        ASSERT_NE(slot, nullptr);
        ASSERT_NE(link, nullptr);
        EXPECT_EQ(link->value, slot->value);

        if (slot->value == 0)
        {
            EXPECT_EQ(link->target, live);
            return;
        }

        EXPECT_EQ(link->target.index & 0x80000000u, 0u);
        const PendMark* mark = world.get<PendMark>(link->target);
        ASSERT_NE(mark, nullptr);
        EXPECT_EQ(mark->value, slot->value);
        EXPECT_TRUE(world.alive(link->target));
    }
} // namespace

TEST(CommandBuffer, DroppedCreateLeavesAHoleAndLaterCreateResolves)
{
    ecs::WorldConfig config{};
    config.max_entities = 8;
    ecs::World world{config};
    ASSERT_EQ(world.register_component<PendMark>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<PendLink>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity victim = world.create();
    const ecs::Entity holder_a = world.create();
    const ecs::Entity holder_b = world.create();
    const ecs::Entity holder_c = world.create();
    ASSERT_FALSE(victim.is_null());
    ASSERT_EQ(world.living_count(), 4u);

    ecs::detail::CommandBuffer buf;
    const ecs::Entity pending_a = buf.create(world);
    const ecs::Entity pending_b = buf.create(world);
    buf.destroy(victim);
    const ecs::Entity pending_c = buf.create(world);
    const auto mark_id = world.component_id<PendMark>().value();
    const auto link_id = world.component_id<PendLink>().value();
    const PendMark mark_a{1};
    const PendMark mark_b{2};
    const PendMark mark_c{3};
    const auto mark_size = static_cast<std::uint32_t>(sizeof(PendMark));
    const auto link_size = static_cast<std::uint32_t>(sizeof(PendLink));
    buf.add(pending_a, mark_id, &mark_a, mark_size);
    buf.add(pending_b, mark_id, &mark_b, mark_size);
    buf.add(pending_c, mark_id, &mark_c, mark_size);
    const PendLink link_a{pending_a, 1};
    const PendLink link_b{pending_b, 2};
    const PendLink link_c{pending_c, 3};
    buf.add(holder_a, link_id, &link_a, link_size);
    note_link(buf);
    buf.add(holder_b, link_id, &link_b, link_size);
    note_link(buf);
    buf.add(holder_c, link_id, &link_c, link_size);
    note_link(buf);

    const ecs::Entity filler_a = world.create();
    const ecs::Entity filler_b = world.create();
    ASSERT_FALSE(filler_a.is_null());
    ASSERT_FALSE(filler_b.is_null());
    ASSERT_EQ(world.living_count(), 6u);

    ecs::World::CommandSink sink{world};
    EXPECT_EQ(buf.playback(sink), ecs::EStatus::CapacityExceeded);
    EXPECT_EQ(buf.status_at(0), ecs::EStatus::Ok);
    EXPECT_EQ(buf.status_at(1), ecs::EStatus::CapacityExceeded);
    EXPECT_EQ(buf.status_at(2), ecs::EStatus::Ok);
    EXPECT_EQ(buf.status_at(3), ecs::EStatus::Ok);
    EXPECT_EQ(buf.status_at(4), ecs::EStatus::Ok);
    EXPECT_EQ(buf.status_at(5), ecs::EStatus::InvalidEntity);
    EXPECT_EQ(buf.status_at(6), ecs::EStatus::Ok);
    EXPECT_TRUE(world.alive(pending_a));
    EXPECT_FALSE(world.alive(pending_b));
    EXPECT_TRUE(world.alive(pending_c));
    ASSERT_NE(world.get<PendMark>(pending_a), nullptr);
    EXPECT_EQ(world.get<PendMark>(pending_a)->value, 1);
    EXPECT_EQ(world.get<PendMark>(pending_b), nullptr);
    ASSERT_NE(world.get<PendMark>(pending_c), nullptr);
    EXPECT_EQ(world.get<PendMark>(pending_c)->value, 3);
    ASSERT_NE(world.get<PendLink>(holder_a), nullptr);
    ASSERT_NE(world.get<PendLink>(holder_b), nullptr);
    ASSERT_NE(world.get<PendLink>(holder_c), nullptr);
    EXPECT_EQ(world.get<PendLink>(holder_a)->target.index & 0x80000000u, 0u);
    EXPECT_EQ(world.get<PendMark>(world.get<PendLink>(holder_a)->target)->value, 1);
    EXPECT_TRUE(world.get<PendLink>(holder_b)->target.is_null());
    EXPECT_EQ(world.get<PendMark>(world.get<PendLink>(holder_c)->target)->value, 3);
    EXPECT_NE(world.get<PendLink>(holder_a)->target, world.get<PendLink>(holder_c)->target);

    buf.clear();
    ASSERT_EQ(world.destroy(filler_a), ecs::EStatus::Ok);
    const ecs::Entity again = buf.create(world);
    const PendMark mark_again{9};
    buf.add(again, mark_id, &mark_again, mark_size);
    ASSERT_EQ(buf.playback(sink), ecs::EStatus::Ok);
    EXPECT_TRUE(world.alive(again));
    ASSERT_NE(world.get<PendMark>(again), nullptr);
    EXPECT_EQ(world.get<PendMark>(again)->value, 9);
    EXPECT_TRUE(world.alive(pending_a));
    EXPECT_EQ(world.get<PendMark>(pending_a)->value, 1);
}

TEST(CommandBuffer, PendingTargetsAndFieldsResolveAcrossPlaybacks)
{
    ecs::World world;
    ASSERT_EQ(world.register_component<PendMark>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<PendLink>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<PendSlot>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.set_entity_offsets<PendLink>(&PendLink::target), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity live = world.create();

    auto record = [&](int base)
    {
        std::vector<ecs::Entity> holders;

        for (int i = 0; i < 16; ++i)
        {
            const ecs::Entity holder = world.create();
            ASSERT_EQ(world.add<PendSlot>(holder, {base + i}), ecs::EStatus::Ok);
            holders.push_back(holder);
        }

        world.query<const PendSlot>().each(
            [&](ecs::Entity holder, const PendSlot& slot)
            {
                if (slot.value < base)
                {
                    return;
                }

                const ecs::Entity child = world.create();
                EXPECT_EQ(world.add<PendMark>(child, {slot.value}), ecs::EStatus::Ok);
                const ecs::Entity field = base == 0 && slot.value == 0 ? live : child;
                EXPECT_EQ(world.add<PendLink>(holder, {field, slot.value}), ecs::EStatus::Ok);
            });

        for (ecs::Entity holder : holders)
        {
            expect_holder(world, holder, live);
        }
    };

    record(0);
    record(16);
}

TEST(CommandBuffer, OtherSystemPendingIdTargetsResolveAndFieldsStayNull)
{
    ecs::World world;
    ASSERT_EQ(world.register_component<PendMark>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<PendLink>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.set_entity_offsets<PendLink>(&PendLink::target), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<AaPending>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<BbPending>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    BbPending::foreign_holder = world.create();
    BbPending::local_holder = world.create();
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(AaPending::made.index & 0x7fffffffu, BbPending::made.index & 0x7fffffffu);
    EXPECT_NE(AaPending::made.generation, BbPending::made.generation);
    EXPECT_TRUE(world.alive(AaPending::made));
    EXPECT_TRUE(world.alive(BbPending::made));
    ASSERT_NE(world.get<PendMark>(AaPending::made), nullptr);
    EXPECT_EQ(world.get<PendMark>(AaPending::made)->value, 22);
    ASSERT_NE(world.get<PendMark>(BbPending::made), nullptr);
    EXPECT_EQ(world.get<PendMark>(BbPending::made)->value, 33);
    ASSERT_NE(world.get<PendLink>(BbPending::foreign_holder), nullptr);
    EXPECT_TRUE(world.get<PendLink>(BbPending::foreign_holder)->target.is_null());
    ASSERT_NE(world.get<PendLink>(BbPending::local_holder), nullptr);
    EXPECT_EQ(world.get<PendLink>(BbPending::local_holder)->target.index & 0x80000000u, 0u);
    EXPECT_EQ(world.get<PendMark>(world.get<PendLink>(BbPending::local_holder)->target)->value, 33);
}

TEST(CommandBuffer, ParallelEachPendingTargetsAndFieldsMatch)
{
    auto run = [](std::uint32_t threads, int& seen) -> std::uint64_t
    {
        ecs::WorldConfig config{};
        config.thread_count = threads;
        config.max_entities = 512;
        config.chunk_bytes = 48;
        ecs::World world{config};
        EXPECT_EQ(world.register_component<PendMark>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_component<PendLink>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_component<PendSlot>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.set_entity_offsets<PendLink>(&PendLink::target), ecs::EStatus::Ok);
        EXPECT_EQ(world.build(), ecs::EStatus::Ok);

        for (int i = 0; i < 64; ++i)
        {
            const ecs::Entity seed = world.create();
            EXPECT_EQ(world.add<PendSlot>(seed, {i + 1}), ecs::EStatus::Ok);
        }

        world.query<const PendSlot>().parallel_each(
            [&](ecs::Entity seed, const PendSlot& slot)
            {
                const ecs::Entity child = world.create();
                static_cast<void>(world.add<PendMark>(child, {slot.value}));
                static_cast<void>(world.add<PendLink>(seed, {child, slot.value}));
            });
        seen = 0;
        world.query<const PendLink, const PendSlot>().each(
            [&](ecs::Entity, const PendLink& link, const PendSlot& slot)
            {
                EXPECT_EQ(link.value, slot.value);
                EXPECT_EQ(link.target.index & 0x80000000u, 0u);
                EXPECT_TRUE(world.alive(link.target));
                const PendMark* mark = world.get<PendMark>(link.target);
                ASSERT_NE(mark, nullptr);
                EXPECT_EQ(mark->value, slot.value);
                ++seen;
            });
        return world.state_hash();
    };

    int serial_seen = 0;
    const std::uint64_t serial = run(1, serial_seen);
    EXPECT_EQ(serial_seen, 64);

    for (const std::uint32_t threads : {2u, 8u})
    {
        int seen = 0;
        EXPECT_EQ(run(threads, seen), serial);
        EXPECT_EQ(seen, 64);
    }
}

TEST(CommandBuffer, EveryIdIssuingCommandResolvesInOneRecording)
{
    // clone, create_n, and a two-node instantiate share one index with plain creates. An id
    // from the previous recording is below the range: its target still resolves through the
    // world, and a field holding it becomes null.
    ecs::World world;
    ASSERT_EQ(world.register_component<PendMark>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<PendLink>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<PendSlot>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.set_entity_offsets<PendLink>(&PendLink::target), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::PrefabId root = world.create_prefab();
    ASSERT_TRUE(world.prefab_add_node(root).has_value());
    ASSERT_EQ(world.prefab_set<PendMark>(root, {50}), ecs::EStatus::Ok);
    const ecs::Entity source = world.create();
    ASSERT_EQ(world.add<PendMark>(source, {40}), ecs::EStatus::Ok);
    const ecs::Entity seed = world.create();
    ASSERT_EQ(world.add<PendSlot>(seed, {1}), ecs::EStatus::Ok);
    ecs::Entity old_pending{};
    world.query<const PendSlot>().each(
        [&](ecs::Entity, const PendSlot&)
        {
            old_pending = world.create();
            EXPECT_EQ(world.add<PendMark>(old_pending, {7}), ecs::EStatus::Ok);
        });
    ASSERT_TRUE(world.alive(old_pending));

    ecs::Entity plain{};
    ecs::Entity cloned{};
    ecs::Entity spawned{};
    ecs::Entity batch[3]{};
    ecs::Entity holders[5]{};
    world.query<const PendSlot>().each(
        [&](ecs::Entity, const PendSlot&)
        {
            plain = world.create();
            EXPECT_EQ(world.add<PendMark>(plain, {10}), ecs::EStatus::Ok);
            cloned = world.clone(source);
            EXPECT_EQ(world.create_n(3, batch, PendMark{30}), ecs::EStatus::Ok);
            spawned = world.instantiate(root);
            EXPECT_EQ(world.add<PendSlot>(old_pending, {8}), ecs::EStatus::Ok);
            const ecs::Entity targets[5] = {plain, cloned, batch[2], spawned, old_pending};

            for (int i = 0; i < 5; ++i)
            {
                holders[i] = world.create();
                EXPECT_EQ(world.add<PendLink>(holders[i], {targets[i], i}), ecs::EStatus::Ok);
            }
        });
    const int expected[4] = {10, 40, 30, 50};

    for (int i = 0; i < 4; ++i)
    {
        const PendLink* link = world.get<PendLink>(holders[i]);
        ASSERT_NE(link, nullptr);
        EXPECT_EQ(link->target.index & 0x80000000u, 0u);
        ASSERT_NE(world.get<PendMark>(link->target), nullptr);
        EXPECT_EQ(world.get<PendMark>(link->target)->value, expected[i]);
    }

    ASSERT_NE(world.get<PendSlot>(old_pending), nullptr);
    EXPECT_EQ(world.get<PendSlot>(old_pending)->value, 8);
    ASSERT_NE(world.get<PendLink>(holders[4]), nullptr);
    EXPECT_TRUE(world.get<PendLink>(holders[4])->target.is_null());
}

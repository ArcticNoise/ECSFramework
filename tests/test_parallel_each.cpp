#include "testing.hpp"

#include <ecs/Added.hpp>
#include <ecs/Changed.hpp>
#include <ecs/ColumnSpan.hpp>
#include <ecs/World.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

#include <atomic>
#include <cstdint>
#include <vector>

struct ParPos
{
    int v;
};
ECS_COMPONENT(ParPos);

struct ParVel
{
    int v;
};
ECS_COMPONENT(ParVel);

struct ParExtra
{
    int v;
};
ECS_COMPONENT(ParExtra);

struct ParTag
{
};
ECS_COMPONENT(ParTag);

struct ParLink
{
};
ECS_RELATION(ParLink);

struct ParNote
{
    int v;
};
ECS_MESSAGE(ParNote);

namespace
{
    ecs::World make_world(std::uint32_t threads, std::uint32_t chunk_bytes = 256)
    {
        ecs::WorldConfig cfg{};
        cfg.thread_count = threads;
        cfg.chunk_bytes = chunk_bytes;
        cfg.max_entities = 100000;
        return ecs::World{cfg};
    }

    void fill(ecs::World& world, int count, std::vector<ecs::Entity>& out)
    {
        out.clear();
        out.reserve(static_cast<std::size_t>(count));

        for (int i = 0; i < count; ++i)
        {
            const ecs::Entity entity = world.create();
            static_cast<void>(world.add<ParPos>(entity, {i}));
            static_cast<void>(world.add<ParVel>(entity, {1 + (i % 5)}));
            out.push_back(entity);
        }
    }

    void read_pos(const ecs::World& world,
                  const std::vector<ecs::Entity>& entities,
                  std::vector<int>& out)
    {
        out.resize(entities.size());

        for (std::size_t i = 0; i < entities.size(); ++i)
        {
            const ParPos* pos = world.get<ParPos>(entities[i]);
            out[i] = pos != nullptr ? pos->v : -1;
        }
    }

    struct ParMove
    {
        ECS_SYSTEM(ParMove, ecs::EPhase::Update);
        using Reads = ecs::Reads<ParVel, ParNote>;
        using Writes = ecs::Writes<ParPos, ParExtra, ParNote>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.parallel_each(
                [&](ecs::Entity entity, ParPos& pos, const ParVel& vel)
                {
                    pos.v += vel.v;
                    static_cast<void>(ctx.add<ParExtra>(entity, {pos.v}));
                    static_cast<void>(ctx.emit<ParNote>({pos.v}));
                });
        }
    };

    struct ParMoveSerial
    {
        ECS_SYSTEM(ParMoveSerial, ecs::EPhase::Update);
        using Reads = ecs::Reads<ParVel, ParNote>;
        using Writes = ecs::Writes<ParPos, ParExtra, ParNote>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [&](ecs::Entity entity, ParPos& pos, const ParVel& vel)
                {
                    pos.v += vel.v;
                    static_cast<void>(ctx.add<ParExtra>(entity, {pos.v}));
                    static_cast<void>(ctx.emit<ParNote>({pos.v}));
                });
        }
    };

    struct ParReadNotes
    {
        ECS_SYSTEM(ParReadNotes, ecs::EPhase::Late);
        using Reads = ecs::Reads<ParNote>;
        static std::vector<int>* notes;

        void update(ecs::SystemContext& ctx)
        {
            if (notes == nullptr)
            {
                return;
            }

            ctx.each_message<ParNote>(
                [](const ParNote& note)
                {
                    notes->push_back(note.v);
                });
        }
    };

    std::vector<int>* ParReadNotes::notes = nullptr;

    struct ParA
    {
        ECS_SYSTEM(ParA, ecs::EPhase::Update);
        using Writes = ecs::Writes<ParPos>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.parallel_each(
                [](ecs::Entity, ParPos& pos)
                {
                    pos.v += 1;
                });
        }
    };

    struct ParB
    {
        ECS_SYSTEM(ParB, ecs::EPhase::Update);
        using Writes = ecs::Writes<ParVel>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.parallel_each(
                [](ecs::Entity, ParVel& vel)
                {
                    vel.v += 2;
                });
        }
    };
} // namespace

TEST(ParallelEach, MatchesSerialAcrossThreadCounts)
{
    constexpr int kCount = 400;
    std::vector<int> serial_values;
    std::uint64_t serial_hash = 0;
    const std::uint32_t threads[] = {1, 2, 4, 8};

    for (std::uint32_t thread_count : threads)
    {
        ecs::World world = make_world(thread_count);
        static_cast<void>(world.register_component<ParPos>());
        static_cast<void>(world.register_component<ParVel>());
        static_cast<void>(world.build());
        std::vector<ecs::Entity> entities;
        fill(world, kCount, entities);
        ASSERT_GT(kCount, static_cast<int>(ecs::testing::chunk_capacity(world, entities.front())));
        world.query<ParPos, const ParVel>().parallel_each(
            [](ecs::Entity, ParPos& pos, const ParVel& vel)
            {
                pos.v += vel.v;
            });
        std::vector<int> values;
        read_pos(world, entities, values);

        if (thread_count == 1)
        {
            serial_values = values;
            serial_hash = world.state_hash();
        }
        else
        {
            EXPECT_EQ(values, serial_values);
            EXPECT_EQ(world.state_hash(), serial_hash);
        }
    }
}

TEST(ParallelEach, ChunkSpansMatchSerial)
{
    ecs::World serial = make_world(1);
    ecs::World parallel = make_world(4);
    static_cast<void>(serial.register_component<ParPos>());
    static_cast<void>(serial.register_component<ParVel>());
    static_cast<void>(serial.build());
    static_cast<void>(parallel.register_component<ParPos>());
    static_cast<void>(parallel.register_component<ParVel>());
    static_cast<void>(parallel.build());
    std::vector<ecs::Entity> left;
    std::vector<ecs::Entity> right;
    fill(serial, 300, left);
    fill(parallel, 300, right);
    auto body =
        [](std::uint32_t count, ecs::ColumnSpan<ParPos> pos, ecs::ColumnSpan<const ParVel> vel)
    {
        for (std::uint32_t i = 0; i < count; ++i)
        {
            pos[i].v += vel[i].v;
        }
    };
    serial.query<ParPos, const ParVel>().each_chunk(body);
    parallel.query<ParPos, const ParVel>().parallel_each_chunk(body);
    EXPECT_EQ(serial.query<ecs::Changed<const ParPos>>().count(), left.size());
    EXPECT_EQ(parallel.query<ecs::Changed<const ParPos>>().count(), left.size());
    std::vector<int> a;
    std::vector<int> b;
    read_pos(serial, left, a);
    read_pos(parallel, right, b);
    EXPECT_EQ(a, b);
    EXPECT_EQ(serial.state_hash(), parallel.state_hash());
}

TEST(ParallelEach, EmptyAndSingleChunk)
{
    ecs::World empty = make_world(8);
    static_cast<void>(empty.register_component<ParPos>());
    static_cast<void>(empty.build());
    int calls = 0;
    empty.query<ParPos>().parallel_each(
        [&](ecs::Entity, ParPos&)
        {
            ++calls;
        });
    EXPECT_EQ(calls, 0);
    EXPECT_EQ(empty.last_status(), ecs::EStatus::Ok);

    ecs::World one = make_world(8, 16 * 1024);
    static_cast<void>(one.register_component<ParPos>());
    static_cast<void>(one.register_component<ParVel>());
    static_cast<void>(one.build());
    const ecs::Entity entity = one.create();
    static_cast<void>(one.add<ParPos>(entity, {3}));
    static_cast<void>(one.add<ParVel>(entity, {4}));
    ASSERT_EQ(ecs::testing::chunk_capacity(one, entity) > 1, true);
    one.query<ParPos, const ParVel>().parallel_each(
        [](ecs::Entity, ParPos& pos, const ParVel& vel)
        {
            pos.v += vel.v;
        });
    ASSERT_NE(one.get<ParPos>(entity), nullptr);
    EXPECT_EQ(one.get<ParPos>(entity)->v, 7);
}

TEST(ParallelEach, ChangedAndAddedMarks)
{
    ecs::World world = make_world(8);
    static_cast<void>(world.register_component<ParPos>());
    static_cast<void>(world.register_component<ParVel>());
    static_cast<void>(world.build());
    std::vector<ecs::Entity> entities;
    fill(world, 350, entities);
    const std::size_t added = world.query<ecs::Added<const ParPos>>().count();
    EXPECT_EQ(added, entities.size());
    world.query<ParPos, const ParVel>().parallel_each(
        [](ecs::Entity, ParPos& pos, const ParVel& vel)
        {
            pos.v += vel.v;
        });
    EXPECT_EQ(world.query<ecs::Added<const ParPos>>().count(), entities.size());
    EXPECT_EQ(world.query<ecs::Changed<const ParPos>>().count(), entities.size());
    EXPECT_EQ(world.query<ecs::Changed<const ParVel>>().count(), 0u);
    world.query<ecs::Changed<ParPos>>().parallel_each(
        [](ecs::Entity, ParPos& pos)
        {
            pos.v += 10;
        });
    EXPECT_EQ(world.query<ecs::Changed<const ParPos>>().count(), entities.size());
    std::vector<int> values;
    read_pos(world, entities, values);
    EXPECT_EQ(values.front(), 1 + 10);
    EXPECT_EQ(values.back(), 349 + (349 % 5) + 1 + 10);
}

TEST(ParallelEach, CommandsAndMessagesMatchSerial)
{
    std::vector<int> serial_notes;
    std::vector<int> parallel_notes;
    std::uint64_t serial_hash = 0;
    std::uint64_t parallel_hash = 0;

    for (int pass = 0; pass < 2; ++pass)
    {
        ecs::World world = make_world(pass == 0 ? 1u : 8u);
        static_cast<void>(world.register_component<ParPos>());
        static_cast<void>(world.register_component<ParVel>());
        static_cast<void>(world.register_component<ParExtra>());
        static_cast<void>(world.register_message<ParNote>());

        if (pass == 0)
        {
            static_cast<void>(world.register_system<ParMoveSerial>());
            static_cast<void>(world.register_system<ParReadNotes>());
            ParReadNotes::notes = &serial_notes;
        }
        else
        {
            static_cast<void>(world.register_system<ParMove>());
            static_cast<void>(world.register_system<ParReadNotes>());
            ParReadNotes::notes = &parallel_notes;
        }

        ASSERT_EQ(world.build(), ecs::EStatus::Ok);
        std::vector<ecs::Entity> entities;
        fill(world, 280, entities);
        ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);

        for (std::size_t i = 0; i < entities.size(); ++i)
        {
            const ParPos* pos = world.get<ParPos>(entities[i]);
            const ParExtra* extra = world.get<ParExtra>(entities[i]);
            ASSERT_NE(pos, nullptr);
            ASSERT_NE(extra, nullptr);
            EXPECT_EQ(extra->v, pos->v);
        }

        if (pass == 0)
        {
            serial_hash = world.state_hash();
        }
        else
        {
            parallel_hash = world.state_hash();
        }
    }

    EXPECT_EQ(parallel_notes, serial_notes);
    EXPECT_EQ(parallel_notes.size(), 280u);
    EXPECT_EQ(parallel_hash, serial_hash);
    ParReadNotes::notes = nullptr;
}

TEST(ParallelEach, CreateMatchesSerial)
{
    auto run = [](std::uint32_t threads)
    {
        ecs::World world = make_world(threads);
        static_cast<void>(world.register_component<ParPos>());
        static_cast<void>(world.build());
        std::vector<ecs::Entity> entities;
        fill(world, 120, entities);
        world.query<const ParPos>().parallel_each(
            [&](ecs::Entity, const ParPos& pos)
            {
                const ecs::Entity created = world.create();
                static_cast<void>(world.add<ParPos>(created, {pos.v + 1000}));
            });
        return world.state_hash();
    };
    const std::uint64_t serial = run(1);
    EXPECT_EQ(run(2), serial);
    EXPECT_EQ(run(8), serial);
}

TEST(ParallelEach, BusyPoolRunsInline)
{
    constexpr int kCount = 200;
    ecs::World many = make_world(4);
    ecs::World one = make_world(1);
    static_cast<void>(many.register_component<ParPos>());
    static_cast<void>(many.register_component<ParVel>());
    static_cast<void>(one.register_component<ParPos>());
    static_cast<void>(one.register_component<ParVel>());
    static_cast<void>(many.register_system<ParA>());
    static_cast<void>(many.register_system<ParB>());
    static_cast<void>(one.register_system<ParA>());
    static_cast<void>(one.register_system<ParB>());
    std::vector<ecs::Entity> left;
    std::vector<ecs::Entity> right;
    fill(many, kCount, left);
    fill(one, kCount, right);
    ASSERT_EQ(many.update(0.016f), ecs::EStatus::Ok);
    ASSERT_EQ(one.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(many.state_hash(), one.state_hash());
}

TEST(ParallelEach, MutableTagStaysInline)
{
    ecs::World world = make_world(8);
    static_cast<void>(world.register_component<ParTag>());
    static_cast<void>(world.register_component<ParPos>());
    static_cast<void>(world.build());
    std::vector<ecs::Entity> entities;
    entities.reserve(80);

    for (int i = 0; i < 80; ++i)
    {
        const ecs::Entity entity = world.create();
        static_cast<void>(world.add<ParTag>(entity));
        static_cast<void>(world.add<ParPos>(entity, {i}));
        entities.push_back(entity);
    }

    int seen = 0;
    world.query<ParTag, ParPos>().parallel_each(
        [&](ecs::Entity, ParTag&, ParPos& pos)
        {
            pos.v += 1;
            ++seen;
        });
    EXPECT_EQ(seen, 80);
    EXPECT_EQ(world.get<ParPos>(entities.front())->v, 1);
    EXPECT_EQ(world.get<ParPos>(entities.back())->v, 80);
}

TEST(ParallelEach, EmitOutsideMatchesSerial)
{
    auto collect = [](std::uint32_t threads)
    {
        ecs::World world = make_world(threads);
        static_cast<void>(world.register_component<ParPos>());
        static_cast<void>(world.register_component<ParVel>());
        static_cast<void>(world.register_message<ParNote>());
        static_cast<void>(world.build());
        std::vector<ecs::Entity> entities;
        fill(world, 180, entities);
        world.query<const ParPos>().parallel_each(
            [&](ecs::Entity, const ParPos& pos)
            {
                static_cast<void>(world.emit<ParNote>({pos.v}));
            });
        std::vector<int> notes;
        world.each_message<ParNote>(
            [&](const ParNote& note)
            {
                notes.push_back(note.v);
            });
        return notes;
    };
    const std::vector<int> serial = collect(1);
    EXPECT_EQ(serial.size(), 180u);
    EXPECT_EQ(collect(4), serial);
    EXPECT_EQ(collect(8), serial);
}

TEST(ParallelEach, StructuralEditsMatchSerial)
{
    auto run = [](std::uint32_t threads)
    {
        ecs::World world = make_world(threads);
        static_cast<void>(world.register_component<ParPos>());
        static_cast<void>(world.register_component<ParVel>());
        static_cast<void>(world.register_component<ParExtra>());
        static_cast<void>(world.build());
        std::vector<ecs::Entity> entities;
        fill(world, 160, entities);
        world.query<const ParPos>().parallel_each(
            [&](ecs::Entity entity, const ParPos& pos)
            {
                if ((pos.v % 2) == 0)
                {
                    static_cast<void>(world.destroy(entity));
                }
                else
                {
                    static_cast<void>(world.add<ParExtra>(entity, {pos.v}));
                }
            });
        return world.state_hash();
    };
    const std::uint64_t serial = run(1);
    EXPECT_EQ(run(2), serial);
    EXPECT_EQ(run(8), serial);
}

TEST(ParallelEach, NearCapacityFinalWorldMatchesSerial)
{
    // A part cannot see creates recorded by other parts, so parallel parts may record more
    // creates than fit. Playback runs them in chunk order and the overflow fails there, which
    // leaves the same world as serial each, where the overflow fails at the call.
    auto run = [](std::uint32_t threads, std::uint32_t& living)
    {
        ecs::WorldConfig cfg{};
        cfg.thread_count = threads;
        cfg.chunk_bytes = 256;
        cfg.max_entities = 300;
        ecs::World world{cfg};
        static_cast<void>(world.register_component<ParPos>());
        static_cast<void>(world.register_component<ParVel>());
        static_cast<void>(world.register_component<ParExtra>());
        static_cast<void>(world.build());
        std::vector<ecs::Entity> entities;
        fill(world, 200, entities);
        world.query<const ParPos, const ParVel>().parallel_each(
            [&](ecs::Entity, const ParPos& pos, const ParVel&)
            {
                const ecs::Entity created = world.create();
                static_cast<void>(world.add<ParExtra>(created, {pos.v}));
            });
        living = world.living_count();
        return world.state_hash();
    };
    std::uint32_t serial_living = 0;
    const std::uint64_t serial = run(1, serial_living);
    EXPECT_EQ(serial_living, 299u);

    for (const std::uint32_t threads : {2u, 4u, 8u})
    {
        std::uint32_t living = 0;
        EXPECT_EQ(run(threads, living), serial);
        EXPECT_EQ(living, serial_living);
    }
}

TEST(ParallelEach, PendingIdsInPayloadsMatchSerial)
{
    auto run = [](std::uint32_t threads)
    {
        ecs::World world = make_world(threads);
        static_cast<void>(world.register_component<ParPos>());
        static_cast<void>(world.register_component<ParVel>());
        static_cast<void>(world.register_component<ParExtra>());
        static_cast<void>(world.register_relation<ParLink>());
        static_cast<void>(world.build());
        const ecs::PrefabId prefab = world.create_prefab();
        static_cast<void>(world.prefab_set<ParExtra>(prefab, {7}));
        std::vector<ecs::Entity> entities;
        fill(world, 150, entities);
        world.query<const ParPos, const ParVel>().parallel_each(
            [&](ecs::Entity entity, const ParPos& pos, const ParVel&)
            {
                const ecs::Entity child = world.create();
                static_cast<void>(world.add<ParExtra>(child, {pos.v}));
                static_cast<void>(world.add_relation<ParLink>(entity, child));
                const ecs::Entity copy = world.clone(child);
                static_cast<void>(world.add_relation<ParLink>(copy, entity));
                ecs::Entity pair[2]{};
                static_cast<void>(world.create_n(2, pair));
                static_cast<void>(world.add_relation<ParLink>(pair[0], pair[1]));
                const ecs::Entity spawned = world.instantiate(prefab);
                static_cast<void>(world.add_relation<ParLink>(spawned, child));
            });
        EXPECT_EQ(world.living_count(), 150u * 6u);
        return world.state_hash();
    };
    const std::uint64_t serial = run(1);
    EXPECT_EQ(run(2), serial);
    EXPECT_EQ(run(8), serial);
}

TEST(ParallelEach, ModifiedObserverAndChangedFilterMatchSerial)
{
    auto run = [](std::uint32_t threads, std::size_t& fired)
    {
        ecs::World world = make_world(threads);
        static_cast<void>(world.register_component<ParPos>());
        static_cast<void>(world.register_component<ParVel>());
        static_cast<void>(world.build());
        std::vector<int> seen;
        static_cast<void>(world.observer<ecs::OnModified<ParPos>>(
            [&](ecs::Entity, const ParPos& pos)
            {
                seen.push_back(pos.v);
            }));
        std::vector<ecs::Entity> entities;
        fill(world, 300, entities);
        world.query<ecs::Changed<ParPos>, const ParVel>().parallel_each(
            [](ecs::Entity, ParPos& pos, const ParVel& vel)
            {
                pos.v += vel.v;
            });
        world.query<ParPos, const ParVel>().parallel_each(
            [](ecs::Entity, ParPos& pos, const ParVel& vel)
            {
                pos.v *= vel.v;
            });
        static_cast<void>(world.update(0.f));
        fired = seen.size();
        return world.state_hash();
    };
    std::size_t serial_fired = 0;
    const std::uint64_t serial = run(1, serial_fired);

    for (const std::uint32_t threads : {2u, 8u})
    {
        std::size_t fired = 0;
        EXPECT_EQ(run(threads, fired), serial);
        EXPECT_EQ(fired, serial_fired);
    }
}

TEST(ParallelEach, NestedCallRunsInline)
{
    ecs::World world = make_world(4);
    static_cast<void>(world.register_component<ParPos>());
    static_cast<void>(world.register_component<ParVel>());
    static_cast<void>(world.build());
    std::vector<ecs::Entity> entities;
    fill(world, 120, entities);
    std::atomic<int> inner{0};
    world.query<ParPos>().parallel_each(
        [&](ecs::Entity, ParPos& pos)
        {
            int local = 0;
            world.query<const ParVel>().parallel_each(
                [&](ecs::Entity, const ParVel&)
                {
                    ++local;
                });
            pos.v = local;
            inner.fetch_add(local);
        });
    EXPECT_EQ(inner.load(), 120 * 120);
    EXPECT_EQ(world.get<ParPos>(entities.back())->v, 120);
    EXPECT_EQ(world.last_status(), ecs::EStatus::Ok);
}

TEST(ParallelEach, CrossWorldCallIsRejectedForEveryThreadCount)
{
    for (const std::uint32_t threads : {1u, 4u})
    {
        ecs::World world = make_world(threads);
        ecs::World other = make_world(1);
        static_cast<void>(world.register_component<ParPos>());
        static_cast<void>(world.register_component<ParVel>());
        static_cast<void>(world.build());
        static_cast<void>(other.build());
        std::vector<ecs::Entity> entities;
        fill(world, 100, entities);
        std::atomic<int> refused{0};
        world.query<const ParPos>().parallel_each(
            [&](ecs::Entity, const ParPos&)
            {
                if (other.create().is_null())
                {
                    refused.fetch_add(1);
                }
            });
        EXPECT_EQ(refused.load(), 100);
        EXPECT_EQ(other.living_count(), 0u);
        EXPECT_EQ(world.last_status(), ecs::EStatus::AccessConflict);
        EXPECT_STREQ(world.last_error(), "parallel_each cross-world");
    }
}

TEST(ParallelEach, ObserverRemovalOutsideSystemAppliesAtReturn)
{
    for (const std::uint32_t threads : {1u, 4u})
    {
        ecs::World world = make_world(threads);
        static_cast<void>(world.register_component<ParPos>());
        static_cast<void>(world.register_component<ParVel>());
        static_cast<void>(world.build());
        const ecs::Result<ecs::ObserverId> id = world.observer<ecs::OnModified<ParPos>>(
            [](ecs::Entity, const ParPos&)
            {
            });
        ASSERT_TRUE(id.has_value());
        std::vector<ecs::Entity> entities;
        fill(world, 100, entities);
        const ecs::Entity first = entities.front();
        world.query<const ParPos>().parallel_each(
            [&](ecs::Entity entity, const ParPos&)
            {
                if (entity == first)
                {
                    EXPECT_EQ(world.remove_observer(id.value()), ecs::EStatus::Ok);
                }
            });
        EXPECT_EQ(world.remove_observer(id.value()), ecs::EStatus::NotFound);
    }
}

TEST(ParallelEach, NestedEmitsKeepSerialOrder)
{
    auto collect = [](std::uint32_t threads)
    {
        ecs::World world = make_world(threads);
        static_cast<void>(world.register_component<ParPos>());
        static_cast<void>(world.register_component<ParVel>());
        static_cast<void>(world.register_message<ParNote>());
        static_cast<void>(world.build());
        std::vector<ecs::Entity> entities;
        fill(world, 60, entities);
        world.query<const ParPos>().parallel_each(
            [&](ecs::Entity, const ParPos& pos)
            {
                static_cast<void>(world.emit<ParNote>({-pos.v - 1}));
                world.query<const ParVel>().parallel_each(
                    [&](ecs::Entity, const ParVel& vel)
                    {
                        static_cast<void>(world.emit<ParNote>({pos.v * 1000 + vel.v}));
                    });
            });
        std::vector<int> notes;
        world.each_message<ParNote>(
            [&](const ParNote& note)
            {
                notes.push_back(note.v);
            });
        return notes;
    };
    std::vector<int> expected;

    for (int outer = 0; outer < 60; ++outer)
    {
        expected.push_back(-outer - 1);

        for (int inner = 0; inner < 60; ++inner)
        {
            expected.push_back(outer * 1000 + 1 + (inner % 5));
        }
    }

    EXPECT_EQ(collect(1), expected);
    EXPECT_EQ(collect(4), expected);
    EXPECT_EQ(collect(8), expected);
}

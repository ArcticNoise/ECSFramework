#include "pending_map.hpp"

#include <ecs/DependsOn.hpp>
#include <ecs/ELoadMode.hpp>
#include <ecs/EPhase.hpp>
#include <ecs/OnAdded.hpp>
#include <ecs/SystemContext.hpp>
#include <ecs/World.hpp>
#include <ecs/WorldConfig.hpp>
#include <ecs/Writes.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <random>
#include <utility>
#include <vector>

struct PendPos
{
    int v;
};
ECS_COMPONENT(PendPos);

struct PendExtra
{
    int v;
};
ECS_COMPONENT(PendExtra);

struct PendSeed
{
    int v;
};
ECS_COMPONENT(PendSeed);

namespace
{
    ecs::World make_world(std::uint32_t threads = 1)
    {
        ecs::WorldConfig config{};
        config.thread_count = threads;
        config.chunk_bytes = 128;
        config.max_entities = 10000;
        return ecs::World{config};
    }

    std::vector<ecs::Entity> g_held_ids;
    ecs::Entity g_observer_pending{};

    struct PendHold
    {
        static constexpr const char* ecs_name = "PendHold";
        static constexpr ecs::EPhase phase = ecs::EPhase::Early;
        using Writes = ecs::Writes<PendPos>;

        void update(ecs::SystemContext& ctx)
        {
            if (!g_held_ids.empty())
            {
                return;
            }

            const ecs::Entity entity = ctx.create();
            static_cast<void>(ctx.add(entity, PendPos{7}));
            g_held_ids.push_back(entity);
        }
    };

    struct PendSpawn
    {
        static constexpr const char* ecs_name = "PendSpawn";
        static constexpr ecs::EPhase phase = ecs::EPhase::Early;
        using Writes = ecs::Writes<PendPos>;

        void update(ecs::SystemContext& ctx)
        {
            g_held_ids.clear();

            for (int i = 0; i < 32; ++i)
            {
                const ecs::Entity entity = ctx.create();
                g_held_ids.push_back(entity);
            }
        }
    };

    struct PendAttach
    {
        static constexpr const char* ecs_name = "PendAttach";
        static constexpr ecs::EPhase phase = ecs::EPhase::Update;
        using Writes = ecs::Writes<PendExtra>;
        using DependsOn = ecs::DependsOn<PendSpawn>;

        void update(ecs::SystemContext& ctx)
        {
            for (ecs::Entity entity : g_held_ids)
            {
                static_cast<void>(ctx.add(entity, PendExtra{1}));
            }
        }
    };

    struct PendParallel
    {
        static constexpr const char* ecs_name = "PendParallel";
        using Writes = ecs::Writes<PendPos>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.parallel_each(
                [&](ecs::Entity, PendPos& pos)
                {
                    pos.v += 1;
                    const ecs::Entity created = ctx.create();
                    static_cast<void>(ctx.add(created, PendPos{pos.v + 1000}));
                });
        }
    };

    std::vector<int> values_of(ecs::World& world)
    {
        std::vector<int> values;
        world.query<const PendPos>().each(
            [&](ecs::Entity, const PendPos& pos)
            {
                values.push_back(pos.v);
            });
        return values;
    }

    void run_parallel(std::uint32_t threads, std::uint64_t& hash, std::vector<int>& values)
    {
        ecs::World world = make_world(threads);
        ASSERT_EQ(world.register_component<PendPos>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_system<PendParallel>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.build(), ecs::EStatus::Ok);

        for (int i = 0; i < 128; ++i)
        {
            const ecs::Entity entity = world.create();
            ASSERT_EQ(world.add<PendPos>(entity, {i}), ecs::EStatus::Ok);
        }

        ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
        values = values_of(world);
        std::sort(values.begin(), values.end());
        hash = world.state_hash();
    }
} // namespace

TEST(PendingMap, OldestMappingWinsAndForgetRevealsTheNext)
{
    std::vector<std::pair<ecs::Entity, ecs::Entity>> table;
    const ecs::Entity pending{0x80000001u, 0};
    const ecs::Entity first{1, 4};
    const ecs::Entity second{2, 9};
    ecs::detail::pending_note(table, pending, first);
    ecs::detail::pending_note(table, pending, second);
    EXPECT_EQ(ecs::detail::pending_resolve(table, pending), first);
    ecs::detail::pending_forget(table, first);
    EXPECT_EQ(ecs::detail::pending_resolve(table, pending), second);
    ecs::detail::pending_forget(table, second);
    EXPECT_EQ(ecs::detail::pending_resolve(table, pending), pending);
    EXPECT_EQ(ecs::detail::pending_resolve(table, ecs::Entity{0x80000002u, 0}),
              (ecs::Entity{0x80000002u, 0}));
}

namespace
{
    // Main's world table: append on note, erase every pair naming the real on forget, first
    // match on resolve.
    struct LinearPending
    {
        std::vector<std::pair<ecs::Entity, ecs::Entity>> pairs;

        void forget(ecs::Entity real)
        {
            std::erase_if(pairs,
                          [&](const std::pair<ecs::Entity, ecs::Entity>& pair)
                          {
                              return pair.second == real;
                          });
        }

        [[nodiscard]] ecs::Entity resolve(ecs::Entity entity) const
        {
            for (const auto& pair : pairs)
            {
                if (pair.first == entity)
                {
                    return pair.second;
                }
            }

            return entity;
        }
    };
} // namespace

TEST(PendingMap, MatchesTheLinearTableOnRandomOperations)
{
    for (std::uint32_t seed = 1; seed <= 64; ++seed)
    {
        std::mt19937 rng(seed);
        // Small key spaces force duplicate pending ids, a real named by several ids, and long
        // probe clusters; the large ones force growth and shrinking.
        const std::uint32_t keys = (seed % 4 == 0) ? 4u : 64u + seed * 37u;
        const std::uint32_t reals = (seed % 3 == 0) ? 3u : 64u + seed * 53u;
        auto pick = [&](std::uint32_t space, ecs::EntityIndex flag)
        {
            return ecs::Entity{flag | (1u + static_cast<ecs::EntityIndex>(rng() % space)),
                               static_cast<ecs::EntityGeneration>(rng() % 3u)};
        };
        LinearPending model;
        std::vector<std::pair<ecs::Entity, ecs::Entity>> table;

        for (int op = 0; op < 4000; ++op)
        {
            // Alternate note-heavy and forget-heavy phases.
            const std::uint32_t roll = rng() % 100u;
            const std::uint32_t notes = ((op / 1000) % 2 == 0) ? 70u : 20u;

            if (roll < notes)
            {
                const ecs::Entity pending = pick(keys, 0x80000000u);
                const ecs::Entity real = pick(reals, 0);
                model.pairs.push_back({pending, real});
                ecs::detail::pending_note(table, pending, real);
            }
            else if (roll < 98u)
            {
                const ecs::Entity real = pick(reals, 0);
                model.forget(real);
                ecs::detail::pending_forget(table, real);
            }
            else if (roll < 99u)
            {
                auto moved = std::move(table);
                table = std::move(moved);
            }
            else if (rng() % 8u == 0)
            {
                model.pairs.clear();
                table.clear();
            }

            for (int q = 0; q < 4; ++q)
            {
                const ecs::Entity pending = pick(keys, 0x80000000u);
                ASSERT_EQ(ecs::detail::pending_resolve(table, pending), model.resolve(pending))
                    << "seed " << seed << " op " << op;
            }
        }

        // Forgetting everything gives the memory back down to the minimum table.
        for (std::uint32_t real = 1; real <= reals; ++real)
        {
            for (ecs::EntityGeneration generation = 0; generation < 3; ++generation)
            {
                ecs::detail::pending_forget(table, ecs::Entity{real, generation});
            }
        }

        EXPECT_LE(table.size(), 33u) << "seed " << seed;
    }
}

TEST(PendingWorld, HeldAcrossFramesStillResolves)
{
    g_held_ids.clear();
    ecs::World world = make_world();
    ASSERT_EQ(world.register_component<PendPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<PendHold>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    ASSERT_EQ(g_held_ids.size(), 1u);
    const ecs::Entity pending = g_held_ids.front();
    EXPECT_TRUE(world.alive(pending));
    ASSERT_NE(world.get<PendPos>(pending), nullptr);
    EXPECT_EQ(world.get<PendPos>(pending)->v, 7);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(world.frame(), 2u);
    EXPECT_TRUE(world.alive(pending));
    ASSERT_NE(world.get<PendPos>(pending), nullptr);
    EXPECT_EQ(world.get<PendPos>(pending)->v, 7);

    ecs::Entity tweaked = pending;
    tweaked.generation += 1;
    EXPECT_FALSE(world.alive(tweaked));
    EXPECT_EQ(world.get<PendPos>(tweaked), nullptr);
}

TEST(PendingWorld, DestroyBatchDropsEveryPendingId)
{
    ecs::World world = make_world();
    ASSERT_EQ(world.register_component<PendPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<PendSeed>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity seed = world.create();
    ASSERT_EQ(world.add<PendSeed>(seed, {1}), ecs::EStatus::Ok);
    std::vector<ecs::Entity> created;
    world.query<const PendSeed>().each(
        [&](ecs::Entity, const PendSeed&)
        {
            for (int i = 0; i < 64; ++i)
            {
                const ecs::Entity entity = world.create();
                static_cast<void>(world.add<PendPos>(entity, {i}));
                created.push_back(entity);
            }
        });
    ASSERT_EQ(created.size(), 64u);

    for (ecs::Entity entity : created)
    {
        EXPECT_TRUE(world.alive(entity));
        ASSERT_NE(world.get<PendPos>(entity), nullptr);
    }

    for (ecs::Entity entity : created)
    {
        EXPECT_EQ(world.destroy(entity), ecs::EStatus::Ok);
    }

    EXPECT_EQ(world.living_count(), 1u);

    for (ecs::Entity entity : created)
    {
        EXPECT_FALSE(world.alive(entity));
        EXPECT_EQ(world.get<PendPos>(entity), nullptr);
    }

    const ecs::Entity recycled = world.create();
    ASSERT_EQ(world.add<PendPos>(recycled, {99}), ecs::EStatus::Ok);
    EXPECT_FALSE(world.alive(created.front()));
    EXPECT_EQ(world.get<PendPos>(created.front()), nullptr);
    ASSERT_NE(world.get<PendPos>(recycled), nullptr);
    EXPECT_EQ(world.get<PendPos>(recycled)->v, 99);
}

TEST(PendingWorld, CrossSystemAddResolvesTheOtherSystemsIds)
{
    g_held_ids.clear();
    ecs::World world = make_world();
    ASSERT_EQ(world.register_component<PendPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<PendExtra>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<PendSpawn>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<PendAttach>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    ASSERT_EQ(g_held_ids.size(), 32u);
    int sum = 0;

    for (ecs::Entity entity : g_held_ids)
    {
        EXPECT_TRUE(world.alive(entity));
        ASSERT_NE(world.get<PendExtra>(entity), nullptr);
        EXPECT_EQ(world.get<PendExtra>(entity)->v, 1);
        sum += world.get<PendExtra>(entity)->v;
    }

    EXPECT_EQ(sum, 32);
}

TEST(PendingWorld, ParallelEachMatchesAcrossThreadCounts)
{
    std::uint64_t one_hash = 0;
    std::uint64_t two_hash = 0;
    std::uint64_t eight_hash = 0;
    std::vector<int> one_values;
    std::vector<int> two_values;
    std::vector<int> eight_values;
    run_parallel(1, one_hash, one_values);
    run_parallel(2, two_hash, two_values);
    run_parallel(8, eight_hash, eight_values);
    EXPECT_EQ(two_hash, one_hash);
    EXPECT_EQ(eight_hash, one_hash);
    EXPECT_EQ(two_values, one_values);
    EXPECT_EQ(eight_values, one_values);
    EXPECT_EQ(one_values.size(), 256u);
}

TEST(PendingWorld, ResetClearsMoveKeepsAndLoadLeavesTheTable)
{
    g_held_ids.clear();
    ecs::World world = make_world();
    ASSERT_EQ(world.register_component<PendPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<PendHold>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    ASSERT_EQ(g_held_ids.size(), 1u);
    const ecs::Entity pending = g_held_ids.front();
    EXPECT_TRUE(world.alive(pending));
    const auto saved = world.save();
    ASSERT_TRUE(saved.has_value());
    std::vector<std::byte> corrupt = saved.value();
    ASSERT_FALSE(corrupt.empty());
    corrupt[0] ^= std::byte{0xFF};
    EXPECT_NE(world.load(corrupt), ecs::EStatus::Ok);
    EXPECT_TRUE(world.alive(pending));
    ASSERT_NE(world.get<PendPos>(pending), nullptr);
    EXPECT_EQ(world.load(saved.value(), ecs::ELoadMode::Append), ecs::EStatus::Ok);
    EXPECT_TRUE(world.alive(pending));
    ASSERT_NE(world.get<PendPos>(pending), nullptr);
    EXPECT_EQ(world.get<PendPos>(pending)->v, 7);

    ecs::World moved = std::move(world);
    EXPECT_TRUE(moved.alive(pending));
    ASSERT_NE(moved.get<PendPos>(pending), nullptr);
    EXPECT_EQ(moved.get<PendPos>(pending)->v, 7);
    ecs::World assigned = make_world();
    ASSERT_EQ(assigned.register_component<PendPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(assigned.build(), ecs::EStatus::Ok);
    assigned = std::move(moved);
    EXPECT_TRUE(assigned.alive(pending));
    EXPECT_EQ(assigned.get<PendPos>(pending)->v, 7);
    ASSERT_EQ(assigned.reset(), ecs::EStatus::Ok);
    EXPECT_FALSE(assigned.alive(pending));
    EXPECT_EQ(assigned.get<PendPos>(pending), nullptr);
    const ecs::Entity again = assigned.create();
    ASSERT_FALSE(again.is_null());
    EXPECT_FALSE(assigned.alive(pending));
}

TEST(PendingWorld, SamePendingIdFromTwoBuffersKeepsTheOldest)
{
    ecs::World world = make_world();
    ASSERT_EQ(world.register_component<PendPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<PendExtra>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<PendSeed>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    g_observer_pending = ecs::kNullEntity;
    const auto watch = world.observer<ecs::OnAdded<PendPos>>(
        [&](ecs::Entity, const PendPos&)
        {
            if (!g_observer_pending.is_null())
            {
                return;
            }

            g_observer_pending = world.create();
            static_cast<void>(world.add<PendExtra>(g_observer_pending, {3}));
        });
    ASSERT_TRUE(watch.has_value());
    const ecs::Entity seed = world.create();
    ASSERT_EQ(world.add<PendSeed>(seed, {1}), ecs::EStatus::Ok);
    ecs::Entity pending{};
    world.query<const PendSeed>().each(
        [&](ecs::Entity, const PendSeed&)
        {
            pending = world.create();
            static_cast<void>(world.add<PendPos>(pending, {1}));
        });
    ASSERT_FALSE(pending.is_null());
    ASSERT_EQ(pending, g_observer_pending);
    EXPECT_TRUE(world.has<PendPos>(pending));
    EXPECT_FALSE(world.has<PendExtra>(pending));
    EXPECT_EQ(world.destroy(pending), ecs::EStatus::Ok);
    EXPECT_TRUE(world.alive(pending));
    EXPECT_FALSE(world.has<PendPos>(pending));
    EXPECT_TRUE(world.has<PendExtra>(pending));
}

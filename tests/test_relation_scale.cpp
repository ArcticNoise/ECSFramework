#include "testing.hpp"

#include <ecs/OnRelationRemoved.hpp>
#include <ecs/World.hpp>
#include <ecs/WorldConfig.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <random>
#include <vector>

#if defined(__GLIBC__)
#include <malloc.h>
#endif

struct ScalePos
{
    int value;
};
ECS_COMPONENT(ScalePos);

struct ScaleLink
{
};
ECS_RELATION(ScaleLink);

struct ScaleChild
{
};
ECS_RELATION_CHILD(ScaleChild);

namespace
{
    ecs::World make_world(ecs::EntityIndex max_entities)
    {
        ecs::WorldConfig config{};
        config.thread_count = 1;
        config.max_entities = max_entities;
        ecs::World world{config};
        EXPECT_EQ(world.register_component<ScalePos>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_relation<ScaleLink>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_relation<ScaleChild>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.build(), ecs::EStatus::Ok);
        return world;
    }

    std::vector<ecs::Entity> fill(ecs::World& world, int count)
    {
        std::vector<ecs::Entity> entities;
        entities.reserve(static_cast<std::size_t>(count));

        for (int i = 0; i < count; ++i)
        {
            const ecs::Entity entity = world.create();
            EXPECT_FALSE(entity.is_null());
            EXPECT_EQ(world.add<ScalePos>(entity, {i}), ecs::EStatus::Ok);
            entities.push_back(entity);
        }

        return entities;
    }

    double millis_since(std::chrono::steady_clock::time_point start)
    {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
            .count();
    }

    double remove_ascending(int count)
    {
        ecs::World world = make_world(static_cast<ecs::EntityIndex>(count) + 8);
        const std::vector<ecs::Entity> entities = fill(world, count);

        for (int i = 0; i < count; ++i)
        {
            EXPECT_EQ(world.add_relation<ScaleLink>(entities[static_cast<std::size_t>(i)],
                                                    entities[static_cast<std::size_t>(i)]),
                      ecs::EStatus::Ok);
        }

        const auto start = std::chrono::steady_clock::now();

        for (int i = 0; i < count; ++i)
        {
            EXPECT_EQ(world.remove_relation<ScaleLink>(entities[static_cast<std::size_t>(i)],
                                                       entities[static_cast<std::size_t>(i)]),
                      ecs::EStatus::Ok);
        }

        return millis_since(start);
    }

    double destroy_chain(int count)
    {
        ecs::World world = make_world(static_cast<ecs::EntityIndex>(count) + 8);
        const std::vector<ecs::Entity> entities = fill(world, count);

        for (int i = 1; i < count; ++i)
        {
            EXPECT_EQ(world.add_relation<ScaleChild>(entities[static_cast<std::size_t>(i)],
                                                     entities[static_cast<std::size_t>(i - 1)]),
                      ecs::EStatus::Ok);
        }

        const auto start = std::chrono::steady_clock::now();
        EXPECT_EQ(world.destroy(entities.front()), ecs::EStatus::Ok);
        const double elapsed = millis_since(start);
        EXPECT_EQ(world.living_count(), 0u);
        return elapsed;
    }
} // namespace

TEST(RelationScale, ChainOfOneMillionDestroysWithoutOverflow)
{
    const double elapsed = destroy_chain(1000000);
    EXPECT_LT(elapsed, 60000.0);
}

TEST(RelationScale, RemovalAndDestroyStayNearLinear)
{
    const int sizes[] = {1000, 10000, 100000};
    double previous_remove = 0.0;
    double previous_chain = 0.0;

    for (int size : sizes)
    {
        const double removed = remove_ascending(size);
        const double chain = destroy_chain(size);

        if (previous_remove > 0.0)
        {
            EXPECT_LT(removed, previous_remove * 40.0) << size;
            EXPECT_LT(chain, previous_chain * 40.0) << size;
        }

        previous_remove = std::max(removed, 0.01);
        previous_chain = std::max(chain, 0.01);
    }
}

double fan_out(int count)
{
    ecs::World world = make_world(static_cast<ecs::EntityIndex>(count) + 8);
    const std::vector<ecs::Entity> entities = fill(world, count + 1);
    const auto start = std::chrono::steady_clock::now();

    for (int i = 1; i <= count; ++i)
    {
        EXPECT_EQ(
            world.add_relation<ScaleLink>(entities.front(), entities[static_cast<std::size_t>(i)]),
            ecs::EStatus::Ok);
    }

    const double added = millis_since(start);
    const auto destroy_at = std::chrono::steady_clock::now();
    EXPECT_EQ(world.destroy(entities.front()), ecs::EStatus::Ok);
    const double destroyed = millis_since(destroy_at);
    EXPECT_FALSE(world.alive(entities.front()));
    EXPECT_EQ(world.living_count(), static_cast<ecs::EntityIndex>(count));
    return std::max(added, destroyed);
}

TEST(RelationScale, FanOutAddAndDestroyStayNearLinear)
{
    const int sizes[] = {1000, 10000, 100000};
    double previous = 0.0;

    for (int size : sizes)
    {
        const double elapsed = fan_out(size);

        if (previous > 0.0)
        {
            EXPECT_LT(elapsed, previous * 40.0) << size;
        }

        previous = std::max(elapsed, 0.01);
    }
}

TEST(RelationScale, FanOutPastObserverCeilingStillDestroys)
{
    constexpr int count = 1000001;
    ecs::World world = make_world(static_cast<ecs::EntityIndex>(count) + 8);
    const ecs::Entity source = world.create();
    ASSERT_FALSE(source.is_null());

    for (int i = 0; i < count; ++i)
    {
        const ecs::Entity target = world.create();
        ASSERT_FALSE(target.is_null());
        ASSERT_EQ(world.add_relation<ScaleLink>(source, target), ecs::EStatus::Ok);
    }

    EXPECT_EQ(world.destroy(source), ecs::EStatus::Ok);
    EXPECT_FALSE(world.alive(source));
    EXPECT_EQ(world.living_count(), static_cast<ecs::EntityIndex>(count));
    int left = 0;
    world.each_relation<ScaleLink>(
        [&](ecs::Entity, ecs::Entity)
        {
            ++left;
        });
    EXPECT_EQ(left, 0);
}

TEST(RelationObs, ReaddDuringDestroyDoesNotKeepTarget)
{
    ecs::World world = make_world(32);
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    int callbacks = 0;
    ASSERT_TRUE(world
                    .observer<ecs::OnRelationRemoved<ScaleLink>>(
                        [&](ecs::Entity from, ecs::Entity to)
                        {
                            ++callbacks;
                            EXPECT_EQ(world.add_relation<ScaleLink>(from, to),
                                      ecs::EStatus::InvalidEntity);
                        })
                    .has_value());
    ASSERT_EQ(world.add_relation<ScaleLink>(source, target), ecs::EStatus::Ok);
    ASSERT_EQ(world.destroy(target), ecs::EStatus::Ok);
    EXPECT_LT(callbacks, 10);
    EXPECT_FALSE(world.alive(target));
    EXPECT_FALSE(world.has_relation<ScaleLink>(source, target));
    EXPECT_EQ(world.living_count(), 1u);
}

TEST(RelationScale, CachedPageDoesNotReviveARemovedPair)
{
    ecs::World world = make_world(256);
    const std::vector<ecs::Entity> entities = fill(world, 130);
    const ecs::Entity low = entities[1];
    const ecs::Entity high = entities[70];
    ASSERT_EQ(world.add_relation<ScaleLink>(low, low), ecs::EStatus::Ok);
    ASSERT_EQ(world.remove_relation<ScaleLink>(low, low), ecs::EStatus::Ok);
    EXPECT_FALSE(world.has_relation<ScaleLink>(low, low));
    ASSERT_EQ(world.add_relation<ScaleLink>(high, low), ecs::EStatus::Ok);
    EXPECT_FALSE(world.has_relation<ScaleLink>(low, low));
    EXPECT_TRUE(world.has_relation<ScaleLink>(high, low));
    int left = 0;
    world.each_relation<ScaleLink>(
        [&](ecs::Entity, ecs::Entity)
        {
            ++left;
        });
    EXPECT_EQ(left, 1);
    ASSERT_EQ(world.remove_relation<ScaleLink>(high, low), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<ScaleLink>(low, high), ecs::EStatus::Ok);
    EXPECT_TRUE(world.has_relation<ScaleLink>(low, high));
    EXPECT_FALSE(world.has_relation<ScaleLink>(high, low));
    EXPECT_FALSE(world.has_relation<ScaleLink>(low, low));
    left = 0;
    world.each_relation<ScaleLink>(
        [&](ecs::Entity source, ecs::Entity target)
        {
            ++left;
            EXPECT_EQ(source, low);
            EXPECT_EQ(target, high);
        });
    EXPECT_EQ(left, 1);
}

TEST(RelationScale, EmptyPagesAreReleased)
{
#if defined(__GLIBC__)
    constexpr int stride = 64;
    constexpr int pages = 4096;
    constexpr int count = stride * pages;
    ecs::World world = make_world(static_cast<ecs::EntityIndex>(count) + 8);
    std::vector<ecs::Entity> entities = fill(world, count);
    const struct mallinfo2 before = mallinfo2();

    for (int index = stride; index < count; index += stride)
    {
        ASSERT_EQ(world.add_relation<ScaleLink>(entities[static_cast<std::size_t>(index)],
                                                entities[static_cast<std::size_t>(index)]),
                  ecs::EStatus::Ok);
    }

    const struct mallinfo2 linked = mallinfo2();
    const long grew = static_cast<long>(linked.uordblks - before.uordblks);

    for (int index = stride; index < count; index += stride)
    {
        ASSERT_EQ(world.remove_relation<ScaleLink>(entities[static_cast<std::size_t>(index)],
                                                   entities[static_cast<std::size_t>(index)]),
                  ecs::EStatus::Ok);
    }

    const struct mallinfo2 after = mallinfo2();
    const long kept = static_cast<long>(after.uordblks - before.uordblks);
    int left = 0;
    world.each_relation<ScaleLink>(
        [&](ecs::Entity, ecs::Entity)
        {
            ++left;
        });
    EXPECT_EQ(left, 0);

    if (grew > 0)
    {
        EXPECT_GT(grew, 1000000L);
        EXPECT_LT(kept, grew / 10);
        EXPECT_LT(kept, 200000L);
    }

#else
    GTEST_SKIP() << "measures heap use with mallinfo2, which is glibc-only";
#endif
}

TEST(RelationScale, SlotTableGrowsWithLiveDegree)
{
    constexpr int count = 64;
    ecs::World world = make_world(static_cast<ecs::EntityIndex>(count) + 8);
    const ecs::Entity source = world.create();
    ASSERT_FALSE(source.is_null());

    for (int i = 0; i < count; ++i)
    {
        const ecs::Entity target = world.create();
        ASSERT_EQ(world.add_relation<ScaleLink>(source, target), ecs::EStatus::Ok);
    }

    const std::size_t cap = ecs::testing::relation_slot_capacity<ScaleLink>(world, source);
    EXPECT_GE(cap, static_cast<std::size_t>(count) * 2u);
    EXPECT_LT(cap, static_cast<std::size_t>(count) * 4u);
}

TEST(RelationScale, SlotTableStaysSizedToDegree)
{
    constexpr int count = 1000000;
    ecs::World world = make_world(static_cast<ecs::EntityIndex>(count) + 8);
    const ecs::Entity source = world.create();
    ASSERT_FALSE(source.is_null());
    ecs::Entity last{};

    for (int i = 0; i < count; ++i)
    {
        const ecs::Entity target = world.create();
        ASSERT_EQ(world.add_relation<ScaleLink>(source, target), ecs::EStatus::Ok);
        ASSERT_EQ(world.remove_relation<ScaleLink>(source, target), ecs::EStatus::Ok);
        last = target;
    }

    ASSERT_EQ(world.add_relation<ScaleLink>(source, last), ecs::EStatus::Ok);
    const std::size_t cap = ecs::testing::relation_slot_capacity<ScaleLink>(world, source);
    EXPECT_GE(cap, 2u);
    EXPECT_LE(cap, 8u);
    EXPECT_TRUE(world.has_relation<ScaleLink>(source, last));
}

TEST(RelationScale, HighIndexChurnDoesNotRebuildThePageIndex)
{
    auto churn_ns = [](int count) -> double
    {
        ecs::World world = make_world(static_cast<ecs::EntityIndex>(count) + 8);
        const std::vector<ecs::Entity> entities = fill(world, count);
        const ecs::Entity entity = entities.back();
        EXPECT_EQ(world.add_relation<ScaleLink>(entity, entity), ecs::EStatus::Ok);
        EXPECT_EQ(world.remove_relation<ScaleLink>(entity, entity), ecs::EStatus::Ok);
        constexpr int iterations = 2000;
        const auto start = std::chrono::steady_clock::now();

        for (int i = 0; i < iterations; ++i)
        {
            EXPECT_EQ(world.add_relation<ScaleLink>(entity, entity), ecs::EStatus::Ok);
            EXPECT_EQ(world.remove_relation<ScaleLink>(entity, entity), ecs::EStatus::Ok);
        }

        const double nanos =
            std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start)
                .count();
        return nanos / static_cast<double>(iterations * 2);
    };

    const double at_1k = churn_ns(1000);
    const double at_100k = churn_ns(100000);
    const double at_1m = churn_ns(1000000);
    EXPECT_LT(at_100k, std::max(at_1k, 50.0) * 8.0);
    EXPECT_LT(at_1m, std::max(at_1k, 50.0) * 8.0);
}

TEST(RelationScale, MassUnlinkReturnsToIdleBound)
{
    constexpr int count = 100000;
    constexpr std::size_t idle_slack = 64 * 1024;

    for (int shape = 0; shape < 2; ++shape)
    {
        const bool fan_out = shape == 0;
        ecs::World world = make_world(static_cast<ecs::EntityIndex>(count) + 8);
        const std::vector<ecs::Entity> entities = fill(world, count);
        const std::size_t empty = ecs::testing::relation_retained_bytes(world);

        for (int index = 1; index < count; ++index)
        {
            const ecs::Entity source =
                fan_out ? entities[0] : entities[static_cast<std::size_t>(index)];
            const ecs::Entity target =
                fan_out ? entities[static_cast<std::size_t>(index)] : entities[0];
            ASSERT_EQ(world.add_relation<ScaleLink>(source, target), ecs::EStatus::Ok);
        }

        const std::size_t linked = ecs::testing::relation_retained_bytes(world);
        ASSERT_GT(linked, empty + 1000000);

        for (int index = 1; index < count; ++index)
        {
            const ecs::Entity source =
                fan_out ? entities[0] : entities[static_cast<std::size_t>(index)];
            const ecs::Entity target =
                fan_out ? entities[static_cast<std::size_t>(index)] : entities[0];
            ASSERT_EQ(world.remove_relation<ScaleLink>(source, target), ecs::EStatus::Ok);
        }

        const std::size_t unlinked = ecs::testing::relation_retained_bytes(world);
        EXPECT_LT(unlinked, empty + idle_slack);

        for (int index = 1; index < count; ++index)
        {
            const ecs::Entity source =
                fan_out ? entities[0] : entities[static_cast<std::size_t>(index)];
            const ecs::Entity target =
                fan_out ? entities[static_cast<std::size_t>(index)] : entities[0];
            ASSERT_EQ(world.add_relation<ScaleLink>(source, target), ecs::EStatus::Ok);
        }

        int seen = 0;
        world.each_relation<ScaleLink>(
            [&](ecs::Entity, ecs::Entity)
            {
                ++seen;
            });
        EXPECT_EQ(seen, count - 1);

        for (int index = 1; index < count; ++index)
        {
            const ecs::Entity source =
                fan_out ? entities[0] : entities[static_cast<std::size_t>(index)];
            const ecs::Entity target =
                fan_out ? entities[static_cast<std::size_t>(index)] : entities[0];
            ASSERT_EQ(world.remove_relation<ScaleLink>(source, target), ecs::EStatus::Ok);
        }

        EXPECT_LT(ecs::testing::relation_retained_bytes(world), empty + idle_slack);
        EXPECT_FALSE(world.has_relation<ScaleLink>(entities[0], entities[1]));
    }
}

TEST(RelationScale, WarmedDegreeEightDoesNotAllocate)
{
    constexpr int degree = 8;
    ecs::World world = make_world(32);
    const ecs::Entity source = world.create();
    ASSERT_FALSE(source.is_null());
    std::vector<ecs::Entity> targets;
    targets.reserve(static_cast<std::size_t>(degree));

    for (int i = 0; i < degree; ++i)
    {
        const ecs::Entity target = world.create();
        ASSERT_FALSE(target.is_null());
        targets.push_back(target);
    }

    for (int pass = 0; pass < 2; ++pass)
    {
        for (ecs::Entity target : targets)
        {
            ASSERT_EQ(world.add_relation<ScaleLink>(source, target), ecs::EStatus::Ok);
        }

        for (ecs::Entity target : targets)
        {
            ASSERT_EQ(world.remove_relation<ScaleLink>(source, target), ecs::EStatus::Ok);
        }
    }

    const std::size_t bytes = ecs::testing::relation_retained_bytes(world);
    const std::size_t map = ecs::testing::relation_slot_capacity<ScaleLink>(world, source);
    const std::size_t links = ecs::testing::relation_link_capacity<ScaleLink>(world, source);
    EXPECT_GE(map, 16u);
    EXPECT_GE(links, static_cast<std::size_t>(degree));

    for (ecs::Entity target : targets)
    {
        ASSERT_EQ(world.add_relation<ScaleLink>(source, target), ecs::EStatus::Ok);
        EXPECT_EQ(ecs::testing::relation_slot_capacity<ScaleLink>(world, source), map);
        EXPECT_EQ(ecs::testing::relation_link_capacity<ScaleLink>(world, source), links);
    }

    for (ecs::Entity target : targets)
    {
        ASSERT_EQ(world.remove_relation<ScaleLink>(source, target), ecs::EStatus::Ok);
        EXPECT_EQ(ecs::testing::relation_slot_capacity<ScaleLink>(world, source), map);
        EXPECT_EQ(ecs::testing::relation_link_capacity<ScaleLink>(world, source), links);
    }

    EXPECT_EQ(ecs::testing::relation_retained_bytes(world), bytes);

    for (ecs::Entity target : targets)
    {
        ASSERT_EQ(world.add_relation<ScaleLink>(source, target), ecs::EStatus::Ok);
    }

    int seen = 0;
    world.each_relation<ScaleLink>(
        [&](ecs::Entity, ecs::Entity)
        {
            ++seen;
        });
    EXPECT_EQ(seen, degree);
}

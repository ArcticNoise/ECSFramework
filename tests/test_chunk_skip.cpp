#include <ecs/ecs.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <vector>

struct SkipPos
{
    float x;
    float y;
    float z;
};
ECS_COMPONENT(SkipPos);

struct SkipVel
{
    float x;
    float y;
    float z;
};
ECS_COMPONENT(SkipVel);

namespace
{
    ecs::World make_world(std::uint32_t chunk_bytes)
    {
        ecs::WorldConfig config{};
        config.chunk_bytes = chunk_bytes;
        ecs::World world{config};
        world.register_component<SkipPos>();
        world.register_component<SkipVel>();
        world.build();
        return world;
    }

    std::vector<ecs::Entity> spawn(ecs::World& world, int count)
    {
        std::vector<ecs::Entity> entities;
        entities.reserve(static_cast<std::size_t>(count));

        for (int i = 0; i < count; ++i)
        {
            const ecs::Entity entity = world.create();
            EXPECT_EQ(world.add<SkipPos>(entity, {static_cast<float>(i), 0.f, 0.f}),
                      ecs::EStatus::Ok);
            entities.push_back(entity);
        }

        return entities;
    }

    std::vector<ecs::Entity> changed_entities(ecs::World& world)
    {
        std::vector<ecs::Entity> seen;
        world.query<ecs::Changed<const SkipPos>>().each(
            [&](ecs::Entity entity, const SkipPos&)
            {
                seen.push_back(entity);
            });
        return seen;
    }

    void expect_entities(std::vector<ecs::Entity> got, std::vector<ecs::Entity> want)
    {
        std::sort(got.begin(), got.end());
        std::sort(want.begin(), want.end());
        EXPECT_EQ(got, want);
    }

    std::vector<float> changed_runs(ecs::World& world)
    {
        std::vector<float> values;
        world.query<ecs::Changed<const SkipPos>>().each_chunk(
            [&](std::uint32_t count, ecs::ColumnSpan<const SkipPos> positions)
            {
                for (std::uint32_t i = 0; i < count; ++i)
                {
                    values.push_back(positions[i].x);
                }
            });
        return values;
    }
} // namespace

TEST(ChunkSkip, CleanChunksYieldNothing)
{
    ecs::World world = make_world(64);
    const std::vector<ecs::Entity> entities = spawn(world, 40);
    EXPECT_EQ(world.query<ecs::Changed<const SkipPos>>().count(), 0u);
    EXPECT_TRUE(changed_entities(world).empty());
    EXPECT_TRUE(changed_runs(world).empty());
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(world.query<ecs::Added<const SkipPos>>().count(), 0u);
    EXPECT_EQ(world.query<ecs::Changed<const SkipPos>>().count(), 0u);
    EXPECT_EQ(entities.size(), 40u);
}

TEST(ChunkSkip, MixedChunksYieldOnlyMarkedRows)
{
    ecs::World world = make_world(64);
    const std::vector<ecs::Entity> entities = spawn(world, 40);
    std::vector<ecs::Entity> marked;
    std::vector<float> marked_x;

    for (int i = 0; i < 40; ++i)
    {
        if ((i % 2) != 0)
        {
            continue;
        }

        ASSERT_EQ(world.set<SkipPos>(entities[static_cast<std::size_t>(i)],
                                     {static_cast<float>(1000 + i), 1.f, 0.f}),
                  ecs::EStatus::Ok);
        marked.push_back(entities[static_cast<std::size_t>(i)]);
        marked_x.push_back(static_cast<float>(1000 + i));
    }

    EXPECT_EQ(world.query<ecs::Changed<const SkipPos>>().count(), marked.size());
    EXPECT_EQ(changed_entities(world), marked);
    EXPECT_EQ(changed_runs(world), marked_x);
    EXPECT_EQ(world.query<ecs::Added<const SkipPos>>().count(), entities.size());
}

TEST(ChunkSkip, SetEachSpanAndAddRecordMarks)
{
    ecs::World set_world = make_world(64);
    const ecs::Entity entity = set_world.create();
    ASSERT_EQ(set_world.add<SkipPos>(entity, {1.f, 2.f, 3.f}), ecs::EStatus::Ok);
    EXPECT_EQ(set_world.query<ecs::Changed<const SkipPos>>().count(), 0u);
    EXPECT_EQ(set_world.query<ecs::Added<const SkipPos>>().count(), 1u);
    ASSERT_EQ(set_world.set<SkipPos>(entity, {4.f, 5.f, 6.f}), ecs::EStatus::Ok);
    EXPECT_EQ(set_world.query<ecs::Changed<const SkipPos>>().count(), 1u);
    EXPECT_EQ(set_world.query<ecs::Added<const SkipPos>>().count(), 1u);
    ASSERT_EQ(set_world.set<SkipPos>(entity, {7.f, 5.f, 6.f}), ecs::EStatus::Ok);
    EXPECT_EQ(set_world.query<ecs::Changed<const SkipPos>>().count(), 1u);

    ecs::World each_world = make_world(64);
    const std::vector<ecs::Entity> each_entities = spawn(each_world, 30);
    EXPECT_EQ(each_world.query<ecs::Changed<const SkipPos>>().count(), 0u);
    each_world.query<SkipPos>().each(
        [](ecs::Entity, SkipPos& position)
        {
            position.x += 1.f;
        });
    EXPECT_EQ(each_world.query<ecs::Changed<const SkipPos>>().count(), each_entities.size());
    EXPECT_EQ(changed_entities(each_world), each_entities);

    ecs::World span_world = make_world(64);
    const std::vector<ecs::Entity> span_entities = spawn(span_world, 30);
    span_world.query<SkipPos>().each_chunk(
        [](std::uint32_t count, ecs::ColumnSpan<SkipPos> positions)
        {
            for (std::uint32_t i = 0; i < count; ++i)
            {
                positions[i].y += 1.f;
            }
        });
    EXPECT_EQ(span_world.query<ecs::Changed<const SkipPos>>().count(), span_entities.size());
    EXPECT_EQ(changed_entities(span_world), span_entities);
    EXPECT_EQ(span_world.query<ecs::Added<const SkipPos>>().count(), span_entities.size());

    ecs::World add_world = make_world(64);
    const std::vector<ecs::Entity> added = spawn(add_world, 12);
    EXPECT_EQ(add_world.query<ecs::Added<const SkipPos>>().count(), added.size());
    EXPECT_EQ(add_world.query<ecs::Changed<const SkipPos>>().count(), 0u);
    std::vector<ecs::Entity> added_seen;
    add_world.query<ecs::Added<const SkipPos>>().each(
        [&](ecs::Entity id, const SkipPos&)
        {
            added_seen.push_back(id);
        });
    EXPECT_EQ(added_seen, added);
}

TEST(ChunkSkip, UpdateClearsMarksAndLaterWritesCountAgain)
{
    ecs::World world = make_world(64);
    const std::vector<ecs::Entity> entities = spawn(world, 16);
    ASSERT_EQ(world.set<SkipPos>(entities[3], {9.f, 0.f, 0.f}), ecs::EStatus::Ok);
    EXPECT_EQ(world.query<ecs::Changed<const SkipPos>>().count(), 1u);
    EXPECT_EQ(world.query<ecs::Added<const SkipPos>>().count(), entities.size());
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(world.query<ecs::Changed<const SkipPos>>().count(), 0u);
    EXPECT_EQ(world.query<ecs::Added<const SkipPos>>().count(), 0u);
    EXPECT_TRUE(changed_runs(world).empty());
    ASSERT_EQ(world.set<SkipPos>(entities[3], {10.f, 0.f, 0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<SkipVel>(entities[4], {1.f, 0.f, 0.f}), ecs::EStatus::Ok);
    EXPECT_EQ(changed_entities(world), std::vector<ecs::Entity>{entities[3]});
    EXPECT_EQ(world.query<ecs::Added<const SkipVel>>().count(), 1u);
    EXPECT_EQ(world.query<ecs::Added<const SkipPos>>().count(), 0u);
}

TEST(ChunkSkip, MultipleChangedTermsAreConjunction)
{
    ecs::World world = make_world(64);
    const std::vector<ecs::Entity> entities = spawn(world, 6);

    for (ecs::Entity entity : entities)
    {
        ASSERT_EQ(world.add<SkipVel>(entity, {1.f, 0.f, 0.f}), ecs::EStatus::Ok);
    }

    ASSERT_EQ(world.set<SkipPos>(entities[0], {1.f, 0.f, 0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.set<SkipPos>(entities[1], {1.f, 0.f, 0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.set<SkipVel>(entities[1], {2.f, 0.f, 0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.set<SkipVel>(entities[2], {2.f, 0.f, 0.f}), ecs::EStatus::Ok);
    std::vector<ecs::Entity> both;
    world.query<ecs::Changed<const SkipPos>, ecs::Changed<const SkipVel>>().each(
        [&](ecs::Entity entity, const SkipPos&, const SkipVel&)
        {
            both.push_back(entity);
        });
    ASSERT_EQ(both.size(), 1u);
    EXPECT_EQ(both[0], entities[1]);
    EXPECT_EQ((world.query<ecs::Changed<const SkipPos>, ecs::Changed<const SkipVel>>().count()),
              1u);
    EXPECT_EQ(world.query<ecs::Changed<const SkipPos>>().count(), 2u);
    EXPECT_EQ(world.query<ecs::Changed<const SkipVel>>().count(), 2u);
}

TEST(ChunkSkip, ChangedAndAddedAreConjunction)
{
    ecs::World world = make_world(64);
    const ecs::Entity added_only = world.create();
    const ecs::Entity both = world.create();
    ASSERT_EQ(world.add<SkipPos>(added_only, {1.f, 0.f, 0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<SkipPos>(both, {2.f, 0.f, 0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.set<SkipPos>(both, {3.f, 0.f, 0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<SkipVel>(both, {1.f, 0.f, 0.f}), ecs::EStatus::Ok);
    std::vector<ecs::Entity> pos_both;
    world.query<ecs::Changed<const SkipPos>, ecs::Added<const SkipPos>>().each(
        [&](ecs::Entity entity, const SkipPos&, const SkipPos&)
        {
            pos_both.push_back(entity);
        });
    ASSERT_EQ(pos_both.size(), 1u);
    EXPECT_EQ(pos_both[0], both);
    std::vector<ecs::Entity> pos_changed_vel_added;
    world.query<ecs::Changed<const SkipPos>, ecs::Added<const SkipVel>>().each(
        [&](ecs::Entity entity, const SkipPos&, const SkipVel&)
        {
            pos_changed_vel_added.push_back(entity);
        });
    ASSERT_EQ(pos_changed_vel_added.size(), 1u);
    EXPECT_EQ(pos_changed_vel_added[0], both);
    EXPECT_EQ(world.query<ecs::Changed<const SkipPos>>().count(), 1u);
    EXPECT_EQ(world.query<ecs::Added<const SkipPos>>().count(), 2u);
    EXPECT_EQ(world.query<ecs::Added<const SkipVel>>().count(), 1u);
    EXPECT_EQ(world.query<ecs::Changed<const SkipVel>>().count(), 0u);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    ASSERT_EQ(world.set<SkipPos>(added_only, {4.f, 0.f, 0.f}), ecs::EStatus::Ok);
    EXPECT_EQ(changed_entities(world), (std::vector<ecs::Entity>{added_only}));
    EXPECT_EQ(world.query<ecs::Added<const SkipPos>>().count(), 0u);
    EXPECT_EQ((world.query<ecs::Changed<const SkipPos>, ecs::Added<const SkipPos>>().count()), 0u);
}

TEST(ChunkSkip, MovesKeepMarkedRowsAcrossChunks)
{
    ecs::World world = make_world(64);
    const std::vector<ecs::Entity> entities = spawn(world, 40);
    const ecs::Entity first = entities[0];
    const ecs::Entity second = entities[1];
    const ecs::Entity middle = entities[20];
    const ecs::Entity last = entities[39];
    ASSERT_EQ(world.set<SkipPos>(first, {10.f, 0.f, 0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.set<SkipPos>(second, {11.f, 0.f, 0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.set<SkipPos>(middle, {12.f, 0.f, 0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.set<SkipPos>(last, {13.f, 0.f, 0.f}), ecs::EStatus::Ok);

    for (int i = 2; i < 20; ++i)
    {
        ASSERT_EQ(world.destroy(entities[static_cast<std::size_t>(i)]), ecs::EStatus::Ok);
    }

    EXPECT_EQ(changed_entities(world), (std::vector<ecs::Entity>{first, second, middle, last}));
    ASSERT_EQ(world.destroy(first), ecs::EStatus::Ok);
    EXPECT_EQ(changed_entities(world), (std::vector<ecs::Entity>{second, middle, last}));
    ASSERT_EQ(world.add<SkipVel>(middle, {1.f, 0.f, 0.f}), ecs::EStatus::Ok);
    expect_entities(changed_entities(world), {second, middle, last});
    EXPECT_EQ(world.query<ecs::Added<const SkipVel>>().count(), 1u);
    EXPECT_EQ((world.query<ecs::Changed<const SkipPos>, ecs::Added<const SkipVel>>().count()), 1u);
    ASSERT_EQ(world.remove<SkipVel>(middle), ecs::EStatus::Ok);
    expect_entities(changed_entities(world), {second, middle, last});
    EXPECT_EQ(world.query<ecs::Added<const SkipVel>>().count(), 0u);
    ASSERT_EQ(world.add<SkipVel>(last, {2.f, 0.f, 0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.destroy(second), ecs::EStatus::Ok);
    expect_entities(changed_entities(world), {middle, last});
    EXPECT_EQ(world.query<ecs::Changed<const SkipPos>>().count(), 2u);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(world.query<ecs::Changed<const SkipPos>>().count(), 0u);
    EXPECT_EQ(world.query<ecs::Added<const SkipPos>>().count(), 0u);
    EXPECT_EQ(world.query<ecs::Added<const SkipVel>>().count(), 0u);
    ASSERT_EQ(world.set<SkipPos>(last, {14.f, 0.f, 0.f}), ecs::EStatus::Ok);
    EXPECT_EQ(changed_entities(world), (std::vector<ecs::Entity>{last}));
}

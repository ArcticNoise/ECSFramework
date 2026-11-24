#include <ecs/ecs.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

struct RunPos
{
    int id;
    float x;
};
ECS_COMPONENT(RunPos);

struct RunTag
{
};
ECS_COMPONENT(RunTag);

namespace
{
    ecs::World make_world(std::uint32_t threads = 1)
    {
        ecs::WorldConfig config{};
        config.chunk_bytes = 1024;
        config.thread_count = threads;
        ecs::World world{config};
        EXPECT_EQ(world.register_component<RunPos>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_component<RunTag>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.build(), ecs::EStatus::Ok);
        return world;
    }

    std::vector<ecs::Entity> add_positions(ecs::World& world, int count)
    {
        std::vector<ecs::Entity> entities;

        for (int i = 0; i < count; ++i)
        {
            const ecs::Entity entity = world.create();
            EXPECT_EQ(world.add<RunPos>(entity, {i, 0.f}), ecs::EStatus::Ok);
            entities.push_back(entity);
        }

        return entities;
    }

    // Entity seen for each id, in visit order.
    template <typename Query>
    std::vector<std::pair<int, ecs::Entity>> visit(Query query)
    {
        std::vector<std::pair<int, ecs::Entity>> seen;
        query.each_chunk(
            [&](std::uint32_t count,
                const ecs::Entity* entities,
                ecs::ColumnSpan<const RunPos> column)
            {
                EXPECT_EQ(column.size(), count);

                for (std::uint32_t i = 0; i < count; ++i)
                {
                    seen.emplace_back(column[i].id, entities[i]);
                }
            });
        return seen;
    }
} // namespace

TEST(ChunkEntities, EachRowGetsItsEntityAcrossChunks)
{
    ecs::World world = make_world();
    const std::vector<ecs::Entity> entities = add_positions(world, 300);
    const auto seen = visit(world.query<const RunPos>());
    ASSERT_EQ(seen.size(), entities.size());

    for (const auto& [id, entity] : seen)
    {
        EXPECT_EQ(entity, entities[static_cast<std::size_t>(id)]);
    }
}

TEST(ChunkEntities, PlainShapesStayUnchanged)
{
    ecs::World world = make_world();
    add_positions(world, 3);
    std::size_t spans = 0;
    std::uint32_t rows = 0;
    world.query<const RunPos>().each_chunk(
        [&](std::uint32_t count, [[maybe_unused]] auto&&... columns)
        {
            spans = sizeof...(columns);
            rows += count;
        });
    EXPECT_EQ(spans, 1u);
    EXPECT_EQ(rows, 3u);
    rows = 0;
    world.query<>().each_chunk(
        [&](std::uint32_t count)
        {
            rows += count;
        });
    EXPECT_EQ(rows, 3u);
}

TEST(ChunkEntities, ZeroTermQueryPassesEntities)
{
    ecs::World world = make_world();
    const std::vector<ecs::Entity> entities = add_positions(world, 3);
    std::vector<ecs::Entity> seen;
    world.query<>().each_chunk(
        [&](std::uint32_t count, const ecs::Entity* run)
        {
            seen.insert(seen.end(), run, run + count);
        });
    EXPECT_EQ(seen, entities);
}

TEST(ChunkEntities, DisabledSplitAndChangedRunsAreOffset)
{
    ecs::World world = make_world();
    const std::vector<ecs::Entity> entities = add_positions(world, 8);
    ASSERT_EQ(world.set_enabled(entities[2], false), ecs::EStatus::Ok);
    ASSERT_EQ(world.set_enabled(entities[5], false), ecs::EStatus::Ok);
    auto enabled = visit(world.query<const RunPos>());
    ASSERT_EQ(enabled.size(), 6u);

    for (const auto& [id, entity] : enabled)
    {
        EXPECT_NE(id, 2);
        EXPECT_NE(id, 5);
        EXPECT_EQ(entity, entities[static_cast<std::size_t>(id)]);
    }

    for (int index : {4, 6, 7})
    {
        world.get_mut<RunPos>(entities[static_cast<std::size_t>(index)])->x = 1.f;
    }

    auto changed = visit(world.query<ecs::Changed<const RunPos>>());
    ASSERT_EQ(changed.size(), 3u);
    EXPECT_EQ(changed[0], std::make_pair(4, entities[4]));
    EXPECT_EQ(changed[1], std::make_pair(6, entities[6]));
    EXPECT_EQ(changed[2], std::make_pair(7, entities[7]));
}

TEST(ChunkEntities, ParallelRunsMatchSerial)
{
    ecs::World world = make_world(4);
    const std::vector<ecs::Entity> entities = add_positions(world, 2000);
    ASSERT_EQ(world.set_enabled(entities[10], false), ecs::EStatus::Ok);
    std::vector<ecs::Entity> seen(entities.size());
    world.query<RunPos>().parallel_each_chunk(
        [&](std::uint32_t count, const ecs::Entity* run, ecs::ColumnSpan<RunPos> column)
        {
            for (std::uint32_t i = 0; i < count; ++i)
            {
                seen[static_cast<std::size_t>(column[i].id)] = run[i];
            }
        });

    for (std::size_t i = 0; i < entities.size(); ++i)
    {
        EXPECT_EQ(seen[i], i == 10 ? ecs::kNullEntity : entities[i]);
    }
}

TEST(ChunkEntities, PointersStayValidAfterTheCallReturns)
{
    ecs::World world = make_world();
    add_positions(world, 300);
    const ecs::Entity tagged = world.create();
    ASSERT_EQ(world.add<RunPos>(tagged, {300, 0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<RunTag>(tagged), ecs::EStatus::Ok);

    struct Run
    {
        std::uint32_t count;
        const ecs::Entity* entities;
        const RunPos* data;
    };

    std::vector<Run> runs;
    world.query<const RunPos>().each_chunk(
        [&](std::uint32_t count, const ecs::Entity* run, ecs::ColumnSpan<const RunPos> column)
        {
            runs.push_back({count, run, column.data()});
        });
    ASSERT_GT(runs.size(), 2u);
    world.get_mut<RunPos>(tagged)->x = 7.f;
    ASSERT_EQ(world.set_enabled(tagged, false), ecs::EStatus::Ok);
    std::size_t rows = 0;

    for (const Run& run : runs)
    {
        for (std::uint32_t i = 0; i < run.count; ++i)
        {
            EXPECT_EQ(world.get<RunPos>(run.entities[i]), run.data + i);
            ++rows;
        }
    }

    EXPECT_EQ(rows, 301u);
    EXPECT_FLOAT_EQ(world.get<RunPos>(tagged)->x, 7.f);
}

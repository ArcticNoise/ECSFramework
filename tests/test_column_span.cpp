#include <ecs/ecs.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

struct SpanPos
{
    int id;
    float x;
    float y;
    float z;
};
ECS_COMPONENT(SpanPos);

struct SpanVel
{
    float x;
    float y;
    float z;
};
ECS_COMPONENT(SpanVel);

struct SpanTag
{
};
ECS_COMPONENT(SpanTag);

struct SpanOff
{
    int v;
};
ECS_COMPONENT(SpanOff);

struct SpanClock
{
    int n;
};
ECS_COMPONENT_SINGLETON(SpanClock);

static_assert(std::is_same_v<decltype(std::declval<ecs::ColumnSpan<SpanPos>&>().data()), SpanPos*>);
static_assert(std::is_same_v<decltype(std::declval<ecs::ColumnSpan<const SpanPos>&>().data()),
                             const SpanPos*>);

namespace
{
    ecs::World make_world(std::uint32_t chunk_bytes = 16 * 1024)
    {
        ecs::WorldConfig config{};
        config.chunk_bytes = chunk_bytes;
        ecs::World world{config};
        world.register_component<SpanPos>();
        world.register_component<SpanVel>();
        world.register_component<SpanTag>();
        world.register_component<SpanOff>();
        world.register_component<SpanClock>();
        world.build();
        return world;
    }

    std::vector<ecs::Entity> add_positions(ecs::World& world, int count)
    {
        std::vector<ecs::Entity> entities;
        entities.reserve(static_cast<std::size_t>(count));

        for (int i = 0; i < count; ++i)
        {
            const ecs::Entity entity = world.create();
            EXPECT_EQ(world.add<SpanPos>(entity, {i, static_cast<float>(i), 0.f, 0.f}),
                      ecs::EStatus::Ok);
            entities.push_back(entity);
        }

        return entities;
    }

    struct SpanEarlySys
    {
        static constexpr const char* ecs_name = "SpanEarlySys";
        static constexpr ecs::EPhase phase = ecs::EPhase::Early;
        using Writes = ecs::Writes<SpanPos>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.world().query<SpanPos>().each_chunk(
                [](std::uint32_t count, ecs::ColumnSpan<SpanPos> column)
                {
                    for (std::uint32_t i = 0; i < count; ++i)
                    {
                        column[i].x += 1.f;
                    }
                });
        }
    };

    struct SpanChangedReadSys
    {
        static constexpr const char* ecs_name = "SpanChangedReadSys";
        static constexpr ecs::EPhase phase = ecs::EPhase::Update;
        using Reads = ecs::Reads<SpanPos>;
        static int seen;

        void update(ecs::SystemContext& ctx)
        {
            seen = 0;
            ctx.world().query<ecs::Changed<const SpanPos>>().each_chunk(
                [](std::uint32_t count, ecs::ColumnSpan<const SpanPos> column)
                {
                    SpanChangedReadSys::seen += static_cast<int>(count);
                    EXPECT_EQ(column.size(), count);
                    EXPECT_EQ(column.stride(), static_cast<std::uint32_t>(sizeof(SpanPos)));
                });
        }
    };

    int SpanChangedReadSys::seen = 0;

    struct SpanPosSys
    {
        static constexpr const char* ecs_name = "SpanPosSys";
        using Writes = ecs::Writes<SpanPos>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.world().query<SpanPos>().each_chunk(
                [](std::uint32_t count, ecs::ColumnSpan<SpanPos> column)
                {
                    for (std::uint32_t i = 0; i < count; ++i)
                    {
                        column[i].x += 3.f;
                    }
                });
        }
    };

    struct SpanVelSys
    {
        static constexpr const char* ecs_name = "SpanVelSys";
        using Writes = ecs::Writes<SpanVel>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.world().query<SpanVel>().each_chunk(
                [](std::uint32_t count, ecs::ColumnSpan<SpanVel> column)
                {
                    for (std::uint32_t i = 0; i < count; ++i)
                    {
                        column[i].x += 4.f;
                    }
                });
        }
    };

    struct SpanDenyWriteSys
    {
        static constexpr const char* ecs_name = "SpanDenyWriteSys";
        using Writes = ecs::Writes<SpanPos>;
        static int visits;

        void update(ecs::SystemContext& ctx)
        {
            visits = 0;
            ctx.world().query<SpanVel>().each_chunk(
                [](std::uint32_t, ecs::ColumnSpan<SpanVel> column)
                {
                    ++SpanDenyWriteSys::visits;
                    column[0].x += 1.f;
                });
        }
    };

    int SpanDenyWriteSys::visits = 0;

    struct SpanDenyReadSys
    {
        static constexpr const char* ecs_name = "SpanDenyReadSys";
        using Writes = ecs::Writes<SpanPos>;
        static int visits;

        void update(ecs::SystemContext& ctx)
        {
            visits = 0;
            ctx.world().query<const SpanVel>().each_chunk(
                [](std::uint32_t, ecs::ColumnSpan<const SpanVel>)
                {
                    ++SpanDenyReadSys::visits;
                });
        }
    };

    int SpanDenyReadSys::visits = 0;

    struct SpanAllowReadSys
    {
        static constexpr const char* ecs_name = "SpanAllowReadSys";
        using Reads = ecs::Reads<SpanPos>;
        static float sum;

        void update(ecs::SystemContext& ctx)
        {
            sum = 0.f;
            ctx.world().query<const SpanPos>().each_chunk(
                [](std::uint32_t count, ecs::ColumnSpan<const SpanPos> column)
                {
                    for (std::uint32_t i = 0; i < count; ++i)
                    {
                        SpanAllowReadSys::sum += column[i].x;
                    }
                });
        }
    };

    float SpanAllowReadSys::sum = 0.f;

    struct SpanForeignSys
    {
        static constexpr const char* ecs_name = "SpanForeignSys";
        using Writes = ecs::Writes<SpanPos>;
        static ecs::World* other;
        static int visits;

        void update(ecs::SystemContext&)
        {
            visits = 0;
            other->query<SpanPos>().each_chunk(
                [](std::uint32_t, ecs::ColumnSpan<SpanPos> column)
                {
                    ++SpanForeignSys::visits;
                    column[0].x += 9.f;
                });
        }
    };

    ecs::World* SpanForeignSys::other = nullptr;
    int SpanForeignSys::visits = 0;

    std::uint64_t hash_parallel(std::uint32_t threads)
    {
        ecs::WorldConfig config{};
        config.thread_count = threads;
        ecs::World world{config};
        world.register_component<SpanPos>();
        world.register_component<SpanVel>();
        world.register_system<SpanPosSys>();
        world.register_system<SpanVelSys>();
        world.build();

        for (int i = 0; i < 64; ++i)
        {
            const ecs::Entity entity = world.create();
            EXPECT_EQ(world.add<SpanPos>(entity, {i, 1.f, 0.f, 0.f}), ecs::EStatus::Ok);
            EXPECT_EQ(world.add<SpanVel>(entity, {1.f, 0.f, 0.f}), ecs::EStatus::Ok);
        }

        EXPECT_EQ(world.update(0.016f), ecs::EStatus::Ok);
        return world.state_hash();
    }
} // namespace

TEST(ColumnSpan, CoversEveryEntityOnceAcrossChunks)
{
    ecs::World world = make_world(512);
    constexpr int kCount = 80;
    add_positions(world, kCount);
    std::vector<int> ids;
    std::size_t rows = 0;
    int callbacks = 0;
    std::uint32_t widest = 0;
    world.query<SpanPos>().each_chunk(
        [&](std::uint32_t count, ecs::ColumnSpan<SpanPos> column)
        {
            ++callbacks;
            EXPECT_EQ(column.size(), count);
            EXPECT_EQ(column.stride(), static_cast<std::uint32_t>(sizeof(SpanPos)));
            ASSERT_NE(column.data(), nullptr);
            rows += count;
            widest = std::max(widest, count);

            for (std::uint32_t i = 0; i < count; ++i)
            {
                ids.push_back(column[i].id);
                const auto* bytes = reinterpret_cast<const std::byte*>(column.data());
                EXPECT_EQ(static_cast<const void*>(&column[i]),
                          static_cast<const void*>(bytes +
                                                   static_cast<std::size_t>(i) * column.stride()));
            }
        });
    EXPECT_GE(callbacks, 2);
    EXPECT_GE(widest, 2u);
    EXPECT_EQ(rows, world.query<SpanPos>().count());
    EXPECT_EQ(rows, static_cast<std::size_t>(kCount));
    std::sort(ids.begin(), ids.end());
    ASSERT_EQ(ids.size(), static_cast<std::size_t>(kCount));

    for (int i = 0; i < kCount; ++i)
    {
        EXPECT_EQ(ids[static_cast<std::size_t>(i)], i);
    }
}

TEST(ColumnSpan, WriteIsVisibleAndMarksChanged)
{
    ecs::World world = make_world(512);
    constexpr int kCount = 40;
    const std::vector<ecs::Entity> entities = add_positions(world, kCount);
    EXPECT_EQ(world.query<ecs::Changed<const SpanPos>>().count(), 0u);
    world.query<SpanPos>().each_chunk(
        [](std::uint32_t count, ecs::ColumnSpan<SpanPos> column)
        {
            for (std::uint32_t i = 0; i < count; ++i)
            {
                column[i].x += 10.f;
            }
        });

    for (const ecs::Entity entity : entities)
    {
        const SpanPos* position = world.get<SpanPos>(entity);
        ASSERT_NE(position, nullptr);
        EXPECT_FLOAT_EQ(position->x, static_cast<float>(position->id) + 10.f);
    }

    EXPECT_EQ(world.query<ecs::Changed<const SpanPos>>().count(), static_cast<std::size_t>(kCount));
}

TEST(ColumnSpan, ConstSpanDoesNotMarkOrMutate)
{
    ecs::World world = make_world();
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<SpanPos>(entity, {7, 3.f, 0.f, 0.f}), ecs::EStatus::Ok);
    EXPECT_EQ(world.query<ecs::Changed<const SpanPos>>().count(), 0u);
    float seen = 0.f;
    world.query<const SpanPos>().each_chunk(
        [&](std::uint32_t count, ecs::ColumnSpan<const SpanPos> column)
        {
            EXPECT_EQ(count, 1u);
            EXPECT_EQ(column.stride(), static_cast<std::uint32_t>(sizeof(SpanPos)));
            seen = column[0].x;
        });
    EXPECT_FLOAT_EQ(seen, 3.f);
    EXPECT_FLOAT_EQ(world.get<SpanPos>(entity)->x, 3.f);
    EXPECT_EQ(world.query<ecs::Changed<const SpanPos>>().count(), 0u);
}

TEST(ColumnSpan, EmptyTagHasZeroStrideAndSharedValue)
{
    ecs::World world = make_world();
    constexpr int kCount = 5;
    std::vector<ecs::Entity> entities;

    for (int i = 0; i < kCount; ++i)
    {
        const ecs::Entity entity = world.create();
        ASSERT_EQ(world.add<SpanPos>(entity, {i, 1.f, 0.f, 0.f}), ecs::EStatus::Ok);
        ASSERT_EQ(world.add<SpanTag>(entity), ecs::EStatus::Ok);
        entities.push_back(entity);
    }

    EXPECT_EQ(world.query<ecs::Changed<const SpanTag>>().count(), 0u);
    int callbacks = 0;
    world.query<SpanPos, const SpanTag>().each_chunk(
        [&](std::uint32_t count,
            ecs::ColumnSpan<SpanPos> position,
            ecs::ColumnSpan<const SpanTag> tag)
        {
            ++callbacks;
            EXPECT_EQ(position.size(), count);
            EXPECT_EQ(tag.size(), count);
            EXPECT_EQ(tag.stride(), 0u);
            ASSERT_NE(tag.data(), nullptr);
            EXPECT_EQ(tag.data(), world.get<SpanTag>(entities.front()));

            for (std::uint32_t i = 0; i < count; ++i)
            {
                EXPECT_EQ(&tag[i], tag.data());
            }
        });
    EXPECT_EQ(callbacks, 1);
    world.query<SpanTag>().each_chunk(
        [](std::uint32_t count, ecs::ColumnSpan<SpanTag> tag)
        {
            EXPECT_EQ(tag.stride(), 0u);
            EXPECT_EQ(tag.size(), count);
            static_cast<void>(tag[0]);
        });
    EXPECT_EQ(world.query<ecs::Changed<const SpanTag>>().count(), static_cast<std::size_t>(kCount));
}

TEST(ColumnSpan, OptionalMissingColumnIsEmptySpan)
{
    ecs::World world = make_world();
    constexpr int kWith = 4;
    constexpr int kWithout = 6;

    for (int i = 0; i < kWith; ++i)
    {
        const ecs::Entity entity = world.create();
        ASSERT_EQ(world.add<SpanPos>(entity, {i, 0.f, 0.f, 0.f}), ecs::EStatus::Ok);
        ASSERT_EQ(world.add<SpanVel>(entity, {static_cast<float>(i + 1), 0.f, 0.f}),
                  ecs::EStatus::Ok);
    }

    for (int i = 0; i < kWithout; ++i)
    {
        const ecs::Entity entity = world.create();
        ASSERT_EQ(world.add<SpanPos>(entity, {100 + i, 0.f, 0.f, 0.f}), ecs::EStatus::Ok);
    }

    std::size_t rows = 0;
    std::size_t velocity_rows = 0;
    int missing = 0;
    int present = 0;
    world.query<SpanPos, ecs::Optional<const SpanVel>>().each_chunk(
        [&](std::uint32_t count,
            ecs::ColumnSpan<SpanPos> position,
            ecs::ColumnSpan<const SpanVel> velocity)
        {
            EXPECT_EQ(position.size(), count);
            rows += count;

            if (velocity.data() == nullptr)
            {
                ++missing;
                EXPECT_EQ(velocity.size(), 0u);
                EXPECT_EQ(velocity.stride(), static_cast<std::uint32_t>(sizeof(SpanVel)));
            }
            else
            {
                ++present;
                EXPECT_EQ(velocity.size(), count);
                EXPECT_EQ(velocity.stride(), static_cast<std::uint32_t>(sizeof(SpanVel)));
                velocity_rows += velocity.size();
            }
        });
    EXPECT_EQ(rows, static_cast<std::size_t>(kWith + kWithout));
    EXPECT_EQ(velocity_rows, static_cast<std::size_t>(kWith));
    EXPECT_EQ(missing, 1);
    EXPECT_EQ(present, 1);
}

TEST(ColumnSpan, ExcludeDropsArchetype)
{
    ecs::World world = make_world();
    std::vector<int> ids;

    for (int i = 0; i < 5; ++i)
    {
        const ecs::Entity entity = world.create();
        ASSERT_EQ(world.add<SpanPos>(entity, {i, 0.f, 0.f, 0.f}), ecs::EStatus::Ok);
    }

    for (int i = 0; i < 3; ++i)
    {
        const ecs::Entity entity = world.create();
        ASSERT_EQ(world.add<SpanPos>(entity, {50 + i, 0.f, 0.f, 0.f}), ecs::EStatus::Ok);
        ASSERT_EQ(world.add<SpanOff>(entity, {1}), ecs::EStatus::Ok);
    }

    world.query<SpanPos, ecs::Exclude<SpanOff>>().each_chunk(
        [&](std::uint32_t count, ecs::ColumnSpan<SpanPos> column)
        {
            for (std::uint32_t i = 0; i < count; ++i)
            {
                ids.push_back(column[i].id);
            }
        });
    std::sort(ids.begin(), ids.end());
    ASSERT_EQ(ids.size(), 5u);

    for (int i = 0; i < 5; ++i)
    {
        EXPECT_EQ(ids[static_cast<std::size_t>(i)], i);
    }
}

TEST(ColumnSpan, EmptyAndNullQueryDoNotRun)
{
    ecs::World world = make_world();
    int visits = 0;
    world.query<SpanPos>().each_chunk(
        [&](std::uint32_t, ecs::ColumnSpan<SpanPos>)
        {
            ++visits;
        });
    ecs::Query<SpanPos> detached;
    detached.each_chunk(
        [&](std::uint32_t, ecs::ColumnSpan<SpanPos>)
        {
            ++visits;
        });
    EXPECT_EQ(visits, 0);
}

TEST(ColumnSpan, SingletonIsRejected)
{
    ecs::World world = make_world();
    int visits = 0;
    world.query<SpanClock>().each_chunk(
        [&](std::uint32_t, ecs::ColumnSpan<SpanClock>)
        {
            ++visits;
        });
    EXPECT_EQ(visits, 0);
    EXPECT_EQ(world.last_status(), ecs::EStatus::IsSingleton);
    EXPECT_STREQ(world.last_error(), "IsSingleton");
}

TEST(ColumnSpan, ChangedRunsCoverMarkedRowsOnce)
{
    ecs::World world = make_world();
    constexpr int kCount = 10;
    const std::vector<ecs::Entity> entities = add_positions(world, kCount);
    EXPECT_EQ(world.query<ecs::Changed<const SpanPos>>().count(), 0u);
    const int marked[] = {0, 1, 2, 5};

    for (int index : marked)
    {
        SpanPos* position = world.get_mut<SpanPos>(entities[static_cast<std::size_t>(index)]);
        ASSERT_NE(position, nullptr);
        position->x = 100.f + static_cast<float>(index);
    }

    std::vector<int> ids;
    std::size_t rows = 0;
    world.query<ecs::Changed<const SpanPos>>().each_chunk(
        [&](std::uint32_t count, ecs::ColumnSpan<const SpanPos> column)
        {
            EXPECT_EQ(column.size(), count);
            rows += count;

            for (std::uint32_t i = 0; i < count; ++i)
            {
                ids.push_back(column[i].id);
                EXPECT_FLOAT_EQ(column[i].x, 100.f + static_cast<float>(column[i].id));
            }
        });
    EXPECT_EQ(rows, 4u);
    ASSERT_EQ(ids.size(), 4u);
    EXPECT_EQ(ids[0], 0);
    EXPECT_EQ(ids[1], 1);
    EXPECT_EQ(ids[2], 2);
    EXPECT_EQ(ids[3], 5);
}

TEST(ColumnSpan, StructuralEditIsDeferredUntilIterationEnds)
{
    ecs::World world = make_world(512);
    constexpr int kCount = 30;
    const std::vector<ecs::Entity> entities = add_positions(world, kCount);
    std::size_t rows = 0;
    std::vector<int> ids;
    world.query<SpanPos>().each_chunk(
        [&](std::uint32_t count, ecs::ColumnSpan<SpanPos> column)
        {
            rows += count;
            EXPECT_TRUE(world.alive(entities.front()));

            if (rows == count)
            {
                for (ecs::Entity entity : entities)
                {
                    EXPECT_EQ(world.destroy(entity), ecs::EStatus::Ok);
                }
            }

            for (std::uint32_t i = 0; i < count; ++i)
            {
                ids.push_back(column[i].id);
            }
        });
    EXPECT_EQ(rows, static_cast<std::size_t>(kCount));
    EXPECT_EQ(ids.size(), static_cast<std::size_t>(kCount));

    for (ecs::Entity entity : entities)
    {
        EXPECT_FALSE(world.alive(entity));
    }
}

TEST(ColumnSpan, UndeclaredWriteInsideUpdate)
{
    SpanDenyWriteSys::visits = 0;
    ecs::World world;
    ASSERT_EQ(world.register_component<SpanPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<SpanVel>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<SpanDenyWriteSys>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<SpanVel>(entity, {2.f, 0.f, 0.f}), ecs::EStatus::Ok);
    EXPECT_EQ(world.update(0.016f), ecs::EStatus::AccessConflict);
    EXPECT_EQ(world.last_status(), ecs::EStatus::AccessConflict);
    const std::string message = world.last_error() != nullptr ? world.last_error() : "";
    EXPECT_NE(message.find("SpanDenyWriteSys"), std::string::npos);
    EXPECT_NE(message.find("write"), std::string::npos);
    EXPECT_NE(message.find("SpanVel"), std::string::npos);
    EXPECT_EQ(SpanDenyWriteSys::visits, 0);
    EXPECT_FLOAT_EQ(world.get<SpanVel>(entity)->x, 2.f);
}

TEST(ColumnSpan, UndeclaredReadInsideUpdate)
{
    SpanDenyReadSys::visits = 0;
    ecs::World world;
    ASSERT_EQ(world.register_component<SpanPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<SpanVel>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<SpanDenyReadSys>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<SpanVel>(entity, {2.f, 0.f, 0.f}), ecs::EStatus::Ok);
    EXPECT_EQ(world.update(0.016f), ecs::EStatus::AccessConflict);
    EXPECT_EQ(world.last_status(), ecs::EStatus::AccessConflict);
    const std::string message = world.last_error() != nullptr ? world.last_error() : "";
    EXPECT_NE(message.find("SpanDenyReadSys"), std::string::npos);
    EXPECT_NE(message.find("read"), std::string::npos);
    EXPECT_NE(message.find("SpanVel"), std::string::npos);
    EXPECT_EQ(SpanDenyReadSys::visits, 0);
}

TEST(ColumnSpan, DeclaredConstSpanInsideUpdate)
{
    SpanAllowReadSys::sum = -1.f;
    ecs::World world;
    ASSERT_EQ(world.register_component<SpanPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<SpanAllowReadSys>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<SpanPos>(entity, {1, 6.f, 0.f, 0.f}), ecs::EStatus::Ok);
    EXPECT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_FLOAT_EQ(SpanAllowReadSys::sum, 6.f);
    EXPECT_FLOAT_EQ(world.get<SpanPos>(entity)->x, 6.f);
}

TEST(ColumnSpan, SystemWriteMarksChangedForLaterPhase)
{
    SpanChangedReadSys::seen = -1;
    ecs::WorldConfig config{};
    config.thread_count = 1;
    ecs::World world{config};
    ASSERT_EQ(world.register_component<SpanPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<SpanEarlySys>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<SpanChangedReadSys>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    constexpr int kCount = 12;
    const std::vector<ecs::Entity> entities = add_positions(world, kCount);
    EXPECT_EQ(world.query<ecs::Changed<const SpanPos>>().count(), 0u);
    EXPECT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(SpanChangedReadSys::seen, kCount);

    for (ecs::Entity entity : entities)
    {
        EXPECT_FLOAT_EQ(world.get<SpanPos>(entity)->x,
                        static_cast<float>(world.get<SpanPos>(entity)->id) + 1.f);
    }
}

TEST(ColumnSpan, ParallelWavesMatchAcrossThreadCounts)
{
    ecs::WorldConfig config{};
    config.thread_count = 8;
    ecs::World world{config};
    ASSERT_EQ(world.register_component<SpanPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<SpanVel>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<SpanPosSys>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<SpanVelSys>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<SpanPos>(entity, {1, 1.f, 0.f, 0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<SpanVel>(entity, {1.f, 0.f, 0.f}), ecs::EStatus::Ok);

    for (int i = 0; i < 63; ++i)
    {
        const ecs::Entity extra = world.create();
        ASSERT_EQ(world.add<SpanPos>(extra, {i + 2, 1.f, 0.f, 0.f}), ecs::EStatus::Ok);
        ASSERT_EQ(world.add<SpanVel>(extra, {1.f, 0.f, 0.f}), ecs::EStatus::Ok);
    }

    EXPECT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_FLOAT_EQ(world.get<SpanPos>(entity)->x, 4.f);
    EXPECT_FLOAT_EQ(world.get<SpanVel>(entity)->x, 5.f);
    EXPECT_EQ(hash_parallel(1), hash_parallel(8));
}

TEST(ColumnSpan, CrossWorldEachChunkIsRejected)
{
    SpanForeignSys::visits = 0;
    ecs::World home;
    ecs::World other;
    ASSERT_EQ(home.register_component<SpanPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(other.register_component<SpanPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(home.register_system<SpanForeignSys>(), ecs::EStatus::Ok);
    ASSERT_EQ(home.build(), ecs::EStatus::Ok);
    ASSERT_EQ(other.build(), ecs::EStatus::Ok);
    const ecs::Entity entity = other.create();
    ASSERT_EQ(other.add<SpanPos>(entity, {1, 1.f, 0.f, 0.f}), ecs::EStatus::Ok);
    SpanForeignSys::other = &other;
    EXPECT_EQ(home.update(0.016f), ecs::EStatus::AccessConflict);
    EXPECT_EQ(home.last_status(), ecs::EStatus::AccessConflict);
    const std::string message = home.last_error() != nullptr ? home.last_error() : "";
    EXPECT_NE(message.find("cross-world"), std::string::npos);
    EXPECT_EQ(SpanForeignSys::visits, 0);
    EXPECT_FLOAT_EQ(other.get<SpanPos>(entity)->x, 1.f);
    SpanForeignSys::other = nullptr;
}

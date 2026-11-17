#include <ecs/ecs.hpp>

#include <gtest/gtest.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

struct ArrMarker
{
    int id = 0;
};
ECS_COMPONENT(ArrMarker);

struct ArrItem
{
    int v = 0;
};
ECS_ARRAY(ArrItem);

struct ArrLeft
{
    int v = 0;
};
ECS_ARRAY(ArrLeft);

struct ArrRight
{
    int v = 0;
};
ECS_ARRAY(ArrRight);

struct ArrLink
{
    ecs::Entity to{};
    int pad = 0;
};
ECS_ARRAY(ArrLink);

struct ArrOther
{
    int v = 0;
};
ECS_ARRAY(ArrOther);

struct ArrExtra
{
    int n = 0;
};
ECS_COMPONENT(ArrExtra);

struct ArrBoth
{
    int v = 0;
};
ECS_COMPONENT(ArrBoth);
ECS_ARRAY(ArrBoth);

namespace
{
    ecs::WorldConfig cfg(std::uint32_t threads = 1)
    {
        ecs::WorldConfig config{};
        config.thread_count = threads;
        config.max_entities = 64;
        return config;
    }

    void prepare(ecs::World& world)
    {
        ASSERT_EQ(world.register_component<ArrMarker>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_array<ArrItem>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    }

    std::uint32_t blob_version(const std::vector<std::byte>& bytes)
    {
        std::uint32_t version = 0;
        std::memcpy(&version, bytes.data() + sizeof(std::uint32_t), sizeof(version));
        return version;
    }

    struct GrowItem
    {
        static constexpr const char* ecs_name = "GrowItem";
        using Writes = ecs::Writes<ArrMarker, ArrItem>;
        static int before;
        static int during;

        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [&](ecs::Entity entity, ArrMarker&)
                {
                    before = static_cast<int>(ctx.array_count<ArrItem>(entity));
                    static_cast<void>(ctx.array_resize<ArrItem>(entity, 4));
                    during = static_cast<int>(ctx.array_count<ArrItem>(entity));
                });
        }
    };

    int GrowItem::before = -1;
    int GrowItem::during = -1;

    struct ParkAndGrow
    {
        static constexpr const char* ecs_name = "ParkAndGrow";
        using Writes = ecs::Writes<ArrMarker, ArrItem>;
        static int enabled_inside;
        static int count_inside;

        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [&](ecs::Entity entity, ArrMarker&)
                {
                    static_cast<void>(ctx.set_enabled(entity, false));
                    static_cast<void>(ctx.array_resize<ArrItem>(entity, 5));
                    enabled_inside = ctx.is_enabled(entity) ? 1 : 0;
                    count_inside = static_cast<int>(ctx.array_count<ArrItem>(entity));
                });
        }
    };

    int ParkAndGrow::enabled_inside = -1;
    int ParkAndGrow::count_inside = -1;

    struct SpawnItem
    {
        static constexpr const char* ecs_name = "SpawnItem";
        using Writes = ecs::Writes<ArrItem>;

        void update(ecs::SystemContext& ctx)
        {
            const ecs::Entity entity = ctx.create();
            static_cast<void>(ctx.array_resize<ArrItem>(entity, 3));
        }
    };

    struct ReadOnlyMut
    {
        static constexpr const char* ecs_name = "ReadOnlyMut";
        using Reads = ecs::Reads<ArrMarker>;
        using Writes = ecs::Writes<ArrMarker>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [&](ecs::Entity entity, const ArrMarker&)
                {
                    static_cast<void>(ctx.array_mut<ArrItem>(entity));
                });
        }
    };

    struct UndeclaredMut
    {
        static constexpr const char* ecs_name = "UndeclaredMut";
        using Reads = ecs::Reads<ArrMarker>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [&](ecs::Entity entity, const ArrMarker&)
                {
                    static_cast<void>(ctx.array_mut<ArrItem>(entity));
                });
        }
    };

    std::atomic<int> g_parallel_seen{0};

    struct ParallelRead
    {
        static constexpr const char* ecs_name = "ParallelRead";
        using Reads = ecs::Reads<ArrMarker, ArrItem>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.parallel_each(
                [&](ecs::Entity entity, const ArrMarker&)
                {
                    g_parallel_seen += static_cast<int>(ctx.array<ArrItem>(entity).size());
                });
        }
    };

    struct ParallelMut
    {
        static constexpr const char* ecs_name = "ParallelMut";
        using Writes = ecs::Writes<ArrMarker, ArrItem>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.parallel_each(
                [&](ecs::Entity entity, ArrMarker&)
                {
                    auto span = ctx.array_mut<ArrItem>(entity);

                    if (!span.empty())
                    {
                        span[0].v = 99;
                    }
                });
        }
    };

    ecs::World* g_cross_world = nullptr;
    ecs::Entity g_cross_target{};

    struct CrossWrite
    {
        static constexpr const char* ecs_name = "CrossWrite";
        using Writes = ecs::Writes<ArrMarker>;

        void update(ecs::SystemContext&)
        {
            static_cast<void>(g_cross_world->array_resize<ArrItem>(g_cross_target, 2));
        }
    };

    struct CloneWith
    {
        static constexpr const char* ecs_name = "CloneWith";
        using Writes = ecs::Writes<ArrMarker, ArrItem>;
        ecs::Entity made{};

        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [&](ecs::Entity entity, ArrMarker&)
                {
                    made = ctx.clone(entity);
                });
        }
    };

    struct CloneWithout
    {
        static constexpr const char* ecs_name = "CloneWithout";
        using Writes = ecs::Writes<ArrMarker>;
        ecs::Entity made{};

        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [&](ecs::Entity entity, ArrMarker&)
                {
                    made = ctx.clone(entity);
                });
        }
    };

    struct BumpLeft
    {
        static constexpr const char* ecs_name = "BumpLeft";
        using Reads = ecs::Reads<ArrMarker>;
        using Writes = ecs::Writes<ArrLeft>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [&](ecs::Entity entity, const ArrMarker&)
                {
                    ctx.array_mut<ArrLeft>(entity)[0].v += 1;
                });
        }
    };

    struct BumpRight
    {
        static constexpr const char* ecs_name = "BumpRight";
        using Reads = ecs::Reads<ArrMarker>;
        using Writes = ecs::Writes<ArrRight>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [&](ecs::Entity entity, const ArrMarker&)
                {
                    ctx.array_mut<ArrRight>(entity)[0].v += 1;
                });
        }
    };

    struct WriteA
    {
        static constexpr const char* ecs_name = "WriteA";
        using Writes = ecs::Writes<ArrItem>;

        void update(ecs::SystemContext&)
        {
        }
    };

    struct WriteB
    {
        static constexpr const char* ecs_name = "WriteB";
        using Writes = ecs::Writes<ArrItem>;

        void update(ecs::SystemContext&)
        {
        }
    };

    struct DeferredAdded
    {
        static constexpr const char* ecs_name = "DeferredAdded";
        using Writes = ecs::Writes<ArrMarker, ArrItem>;
        static int inside;
        static int added;

        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [&](ecs::Entity entity, ArrMarker&)
                {
                    static_cast<void>(ctx.array_resize<ArrItem>(entity, 1));
                    inside = added;
                });
        }
    };

    int DeferredAdded::inside = -1;

    int DeferredAdded::added = 0;
} // namespace

TEST(Arrays, ResizeReadWriteAndShrink)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::Entity entity = world.create();
    ASSERT_FALSE(entity.is_null());
    ASSERT_EQ(world.array_resize<ArrItem>(entity, 3), ecs::EStatus::Ok);
    EXPECT_EQ(world.array_count<ArrItem>(entity), 3u);
    const auto read = world.array<ArrItem>(entity);
    ASSERT_EQ(read.size(), 3u);
    EXPECT_EQ(read[0].v, 0);
    EXPECT_EQ(read[1].v, 0);
    EXPECT_EQ(read[2].v, 0);
    auto written = world.array_mut<ArrItem>(entity);
    ASSERT_EQ(written.size(), 3u);
    written[0].v = 4;
    written[1].v = 5;
    written[2].v = 6;
    EXPECT_EQ(world.array<ArrItem>(entity)[1].v, 5);
    ASSERT_EQ(world.array_resize<ArrItem>(entity, 1), ecs::EStatus::Ok);
    EXPECT_EQ(world.array<ArrItem>(entity)[0].v, 4);
    ASSERT_EQ(world.array_resize<ArrItem>(entity, 3), ecs::EStatus::Ok);
    EXPECT_EQ(world.array<ArrItem>(entity)[0].v, 4);
    EXPECT_EQ(world.array<ArrItem>(entity)[1].v, 0);
    EXPECT_EQ(world.array<ArrItem>(entity)[2].v, 0);
    ASSERT_EQ(world.array_resize<ArrItem>(entity, 3), ecs::EStatus::Ok);
    EXPECT_EQ(world.array<ArrItem>(entity)[0].v, 4);
    ASSERT_EQ(world.array_resize<ArrItem>(entity, 0), ecs::EStatus::Ok);
    EXPECT_EQ(world.array_count<ArrItem>(entity), 0u);
    EXPECT_TRUE(world.array<ArrItem>(entity).empty());
    EXPECT_TRUE(world.array_mut<ArrItem>(entity).empty());
}

TEST(Arrays, DestroyFreesAndRecycleIsEmpty)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.array_resize<ArrItem>(entity, 2), ecs::EStatus::Ok);
    world.array_mut<ArrItem>(entity)[0].v = 8;
    ASSERT_EQ(world.destroy(entity), ecs::EStatus::Ok);
    EXPECT_TRUE(world.array<ArrItem>(entity).empty());
    const ecs::Entity again = world.create();
    EXPECT_EQ(again.index, entity.index);
    EXPECT_EQ(world.array_count<ArrItem>(again), 0u);
    EXPECT_EQ(world.array_resize<ArrLeft>(again, 1), ecs::EStatus::InvalidComponent);
}

TEST(Arrays, ArchetypeMoveKeepsBytes)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<ArrMarker>(entity, {3}), ecs::EStatus::Ok);
    ASSERT_EQ(world.array_resize<ArrItem>(entity, 1), ecs::EStatus::Ok);
    world.array_mut<ArrItem>(entity)[0].v = 11;
    ASSERT_EQ(world.register_component<ArrExtra>(), ecs::EStatus::WorldNotBuilt);
    ecs::World moved{cfg()};
    ASSERT_EQ(moved.register_component<ArrMarker>(), ecs::EStatus::Ok);
    ASSERT_EQ(moved.register_component<ArrExtra>(), ecs::EStatus::Ok);
    ASSERT_EQ(moved.register_array<ArrItem>(), ecs::EStatus::Ok);
    ASSERT_EQ(moved.build(), ecs::EStatus::Ok);
    const ecs::Entity kept = moved.create();
    ASSERT_EQ(moved.add<ArrMarker>(kept, {3}), ecs::EStatus::Ok);
    ASSERT_EQ(moved.array_resize<ArrItem>(kept, 1), ecs::EStatus::Ok);
    moved.array_mut<ArrItem>(kept)[0].v = 11;
    ASSERT_EQ(moved.add<ArrExtra>(kept, {9}), ecs::EStatus::Ok);
    EXPECT_EQ(moved.get<ArrMarker>(kept)->id, 3);
    EXPECT_EQ(moved.get<ArrExtra>(kept)->n, 9);
    ASSERT_EQ(moved.array<ArrItem>(kept).size(), 1u);
    EXPECT_EQ(moved.array<ArrItem>(kept)[0].v, 11);
}

TEST(Arrays, CloneCopiesAndNeedsWrites)
{
    ecs::World world{cfg()};
    ASSERT_EQ(world.register_component<ArrMarker>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_array<ArrItem>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<CloneWith>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<ArrMarker>(entity, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.array_resize<ArrItem>(entity, 1), ecs::EStatus::Ok);
    world.array_mut<ArrItem>(entity)[0].v = 5;
    ASSERT_EQ(world.update(0.f), ecs::EStatus::Ok);
    ecs::Entity copy{};
    world.query<ArrMarker>().each(
        [&](ecs::Entity candidate, ArrMarker& marker)
        {
            if (candidate != entity && marker.id == 1)
            {
                copy = candidate;
            }
        });
    ASSERT_FALSE(copy.is_null());
    EXPECT_EQ(world.array<ArrItem>(copy)[0].v, 5);
    world.array_mut<ArrItem>(copy)[0].v = 9;
    EXPECT_EQ(world.array<ArrItem>(entity)[0].v, 5);

    ecs::World denied{cfg()};
    ASSERT_EQ(denied.register_component<ArrMarker>(), ecs::EStatus::Ok);
    ASSERT_EQ(denied.register_array<ArrItem>(), ecs::EStatus::Ok);
    ASSERT_EQ(denied.register_system<CloneWithout>(), ecs::EStatus::Ok);
    ASSERT_EQ(denied.build(), ecs::EStatus::Ok);
    const ecs::Entity source = denied.create();
    ASSERT_EQ(denied.add<ArrMarker>(source, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(denied.array_resize<ArrItem>(source, 1), ecs::EStatus::Ok);
    EXPECT_EQ(denied.update(0.f), ecs::EStatus::AccessConflict);
    EXPECT_NE(std::string(denied.last_error()).find("ArrItem"), std::string::npos);
    EXPECT_EQ(denied.living_count(), 1u);
    EXPECT_EQ(denied.array<ArrItem>(source)[0].v, 0);
}

TEST(Arrays, InstantiateStartsEmpty)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::PrefabId root = world.create_prefab();
    ASSERT_FALSE(root.is_null());
    const ecs::Entity first = world.instantiate(root);
    ASSERT_FALSE(first.is_null());
    EXPECT_EQ(world.array_count<ArrItem>(first), 0u);
    ASSERT_EQ(world.array_resize<ArrItem>(first, 2), ecs::EStatus::Ok);
    EXPECT_EQ(world.array_count<ArrItem>(world.instantiate(root)), 0u);
}

TEST(Arrays, ResetClearsAndMatchesFreshHash)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.array_resize<ArrItem>(entity, 2), ecs::EStatus::Ok);
    ASSERT_EQ(world.reset(), ecs::EStatus::Ok);
    EXPECT_FALSE(world.alive(entity));
    EXPECT_EQ(world.array_count<ArrItem>(entity), 0u);
    ecs::World fresh{cfg()};
    prepare(fresh);
    EXPECT_EQ(world.state_hash(), fresh.state_hash());
}

TEST(Arrays, SaveLoadRoundTripVersionsAndRollback)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<ArrMarker>(entity, {4}), ecs::EStatus::Ok);
    auto empty = world.save();
    ASSERT_TRUE(empty.has_value());
    EXPECT_EQ(blob_version(empty.value()), 1u);
    ASSERT_EQ(world.array_resize<ArrItem>(entity, 2), ecs::EStatus::Ok);
    world.array_mut<ArrItem>(entity)[0].v = 3;
    world.array_mut<ArrItem>(entity)[1].v = 8;
    const std::uint64_t hash = world.state_hash();
    auto saved = world.save();
    ASSERT_TRUE(saved.has_value());
    EXPECT_EQ(blob_version(saved.value()), 4u);

    ecs::World loaded{cfg()};
    prepare(loaded);
    ASSERT_EQ(loaded.load(saved.value()), ecs::EStatus::Ok);
    EXPECT_EQ(loaded.state_hash(), hash);
    EXPECT_EQ(loaded.array<ArrItem>(entity)[0].v, 3);
    EXPECT_EQ(loaded.array<ArrItem>(entity)[1].v, 8);

    ecs::World old{cfg()};
    prepare(old);
    ASSERT_EQ(old.load(empty.value()), ecs::EStatus::Ok);
    EXPECT_TRUE(old.alive(entity));
    EXPECT_EQ(old.array_count<ArrItem>(entity), 0u);

    ecs::World kept{cfg()};
    prepare(kept);
    const ecs::Entity local = kept.create();
    ASSERT_EQ(kept.array_resize<ArrItem>(local, 1), ecs::EStatus::Ok);
    kept.array_mut<ArrItem>(local)[0].v = 42;
    const std::uint64_t before = kept.state_hash();
    std::vector<std::byte> truncated = saved.value();
    truncated.pop_back();
    EXPECT_EQ(kept.load(truncated), ecs::EStatus::CorruptData);
    EXPECT_EQ(kept.state_hash(), before);

    ecs::World other{cfg()};
    ASSERT_EQ(other.register_component<ArrMarker>(), ecs::EStatus::Ok);
    ASSERT_EQ(other.register_array<ArrOther>(), ecs::EStatus::Ok);
    ASSERT_EQ(other.build(), ecs::EStatus::Ok);
    const ecs::Entity foreign = other.create();
    ASSERT_EQ(other.add<ArrMarker>(foreign, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(other.array_resize<ArrOther>(foreign, 1), ecs::EStatus::Ok);
    auto foreign_blob = other.save();
    ASSERT_TRUE(foreign_blob.has_value());
    EXPECT_EQ(kept.state_hash(), before);
    EXPECT_EQ(kept.array<ArrItem>(local)[0].v, 42);

    ecs::World target{cfg()};
    prepare(target);
    const std::uint64_t empty_hash = target.state_hash();
    EXPECT_EQ(target.load(foreign_blob.value()), ecs::EStatus::InvalidComponent);
    EXPECT_EQ(target.living_count(), 0u);
    EXPECT_EQ(target.state_hash(), empty_hash);
}

TEST(Arrays, AppendRemapsEntityElements)
{
    ecs::World world{cfg()};
    ASSERT_EQ(world.register_component<ArrMarker>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_array<ArrLink>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.set_entity_offsets<ArrLink>(&ArrLink::to), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    ASSERT_EQ(world.add<ArrMarker>(source, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<ArrMarker>(target, {2}), ecs::EStatus::Ok);
    ASSERT_EQ(world.array_resize<ArrLink>(source, 1), ecs::EStatus::Ok);
    world.array_mut<ArrLink>(source)[0].to = target;
    auto both = world.save();
    ASSERT_TRUE(both.has_value());
    ecs::Entity only_source[] = {source};
    ecs::SaveSelection selection;
    selection.entities = only_source;
    selection.entity_count = 1;
    auto partial = world.save(selection);
    ASSERT_TRUE(partial.has_value());

    ecs::World restored{cfg()};
    ASSERT_EQ(restored.register_component<ArrMarker>(), ecs::EStatus::Ok);
    ASSERT_EQ(restored.register_array<ArrLink>(), ecs::EStatus::Ok);
    ASSERT_EQ(restored.set_entity_offsets<ArrLink>(&ArrLink::to), ecs::EStatus::Ok);
    ASSERT_EQ(restored.build(), ecs::EStatus::Ok);
    ASSERT_EQ(restored.load(both.value()), ecs::EStatus::Ok);
    EXPECT_EQ(restored.array<ArrLink>(source)[0].to, target);

    ecs::World appended{cfg()};
    ASSERT_EQ(appended.register_component<ArrMarker>(), ecs::EStatus::Ok);
    ASSERT_EQ(appended.register_array<ArrLink>(), ecs::EStatus::Ok);
    ASSERT_EQ(appended.set_entity_offsets<ArrLink>(&ArrLink::to), ecs::EStatus::Ok);
    ASSERT_EQ(appended.build(), ecs::EStatus::Ok);
    ASSERT_FALSE(appended.create().is_null());
    ASSERT_EQ(appended.load(both.value(), ecs::ELoadMode::Append), ecs::EStatus::Ok);
    ecs::Entity loaded_source{};
    ecs::Entity loaded_target{};
    appended.query<ArrMarker>().each(
        [&](ecs::Entity entity, ArrMarker& marker)
        {
            if (marker.id == 1)
            {
                loaded_source = entity;
            }

            if (marker.id == 2)
            {
                loaded_target = entity;
            }
        });
    ASSERT_FALSE(loaded_source.is_null());
    ASSERT_FALSE(loaded_target.is_null());
    EXPECT_NE(loaded_source, source);
    EXPECT_EQ(appended.array<ArrLink>(loaded_source)[0].to, loaded_target);

    ecs::World dropped{cfg()};
    ASSERT_EQ(dropped.register_component<ArrMarker>(), ecs::EStatus::Ok);
    ASSERT_EQ(dropped.register_array<ArrLink>(), ecs::EStatus::Ok);
    ASSERT_EQ(dropped.set_entity_offsets<ArrLink>(&ArrLink::to), ecs::EStatus::Ok);
    ASSERT_EQ(dropped.build(), ecs::EStatus::Ok);
    ASSERT_EQ(dropped.load(partial.value(), ecs::ELoadMode::Append), ecs::EStatus::Ok);
    ecs::Entity partial_source{};
    dropped.query<ArrMarker>().each(
        [&](ecs::Entity entity, ArrMarker& marker)
        {
            if (marker.id == 1)
            {
                partial_source = entity;
            }
        });
    ASSERT_FALSE(partial_source.is_null());
    EXPECT_TRUE(dropped.array<ArrLink>(partial_source)[0].to.is_null());
}

TEST(Arrays, DeferredResizeInsideUpdateAndEach)
{
    GrowItem::before = -1;
    GrowItem::during = -1;
    ecs::World world{cfg()};
    ASSERT_EQ(world.register_component<ArrMarker>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_array<ArrItem>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<GrowItem>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<ArrMarker>(entity, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.update(0.f), ecs::EStatus::Ok);
    EXPECT_EQ(GrowItem::before, 0);
    EXPECT_EQ(GrowItem::during, 0);
    EXPECT_EQ(world.array_count<ArrItem>(entity), 4u);

    ecs::World spawned{cfg()};
    ASSERT_EQ(spawned.register_array<ArrItem>(), ecs::EStatus::Ok);
    ASSERT_EQ(spawned.register_system<SpawnItem>(), ecs::EStatus::Ok);
    ASSERT_EQ(spawned.build(), ecs::EStatus::Ok);
    ASSERT_EQ(spawned.update(0.f), ecs::EStatus::Ok);
    int found = 0;
    spawned.query<ArrMarker>().each(
        [&](ecs::Entity, ArrMarker&)
        {
            ++found;
        });
    EXPECT_EQ(found, 0);
    EXPECT_EQ(spawned.living_count(), 1u);
    spawned.query<ArrMarker>().each(
        [&](ecs::Entity, ArrMarker&)
        {
        });
    bool saw = false;

    for (ecs::EntityIndex index = 1; index < 64 && !saw; ++index)
    {
        for (ecs::EntityGeneration generation = 0; generation < 4; ++generation)
        {
            if (spawned.array_count<ArrItem>(ecs::Entity{index, generation}) == 3u)
            {
                saw = true;
            }
        }
    }

    EXPECT_TRUE(saw);

    ecs::World iterated{cfg()};
    prepare(iterated);
    const ecs::Entity host = iterated.create();
    ASSERT_EQ(iterated.add<ArrMarker>(host, {1}), ecs::EStatus::Ok);
    int inside = -1;
    iterated.query<ArrMarker>().each(
        [&](ecs::Entity current, ArrMarker&)
        {
            ASSERT_EQ(iterated.array_resize<ArrItem>(current, 2), ecs::EStatus::Ok);
            inside = static_cast<int>(iterated.array_count<ArrItem>(current));
        });
    EXPECT_EQ(inside, 0);
    EXPECT_EQ(iterated.array_count<ArrItem>(host), 2u);
}

TEST(Arrays, AccessConflicts)
{
    ecs::World readonly{cfg()};
    ASSERT_EQ(readonly.register_component<ArrMarker>(), ecs::EStatus::Ok);
    ASSERT_EQ(readonly.register_array<ArrItem>(), ecs::EStatus::Ok);
    ASSERT_EQ(readonly.register_system<ReadOnlyMut>(), ecs::EStatus::Ok);
    ASSERT_EQ(readonly.build(), ecs::EStatus::Ok);
    const ecs::Entity entity = readonly.create();
    ASSERT_EQ(readonly.add<ArrMarker>(entity, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(readonly.array_resize<ArrItem>(entity, 1), ecs::EStatus::Ok);
    readonly.array_mut<ArrItem>(entity)[0].v = 1;
    EXPECT_EQ(readonly.update(0.f), ecs::EStatus::AccessConflict);
    EXPECT_NE(std::string(readonly.last_error()).find("ArrItem"), std::string::npos);
    EXPECT_EQ(readonly.array<ArrItem>(entity)[0].v, 1);

    ecs::World undeclared{cfg()};
    ASSERT_EQ(undeclared.register_component<ArrMarker>(), ecs::EStatus::Ok);
    ASSERT_EQ(undeclared.register_array<ArrItem>(), ecs::EStatus::Ok);
    ASSERT_EQ(undeclared.register_system<UndeclaredMut>(), ecs::EStatus::Ok);
    ASSERT_EQ(undeclared.build(), ecs::EStatus::Ok);
    const ecs::Entity bare = undeclared.create();
    ASSERT_EQ(undeclared.add<ArrMarker>(bare, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(undeclared.array_resize<ArrItem>(bare, 1), ecs::EStatus::Ok);
    EXPECT_EQ(undeclared.update(0.f), ecs::EStatus::AccessConflict);

    ecs::World parallel{cfg()};
    ASSERT_EQ(parallel.register_component<ArrMarker>(), ecs::EStatus::Ok);
    ASSERT_EQ(parallel.register_array<ArrItem>(), ecs::EStatus::Ok);
    ASSERT_EQ(parallel.register_system<ParallelMut>(), ecs::EStatus::Ok);
    ASSERT_EQ(parallel.build(), ecs::EStatus::Ok);
    const ecs::Entity row = parallel.create();
    ASSERT_EQ(parallel.add<ArrMarker>(row, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(parallel.array_resize<ArrItem>(row, 1), ecs::EStatus::Ok);
    parallel.array_mut<ArrItem>(row)[0].v = 4;
    EXPECT_EQ(parallel.update(0.f), ecs::EStatus::AccessConflict);
    EXPECT_NE(std::string(parallel.last_error()).find("parallel_each"), std::string::npos);
    EXPECT_EQ(parallel.array<ArrItem>(row)[0].v, 4);

    g_parallel_seen = 0;
    ecs::World reader{cfg(2)};
    ASSERT_EQ(reader.register_component<ArrMarker>(), ecs::EStatus::Ok);
    ASSERT_EQ(reader.register_array<ArrItem>(), ecs::EStatus::Ok);
    ASSERT_EQ(reader.register_system<ParallelRead>(), ecs::EStatus::Ok);
    ASSERT_EQ(reader.build(), ecs::EStatus::Ok);
    const ecs::Entity scanned = reader.create();
    ASSERT_EQ(reader.add<ArrMarker>(scanned, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(reader.array_resize<ArrItem>(scanned, 5), ecs::EStatus::Ok);
    ASSERT_EQ(reader.update(0.f), ecs::EStatus::Ok);
    EXPECT_EQ(g_parallel_seen.load(), 5);

    ecs::World left{cfg()};
    ecs::World right{cfg()};
    ASSERT_EQ(left.register_component<ArrMarker>(), ecs::EStatus::Ok);
    ASSERT_EQ(left.register_array<ArrItem>(), ecs::EStatus::Ok);
    ASSERT_EQ(left.register_system<CrossWrite>(), ecs::EStatus::Ok);
    ASSERT_EQ(left.build(), ecs::EStatus::Ok);
    prepare(right);
    const ecs::Entity foreign = right.create();
    ASSERT_EQ(right.array_resize<ArrItem>(foreign, 1), ecs::EStatus::Ok);
    right.array_mut<ArrItem>(foreign)[0].v = 6;
    g_cross_world = &right;
    g_cross_target = foreign;
    EXPECT_EQ(left.update(0.f), ecs::EStatus::AccessConflict);
    EXPECT_NE(std::string(left.last_error()).find("cross-world"), std::string::npos);
    EXPECT_EQ(right.array<ArrItem>(foreign)[0].v, 6);

    ecs::WorldConfig strict = cfg();
    strict.strict_unspecified_conflicts = true;
    ecs::World conflict{strict};
    ASSERT_EQ(conflict.register_array<ArrItem>(), ecs::EStatus::Ok);
    ASSERT_EQ(conflict.register_system<WriteA>(), ecs::EStatus::Ok);
    ASSERT_EQ(conflict.register_system<WriteB>(), ecs::EStatus::Ok);
    EXPECT_EQ(conflict.build(), ecs::EStatus::AccessConflict);
    const std::string message{conflict.last_error()};
    EXPECT_NE(message.find("WriteA"), std::string::npos);
    EXPECT_NE(message.find("WriteB"), std::string::npos);
    EXPECT_NE(message.find("ArrItem"), std::string::npos);
}

TEST(Arrays, Observers)
{
    ecs::World world{cfg()};
    prepare(world);
    int added = 0;
    int modified = 0;
    int removed = 0;
    int removed_value = -1;
    ASSERT_TRUE(world
                    .observer<ecs::OnArrayAdded<ArrItem>>(
                        [&](ecs::Entity)
                        {
                            ++added;
                        })
                    .has_value());
    ASSERT_TRUE(world
                    .observer<ecs::OnArrayModified<ArrItem>>(
                        [&](ecs::Entity)
                        {
                            ++modified;
                        })
                    .has_value());
    ASSERT_TRUE(world
                    .observer<ecs::OnArrayRemoved<ArrItem>>(
                        [&](ecs::Entity entity)
                        {
                            ++removed;
                            const auto span = world.array<ArrItem>(entity);
                            removed_value = span.empty() ? -1 : span[0].v;
                        })
                    .has_value());
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.array_resize<ArrItem>(entity, 1), ecs::EStatus::Ok);
    EXPECT_EQ(added, 1);
    EXPECT_EQ(modified, 0);
    world.array_mut<ArrItem>(entity)[0].v = 5;
    EXPECT_EQ(modified, 1);
    ASSERT_EQ(world.array_resize<ArrItem>(entity, 0), ecs::EStatus::Ok);
    EXPECT_EQ(removed, 1);
    EXPECT_EQ(removed_value, 5);
    ASSERT_EQ(world.array_resize<ArrItem>(entity, 1), ecs::EStatus::Ok);
    world.array_mut<ArrItem>(entity)[0].v = 6;
    ASSERT_EQ(world.destroy(entity), ecs::EStatus::Ok);
    EXPECT_EQ(removed, 2);
    EXPECT_EQ(removed_value, 6);
}

TEST(Arrays, DeferredObserverSeesTheResizeAfterTheSystem)
{
    DeferredAdded::added = 0;
    DeferredAdded::inside = -1;
    ecs::World world{cfg()};
    ASSERT_EQ(world.register_component<ArrMarker>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_array<ArrItem>(), ecs::EStatus::Ok);
    ASSERT_TRUE(world
                    .observer<ecs::OnArrayAdded<ArrItem>>(
                        [&](ecs::Entity)
                        {
                            ++DeferredAdded::added;
                        })
                    .has_value());
    ASSERT_EQ(world.register_system<DeferredAdded>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<ArrMarker>(entity, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.update(0.f), ecs::EStatus::Ok);
    EXPECT_EQ(DeferredAdded::inside, 0);
    EXPECT_EQ(DeferredAdded::added, 1);
    EXPECT_EQ(world.array_count<ArrItem>(entity), 1u);
}

TEST(Arrays, MoveKeepsArraysAndOneThreadMatchesMany)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.array_resize<ArrItem>(entity, 1), ecs::EStatus::Ok);
    world.array_mut<ArrItem>(entity)[0].v = 12;
    ecs::World moved = std::move(world);
    EXPECT_EQ(moved.array<ArrItem>(entity)[0].v, 12);

    const auto run = [](std::uint32_t threads) -> std::uint64_t
    {
        ecs::World threaded{cfg(threads)};

        if (threaded.register_component<ArrMarker>() != ecs::EStatus::Ok ||
            threaded.register_array<ArrLeft>() != ecs::EStatus::Ok ||
            threaded.register_array<ArrRight>() != ecs::EStatus::Ok ||
            threaded.register_system<BumpLeft>() != ecs::EStatus::Ok ||
            threaded.register_system<BumpRight>() != ecs::EStatus::Ok ||
            threaded.build() != ecs::EStatus::Ok)
        {
            return 0;
        }

        const ecs::Entity row = threaded.create();

        if (row.is_null() || threaded.add<ArrMarker>(row, {1}) != ecs::EStatus::Ok ||
            threaded.array_resize<ArrLeft>(row, 1) != ecs::EStatus::Ok ||
            threaded.array_resize<ArrRight>(row, 1) != ecs::EStatus::Ok)
        {
            return 0;
        }

        threaded.array_mut<ArrLeft>(row)[0].v = 1;
        threaded.array_mut<ArrRight>(row)[0].v = 2;

        if (threaded.update(0.f) != ecs::EStatus::Ok)
        {
            return 0;
        }

        return threaded.state_hash();
    };

    const std::uint64_t one = run(1);
    const std::uint64_t many = run(4);
    EXPECT_NE(one, 0u);
    EXPECT_EQ(one, many);
}

TEST(Arrays, RegistrationEdgesAndOverflow)
{
    ecs::World world{cfg()};
    EXPECT_EQ(world.register_array<ArrItem>(), ecs::EStatus::Ok);
    EXPECT_EQ(world.register_array<ArrItem>(), ecs::EStatus::DuplicateRegistration);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    EXPECT_EQ(world.register_array<ArrLeft>(), ecs::EStatus::WorldNotBuilt);
    EXPECT_EQ(world.array_resize<ArrItem>(ecs::kNullEntity, 1), ecs::EStatus::InvalidEntity);
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.array_resize<ArrItem>(entity, 1), ecs::EStatus::Ok);
    ASSERT_EQ(world.destroy(entity), ecs::EStatus::Ok);
    EXPECT_EQ(world.array_resize<ArrItem>(entity, 1), ecs::EStatus::InvalidEntity);
    EXPECT_EQ(world.array_resize<ArrItem>(world.create(), 0xffffffffu),
              ecs::EStatus::CapacityExceeded);

    struct ArrUnregistered
    {
        int v = 0;
    };
    EXPECT_EQ(world.register_array<ArrUnregistered>(), ecs::EStatus::WorldNotBuilt);
    ecs::World fresh{cfg()};
    EXPECT_EQ(fresh.register_array<ArrUnregistered>(), ecs::EStatus::InvalidComponent);
}

TEST(Arrays, WorldsOnTwoThreadsDoNotShareTheTable)
{
    auto run = [](int seed, std::uint32_t* out)
    {
        for (int round = 0; round < 20; ++round)
        {
            ecs::World world{cfg()};
            ASSERT_EQ(world.register_array<ArrItem>(), ecs::EStatus::Ok);
            ASSERT_EQ(world.build(), ecs::EStatus::Ok);

            for (int i = 0; i < 32; ++i)
            {
                const ecs::Entity entity = world.create();
                ASSERT_EQ(world.array_resize<ArrItem>(entity, static_cast<std::uint32_t>(i + 1)),
                          ecs::EStatus::Ok);
                world.array_mut<ArrItem>(entity)[0].v = seed + i;
                *out += world.array_count<ArrItem>(entity);
            }
        }
    };
    std::uint32_t left = 0;
    std::uint32_t right = 0;
    std::thread a(run, 1, &left);
    std::thread b(run, 2, &right);
    a.join();
    b.join();
    EXPECT_EQ(left, 20u * 528u);
    EXPECT_EQ(right, 20u * 528u);
}

TEST(Arrays, AWorldWithoutArraysHasNoStore)
{
    ecs::World with{cfg()};
    prepare(with);
    ecs::World without{cfg()};
    ASSERT_EQ(without.register_component<ArrMarker>(), ecs::EStatus::Ok);
    ASSERT_EQ(without.build(), ecs::EStatus::Ok);
    const ecs::Entity entity = without.create();
    EXPECT_EQ(without.array_resize<ArrItem>(entity, 1), ecs::EStatus::InvalidComponent);
    EXPECT_EQ(without.array_count<ArrItem>(entity), 0u);
    ecs::World fresh{cfg()};
    ASSERT_EQ(fresh.register_component<ArrMarker>(), ecs::EStatus::Ok);
    ASSERT_EQ(fresh.build(), ecs::EStatus::Ok);
    static_cast<void>(fresh.create());
    EXPECT_EQ(without.state_hash(), fresh.state_hash());
}

TEST(Arrays, ATypeIsAComponentOrAnArrayNotBoth)
{
    ecs::World component_first{cfg()};
    ASSERT_EQ(component_first.register_component<ArrBoth>(), ecs::EStatus::Ok);
    EXPECT_EQ(component_first.register_array<ArrBoth>(), ecs::EStatus::DuplicateRegistration);
    EXPECT_NE(std::string(component_first.last_error()).find("component"), std::string::npos);
    ASSERT_EQ(component_first.build(), ecs::EStatus::Ok);

    ecs::World array_first{cfg()};
    ASSERT_EQ(array_first.register_array<ArrBoth>(), ecs::EStatus::Ok);
    EXPECT_EQ(array_first.register_component<ArrBoth>(), ecs::EStatus::DuplicateRegistration);
    EXPECT_NE(std::string(array_first.last_error()).find("array"), std::string::npos);
    ASSERT_EQ(array_first.build(), ecs::EStatus::Ok);
}

TEST(Arrays, ArrayAndComponentObserversCountApart)
{
    ecs::World world{cfg()};
    prepare(world);
    int array_removed = 0;
    int marker_removed = 0;
    const auto array_observer = world.observer<ecs::OnArrayRemoved<ArrItem>>(
        [&](ecs::Entity)
        {
            ++array_removed;
        });
    const auto marker_observer = world.observer<ecs::OnRemoved<ArrMarker>>(
        [&](ecs::Entity, const ArrMarker&)
        {
            ++marker_removed;
        });
    ASSERT_TRUE(array_observer.has_value());
    ASSERT_TRUE(marker_observer.has_value());

    // Dropping the array observer leaves the component observer counted, and back.
    ASSERT_EQ(world.remove_observer(array_observer.value()), ecs::EStatus::Ok);
    const ecs::Entity first = world.create();
    ASSERT_EQ(world.add<ArrMarker>(first, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.array_resize<ArrItem>(first, 1), ecs::EStatus::Ok);
    ASSERT_EQ(world.destroy(first), ecs::EStatus::Ok);
    EXPECT_EQ(marker_removed, 1);
    EXPECT_EQ(array_removed, 0);

    ASSERT_EQ(world.remove_observer(marker_observer.value()), ecs::EStatus::Ok);
    ASSERT_TRUE(world
                    .observer<ecs::OnArrayRemoved<ArrItem>>(
                        [&](ecs::Entity)
                        {
                            ++array_removed;
                        })
                    .has_value());
    const ecs::Entity second = world.create();
    ASSERT_EQ(world.add<ArrMarker>(second, {2}), ecs::EStatus::Ok);
    ASSERT_EQ(world.array_resize<ArrItem>(second, 1), ecs::EStatus::Ok);
    ASSERT_EQ(world.destroy(second), ecs::EStatus::Ok);
    EXPECT_EQ(marker_removed, 1);
    EXPECT_EQ(array_removed, 1);
}

TEST(Arrays, TheRemovedArrayIsReadOnlyInItsObserver)
{
    ecs::World world{cfg()};
    ASSERT_EQ(world.register_component<ArrMarker>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_array<ArrItem>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_array<ArrOther>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity entity = world.create();
    const ecs::Entity other = world.create();
    ecs::EStatus resize_self = ecs::EStatus::Ok;
    ecs::EStatus resize_other_type = ecs::EStatus::Internal;
    ecs::EStatus resize_other_entity = ecs::EStatus::Internal;
    std::size_t mut_size = 99;
    std::string message;
    int seen = -1;
    ASSERT_TRUE(world
                    .observer<ecs::OnArrayRemoved<ArrItem>>(
                        [&](ecs::Entity removed)
                        {
                            if (removed != entity)
                            {
                                return;
                            }

                            seen = world.array<ArrItem>(removed)[0].v;
                            resize_self = world.array_resize<ArrItem>(removed, 3);
                            message = world.last_error();
                            mut_size = world.array_mut<ArrItem>(removed).size();
                            resize_other_type = world.array_resize<ArrOther>(removed, 2);
                            resize_other_entity = world.array_resize<ArrItem>(other, 2);
                        })
                    .has_value());
    ASSERT_EQ(world.array_resize<ArrItem>(entity, 1), ecs::EStatus::Ok);
    world.array_mut<ArrItem>(entity)[0].v = 7;
    ASSERT_EQ(world.array_resize<ArrItem>(entity, 0), ecs::EStatus::Ok);
    EXPECT_EQ(seen, 7);
    EXPECT_EQ(resize_self, ecs::EStatus::AccessConflict);
    EXPECT_NE(message.find("OnArrayRemoved"), std::string::npos);
    EXPECT_EQ(mut_size, 0u);
    EXPECT_EQ(resize_other_type, ecs::EStatus::Ok);
    EXPECT_EQ(resize_other_entity, ecs::EStatus::Ok);
    EXPECT_EQ(world.array_count<ArrItem>(entity), 0u);
    EXPECT_EQ(world.array_count<ArrOther>(entity), 2u);
    EXPECT_EQ(world.array_count<ArrItem>(other), 2u);

    // Destroy takes the same path; after it the slot is free again.
    seen = -1;
    ASSERT_EQ(world.array_resize<ArrItem>(entity, 1), ecs::EStatus::Ok);
    world.array_mut<ArrItem>(entity)[0].v = 8;
    ASSERT_EQ(world.destroy(entity), ecs::EStatus::Ok);
    EXPECT_EQ(seen, 8);
    EXPECT_EQ(resize_self, ecs::EStatus::AccessConflict);
    EXPECT_EQ(world.array_resize<ArrItem>(other, 4), ecs::EStatus::Ok);
}

TEST(Arrays, SaveVersionFollowsWhatIsPresentAndEachLoads)
{
    // version 1: neither, 3: a disabled entity, 4: arrays, with or without disabled rows.
    struct Case
    {
        bool disable;
        bool items;
        std::uint32_t version;
    };
    const Case cases[] = {{false, false, 1u},
                          {true, false, 3u},
                          {false, true, 4u},
                          {true, true, 4u}};

    for (const Case& c : cases)
    {
        ecs::World world{cfg()};
        prepare(world);
        const ecs::Entity parked = world.create();
        const ecs::Entity awake = world.create();
        ASSERT_EQ(world.add<ArrMarker>(parked, {1}), ecs::EStatus::Ok);
        ASSERT_EQ(world.add<ArrMarker>(awake, {2}), ecs::EStatus::Ok);

        if (c.disable)
        {
            ASSERT_EQ(world.set_enabled(parked, false), ecs::EStatus::Ok);
        }

        if (c.items)
        {
            ASSERT_EQ(world.array_resize<ArrItem>(parked, 2), ecs::EStatus::Ok);
            world.array_mut<ArrItem>(parked)[1].v = 6;
        }

        auto blob = world.save();
        ASSERT_TRUE(blob.has_value());
        EXPECT_EQ(blob_version(blob.value()), c.version);
        ecs::World loaded{cfg()};
        prepare(loaded);
        ASSERT_EQ(loaded.load(blob.value()), ecs::EStatus::Ok);
        EXPECT_EQ(loaded.state_hash(), world.state_hash());
        EXPECT_EQ(loaded.is_enabled(parked), !c.disable);
        EXPECT_TRUE(loaded.is_enabled(awake));
        EXPECT_EQ(loaded.array_count<ArrItem>(parked), c.items ? 2u : 0u);
        EXPECT_EQ(loaded.query<const ArrMarker>().count(), c.disable ? 1u : 2u);

        if (c.items)
        {
            EXPECT_EQ(loaded.array<ArrItem>(parked)[1].v, 6);
        }
    }
}

TEST(Arrays, DisabledEntitiesKeepTheirArrays)
{
    ecs::World world{cfg()};
    prepare(world);
    int removed = 0;
    ASSERT_TRUE(world
                    .observer<ecs::OnArrayRemoved<ArrItem>>(
                        [&](ecs::Entity)
                        {
                            ++removed;
                        })
                    .has_value());
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<ArrMarker>(entity, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.array_resize<ArrItem>(entity, 2), ecs::EStatus::Ok);
    world.array_mut<ArrItem>(entity)[0].v = 4;
    const std::uint64_t enabled_hash = world.state_hash();
    ASSERT_EQ(world.set_enabled(entity, false), ecs::EStatus::Ok);
    const std::uint64_t disabled_hash = world.state_hash();
    EXPECT_NE(disabled_hash, enabled_hash);
    EXPECT_EQ(world.array<ArrItem>(entity)[0].v, 4);
    world.array_mut<ArrItem>(entity)[0].v = 5;
    EXPECT_NE(world.state_hash(), disabled_hash);

    const ecs::Entity copy = world.clone(entity);
    ASSERT_FALSE(copy.is_null());
    EXPECT_FALSE(world.is_enabled(copy));
    ASSERT_EQ(world.array_count<ArrItem>(copy), 2u);
    EXPECT_EQ(world.array<ArrItem>(copy)[0].v, 5);

    const ecs::PrefabId prefab = world.create_prefab();
    const ecs::Entity spawned = world.instantiate(prefab);
    ASSERT_FALSE(spawned.is_null());
    EXPECT_TRUE(world.is_enabled(spawned));
    EXPECT_EQ(world.array_count<ArrItem>(spawned), 0u);

    ASSERT_EQ(world.destroy(entity), ecs::EStatus::Ok);
    EXPECT_EQ(removed, 1);
    EXPECT_EQ(world.array_count<ArrItem>(entity), 0u);
    ASSERT_EQ(world.reset(), ecs::EStatus::Ok);
    ecs::World fresh{cfg()};
    prepare(fresh);
    EXPECT_EQ(world.state_hash(), fresh.state_hash());
}

TEST(Arrays, DeferredDisableAndResizeLandTogether)
{
    ParkAndGrow::enabled_inside = -1;
    ParkAndGrow::count_inside = -1;
    ecs::World world{cfg(4)};
    ASSERT_EQ(world.register_component<ArrMarker>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_array<ArrItem>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<ParkAndGrow>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<ArrMarker>(entity, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.update(0.f), ecs::EStatus::Ok);
    EXPECT_EQ(ParkAndGrow::enabled_inside, 1);
    EXPECT_EQ(ParkAndGrow::count_inside, 0);
    EXPECT_FALSE(world.is_enabled(entity));
    EXPECT_EQ(world.array_count<ArrItem>(entity), 5u);

    // The disabled row is skipped next frame, so nothing changes again.
    ParkAndGrow::count_inside = -1;
    ASSERT_EQ(world.update(0.f), ecs::EStatus::Ok);
    EXPECT_EQ(ParkAndGrow::count_inside, -1);
    EXPECT_EQ(world.array_count<ArrItem>(entity), 5u);
}

TEST(Arrays, EachChunkEntitiesIndexArrays)
{
    ecs::World world{cfg()};
    prepare(world);
    std::vector<ecs::Entity> made;

    for (int i = 0; i < 6; ++i)
    {
        const ecs::Entity entity = world.create();
        ASSERT_EQ(world.add<ArrMarker>(entity, {i}), ecs::EStatus::Ok);
        ASSERT_EQ(world.array_resize<ArrItem>(entity, static_cast<std::uint32_t>(i)),
                  ecs::EStatus::Ok);
        made.push_back(entity);
    }

    ASSERT_EQ(world.set_enabled(made[2], false), ecs::EStatus::Ok);
    int rows = 0;
    world.query<const ArrMarker>().each_chunk(
        [&](std::uint32_t count,
            const ecs::Entity* entities,
            ecs::ColumnSpan<const ArrMarker> column)
        {
            for (std::uint32_t i = 0; i < count; ++i)
            {
                ++rows;
                EXPECT_NE(entities[i], made[2]);
                EXPECT_EQ(world.array_count<ArrItem>(entities[i]),
                          static_cast<std::uint32_t>(column[i].id));
            }
        });
    EXPECT_EQ(rows, 5);
}

TEST(Arrays, LoadPastTheObserverCeilingKeepsObserversRunning)
{
    ecs::World source{cfg()};
    prepare(source);
    const ecs::Entity row = source.create();
    ASSERT_EQ(source.array_resize<ArrItem>(row, 1), ecs::EStatus::Ok);
    const auto blob = source.save();
    ASSERT_TRUE(blob.has_value());

    ecs::World world{cfg()};
    prepare(world);
    bool echo = true;
    int marked = 0;
    // Every OnArrayModified touches the array again, so the load's drain hits the ceiling.
    const auto touch = [&](ecs::Entity entity)
    {
        if (echo)
        {
            static_cast<void>(world.array_mut<ArrItem>(entity));
        }
    };
    ASSERT_TRUE(world.observer<ecs::OnArrayAdded<ArrItem>>(touch).has_value());
    ASSERT_TRUE(world.observer<ecs::OnArrayModified<ArrItem>>(touch).has_value());
    ASSERT_TRUE(world
                    .observer<ecs::OnAdded<ArrMarker>>(
                        [&](ecs::Entity, const ArrMarker&)
                        {
                            ++marked;
                        })
                    .status() == ecs::EStatus::Ok);

    EXPECT_EQ(world.load(blob.value()), ecs::EStatus::Internal);
    EXPECT_EQ(world.last_status(), ecs::EStatus::Internal);
    EXPECT_TRUE(world.alive(row));
    EXPECT_EQ(world.array_count<ArrItem>(row), 1u);

    // The load returned with the world usable: observers drain as before.
    echo = false;
    ASSERT_EQ(world.add<ArrMarker>(row, {1}), ecs::EStatus::Ok);
    EXPECT_EQ(marked, 1);
    ASSERT_EQ(world.array_resize<ArrItem>(row, 2), ecs::EStatus::Ok);
    EXPECT_EQ(world.array_count<ArrItem>(row), 2u);
}

#include "testing.hpp"

#include <ecs/ecs.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

struct EnPos
{
    int x;
};
ECS_COMPONENT(EnPos);

struct EnVel
{
    int y;
};
ECS_COMPONENT(EnVel);

struct EnLink
{
    int weight;
};
ECS_RELATION(EnLink);

struct EnChild
{
};
ECS_RELATION(EnChild);

namespace
{
    ecs::World open_world(std::uint32_t threads = 1)
    {
        ecs::WorldConfig config{};
        config.thread_count = threads;
        ecs::World world{config};
        EXPECT_EQ(world.register_component<EnPos>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_component<EnVel>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_relation<EnLink>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_relation<EnChild>(), ecs::EStatus::Ok);
        return world;
    }

    ecs::World make_world(std::uint32_t threads = 1)
    {
        ecs::World world = open_world(threads);
        EXPECT_EQ(world.build(), ecs::EStatus::Ok);
        return world;
    }

    std::uint32_t blob_version(std::span<const std::byte> bytes)
    {
        std::uint32_t version = 0;
        std::memcpy(&version, bytes.data() + 4, sizeof(version));
        return version;
    }

    int count_pos(ecs::World& world)
    {
        int n = 0;
        world.query<const EnPos>().each(
            [&](ecs::Entity, const EnPos&)
            {
                ++n;
            });
        return n;
    }

    struct AOff
    {
        static constexpr const char* ecs_name = "AOff";
        using Reads = ecs::Reads<EnPos>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [&](ecs::Entity entity, const EnPos&)
                {
                    ++visited;
                    saw_enabled = ctx.is_enabled(entity);
                    static_cast<void>(ctx.set_enabled(entity, false));
                });
        }

        static int visited;
        static bool saw_enabled;
    };

    int AOff::visited = 0;
    bool AOff::saw_enabled = false;

    struct BOn
    {
        static constexpr const char* ecs_name = "BOn";
        using Reads = ecs::Reads<EnPos>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [&](ecs::Entity entity, const EnPos&)
                {
                    ++visited;
                    static_cast<void>(ctx.set_enabled(entity, true));
                });
        }

        static int visited;
    };

    int BOn::visited = 0;

    struct OffEven
    {
        static constexpr const char* ecs_name = "OffEven";
        using Reads = ecs::Reads<EnPos>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [&](ecs::Entity entity, const EnPos& position)
                {
                    if ((position.x % 2) == 0)
                    {
                        static_cast<void>(ctx.set_enabled(entity, false));
                    }
                });
        }
    };

    struct OffOdd
    {
        static constexpr const char* ecs_name = "OffOdd";
        using Reads = ecs::Reads<EnVel>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [&](ecs::Entity entity, const EnVel& velocity)
                {
                    if ((velocity.y % 2) != 0)
                    {
                        static_cast<void>(ctx.set_enabled(entity, false));
                    }
                });
        }
    };

    struct ForeignOff
    {
        static constexpr const char* ecs_name = "ForeignOff";
        using Reads = ecs::Reads<EnPos>;
        static ecs::World* other;
        static ecs::Entity target;
        static ecs::EStatus status;

        void update(ecs::SystemContext&)
        {
            status = other->set_enabled(target, false);
        }
    };

    ecs::World* ForeignOff::other = nullptr;
    ecs::Entity ForeignOff::target{};
    ecs::EStatus ForeignOff::status = ecs::EStatus::Ok;
} // namespace

TEST(Enable, QueriesSkipDisabledRows)
{
    ecs::World world = make_world();
    std::vector<ecs::Entity> entities;

    for (int i = 0; i < 4; ++i)
    {
        const ecs::Entity entity = world.create();
        ASSERT_EQ(world.add<EnPos>(entity, {i}), ecs::EStatus::Ok);
        entities.push_back(entity);
    }

    EXPECT_TRUE(world.is_enabled(entities[1]));
    EXPECT_EQ(world.set_enabled(entities[1], false), ecs::EStatus::Ok);
    EXPECT_FALSE(world.is_enabled(entities[1]));
    EXPECT_EQ(world.set_enabled(entities[1], false), ecs::EStatus::Ok);
    EXPECT_EQ(world.get<EnPos>(entities[1])->x, 1);
    EXPECT_TRUE(world.has<EnPos>(entities[1]));
    EXPECT_EQ(count_pos(world), 3);
    EXPECT_EQ(world.query<const EnPos>().count(), 3u);
    EXPECT_EQ((world.query<const EnPos, ecs::IncludeDisabled>().count()), 4u);
    EXPECT_EQ((world.query<const EnPos, ecs::OnlyDisabled>().count()), 1u);
    EXPECT_EQ((world.query<const EnPos, ecs::IncludeDisabled, ecs::OnlyDisabled>().count()), 1u);

    std::vector<int> chunk_counts;
    world.query<const EnPos>().each_chunk(
        [&](std::uint32_t, ecs::ColumnSpan<const EnPos> span)
        {
            chunk_counts.push_back(static_cast<int>(span.size()));
        });
    ASSERT_EQ(chunk_counts.size(), 2u);
    EXPECT_EQ(chunk_counts[0], 1);
    EXPECT_EQ(chunk_counts[1], 2);

    chunk_counts.clear();
    world.query<const EnPos, ecs::IncludeDisabled>().each_chunk(
        [&](std::uint32_t, ecs::ColumnSpan<const EnPos> span)
        {
            chunk_counts.push_back(static_cast<int>(span.size()));
        });
    ASSERT_EQ(chunk_counts.size(), 1u);
    EXPECT_EQ(chunk_counts[0], 4);

    chunk_counts.clear();
    world.query<const EnPos, ecs::OnlyDisabled>().each_chunk(
        [&](std::uint32_t, ecs::ColumnSpan<const EnPos> span)
        {
            chunk_counts.push_back(static_cast<int>(span.size()));
        });
    ASSERT_EQ(chunk_counts.size(), 1u);
    EXPECT_EQ(chunk_counts[0], 1);

    std::vector<int> parallel;
    world.query<const EnPos>().parallel_each(
        [&](ecs::Entity, const EnPos& position)
        {
            parallel.push_back(position.x);
        });
    ASSERT_EQ(parallel.size(), 3u);
    EXPECT_EQ(parallel[0], 0);
    EXPECT_EQ(parallel[1], 2);
    EXPECT_EQ(parallel[2], 3);

    EXPECT_EQ(world.set_enabled(entities[1], true), ecs::EStatus::Ok);
    EXPECT_TRUE(world.is_enabled(entities[1]));
    EXPECT_EQ(world.query<const EnPos>().count(), 4u);
    EXPECT_EQ(world.set_enabled(entities[1], true), ecs::EStatus::Ok);
}

TEST(Enable, CleanChunkStaysOneSpan)
{
    ecs::World world = make_world();
    const ecs::Entity first = world.create();
    ASSERT_EQ(world.add<EnPos>(first, {0}), ecs::EStatus::Ok);
    const std::uint32_t cap = ecs::testing::chunk_capacity(world, first);
    ASSERT_GT(cap, 1u);

    for (std::uint32_t i = 1; i < cap; ++i)
    {
        const ecs::Entity entity = world.create();
        ASSERT_EQ(world.add<EnPos>(entity, {static_cast<int>(i)}), ecs::EStatus::Ok);
    }

    const ecs::Entity later = world.create();
    ASSERT_EQ(world.add<EnPos>(later, {99}), ecs::EStatus::Ok);
    ASSERT_EQ(world.set_enabled(later, false), ecs::EStatus::Ok);
    std::vector<std::uint32_t> sizes;
    world.query<const EnPos>().each_chunk(
        [&](std::uint32_t, ecs::ColumnSpan<const EnPos> span)
        {
            sizes.push_back(span.size());
        });
    ASSERT_FALSE(sizes.empty());
    EXPECT_EQ(sizes[0], cap);
}

TEST(Enable, DeferredInsideSystemAndWave)
{
    ecs::World world = open_world(4);
    ASSERT_EQ(world.register_system<AOff>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<BOn>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<EnPos>(entity, {1}), ecs::EStatus::Ok);
    AOff::visited = 0;
    BOn::visited = 0;
    AOff::saw_enabled = false;
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(AOff::visited, 1);
    EXPECT_EQ(BOn::visited, 1);
    EXPECT_TRUE(AOff::saw_enabled);
    EXPECT_TRUE(world.is_enabled(entity));
    EXPECT_EQ(world.query<const EnPos>().count(), 1u);
}

TEST(Enable, TwoSystemsDisableInOneWave)
{
    ecs::World world = open_world(4);
    ASSERT_EQ(world.register_system<OffEven>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<OffOdd>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity even = world.create();
    const ecs::Entity odd = world.create();
    ASSERT_EQ(world.add<EnPos>(even, {2}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<EnVel>(even, {2}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<EnPos>(odd, {3}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<EnVel>(odd, {3}), ecs::EStatus::Ok);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_FALSE(world.is_enabled(even));
    EXPECT_FALSE(world.is_enabled(odd));
    EXPECT_EQ(world.query<const EnPos>().count(), 0u);
}

TEST(Enable, ThreadCountDoesNotChangeHash)
{
    auto run = [](std::uint32_t threads)
    {
        ecs::World world = open_world(threads);
        EXPECT_EQ(world.register_system<OffEven>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.build(), ecs::EStatus::Ok);

        for (int i = 0; i < 32; ++i)
        {
            const ecs::Entity entity = world.create();
            EXPECT_EQ(world.add<EnPos>(entity, {i}), ecs::EStatus::Ok);
        }

        EXPECT_EQ(world.update(0.016f), ecs::EStatus::Ok);
        return world.state_hash();
    };
    EXPECT_EQ(run(1), run(4));
}

TEST(Enable, DestroySwapMoveAndDirectAccess)
{
    ecs::World world = make_world();
    const ecs::Entity a = world.create();
    const ecs::Entity b = world.create();
    const ecs::Entity c = world.create();
    ASSERT_EQ(world.add<EnPos>(a, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<EnPos>(b, {2}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<EnPos>(c, {3}), ecs::EStatus::Ok);
    ASSERT_EQ(world.set_enabled(c, false), ecs::EStatus::Ok);
    ASSERT_EQ(world.destroy(a), ecs::EStatus::Ok);
    EXPECT_FALSE(world.alive(a));
    EXPECT_TRUE(world.alive(c));
    EXPECT_FALSE(world.is_enabled(c));
    EXPECT_EQ(world.query<const EnPos>().count(), 1u);
    ASSERT_EQ(world.add<EnVel>(c, {7}), ecs::EStatus::Ok);
    EXPECT_FALSE(world.is_enabled(c));
    EXPECT_EQ((world.query<const EnPos, const EnVel>().count()), 0u);
    EXPECT_EQ((world.query<const EnPos, const EnVel, ecs::IncludeDisabled>().count()), 1u);
    ASSERT_EQ(world.destroy(c), ecs::EStatus::Ok);
    EXPECT_FALSE(world.alive(c));
    EXPECT_FALSE(world.is_enabled(c));
    EXPECT_EQ(world.query<const EnPos>().count(), 1u);
    const ecs::Entity stale = c;
    EXPECT_EQ(world.set_enabled(stale, true), ecs::EStatus::InvalidEntity);
    EXPECT_EQ(world.set_enabled(ecs::kNullEntity, false), ecs::EStatus::InvalidEntity);
    EXPECT_FALSE(world.is_enabled(ecs::kNullEntity));
}

TEST(Enable, ChangedAndAddedSkipDisabled)
{
    ecs::World world = make_world();
    EXPECT_EQ(world.query<ecs::Changed<const EnPos>>().count(), 0u);
    EXPECT_EQ(world.query<ecs::Added<const EnPos>>().count(), 0u);
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<EnPos>(entity, {4}), ecs::EStatus::Ok);
    EXPECT_EQ(world.query<ecs::Added<const EnPos>>().count(), 1u);
    ASSERT_EQ(world.set_enabled(entity, false), ecs::EStatus::Ok);
    EXPECT_EQ(world.query<ecs::Added<const EnPos>>().count(), 0u);
    EXPECT_EQ((world.query<ecs::Added<const EnPos>, ecs::IncludeDisabled>().count()), 1u);
    EXPECT_EQ(world.query<ecs::Changed<const EnPos>>().count(), 0u);
    ASSERT_NE(world.get_mut<EnPos>(entity), nullptr);
    EXPECT_EQ(world.query<ecs::Changed<const EnPos>>().count(), 0u);
    EXPECT_EQ((world.query<ecs::Changed<const EnPos>, ecs::IncludeDisabled>().count()), 1u);
    ASSERT_EQ(world.set_enabled(entity, true), ecs::EStatus::Ok);
    EXPECT_EQ(world.query<ecs::Changed<const EnPos>>().count(), 1u);
}

TEST(Enable, HashCloneResetAndPrefab)
{
    ecs::World world = make_world();
    ecs::World other = make_world();
    const ecs::Entity entity = world.create();
    const ecs::Entity twin = other.create();
    ASSERT_EQ(world.add<EnPos>(entity, {5}), ecs::EStatus::Ok);
    ASSERT_EQ(other.add<EnPos>(twin, {5}), ecs::EStatus::Ok);
    EXPECT_EQ(world.state_hash(), other.state_hash());
    ASSERT_EQ(world.set_enabled(entity, false), ecs::EStatus::Ok);
    EXPECT_NE(world.state_hash(), other.state_hash());
    ASSERT_EQ(world.set_enabled(entity, true), ecs::EStatus::Ok);
    EXPECT_EQ(world.state_hash(), other.state_hash());
    ASSERT_EQ(world.set_enabled(entity, false), ecs::EStatus::Ok);
    const ecs::Entity cloned = world.clone(entity);
    ASSERT_FALSE(cloned.is_null());
    EXPECT_FALSE(world.is_enabled(cloned));
    ASSERT_EQ(world.set_enabled(cloned, true), ecs::EStatus::Ok);
    EXPECT_FALSE(world.is_enabled(entity));
    EXPECT_TRUE(world.is_enabled(cloned));
    const ecs::PrefabId prefab = world.create_prefab();
    ASSERT_EQ(world.prefab_set<EnPos>(prefab, {8}), ecs::EStatus::Ok);
    const ecs::Entity spawned = world.instantiate(prefab);
    ASSERT_FALSE(spawned.is_null());
    EXPECT_TRUE(world.is_enabled(spawned));
    ecs::World fresh = make_world();
    ASSERT_EQ(world.reset(), ecs::EStatus::Ok);
    EXPECT_EQ(world.state_hash(), fresh.state_hash());
    const ecs::Entity next = world.create();
    ASSERT_EQ(world.add<EnPos>(next, {1}), ecs::EStatus::Ok);
    EXPECT_TRUE(world.is_enabled(next));
}

TEST(Enable, SaveLoadPreservesAndOldBlobsStayEnabled)
{
    ecs::World world = make_world();
    const ecs::Entity kept = world.create();
    const ecs::Entity dropped = world.create();
    ASSERT_EQ(world.add<EnPos>(kept, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<EnPos>(dropped, {2}), ecs::EStatus::Ok);
    const auto plain = world.save();
    ASSERT_TRUE(plain.has_value());
    EXPECT_EQ(blob_version(plain.value()), 1u);
    ASSERT_EQ(world.add_relation<EnLink>(kept, dropped, EnLink{3}), ecs::EStatus::Ok);
    const auto with_payload = world.save();
    ASSERT_TRUE(with_payload.has_value());
    EXPECT_EQ(blob_version(with_payload.value()), 2u);
    ASSERT_EQ(world.set_enabled(dropped, false), ecs::EStatus::Ok);
    const std::uint64_t hash = world.state_hash();
    const auto saved = world.save();
    ASSERT_TRUE(saved.has_value());
    EXPECT_EQ(blob_version(saved.value()), 3u);
    ecs::SaveSelection only_kept{};
    only_kept.entities = &kept;
    only_kept.entity_count = 1;
    const auto subset = world.save(only_kept);
    ASSERT_TRUE(subset.has_value());
    EXPECT_EQ(blob_version(subset.value()), 1u);
    const ecs::Entity extra = world.create();
    ASSERT_EQ(world.add<EnPos>(extra, {4}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<EnLink>(kept, extra, EnLink{5}), ecs::EStatus::Ok);
    const ecs::Entity enabled_pair[] = {kept, extra};
    ecs::SaveSelection enabled_only{};
    enabled_only.entities = enabled_pair;
    enabled_only.entity_count = 2;
    const auto enabled_blob = world.save(enabled_only);
    ASSERT_TRUE(enabled_blob.has_value());
    EXPECT_EQ(blob_version(enabled_blob.value()), 2u);

    ecs::World loaded = make_world();
    ASSERT_EQ(loaded.load(saved.value()), ecs::EStatus::Ok);
    EXPECT_TRUE(loaded.is_enabled(kept));
    EXPECT_FALSE(loaded.is_enabled(dropped));
    EXPECT_EQ(loaded.state_hash(), hash);
    EXPECT_TRUE(loaded.has_relation<EnLink>(kept, dropped));

    ecs::World from_v1 = make_world();
    ASSERT_EQ(from_v1.load(plain.value()), ecs::EStatus::Ok);
    EXPECT_TRUE(from_v1.is_enabled(kept));
    EXPECT_TRUE(from_v1.is_enabled(dropped));

    ecs::World from_v2 = make_world();
    ASSERT_EQ(from_v2.load(with_payload.value()), ecs::EStatus::Ok);
    EXPECT_TRUE(from_v2.is_enabled(kept));
    EXPECT_TRUE(from_v2.is_enabled(dropped));

    ecs::World appended = make_world();
    const ecs::Entity existing = appended.create();
    ASSERT_EQ(appended.add<EnPos>(existing, {9}), ecs::EStatus::Ok);
    ASSERT_EQ(appended.load(saved.value(), ecs::ELoadMode::Append), ecs::EStatus::Ok);
    EXPECT_TRUE(appended.is_enabled(existing));
    int disabled = 0;
    appended.query<const EnPos, ecs::OnlyDisabled>().each(
        [&](ecs::Entity, const EnPos& position)
        {
            ++disabled;
            EXPECT_EQ(position.x, 2);
        });
    EXPECT_EQ(disabled, 1);
}

TEST(Enable, RelationsSkipDisabledSource)
{
    ecs::World world = make_world();
    const ecs::Entity parent = world.create();
    const ecs::Entity child = world.create();
    const ecs::Entity grand = world.create();
    ASSERT_EQ(world.add_relation<EnChild>(child, parent), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<EnChild>(grand, child), ecs::EStatus::Ok);
    ASSERT_EQ(world.set_enabled(child, false), ecs::EStatus::Ok);
    int pairs = 0;
    world.each_relation<EnChild>(
        [&](ecs::Entity, ecs::Entity)
        {
            ++pairs;
        });
    EXPECT_EQ(pairs, 1);
    int to_parent = 0;
    world.each_relation_to<EnChild>(parent,
                                    [&](ecs::Entity)
                                    {
                                        ++to_parent;
                                    });
    EXPECT_EQ(to_parent, 0);
    int from_child = 0;
    world.each_relation_from<EnChild>(child,
                                      [&](ecs::Entity)
                                      {
                                          ++from_child;
                                      });
    EXPECT_EQ(from_child, 0);
    int from_grand = 0;
    world.each_relation_from<EnChild>(grand,
                                      [&](ecs::Entity target)
                                      {
                                          ++from_grand;
                                          EXPECT_EQ(target, child);
                                      });
    EXPECT_EQ(from_grand, 1);
    std::vector<ecs::Entity> down;
    world.each_descendants<EnChild>(parent,
                                    [&](ecs::Entity entity)
                                    {
                                        down.push_back(entity);
                                    });
    ASSERT_EQ(down.size(), 1u);
    EXPECT_EQ(down[0], grand);
    std::vector<ecs::Entity> up;
    world.each_ancestors<EnChild>(grand,
                                  [&](ecs::Entity entity)
                                  {
                                      up.push_back(entity);
                                  });
    ASSERT_EQ(up.size(), 1u);
    EXPECT_EQ(up[0], parent);
}

TEST(Enable, ParallelEachMatchesSerialAndDefers)
{
    ecs::World world = make_world(4);
    std::vector<ecs::Entity> entities;

    for (int i = 0; i < 64; ++i)
    {
        const ecs::Entity entity = world.create();
        ASSERT_EQ(world.add<EnPos>(entity, {i}), ecs::EStatus::Ok);
        entities.push_back(entity);

        if (i % 4 == 0)
        {
            ASSERT_EQ(world.set_enabled(entity, false), ecs::EStatus::Ok);
        }
    }

    std::vector<int> serial;
    world.query<const EnPos>().each(
        [&](ecs::Entity, const EnPos& position)
        {
            serial.push_back(position.x);
        });
    std::vector<int> parallel(64, -1);
    world.query<const EnPos>().parallel_each(
        [&](ecs::Entity, const EnPos& position)
        {
            parallel[static_cast<std::size_t>(position.x)] = position.x;
        });

    for (int value : serial)
    {
        EXPECT_EQ(parallel[static_cast<std::size_t>(value)], value);
    }

    EXPECT_EQ(static_cast<int>(serial.size()), 48);
    int seen = 0;
    world.query<EnPos>().parallel_each(
        [&](ecs::Entity entity, EnPos&)
        {
            ++seen;
            static_cast<void>(world.set_enabled(entity, false));
        });
    EXPECT_EQ(seen, 48);
    EXPECT_EQ(world.query<const EnPos>().count(), 0u);
}

TEST(Enable, ForeignWorldIsRejected)
{
    ecs::World world = open_world();
    ecs::World other = make_world();
    ASSERT_EQ(world.register_system<ForeignOff>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity home = world.create();
    const ecs::Entity away = other.create();
    ASSERT_EQ(world.add<EnPos>(home, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(other.add<EnPos>(away, {1}), ecs::EStatus::Ok);
    ForeignOff::other = &other;
    ForeignOff::target = away;
    ForeignOff::status = ecs::EStatus::Ok;
    EXPECT_EQ(world.update(0.016f), ecs::EStatus::AccessConflict);
    EXPECT_EQ(ForeignOff::status, ecs::EStatus::AccessConflict);
    EXPECT_TRUE(other.is_enabled(away));
}

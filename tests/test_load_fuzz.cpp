#include <ecs/OnAdded.hpp>
#include <ecs/OnRelationAdded.hpp>
#include <ecs/World.hpp>
#include <ecs/WorldConfig.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <cstring>
#include <random>
#include <vector>

struct FuzzP
{
    int value;
    float scale;
};
ECS_COMPONENT(FuzzP);

struct FuzzQ
{
    double depth;
};
ECS_COMPONENT(FuzzQ);

struct FuzzClock
{
    int tick;
};
ECS_COMPONENT_SINGLETON(FuzzClock);

struct FuzzLikes
{
};
ECS_RELATION(FuzzLikes);

struct FuzzChild
{
};
ECS_RELATION_CHILD(FuzzChild);

struct P
{
    int value;
    float scale;
};
ECS_COMPONENT(P);

struct Q
{
    double depth;
};
ECS_COMPONENT(Q);

struct G
{
    int tick;
};
ECS_COMPONENT_SINGLETON(G);

struct L
{
};
ECS_RELATION(L);

struct C
{
};
ECS_RELATION_CHILD(C);

struct Z
{
    int value;
};
ECS_COMPONENT(Z);

namespace
{
    ecs::WorldConfig cfg()
    {
        ecs::WorldConfig config{};
        config.thread_count = 1;
        config.max_entities = 256;
        return config;
    }

    void prepare(ecs::World& world)
    {
        ASSERT_EQ(world.register_component<FuzzP>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_component<FuzzQ>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_component<FuzzClock>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_relation<FuzzLikes>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_relation<FuzzChild>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    }

    std::vector<std::byte> sample_blob()
    {
        ecs::World world{cfg()};
        prepare(world);
        std::vector<ecs::Entity> entities;

        for (int i = 0; i < 12; ++i)
        {
            const ecs::Entity entity = world.create();
            entities.push_back(entity);
            EXPECT_EQ(world.add<FuzzP>(entity, {i, 1.5f}), ecs::EStatus::Ok);

            if ((i % 3) == 0)
            {
                EXPECT_EQ(world.add<FuzzQ>(entity, {i * 0.5}), ecs::EStatus::Ok);
            }
        }

        EXPECT_EQ(world.destroy(entities[0]), ecs::EStatus::Ok);
        EXPECT_EQ(world.add_relation<FuzzLikes>(entities[2], entities[3]), ecs::EStatus::Ok);
        EXPECT_EQ(world.add_relation<FuzzChild>(entities[4], entities[5]), ecs::EStatus::Ok);
        EXPECT_EQ(world.set_singleton<FuzzClock>({5}), ecs::EStatus::Ok);
        const ecs::PrefabId root = world.create_prefab();
        const ecs::Result<ecs::PrefabId> child = world.prefab_add_node(root);
        EXPECT_TRUE(child.has_value());
        EXPECT_EQ(world.prefab_set<FuzzP>(root, {1, 2.f}), ecs::EStatus::Ok);
        EXPECT_EQ(world.prefab_relate<FuzzChild>(child.value(), root), ecs::EStatus::Ok);
        const auto saved = world.save();
        EXPECT_TRUE(saved.has_value());
        return saved.value();
    }

    void expect_unchanged(const std::vector<std::byte>& bytes, ecs::ELoadMode mode)
    {
        ecs::World world{cfg()};
        prepare(world);
        const std::uint64_t hash = world.state_hash();
        const ecs::EntityIndex living = world.living_count();
        const ecs::EStatus status = world.load(bytes, mode);

        if (status != ecs::EStatus::Ok)
        {
            ecs::World twin{cfg()};
            prepare(twin);
            EXPECT_EQ(world.state_hash(), hash);
            EXPECT_EQ(world.state_hash(), twin.state_hash());
            EXPECT_EQ(world.living_count(), living);
            int left = 0;
            int right = 0;
            world.each_relation<FuzzLikes>(
                [&](ecs::Entity, ecs::Entity)
                {
                    ++left;
                });
            world.each_relation<FuzzChild>(
                [&](ecs::Entity, ecs::Entity)
                {
                    ++left;
                });
            twin.each_relation<FuzzLikes>(
                [&](ecs::Entity, ecs::Entity)
                {
                    ++right;
                });
            twin.each_relation<FuzzChild>(
                [&](ecs::Entity, ecs::Entity)
                {
                    ++right;
                });
            EXPECT_EQ(left, right);
            EXPECT_EQ(world.has_singleton<FuzzClock>(), twin.has_singleton<FuzzClock>());
            const ecs::Entity next = world.create();
            const ecs::Entity twin_next = twin.create();
            EXPECT_EQ(next.index, twin_next.index);
            EXPECT_EQ(next.generation, twin_next.generation);
            const ecs::PrefabId prefab = world.create_prefab();
            const ecs::PrefabId twin_prefab = twin.create_prefab();
            EXPECT_EQ(prefab.index, twin_prefab.index);
            EXPECT_EQ(prefab.generation, twin_prefab.generation);
        }
    }
} // namespace

TEST(LoadFuzz, TruncationAndBitFlipsLeaveTheWorld)
{
    const std::vector<std::byte> blob = sample_blob();
    ASSERT_GT(blob.size(), 40u);

    for (std::size_t end = 0; end < blob.size(); ++end)
    {
        const std::vector<std::byte> prefix(blob.begin(),
                                            blob.begin() + static_cast<std::ptrdiff_t>(end));
        expect_unchanged(prefix, ecs::ELoadMode::RestoreIds);
        expect_unchanged(prefix, ecs::ELoadMode::Append);
    }

    std::mt19937 generator{55};

    for (int sample = 0; sample < 40; ++sample)
    {
        std::vector<std::byte> flipped = blob;
        const int flips = 1 + static_cast<int>(generator() % 4u);

        for (int flip = 0; flip < flips; ++flip)
        {
            const std::size_t at = generator() % flipped.size();
            flipped[at] ^= std::byte{static_cast<unsigned char>(1u << (generator() % 8u))};
        }

        expect_unchanged(flipped,
                         (sample % 2) == 0 ? ecs::ELoadMode::RestoreIds : ecs::ELoadMode::Append);
    }
}

TEST(LoadFuzz, HugeCountsDoNotAbort)
{
    const std::vector<std::byte> blob = sample_blob();
    ASSERT_GT(blob.size(), 40u);
    const std::uint32_t huge = 0x7fffffffu;

    for (std::size_t field = 3; field < 10; ++field)
    {
        std::vector<std::byte> header(blob.begin(), blob.begin() + 40);
        std::memcpy(header.data() + field * 4, &huge, sizeof(huge));
        expect_unchanged(header, ecs::ELoadMode::RestoreIds);
    }

    std::vector<std::byte> at_count = blob;
    std::memcpy(at_count.data() + 28, &huge, sizeof(huge));
    expect_unchanged(at_count, ecs::ELoadMode::RestoreIds);

    if (blob.size() > 2013)
    {
        std::vector<std::byte> deep = blob;
        std::memcpy(deep.data() + 2009, &huge, sizeof(huge));
        expect_unchanged(deep, ecs::ELoadMode::RestoreIds);
    }
}

TEST(LoadFuzz, PatchedSlotGenerationDoesNotChangeTheNextId)
{
    ecs::WorldConfig config{};
    config.thread_count = 1;
    config.max_entities = 4096;
    ecs::World source{config};
    ASSERT_EQ(source.register_component<P>(), ecs::EStatus::Ok);
    ASSERT_EQ(source.register_component<Q>(), ecs::EStatus::Ok);
    ASSERT_EQ(source.register_component<G>(), ecs::EStatus::Ok);
    ASSERT_EQ(source.register_relation<L>(), ecs::EStatus::Ok);
    ASSERT_EQ(source.register_relation<C>(), ecs::EStatus::Ok);
    ASSERT_EQ(source.build(), ecs::EStatus::Ok);
    std::vector<ecs::Entity> entities;

    for (int i = 0; i < 40; ++i)
    {
        const ecs::Entity entity = source.create();
        entities.push_back(entity);
        ASSERT_EQ(source.add<P>(entity, {i, 1.5f}), ecs::EStatus::Ok);

        if ((i % 3) == 0)
        {
            ASSERT_EQ(source.add<Q>(entity, {i * 0.5}), ecs::EStatus::Ok);
        }
    }

    for (int i = 0; i < 40; i += 7)
    {
        ASSERT_EQ(source.destroy(entities[static_cast<std::size_t>(i)]), ecs::EStatus::Ok);
    }

    ASSERT_EQ(source.add_relation<L>(entities[2], entities[3]), ecs::EStatus::Ok);
    ASSERT_EQ(source.add_relation<C>(entities[4], entities[5]), ecs::EStatus::Ok);
    ASSERT_EQ(source.set_singleton<G>({5}), ecs::EStatus::Ok);
    const ecs::PrefabId root = source.create_prefab();
    const auto child = source.prefab_add_node(root);
    ASSERT_TRUE(child.has_value());
    ASSERT_EQ(source.prefab_set<P>(root, {1, 2.f}), ecs::EStatus::Ok);
    ASSERT_EQ(source.prefab_relate<C>(child.value(), root), ecs::EStatus::Ok);
    const auto saved = source.save();
    ASSERT_TRUE(saved.has_value());
    ASSERT_GT(saved.value().size(), 90u);
    std::vector<std::byte> patched = saved.value();
    const std::uint32_t huge = 0x7fffffffu;
    std::memcpy(patched.data() + 86, &huge, sizeof(huge));
    ecs::World world{config};
    ASSERT_EQ(world.register_component<P>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<Q>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<G>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_relation<L>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_relation<C>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    ecs::World twin{config};
    ASSERT_EQ(twin.register_component<P>(), ecs::EStatus::Ok);
    ASSERT_EQ(twin.register_component<Q>(), ecs::EStatus::Ok);
    ASSERT_EQ(twin.register_component<G>(), ecs::EStatus::Ok);
    ASSERT_EQ(twin.register_relation<L>(), ecs::EStatus::Ok);
    ASSERT_EQ(twin.register_relation<C>(), ecs::EStatus::Ok);
    ASSERT_EQ(twin.build(), ecs::EStatus::Ok);
    const ecs::EStatus status = world.load(patched);
    EXPECT_NE(status, ecs::EStatus::Ok);
    EXPECT_EQ(world.living_count(), 0u);
    EXPECT_FALSE(world.has_singleton<G>());
    const ecs::Entity next = world.create();
    const ecs::Entity twin_next = twin.create();
    EXPECT_EQ(next.index, twin_next.index);
    EXPECT_EQ(next.generation, twin_next.generation);
    const ecs::Entity first{1, 0};
    EXPECT_EQ(next, first);
}

TEST(LoadFuzz, DuplicateDirectoryNameLeavesNoEntities)
{
    ecs::WorldConfig config{};
    config.thread_count = 1;
    config.max_entities = 4096;
    ecs::World source{config};
    ASSERT_EQ(source.register_component<P>(), ecs::EStatus::Ok);
    ASSERT_EQ(source.register_component<Q>(), ecs::EStatus::Ok);
    ASSERT_EQ(source.register_component<G>(), ecs::EStatus::Ok);
    ASSERT_EQ(source.register_relation<L>(), ecs::EStatus::Ok);
    ASSERT_EQ(source.build(), ecs::EStatus::Ok);

    for (int i = 0; i < 40; ++i)
    {
        const ecs::Entity entity = source.create();
        ASSERT_EQ(source.add<P>(entity, {i, 1.5f}), ecs::EStatus::Ok);
    }

    const auto saved = source.save();
    ASSERT_TRUE(saved.has_value());
    ASSERT_GT(saved.value().size(), 54u);
    std::vector<std::byte> patched = saved.value();
    ASSERT_EQ(static_cast<unsigned>(patched[54]), 0x50u);
    patched[54] = std::byte{0x51};

    auto check = [&](ecs::ELoadMode mode, bool prefill)
    {
        ecs::World world{config};
        ASSERT_EQ(world.register_component<P>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_component<Q>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_component<G>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_relation<L>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.build(), ecs::EStatus::Ok);
        ecs::World twin{config};
        ASSERT_EQ(twin.register_component<P>(), ecs::EStatus::Ok);
        ASSERT_EQ(twin.register_component<Q>(), ecs::EStatus::Ok);
        ASSERT_EQ(twin.register_component<G>(), ecs::EStatus::Ok);
        ASSERT_EQ(twin.register_relation<L>(), ecs::EStatus::Ok);
        ASSERT_EQ(twin.build(), ecs::EStatus::Ok);

        if (prefill)
        {
            ASSERT_FALSE(world.create().is_null());
            ASSERT_FALSE(twin.create().is_null());
        }

        const std::uint64_t hash = world.state_hash();
        const ecs::EntityIndex living = world.living_count();
        EXPECT_EQ(world.load(patched, mode), ecs::EStatus::CorruptData);
        EXPECT_EQ(world.state_hash(), hash);
        EXPECT_EQ(world.living_count(), living);
        const ecs::Entity next = world.create();
        const ecs::Entity twin_next = twin.create();
        EXPECT_EQ(next.index, twin_next.index);
        EXPECT_EQ(next.generation, twin_next.generation);
    };

    check(ecs::ELoadMode::RestoreIds, false);
    check(ecs::ELoadMode::Append, false);
    check(ecs::ELoadMode::RestoreIds, true);
    check(ecs::ELoadMode::Append, true);
}

TEST(LoadFuzz, RepeatedSingletonStaysAtThePreviousValue)
{
    ecs::WorldConfig config{};
    config.thread_count = 1;
    config.max_entities = 64;
    ecs::World source{config};
    ASSERT_EQ(source.register_component<G>(), ecs::EStatus::Ok);
    ASSERT_EQ(source.build(), ecs::EStatus::Ok);
    ASSERT_EQ(source.set_singleton<G>({777}), ecs::EStatus::Ok);
    const auto saved = source.save();
    ASSERT_TRUE(saved.has_value());
    ASSERT_GE(saved.value().size(), 10u);
    ecs::World once{config};
    ASSERT_EQ(once.register_component<G>(), ecs::EStatus::Ok);
    ASSERT_EQ(once.build(), ecs::EStatus::Ok);
    EXPECT_EQ(once.load(saved.value()), ecs::EStatus::Ok);
    ASSERT_NE(once.singleton<G>(), nullptr);
    EXPECT_EQ(once.singleton<G>()->tick, 777);
    std::vector<std::byte> patched = saved.value();
    const std::uint32_t singleton_count = 2;
    std::memcpy(patched.data() + 28, &singleton_count, sizeof(singleton_count));
    const std::size_t record = 10;
    ASSERT_GE(patched.size(), record);
    std::vector<std::byte> extra(patched.end() - static_cast<std::ptrdiff_t>(record),
                                 patched.end());
    int second = 888;
    std::memcpy(extra.data() + extra.size() - sizeof(second), &second, sizeof(second));
    patched.insert(patched.end(), extra.begin(), extra.end());

    ecs::World world{config};
    ASSERT_EQ(world.register_component<G>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    ASSERT_EQ(world.set_singleton<G>({111}), ecs::EStatus::Ok);
    const std::uint64_t hash = world.state_hash();
    EXPECT_EQ(world.load(patched), ecs::EStatus::CorruptData);
    EXPECT_EQ(world.state_hash(), hash);
    ASSERT_NE(world.singleton<G>(), nullptr);
    EXPECT_EQ(world.singleton<G>()->tick, 111);
}

TEST(LoadFuzz, FailedLoadDoesNotRunObservers)
{
    ecs::WorldConfig config{};
    config.thread_count = 1;
    config.max_entities = 4;
    ecs::World source{config};
    ASSERT_EQ(source.register_component<P>(), ecs::EStatus::Ok);
    ASSERT_EQ(source.register_relation<L>(), ecs::EStatus::Ok);
    ASSERT_EQ(source.build(), ecs::EStatus::Ok);
    const ecs::Entity left = source.create();
    const ecs::Entity right = source.create();
    ASSERT_EQ(source.add<P>(left, {1, 1.f}), ecs::EStatus::Ok);
    ASSERT_EQ(source.add<P>(right, {2, 1.f}), ecs::EStatus::Ok);
    ASSERT_EQ(source.add_relation<L>(left, right), ecs::EStatus::Ok);
    const auto saved = source.save();
    ASSERT_TRUE(saved.has_value());

    ecs::World world{config};
    ASSERT_EQ(world.register_component<P>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<Z>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_relation<L>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    ASSERT_FALSE(world.create().is_null());
    ASSERT_FALSE(world.create().is_null());
    const std::uint64_t hash = world.state_hash();
    const ecs::EntityIndex living = world.living_count();
    ASSERT_TRUE(world
                    .observer<ecs::OnAdded<P>>(
                        [&](ecs::Entity entity, const P&)
                        {
                            const ecs::Entity created = world.create();
                            static_cast<void>(world.add<Z>(created, {1}));
                            static_cast<void>(world.destroy(entity));
                        })
                    .has_value());
    ASSERT_TRUE(world
                    .observer<ecs::OnRelationAdded<L>>(
                        [&](ecs::Entity, ecs::Entity target)
                        {
                            const ecs::Entity created = world.create();
                            static_cast<void>(world.add<Z>(created, {2}));
                            static_cast<void>(world.destroy(target));
                        })
                    .has_value());
    ecs::World twin{config};
    ASSERT_EQ(twin.register_component<P>(), ecs::EStatus::Ok);
    ASSERT_EQ(twin.register_component<Z>(), ecs::EStatus::Ok);
    ASSERT_EQ(twin.register_relation<L>(), ecs::EStatus::Ok);
    ASSERT_EQ(twin.build(), ecs::EStatus::Ok);
    ASSERT_FALSE(twin.create().is_null());
    ASSERT_FALSE(twin.create().is_null());
    EXPECT_EQ(world.load(saved.value(), ecs::ELoadMode::Append), ecs::EStatus::CapacityExceeded);
    EXPECT_EQ(world.state_hash(), hash);
    EXPECT_EQ(world.living_count(), living);
    EXPECT_EQ(world.query<Z>().count(), 0u);
    const ecs::Entity next = world.create();
    const ecs::Entity twin_next = twin.create();
    EXPECT_EQ(next.index, twin_next.index);
    EXPECT_EQ(next.generation, twin_next.generation);
    EXPECT_EQ(world.query<Z>().count(), 0u);
}

TEST(LoadFuzz, SuccessfulLoadFiresRelationObserversAfterCommit)
{
    ecs::WorldConfig config{};
    config.thread_count = 1;
    ecs::World source{config};
    ASSERT_EQ(source.register_relation<L>(), ecs::EStatus::Ok);
    ASSERT_EQ(source.register_component<Z>(), ecs::EStatus::Ok);
    ASSERT_EQ(source.build(), ecs::EStatus::Ok);
    const ecs::Entity left = source.create();
    const ecs::Entity right = source.create();
    ASSERT_EQ(source.add_relation<L>(left, right), ecs::EStatus::Ok);
    const auto saved = source.save();
    ASSERT_TRUE(saved.has_value());
    ecs::World world{config};
    ASSERT_EQ(world.register_relation<L>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<Z>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    int fired = 0;
    ASSERT_TRUE(world
                    .observer<ecs::OnRelationAdded<L>>(
                        [&](ecs::Entity, ecs::Entity)
                        {
                            ++fired;
                            const ecs::Entity created = world.create();
                            ASSERT_EQ(world.add<Z>(created, {3}), ecs::EStatus::Ok);
                        })
                    .has_value());
    EXPECT_EQ(world.load(saved.value()), ecs::EStatus::Ok);
    EXPECT_EQ(fired, 1);
    EXPECT_EQ(world.query<Z>().count(), 1u);
    int alive_rows = 0;
    world.query<Z>().each(
        [&](ecs::Entity entity, const Z&)
        {
            ++alive_rows;
            EXPECT_TRUE(world.alive(entity));
        });
    EXPECT_EQ(alive_rows, 1);
}

TEST(LoadFuzz, NestedFailedLoadKeepsOuterObserverEvents)
{
    ecs::WorldConfig wide{};
    wide.thread_count = 1;
    wide.max_entities = 64;
    ecs::World source{wide};
    ASSERT_EQ(source.register_component<P>(), ecs::EStatus::Ok);
    ASSERT_EQ(source.register_relation<L>(), ecs::EStatus::Ok);
    ASSERT_EQ(source.build(), ecs::EStatus::Ok);
    const ecs::Entity left = source.create();
    const ecs::Entity right = source.create();
    ASSERT_EQ(source.add<P>(left, {1, 1.f}), ecs::EStatus::Ok);
    ASSERT_EQ(source.add<P>(right, {2, 1.f}), ecs::EStatus::Ok);
    ASSERT_EQ(source.add_relation<L>(left, right), ecs::EStatus::Ok);
    const auto saved = source.save();
    ASSERT_TRUE(saved.has_value());

    ecs::World extra{wide};
    ASSERT_EQ(extra.register_component<P>(), ecs::EStatus::Ok);
    ASSERT_EQ(extra.build(), ecs::EStatus::Ok);
    ASSERT_EQ(extra.add<P>(extra.create(), {3, 1.f}), ecs::EStatus::Ok);
    ASSERT_EQ(extra.add<P>(extra.create(), {4, 1.f}), ecs::EStatus::Ok);
    const auto overflow = extra.save();
    ASSERT_TRUE(overflow.has_value());

    ecs::WorldConfig tight{};
    tight.thread_count = 1;
    tight.max_entities = 4;
    ecs::World world{tight};
    ASSERT_EQ(world.register_component<P>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_relation<L>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    int added = 0;
    int relations = 0;
    ASSERT_TRUE(world
                    .observer<ecs::OnAdded<P>>(
                        [&](ecs::Entity, const P&)
                        {
                            ++added;

                            if (added == 1)
                            {
                                const ecs::EStatus nested =
                                    world.load(overflow.value(), ecs::ELoadMode::Append);
                                EXPECT_EQ(nested, ecs::EStatus::CapacityExceeded);
                            }
                        })
                    .has_value());
    ASSERT_TRUE(world
                    .observer<ecs::OnRelationAdded<L>>(
                        [&](ecs::Entity, ecs::Entity)
                        {
                            ++relations;
                        })
                    .has_value());
    EXPECT_EQ(world.load(saved.value()), ecs::EStatus::Ok);
    EXPECT_EQ(added, 2);
    EXPECT_EQ(relations, 1);
    EXPECT_EQ(world.living_count(), 2u);
}

TEST(LoadScale, IndexedLoadStaysNearLinear)
{
    const int sizes[] = {10000, 100000, 1000000};
    double previous = 0.0;

    for (int count : sizes)
    {
        ecs::WorldConfig config{};
        config.thread_count = 1;
        config.max_entities = static_cast<ecs::EntityIndex>(count) + 8;
        ecs::World world{config};
        ASSERT_EQ(world.register_component<FuzzP>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_relation<FuzzLikes>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.build(), ecs::EStatus::Ok);
        std::vector<ecs::Entity> entities;
        entities.reserve(static_cast<std::size_t>(count));

        for (int i = 0; i < count; ++i)
        {
            const ecs::Entity entity = world.create();
            ASSERT_FALSE(entity.is_null());
            ASSERT_EQ(world.add<FuzzP>(entity, {i, 1.f}), ecs::EStatus::Ok);
            entities.push_back(entity);
        }

        for (int i = 0; i < count; ++i)
        {
            ASSERT_EQ(
                world.add_relation<FuzzLikes>(entities[static_cast<std::size_t>(i)],
                                              entities[static_cast<std::size_t>((i + 1) % count)]),
                ecs::EStatus::Ok);
        }

        const auto saved = world.save();
        ASSERT_TRUE(saved.has_value());
        ecs::World loaded{config};
        ASSERT_EQ(loaded.register_component<FuzzP>(), ecs::EStatus::Ok);
        ASSERT_EQ(loaded.register_relation<FuzzLikes>(), ecs::EStatus::Ok);
        ASSERT_EQ(loaded.build(), ecs::EStatus::Ok);
        const auto start = std::chrono::steady_clock::now();
        ASSERT_EQ(loaded.load(saved.value()), ecs::EStatus::Ok);
        const double elapsed =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
                .count();
        EXPECT_EQ(loaded.living_count(), static_cast<ecs::EntityIndex>(count));
        EXPECT_EQ(loaded.state_hash(), world.state_hash());

        if (previous > 0.0)
        {
            EXPECT_LT(elapsed, previous * 40.0) << count;
        }

        previous = std::max(elapsed, 0.01);
    }
}

#include <ecs/World.hpp>
#include <ecs/WorldConfig.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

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
            if (world.state_hash() != hash || world.living_count() != living)
            {
                ADD_FAILURE() << "st=" << static_cast<int>(status) << " bytes=" << bytes.size()
                              << " living=" << world.living_count();
            }

            EXPECT_EQ(world.state_hash(), hash);
            EXPECT_EQ(world.living_count(), living);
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

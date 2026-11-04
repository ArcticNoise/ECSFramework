#include <ecs/ComponentSerializer.hpp>
#include <ecs/World.hpp>
#include <ecs/WorldConfig.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <vector>

struct SavePos
{
    int x;
    int y;
};
ECS_COMPONENT(SavePos);

struct SaveClock
{
    int tick;
};
ECS_COMPONENT_SINGLETON(SaveClock);

struct SaveLikes
{
};
ECS_RELATION(SaveLikes);

namespace
{
    ecs::WorldConfig cfg()
    {
        ecs::WorldConfig config{};
        config.thread_count = 1;
        config.max_entities = 64;
        return config;
    }

    void prepare(ecs::World& world)
    {
        ASSERT_EQ(world.register_component<SavePos>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_component<SaveClock>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_relation<SaveLikes>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    }

    ecs::EStatus xor_write(const void* src,
                           std::byte* dst,
                           std::uint32_t capacity,
                           std::uint32_t* written,
                           void*)
    {
        if (written == nullptr)
        {
            return ecs::EStatus::InvalidComponent;
        }

        *written = static_cast<std::uint32_t>(sizeof(SavePos));

        if (capacity < sizeof(SavePos) || dst == nullptr || src == nullptr)
        {
            return ecs::EStatus::CapacityExceeded;
        }

        const auto* in = static_cast<const std::uint8_t*>(src);

        for (std::size_t i = 0; i < sizeof(SavePos); ++i)
        {
            dst[i] = static_cast<std::byte>(in[i] ^ 0x5Au);
        }

        return ecs::EStatus::Ok;
    }

    ecs::EStatus xor_read(const std::byte* src,
                          std::uint32_t size,
                          void* dst,
                          std::uint32_t* consumed,
                          void*)
    {
        if (size != sizeof(SavePos) || src == nullptr || dst == nullptr || consumed == nullptr)
        {
            return ecs::EStatus::CorruptData;
        }

        auto* out = static_cast<std::uint8_t*>(dst);

        for (std::size_t i = 0; i < sizeof(SavePos); ++i)
        {
            out[i] = static_cast<std::uint8_t>(src[i]) ^ 0x5Au;
        }

        *consumed = size;
        return ecs::EStatus::Ok;
    }
} // namespace

TEST(Serialize, RoundTripPreservesHashAndRecycleOrder)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::Entity first = world.create();
    const ecs::Entity second = world.create();
    const ecs::Entity third = world.create();
    ASSERT_EQ(world.add<SavePos>(second, {3, 4}), ecs::EStatus::Ok);
    ASSERT_EQ(world.set_singleton<SaveClock>({9}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<SaveLikes>(second, third), ecs::EStatus::Ok);
    ASSERT_EQ(world.destroy(first), ecs::EStatus::Ok);
    const std::uint64_t hash = world.state_hash();
    const ecs::Entity recycled = world.create();
    ASSERT_EQ(recycled.index, first.index);
    ASSERT_EQ(world.destroy(recycled), ecs::EStatus::Ok);
    const auto saved = world.save();
    ASSERT_TRUE(saved.has_value()) << static_cast<int>(saved.status());

    ecs::World loaded{cfg()};
    prepare(loaded);
    ASSERT_EQ(loaded.load(saved.value()), ecs::EStatus::Ok);
    EXPECT_EQ(loaded.state_hash(), hash);
    EXPECT_TRUE(loaded.alive(second));
    EXPECT_EQ(loaded.get<SavePos>(second)->x, 3);
    EXPECT_EQ(loaded.singleton<SaveClock>()->tick, 9);
    EXPECT_TRUE(loaded.has_relation<SaveLikes>(second, third));
    const ecs::Entity again = loaded.create();
    EXPECT_EQ(again.index, first.index);
    EXPECT_EQ(again.generation, recycled.generation + 1);
}

TEST(Serialize, AppendRemapsRelations)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    ASSERT_EQ(world.add<SavePos>(source, {1, 2}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<SaveLikes>(source, target), ecs::EStatus::Ok);
    const auto saved = world.save();
    ASSERT_TRUE(saved.has_value());

    ecs::World loaded{cfg()};
    prepare(loaded);
    const ecs::Entity existing = loaded.create();
    ASSERT_EQ(loaded.load(saved.value(), ecs::ELoadMode::Append), ecs::EStatus::Ok);
    EXPECT_TRUE(loaded.alive(existing));
    EXPECT_EQ(loaded.living_count(), 3u);
    int links = 0;
    ecs::Entity seen_source{};
    ecs::Entity seen_target{};
    loaded.each_relation<SaveLikes>(
        [&](ecs::Entity from, ecs::Entity to)
        {
            ++links;
            seen_source = from;
            seen_target = to;
        });
    EXPECT_EQ(links, 1);
    EXPECT_NE(seen_source, source);
    EXPECT_NE(seen_target, target);
    EXPECT_EQ(loaded.get<SavePos>(seen_source)->x, 1);
    EXPECT_TRUE(loaded.alive(seen_source));
    EXPECT_TRUE(loaded.alive(seen_target));
}

TEST(Serialize, CorruptInputDoesNotMutate)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<SavePos>(entity, {8, 9}), ecs::EStatus::Ok);
    const auto saved = world.save();
    ASSERT_TRUE(saved.has_value());
    const std::uint64_t hash = world.state_hash();

    EXPECT_EQ(world.load({}), ecs::EStatus::CorruptData);
    std::vector<std::byte> tiny(3);
    EXPECT_EQ(world.load(tiny), ecs::EStatus::CorruptData);
    auto bad_magic = saved.value();
    bad_magic[0] = std::byte{0};
    EXPECT_EQ(world.load(bad_magic), ecs::EStatus::CorruptData);
    auto bad_version = saved.value();
    bad_version[4] = std::byte{9};
    EXPECT_EQ(world.load(bad_version), ecs::EStatus::CorruptData);
    auto truncated = saved.value();
    truncated.resize(truncated.size() / 2);
    EXPECT_EQ(world.load(truncated), ecs::EStatus::CorruptData);
    EXPECT_EQ(world.state_hash(), hash);
    EXPECT_TRUE(world.alive(entity));

    ecs::World other{cfg()};
    ASSERT_EQ(other.register_component<SaveClock>(), ecs::EStatus::Ok);
    ASSERT_EQ(other.build(), ecs::EStatus::Ok);
    EXPECT_EQ(other.load(saved.value()), ecs::EStatus::InvalidComponent);
    EXPECT_EQ(other.living_count(), 0u);
}

TEST(Serialize, CustomSerializerRoundTrips)
{
    ecs::World world{cfg()};
    prepare(world);
    ecs::ComponentSerializer serializer;
    serializer.write = &xor_write;
    serializer.read = &xor_read;
    ASSERT_EQ(world.set_serializer<SavePos>(serializer), ecs::EStatus::Ok);
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<SavePos>(entity, {11, 22}), ecs::EStatus::Ok);
    const auto custom = world.save();
    ASSERT_TRUE(custom.has_value());
    ecs::World raw_world{cfg()};
    prepare(raw_world);
    const ecs::Entity raw_entity = raw_world.create();
    ASSERT_EQ(raw_world.add<SavePos>(raw_entity, {11, 22}), ecs::EStatus::Ok);
    const auto raw = raw_world.save();
    ASSERT_TRUE(raw.has_value());
    EXPECT_NE(custom.value(), raw.value());

    ecs::World loaded{cfg()};
    prepare(loaded);
    ASSERT_EQ(loaded.set_serializer<SavePos>(serializer), ecs::EStatus::Ok);
    ASSERT_EQ(loaded.load(custom.value()), ecs::EStatus::Ok);
    EXPECT_EQ(loaded.state_hash(), world.state_hash());
    EXPECT_EQ(loaded.get<SavePos>(entity)->y, 22);
}

TEST(Serialize, SubsetOmitsOtherEntities)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::Entity keep = world.create();
    const ecs::Entity drop = world.create();
    ASSERT_EQ(world.add<SavePos>(keep, {1, 1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<SavePos>(drop, {2, 2}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<SaveLikes>(keep, drop), ecs::EStatus::Ok);
    ecs::SaveSelection selection;
    selection.entities = &keep;
    selection.entity_count = 1;
    const auto saved = world.save(selection);
    ASSERT_TRUE(saved.has_value());
    ecs::World loaded{cfg()};
    prepare(loaded);
    ASSERT_EQ(loaded.load(saved.value()), ecs::EStatus::Ok);
    EXPECT_TRUE(loaded.alive(keep));
    EXPECT_FALSE(loaded.alive(drop));
    EXPECT_EQ(loaded.get<SavePos>(keep)->x, 1);
    EXPECT_FALSE(loaded.has_relation<SaveLikes>(keep, drop));
}

TEST(Serialize, SaveBeforeBuildIsRejected)
{
    ecs::World world;
    const auto saved = world.save();
    EXPECT_FALSE(saved.has_value());
    EXPECT_EQ(saved.status(), ecs::EStatus::WorldNotBuilt);
}

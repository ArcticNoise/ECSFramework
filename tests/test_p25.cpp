#include <ecs/World.hpp>
#include <ecs/WorldConfig.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

struct P25Link
{
    ecs::Entity target;
    int value;
};
ECS_COMPONENT(P25Link);

struct P25Pair
{
    ecs::Entity first;
    ecs::Entity second;
};
ECS_COMPONENT(P25Pair);

struct P25Owner
{
    ecs::Entity owner;
};
ECS_COMPONENT_SINGLETON(P25Owner);

struct P25Weight
{
    ecs::Entity via;
    int value;
};
ECS_RELATION(P25Weight);

struct P25Likes
{
};
ECS_RELATION(P25Likes);

struct P25Many
{
    ecs::Entity handles[17];
};
ECS_COMPONENT(P25Many);

namespace
{
    ecs::WorldConfig cfg()
    {
        ecs::WorldConfig config{};
        config.thread_count = 1;
        config.max_entities = 64;
        return config;
    }

    void register_types(ecs::World& world)
    {
        ASSERT_EQ(world.register_component<P25Link>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_component<P25Pair>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_component<P25Owner>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_relation<P25Weight>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_relation<P25Likes>(), ecs::EStatus::Ok);
    }

    void declare_offsets(ecs::World& world)
    {
        ASSERT_EQ(world.set_entity_offsets<P25Link>(&P25Link::target), ecs::EStatus::Ok);
        ASSERT_EQ(world.set_entity_offsets<P25Pair>(&P25Pair::first, &P25Pair::second),
                  ecs::EStatus::Ok);
        ASSERT_EQ(world.set_entity_offsets<P25Owner>(&P25Owner::owner), ecs::EStatus::Ok);
        ASSERT_EQ(world.set_entity_offsets<P25Weight>(&P25Weight::via), ecs::EStatus::Ok);
    }

    void prepare(ecs::World& world)
    {
        register_types(world);
        declare_offsets(world);
        ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    }
} // namespace

TEST(P25, AppendRemapsComponentEntity)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    ASSERT_EQ(world.add<P25Link>(source, {target, 4}), ecs::EStatus::Ok);
    const auto saved = world.save();
    ASSERT_TRUE(saved.has_value());

    ecs::World loaded{cfg()};
    prepare(loaded);
    const ecs::Entity existing = loaded.create();
    ASSERT_EQ(loaded.load(saved.value(), ecs::ELoadMode::Append), ecs::EStatus::Ok);
    EXPECT_TRUE(loaded.alive(existing));
    EXPECT_EQ(loaded.living_count(), 3u);

    ecs::Entity loaded_source{};
    loaded.query<P25Link>().each(
        [&](ecs::Entity entity, const P25Link&)
        {
            loaded_source = entity;
        });
    ASSERT_TRUE(loaded.alive(loaded_source));
    const P25Link* link = loaded.get<P25Link>(loaded_source);
    ASSERT_NE(link, nullptr);
    EXPECT_EQ(link->value, 4);
    EXPECT_NE(link->target, target);
    EXPECT_TRUE(loaded.alive(link->target));
    EXPECT_NE(link->target, loaded_source);
    EXPECT_NE(link->target, existing);
}

TEST(P25, AppendNullStaysNull)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::Entity source = world.create();
    ASSERT_EQ(world.add<P25Link>(source, {ecs::kNullEntity, 1}), ecs::EStatus::Ok);
    const auto saved = world.save();
    ASSERT_TRUE(saved.has_value());

    ecs::World loaded{cfg()};
    prepare(loaded);
    ASSERT_EQ(loaded.create().is_null(), false);
    ASSERT_EQ(loaded.load(saved.value(), ecs::ELoadMode::Append), ecs::EStatus::Ok);
    ecs::Entity loaded_source{};
    loaded.query<P25Link>().each(
        [&](ecs::Entity entity, const P25Link&)
        {
            loaded_source = entity;
        });
    const P25Link* link = loaded.get<P25Link>(loaded_source);
    ASSERT_NE(link, nullptr);
    EXPECT_TRUE(link->target.is_null());
}

TEST(P25, AppendDeadHandleBecomesNull)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    ASSERT_EQ(world.add<P25Link>(source, {target, 2}), ecs::EStatus::Ok);
    ASSERT_EQ(world.destroy(target), ecs::EStatus::Ok);
    const auto saved = world.save();
    ASSERT_TRUE(saved.has_value());

    ecs::World loaded{cfg()};
    prepare(loaded);
    ASSERT_EQ(loaded.create().is_null(), false);
    ASSERT_EQ(loaded.load(saved.value(), ecs::ELoadMode::Append), ecs::EStatus::Ok);
    ecs::Entity loaded_source{};
    loaded.query<P25Link>().each(
        [&](ecs::Entity entity, const P25Link&)
        {
            loaded_source = entity;
        });
    const P25Link* link = loaded.get<P25Link>(loaded_source);
    ASSERT_NE(link, nullptr);
    EXPECT_TRUE(link->target.is_null());
}

TEST(P25, AppendMissingBlobHandleBecomesNull)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    ASSERT_EQ(world.add<P25Link>(source, {target, 3}), ecs::EStatus::Ok);
    ecs::SaveSelection selection;
    selection.entities = &source;
    selection.entity_count = 1;
    const auto saved = world.save(selection);
    ASSERT_TRUE(saved.has_value());

    ecs::World loaded{cfg()};
    prepare(loaded);
    ASSERT_EQ(loaded.create().is_null(), false);
    ASSERT_EQ(loaded.load(saved.value(), ecs::ELoadMode::Append), ecs::EStatus::Ok);
    ecs::Entity loaded_source{};
    loaded.query<P25Link>().each(
        [&](ecs::Entity entity, const P25Link&)
        {
            loaded_source = entity;
        });
    const P25Link* link = loaded.get<P25Link>(loaded_source);
    ASSERT_NE(link, nullptr);
    EXPECT_TRUE(link->target.is_null());
}

TEST(P25, RestoreIdsKeepsEntityFields)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    ASSERT_EQ(world.add<P25Link>(source, {target, 8}), ecs::EStatus::Ok);
    ASSERT_EQ(world.set_singleton<P25Owner>({target}), ecs::EStatus::Ok);
    const std::uint64_t hash = world.state_hash();
    const auto saved = world.save();
    ASSERT_TRUE(saved.has_value());

    ecs::World loaded{cfg()};
    prepare(loaded);
    ASSERT_EQ(loaded.load(saved.value()), ecs::EStatus::Ok);
    EXPECT_EQ(loaded.state_hash(), hash);
    const P25Link* link = loaded.get<P25Link>(source);
    ASSERT_NE(link, nullptr);
    EXPECT_EQ(link->target, target);
    EXPECT_EQ(link->value, 8);
    const P25Owner* owner = loaded.singleton<P25Owner>();
    ASSERT_NE(owner, nullptr);
    EXPECT_EQ(owner->owner, target);
}

TEST(P25, SaveBytesMatchWithoutDeclaration)
{
    ecs::World plain{cfg()};
    register_types(plain);
    ASSERT_EQ(plain.build(), ecs::EStatus::Ok);
    const ecs::Entity source = plain.create();
    const ecs::Entity target = plain.create();
    ASSERT_EQ(plain.add<P25Link>(source, {target, 5}), ecs::EStatus::Ok);
    const auto without = plain.save();
    ASSERT_TRUE(without.has_value());

    ecs::World marked{cfg()};
    prepare(marked);
    const ecs::Entity marked_source = marked.create();
    const ecs::Entity marked_target = marked.create();
    ASSERT_EQ(marked.add<P25Link>(marked_source, {marked_target, 5}), ecs::EStatus::Ok);
    const auto with = marked.save();
    ASSERT_TRUE(with.has_value());
    EXPECT_EQ(without.value(), with.value());
}

TEST(P25, DestinationDeclarationRemapsOldBlob)
{
    ecs::World world{cfg()};
    register_types(world);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    ASSERT_EQ(world.add<P25Link>(source, {target, 9}), ecs::EStatus::Ok);
    const auto saved = world.save();
    ASSERT_TRUE(saved.has_value());

    ecs::World loaded{cfg()};
    prepare(loaded);
    ASSERT_EQ(loaded.create().is_null(), false);
    ASSERT_EQ(loaded.load(saved.value(), ecs::ELoadMode::Append), ecs::EStatus::Ok);
    ecs::Entity loaded_source{};
    loaded.query<P25Link>().each(
        [&](ecs::Entity entity, const P25Link&)
        {
            loaded_source = entity;
        });
    const P25Link* link = loaded.get<P25Link>(loaded_source);
    ASSERT_NE(link, nullptr);
    EXPECT_TRUE(loaded.alive(link->target));
    EXPECT_NE(link->target, target);
}

TEST(P25, UndeclaredTypeDoesNotRemap)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    ASSERT_EQ(world.add<P25Link>(source, {target, 6}), ecs::EStatus::Ok);
    const auto saved = world.save();
    ASSERT_TRUE(saved.has_value());

    ecs::World loaded{cfg()};
    register_types(loaded);
    ASSERT_EQ(loaded.build(), ecs::EStatus::Ok);
    ASSERT_EQ(loaded.create().is_null(), false);
    ASSERT_EQ(loaded.load(saved.value(), ecs::ELoadMode::Append), ecs::EStatus::Ok);
    ecs::Entity loaded_source{};
    loaded.query<P25Link>().each(
        [&](ecs::Entity entity, const P25Link&)
        {
            loaded_source = entity;
        });
    const P25Link* link = loaded.get<P25Link>(loaded_source);
    ASSERT_NE(link, nullptr);
    EXPECT_EQ(link->target, target);
}

TEST(P25, BadDeclarationIsRejected)
{
    ecs::World world{cfg()};
    register_types(world);
    ASSERT_EQ(world.set_entity_offsets<P25Link>(&P25Link::target), ecs::EStatus::Ok);

    const std::uint32_t unaligned[] = {1};
    EXPECT_EQ(world.set_entity_offsets<P25Link>(unaligned, 1), ecs::EStatus::InvalidComponent);

    const std::uint32_t oob[] = {static_cast<std::uint32_t>(sizeof(P25Link))};
    EXPECT_EQ(world.set_entity_offsets<P25Link>(oob, 1), ecs::EStatus::InvalidComponent);

    const std::uint32_t overlap[] = {0, 0};
    EXPECT_EQ(world.set_entity_offsets<P25Link>(overlap, 2), ecs::EStatus::InvalidComponent);

    EXPECT_EQ(world.set_entity_offsets<P25Link>(static_cast<const std::uint32_t*>(nullptr), 1),
              ecs::EStatus::InvalidComponent);
    EXPECT_EQ(world.set_entity_offsets<P25Link>(unaligned, 0), ecs::EStatus::InvalidComponent);

    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    ASSERT_EQ(world.add<P25Link>(source, {target, 7}), ecs::EStatus::Ok);
    const auto saved = world.save();
    ASSERT_TRUE(saved.has_value());

    ecs::World loaded{cfg()};
    register_types(loaded);
    ASSERT_EQ(loaded.set_entity_offsets<P25Link>(&P25Link::target), ecs::EStatus::Ok);
    EXPECT_EQ(loaded.set_entity_offsets<P25Link>(overlap, 2), ecs::EStatus::InvalidComponent);
    ASSERT_EQ(loaded.build(), ecs::EStatus::Ok);
    ASSERT_EQ(loaded.create().is_null(), false);
    ASSERT_EQ(loaded.load(saved.value(), ecs::ELoadMode::Append), ecs::EStatus::Ok);
    ecs::Entity loaded_source{};
    loaded.query<P25Link>().each(
        [&](ecs::Entity entity, const P25Link&)
        {
            loaded_source = entity;
        });
    const P25Link* link = loaded.get<P25Link>(loaded_source);
    ASSERT_NE(link, nullptr);
    EXPECT_TRUE(loaded.alive(link->target));
    EXPECT_NE(link->target, target);
}

TEST(P25, AppendRemapsRelationPayload)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    const ecs::Entity via = world.create();
    ASSERT_EQ(world.add_relation<P25Weight>(source, target, {via, 11}), ecs::EStatus::Ok);
    const auto saved = world.save();
    ASSERT_TRUE(saved.has_value());

    ecs::World loaded{cfg()};
    prepare(loaded);
    ASSERT_EQ(loaded.create().is_null(), false);
    ASSERT_EQ(loaded.load(saved.value(), ecs::ELoadMode::Append), ecs::EStatus::Ok);
    ecs::Entity loaded_source{};
    ecs::Entity loaded_target{};
    loaded.each_relation<P25Weight>(
        [&](ecs::Entity from, ecs::Entity to)
        {
            loaded_source = from;
            loaded_target = to;
        });
    const P25Weight* payload = loaded.get_relation<P25Weight>(loaded_source, loaded_target);
    ASSERT_NE(payload, nullptr);
    EXPECT_EQ(payload->value, 11);
    EXPECT_TRUE(loaded.alive(payload->via));
    EXPECT_NE(payload->via, via);
    EXPECT_NE(payload->via, loaded_source);
    EXPECT_NE(payload->via, loaded_target);
}

TEST(P25, AppendRemapsSingletonEntity)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::Entity owner = world.create();
    ASSERT_EQ(world.set_singleton<P25Owner>({owner}), ecs::EStatus::Ok);
    const auto saved = world.save();
    ASSERT_TRUE(saved.has_value());

    ecs::World loaded{cfg()};
    prepare(loaded);
    ASSERT_EQ(loaded.create().is_null(), false);
    ASSERT_EQ(loaded.load(saved.value(), ecs::ELoadMode::Append), ecs::EStatus::Ok);
    const P25Owner* loaded_owner = loaded.singleton<P25Owner>();
    ASSERT_NE(loaded_owner, nullptr);
    EXPECT_TRUE(loaded.alive(loaded_owner->owner));
    EXPECT_NE(loaded_owner->owner, owner);
}

TEST(P25, AppendRemapsTwoFields)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::Entity holder = world.create();
    const ecs::Entity first = world.create();
    const ecs::Entity second = world.create();
    ASSERT_EQ(world.add<P25Pair>(holder, {first, second}), ecs::EStatus::Ok);
    const auto saved = world.save();
    ASSERT_TRUE(saved.has_value());

    ecs::World loaded{cfg()};
    prepare(loaded);
    ASSERT_EQ(loaded.create().is_null(), false);
    ASSERT_EQ(loaded.load(saved.value(), ecs::ELoadMode::Append), ecs::EStatus::Ok);
    ecs::Entity loaded_holder{};
    loaded.query<P25Pair>().each(
        [&](ecs::Entity entity, const P25Pair&)
        {
            loaded_holder = entity;
        });
    const P25Pair* pair = loaded.get<P25Pair>(loaded_holder);
    ASSERT_NE(pair, nullptr);
    EXPECT_TRUE(loaded.alive(pair->first));
    EXPECT_TRUE(loaded.alive(pair->second));
    EXPECT_NE(pair->first, first);
    EXPECT_NE(pair->second, second);
    EXPECT_NE(pair->first, pair->second);
}

TEST(P25, CloneCopiesEntityFieldsWithoutRemap)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    ASSERT_EQ(world.add<P25Link>(source, {target, 12}), ecs::EStatus::Ok);
    const ecs::Entity copied = world.clone(source);
    ASSERT_FALSE(copied.is_null());
    const P25Link* link = world.get<P25Link>(copied);
    ASSERT_NE(link, nullptr);
    EXPECT_EQ(link->target, target);
    EXPECT_EQ(link->value, 12);
}

TEST(P25, PrefabInstantiateCopiesEntityFieldsWithoutRemap)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::Entity target = world.create();
    const ecs::PrefabId prefab = world.create_prefab();
    ASSERT_EQ(world.prefab_set<P25Link>(prefab, {target, 13}), ecs::EStatus::Ok);
    const ecs::Entity instance = world.instantiate(prefab);
    ASSERT_FALSE(instance.is_null());
    const P25Link* link = world.get<P25Link>(instance);
    ASSERT_NE(link, nullptr);
    EXPECT_EQ(link->target, target);
    EXPECT_EQ(link->value, 13);
}

TEST(P25, RawOffsetDeclarationRemaps)
{
    ecs::World world{cfg()};
    register_types(world);
    const std::uint32_t offset = static_cast<std::uint32_t>(offsetof(P25Link, target));
    ASSERT_EQ(world.set_entity_offsets<P25Link>(&offset, 1), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    ASSERT_EQ(world.add<P25Link>(source, {target, 14}), ecs::EStatus::Ok);
    const auto saved = world.save();
    ASSERT_TRUE(saved.has_value());

    ecs::World loaded{cfg()};
    register_types(loaded);
    ASSERT_EQ(loaded.set_entity_offsets<P25Link>(&offset, 1), ecs::EStatus::Ok);
    ASSERT_EQ(loaded.build(), ecs::EStatus::Ok);
    ASSERT_EQ(loaded.create().is_null(), false);
    ASSERT_EQ(loaded.load(saved.value(), ecs::ELoadMode::Append), ecs::EStatus::Ok);
    ecs::Entity loaded_source{};
    loaded.query<P25Link>().each(
        [&](ecs::Entity entity, const P25Link&)
        {
            loaded_source = entity;
        });
    const P25Link* link = loaded.get<P25Link>(loaded_source);
    ASSERT_NE(link, nullptr);
    EXPECT_TRUE(loaded.alive(link->target));
    EXPECT_NE(link->target, target);
}

TEST(P25, AppendStaleGenerationBecomesNull)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    ASSERT_EQ(world.add<P25Link>(source, {target, 15}), ecs::EStatus::Ok);
    ASSERT_EQ(world.destroy(target), ecs::EStatus::Ok);
    const ecs::Entity reused = world.create();
    ASSERT_EQ(reused.index, target.index);
    ASSERT_NE(reused.generation, target.generation);
    const auto saved = world.save();
    ASSERT_TRUE(saved.has_value());

    ecs::World loaded{cfg()};
    prepare(loaded);
    ASSERT_EQ(loaded.create().is_null(), false);
    ASSERT_EQ(loaded.load(saved.value(), ecs::ELoadMode::Append), ecs::EStatus::Ok);
    EXPECT_EQ(loaded.living_count(), 3u);
    ecs::Entity loaded_source{};
    loaded.query<P25Link>().each(
        [&](ecs::Entity entity, const P25Link&)
        {
            loaded_source = entity;
        });
    const P25Link* link = loaded.get<P25Link>(loaded_source);
    ASSERT_NE(link, nullptr);
    EXPECT_TRUE(link->target.is_null());
    EXPECT_EQ(link->value, 15);
}

TEST(P25, AppendRemapsAfterCustomRead)
{
    ecs::ComponentSerializer serializer;
    serializer.write = [](const void* src,
                          std::byte* dst,
                          std::uint32_t capacity,
                          std::uint32_t* written,
                          void*) -> ecs::EStatus
    {
        constexpr std::uint32_t kSize = sizeof(int) + sizeof(ecs::Entity);
        *written = kSize;

        if (capacity < kSize)
        {
            return ecs::EStatus::CapacityExceeded;
        }

        const P25Link* link = static_cast<const P25Link*>(src);
        std::memcpy(dst, &link->value, sizeof(int));
        std::memcpy(dst + sizeof(int), &link->target, sizeof(ecs::Entity));
        return ecs::EStatus::Ok;
    };
    serializer.read = [](const std::byte* src,
                         std::uint32_t size,
                         void* dst,
                         std::uint32_t* consumed,
                         void*) -> ecs::EStatus
    {
        if (size != sizeof(int) + sizeof(ecs::Entity))
        {
            return ecs::EStatus::CorruptData;
        }

        P25Link* link = static_cast<P25Link*>(dst);
        std::memcpy(&link->value, src, sizeof(int));
        std::memcpy(&link->target, src + sizeof(int), sizeof(ecs::Entity));
        *consumed = size;
        return ecs::EStatus::Ok;
    };

    ecs::World world{cfg()};
    register_types(world);
    ASSERT_EQ(world.set_serializer<P25Link>(serializer), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    ASSERT_EQ(world.add<P25Link>(source, {target, 16}), ecs::EStatus::Ok);
    const auto saved = world.save();
    ASSERT_TRUE(saved.has_value());

    ecs::World loaded{cfg()};
    register_types(loaded);
    ASSERT_EQ(loaded.set_serializer<P25Link>(serializer), ecs::EStatus::Ok);
    ASSERT_EQ(loaded.set_entity_offsets<P25Link>(&P25Link::target), ecs::EStatus::Ok);
    ASSERT_EQ(loaded.build(), ecs::EStatus::Ok);
    const ecs::Entity existing = loaded.create();
    ASSERT_EQ(loaded.load(saved.value(), ecs::ELoadMode::Append), ecs::EStatus::Ok);
    ecs::Entity loaded_source{};
    loaded.query<P25Link>().each(
        [&](ecs::Entity entity, const P25Link&)
        {
            loaded_source = entity;
        });
    const P25Link* link = loaded.get<P25Link>(loaded_source);
    ASSERT_NE(link, nullptr);
    EXPECT_EQ(link->value, 16);
    EXPECT_TRUE(loaded.alive(link->target));
    EXPECT_NE(link->target, existing);
    EXPECT_NE(link->target, loaded_source);
}

TEST(P25, AppendRemapsPrefabValue)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::Entity target = world.create();
    const ecs::PrefabId prefab = world.create_prefab();
    ASSERT_EQ(world.prefab_set<P25Link>(prefab, {target, 17}), ecs::EStatus::Ok);
    const auto saved = world.save();
    ASSERT_TRUE(saved.has_value());

    ecs::World loaded{cfg()};
    prepare(loaded);
    const ecs::Entity existing = loaded.create();
    ASSERT_EQ(existing.index, target.index);
    ASSERT_EQ(loaded.load(saved.value(), ecs::ELoadMode::Append), ecs::EStatus::Ok);
    const ecs::Entity instance = loaded.instantiate(prefab);
    ASSERT_FALSE(instance.is_null());
    const P25Link* link = loaded.get<P25Link>(instance);
    ASSERT_NE(link, nullptr);
    EXPECT_EQ(link->value, 17);
    EXPECT_TRUE(loaded.alive(link->target));
    EXPECT_NE(link->target, existing);
    EXPECT_NE(link->target, instance);
}

TEST(P25, AppendDeadRelationPayloadHandleBecomesNull)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    const ecs::Entity via = world.create();
    ASSERT_EQ(world.add_relation<P25Weight>(source, target, {via, 18}), ecs::EStatus::Ok);
    ASSERT_EQ(world.destroy(via), ecs::EStatus::Ok);
    const auto saved = world.save();
    ASSERT_TRUE(saved.has_value());

    ecs::World loaded{cfg()};
    prepare(loaded);
    ASSERT_EQ(loaded.create().is_null(), false);
    ASSERT_EQ(loaded.load(saved.value(), ecs::ELoadMode::Append), ecs::EStatus::Ok);
    ecs::Entity loaded_source{};
    ecs::Entity loaded_target{};
    loaded.each_relation<P25Weight>(
        [&](ecs::Entity from, ecs::Entity to)
        {
            loaded_source = from;
            loaded_target = to;
        });
    const P25Weight* payload = loaded.get_relation<P25Weight>(loaded_source, loaded_target);
    ASSERT_NE(payload, nullptr);
    EXPECT_EQ(payload->value, 18);
    EXPECT_TRUE(payload->via.is_null());
}

TEST(P25, MoreThanSixteenOffsetsIsCapacityExceeded)
{
    ecs::World world{cfg()};
    ASSERT_EQ(world.register_component<P25Many>(), ecs::EStatus::Ok);
    std::uint32_t offsets[17] = {};

    for (std::uint32_t i = 0; i < 17; ++i)
    {
        offsets[i] = i * static_cast<std::uint32_t>(sizeof(ecs::Entity));
    }

    EXPECT_EQ(world.set_entity_offsets<P25Many>(offsets, 17), ecs::EStatus::CapacityExceeded);
    EXPECT_EQ(world.set_entity_offsets<P25Many>(offsets, 16), ecs::EStatus::Ok);
}

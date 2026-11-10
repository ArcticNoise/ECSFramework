#include "testing.hpp"

#include <ecs/Added.hpp>
#include <ecs/Changed.hpp>
#include <ecs/ComponentSerializer.hpp>
#include <ecs/Exclude.hpp>
#include <ecs/OnAdded.hpp>
#include <ecs/Optional.hpp>
#include <ecs/SystemContext.hpp>
#include <ecs/World.hpp>
#include <ecs/WorldConfig.hpp>
#include <ecs/Writes.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <string_view>
#include <vector>

struct TagPos
{
    float x;
    float y;
    float z;
};
ECS_COMPONENT(TagPos);

struct TagZed
{
};
ECS_COMPONENT(TagZed);

struct TagMark
{
};
ECS_COMPONENT(TagMark);

struct TagFlag
{
};
ECS_COMPONENT(TagFlag);

struct TagClock
{
};
ECS_COMPONENT_SINGLETON(TagClock);

struct TagHit
{
};
ECS_COMPONENT_ONEFRAME(TagHit);

struct LegacyPos
{
    int x;
};
ECS_COMPONENT(LegacyPos);

struct LegacyMark
{
};
ECS_COMPONENT(LegacyMark);

struct SerTag
{
};
ECS_COMPONENT(SerTag);

struct SerClock
{
};
ECS_COMPONENT_SINGLETON(SerClock);

namespace
{
    ecs::EStatus g_pack_status = ecs::EStatus::Ok;

    ecs::WorldConfig cfg()
    {
        ecs::WorldConfig config{};
        config.thread_count = 1;
        config.chunk_bytes = 16 * 1024;
        return config;
    }

    struct TagPackSys
    {
        static constexpr const char* ecs_name = "TagPackSys";
        using Writes = ecs::Writes<TagPos, TagMark, TagFlag>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [&](ecs::Entity entity, TagPos&)
                {
                    g_pack_status = ctx.add<TagMark, TagFlag>(entity, {}, {});
                });
        }
    };

    struct BlobReader
    {
        const std::vector<std::byte>* bytes = nullptr;
        std::size_t at = 0;

        [[nodiscard]] bool has(std::size_t n) const
        {
            return at + n <= bytes->size();
        }

        std::uint32_t u32()
        {
            std::uint32_t value = 0;
            std::memcpy(&value, bytes->data() + at, sizeof(value));
            at += sizeof(value);
            return value;
        }

        std::uint16_t u16()
        {
            std::uint16_t value = 0;
            std::memcpy(&value, bytes->data() + at, sizeof(value));
            at += sizeof(value);
            return value;
        }

        std::uint8_t u8()
        {
            const auto value = static_cast<std::uint8_t>((*bytes)[at]);
            at += 1;
            return value;
        }
    };

    [[nodiscard]] bool rewrite_legacy_tag(std::vector<std::byte>& blob,
                                          std::string_view tag_name,
                                          std::uint32_t payload)
    {
        BlobReader in{&blob, 0};

        if (!in.has(40))
        {
            return false;
        }

        const std::uint32_t magic = in.u32();
        const std::uint32_t version = in.u32();
        const std::uint32_t flags = in.u32();
        const std::uint32_t component_count = in.u32();
        const std::uint32_t slot_count = in.u32();
        const std::uint32_t free_count = in.u32();
        const std::uint32_t alive_count = in.u32();
        in.u32();
        in.u32();
        in.u32();

        if (magic != 0x31534345u || version != 1u)
        {
            return false;
        }

        std::size_t tag_dir = static_cast<std::size_t>(-1);
        std::size_t tag_size_at = 0;

        for (std::uint32_t i = 0; i < component_count; ++i)
        {
            if (!in.has(2))
            {
                return false;
            }

            const std::uint16_t length = in.u16();

            if (!in.has(static_cast<std::size_t>(length) + 9))
            {
                return false;
            }

            const std::string_view name(reinterpret_cast<const char*>(blob.data() + in.at), length);
            in.at += length;
            const bool matched = name == tag_name;

            if (matched)
            {
                tag_dir = i;
                tag_size_at = in.at;
            }

            in.u32();
            in.u32();
            in.u8();
        }

        if (tag_dir == static_cast<std::size_t>(-1))
        {
            return false;
        }

        if ((flags & 1u) != 0)
        {
            if (!in.has(4))
            {
                return false;
            }

            in.u32();

            for (std::uint32_t i = 0; i < slot_count; ++i)
            {
                if (!in.has(9))
                {
                    return false;
                }

                in.at += 9;
            }

            if (!in.has(static_cast<std::size_t>(free_count) * 4u))
            {
                return false;
            }

            in.at += static_cast<std::size_t>(free_count) * 4u;
        }

        for (std::uint32_t entity = 0; entity < alive_count; ++entity)
        {
            if (!in.has(10))
            {
                return false;
            }

            in.u32();
            in.u32();
            const std::uint16_t fields = in.u16();

            for (std::uint16_t field = 0; field < fields; ++field)
            {
                if (!in.has(6))
                {
                    return false;
                }

                const std::uint16_t dir = in.u16();
                const std::size_t nbytes_at = in.at;
                const std::uint32_t nbytes = in.u32();

                if (!in.has(nbytes))
                {
                    return false;
                }

                if (dir == tag_dir && nbytes == 0)
                {
                    std::uint32_t directory_size = 1;
                    std::memcpy(blob.data() + tag_size_at, &directory_size, sizeof(directory_size));
                    std::memcpy(blob.data() + nbytes_at, &payload, sizeof(payload));
                    blob.insert(blob.begin() + static_cast<std::ptrdiff_t>(in.at),
                                payload,
                                std::byte{0x7e});
                    return true;
                }

                in.at += nbytes;
            }
        }

        return false;
    }

    struct SerSeen
    {
        const void* src = nullptr;
    };

    ecs::EStatus capture_src(const void* src,
                             std::byte*,
                             std::uint32_t,
                             std::uint32_t* written,
                             void* user)
    {
        static_cast<SerSeen*>(user)->src = src;

        if (written != nullptr)
        {
            *written = 0;
        }

        return ecs::EStatus::Ok;
    }
} // namespace

TEST(Tag, CapacityAndRowBytesIgnoreEmptyTypes)
{
    ecs::World bare{cfg()};
    ASSERT_EQ(bare.register_component<TagPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(bare.build(), ecs::EStatus::Ok);
    const ecs::Entity plain = bare.create();
    ASSERT_EQ(bare.add<TagPos>(plain, {1.f, 2.f, 3.f}), ecs::EStatus::Ok);

    ecs::World tagged{cfg()};
    ASSERT_EQ(tagged.register_component<TagPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(tagged.register_component<TagZed>(), ecs::EStatus::Ok);
    ASSERT_EQ(tagged.register_component<TagMark>(), ecs::EStatus::Ok);
    ASSERT_EQ(tagged.register_component<TagFlag>(), ecs::EStatus::Ok);
    ASSERT_EQ(tagged.build(), ecs::EStatus::Ok);
    const ecs::Entity with_tags = tagged.create();
    ASSERT_EQ((tagged.add<TagPos, TagZed, TagMark, TagFlag>(with_tags,
                                                            TagPos{1.f, 2.f, 3.f},
                                                            TagZed{},
                                                            TagMark{},
                                                            TagFlag{})),
              ecs::EStatus::Ok);
    const ecs::Entity tags_only = tagged.create();
    ASSERT_EQ(tagged.add<TagZed>(tags_only, {}), ecs::EStatus::Ok);
    const ecs::Entity empty = tagged.create();

    EXPECT_EQ(ecs::testing::chunk_capacity(tagged, with_tags),
              ecs::testing::chunk_capacity(bare, plain));
    EXPECT_EQ(ecs::testing::row_bytes(tagged, with_tags),
              static_cast<std::uint32_t>(sizeof(TagPos)));
    EXPECT_EQ(ecs::testing::row_bytes(tagged, with_tags), ecs::testing::row_bytes(bare, plain));
    EXPECT_EQ(ecs::testing::row_bytes(tagged, tags_only), 0u);
    EXPECT_EQ(ecs::testing::chunk_capacity(tagged, tags_only),
              ecs::testing::chunk_capacity(tagged, empty));
}

TEST(Tag, QueriesExcludeOptionalAndSharedValue)
{
    ecs::World world{cfg()};
    ASSERT_EQ(world.register_component<TagPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<TagZed>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);

    const ecs::Entity tagged = world.create();
    const ecs::Entity plain = world.create();
    ASSERT_EQ(world.add<TagPos>(tagged, {4.f, 5.f, 6.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<TagZed>(tagged, {}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<TagPos>(plain, {7.f, 8.f, 9.f}), ecs::EStatus::Ok);

    const TagZed* first = world.get<TagZed>(tagged);
    const TagZed* second = world.get<TagZed>(tagged);
    ASSERT_NE(first, nullptr);
    EXPECT_EQ(first, second);
    EXPECT_EQ(world.get<TagZed>(plain), nullptr);
    EXPECT_EQ(world.get_mut<TagZed>(tagged), first);
    ASSERT_EQ(world.set<TagZed>(tagged, {}), ecs::EStatus::Ok);
    EXPECT_EQ(world.get<TagPos>(tagged)->x, 4.f);

    int tagged_rows = 0;
    int plain_rows = 0;
    const TagZed* seen = nullptr;
    world.query<const TagPos, const TagZed>().each(
        [&](ecs::Entity, const TagPos& pos, const TagZed& tag)
        {
            ++tagged_rows;
            EXPECT_EQ(pos.x, 4.f);
            seen = &tag;
        });
    world.query<const TagPos, ecs::Exclude<TagZed>>().each(
        [&](ecs::Entity, const TagPos& pos)
        {
            ++plain_rows;
            EXPECT_EQ(pos.x, 7.f);
        });
    EXPECT_EQ(tagged_rows, 1);
    EXPECT_EQ(plain_rows, 1);
    EXPECT_EQ(seen, first);

    int optional_present = 0;
    int optional_absent = 0;
    world.query<const TagPos, ecs::Optional<const TagZed>>().each(
        [&](ecs::Entity, const TagPos&, const TagZed* tag)
        {
            if (tag == nullptr)
            {
                ++optional_absent;
            }
            else
            {
                ++optional_present;
                EXPECT_EQ(tag, first);
            }
        });
    EXPECT_EQ(optional_present, 1);
    EXPECT_EQ(optional_absent, 1);

    world.query<ecs::Changed<const TagZed>>().each(
        [&](ecs::Entity entity, const TagZed&)
        {
            EXPECT_EQ(entity, tagged);
        });
    EXPECT_EQ(world.query<ecs::Changed<const TagZed>>().count(), 1u);
}

TEST(Tag, AddedObserverSaveLoadAndPacks)
{
    ecs::World world{cfg()};
    ASSERT_EQ(world.register_component<TagPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<TagZed>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<TagMark>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<TagFlag>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<TagHit>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<TagClock>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<TagPackSys>(), ecs::EStatus::Ok);
    int added = 0;
    ASSERT_TRUE(world
                    .observer<ecs::OnAdded<TagZed>>(
                        [&](ecs::Entity, const TagZed&)
                        {
                            ++added;
                        })
                    .has_value());
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);

    const ecs::Entity entity = world.create();
    ASSERT_EQ((world.add<TagPos, TagZed>(entity, TagPos{1.f, 0.f, 0.f}, TagZed{})),
              ecs::EStatus::Ok);
    EXPECT_EQ(added, 1);
    EXPECT_EQ(world.query<ecs::Added<const TagZed>>().count(), 1u);
    EXPECT_TRUE(world.has<TagZed>(entity));

    ASSERT_EQ(world.set_singleton<TagClock>({}), ecs::EStatus::Ok);
    const TagClock* clock = world.singleton<TagClock>();
    ASSERT_NE(clock, nullptr);
    EXPECT_EQ(world.singleton_mut<TagClock>(), clock);
    const std::uint64_t clock_hash = world.state_hash();
    ASSERT_EQ(world.set_singleton<TagClock>({}), ecs::EStatus::Ok);
    EXPECT_EQ(world.state_hash(), clock_hash);

    g_pack_status = ecs::EStatus::Internal;
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(g_pack_status, ecs::EStatus::Ok);
    EXPECT_TRUE(world.has<TagMark>(entity));
    EXPECT_TRUE(world.has<TagFlag>(entity));
    EXPECT_EQ(world.get<TagPos>(entity)->x, 1.f);
    EXPECT_FALSE(world.has<TagHit>(entity));

    ASSERT_EQ(world.add<TagHit>(entity, {}), ecs::EStatus::Ok);
    EXPECT_TRUE(world.has<TagHit>(entity));
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_FALSE(world.has<TagHit>(entity));
    EXPECT_TRUE(world.has<TagZed>(entity));

    const std::uint64_t hash = world.state_hash();
    const auto saved = world.save();
    ASSERT_TRUE(saved.has_value()) << static_cast<int>(saved.status());

    ecs::World loaded{cfg()};
    ASSERT_EQ(loaded.register_component<TagPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(loaded.register_component<TagZed>(), ecs::EStatus::Ok);
    ASSERT_EQ(loaded.register_component<TagMark>(), ecs::EStatus::Ok);
    ASSERT_EQ(loaded.register_component<TagFlag>(), ecs::EStatus::Ok);
    ASSERT_EQ(loaded.register_component<TagHit>(), ecs::EStatus::Ok);
    ASSERT_EQ(loaded.register_component<TagClock>(), ecs::EStatus::Ok);
    ASSERT_EQ(loaded.register_system<TagPackSys>(), ecs::EStatus::Ok);
    ASSERT_EQ(loaded.build(), ecs::EStatus::Ok);
    ASSERT_EQ(loaded.load(saved.value()), ecs::EStatus::Ok);
    EXPECT_EQ(loaded.state_hash(), hash);
    EXPECT_TRUE(loaded.has<TagZed>(entity));
    EXPECT_TRUE(loaded.has<TagMark>(entity));
    EXPECT_TRUE(loaded.has<TagFlag>(entity));
    EXPECT_EQ(loaded.get<TagPos>(entity)->x, 1.f);
    EXPECT_NE(loaded.get<TagZed>(entity), nullptr);
    EXPECT_TRUE(loaded.has_singleton<TagClock>());
    EXPECT_NE(loaded.singleton<TagClock>(), nullptr);

    const ecs::PrefabId prefab = world.create_prefab();
    ASSERT_EQ(world.prefab_set<TagPos>(prefab, {3.f, 4.f, 5.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.prefab_set<TagZed>(prefab, {}), ecs::EStatus::Ok);
    const ecs::Entity spawned = world.instantiate(prefab);
    ASSERT_FALSE(spawned.is_null());
    EXPECT_TRUE(world.has<TagZed>(spawned));
    EXPECT_EQ(world.get<TagPos>(spawned)->x, 3.f);
    EXPECT_EQ(ecs::testing::row_bytes(world, spawned), static_cast<std::uint32_t>(sizeof(TagPos)));
}

TEST(Tag, LoadsMainOneByteEmptyEncoding)
{
    ecs::World source{cfg()};
    ASSERT_EQ(source.register_component<LegacyPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(source.register_component<LegacyMark>(), ecs::EStatus::Ok);
    ASSERT_EQ(source.build(), ecs::EStatus::Ok);
    const ecs::Entity entity = source.create();
    ASSERT_EQ(source.add<LegacyPos>(entity, {4}), ecs::EStatus::Ok);
    ASSERT_EQ(source.add<LegacyMark>(entity, {}), ecs::EStatus::Ok);
    const std::uint64_t hash = source.state_hash();
    auto saved = source.save();
    ASSERT_TRUE(saved.has_value());
    ASSERT_TRUE(rewrite_legacy_tag(saved.value(), "LegacyMark", 1));

    ecs::World loaded{cfg()};
    ASSERT_EQ(loaded.register_component<LegacyPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(loaded.register_component<LegacyMark>(), ecs::EStatus::Ok);
    ASSERT_EQ(loaded.build(), ecs::EStatus::Ok);
    ASSERT_EQ(loaded.load(saved.value()), ecs::EStatus::Ok);
    EXPECT_EQ(loaded.state_hash(), hash);
    EXPECT_TRUE(loaded.has<LegacyMark>(entity));
    EXPECT_EQ(loaded.get<LegacyPos>(entity)->x, 4);
    EXPECT_EQ(loaded.get<LegacyMark>(entity), source.get<LegacyMark>(entity));

    auto again = source.save();
    ASSERT_TRUE(again.has_value());
    ASSERT_TRUE(rewrite_legacy_tag(again.value(), "LegacyMark", 2));
    const std::uint64_t kept = loaded.state_hash();
    EXPECT_EQ(loaded.load(again.value()), ecs::EStatus::CorruptData);
    EXPECT_EQ(loaded.state_hash(), kept);
    EXPECT_TRUE(loaded.has<LegacyMark>(entity));
}

TEST(Tag, SerializerSrcIsSharedEmptyValue)
{
    ecs::World world{cfg()};
    ASSERT_EQ(world.register_component<SerTag>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<SerClock>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<LegacyPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<LegacyPos>(entity, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<SerTag>(entity, {}), ecs::EStatus::Ok);
    ASSERT_EQ(world.set_singleton<SerClock>({}), ecs::EStatus::Ok);

    SerSeen entity_seen;
    SerSeen singleton_seen;
    ecs::ComponentSerializer entity_serializer;
    entity_serializer.write = &capture_src;
    entity_serializer.user = &entity_seen;
    ecs::ComponentSerializer singleton_serializer;
    singleton_serializer.write = &capture_src;
    singleton_serializer.user = &singleton_seen;
    ASSERT_EQ(world.set_serializer<SerTag>(entity_serializer), ecs::EStatus::Ok);
    ASSERT_EQ(world.set_serializer<SerClock>(singleton_serializer), ecs::EStatus::Ok);

    const auto saved = world.save();
    ASSERT_TRUE(saved.has_value()) << static_cast<int>(saved.status());
    EXPECT_EQ(entity_seen.src, static_cast<const void*>(world.get<SerTag>(entity)));
    EXPECT_EQ(singleton_seen.src, static_cast<const void*>(world.singleton<SerClock>()));
    EXPECT_NE(entity_seen.src, nullptr);
    EXPECT_NE(singleton_seen.src, nullptr);
}

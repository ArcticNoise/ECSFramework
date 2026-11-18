#include <ecs/ELoadMode.hpp>
#include <ecs/IncludeDisabled.hpp>
#include <ecs/World.hpp>
#include <ecs/WorldConfig.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

struct OvPos
{
    int x;
};
ECS_COMPONENT(OvPos);

struct OvTag
{
    int value;
};
ECS_COMPONENT(OvTag);

struct OvExtra
{
    int value;
};
ECS_COMPONENT(OvExtra);

struct OvMark
{
};
ECS_COMPONENT(OvMark);

struct OvLink
{
    ecs::Entity target;
    int value;
};
ECS_COMPONENT(OvLink);

struct OvClock
{
    int t;
};
ECS_COMPONENT_SINGLETON(OvClock);

struct OvChild
{
};
ECS_RELATION_CHILD(OvChild);

struct OvWeight
{
    int value;
};
ECS_RELATION(OvWeight);

struct OvItem
{
    int value;
};
ECS_ARRAY(OvItem);

struct OvMissing
{
    int value;
};
ECS_COMPONENT(OvMissing);

struct OvRaw
{
    ecs::Entity target;
    int value;
};
ECS_COMPONENT(OvRaw);

struct OvNest
{
    ecs::Entity slots[3];
    int tag;
};
ECS_COMPONENT(OvNest);

struct OvOwner
{
    ecs::Entity owner;
    int value;
};
ECS_COMPONENT_SINGLETON(OvOwner);

struct OvVia
{
    ecs::Entity via;
    int value;
};
ECS_RELATION(OvVia);

struct OvFlash
{
    ecs::Entity target;
    int value;
};
ECS_COMPONENT_ONEFRAME(OvFlash);

namespace
{
    ecs::WorldConfig cfg(std::uint32_t threads = 1)
    {
        ecs::WorldConfig config{};
        config.thread_count = threads;
        config.max_entities = 128;
        return config;
    }

    void prepare(ecs::World& world)
    {
        ASSERT_EQ(world.register_component<OvPos>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_component<OvTag>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_component<OvExtra>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_component<OvMark>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_component<OvLink>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_relation<OvChild>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_array<OvItem>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.set_entity_offsets<OvLink>(&OvLink::target), ecs::EStatus::Ok);
        ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    }

    std::uint32_t save_version(const std::vector<std::byte>& bytes)
    {
        std::uint32_t version = 0;
        std::memcpy(&version, bytes.data() + 4, sizeof(version));
        return version;
    }

    ecs::Entity child_of(ecs::World& world, ecs::Entity parent)
    {
        ecs::Entity child{};
        world.each_relation_to<OvChild>(parent,
                                        [&](ecs::Entity source)
                                        {
                                            child = source;
                                        });
        return child;
    }

    struct OvSpawn
    {
        ECS_SYSTEM_NAME(OvSpawn);
        static ecs::PrefabId prefab;
        static ecs::PrefabId node;
        static ecs::Entity made;
        static ecs::Entity plain;

        void update(ecs::SystemContext& ctx)
        {
            static_cast<void>(ctx.world().prefab_set<OvPos>(node, {5}));
            made = ctx.instantiate(prefab, ecs::PrefabOverride<OvPos>{node, {9}});
            plain = ctx.instantiate(prefab);
        }
    };

    ecs::PrefabId OvSpawn::prefab{};
    ecs::PrefabId OvSpawn::node{};
    ecs::Entity OvSpawn::made{};
    ecs::Entity OvSpawn::plain{};

    struct OvWave
    {
        ECS_SYSTEM_NAME(OvWave);
        static ecs::PrefabId prefab;
        static ecs::PrefabId node;

        void update(ecs::SystemContext& ctx)
        {
            static_cast<void>(ctx.instantiate(prefab, ecs::PrefabOverride<OvPos>{node, {4}}));
        }
    };

    ecs::PrefabId OvWave::prefab{};
    ecs::PrefabId OvWave::node{};

    struct OvForeign
    {
        ECS_SYSTEM_NAME(OvForeign);
        static ecs::World* other;
        static ecs::PrefabId base;
        static ecs::EStatus derived;
        static ecs::EStatus looked;
        static ecs::Entity spawned;

        void update(ecs::SystemContext&)
        {
            const ecs::Result<ecs::PrefabId> copy = other->derive_prefab(base);
            derived = copy.status();
            looked = other->prefab_node(base, 0).status();
            spawned = other->instantiate(base, ecs::PrefabOverride<OvPos>{base, {3}});
        }
    };

    struct OvPendingRef
    {
        ECS_SYSTEM_NAME(OvPendingRef);
        using Writes = ecs::Writes<OvLink, OvTag>;
        static ecs::PrefabId prefab;
        static ecs::Entity target;
        static ecs::Entity added;
        static ecs::Entity spawned;

        void update(ecs::SystemContext& ctx)
        {
            target = ctx.create();
            static_cast<void>(ctx.add<OvTag>(target, {7}));
            added = ctx.create();
            static_cast<void>(ctx.add<OvLink>(added, {target, 1}));
            spawned = ctx.instantiate(prefab, ecs::PrefabOverride<OvLink>{prefab, {target, 2}});
        }
    };

    ecs::PrefabId OvPendingRef::prefab{};
    ecs::Entity OvPendingRef::target{};
    ecs::Entity OvPendingRef::added{};
    ecs::Entity OvPendingRef::spawned{};

    ecs::World* OvForeign::other = nullptr;
    ecs::PrefabId OvForeign::base{};
    ecs::EStatus OvForeign::derived = ecs::EStatus::Ok;
    ecs::EStatus OvForeign::looked = ecs::EStatus::Ok;
    ecs::Entity OvForeign::spawned{};

    struct OvSetPending
    {
        ECS_SYSTEM_NAME(OvSetPending);
        using Writes = ecs::Writes<OvLink, OvTag>;
        static ecs::Entity holder;
        static ecs::Entity target;

        void update(ecs::SystemContext& ctx)
        {
            holder = ctx.create();
            target = ctx.create();
            static_cast<void>(ctx.add<OvTag>(target, {4}));
            static_cast<void>(ctx.world().set<OvLink>(holder, {target, 3}));
        }
    };

    ecs::Entity OvSetPending::holder{};
    ecs::Entity OvSetPending::target{};

    struct OvSetImmediate
    {
        ECS_SYSTEM_NAME(OvSetImmediate);
        using Writes = ecs::Writes<OvLink>;
        static ecs::Entity holder;
        static ecs::Entity target;

        void update(ecs::SystemContext& ctx)
        {
            target = ctx.create();
            static_cast<void>(ctx.world().set<OvLink>(holder, {target, 9}));
        }
    };

    ecs::Entity OvSetImmediate::holder{};
    ecs::Entity OvSetImmediate::target{};

    struct AFill
    {
        ECS_SYSTEM_NAME(AFill);

        void update(ecs::SystemContext& ctx)
        {
            static_cast<void>(ctx.create());
            static_cast<void>(ctx.create());
        }
    };

    struct BLink
    {
        ECS_SYSTEM_NAME(BLink);
        using Writes = ecs::Writes<OvLink>;
        static ecs::Entity holder;
        static ecs::Entity dropped;

        void update(ecs::SystemContext& ctx)
        {
            dropped = ctx.create();
            static_cast<void>(ctx.add<OvLink>(holder, {dropped, 1}));
        }
    };

    ecs::Entity BLink::holder{};
    ecs::Entity BLink::dropped{};

    bool pending_bit(ecs::Entity entity)
    {
        return (entity.index & 0x80000000u) != 0;
    }
} // namespace

TEST(PrefabDerive, CopyIsIndependentOfTheBase)
{
    ecs::World world{cfg()};
    prepare(world);
    const std::uint64_t before = world.state_hash();
    const ecs::PrefabId base = world.create_prefab();
    const ecs::Result<ecs::PrefabId> child = world.prefab_add_node(base);
    ASSERT_TRUE(child.has_value());
    ASSERT_EQ(world.prefab_set<OvPos>(base, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.prefab_set<OvTag>(base, {2}), ecs::EStatus::Ok);
    ASSERT_EQ(world.prefab_set<OvPos>(child.value(), {3}), ecs::EStatus::Ok);
    ASSERT_EQ(world.prefab_relate<OvChild>(child.value(), base), ecs::EStatus::Ok);
    EXPECT_EQ(world.state_hash(), before);

    const ecs::Result<ecs::PrefabId> derived = world.derive_prefab(base);
    ASSERT_TRUE(derived.has_value());
    EXPECT_NE(derived.value(), base);
    EXPECT_EQ(world.state_hash(), before);
    const ecs::Result<ecs::PrefabId> derived_root = world.prefab_node(derived.value(), 0);
    const ecs::Result<ecs::PrefabId> derived_child = world.prefab_node(derived.value(), 1);
    ASSERT_TRUE(derived_root.has_value());
    ASSERT_TRUE(derived_child.has_value());
    EXPECT_EQ(derived_root.value(), derived.value());
    EXPECT_EQ(world.prefab_node(derived_child.value(), 0).value(), derived.value());

    ASSERT_EQ(world.prefab_remove<OvPos>(derived_root.value()), ecs::EStatus::Ok);
    ASSERT_EQ(world.prefab_set<OvPos>(derived_root.value(), {8}), ecs::EStatus::Ok);
    ASSERT_EQ(world.prefab_remove<OvTag>(derived_root.value()), ecs::EStatus::Ok);
    ASSERT_EQ(world.prefab_set<OvExtra>(derived_child.value(), {6}), ecs::EStatus::Ok);
    ASSERT_EQ(world.prefab_set<OvPos>(base, {40}), ecs::EStatus::Ok);

    const ecs::Entity from_base = world.instantiate(base);
    const ecs::Entity from_copy = world.instantiate(derived.value());
    ASSERT_FALSE(from_base.is_null());
    ASSERT_FALSE(from_copy.is_null());
    EXPECT_EQ(world.get<OvPos>(from_base)->x, 40);
    EXPECT_EQ(world.get<OvTag>(from_base)->value, 2);
    EXPECT_EQ(world.get<OvPos>(from_copy)->x, 8);
    EXPECT_EQ(world.get<OvTag>(from_copy), nullptr);
    EXPECT_EQ(world.get<OvExtra>(child_of(world, from_copy))->value, 6);
    EXPECT_EQ(world.get<OvPos>(child_of(world, from_base))->x, 3);
    EXPECT_TRUE(world.is_enabled(from_copy));
    EXPECT_TRUE(world.is_enabled(child_of(world, from_copy)));
    EXPECT_EQ(world.array_count<OvItem>(from_copy), 0u);
    EXPECT_EQ(world.array_count<OvItem>(child_of(world, from_copy)), 0u);

    ASSERT_EQ(world.destroy_prefab(base), ecs::EStatus::Ok);
    EXPECT_EQ(world.derive_prefab(base).status(), ecs::EStatus::NotFound);
    const ecs::Entity again = world.instantiate(derived.value());
    ASSERT_FALSE(again.is_null());
    EXPECT_EQ(world.get<OvPos>(again)->x, 8);
    ASSERT_EQ(world.destroy_prefab(derived.value()), ecs::EStatus::Ok);
    EXPECT_TRUE(world.alive(from_copy));
    EXPECT_EQ(world.instantiate(derived.value()).is_null(), true);
}

TEST(PrefabDerive, NestedDeriveDoesNotLink)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::PrefabId base = world.create_prefab();
    ASSERT_EQ(world.prefab_set<OvPos>(base, {1}), ecs::EStatus::Ok);
    const ecs::Result<ecs::PrefabId> mid = world.derive_prefab(base);
    ASSERT_TRUE(mid.has_value());
    ASSERT_EQ(world.prefab_set<OvPos>(mid.value(), {2}), ecs::EStatus::Ok);
    const ecs::Result<ecs::PrefabId> outer = world.derive_prefab(mid.value());
    ASSERT_TRUE(outer.has_value());
    ASSERT_EQ(world.prefab_set<OvPos>(outer.value(), {3}), ecs::EStatus::Ok);
    ASSERT_EQ(world.prefab_set<OvPos>(mid.value(), {4}), ecs::EStatus::Ok);

    EXPECT_EQ(world.get<OvPos>(world.instantiate(base))->x, 1);
    EXPECT_EQ(world.get<OvPos>(world.instantiate(mid.value()))->x, 4);
    EXPECT_EQ(world.get<OvPos>(world.instantiate(outer.value()))->x, 3);
}

TEST(PrefabDerive, NestedHierarchyOverrideAndAddedNode)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::PrefabId root = world.create_prefab();
    const ecs::Result<ecs::PrefabId> child = world.prefab_add_node(root);
    const ecs::Result<ecs::PrefabId> grand = world.prefab_add_node(root);
    ASSERT_TRUE(child.has_value());
    ASSERT_TRUE(grand.has_value());
    ASSERT_EQ(world.prefab_set<OvPos>(root, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.prefab_set<OvPos>(child.value(), {2}), ecs::EStatus::Ok);
    ASSERT_EQ(world.prefab_set<OvPos>(grand.value(), {3}), ecs::EStatus::Ok);
    ASSERT_EQ(world.prefab_set<OvTag>(root, {7}), ecs::EStatus::Ok);
    ASSERT_EQ(world.prefab_relate<OvChild>(child.value(), root), ecs::EStatus::Ok);
    ASSERT_EQ(world.prefab_relate<OvChild>(grand.value(), child.value()), ecs::EStatus::Ok);

    const ecs::Result<ecs::PrefabId> derived = world.derive_prefab(root);
    ASSERT_TRUE(derived.has_value());
    const ecs::PrefabId copy_root = world.prefab_node(derived.value(), 0).value();
    const ecs::PrefabId copy_child = world.prefab_node(derived.value(), 1).value();
    const ecs::PrefabId copy_grand = world.prefab_node(derived.value(), 2).value();
    EXPECT_EQ(world.prefab_node(derived.value(), 3).status(), ecs::EStatus::NotFound);
    ASSERT_EQ(world.prefab_remove<OvPos>(copy_root), ecs::EStatus::Ok);
    ASSERT_EQ(world.prefab_set<OvMark>(copy_child, {}), ecs::EStatus::Ok);
    ASSERT_EQ(world.prefab_set<OvPos>(copy_grand, {9}), ecs::EStatus::Ok);
    const ecs::Result<ecs::PrefabId> added = world.prefab_add_node(derived.value());
    ASSERT_TRUE(added.has_value());
    ASSERT_EQ(world.prefab_set<OvExtra>(added.value(), {5}), ecs::EStatus::Ok);
    ASSERT_EQ(world.prefab_relate<OvChild>(added.value(), copy_root), ecs::EStatus::Ok);
    EXPECT_EQ(world.prefab_node(root, 3).status(), ecs::EStatus::NotFound);

    const ecs::Entity entity = world.instantiate(derived.value());
    ASSERT_FALSE(entity.is_null());
    EXPECT_EQ(world.get<OvPos>(entity), nullptr);
    EXPECT_EQ(world.get<OvTag>(entity)->value, 7);
    ecs::Entity mid{};
    ecs::Entity extra{};
    world.each_relation_to<OvChild>(entity,
                                    [&](ecs::Entity source)
                                    {
                                        if (world.has<OvMark>(source))
                                        {
                                            mid = source;
                                        }

                                        if (world.has<OvExtra>(source))
                                        {
                                            extra = source;
                                        }
                                    });
    ASSERT_FALSE(mid.is_null());
    ASSERT_FALSE(extra.is_null());
    EXPECT_EQ(world.get<OvPos>(mid)->x, 2);
    EXPECT_EQ(world.get<OvExtra>(extra)->value, 5);
    ecs::Entity leaf{};
    world.each_relation_to<OvChild>(mid,
                                    [&](ecs::Entity source)
                                    {
                                        leaf = source;
                                    });
    ASSERT_FALSE(leaf.is_null());
    EXPECT_EQ(world.get<OvPos>(leaf)->x, 9);
    EXPECT_EQ(world.query<const OvPos>().count(), 2u);
}

TEST(PrefabDerive, InstantiateOverrideDoesNotEditTheTemplate)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::Entity kept = world.create();
    const ecs::Entity once = world.create();
    const ecs::PrefabId root = world.create_prefab();
    const ecs::Result<ecs::PrefabId> child = world.prefab_add_node(root);
    ASSERT_TRUE(child.has_value());
    ASSERT_EQ(world.prefab_set<OvPos>(root, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.prefab_set<OvLink>(root, {kept, 11}), ecs::EStatus::Ok);
    ASSERT_EQ(world.prefab_set<OvPos>(child.value(), {2}), ecs::EStatus::Ok);
    ASSERT_EQ(world.prefab_relate<OvChild>(child.value(), root), ecs::EStatus::Ok);
    const ecs::Result<ecs::PrefabId> derived = world.derive_prefab(root);
    ASSERT_TRUE(derived.has_value());
    const ecs::PrefabId copy_child = world.prefab_node(derived.value(), 1).value();

    const ecs::Entity entity =
        world.instantiate(derived.value(),
                          ecs::PrefabOverride<OvPos>{derived.value(), {8}},
                          ecs::PrefabOverride<OvPos>{derived.value(), {9}},
                          ecs::PrefabOverride<OvLink>{derived.value(), {once, 12}},
                          ecs::PrefabOverride<OvPos>{copy_child, {4}},
                          ecs::PrefabOverride<OvMark>{derived.value(), {}});
    ASSERT_FALSE(entity.is_null());
    EXPECT_EQ(world.get<OvPos>(entity)->x, 9);
    EXPECT_EQ(world.get<OvLink>(entity)->target, once);
    EXPECT_EQ(world.get<OvLink>(entity)->value, 12);
    EXPECT_TRUE(world.has<OvMark>(entity));
    EXPECT_EQ(world.get<OvPos>(child_of(world, entity))->x, 4);
    EXPECT_TRUE(world.is_enabled(entity));
    EXPECT_EQ(world.array_count<OvItem>(entity), 0u);

    const ecs::Entity plain = world.instantiate(derived.value());
    EXPECT_EQ(world.get<OvPos>(plain)->x, 1);
    EXPECT_EQ(world.get<OvLink>(plain)->target, kept);
    EXPECT_EQ(world.get<OvLink>(plain)->value, 11);
    EXPECT_FALSE(world.has<OvMark>(plain));
    EXPECT_EQ(world.get<OvPos>(child_of(world, plain))->x, 2);

    ecs::Entity many[3]{};
    ASSERT_EQ(world.instantiate_n(derived.value(),
                                  3,
                                  many,
                                  ecs::PrefabOverride<OvPos>{derived.value(), {6}}),
              ecs::EStatus::Ok);

    for (ecs::Entity item : many)
    {
        EXPECT_EQ(world.get<OvPos>(item)->x, 6);
        EXPECT_TRUE(world.is_enabled(item));
        EXPECT_EQ(world.array_count<OvItem>(item), 0u);
    }
}

TEST(PrefabDerive, OverrideRefusalsCreateNothing)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::PrefabId root = world.create_prefab();
    const ecs::PrefabId other = world.create_prefab();
    ASSERT_EQ(world.prefab_set<OvPos>(root, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<OvClock>(), ecs::EStatus::WorldNotBuilt);
    const ecs::World clocked{cfg()};
    ecs::World singleton_world{cfg()};
    ASSERT_EQ(singleton_world.register_component<OvPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(singleton_world.register_component<OvClock>(), ecs::EStatus::Ok);
    ASSERT_EQ(singleton_world.build(), ecs::EStatus::Ok);
    const ecs::PrefabId singleton_root = singleton_world.create_prefab();
    EXPECT_EQ(world.living_count(), 0u);
    EXPECT_TRUE(world.instantiate(root, ecs::PrefabOverride<OvPos>{other, {2}}).is_null());
    EXPECT_EQ(world.last_status(), ecs::EStatus::NotFound);
    EXPECT_TRUE(world.instantiate(root, ecs::PrefabOverride<OvMissing>{root, {2}}).is_null());
    EXPECT_EQ(world.last_status(), ecs::EStatus::InvalidComponent);
    EXPECT_TRUE(
        world.instantiate(ecs::kNullPrefab, ecs::PrefabOverride<OvPos>{root, {2}}).is_null());
    EXPECT_EQ(world.last_status(), ecs::EStatus::NotFound);
    EXPECT_TRUE(singleton_world
                    .instantiate(singleton_root, ecs::PrefabOverride<OvClock>{singleton_root, {1}})
                    .is_null());
    EXPECT_EQ(singleton_world.last_status(), ecs::EStatus::IsSingleton);
    EXPECT_TRUE(world.instantiate(root, ecs::PrefabOverride<OvItem>{root, {4}}).is_null());
    EXPECT_EQ(world.last_status(), ecs::EStatus::InvalidComponent);
    ecs::Entity slot{};
    EXPECT_EQ(world.instantiate_n(root, 1, nullptr, ecs::PrefabOverride<OvPos>{root, {2}}),
              ecs::EStatus::InvalidEntity);
    EXPECT_EQ(world.instantiate_n(root, 0, &slot, ecs::PrefabOverride<OvPos>{root, {2}}),
              ecs::EStatus::Ok);
    EXPECT_EQ(world.living_count(), 0u);
    EXPECT_EQ(singleton_world.living_count(), 0u);
    static_cast<void>(clocked);
    static_cast<void>(other);
}

TEST(PrefabDerive, DeferredOverrideAndEach)
{
    ecs::World world{cfg()};
    ASSERT_EQ(world.register_component<OvPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<OvSpawn>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    OvSpawn::prefab = world.create_prefab();
    OvSpawn::node = OvSpawn::prefab;
    ASSERT_EQ(world.prefab_set<OvPos>(OvSpawn::prefab, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(world.get<OvPos>(OvSpawn::made)->x, 9);
    EXPECT_EQ(world.get<OvPos>(OvSpawn::plain)->x, 5);
    EXPECT_EQ(world.get<OvPos>(world.instantiate(OvSpawn::prefab))->x, 5);

    const ecs::Entity seed = world.create();
    ASSERT_EQ(world.add<OvPos>(seed, {1}), ecs::EStatus::Ok);
    ecs::Entity spawned{};
    world.query<OvPos>().each(
        [&](ecs::Entity, OvPos&)
        {
            spawned =
                world.instantiate(OvSpawn::prefab, ecs::PrefabOverride<OvPos>{OvSpawn::node, {4}});
        });
    ASSERT_FALSE(spawned.is_null());
    EXPECT_TRUE(world.alive(spawned));
    EXPECT_EQ(world.get<OvPos>(spawned)->x, 4);
}

TEST(PrefabDerive, OneThreadMatchesMany)
{
    auto run = [](std::uint32_t threads)
    {
        ecs::World world{cfg(threads)};
        EXPECT_EQ(world.register_component<OvPos>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_system<OvWave>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.build(), ecs::EStatus::Ok);
        OvWave::prefab = world.create_prefab();
        OvWave::node = OvWave::prefab;
        EXPECT_EQ(world.prefab_set<OvPos>(OvWave::prefab, {1}), ecs::EStatus::Ok);
        EXPECT_EQ(world.update(0.016f), ecs::EStatus::Ok);
        return world.state_hash();
    };

    EXPECT_EQ(run(1), run(4));
}

TEST(PrefabDerive, CrossWorldIsAccessConflict)
{
    ecs::World world{cfg()};
    ecs::World other{cfg()};
    prepare(world);
    ASSERT_EQ(other.register_system<OvForeign>(), ecs::EStatus::Ok);
    ASSERT_EQ(other.build(), ecs::EStatus::Ok);
    OvForeign::other = &world;
    OvForeign::base = world.create_prefab();
    ASSERT_EQ(world.prefab_set<OvPos>(OvForeign::base, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(other.update(0.016f), ecs::EStatus::AccessConflict);
    EXPECT_NE(std::strstr(other.last_error(), "cross-world"), nullptr);
    EXPECT_EQ(OvForeign::derived, ecs::EStatus::AccessConflict);
    EXPECT_EQ(OvForeign::looked, ecs::EStatus::AccessConflict);
    EXPECT_TRUE(OvForeign::spawned.is_null());
    EXPECT_EQ(world.living_count(), 0u);
    EXPECT_FALSE(world.instantiate(OvForeign::base).is_null());
}

TEST(PrefabDerive, SaveVersionsRoundTripAndAppendRemaps)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::Entity target = world.create();
    const ecs::PrefabId base = world.create_prefab();
    ASSERT_EQ(world.prefab_set<OvLink>(base, {target, 17}), ecs::EStatus::Ok);
    ASSERT_EQ(world.prefab_set<OvPos>(base, {2}), ecs::EStatus::Ok);
    const ecs::Result<ecs::PrefabId> derived = world.derive_prefab(base);
    ASSERT_TRUE(derived.has_value());
    ASSERT_EQ(world.prefab_set<OvPos>(derived.value(), {3}), ecs::EStatus::Ok);
    const auto version1 = world.save();
    ASSERT_TRUE(version1.has_value());
    EXPECT_EQ(save_version(version1.value()), 1u);

    ecs::World loaded{cfg()};
    prepare(loaded);
    ASSERT_EQ(loaded.load(version1.value()), ecs::EStatus::Ok);
    EXPECT_EQ(loaded.state_hash(), world.state_hash());
    const ecs::Entity restored = loaded.instantiate(derived.value());
    ASSERT_FALSE(restored.is_null());
    EXPECT_EQ(loaded.get<OvPos>(restored)->x, 3);
    EXPECT_EQ(loaded.get<OvLink>(restored)->target, target);
    EXPECT_EQ(loaded.get<OvLink>(restored)->value, 17);
    const ecs::Entity base_copy = loaded.instantiate(base);
    EXPECT_EQ(loaded.get<OvPos>(base_copy)->x, 2);

    ecs::World appended{cfg()};
    prepare(appended);
    const ecs::Entity existing = appended.create();
    ASSERT_EQ(existing.index, target.index);
    ASSERT_EQ(appended.load(version1.value(), ecs::ELoadMode::Append), ecs::EStatus::Ok);
    const ecs::Entity appended_entity = appended.instantiate(derived.value());
    const OvLink* link = appended.get<OvLink>(appended_entity);
    ASSERT_NE(link, nullptr);
    EXPECT_EQ(link->value, 17);
    EXPECT_TRUE(appended.alive(link->target));
    EXPECT_NE(link->target, existing);
    EXPECT_NE(link->target, appended_entity);

    ecs::World with_payload{cfg()};
    ASSERT_EQ(with_payload.register_component<OvPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(with_payload.register_relation<OvWeight>(), ecs::EStatus::Ok);
    ASSERT_EQ(with_payload.build(), ecs::EStatus::Ok);
    const ecs::Entity left = with_payload.create();
    const ecs::Entity right = with_payload.create();
    ASSERT_EQ(with_payload.add_relation<OvWeight>(left, right, {6}), ecs::EStatus::Ok);
    const ecs::PrefabId payload_prefab = with_payload.create_prefab();
    ASSERT_EQ(with_payload.prefab_set<OvPos>(payload_prefab, {1}), ecs::EStatus::Ok);
    const auto payload_derived = with_payload.derive_prefab(payload_prefab);
    ASSERT_TRUE(payload_derived.has_value());
    const auto version2 = with_payload.save();
    ASSERT_TRUE(version2.has_value());
    EXPECT_EQ(save_version(version2.value()), 2u);
    ecs::World loaded2{cfg()};
    ASSERT_EQ(loaded2.register_component<OvPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(loaded2.register_relation<OvWeight>(), ecs::EStatus::Ok);
    ASSERT_EQ(loaded2.build(), ecs::EStatus::Ok);
    ASSERT_EQ(loaded2.load(version2.value()), ecs::EStatus::Ok);
    EXPECT_EQ(loaded2.get<OvPos>(loaded2.instantiate(payload_derived.value()))->x, 1);

    ecs::World disabled{cfg()};
    prepare(disabled);
    const ecs::PrefabId disabled_base = disabled.create_prefab();
    ASSERT_EQ(disabled.prefab_set<OvPos>(disabled_base, {5}), ecs::EStatus::Ok);
    const auto disabled_derived = disabled.derive_prefab(disabled_base);
    ASSERT_TRUE(disabled_derived.has_value());
    const ecs::Entity off = disabled.create();
    ASSERT_EQ(disabled.add<OvPos>(off, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(disabled.set_enabled(off, false), ecs::EStatus::Ok);
    const auto version3 = disabled.save();
    ASSERT_TRUE(version3.has_value());
    EXPECT_EQ(save_version(version3.value()), 3u);
    ecs::World loaded3{cfg()};
    prepare(loaded3);
    ASSERT_EQ(loaded3.load(version3.value()), ecs::EStatus::Ok);
    const ecs::Entity enabled_copy = loaded3.instantiate(disabled_derived.value());
    EXPECT_TRUE(loaded3.is_enabled(enabled_copy));
    EXPECT_EQ(loaded3.get<OvPos>(enabled_copy)->x, 5);
    EXPECT_EQ((loaded3.query<const OvPos>().count()), 1u);
    EXPECT_EQ((loaded3.query<const OvPos, ecs::IncludeDisabled>().count()), 2u);

    ecs::World arrays{cfg()};
    prepare(arrays);
    const ecs::PrefabId array_base = arrays.create_prefab();
    ASSERT_EQ(arrays.prefab_set<OvPos>(array_base, {7}), ecs::EStatus::Ok);
    const auto array_derived = arrays.derive_prefab(array_base);
    ASSERT_TRUE(array_derived.has_value());
    const ecs::Entity holder = arrays.create();
    ASSERT_EQ(arrays.array_resize<OvItem>(holder, 2), ecs::EStatus::Ok);
    const auto version4 = arrays.save();
    ASSERT_TRUE(version4.has_value());
    EXPECT_EQ(save_version(version4.value()), 4u);
    ecs::World loaded4{cfg()};
    prepare(loaded4);
    ASSERT_EQ(loaded4.load(version4.value()), ecs::EStatus::Ok);
    EXPECT_EQ(loaded4.state_hash(), arrays.state_hash());
    const ecs::Entity array_copy = loaded4.instantiate(array_derived.value());
    EXPECT_EQ(loaded4.get<OvPos>(array_copy)->x, 7);
    EXPECT_EQ(loaded4.array_count<OvItem>(array_copy), 0u);
    EXPECT_EQ(loaded4.array_count<OvItem>(holder), 2u);
}

TEST(PrefabDerive, EmptyPrefabCopiesBeforeBuild)
{
    ecs::World world{cfg()};
    const ecs::PrefabId base = world.create_prefab();
    const ecs::Result<ecs::PrefabId> derived = world.derive_prefab(base);
    ASSERT_TRUE(derived.has_value());
    EXPECT_EQ(world.prefab_node(derived.value(), 0).value(), derived.value());
    EXPECT_EQ(world.prefab_node(derived.value(), 1).status(), ecs::EStatus::NotFound);
    EXPECT_EQ(world.derive_prefab(ecs::kNullPrefab).status(), ecs::EStatus::NotFound);
    EXPECT_EQ(world.prefab_node(ecs::kNullPrefab, 0).status(), ecs::EStatus::NotFound);
}

TEST(PrefabDerive, DisabledRowStaysOutOfTheQuery)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::PrefabId base = world.create_prefab();
    ASSERT_EQ(world.prefab_set<OvPos>(base, {1}), ecs::EStatus::Ok);
    const auto derived = world.derive_prefab(base);
    ASSERT_TRUE(derived.has_value());
    const ecs::Entity off = world.create();
    ASSERT_EQ(world.add<OvPos>(off, {9}), ecs::EStatus::Ok);
    ASSERT_EQ(world.set_enabled(off, false), ecs::EStatus::Ok);
    const ecs::Entity on =
        world.instantiate(derived.value(), ecs::PrefabOverride<OvPos>{derived.value(), {2}});
    EXPECT_TRUE(world.is_enabled(on));
    EXPECT_EQ(world.get<OvPos>(on)->x, 2);
    EXPECT_EQ(world.query<const OvPos>().count(), 1u);
    EXPECT_EQ((world.query<const OvPos, ecs::IncludeDisabled>().count()), 2u);
    const std::uint64_t with_prefab = world.state_hash();
    ASSERT_EQ(world.destroy_prefab(derived.value()), ecs::EStatus::Ok);
    EXPECT_EQ(world.state_hash(), with_prefab);
}

TEST(PrefabDerive, PendingIdInsideAValueIsRemapped)
{
    // Declared Entity offsets are rewritten at playback, for a deferred add and an override.
    ecs::World world{cfg()};
    ASSERT_EQ(world.register_component<OvLink>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<OvTag>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.set_entity_offsets<OvLink>(&OvLink::target), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<OvPendingRef>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    OvPendingRef::prefab = world.create_prefab();
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    const ecs::Entity pending = OvPendingRef::target;
    EXPECT_NE(pending.index & 0x80000000u, 0u);
    ecs::Entity added{};
    ecs::Entity spawned{};
    world.query<const OvLink>().each(
        [&](ecs::Entity entity, const OvLink& link)
        {
            (link.value == 1 ? added : spawned) = entity;
        });
    ASSERT_FALSE(added.is_null());
    ASSERT_FALSE(spawned.is_null());
    const ecs::Entity realized = world.get<OvLink>(added)->target;
    EXPECT_EQ(realized.index & 0x80000000u, 0u);
    EXPECT_TRUE(world.alive(realized));
    EXPECT_EQ(world.get<OvTag>(realized)->value, 7);
    EXPECT_EQ(world.get<OvLink>(spawned)->target, realized);
    EXPECT_EQ(world.get<OvLink>(spawned)->target.index & 0x80000000u, 0u);
    EXPECT_NE(realized, pending);
}

TEST(PrefabDerive, DeferredSetAndEachRemapDeclaredFields)
{
    ecs::World world{cfg()};
    ASSERT_EQ(world.register_component<OvLink>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<OvTag>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<OvPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<OvExtra>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<OvNest>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.set_entity_offsets<OvLink>(&OvLink::target), ecs::EStatus::Ok);
    const std::uint32_t nested[] = {
        static_cast<std::uint32_t>(offsetof(OvNest, slots[0])),
        static_cast<std::uint32_t>(offsetof(OvNest, slots[1])),
        static_cast<std::uint32_t>(offsetof(OvNest, slots[2])),
    };
    ASSERT_EQ(world.set_entity_offsets<OvNest>(nested, 3), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<OvSetPending>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity live = world.create();
    ASSERT_EQ(world.add<OvTag>(live, {3}), ecs::EStatus::Ok);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    const ecs::Entity set_target = world.get<OvLink>(OvSetPending::holder)->target;
    EXPECT_FALSE(pending_bit(set_target));
    EXPECT_EQ(world.get<OvTag>(set_target)->value, 4);
    EXPECT_TRUE(pending_bit(OvSetPending::target));

    const ecs::Entity seed = world.create();
    ASSERT_EQ(world.add<OvExtra>(seed, {1}), ecs::EStatus::Ok);
    world.query<const OvExtra>().each(
        [&](ecs::Entity, const OvExtra&)
        {
            const ecs::Entity pending = world.create();
            ASSERT_EQ(world.add<OvTag>(pending, {8}), ecs::EStatus::Ok);
            const ecs::Entity span_holder = world.create();
            const ecs::EStatus added = world.add<OvLink, OvPos>(span_holder, {pending, 1}, {4});
            ASSERT_EQ(added, ecs::EStatus::Ok);
            const ecs::Entity live_holder = world.create();
            ASSERT_EQ(world.add<OvLink>(live_holder, {live, 2}), ecs::EStatus::Ok);
            const ecs::Entity null_holder = world.create();
            ASSERT_EQ(world.add<OvLink>(null_holder, {ecs::kNullEntity, 5}), ecs::EStatus::Ok);
            const ecs::Entity nest_holder = world.create();
            OvNest nest{};
            nest.slots[0] = pending;
            nest.slots[1] = live;
            nest.slots[2] = ecs::kNullEntity;
            nest.tag = 6;
            ASSERT_EQ(world.add<OvNest>(nest_holder, nest), ecs::EStatus::Ok);
        });
    int seen = 0;
    world.query<const OvLink>().each(
        [&](ecs::Entity, const OvLink& link)
        {
            if (link.value == 1)
            {
                EXPECT_FALSE(pending_bit(link.target));
                EXPECT_EQ(world.get<OvTag>(link.target)->value, 8);
            }
            else if (link.value == 2)
            {
                EXPECT_EQ(link.target, live);
            }
            else if (link.value == 5)
            {
                EXPECT_TRUE(link.target.is_null());
            }

            ++seen;
        });
    EXPECT_EQ(seen, 4);
    world.query<const OvNest>().each(
        [&](ecs::Entity, const OvNest& nest)
        {
            EXPECT_FALSE(pending_bit(nest.slots[0]));
            EXPECT_EQ(world.get<OvTag>(nest.slots[0])->value, 8);
            EXPECT_EQ(nest.slots[1], live);
            EXPECT_TRUE(nest.slots[2].is_null());
            EXPECT_EQ(nest.tag, 6);
        });
    EXPECT_EQ(world.query<const OvNest>().count(), 1u);
    world.query<const OvPos, const OvLink>().each(
        [&](ecs::Entity, const OvPos& pos, const OvLink& link)
        {
            EXPECT_EQ(pos.x, 4);
            EXPECT_EQ(link.value, 1);
        });
}

TEST(PrefabDerive, UndeclaredEntityFieldStaysPending)
{
    ecs::World world{cfg()};
    ASSERT_EQ(world.register_component<OvRaw>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<OvExtra>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity seed = world.create();
    ASSERT_EQ(world.add<OvExtra>(seed, {1}), ecs::EStatus::Ok);
    ecs::Entity pending{};
    world.query<const OvExtra>().each(
        [&](ecs::Entity, const OvExtra&)
        {
            pending = world.create();
            const ecs::Entity holder = world.create();
            ASSERT_EQ(world.add<OvRaw>(holder, {pending, 1}), ecs::EStatus::Ok);
        });
    ASSERT_TRUE(pending_bit(pending));
    int seen = 0;
    world.query<const OvRaw>().each(
        [&](ecs::Entity, const OvRaw& raw)
        {
            EXPECT_EQ(raw.target, pending);
            EXPECT_TRUE(pending_bit(raw.target));
            ++seen;
        });
    EXPECT_EQ(seen, 1);
}

TEST(PrefabDerive, ImmediateSetKeepsPendingBits)
{
    // set of a component the entity already has writes before playback.
    ecs::World world{cfg()};
    ASSERT_EQ(world.register_component<OvLink>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.set_entity_offsets<OvLink>(&OvLink::target), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<OvSetImmediate>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    OvSetImmediate::holder = world.create();
    ASSERT_EQ(world.add<OvLink>(OvSetImmediate::holder, {}), ecs::EStatus::Ok);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(world.get<OvLink>(OvSetImmediate::holder)->target, OvSetImmediate::target);
    EXPECT_TRUE(pending_bit(world.get<OvLink>(OvSetImmediate::holder)->target));
    EXPECT_TRUE(world.alive(OvSetImmediate::target));
}

TEST(PrefabDerive, DroppedPendingBecomesNull)
{
    ecs::WorldConfig config = cfg();
    config.max_entities = 4;
    ecs::World world{config};
    ASSERT_EQ(world.register_component<OvLink>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.set_entity_offsets<OvLink>(&OvLink::target), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<AFill>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<BLink>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    BLink::holder = world.create();
    ASSERT_FALSE(BLink::holder.is_null());
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_TRUE(pending_bit(BLink::dropped));
    EXPECT_FALSE(world.alive(BLink::dropped));
    ASSERT_NE(world.get<OvLink>(BLink::holder), nullptr);
    EXPECT_TRUE(world.get<OvLink>(BLink::holder)->target.is_null());
    EXPECT_EQ(world.living_count(), 3u);
}

TEST(PrefabDerive, ParallelEachRemapsDeclaredFields)
{
    auto run = [](std::uint32_t threads, int& checked) -> std::uint64_t
    {
        ecs::WorldConfig config = cfg(threads);
        config.max_entities = 512;
        config.chunk_bytes = 256;
        ecs::World world{config};
        EXPECT_EQ(world.register_component<OvLink>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_component<OvTag>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_component<OvExtra>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.set_entity_offsets<OvLink>(&OvLink::target), ecs::EStatus::Ok);
        EXPECT_EQ(world.build(), ecs::EStatus::Ok);
        const ecs::PrefabId root = world.create_prefab();

        for (int i = 0; i < 40; ++i)
        {
            const ecs::Entity seed = world.create();
            EXPECT_EQ(world.add<OvExtra>(seed, {i + 1}), ecs::EStatus::Ok);
        }

        world.query<const OvExtra>().parallel_each(
            [&](ecs::Entity seed, const OvExtra& extra)
            {
                const ecs::Entity other = world.create();
                static_cast<void>(world.add<OvTag>(other, {extra.value}));
                const ecs::Entity holder = world.create();
                static_cast<void>(world.add<OvLink>(holder, {other, extra.value}));
                static_cast<void>(
                    world.instantiate(root,
                                      ecs::PrefabOverride<OvLink>{root, {seed, -extra.value}}));
            });
        checked = 0;
        world.query<const OvLink>().each(
            [&](ecs::Entity, const OvLink& link)
            {
                EXPECT_FALSE(pending_bit(link.target));
                EXPECT_TRUE(world.alive(link.target));

                if (link.value > 0)
                {
                    EXPECT_EQ(world.get<OvTag>(link.target)->value, link.value);
                }
                else
                {
                    EXPECT_EQ(world.get<OvExtra>(link.target)->value, -link.value);
                }

                ++checked;
            });
        return world.state_hash();
    };
    int serial_checked = 0;
    const std::uint64_t serial = run(1, serial_checked);
    EXPECT_EQ(serial_checked, 80);

    for (const std::uint32_t threads : {2u, 8u})
    {
        int checked = 0;
        EXPECT_EQ(run(threads, checked), serial);
        EXPECT_EQ(checked, 80);
    }
}

TEST(PrefabDerive, CopyPastTheNodeLimitChangesNothing)
{
    // 2^20 node ids in total: a 600'000-node graph fits once, not twice.
    ecs::World world{cfg()};
    prepare(world);
    const ecs::PrefabId base = world.create_prefab();
    ASSERT_EQ(world.prefab_set<OvPos>(base, {1}), ecs::EStatus::Ok);

    for (std::uint32_t i = 1; i < 600'000; ++i)
    {
        ASSERT_TRUE(world.prefab_add_node(base).has_value());
    }

    const auto before = world.save();
    ASSERT_TRUE(before.has_value());
    const ecs::Result<ecs::PrefabId> copy = world.derive_prefab(base);
    EXPECT_EQ(copy.status(), ecs::EStatus::CapacityExceeded);
    const auto after = world.save();
    ASSERT_TRUE(after.has_value());
    EXPECT_EQ(after.value(), before.value());
    const ecs::PrefabId small = world.create_prefab();
    ASSERT_FALSE(small.is_null());
    const ecs::Result<ecs::PrefabId> small_copy = world.derive_prefab(small);
    ASSERT_TRUE(small_copy.has_value());
    EXPECT_EQ(world.prefab_node(small_copy.value(), 1).status(), ecs::EStatus::NotFound);
    EXPECT_EQ(world.prefab_node(base, 599'999).status(), ecs::EStatus::Ok);
}

TEST(PrefabDerive, ParallelEachOverridesMatchSerial)
{
    auto run = [](std::uint32_t threads, int& checked)
    {
        // Small chunks so the 40 seeds span several parts.
        ecs::WorldConfig config = cfg(threads);
        config.chunk_bytes = 256;
        ecs::World world{config};
        EXPECT_EQ(world.register_component<OvPos>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_component<OvTag>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_component<OvExtra>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_relation<OvChild>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.build(), ecs::EStatus::Ok);
        const ecs::PrefabId root = world.create_prefab();
        const ecs::PrefabId child = world.prefab_add_node(root).value();
        EXPECT_EQ(world.prefab_set<OvPos>(root, {1}), ecs::EStatus::Ok);
        EXPECT_EQ(world.prefab_set<OvPos>(child, {1}), ecs::EStatus::Ok);
        EXPECT_EQ(world.prefab_relate<OvChild>(child, root), ecs::EStatus::Ok);

        for (int i = 0; i < 40; ++i)
        {
            const ecs::Entity seed = world.create();
            EXPECT_EQ(world.add<OvExtra>(seed, {i + 10}), ecs::EStatus::Ok);
        }

        world.query<const OvExtra>().parallel_each(
            [&](ecs::Entity, const OvExtra& extra)
            {
                const ecs::Entity spawned =
                    world.instantiate(root,
                                      ecs::PrefabOverride<OvPos>{child, {extra.value}},
                                      ecs::PrefabOverride<OvTag>{root, {extra.value}});
                static_cast<void>(world.add<OvExtra>(spawned, {-extra.value}));
            });
        checked = 0;
        world.query<const OvTag, const OvPos, const OvExtra>().each(
            [&](ecs::Entity entity, const OvTag& tag, const OvPos& pos, const OvExtra& extra)
            {
                EXPECT_EQ(pos.x, 1);
                EXPECT_EQ(extra.value, -tag.value);
                EXPECT_EQ(world.get<OvPos>(child_of(world, entity))->x, tag.value);
                ++checked;
            });
        return world.state_hash();
    };
    int serial_checked = 0;
    const std::uint64_t serial = run(1, serial_checked);
    EXPECT_EQ(serial_checked, 40);

    for (const std::uint32_t threads : {2u, 8u})
    {
        int checked = 0;
        EXPECT_EQ(run(threads, checked), serial);
        EXPECT_EQ(checked, 40);
    }
}

TEST(PrefabDerive, PendingFieldsInEveryDeferredValue)
{
    // create_n values, relation payloads, a singleton, a OneFrame add, and a disabled target.
    ecs::World world{cfg()};
    ASSERT_EQ(world.register_component<OvLink>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<OvTag>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<OvExtra>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<OvOwner>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<OvFlash>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_relation<OvVia>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.set_entity_offsets<OvLink>(&OvLink::target), ecs::EStatus::Ok);
    ASSERT_EQ(world.set_entity_offsets<OvOwner>(&OvOwner::owner), ecs::EStatus::Ok);
    ASSERT_EQ(world.set_entity_offsets<OvFlash>(&OvFlash::target), ecs::EStatus::Ok);
    ASSERT_EQ(world.set_entity_offsets<OvVia>(&OvVia::via), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity seed = world.create();
    ASSERT_EQ(world.add<OvExtra>(seed, {1}), ecs::EStatus::Ok);
    ecs::Entity many[3]{};
    ecs::Entity source{};
    ecs::Entity flashed{};
    world.query<const OvExtra>().each(
        [&](ecs::Entity, const OvExtra&)
        {
            const ecs::Entity target = world.create();
            ASSERT_EQ(world.add<OvTag>(target, {5}), ecs::EStatus::Ok);
            ASSERT_EQ(world.set_enabled(target, false), ecs::EStatus::Ok);
            ASSERT_EQ(world.create_n(3, many, OvLink{target, 1}, OvTag{2}), ecs::EStatus::Ok);
            source = world.create();
            ASSERT_EQ(world.add_relation<OvVia>(source, seed, {target, 3}), ecs::EStatus::Ok);
            ASSERT_EQ(world.set_singleton<OvOwner>({target, 4}), ecs::EStatus::Ok);
            flashed = world.create();
            ASSERT_EQ(world.add<OvFlash>(flashed, {target, 6}), ecs::EStatus::Ok);
        });
    ASSERT_NE(world.get<OvLink>(many[0]), nullptr);
    const ecs::Entity target = world.get<OvLink>(many[0])->target;
    EXPECT_FALSE(pending_bit(target));
    EXPECT_TRUE(world.alive(target));
    EXPECT_FALSE(world.is_enabled(target));
    EXPECT_EQ(world.get<OvTag>(target)->value, 5);

    for (const ecs::Entity entity : many)
    {
        EXPECT_EQ(world.get<OvLink>(entity)->target, target);
        EXPECT_EQ(world.get<OvTag>(entity)->value, 2);
    }

    const OvVia* via = world.get_relation<OvVia>(source, seed);
    ASSERT_NE(via, nullptr);
    EXPECT_EQ(via->via, target);
    EXPECT_EQ(via->value, 3);
    ASSERT_NE(world.singleton<OvOwner>(), nullptr);
    EXPECT_EQ(world.singleton<OvOwner>()->owner, target);
    ASSERT_NE(world.get<OvFlash>(flashed), nullptr);
    EXPECT_EQ(world.get<OvFlash>(flashed)->target, target);
}

TEST(PrefabDerive, ParallelPendingFieldsMatchSerialValues)
{
    // Every value-carrying command at 1, 2, and 8 threads: compare the values, not only the hash.
    struct Row
    {
        int value;
        int target_tag;
    };
    auto run = [](std::uint32_t threads, std::vector<Row>& rows) -> std::uint64_t
    {
        ecs::WorldConfig config = cfg(threads);
        config.max_entities = 1024;
        config.chunk_bytes = 256;
        ecs::World world{config};
        EXPECT_EQ(world.register_component<OvLink>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_component<OvTag>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_component<OvPos>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_component<OvExtra>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_relation<OvVia>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.set_entity_offsets<OvLink>(&OvLink::target), ecs::EStatus::Ok);
        EXPECT_EQ(world.set_entity_offsets<OvVia>(&OvVia::via), ecs::EStatus::Ok);
        EXPECT_EQ(world.build(), ecs::EStatus::Ok);
        const ecs::PrefabId root = world.create_prefab();
        EXPECT_EQ(world.prefab_set<OvPos>(root, {0}), ecs::EStatus::Ok);

        for (int i = 0; i < 40; ++i)
        {
            const ecs::Entity seed = world.create();
            EXPECT_EQ(world.add<OvExtra>(seed, {i + 1}), ecs::EStatus::Ok);
        }

        world.query<const OvExtra>().parallel_each(
            [&](ecs::Entity seed, const OvExtra& extra)
            {
                const int v = extra.value;
                const ecs::Entity other = world.create();
                static_cast<void>(world.add<OvTag>(other, {v}));
                const ecs::Entity span = world.create();
                static_cast<void>(world.add<OvLink, OvPos>(span, {other, 100 + v}, {v}));
                ecs::Entity batch[2]{};
                static_cast<void>(world.create_n(2, batch, OvLink{other, 200 + v}));
                static_cast<void>(
                    world.instantiate(root, ecs::PrefabOverride<OvLink>{root, {other, 300 + v}}));
                static_cast<void>(world.add_relation<OvVia>(seed, other, {other, 400 + v}));
            });
        rows.clear();
        world.query<const OvLink>().each(
            [&](ecs::Entity, const OvLink& link)
            {
                EXPECT_FALSE(pending_bit(link.target));
                const OvTag* tag = world.get<OvTag>(link.target);
                rows.push_back({link.value, tag != nullptr ? tag->value : -1});
            });
        world.each_relation<OvVia>(
            [&](ecs::Entity from, ecs::Entity to)
            {
                const OvVia* via = world.get_relation<OvVia>(from, to);
                EXPECT_EQ(via->via, to);
                const OvTag* tag = world.get<OvTag>(via->via);
                rows.push_back({via->value, tag != nullptr ? tag->value : -1});
            });
        return world.state_hash();
    };
    std::vector<Row> serial;
    const std::uint64_t serial_hash = run(1, serial);
    ASSERT_EQ(serial.size(), 40u * 5u);

    for (const Row& row : serial)
    {
        EXPECT_EQ(row.value % 100, row.target_tag);
    }

    for (const std::uint32_t threads : {2u, 8u})
    {
        std::vector<Row> rows;
        EXPECT_EQ(run(threads, rows), serial_hash);
        ASSERT_EQ(rows.size(), serial.size());

        for (std::size_t i = 0; i < rows.size(); ++i)
        {
            EXPECT_EQ(rows[i].value, serial[i].value);
            EXPECT_EQ(rows[i].target_tag, serial[i].target_tag);
        }
    }
}

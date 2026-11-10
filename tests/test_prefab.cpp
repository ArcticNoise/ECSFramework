#include <ecs/World.hpp>
#include <ecs/WorldConfig.hpp>
#include <ecs/Writes.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

#include <cstring>
#include <vector>

struct PrefabPos
{
    int x;
};
ECS_COMPONENT(PrefabPos);

struct PrefabTag
{
    int value;
};
ECS_COMPONENT(PrefabTag);

struct PrefabChild
{
};
ECS_RELATION_CHILD(PrefabChild);

struct PrefabClock
{
    int t;
};
ECS_COMPONENT_SINGLETON(PrefabClock);

struct PrefabGhost
{
    int v;
};
ECS_COMPONENT(PrefabGhost);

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
        ASSERT_EQ(world.register_component<PrefabPos>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_component<PrefabTag>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_relation<PrefabChild>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    }

    ecs::PrefabId make_tree(ecs::World& world)
    {
        const ecs::PrefabId root = world.create_prefab();
        const ecs::Result<ecs::PrefabId> child = world.prefab_add_node(root);
        EXPECT_TRUE(child.has_value());
        EXPECT_EQ(world.prefab_set<PrefabPos>(root, {1}), ecs::EStatus::Ok);
        EXPECT_EQ(world.prefab_set<PrefabPos>(child.value(), {2}), ecs::EStatus::Ok);
        EXPECT_EQ(world.prefab_relate<PrefabChild>(child.value(), root), ecs::EStatus::Ok);
        return root;
    }

    struct PrefabSpawn
    {
        ECS_SYSTEM_NAME(PrefabSpawn);
        using Writes = ecs::Writes<PrefabTag>;
        static ecs::PrefabId prefab;

        void update(ecs::SystemContext& ctx)
        {
            const ecs::Entity root = ctx.instantiate(prefab);
            static_cast<void>(ctx.add<PrefabTag>(root, {7}));
        }
    };

    ecs::PrefabId PrefabSpawn::prefab{};

    struct PrefabWaveA
    {
        ECS_SYSTEM_NAME(PrefabWaveA);
        static ecs::PrefabId prefab;

        void update(ecs::SystemContext& ctx)
        {
            static_cast<void>(ctx.instantiate(prefab));
        }
    };

    struct PrefabWaveB
    {
        ECS_SYSTEM_NAME(PrefabWaveB);
        static ecs::PrefabId prefab;

        void update(ecs::SystemContext& ctx)
        {
            static_cast<void>(ctx.instantiate(prefab));
        }
    };

    ecs::PrefabId PrefabWaveA::prefab{};
    ecs::PrefabId PrefabWaveB::prefab{};

    struct PrefabForeign
    {
        ECS_SYSTEM_NAME(PrefabForeign);
        static ecs::World* other;
        static ecs::PrefabId id;
        static ecs::EStatus destroyed;
        static ecs::EStatus removed;

        void update(ecs::SystemContext&)
        {
            destroyed = other->destroy_prefab(id);
            removed = other->prefab_remove<PrefabPos>(id);
        }
    };

    ecs::World* PrefabForeign::other = nullptr;
    ecs::PrefabId PrefabForeign::id{};
    ecs::EStatus PrefabForeign::destroyed = ecs::EStatus::Ok;
    ecs::EStatus PrefabForeign::removed = ecs::EStatus::Ok;
} // namespace

TEST(Prefab, InstantiateCopiesComponentsRelationsAndChildren)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::World bare{cfg()};
    static_cast<void>(bare);
    const std::uint64_t before = world.state_hash();
    const ecs::PrefabId root = make_tree(world);
    EXPECT_EQ(world.state_hash(), before);
    const ecs::Entity entity = world.instantiate(root);
    ASSERT_FALSE(entity.is_null());
    ASSERT_NE(world.get<PrefabPos>(entity), nullptr);
    EXPECT_EQ(world.get<PrefabPos>(entity)->x, 1);
    ecs::Entity child{};
    int children = 0;
    world.each_relation_to<PrefabChild>(entity,
                                        [&](ecs::Entity source)
                                        {
                                            ++children;
                                            child = source;
                                        });
    EXPECT_EQ(children, 1);
    ASSERT_NE(world.get<PrefabPos>(child), nullptr);
    EXPECT_EQ(world.get<PrefabPos>(child)->x, 2);
    ASSERT_EQ(world.destroy(entity), ecs::EStatus::Ok);
    EXPECT_FALSE(world.alive(entity));
    EXPECT_FALSE(world.alive(child));
}

TEST(Prefab, CopiesAreDeterministic)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::PrefabId root = make_tree(world);
    ecs::Entity roots[3]{};
    ASSERT_EQ(world.instantiate_n(root, 3, roots), ecs::EStatus::Ok);
    EXPECT_LT(roots[0], roots[1]);
    EXPECT_LT(roots[1], roots[2]);
    EXPECT_EQ(roots[1].index, roots[0].index + 2);
    EXPECT_EQ(roots[2].index, roots[1].index + 2);

    ecs::World again{cfg()};
    prepare(again);
    const ecs::PrefabId again_root = make_tree(again);
    ecs::Entity second[3]{};
    ASSERT_EQ(again.instantiate_n(again_root, 3, second), ecs::EStatus::Ok);
    EXPECT_EQ(second[0], roots[0]);
    EXPECT_EQ(second[1], roots[1]);
    EXPECT_EQ(second[2], roots[2]);
    EXPECT_EQ(world.state_hash(), again.state_hash());
}

TEST(Prefab, SystemInstantiateIsDeferred)
{
    ecs::World world{cfg()};
    ASSERT_EQ(world.register_component<PrefabPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<PrefabTag>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_relation<PrefabChild>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<PrefabSpawn>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    PrefabSpawn::prefab = make_tree(world);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(world.living_count(), 2u);
    int tagged = 0;
    world.query<PrefabTag>().each(
        [&](ecs::Entity entity, const PrefabTag& tag)
        {
            ++tagged;
            EXPECT_EQ(tag.value, 7);
            EXPECT_EQ(world.get<PrefabPos>(entity)->x, 1);
        });
    EXPECT_EQ(tagged, 1);
}

TEST(Prefab, ParallelInstantiateMatches)
{
    auto run = [](std::uint32_t threads)
    {
        ecs::World world{cfg(threads)};
        EXPECT_EQ(world.register_component<PrefabPos>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_relation<PrefabChild>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_system<PrefabWaveA>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_system<PrefabWaveB>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.build(), ecs::EStatus::Ok);
        PrefabWaveA::prefab = make_tree(world);
        PrefabWaveB::prefab = PrefabWaveA::prefab;
        EXPECT_EQ(world.update(0.016f), ecs::EStatus::Ok);
        return world.state_hash();
    };

    EXPECT_EQ(run(1), run(4));
}

TEST(Prefab, SaveRestoresTemplate)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::PrefabId root = make_tree(world);
    const ecs::Entity entity = world.instantiate(root);
    const std::uint64_t hash = world.state_hash();
    const auto saved = world.save();
    ASSERT_TRUE(saved.has_value());
    ecs::World loaded{cfg()};
    prepare(loaded);
    ASSERT_EQ(loaded.load(saved.value()), ecs::EStatus::Ok);
    EXPECT_EQ(loaded.state_hash(), hash);
    const ecs::Entity extra = loaded.instantiate(root);
    ASSERT_FALSE(extra.is_null());
    EXPECT_EQ(loaded.get<PrefabPos>(extra)->x, 1);
    EXPECT_NE(extra, entity);
}

TEST(Prefab, CreateStopsAtTheLoadIndexCap)
{
    ecs::World world{cfg()};
    prepare(world);
    constexpr std::uint32_t kCap = 1u << 20;
    std::uint32_t made = 0;

    for (; made < kCap; ++made)
    {
        const ecs::PrefabId id = world.create_prefab();

        if (id.is_null())
        {
            break;
        }
    }

    EXPECT_EQ(made, kCap - 1);
    EXPECT_TRUE(world.create_prefab().is_null());
    EXPECT_EQ(world.last_status(), ecs::EStatus::CapacityExceeded);
    const ecs::PrefabId root = world.create_prefab();
    EXPECT_TRUE(root.is_null());
}

TEST(Prefab, MissingPrefabIsNotFound)
{
    ecs::World world{cfg()};
    prepare(world);
    EXPECT_TRUE(world.instantiate(ecs::kNullPrefab).is_null());
    EXPECT_EQ(world.last_status(), ecs::EStatus::NotFound);
}

TEST(Prefab, DestroyDropsTheWholeGraph)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::PrefabId root = world.create_prefab();
    const ecs::Result<ecs::PrefabId> child = world.prefab_add_node(root);
    ASSERT_TRUE(child.has_value());
    const ecs::Result<ecs::PrefabId> grand = world.prefab_add_node(child.value());
    ASSERT_TRUE(grand.has_value());
    ASSERT_EQ(world.prefab_set<PrefabPos>(root, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.destroy_prefab(child.value()), ecs::EStatus::Ok);
    EXPECT_EQ(world.destroy_prefab(root), ecs::EStatus::NotFound);
    EXPECT_EQ(world.destroy_prefab(child.value()), ecs::EStatus::NotFound);
    EXPECT_EQ(world.destroy_prefab(grand.value()), ecs::EStatus::NotFound);
    EXPECT_EQ(world.destroy_prefab(ecs::kNullPrefab), ecs::EStatus::NotFound);
    EXPECT_TRUE(world.instantiate(root).is_null());
    EXPECT_EQ(world.last_status(), ecs::EStatus::NotFound);
    EXPECT_TRUE(world.instantiate(grand.value()).is_null());
}

TEST(Prefab, DestroyLeavesInstancesAndHash)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::PrefabId root = make_tree(world);
    const ecs::Entity entity = world.instantiate(root);
    ASSERT_FALSE(entity.is_null());
    const std::uint64_t hash = world.state_hash();
    const ecs::EntityIndex living = world.living_count();
    ASSERT_EQ(world.destroy_prefab(root), ecs::EStatus::Ok);
    EXPECT_EQ(world.state_hash(), hash);
    EXPECT_EQ(world.living_count(), living);
    EXPECT_TRUE(world.alive(entity));
    ASSERT_NE(world.get<PrefabPos>(entity), nullptr);
    EXPECT_EQ(world.get<PrefabPos>(entity)->x, 1);
    EXPECT_TRUE(world.instantiate(root).is_null());
}

TEST(Prefab, DestroyRecyclesTheIndex)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::PrefabId only = world.create_prefab();
    ASSERT_FALSE(only.is_null());
    ASSERT_EQ(world.destroy_prefab(only), ecs::EStatus::Ok);
    const ecs::PrefabId again = world.create_prefab();
    EXPECT_EQ(again.index, only.index);
    EXPECT_NE(again.generation, only.generation);
    EXPECT_EQ(world.prefab_set<PrefabPos>(only, {1}), ecs::EStatus::NotFound);
    ASSERT_EQ(world.prefab_set<PrefabPos>(again, {9}), ecs::EStatus::Ok);
    const ecs::Entity entity = world.instantiate(again);
    ASSERT_FALSE(entity.is_null());
    EXPECT_EQ(world.get<PrefabPos>(entity)->x, 9);
    EXPECT_TRUE(world.instantiate(only).is_null());
}

TEST(Prefab, RemoveDropsOneComponent)
{
    ecs::World world{cfg()};
    prepare(world);
    const ecs::PrefabId root = world.create_prefab();
    const ecs::Result<ecs::PrefabId> child = world.prefab_add_node(root);
    ASSERT_TRUE(child.has_value());
    ASSERT_EQ(world.prefab_set<PrefabPos>(root, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.prefab_set<PrefabTag>(root, {4}), ecs::EStatus::Ok);
    ASSERT_EQ(world.prefab_set<PrefabPos>(child.value(), {2}), ecs::EStatus::Ok);
    ASSERT_EQ(world.prefab_relate<PrefabChild>(child.value(), root), ecs::EStatus::Ok);
    const ecs::Entity early = world.instantiate(root);
    ASSERT_FALSE(early.is_null());
    ASSERT_EQ(world.prefab_remove<PrefabTag>(root), ecs::EStatus::Ok);
    EXPECT_EQ(world.prefab_remove<PrefabTag>(root), ecs::EStatus::NotFound);
    ASSERT_NE(world.get<PrefabTag>(early), nullptr);
    EXPECT_EQ(world.get<PrefabTag>(early)->value, 4);
    const ecs::Entity entity = world.instantiate(root);
    ASSERT_FALSE(entity.is_null());
    ASSERT_NE(world.get<PrefabPos>(entity), nullptr);
    EXPECT_EQ(world.get<PrefabPos>(entity)->x, 1);
    EXPECT_EQ(world.get<PrefabTag>(entity), nullptr);
    ecs::Entity spawned_child{};
    int children = 0;
    world.each_relation_to<PrefabChild>(entity,
                                        [&](ecs::Entity source)
                                        {
                                            ++children;
                                            spawned_child = source;
                                        });
    EXPECT_EQ(children, 1);
    ASSERT_NE(world.get<PrefabPos>(spawned_child), nullptr);
    EXPECT_EQ(world.get<PrefabPos>(spawned_child)->x, 2);
}

TEST(Prefab, RemoveRejectsBadTargets)
{
    ecs::World unbuilt{cfg()};
    ASSERT_EQ(unbuilt.register_component<PrefabPos>(), ecs::EStatus::Ok);
    const ecs::PrefabId early = unbuilt.create_prefab();
    ASSERT_FALSE(early.is_null());
    EXPECT_EQ(unbuilt.prefab_remove<PrefabPos>(early), ecs::EStatus::WorldNotBuilt);
    ASSERT_EQ(unbuilt.destroy_prefab(early), ecs::EStatus::Ok);
    EXPECT_EQ(unbuilt.destroy_prefab(early), ecs::EStatus::NotFound);

    ecs::World world{cfg()};
    ASSERT_EQ(world.register_component<PrefabPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<PrefabClock>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    EXPECT_EQ(world.prefab_remove<PrefabPos>(ecs::kNullPrefab), ecs::EStatus::NotFound);
    EXPECT_EQ(world.destroy_prefab(ecs::kNullPrefab), ecs::EStatus::NotFound);
    const ecs::PrefabId id = world.create_prefab();
    ASSERT_EQ(world.prefab_set<PrefabPos>(id, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.prefab_remove<PrefabPos>(id), ecs::EStatus::Ok);
    EXPECT_EQ(world.prefab_remove<PrefabPos>(id), ecs::EStatus::NotFound);
    EXPECT_EQ(world.prefab_remove<PrefabGhost>(id), ecs::EStatus::InvalidComponent);
    EXPECT_EQ(world.prefab_remove<PrefabClock>(id), ecs::EStatus::IsSingleton);
    ASSERT_EQ(world.destroy_prefab(id), ecs::EStatus::Ok);
    EXPECT_EQ(world.prefab_remove<PrefabPos>(id), ecs::EStatus::NotFound);
}

TEST(Prefab, ForeignSystemCannotEditTemplate)
{
    ecs::World home{cfg()};
    ecs::World other{cfg()};
    prepare(other);
    ASSERT_EQ(home.register_system<PrefabForeign>(), ecs::EStatus::Ok);
    ASSERT_EQ(home.build(), ecs::EStatus::Ok);
    const ecs::PrefabId root = make_tree(other);
    PrefabForeign::other = &other;
    PrefabForeign::id = root;
    PrefabForeign::destroyed = ecs::EStatus::Ok;
    PrefabForeign::removed = ecs::EStatus::Ok;
    ASSERT_EQ(home.update(0.016f), ecs::EStatus::AccessConflict);
    EXPECT_NE(std::strstr(home.last_error(), "cross-world"), nullptr);
    EXPECT_EQ(PrefabForeign::destroyed, ecs::EStatus::AccessConflict);
    EXPECT_EQ(PrefabForeign::removed, ecs::EStatus::AccessConflict);
    const ecs::Entity entity = other.instantiate(root);
    ASSERT_FALSE(entity.is_null());
    ASSERT_NE(other.get<PrefabPos>(entity), nullptr);
    EXPECT_EQ(other.get<PrefabPos>(entity)->x, 1);
}

#include <ecs/World.hpp>
#include <ecs/WorldConfig.hpp>
#include <ecs/Writes.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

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

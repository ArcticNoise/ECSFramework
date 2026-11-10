#include <ecs/OnAdded.hpp>
#include <ecs/World.hpp>
#include <ecs/WorldConfig.hpp>
#include <ecs/Writes.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

struct MovePos
{
    int x;
};
ECS_COMPONENT(MovePos);

struct MoveTag
{
    int value;
};
ECS_COMPONENT(MoveTag);

struct MoveClock
{
    int t;
};
ECS_COMPONENT_SINGLETON(MoveClock);

struct MoveLikes
{
};
ECS_RELATION(MoveLikes);

namespace
{
    struct MoveBump
    {
        ECS_SYSTEM_NAME(MoveBump);
        using Writes = ecs::Writes<MovePos>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [](MovePos& pos)
                {
                    pos.x += 1;
                });
        }
    };

    ecs::WorldConfig move_config()
    {
        ecs::WorldConfig config{};
        config.max_entities = 64;
        config.thread_count = 1;
        return config;
    }

    void prepare(ecs::World& world)
    {
        ASSERT_EQ(world.register_component<MovePos>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_component<MoveTag>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_component<MoveClock>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_relation<MoveLikes>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_system<MoveBump>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    }
} // namespace

TEST(WorldMove, ConstructionTransfersState)
{
    int added = 0;
    ecs::Entity entity{};
    ecs::Entity other{};
    ecs::PrefabId prefab{};
    std::uint64_t hash = 0;
    ecs::FrameIndex frame = 0;
    ecs::EntityIndex living = 0;
    ecs::SystemId system = 0;
    ecs::World dest{move_config()};

    {
        ecs::World source{move_config()};
        prepare(source);
        entity = source.create();
        other = source.create();
        ASSERT_FALSE(entity.is_null());
        ASSERT_FALSE(other.is_null());
        ASSERT_EQ(source.add<MovePos>(entity, {0}), ecs::EStatus::Ok);
        ASSERT_EQ(source.add_relation<MoveLikes>(entity, other), ecs::EStatus::Ok);
        ASSERT_EQ(source.set_singleton<MoveClock>({3}), ecs::EStatus::Ok);
        ASSERT_EQ(source
                      .observer<ecs::OnAdded<MoveTag>>(
                          [&](ecs::Entity, const MoveTag& tag)
                          {
                              added += tag.value;
                          })
                      .status(),
                  ecs::EStatus::Ok);
        prefab = source.create_prefab();
        ASSERT_FALSE(prefab.is_null());
        ASSERT_EQ(source.prefab_set<MovePos>(prefab, {5}), ecs::EStatus::Ok);
        ASSERT_EQ(source.update(0.016f), ecs::EStatus::Ok);
        ASSERT_EQ(source.get<MovePos>(entity)->x, 1);
        hash = source.state_hash();
        frame = source.frame();
        living = source.living_count();
        const ecs::Result<ecs::SystemId> id = source.system_id<MoveBump>();
        ASSERT_TRUE(id.has_value());
        system = id.value();
        dest = std::move(source);
    }

    EXPECT_EQ(dest.state_hash(), hash);
    EXPECT_EQ(dest.frame(), frame);
    EXPECT_EQ(dest.living_count(), living);
    EXPECT_EQ(dest.config().max_entities, 64u);
    EXPECT_TRUE(dest.alive(entity));
    EXPECT_TRUE(dest.alive(other));
    ASSERT_NE(dest.get<MovePos>(entity), nullptr);
    EXPECT_EQ(dest.get<MovePos>(entity)->x, 1);
    EXPECT_TRUE(dest.has_relation<MoveLikes>(entity, other));
    ASSERT_NE(dest.singleton<MoveClock>(), nullptr);
    EXPECT_EQ(dest.singleton<MoveClock>()->t, 3);
    const ecs::Result<ecs::SystemId> moved_system = dest.system_id<MoveBump>();
    ASSERT_TRUE(moved_system.has_value());
    EXPECT_EQ(moved_system.value(), system);
    ASSERT_EQ(dest.add<MoveTag>(other, {4}), ecs::EStatus::Ok);
    EXPECT_EQ(added, 4);
    const ecs::Entity spawned = dest.instantiate(prefab);
    ASSERT_FALSE(spawned.is_null());
    ASSERT_NE(dest.get<MovePos>(spawned), nullptr);
    EXPECT_EQ(dest.get<MovePos>(spawned)->x, 5);
    ASSERT_EQ(dest.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(dest.get<MovePos>(entity)->x, 2);
    EXPECT_EQ(dest.frame(), frame + 1);
    EXPECT_TRUE(dest.system_enabled<MoveBump>());
}

TEST(WorldMove, AssignmentReplacesTheTarget)
{
    int source_added = 0;
    int target_added = 0;
    ecs::World source{move_config()};
    ecs::World target{move_config()};
    prepare(source);
    prepare(target);
    const ecs::Entity source_entity = source.create();
    const ecs::Entity source_other = source.create();
    const ecs::Entity target_entity = target.create();
    ASSERT_EQ(source.add<MovePos>(source_entity, {7}), ecs::EStatus::Ok);
    ASSERT_EQ(source.add_relation<MoveLikes>(source_entity, source_other), ecs::EStatus::Ok);
    ASSERT_EQ(source.set_singleton<MoveClock>({4}), ecs::EStatus::Ok);
    ASSERT_EQ(target.add<MovePos>(target_entity, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(target.set_singleton<MoveClock>({1}), ecs::EStatus::Ok);
    ASSERT_EQ(source
                  .observer<ecs::OnAdded<MoveTag>>(
                      [&](ecs::Entity, const MoveTag& tag)
                      {
                          source_added += tag.value;
                      })
                  .status(),
              ecs::EStatus::Ok);
    ASSERT_EQ(target
                  .observer<ecs::OnAdded<MoveTag>>(
                      [&](ecs::Entity, const MoveTag& tag)
                      {
                          target_added += tag.value;
                      })
                  .status(),
              ecs::EStatus::Ok);
    const std::uint64_t hash = source.state_hash();
    EXPECT_NE(hash, target.state_hash());
    target = std::move(source);
    EXPECT_EQ(target.state_hash(), hash);
    ASSERT_NE(target.get<MovePos>(source_entity), nullptr);
    EXPECT_EQ(target.get<MovePos>(source_entity)->x, 7);
    EXPECT_TRUE(target.has_relation<MoveLikes>(source_entity, source_other));
    ASSERT_NE(target.singleton<MoveClock>(), nullptr);
    EXPECT_EQ(target.singleton<MoveClock>()->t, 4);
    ASSERT_EQ(target.add<MoveTag>(source_other, {2}), ecs::EStatus::Ok);
    EXPECT_EQ(source_added, 2);
    EXPECT_EQ(target_added, 0);
    ASSERT_EQ(target.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(target.get<MovePos>(source_entity)->x, 8);
}

TEST(WorldMove, MovedFromAcceptsAssignment)
{
    ecs::World slot{move_config()};
    prepare(slot);
    const ecs::Entity original = slot.create();
    ASSERT_EQ(slot.add<MovePos>(original, {1}), ecs::EStatus::Ok);
    ecs::World held(std::move(slot));
    ecs::World fresh{move_config()};
    prepare(fresh);
    const ecs::Entity created = fresh.create();
    ASSERT_EQ(fresh.add<MovePos>(created, {9}), ecs::EStatus::Ok);
    const std::uint64_t hash = fresh.state_hash();
    slot = std::move(fresh);
    EXPECT_EQ(slot.state_hash(), hash);
    ASSERT_NE(slot.get<MovePos>(created), nullptr);
    EXPECT_EQ(slot.get<MovePos>(created)->x, 9);
    ASSERT_NE(held.get<MovePos>(original), nullptr);
    EXPECT_EQ(held.get<MovePos>(original)->x, 1);

    ecs::World donor{move_config()};
    prepare(donor);
    const ecs::Entity donor_entity = donor.create();
    ASSERT_EQ(donor.add<MovePos>(donor_entity, {2}), ecs::EStatus::Ok);
    ecs::World kept(std::move(donor));
    ecs::World victim{move_config()};
    prepare(victim);
    const ecs::Entity victim_entity = victim.create();
    ASSERT_EQ(victim.add<MovePos>(victim_entity, {8}), ecs::EStatus::Ok);
    victim = std::move(donor);
    ecs::World restored{move_config()};
    prepare(restored);
    const ecs::Entity restored_entity = restored.create();
    ASSERT_EQ(restored.add<MovePos>(restored_entity, {6}), ecs::EStatus::Ok);
    const std::uint64_t restored_hash = restored.state_hash();
    victim = std::move(restored);
    EXPECT_EQ(victim.state_hash(), restored_hash);
    ASSERT_NE(victim.get<MovePos>(restored_entity), nullptr);
    EXPECT_EQ(victim.get<MovePos>(restored_entity)->x, 6);
    ASSERT_NE(kept.get<MovePos>(donor_entity), nullptr);
    EXPECT_EQ(kept.get<MovePos>(donor_entity)->x, 2);
}

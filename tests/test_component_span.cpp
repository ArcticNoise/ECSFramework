#include "command_buffer.hpp"

#include <ecs/CommandSink.hpp>
#include <ecs/OnAdded.hpp>
#include <ecs/OnRemoved.hpp>
#include <ecs/World.hpp>
#include <ecs/Writes.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

#include <string>
#include <vector>

struct SpanKeep
{
    int value;
};
ECS_COMPONENT(SpanKeep);

struct SpanAye
{
    int value;
};
ECS_COMPONENT(SpanAye);

struct SpanBee
{
    int value;
};
ECS_COMPONENT(SpanBee);

struct SpanCee
{
    int value;
};
ECS_COMPONENT(SpanCee);

struct SpanZed
{
    int value;
};
ECS_COMPONENT(SpanZed);

struct SpanClock
{
    int value;
};
ECS_COMPONENT_SINGLETON(SpanClock);

struct SpanHit
{
    int value;
};
ECS_COMPONENT_ONEFRAME(SpanHit);

struct SpanMissing
{
    int value;
};
ECS_COMPONENT(SpanMissing);

struct SpanLink
{
};
ECS_RELATION(SpanLink);

namespace
{
    ecs::World make_world()
    {
        ecs::World world;
        world.register_component<SpanKeep>();
        world.register_component<SpanAye>();
        world.register_component<SpanBee>();
        world.register_component<SpanCee>();
        world.register_component<SpanZed>();
        world.register_component<SpanClock>();
        world.register_component<SpanHit>();
        world.register_relation<SpanLink>();
        world.build();
        return world;
    }
} // namespace

TEST(ComponentSpan, AddKeepsExistingColumnAndSetsNewValues)
{
    auto world = make_world();
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<SpanKeep>(entity, {42}), ecs::EStatus::Ok);

    ASSERT_EQ((world.add<SpanAye, SpanBee, SpanCee, SpanZed>(entity, {1}, {2}, {3}, {4})),
              ecs::EStatus::Ok);

    ASSERT_NE(world.get<SpanKeep>(entity), nullptr);
    EXPECT_EQ(world.get<SpanKeep>(entity)->value, 42);
    ASSERT_NE(world.get<SpanAye>(entity), nullptr);
    EXPECT_EQ(world.get<SpanAye>(entity)->value, 1);
    ASSERT_NE(world.get<SpanBee>(entity), nullptr);
    EXPECT_EQ(world.get<SpanBee>(entity)->value, 2);
    ASSERT_NE(world.get<SpanCee>(entity), nullptr);
    EXPECT_EQ(world.get<SpanCee>(entity)->value, 3);
    ASSERT_NE(world.get<SpanZed>(entity), nullptr);
    EXPECT_EQ(world.get<SpanZed>(entity)->value, 4);
}

TEST(ComponentSpan, RemoveDropsOnlyNamedTypes)
{
    auto world = make_world();
    const ecs::Entity entity = world.create();
    ASSERT_EQ((world.add<SpanKeep, SpanAye, SpanBee>(entity, {7}, {1}, {2})), ecs::EStatus::Ok);

    ASSERT_EQ((world.remove<SpanAye, SpanBee>(entity)), ecs::EStatus::Ok);

    EXPECT_TRUE(world.has<SpanKeep>(entity));
    EXPECT_EQ(world.get<SpanKeep>(entity)->value, 7);
    EXPECT_FALSE(world.has<SpanAye>(entity));
    EXPECT_FALSE(world.has<SpanBee>(entity));
    EXPECT_EQ(world.get<SpanAye>(entity), nullptr);
}

TEST(ComponentSpan, AlreadyPresentIsSkippedAndValueStays)
{
    auto world = make_world();
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<SpanAye>(entity, {9}), ecs::EStatus::Ok);

    EXPECT_EQ((world.add<SpanAye, SpanBee>(entity, {1}, {2})), ecs::EStatus::AlreadyExists);

    EXPECT_EQ(world.get<SpanAye>(entity)->value, 9);
    ASSERT_NE(world.get<SpanBee>(entity), nullptr);
    EXPECT_EQ(world.get<SpanBee>(entity)->value, 2);
}

TEST(ComponentSpan, AbsentRemoveReturnsNotFoundAndDropsTheRest)
{
    auto world = make_world();
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<SpanAye>(entity, {3}), ecs::EStatus::Ok);

    EXPECT_EQ((world.remove<SpanBee, SpanAye>(entity)), ecs::EStatus::NotFound);

    EXPECT_FALSE(world.has<SpanAye>(entity));
    EXPECT_FALSE(world.has<SpanBee>(entity));
}

TEST(ComponentSpan, DuplicateInPackAddsOnce)
{
    auto world = make_world();
    const ecs::Entity entity = world.create();
    int aye_added = 0;
    int zed_added = 0;
    ASSERT_EQ(world
                  .observer<ecs::OnAdded<SpanAye>>(
                      [&](ecs::Entity, const SpanAye& aye)
                      {
                          ++aye_added;
                          EXPECT_EQ(aye.value, 1);
                      })
                  .status(),
              ecs::EStatus::Ok);
    ASSERT_EQ(world
                  .observer<ecs::OnAdded<SpanZed>>(
                      [&](ecs::Entity, const SpanZed& zed)
                      {
                          ++zed_added;
                          EXPECT_EQ(zed.value, 4);
                      })
                  .status(),
              ecs::EStatus::Ok);

    EXPECT_EQ((world.add<SpanAye, SpanAye, SpanZed>(entity, {1}, {8}, {4})),
              ecs::EStatus::AlreadyExists);

    EXPECT_EQ(aye_added, 1);
    EXPECT_EQ(zed_added, 1);
    EXPECT_EQ(world.get<SpanAye>(entity)->value, 1);
    EXPECT_EQ(world.get<SpanZed>(entity)->value, 4);
}

TEST(ComponentSpan, ImmediateObserversFollowPackOrderAfterTheWholeSet)
{
    auto world = make_world();
    const ecs::Entity entity = world.create();
    std::vector<char> order;
    bool aye_visible_from_zed = false;
    bool zed_still_present_from_aye_remove = true;

    ASSERT_EQ(world
                  .observer<ecs::OnAdded<SpanZed>>(
                      [&](ecs::Entity ent, const SpanZed& zed)
                      {
                          order.push_back('Z');
                          EXPECT_EQ(zed.value, 4);
                          aye_visible_from_zed =
                              world.has<SpanAye>(ent) && world.get<SpanAye>(ent)->value == 1;
                      })
                  .status(),
              ecs::EStatus::Ok);
    ASSERT_EQ(world
                  .observer<ecs::OnAdded<SpanAye>>(
                      [&](ecs::Entity, const SpanAye& aye)
                      {
                          order.push_back('A');
                          EXPECT_EQ(aye.value, 1);
                      })
                  .status(),
              ecs::EStatus::Ok);
    ASSERT_EQ(world
                  .observer<ecs::OnRemoved<SpanZed>>(
                      [&](ecs::Entity ent, const SpanZed& zed)
                      {
                          order.push_back('z');
                          EXPECT_EQ(zed.value, 4);
                          zed_still_present_from_aye_remove = world.has<SpanAye>(ent);
                      })
                  .status(),
              ecs::EStatus::Ok);
    ASSERT_EQ(world
                  .observer<ecs::OnRemoved<SpanAye>>(
                      [&](ecs::Entity, const SpanAye& aye)
                      {
                          order.push_back('a');
                          EXPECT_EQ(aye.value, 1);
                      })
                  .status(),
              ecs::EStatus::Ok);

    ASSERT_EQ((world.add<SpanZed, SpanAye>(entity, {4}, {1})), ecs::EStatus::Ok);
    ASSERT_EQ(order.size(), 2u);
    EXPECT_EQ(order[0], 'Z');
    EXPECT_EQ(order[1], 'A');
    EXPECT_TRUE(aye_visible_from_zed);

    order.clear();
    ASSERT_EQ((world.remove<SpanZed, SpanAye>(entity)), ecs::EStatus::Ok);
    ASSERT_EQ(order.size(), 2u);
    EXPECT_EQ(order[0], 'z');
    EXPECT_EQ(order[1], 'a');
    EXPECT_FALSE(zed_still_present_from_aye_remove);
}

TEST(ComponentSpan, SingletonInThePackDoesNotLandOnTheEntity)
{
    auto world = make_world();
    const ecs::Entity entity = world.create();

    EXPECT_EQ((world.add<SpanClock, SpanAye>(entity, {5}, {1})), ecs::EStatus::IsSingleton);

    EXPECT_FALSE(world.has_singleton<SpanClock>());
    EXPECT_TRUE(world.has<SpanAye>(entity));
    EXPECT_EQ(world.get<SpanAye>(entity)->value, 1);
    EXPECT_EQ((world.add<SpanAye, SpanMissing>(entity, {2}, {3})), ecs::EStatus::AlreadyExists);
    EXPECT_EQ(world.get<SpanAye>(entity)->value, 1);
}

TEST(ComponentSpan, StaleEntityRejectsTheSet)
{
    auto world = make_world();
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.destroy(entity), ecs::EStatus::Ok);

    EXPECT_EQ((world.add<SpanAye, SpanBee>(entity, {1}, {2})), ecs::EStatus::InvalidEntity);
    EXPECT_EQ((world.remove<SpanAye, SpanBee>(entity)), ecs::EStatus::InvalidEntity);
}

TEST(ComponentSpan, RelationSurvivesComponentSet)
{
    auto world = make_world();
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    ASSERT_EQ(world.add_relation<SpanLink>(source, target), ecs::EStatus::Ok);
    ASSERT_EQ((world.add<SpanAye, SpanBee>(source, {1}, {2})), ecs::EStatus::Ok);

    EXPECT_TRUE(world.has_relation<SpanLink>(source, target));

    ASSERT_EQ((world.remove<SpanAye, SpanBee>(source)), ecs::EStatus::Ok);

    EXPECT_TRUE(world.has_relation<SpanLink>(source, target));
    EXPECT_FALSE(world.has<SpanAye>(source));
}

TEST(ComponentSpan, OneFrameDuringStripRejectsOnlyTheOneFrameType)
{
    auto world = make_world();
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<SpanHit>(entity, {8}), ecs::EStatus::Ok);
    ecs::EStatus status = ecs::EStatus::Ok;
    ASSERT_EQ(world
                  .observer<ecs::OnRemoved<SpanHit>>(
                      [&](ecs::Entity ent, const SpanHit&)
                      {
                          status = world.add<SpanAye, SpanHit>(ent, {3}, {9});
                      })
                  .status(),
              ecs::EStatus::Ok);

    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);

    EXPECT_EQ(status, ecs::EStatus::Internal);
    EXPECT_TRUE(world.has<SpanAye>(entity));
    EXPECT_EQ(world.get<SpanAye>(entity)->value, 3);
    EXPECT_FALSE(world.has<SpanHit>(entity));
}

struct SpanAddSys
{
    static constexpr const char* ecs_name = "SpanAddSys";
    using Writes = ecs::Writes<SpanAye, SpanBee, SpanZed>;
    inline static ecs::Entity target{};
    inline static bool saw_aye = false;
    inline static ecs::EStatus add_status = ecs::EStatus::Internal;
    inline static ecs::EStatus dup_status = ecs::EStatus::Internal;

    void update(ecs::SystemContext& ctx)
    {
        saw_aye = ctx.world().has<SpanAye>(target);
        add_status = ctx.add<SpanZed, SpanAye>(target, {4}, {1});
        dup_status = ctx.add<SpanAye, SpanAye>(target, {9}, {9});
    }
};

struct SpanAddSingleSys
{
    static constexpr const char* ecs_name = "SpanAddSingleSys";
    using Writes = ecs::Writes<SpanAye, SpanZed>;
    inline static ecs::Entity target{};

    void update(ecs::SystemContext& ctx)
    {
        static_cast<void>(ctx.add<SpanZed>(target, {4}));
        static_cast<void>(ctx.add<SpanAye>(target, {1}));
    }
};

struct SpanDenySys
{
    static constexpr const char* ecs_name = "SpanDenySys";
    using Writes = ecs::Writes<SpanAye>;
    inline static ecs::Entity target{};
    inline static ecs::EStatus add_status = ecs::EStatus::Ok;

    void update(ecs::SystemContext& ctx)
    {
        add_status = ctx.add<SpanAye, SpanZed>(target, {1}, {4});
    }
};

TEST(ComponentSpan, DeferredAddIsInvisibleUntilPlaybackAndMatchesSingleOrder)
{
    SpanAddSys::saw_aye = true;
    SpanAddSys::add_status = ecs::EStatus::Internal;
    SpanAddSys::dup_status = ecs::EStatus::Internal;
    std::vector<char> batch_order;
    {
        ecs::World world;
        ASSERT_EQ(world.register_component<SpanAye>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_component<SpanZed>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_system<SpanAddSys>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.build(), ecs::EStatus::Ok);
        SpanAddSys::target = world.create();
        ASSERT_EQ(world
                      .observer<ecs::OnAdded<SpanAye>>(
                          [&](ecs::Entity, const SpanAye&)
                          {
                              batch_order.push_back('A');
                          })
                      .status(),
                  ecs::EStatus::Ok);
        ASSERT_EQ(world
                      .observer<ecs::OnAdded<SpanZed>>(
                          [&](ecs::Entity, const SpanZed&)
                          {
                              batch_order.push_back('Z');
                          })
                      .status(),
                  ecs::EStatus::Ok);

        ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);

        EXPECT_FALSE(SpanAddSys::saw_aye);
        EXPECT_EQ(SpanAddSys::add_status, ecs::EStatus::Ok);
        EXPECT_EQ(SpanAddSys::dup_status, ecs::EStatus::Ok);
        EXPECT_EQ(world.get<SpanAye>(SpanAddSys::target)->value, 1);
        EXPECT_EQ(world.get<SpanZed>(SpanAddSys::target)->value, 4);
    }

    std::vector<char> single_order;
    {
        ecs::World world;
        ASSERT_EQ(world.register_component<SpanAye>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_component<SpanZed>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_system<SpanAddSingleSys>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.build(), ecs::EStatus::Ok);
        SpanAddSingleSys::target = world.create();
        ASSERT_EQ(world
                      .observer<ecs::OnAdded<SpanAye>>(
                          [&](ecs::Entity, const SpanAye&)
                          {
                              single_order.push_back('A');
                          })
                      .status(),
                  ecs::EStatus::Ok);
        ASSERT_EQ(world
                      .observer<ecs::OnAdded<SpanZed>>(
                          [&](ecs::Entity, const SpanZed&)
                          {
                              single_order.push_back('Z');
                          })
                      .status(),
                  ecs::EStatus::Ok);

        ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    }

    EXPECT_EQ(batch_order, single_order);
    ASSERT_EQ(batch_order.size(), 2u);
    EXPECT_EQ(batch_order[0], 'A');
    EXPECT_EQ(batch_order[1], 'Z');
}

TEST(ComponentSpan, UndeclaredWriteRejectsTheWholeSet)
{
    SpanDenySys::add_status = ecs::EStatus::Ok;
    ecs::World world;
    ASSERT_EQ(world.register_component<SpanAye>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<SpanZed>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<SpanDenySys>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    SpanDenySys::target = world.create();

    EXPECT_EQ(world.update(0.016f), ecs::EStatus::AccessConflict);
    EXPECT_EQ(SpanDenySys::add_status, ecs::EStatus::AccessConflict);
    EXPECT_FALSE(world.has<SpanAye>(SpanDenySys::target));
    EXPECT_FALSE(world.has<SpanZed>(SpanDenySys::target));
    EXPECT_NE(std::string(world.last_error()).find("write SpanZed"), std::string::npos);
}

TEST(ComponentSpan, PackOrderStatusPrecedesALaterResolveFailure)
{
    auto world = make_world();
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<SpanAye>(entity, {9}), ecs::EStatus::Ok);

    EXPECT_EQ((world.add<SpanAye, SpanMissing>(entity, {1}, {3})), ecs::EStatus::AlreadyExists);
    EXPECT_EQ(world.get<SpanAye>(entity)->value, 9);
    EXPECT_EQ((world.add<SpanMissing, SpanAye>(entity, {3}, {1})), ecs::EStatus::InvalidComponent);

    EXPECT_EQ((world.remove<SpanZed, SpanMissing>(entity)), ecs::EStatus::NotFound);
    EXPECT_TRUE(world.has<SpanAye>(entity));
    EXPECT_EQ((world.remove<SpanMissing, SpanZed>(entity)), ecs::EStatus::InvalidComponent);
}

TEST(ComponentSpan, QueryEachPlaysObserversInComponentIdOrder)
{
    auto world = make_world();
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<SpanKeep>(entity, {5}), ecs::EStatus::Ok);
    std::vector<char> order;
    ASSERT_EQ(world
                  .observer<ecs::OnAdded<SpanZed>>(
                      [&](ecs::Entity, const SpanZed&)
                      {
                          order.push_back('Z');
                      })
                  .status(),
              ecs::EStatus::Ok);
    ASSERT_EQ(world
                  .observer<ecs::OnAdded<SpanAye>>(
                      [&](ecs::Entity, const SpanAye&)
                      {
                          order.push_back('A');
                      })
                  .status(),
              ecs::EStatus::Ok);

    world.query<SpanKeep>().each(
        [&](ecs::Entity ent, SpanKeep&)
        {
            EXPECT_EQ((world.add<SpanZed, SpanAye>(ent, {4}, {1})), ecs::EStatus::Ok);
        });

    ASSERT_EQ(order.size(), 2u);
    EXPECT_EQ(order[0], 'A');
    EXPECT_EQ(order[1], 'Z');
    EXPECT_EQ(world.get<SpanAye>(entity)->value, 1);
    EXPECT_EQ(world.get<SpanZed>(entity)->value, 4);
}

TEST(ComponentSpan, ObserverRecordsPackInComponentIdOrder)
{
    auto world = make_world();
    const ecs::Entity entity = world.create();
    std::vector<char> order;
    ASSERT_EQ(world
                  .observer<ecs::OnAdded<SpanAye>>(
                      [&](ecs::Entity ent, const SpanAye&)
                      {
                          order.push_back('A');
                          EXPECT_EQ((world.add<SpanZed, SpanCee>(ent, {4}, {3})), ecs::EStatus::Ok);
                      })
                  .status(),
              ecs::EStatus::Ok);
    ASSERT_EQ(world
                  .observer<ecs::OnAdded<SpanCee>>(
                      [&](ecs::Entity, const SpanCee&)
                      {
                          order.push_back('C');
                      })
                  .status(),
              ecs::EStatus::Ok);
    ASSERT_EQ(world
                  .observer<ecs::OnAdded<SpanZed>>(
                      [&](ecs::Entity, const SpanZed&)
                      {
                          order.push_back('Z');
                      })
                  .status(),
              ecs::EStatus::Ok);

    ASSERT_EQ(world.add<SpanAye>(entity, {1}), ecs::EStatus::Ok);

    ASSERT_EQ(order.size(), 3u);
    EXPECT_EQ(order[0], 'A');
    EXPECT_EQ(order[1], 'C');
    EXPECT_EQ(order[2], 'Z');
    EXPECT_EQ(world.get<SpanCee>(entity)->value, 3);
    EXPECT_EQ(world.get<SpanZed>(entity)->value, 4);
}

TEST(ComponentSpan, QueryEachDefersTheSetUntilTheIterationReturns)
{
    auto world = make_world();
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<SpanKeep>(entity, {5}), ecs::EStatus::Ok);
    bool saw_aye = true;

    world.query<SpanKeep>().each(
        [&](ecs::Entity ent, SpanKeep&)
        {
            EXPECT_EQ((world.add<SpanAye, SpanBee>(ent, {1}, {2})), ecs::EStatus::Ok);
            saw_aye = world.has<SpanAye>(ent);
        });

    EXPECT_FALSE(saw_aye);
    EXPECT_TRUE(world.has<SpanAye>(entity));
    EXPECT_TRUE(world.has<SpanBee>(entity));
    EXPECT_EQ(world.get<SpanKeep>(entity)->value, 5);
}

TEST(ComponentSpan, CommandRecordsOneAddAndOneRemove)
{
    auto world = make_world();
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<SpanKeep>(entity, {6}), ecs::EStatus::Ok);
    const auto aye = world.component_id<SpanAye>().value();
    const auto bee = world.component_id<SpanBee>().value();
    const auto cee = world.component_id<SpanCee>().value();
    const SpanAye aye_value{1};
    const SpanBee bee_value{2};
    const SpanCee cee_value{3};
    const ecs::ComponentTypeId add_ids[] = {aye, bee, cee};
    const void* add_bytes[] = {&aye_value, &bee_value, &cee_value};
    const std::uint32_t add_sizes[] = {static_cast<std::uint32_t>(sizeof(SpanAye)),
                                       static_cast<std::uint32_t>(sizeof(SpanBee)),
                                       static_cast<std::uint32_t>(sizeof(SpanCee))};

    ecs::detail::CommandBuffer buffer;
    buffer.add_span(entity, add_ids, add_bytes, add_sizes, 3);
    EXPECT_EQ(buffer.size(), 1u);

    ecs::World::CommandSink sink{world};
    ASSERT_EQ(buffer.playback(sink), ecs::EStatus::Ok);
    EXPECT_EQ(buffer.status_at(0), ecs::EStatus::Ok);
    EXPECT_EQ(world.get<SpanAye>(entity)->value, 1);
    EXPECT_EQ(world.get<SpanBee>(entity)->value, 2);
    EXPECT_EQ(world.get<SpanCee>(entity)->value, 3);
    EXPECT_EQ(world.get<SpanKeep>(entity)->value, 6);

    buffer.clear();
    const ecs::ComponentTypeId remove_ids[] = {bee, aye, cee};
    buffer.remove_span(entity, remove_ids, 3);
    EXPECT_EQ(buffer.size(), 1u);
    ASSERT_EQ(buffer.playback(sink), ecs::EStatus::Ok);
    EXPECT_FALSE(world.has<SpanAye>(entity));
    EXPECT_FALSE(world.has<SpanBee>(entity));
    EXPECT_FALSE(world.has<SpanCee>(entity));
    EXPECT_EQ(world.get<SpanKeep>(entity)->value, 6);
}

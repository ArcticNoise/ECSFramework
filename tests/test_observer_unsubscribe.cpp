#include <ecs/ecs.hpp>

#include <gtest/gtest.h>

#include <vector>

struct UnsubPos
{
    float x;
};
ECS_COMPONENT(UnsubPos);

struct UnsubVel
{
    float x;
};
ECS_COMPONENT(UnsubVel);

namespace
{
    ecs::World make_world()
    {
        ecs::World world;
        world.register_component<UnsubPos>();
        world.register_component<UnsubVel>();
        world.build();
        return world;
    }

    struct DropPos
    {
        static constexpr const char* ecs_name = "DropPos";
        using Writes = ecs::Writes<UnsubPos>;
        static ecs::ObserverId target;

        void update(ecs::SystemContext& ctx)
        {
            static_cast<void>(ctx.world().remove_observer(target));
            const ecs::Entity entity = ctx.create();
            static_cast<void>(ctx.add<UnsubPos>(entity, {1.f}));
        }
    };

    struct DropVel
    {
        static constexpr const char* ecs_name = "DropVel";
        using Writes = ecs::Writes<UnsubVel>;
        static ecs::ObserverId target;

        void update(ecs::SystemContext& ctx)
        {
            static_cast<void>(ctx.world().remove_observer(target));
            const ecs::Entity entity = ctx.create();
            static_cast<void>(ctx.add<UnsubVel>(entity, {2.f}));
        }
    };

    ecs::ObserverId DropPos::target{};
    ecs::ObserverId DropVel::target{};

    struct SpawnTwo
    {
        static constexpr const char* ecs_name = "SpawnTwo";
        using Writes = ecs::Writes<UnsubPos>;
        static ecs::Entity first;
        static ecs::Entity second;

        void update(ecs::SystemContext& ctx)
        {
            static_cast<void>(ctx.add<UnsubPos>(first, {1.f}));
            static_cast<void>(ctx.add<UnsubPos>(second, {2.f}));
        }
    };

    ecs::Entity SpawnTwo::first{};
    ecs::Entity SpawnTwo::second{};
} // namespace

TEST(ObserverUnsubscribe, NullAndUnknownAreNotFound)
{
    ecs::World world = make_world();
    EXPECT_EQ(world.remove_observer(ecs::kNullObserver), ecs::EStatus::NotFound);
    EXPECT_TRUE(ecs::kNullObserver.is_null());
    const ecs::ObserverId unknown{1, 1};
    EXPECT_EQ(world.remove_observer(unknown), ecs::EStatus::NotFound);
}

TEST(ObserverUnsubscribe, RemoveBeforeEventSkipsCallback)
{
    ecs::World world = make_world();
    int calls = 0;
    const ecs::Result<ecs::ObserverId> id = world.observer<ecs::OnAdded<UnsubPos>>(
        [&](ecs::Entity, const UnsubPos&)
        {
            ++calls;
        });
    ASSERT_TRUE(id.has_value());
    EXPECT_FALSE(id.value().is_null());
    EXPECT_EQ(world.remove_observer(id.value()), ecs::EStatus::Ok);
    EXPECT_EQ(world.remove_observer(id.value()), ecs::EStatus::NotFound);

    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<UnsubPos>(entity, {1.f}), ecs::EStatus::Ok);
    EXPECT_EQ(calls, 0);
}

TEST(ObserverUnsubscribe, ManyKeepRegistrationOrder)
{
    ecs::World world = make_world();
    std::vector<int> order;
    std::vector<ecs::ObserverId> ids;
    ids.reserve(5);

    for (int i = 0; i < 5; ++i)
    {
        const ecs::Result<ecs::ObserverId> id = world.observer<ecs::OnAdded<UnsubPos>>(
            [&, i](ecs::Entity, const UnsubPos&)
            {
                order.push_back(i);
            });
        ASSERT_TRUE(id.has_value());
        ids.push_back(id.value());
    }

    ASSERT_EQ(world.remove_observer(ids[2]), ecs::EStatus::Ok);
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<UnsubPos>(entity, {1.f}), ecs::EStatus::Ok);
    ASSERT_EQ(order.size(), 4u);
    EXPECT_EQ(order[0], 0);
    EXPECT_EQ(order[1], 1);
    EXPECT_EQ(order[2], 3);
    EXPECT_EQ(order[3], 4);
}

TEST(ObserverUnsubscribe, RecycledHandleIsStale)
{
    ecs::World world = make_world();
    const ecs::ObserverId first = world
                                      .observer<ecs::OnAdded<UnsubPos>>(
                                          [](ecs::Entity, const UnsubPos&)
                                          {
                                          })
                                      .value();
    ASSERT_EQ(world.remove_observer(first), ecs::EStatus::Ok);
    const ecs::ObserverId second = world
                                       .observer<ecs::OnAdded<UnsubPos>>(
                                           [](ecs::Entity, const UnsubPos&)
                                           {
                                           })
                                       .value();
    EXPECT_EQ(first.index, second.index);
    EXPECT_NE(first.generation, second.generation);
    EXPECT_EQ(world.remove_observer(first), ecs::EStatus::NotFound);
    EXPECT_EQ(world.remove_observer(second), ecs::EStatus::Ok);
}

TEST(ObserverUnsubscribe, DrainSkipsSelfAndLaterObservers)
{
    ecs::World world;
    world.register_component<UnsubPos>();
    world.register_system<SpawnTwo>();
    world.build();
    SpawnTwo::first = world.create();
    SpawnTwo::second = world.create();
    int calls_a = 0;
    int calls_b = 0;
    int calls_c = 0;
    ecs::ObserverId id_b{};
    world.observer<ecs::OnAdded<UnsubPos>>(
        [&](ecs::Entity, const UnsubPos&)
        {
            ++calls_a;

            if (calls_a == 1)
            {
                EXPECT_EQ(world.remove_observer(id_b), ecs::EStatus::Ok);
            }
        });
    id_b = world
               .observer<ecs::OnAdded<UnsubPos>>(
                   [&](ecs::Entity, const UnsubPos&)
                   {
                       ++calls_b;
                   })
               .value();
    world.observer<ecs::OnAdded<UnsubPos>>(
        [&](ecs::Entity, const UnsubPos&)
        {
            ++calls_c;
        });
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(calls_a, 2);
    EXPECT_EQ(calls_b, 0);
    EXPECT_EQ(calls_c, 2);
}

TEST(ObserverUnsubscribe, SelfRemoveRunsOncePerDrain)
{
    ecs::World world;
    world.register_component<UnsubPos>();
    world.register_system<SpawnTwo>();
    world.build();
    SpawnTwo::first = world.create();
    SpawnTwo::second = world.create();
    int calls = 0;
    ecs::ObserverId id{};
    id = world
             .observer<ecs::OnAdded<UnsubPos>>(
                 [&](ecs::Entity, const UnsubPos&)
                 {
                     ++calls;
                     EXPECT_EQ(world.remove_observer(id), ecs::EStatus::Ok);
                 })
             .value();
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(world.remove_observer(id), ecs::EStatus::NotFound);
}

TEST(ObserverUnsubscribe, RemovingEarlierObserverDoesNotUndoItsCall)
{
    ecs::World world;
    world.register_component<UnsubPos>();
    world.register_system<SpawnTwo>();
    world.build();
    SpawnTwo::first = world.create();
    SpawnTwo::second = world.create();
    int calls_a = 0;
    int calls_c = 0;
    ecs::ObserverId id_a{};
    id_a = world
               .observer<ecs::OnAdded<UnsubPos>>(
                   [&](ecs::Entity, const UnsubPos&)
                   {
                       ++calls_a;
                   })
               .value();
    world.observer<ecs::OnAdded<UnsubPos>>(
        [&](ecs::Entity, const UnsubPos&)
        {
            ++calls_c;
            static_cast<void>(world.remove_observer(id_a));
        });
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(calls_a, 1);
    EXPECT_EQ(calls_c, 2);
}

TEST(ObserverUnsubscribe, RegisteredDuringDrainSkipsCurrentEntity)
{
    ecs::World world;
    world.register_component<UnsubPos>();
    world.register_system<SpawnTwo>();
    world.build();
    SpawnTwo::first = world.create();
    SpawnTwo::second = world.create();
    int late = 0;
    world.observer<ecs::OnAdded<UnsubPos>>(
        [&](ecs::Entity, const UnsubPos&)
        {
            if (late == 0)
            {
                world.observer<ecs::OnAdded<UnsubPos>>(
                    [&](ecs::Entity, const UnsubPos&)
                    {
                        ++late;
                    });
            }
        });
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(late, 1);
}

TEST(ObserverUnsubscribe, RemoveDuringEachPreventsModifiedCallback)
{
    ecs::World world = make_world();
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<UnsubPos>(entity, {1.f}), ecs::EStatus::Ok);
    int calls = 0;
    const ecs::ObserverId id = world
                                   .observer<ecs::OnModified<UnsubPos>>(
                                       [&](ecs::Entity, const UnsubPos&)
                                       {
                                           ++calls;
                                       })
                                   .value();
    world.query<UnsubPos>().each(
        [&](ecs::Entity, UnsubPos& position)
        {
            position.x = 4.f;
            EXPECT_EQ(world.remove_observer(id), ecs::EStatus::Ok);
        });
    EXPECT_EQ(calls, 0);
    EXPECT_EQ(world.get<UnsubPos>(entity)->x, 4.f);
}

TEST(ObserverUnsubscribe, SystemRemovalIsAppliedBeforeObservers)
{
    auto run = [](std::uint32_t threads)
    {
        ecs::WorldConfig config{};
        config.thread_count = threads;
        ecs::World world{config};
        world.register_component<UnsubPos>();
        world.register_component<UnsubVel>();
        world.register_system<DropPos>();
        world.register_system<DropVel>();
        world.build();
        std::vector<char> seen;
        DropPos::target = world
                              .observer<ecs::OnAdded<UnsubPos>>(
                                  [&](ecs::Entity, const UnsubPos&)
                                  {
                                      seen.push_back('p');
                                  })
                              .value();
        DropVel::target = world
                              .observer<ecs::OnAdded<UnsubVel>>(
                                  [&](ecs::Entity, const UnsubVel&)
                                  {
                                      seen.push_back('v');
                                  })
                              .value();
        world.observer<ecs::OnAdded<UnsubPos>>(
            [&](ecs::Entity, const UnsubPos&)
            {
                seen.push_back('P');
            });
        world.observer<ecs::OnAdded<UnsubVel>>(
            [&](ecs::Entity, const UnsubVel&)
            {
                seen.push_back('V');
            });
        EXPECT_EQ(world.update(0.016f), ecs::EStatus::Ok);
        return seen;
    };

    const std::vector<char> one = run(1);
    const std::vector<char> many = run(8);
    EXPECT_EQ(one, many);
    ASSERT_EQ(one.size(), 2u);
    EXPECT_EQ(one[0], 'P');
    EXPECT_EQ(one[1], 'V');
}

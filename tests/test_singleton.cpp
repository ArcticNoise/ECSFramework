#include <ecs/Exclude.hpp>
#include <ecs/SystemContext.hpp>
#include <ecs/World.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

struct Time
{
    float dt;
};
ECS_COMPONENT_SINGLETON(Time);

struct Position
{
    float x, y, z;
};
ECS_COMPONENT(Position);
struct Velocity
{
    float x, y, z;
};
ECS_COMPONENT(Velocity);

struct UnregisteredSingleton
{
    int v;
};
ECS_COMPONENT_SINGLETON(UnregisteredSingleton);

static ecs::World make()
{
    ecs::World w;
    w.register_component<Position>();
    w.register_component<Velocity>();
    w.build();
    return w;
}

TEST(Singleton, SetGetRemove)
{
    ecs::World w;
    w.register_component<Time>();
    w.build();
    EXPECT_FALSE(w.has_singleton<Time>());
    ASSERT_EQ(w.set_singleton<Time>({0.16f}), ecs::EStatus::Ok);
    ASSERT_NE(w.singleton<Time>(), nullptr);
    EXPECT_FLOAT_EQ(w.singleton<Time>()->dt, 0.16f);
    w.singleton_mut<Time>()->dt = 0.5f;
    EXPECT_FLOAT_EQ(w.singleton<Time>()->dt, 0.5f);
    ASSERT_EQ(w.remove_singleton<Time>(), ecs::EStatus::Ok);
    EXPECT_FALSE(w.has_singleton<Time>());
    EXPECT_EQ(w.remove_singleton<Time>(), ecs::EStatus::NotFound);
}

TEST(Singleton, CannotAddToEntity)
{
    ecs::World w;
    w.register_component<Time>();
    w.build();
    auto e = w.create();
    EXPECT_EQ(w.add<Time>(e, {}), ecs::EStatus::IsSingleton);
}

TEST(Singleton, RegularComponentNotSingletonApi)
{
    auto w = make();
    EXPECT_EQ(w.set_singleton<Position>({1, 2, 3}), ecs::EStatus::NotSingleton);
}

struct QueryNotRegistered
{
    int v;
};

TEST(Singleton, QueryReportsIsSingleton)
{
    ecs::World w;
    ASSERT_EQ(w.register_component<Time>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_component<Position>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);
    ASSERT_EQ(w.set_singleton<Time>({1.f}), ecs::EStatus::Ok);
    const auto e = w.create();
    ASSERT_EQ(w.add<Position>(e, {1.f, 0.f, 0.f}), ecs::EStatus::Ok);

    EXPECT_EQ(w.query<Time>().count(), 0u);
    EXPECT_EQ(w.last_status(), ecs::EStatus::IsSingleton);
    ASSERT_NE(w.last_error(), nullptr);
    EXPECT_STREQ(w.last_error(), "IsSingleton");

    int n = 0;
    w.query<Time>().each(
        [&](ecs::Entity, Time&)
        {
            ++n;
        });
    EXPECT_EQ(n, 0);
    EXPECT_EQ(w.last_status(), ecs::EStatus::IsSingleton);

    EXPECT_EQ(w.query<const Time>().count(), 0u);
    EXPECT_EQ(w.last_status(), ecs::EStatus::IsSingleton);

    EXPECT_EQ((w.query<Position, ecs::Exclude<Time>>().count()), 0u);
    EXPECT_EQ(w.last_status(), ecs::EStatus::IsSingleton);

    EXPECT_EQ(w.query<Position>().count(), 1u);
    EXPECT_EQ(w.last_status(), ecs::EStatus::Ok);

    EXPECT_EQ(w.query<QueryNotRegistered>().count(), 0u);
    EXPECT_EQ(w.last_status(), ecs::EStatus::Ok);
}

TEST(Singleton, UnregisteredIsInvalidComponent)
{
    auto w = make();
    EXPECT_EQ(w.set_singleton<UnregisteredSingleton>({1}), ecs::EStatus::InvalidComponent);
    EXPECT_EQ(w.remove_singleton<UnregisteredSingleton>(), ecs::EStatus::InvalidComponent);
    EXPECT_FALSE(w.has_singleton<UnregisteredSingleton>());
    EXPECT_EQ(w.singleton<UnregisteredSingleton>(), nullptr);
    EXPECT_EQ(w.singleton_mut<UnregisteredSingleton>(), nullptr);
}

TEST(Singleton, BeforeBuildIsInvalidComponent)
{
    ecs::World w;
    w.register_component<Time>();
    EXPECT_EQ(w.set_singleton<Time>({0.16f}), ecs::EStatus::InvalidComponent);
    EXPECT_EQ(w.remove_singleton<Time>(), ecs::EStatus::InvalidComponent);
    EXPECT_FALSE(w.has_singleton<Time>());
    EXPECT_EQ(w.singleton<Time>(), nullptr);
    EXPECT_EQ(w.singleton_mut<Time>(), nullptr);
}

struct AfterBuildSys
{
    static constexpr const char* ecs_name = "AfterBuildSys";
    void update(ecs::SystemContext& ctx)
    {
        (void)ctx;
    }
};

TEST(Singleton, SecondBuildKeepsValue)
{
    ecs::World w;
    ASSERT_EQ(w.register_component<Time>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);
    ASSERT_EQ(w.set_singleton<Time>({0.5f}), ecs::EStatus::Ok);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);
    ASSERT_NE(w.singleton<Time>(), nullptr);
    EXPECT_FLOAT_EQ(w.singleton<Time>()->dt, 0.5f);
}

TEST(Singleton, RegisterSystemAfterBuildKeepsValue)
{
    ecs::World w;
    ASSERT_EQ(w.register_component<Time>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);
    ASSERT_EQ(w.set_singleton<Time>({0.25f}), ecs::EStatus::Ok);
    EXPECT_EQ(w.register_system<AfterBuildSys>(), ecs::EStatus::WorldNotBuilt);
    ASSERT_EQ(w.update(0.016f), ecs::EStatus::Ok);
    ASSERT_NE(w.singleton<Time>(), nullptr);
    EXPECT_FLOAT_EQ(w.singleton<Time>()->dt, 0.25f);
}

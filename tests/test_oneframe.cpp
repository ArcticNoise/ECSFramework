#include <ecs/World.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

struct Hit
{
    int dmg;
};
ECS_COMPONENT_ONEFRAME(Hit);
struct FrameEvt
{
    int n;
};
ECS_COMPONENT_ONEFRAME_SINGLETON(FrameEvt);

struct Position
{
    float x, y, z;
};
ECS_COMPONENT(Position);

static ecs::World make()
{
    ecs::World w;
    w.register_component<Position>();
    w.build();
    return w;
}

TEST(OneFrame, RemovedAtEndOfUpdate)
{
    ecs::World w;
    w.register_component<Hit>();
    w.build();
    auto e = w.create();
    ASSERT_EQ(w.add<Hit>(e, {5}), ecs::EStatus::Ok);
    EXPECT_TRUE(w.has<Hit>(e));
    ASSERT_EQ(w.update(0.016f), ecs::EStatus::Ok);
    EXPECT_FALSE(w.has<Hit>(e));
}

TEST(OneFrame, SingletonRemovedAtEndOfUpdate)
{
    ecs::World w;
    w.register_component<FrameEvt>();
    w.build();
    w.set_singleton<FrameEvt>({1});
    w.update(0.016f);
    EXPECT_FALSE(w.has_singleton<FrameEvt>());
}

TEST(OneFrame, RegularComponentSurvives)
{
    auto w = make();
    auto e = w.create();
    w.add<Position>(e, {1, 2, 3});
    w.update(0.016f);
    EXPECT_TRUE(w.has<Position>(e));
}

TEST(OneFrame, ZeroEntitiesNoCrash)
{
    ecs::World w;
    w.register_component<Hit>();
    w.build();
    EXPECT_EQ(w.update(0.016f), ecs::EStatus::Ok);
}

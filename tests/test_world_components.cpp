#include <ecs/world.hpp>

#include <gtest/gtest.h>

struct Position {
    float x, y, z;
};
ECS_COMPONENT(Position);
struct Velocity {
    float x, y, z;
};
ECS_COMPONENT(Velocity);

static ecs::World make() {
    ecs::World w;
    w.register_component<Position>();
    w.register_component<Velocity>();
    w.build();
    return w;
}

TEST(WorldComponents, AddHasGetRemove) {
    auto w = make();
    auto e = w.create();
    EXPECT_FALSE(w.has<Position>(e));
    ASSERT_EQ(w.add<Position>(e, {1, 2, 3}), ecs::Status::Ok);
    EXPECT_TRUE(w.has<Position>(e));
    ASSERT_NE(w.get<Position>(e), nullptr);
    EXPECT_EQ(w.get<Position>(e)->x, 1);
    ASSERT_EQ(w.add<Position>(e, {0, 0, 0}), ecs::Status::AlreadyExists);
    ASSERT_EQ(w.set<Position>(e, {9, 0, 0}), ecs::Status::Ok);
    EXPECT_EQ(w.get<Position>(e)->x, 9);
    *w.get_mut<Position>(e) = {4, 5, 6};
    EXPECT_EQ(w.get<Position>(e)->x, 4);
    ASSERT_EQ(w.remove<Position>(e), ecs::Status::Ok);
    EXPECT_FALSE(w.has<Position>(e));
    EXPECT_EQ(w.remove<Position>(e), ecs::Status::NotFound);
}

TEST(WorldComponents, TwoComponentsMoveArchetype) {
    auto w = make();
    auto e = w.create();
    ASSERT_EQ(w.add<Position>(e, {1, 0, 0}), ecs::Status::Ok);
    ASSERT_EQ(w.add<Velocity>(e, {0, 1, 0}), ecs::Status::Ok);
    EXPECT_TRUE(w.has<Position>(e));
    EXPECT_TRUE(w.has<Velocity>(e));
    EXPECT_EQ(w.get<Velocity>(e)->y, 1);
    ASSERT_EQ(w.remove<Position>(e), ecs::Status::Ok);
    EXPECT_FALSE(w.has<Position>(e));
    EXPECT_TRUE(w.has<Velocity>(e));
}

TEST(WorldComponents, ZeroComponentEntityAlive) {
    auto w = make();
    auto e = w.create();
    EXPECT_TRUE(w.alive(e));
    EXPECT_FALSE(w.has<Position>(e));
}

TEST(WorldComponents, InvalidEntity) {
    auto w = make();
    auto e = w.create();
    w.destroy(e);
    EXPECT_EQ(w.add<Position>(e, {}), ecs::Status::InvalidEntity);
    EXPECT_EQ(w.get<Position>(e), nullptr);
}

TEST(WorldComponents, DestroyRemovesComponents) {
    auto w = make();
    auto e = w.create();
    w.add<Position>(e, {1, 2, 3});
    w.destroy(e);
    auto e2 = w.create();
    EXPECT_EQ(e2.index, e.index);
    EXPECT_FALSE(w.has<Position>(e2));
}

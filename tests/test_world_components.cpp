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
struct WorldSingleton {
    int v;
};
ECS_COMPONENT_SINGLETON(WorldSingleton);
struct UnregisteredTag {
    int v;
};
ECS_COMPONENT(UnregisteredTag);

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
    ASSERT_NE(w.get<Position>(e), nullptr);
    EXPECT_EQ(w.get<Position>(e)->x, 1);
    EXPECT_EQ(w.get<Position>(e)->y, 0);
    EXPECT_EQ(w.get<Position>(e)->z, 0);
    ASSERT_NE(w.get<Velocity>(e), nullptr);
    EXPECT_EQ(w.get<Velocity>(e)->x, 0);
    EXPECT_EQ(w.get<Velocity>(e)->y, 1);
    EXPECT_EQ(w.get<Velocity>(e)->z, 0);
    ASSERT_EQ(w.remove<Position>(e), ecs::Status::Ok);
    EXPECT_FALSE(w.has<Position>(e));
    EXPECT_EQ(w.get<Position>(e), nullptr);
    EXPECT_TRUE(w.has<Velocity>(e));
    ASSERT_NE(w.get<Velocity>(e), nullptr);
    EXPECT_EQ(w.get<Velocity>(e)->x, 0);
    EXPECT_EQ(w.get<Velocity>(e)->y, 1);
    EXPECT_EQ(w.get<Velocity>(e)->z, 0);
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

TEST(WorldComponents, SingletonOnEntityIsRejected) {
    ecs::World w;
    ASSERT_EQ(w.register_component<Position>(), ecs::Status::Ok);
    ASSERT_EQ(w.register_component<WorldSingleton>(), ecs::Status::Ok);
    ASSERT_EQ(w.build(), ecs::Status::Ok);
    auto e = w.create();
    EXPECT_EQ(w.add<WorldSingleton>(e, {}), ecs::Status::IsSingleton);
    EXPECT_EQ(w.set<WorldSingleton>(e, {1}), ecs::Status::IsSingleton);
    EXPECT_EQ(w.remove<WorldSingleton>(e), ecs::Status::IsSingleton);
    EXPECT_FALSE(w.has<WorldSingleton>(e));
    EXPECT_EQ(w.get<WorldSingleton>(e), nullptr);
    EXPECT_EQ(w.get_mut<WorldSingleton>(e), nullptr);
}

TEST(WorldComponents, UnregisteredTypeIsInvalidComponent) {
    auto w = make();
    auto e = w.create();
    EXPECT_EQ(w.add<UnregisteredTag>(e, {}), ecs::Status::InvalidComponent);
    EXPECT_EQ(w.set<UnregisteredTag>(e, {1}), ecs::Status::InvalidComponent);
    EXPECT_EQ(w.remove<UnregisteredTag>(e), ecs::Status::InvalidComponent);
}

TEST(WorldComponents, AddBeforeBuildIsInvalidComponent) {
    ecs::World w;
    ASSERT_EQ(w.register_component<Position>(), ecs::Status::Ok);
    auto e = w.create();
    EXPECT_EQ(w.add<Position>(e, {}), ecs::Status::InvalidComponent);
    EXPECT_EQ(w.set<Position>(e, {1, 2, 3}), ecs::Status::InvalidComponent);
    EXPECT_EQ(w.remove<Position>(e), ecs::Status::InvalidComponent);
}

TEST(WorldComponents, OverflowChunkGetSetGetMut) {
    ecs::WorldConfig cfg{};
    cfg.max_entities = 8;
    cfg.chunk_bytes = 32;
    ecs::World w{cfg};
    ASSERT_EQ(w.register_component<Position>(), ecs::Status::Ok);
    ASSERT_EQ(w.build(), ecs::Status::Ok);

    auto a = w.create();
    auto b = w.create();
    ASSERT_EQ(w.add<Position>(a, {1, 2, 3}), ecs::Status::Ok);
    ASSERT_EQ(w.add<Position>(b, {4, 5, 6}), ecs::Status::Ok);
    ASSERT_NE(w.get<Position>(a), nullptr);
    ASSERT_NE(w.get<Position>(b), nullptr);
    EXPECT_EQ(w.get<Position>(a)->x, 1);
    EXPECT_EQ(w.get<Position>(b)->x, 4);
    EXPECT_EQ(w.get<Position>(b)->y, 5);
    EXPECT_EQ(w.get<Position>(b)->z, 6);

    ASSERT_EQ(w.set<Position>(b, {7, 8, 9}), ecs::Status::Ok);
    EXPECT_EQ(w.get<Position>(a)->x, 1);
    EXPECT_EQ(w.get<Position>(b)->x, 7);
    EXPECT_EQ(w.get<Position>(b)->y, 8);
    EXPECT_EQ(w.get<Position>(b)->z, 9);

    *w.get_mut<Position>(b) = {10, 11, 12};
    EXPECT_EQ(w.get<Position>(a)->x, 1);
    EXPECT_EQ(w.get<Position>(b)->x, 10);
    EXPECT_EQ(w.get<Position>(b)->y, 11);
    EXPECT_EQ(w.get<Position>(b)->z, 12);
}

TEST(WorldComponents, SwapRemoveKeepsSiblingData) {
    auto w = make();
    auto a = w.create();
    auto b = w.create();
    auto c = w.create();
    ASSERT_EQ(w.add<Position>(a, {1, 0, 0}), ecs::Status::Ok);
    ASSERT_EQ(w.add<Position>(b, {2, 0, 0}), ecs::Status::Ok);
    ASSERT_EQ(w.add<Position>(c, {3, 0, 0}), ecs::Status::Ok);

    ASSERT_EQ(w.remove<Position>(b), ecs::Status::Ok);
    EXPECT_FALSE(w.has<Position>(b));
    ASSERT_NE(w.get<Position>(a), nullptr);
    ASSERT_NE(w.get<Position>(c), nullptr);
    EXPECT_EQ(w.get<Position>(a)->x, 1);
    EXPECT_EQ(w.get<Position>(c)->x, 3);

    ASSERT_EQ(w.destroy(a), ecs::Status::Ok);
    ASSERT_NE(w.get<Position>(c), nullptr);
    EXPECT_EQ(w.get<Position>(c)->x, 3);
    EXPECT_EQ(w.get<Position>(c)->y, 0);
    EXPECT_EQ(w.get<Position>(c)->z, 0);
}

#include <ecs/ecs.hpp>

#include <gtest/gtest.h>

struct PublicPos {
    float x;
    float y;
};
ECS_COMPONENT(PublicPos);

struct PublicMoveSys {
    ECS_SYSTEM(PublicMoveSys, ecs::Phase::Update);
    using Writes = ecs::Writes<PublicPos>;
    void update(ecs::SystemContext& ctx) {
        ctx.each([&](ecs::Entity, PublicPos& p) { p.x += 1.0f; });
    }
};

TEST(PublicHeaders, UmbrellaOnlyCreatesAndUpdatesWorld) {
    ecs::World world;
    ASSERT_EQ(world.register_component<PublicPos>(), ecs::Status::Ok);
    ASSERT_EQ(world.register_system<PublicMoveSys>(), ecs::Status::Ok);
    ASSERT_EQ(world.build(), ecs::Status::Ok);

    const ecs::Entity e = world.create();
    ASSERT_EQ(world.add<PublicPos>(e, {0.0f, 0.0f}), ecs::Status::Ok);
    ASSERT_EQ(world.update(0.016f), ecs::Status::Ok);

    ASSERT_NE(world.get<PublicPos>(e), nullptr);
    EXPECT_EQ(world.get<PublicPos>(e)->x, 1.0f);
    EXPECT_STREQ(ecs::kLibraryName, "ECSFramework");
}

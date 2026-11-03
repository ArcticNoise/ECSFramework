#include <ecs/World.hpp>
#include <ecs/WorldConfig.hpp>

#include <gtest/gtest.h>

TEST(EntityPool, EmptyWorldHasNoLiving)
{
    ecs::World w;
    EXPECT_EQ(w.living_count(), 0u);
    EXPECT_FALSE(w.alive(ecs::kNullEntity));
}

TEST(EntityPool, CreateDestroyRecycleGeneration)
{
    ecs::WorldConfig cfg{};
    cfg.max_entities = 8;
    ecs::World w{cfg};
    auto a = w.create();
    auto b = w.create();
    EXPECT_EQ(a.index, 1u);
    EXPECT_EQ(b.index, 2u);
    EXPECT_TRUE(w.alive(a));
    EXPECT_EQ(w.destroy(a), ecs::EStatus::Ok);
    EXPECT_FALSE(w.alive(a));
    EXPECT_EQ(w.destroy(a), ecs::EStatus::InvalidEntity);
    auto c = w.create();
    EXPECT_EQ(c.index, a.index);
    EXPECT_EQ(c.generation, a.generation + 1);
    EXPECT_FALSE(w.alive(a));
    EXPECT_TRUE(w.alive(c));
}

TEST(EntityPool, CapacityZeroAndOne)
{
    ecs::WorldConfig z{};
    z.max_entities = 0;
    ecs::World wz{z};
    EXPECT_EQ(wz.config().max_entities, 0u);
    EXPECT_TRUE(wz.create().is_null());

    ecs::WorldConfig one{};
    one.max_entities = 1;
    ecs::World w1{one};
    EXPECT_EQ(w1.config().max_entities, 1u);
    EXPECT_TRUE(w1.create().is_null()); // only index 0 reserved
}

TEST(EntityPool, CapacityFull)
{
    ecs::WorldConfig cfg{};
    cfg.max_entities = 4; // indices 0..3, live max 3
    ecs::World w{cfg};
    EXPECT_FALSE(w.create().is_null());
    EXPECT_FALSE(w.create().is_null());
    EXPECT_FALSE(w.create().is_null());
    EXPECT_TRUE(w.create().is_null());
}

TEST(EntityPool, DestroyNullIsInvalid)
{
    ecs::World w;
    EXPECT_EQ(w.destroy(ecs::kNullEntity), ecs::EStatus::InvalidEntity);
}

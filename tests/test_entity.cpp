#include <ecs/EPhase.hpp>
#include <ecs/EStatus.hpp>
#include <ecs/Entity.hpp>
#include <ecs/Result.hpp>
#include <ecs/WorldConfig.hpp>

#include <gtest/gtest.h>

TEST(Entity, NullIsIndexZero)
{
    EXPECT_TRUE(ecs::kNullEntity.is_null());
    EXPECT_EQ(ecs::kNullEntity.index, 0u);
}

TEST(Entity, EqualityAndOrder)
{
    ecs::Entity a{1, 0};
    ecs::Entity b{1, 0};
    ecs::Entity c{2, 0};
    ecs::Entity d{1, 1};
    EXPECT_EQ(a, b);
    EXPECT_TRUE(a < c);
    EXPECT_TRUE(a < d);
}

TEST(EStatus, OkIsZero)
{
    EXPECT_EQ(static_cast<std::uint8_t>(ecs::EStatus::Ok), 0);
}

TEST(Result, OkHoldsValue)
{
    ecs::Result<int> r = ecs::Result<int>::ok(7);
    EXPECT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), 7);
}

TEST(Result, ErrHoldsStatus)
{
    ecs::Result<int> r = ecs::Result<int>::err(ecs::EStatus::InvalidEntity, "stale");
    EXPECT_FALSE(r.has_value());
    EXPECT_EQ(r.status(), ecs::EStatus::InvalidEntity);
    EXPECT_STREQ(r.message(), "stale");
}

TEST(EPhase, OrderEarlyUpdateLate)
{
    EXPECT_LT(static_cast<std::uint8_t>(ecs::EPhase::Early),
              static_cast<std::uint8_t>(ecs::EPhase::Update));
    EXPECT_LT(static_cast<std::uint8_t>(ecs::EPhase::Update),
              static_cast<std::uint8_t>(ecs::EPhase::Late));
}

TEST(WorldConfig, DefaultsMatchSpec)
{
    ecs::WorldConfig c{};
    EXPECT_EQ(c.max_entities, 1048576u);
    EXPECT_EQ(c.chunk_bytes, 16384u);
    EXPECT_EQ(c.thread_count, 0u);
    EXPECT_FALSE(c.strict_unspecified_conflicts);
}

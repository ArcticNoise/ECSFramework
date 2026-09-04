#include <ecs/config.hpp>
#include <ecs/entity.hpp>
#include <ecs/status.hpp>

#include <gtest/gtest.h>

TEST(Entity, NullIsIndexZero) {
    EXPECT_TRUE(ecs::kNullEntity.is_null());
    EXPECT_EQ(ecs::kNullEntity.index, 0u);
}

TEST(Entity, EqualityAndOrder) {
    ecs::Entity a{1, 0};
    ecs::Entity b{1, 0};
    ecs::Entity c{2, 0};
    ecs::Entity d{1, 1};
    EXPECT_EQ(a, b);
    EXPECT_TRUE(a < c);
    EXPECT_TRUE(a < d);
}

TEST(Status, OkIsZero) {
    EXPECT_EQ(static_cast<std::uint8_t>(ecs::Status::Ok), 0);
}

TEST(Result, OkHoldsValue) {
    ecs::Result<int> r = ecs::Result<int>::ok(7);
    EXPECT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), 7);
}

TEST(Result, ErrHoldsStatus) {
    ecs::Result<int> r = ecs::Result<int>::err(ecs::Status::InvalidEntity, "stale");
    EXPECT_FALSE(r.has_value());
    EXPECT_EQ(r.status(), ecs::Status::InvalidEntity);
    EXPECT_STREQ(r.message(), "stale");
}

TEST(Phase, OrderEarlyUpdateLate) {
    EXPECT_LT(static_cast<std::uint8_t>(ecs::Phase::Early),
              static_cast<std::uint8_t>(ecs::Phase::Update));
    EXPECT_LT(static_cast<std::uint8_t>(ecs::Phase::Update),
              static_cast<std::uint8_t>(ecs::Phase::Late));
}

TEST(WorldConfig, DefaultsMatchSpec) {
    ecs::WorldConfig c{};
    EXPECT_EQ(c.max_entities, 1048576u);
    EXPECT_EQ(c.chunk_bytes, 16384u);
    EXPECT_EQ(c.thread_count, 0u);
    EXPECT_FALSE(c.strict_unspecified_conflicts);
}

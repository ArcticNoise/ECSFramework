#include <ecs/component.hpp>
#include <ecs/world.hpp>

#include <gtest/gtest.h>

struct Position {
    float x, y, z;
};
ECS_COMPONENT(Position);
struct Health {
    int v;
};
ECS_COMPONENT(Health);
struct Zebra {
    int v;
};
ECS_COMPONENT(Zebra);

// Explicit specialization cannot appear in function scope.
struct Ev {
    int x;
};
ECS_COMPONENT_ONEFRAME(Ev);
struct Sc {
    int x;
};
ECS_COMPONENT_SINGLETON(Sc);
struct FrameEvt {
    int x;
};
ECS_COMPONENT_ONEFRAME_SINGLETON(FrameEvt);

struct AliasA {
    int v;
};
struct AliasB {
    int v;
};

template <>
struct ecs::ComponentTraits<AliasA> {
    static constexpr const char* name() { return "Alias"; }
    static constexpr ecs::ComponentFlags flags() { return ecs::ComponentFlags::None; }
};

template <>
struct ecs::ComponentTraits<AliasB> {
    static constexpr const char* name() { return "Alias"; }
    static constexpr ecs::ComponentFlags flags() { return ecs::ComponentFlags::None; }
};

TEST(ComponentRegistry, BuildAssignsIdsBySortedName) {
    ecs::World w;
    ASSERT_EQ(w.register_component<Zebra>(), ecs::Status::Ok);
    ASSERT_EQ(w.register_component<Health>(), ecs::Status::Ok);
    ASSERT_EQ(w.register_component<Position>(), ecs::Status::Ok);
    ASSERT_EQ(w.build(), ecs::Status::Ok);
    EXPECT_EQ(w.component_id<Health>().value(), 0); // Health < Position < Zebra
    EXPECT_EQ(w.component_id<Position>().value(), 1);
    EXPECT_EQ(w.component_id<Zebra>().value(), 2);
}

TEST(ComponentRegistry, ZeroComponentsBuildOk) {
    ecs::World w;
    EXPECT_EQ(w.build(), ecs::Status::Ok);
}

TEST(ComponentRegistry, DuplicateRejected) {
    ecs::World w;
    ASSERT_EQ(w.register_component<Health>(), ecs::Status::Ok);
    EXPECT_EQ(w.register_component<Health>(), ecs::Status::DuplicateRegistration);
}

TEST(ComponentRegistry, UnregisteredTraitsRejected) {
    struct Ghost {
        int x;
    }; // no ECS_COMPONENT
    ecs::World w;
    EXPECT_EQ(w.register_component<Ghost>(), ecs::Status::InvalidComponent);
}

TEST(ComponentRegistry, OneFrameAndSingletonFlags) {
    ecs::World w;
    ASSERT_EQ(w.register_component<Ev>(), ecs::Status::Ok);
    ASSERT_EQ(w.register_component<Sc>(), ecs::Status::Ok);
    ASSERT_EQ(w.build(), ecs::Status::Ok);
    EXPECT_TRUE(ecs::has_flag(ecs::ComponentTraits<Ev>::flags(), ecs::ComponentFlags::OneFrame));
    EXPECT_TRUE(ecs::has_flag(ecs::ComponentTraits<Sc>::flags(), ecs::ComponentFlags::Singleton));
}

TEST(ComponentRegistry, ComponentIdBeforeBuildIsNotFound) {
    ecs::World w;
    ASSERT_EQ(w.register_component<Health>(), ecs::Status::Ok);
    EXPECT_EQ(w.component_id<Health>().status(), ecs::Status::NotFound);
    ASSERT_EQ(w.build(), ecs::Status::Ok);
    EXPECT_TRUE(w.component_id<Health>().has_value());
    EXPECT_EQ(w.component_id<Health>().value(), 0);
}

TEST(ComponentRegistry, DuplicateNameRejected) {
    ecs::World w;
    ASSERT_EQ(w.register_component<AliasA>(), ecs::Status::Ok);
    EXPECT_EQ(w.register_component<AliasB>(), ecs::Status::DuplicateRegistration);
}

TEST(ComponentRegistry, RebuildStableIds) {
    ecs::World w;
    ASSERT_EQ(w.register_component<Zebra>(), ecs::Status::Ok);
    ASSERT_EQ(w.register_component<Health>(), ecs::Status::Ok);
    ASSERT_EQ(w.build(), ecs::Status::Ok);
    const auto health = w.component_id<Health>().value();
    const auto zebra = w.component_id<Zebra>().value();
    ASSERT_EQ(w.build(), ecs::Status::Ok);
    EXPECT_EQ(w.component_id<Health>().value(), health);
    EXPECT_EQ(w.component_id<Zebra>().value(), zebra);
}

TEST(ComponentRegistry, RegisterAfterBuildRejectedKeepsIds) {
    ecs::World w;
    ASSERT_EQ(w.register_component<Position>(), ecs::Status::Ok);
    ASSERT_EQ(w.build(), ecs::Status::Ok);
    const auto e = w.create();
    ASSERT_EQ(w.add<Position>(e, {1.f, 2.f, 3.f}), ecs::Status::Ok);
    EXPECT_EQ(w.register_component<Health>(), ecs::Status::WorldNotBuilt);
    ASSERT_EQ(w.update(0.016f), ecs::Status::Ok);
    ASSERT_NE(w.get<Position>(e), nullptr);
    EXPECT_EQ(w.get<Position>(e)->x, 1.f);
    EXPECT_EQ(w.get<Position>(e)->y, 2.f);
    EXPECT_EQ(w.get<Position>(e)->z, 3.f);
    EXPECT_EQ(w.component_id<Health>().status(), ecs::Status::NotFound);
}

TEST(ComponentRegistry, CombinedOneFrameSingletonFlags) {
    ecs::World w;
    ASSERT_EQ(w.register_component<FrameEvt>(), ecs::Status::Ok);
    ASSERT_EQ(w.build(), ecs::Status::Ok);
    EXPECT_TRUE(
        ecs::has_flag(ecs::ComponentTraits<FrameEvt>::flags(), ecs::ComponentFlags::OneFrame));
    EXPECT_TRUE(
        ecs::has_flag(ecs::ComponentTraits<FrameEvt>::flags(), ecs::ComponentFlags::Singleton));
}

#include <ecs/ComponentTraits.hpp>
#include <ecs/EComponentFlags.hpp>
#include <ecs/World.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

struct Position
{
    float x, y, z;
};
ECS_COMPONENT(Position);
struct Health
{
    int v;
};
ECS_COMPONENT(Health);
struct Zebra
{
    int v;
};
ECS_COMPONENT(Zebra);

// Explicit specialization cannot appear in function scope.
struct Ev
{
    int x;
};
ECS_COMPONENT_ONEFRAME(Ev);
struct Sc
{
    int x;
};
ECS_COMPONENT_SINGLETON(Sc);
struct FrameEvt
{
    int x;
};
ECS_COMPONENT_ONEFRAME_SINGLETON(FrameEvt);

struct AliasA
{
    int v;
};
struct AliasB
{
    int v;
};

template <>
struct ecs::ComponentTraits<AliasA>
{
    static constexpr const char* name()
    {
        return "Alias";
    }
    static constexpr ecs::EComponentFlags flags()
    {
        return ecs::EComponentFlags::None;
    }
};

template <>
struct ecs::ComponentTraits<AliasB>
{
    static constexpr const char* name()
    {
        return "Alias";
    }
    static constexpr ecs::EComponentFlags flags()
    {
        return ecs::EComponentFlags::None;
    }
};

TEST(ComponentRegistry, BuildAssignsIdsBySortedName)
{
    ecs::World w;
    ASSERT_EQ(w.register_component<Zebra>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_component<Health>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_component<Position>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);
    EXPECT_EQ(w.component_id<Health>().value(), 0); // Health < Position < Zebra
    EXPECT_EQ(w.component_id<Position>().value(), 1);
    EXPECT_EQ(w.component_id<Zebra>().value(), 2);
}

TEST(ComponentRegistry, ZeroComponentsBuildOk)
{
    ecs::World w;
    EXPECT_EQ(w.build(), ecs::EStatus::Ok);
}

TEST(ComponentRegistry, DuplicateRejected)
{
    ecs::World w;
    ASSERT_EQ(w.register_component<Health>(), ecs::EStatus::Ok);
    EXPECT_EQ(w.register_component<Health>(), ecs::EStatus::DuplicateRegistration);
}

TEST(ComponentRegistry, UnregisteredTraitsRejected)
{
    struct Ghost
    {
        int x;
    };
    ecs::World w;
    EXPECT_EQ(w.register_component<Ghost>(), ecs::EStatus::InvalidComponent);
}

TEST(ComponentRegistry, OneFrameAndSingletonFlags)
{
    ecs::World w;
    ASSERT_EQ(w.register_component<Ev>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_component<Sc>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);
    EXPECT_TRUE(ecs::has_flag(ecs::ComponentTraits<Ev>::flags(), ecs::EComponentFlags::OneFrame));
    EXPECT_TRUE(ecs::has_flag(ecs::ComponentTraits<Sc>::flags(), ecs::EComponentFlags::Singleton));
}

TEST(ComponentRegistry, ComponentIdBeforeBuildIsNotFound)
{
    ecs::World w;
    ASSERT_EQ(w.register_component<Health>(), ecs::EStatus::Ok);
    EXPECT_EQ(w.component_id<Health>().status(), ecs::EStatus::NotFound);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);
    EXPECT_TRUE(w.component_id<Health>().has_value());
    EXPECT_EQ(w.component_id<Health>().value(), 0);
}

TEST(ComponentRegistry, DuplicateNameRejected)
{
    ecs::World w;
    ASSERT_EQ(w.register_component<AliasA>(), ecs::EStatus::Ok);
    EXPECT_EQ(w.register_component<AliasB>(), ecs::EStatus::DuplicateRegistration);
}

TEST(ComponentRegistry, RebuildStableIds)
{
    ecs::World w;
    ASSERT_EQ(w.register_component<Zebra>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_component<Health>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);
    const auto health = w.component_id<Health>().value();
    const auto zebra = w.component_id<Zebra>().value();
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);
    EXPECT_EQ(w.component_id<Health>().value(), health);
    EXPECT_EQ(w.component_id<Zebra>().value(), zebra);
}

TEST(ComponentRegistry, RegisterAfterBuildRejectedKeepsIds)
{
    ecs::World w;
    ASSERT_EQ(w.register_component<Position>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);
    const auto e = w.create();
    ASSERT_EQ(w.add<Position>(e, {1.f, 2.f, 3.f}), ecs::EStatus::Ok);
    EXPECT_EQ(w.register_component<Health>(), ecs::EStatus::WorldNotBuilt);
    ASSERT_EQ(w.update(0.016f), ecs::EStatus::Ok);
    ASSERT_NE(w.get<Position>(e), nullptr);
    EXPECT_EQ(w.get<Position>(e)->x, 1.f);
    EXPECT_EQ(w.get<Position>(e)->y, 2.f);
    EXPECT_EQ(w.get<Position>(e)->z, 3.f);
    EXPECT_EQ(w.component_id<Health>().status(), ecs::EStatus::NotFound);
}

TEST(ComponentRegistry, CombinedOneFrameSingletonFlags)
{
    ecs::World w;
    ASSERT_EQ(w.register_component<FrameEvt>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);
    EXPECT_TRUE(
        ecs::has_flag(ecs::ComponentTraits<FrameEvt>::flags(), ecs::EComponentFlags::OneFrame));
    EXPECT_TRUE(
        ecs::has_flag(ecs::ComponentTraits<FrameEvt>::flags(), ecs::EComponentFlags::Singleton));
}

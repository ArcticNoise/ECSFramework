#include "component_registry.hpp"
#include "testing.hpp"

#include <ecs/ComponentTraits.hpp>
#include <ecs/SystemContext.hpp>
#include <ecs/World.hpp>
#include <ecs/WorldConfig.hpp>
#include <ecs/Writes.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

struct LimPos
{
    float x;
};
ECS_COMPONENT(LimPos);

struct LimQ
{
    int v;
};
ECS_COMPONENT(LimQ);

struct LimOther
{
    int v;
};
ECS_COMPONENT(LimOther);

struct LimMove
{
    static constexpr const char* ecs_name = "LimMove";
    using Writes = ecs::Writes<LimPos>;
    void update(ecs::SystemContext& ctx)
    {
        ctx.each(
            [&](ecs::Entity, LimPos& p)
            {
                p.x += ctx.dt();
            });
    }
};

template <int N>
struct LimC
{
    std::uint8_t v;
};

template <int N>
struct LimCName
{
    static constexpr char value[] = {'L',
                                     'C',
                                     static_cast<char>('0' + (N / 10)),
                                     static_cast<char>('0' + (N % 10)),
                                     '\0'};
};

template <int N>
struct ecs::ComponentTraits<LimC<N>>
{
    static constexpr const char* name()
    {
        return LimCName<N>::value;
    }
    static constexpr ecs::EComponentFlags flags()
    {
        return ecs::EComponentFlags::None;
    }
};

template <int... Ns>
void register_lim_cs(ecs::World& w, std::integer_sequence<int, Ns...>)
{
    (void)std::initializer_list<ecs::EStatus>{w.register_component<LimC<Ns>>()...};
}

template <int... Ns>
void add_lim_cs(ecs::World& w, ecs::Entity e, std::integer_sequence<int, Ns...>)
{
    (void)std::initializer_list<ecs::EStatus>{
        w.add<LimC<Ns>>(e, {static_cast<std::uint8_t>(Ns)})...};
}

TEST(Limits, ZeroComponentsZeroSystems)
{
    ecs::World w;
    EXPECT_EQ(w.living_count(), 0u);
    EXPECT_EQ(w.frame(), 0u);
    ASSERT_EQ(w.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(w.frame(), 1u);
    EXPECT_EQ(w.living_count(), 0u);
    ASSERT_EQ(w.update(0.f), ecs::EStatus::Ok);
    EXPECT_EQ(w.frame(), 2u);
}

TEST(Limits, SingleComponentSingleEntitySingleSystem)
{
    ecs::World w;
    ASSERT_EQ(w.register_component<LimPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_system<LimMove>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);
    const ecs::Entity e = w.create();
    ASSERT_FALSE(e.is_null());
    ASSERT_EQ(w.add<LimPos>(e, {1.f}), ecs::EStatus::Ok);
    ASSERT_EQ(w.update(0.5f), ecs::EStatus::Ok);
    ASSERT_NE(w.get<LimPos>(e), nullptr);
    EXPECT_FLOAT_EQ(w.get<LimPos>(e)->x, 1.5f);
    EXPECT_EQ(w.living_count(), 1u);
}

TEST(Limits, MaxEntitiesFillAndFail)
{
    ecs::WorldConfig cfg{};
    cfg.max_entities = 32;
    ecs::World w{cfg};
    std::vector<ecs::Entity> live;
    live.reserve(31);

    for (ecs::EntityIndex i = 1; i < 32; ++i)
    {
        const ecs::Entity e = w.create();
        ASSERT_FALSE(e.is_null()) << i;
        EXPECT_EQ(e.index, i);
        live.push_back(e);
    }

    EXPECT_TRUE(w.create().is_null());
    EXPECT_EQ(w.living_count(), 31u);

    ASSERT_EQ(w.destroy(live.back()), ecs::EStatus::Ok);
    const ecs::Entity again = w.create();
    EXPECT_FALSE(again.is_null());
    EXPECT_EQ(again.index, live.back().index);
    EXPECT_TRUE(w.create().is_null());
    EXPECT_EQ(w.living_count(), 31u);
}

TEST(Limits, RecycleThousandTimes)
{
    ecs::WorldConfig cfg{};
    cfg.max_entities = 4;
    ecs::World w{cfg};
    ecs::Entity e = w.create();
    ASSERT_FALSE(e.is_null());
    const ecs::EntityIndex idx = e.index;
    ecs::EntityGeneration gen = e.generation;

    for (int i = 0; i < 1000; ++i)
    {
        const ecs::Entity stale = e;
        ASSERT_EQ(w.destroy(e), ecs::EStatus::Ok) << i;
        EXPECT_FALSE(w.alive(stale));
        EXPECT_EQ(w.destroy(stale), ecs::EStatus::InvalidEntity);
        e = w.create();
        ASSERT_FALSE(e.is_null()) << i;
        EXPECT_EQ(e.index, idx);
        EXPECT_EQ(e.generation, gen + 1);
        EXPECT_TRUE(w.alive(e));
        EXPECT_FALSE(w.alive(stale));
        gen = e.generation;
    }

    EXPECT_EQ(w.living_count(), 1u);
}

TEST(Limits, Register1024ComponentTypes)
{
    ecs::World w;
    ASSERT_EQ(w.register_component<LimPos>(), ecs::EStatus::Ok);

    std::vector<std::string> names;
    names.reserve(1024);

    for (int i = 0; i < 1024; ++i)
    {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "Stress%04d", i);
        names.emplace_back(buf);
    }

    for (int i = 0; i < 1024; ++i)
    {
        ecs::ComponentDesc desc{};
        desc.name = names[static_cast<std::size_t>(i)].c_str();
        desc.size = 1;
        desc.align = 1;
        desc.flags = ecs::EComponentFlags::None;
        ASSERT_EQ(ecs::testing::register_component_desc(w, desc), ecs::EStatus::Ok) << i;
    }

    ecs::ComponentDesc dup{};
    dup.name = names[0].c_str();
    dup.size = 1;
    dup.align = 1;
    EXPECT_EQ(ecs::testing::register_component_desc(w, dup), ecs::EStatus::DuplicateRegistration);

    ASSERT_EQ(w.build(), ecs::EStatus::Ok);
    const ecs::Entity e = w.create();
    ASSERT_EQ(w.add<LimPos>(e, {3.f}), ecs::EStatus::Ok);
    ASSERT_NE(w.get<LimPos>(e), nullptr);
    EXPECT_FLOAT_EQ(w.get<LimPos>(e)->x, 3.f);
}

TEST(Limits, ComponentTypeIdExhaustion)
{
    ecs::detail::ComponentRegistry reg;
    reg.testing_pad_to(ecs::detail::kMaxComponentTypes);
    char key{};
    EXPECT_EQ(reg.register_type(&key, "overflow", ecs::EComponentFlags::None, 1, 1),
              ecs::EStatus::CapacityExceeded);
}

TEST(Limits, ManyComponentsOnOneEntity)
{
    ecs::World w;
    constexpr auto seq = std::make_integer_sequence<int, 32>{};
    register_lim_cs(w, seq);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);
    const ecs::Entity e = w.create();
    add_lim_cs(w, e, seq);
    EXPECT_TRUE((w.has<LimC<0>>(e)));
    EXPECT_TRUE((w.has<LimC<31>>(e)));
    ASSERT_NE((w.get<LimC<7>>(e)), nullptr);
    EXPECT_EQ((w.get<LimC<7>>(e)->v), 7);
    ASSERT_NE((w.get<LimC<31>>(e)), nullptr);
    EXPECT_EQ((w.get<LimC<31>>(e)->v), 31);
    EXPECT_EQ(w.living_count(), 1u);
}

TEST(Limits, EmptyQueryAndEmptyEach)
{
    ecs::World w;
    ASSERT_EQ(w.register_component<LimQ>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_component<LimOther>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);

    auto q = w.query<LimQ>();
    EXPECT_EQ(q.count(), 0u);
    int n = 0;
    q.each(
        [&](ecs::Entity, LimQ&)
        {
            ++n;
        });
    EXPECT_EQ(n, 0);

    const ecs::Entity e = w.create();
    ASSERT_EQ(w.add<LimOther>(e, {1}), ecs::EStatus::Ok);
    EXPECT_EQ(q.count(), 0u);
    n = 0;
    q.each(
        [&](ecs::Entity, LimQ&)
        {
            ++n;
        });
    EXPECT_EQ(n, 0);
}

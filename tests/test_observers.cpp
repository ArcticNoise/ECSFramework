#include <ecs/ecs.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

struct ObsPos
{
    float x, y, z;
};
ECS_COMPONENT(ObsPos);
struct ObsVel
{
    float x, y, z;
};
ECS_COMPONENT(ObsVel);
struct ObsAlpha
{
    int v;
};
ECS_COMPONENT(ObsAlpha);
struct ObsZulu
{
    int v;
};
ECS_COMPONENT(ObsZulu);
struct ObsA
{
    int v;
};
ECS_COMPONENT(ObsA);
struct ObsB
{
    int v;
};
ECS_COMPONENT(ObsB);
struct ObsHit
{
    int dmg;
};
ECS_COMPONENT_ONEFRAME(ObsHit);

static ecs::World make()
{
    ecs::World w;
    w.register_component<ObsPos>();
    w.register_component<ObsVel>();
    w.register_component<ObsAlpha>();
    w.register_component<ObsZulu>();
    w.register_component<ObsA>();
    w.register_component<ObsB>();
    w.register_component<ObsHit>();
    w.build();
    return w;
}

TEST(Observer, OnAddedFiresAfterAdd)
{
    auto w = make();
    const auto e = w.create();
    std::vector<ObsPos> added;
    ASSERT_EQ(w.observer<ecs::OnAdded<ObsPos>>(
                   [&](ecs::Entity ent, const ObsPos& p)
                   {
                       EXPECT_EQ(ent, e);
                       EXPECT_TRUE(w.alive(ent));
                       EXPECT_TRUE(w.has<ObsPos>(ent));
                       added.push_back(p);
                   })
                  .status(),
              ecs::EStatus::Ok);

    ASSERT_EQ(w.add<ObsPos>(e, {1.f, 2.f, 3.f}), ecs::EStatus::Ok);
    ASSERT_EQ(added.size(), 1u);
    EXPECT_EQ(added[0].x, 1.f);
    EXPECT_EQ(added[0].y, 2.f);
    EXPECT_EQ(added[0].z, 3.f);
    EXPECT_TRUE(w.has<ObsPos>(e));
}

TEST(Observer, OnRemovedFiresWithLastValue)
{
    auto w = make();
    const auto e = w.create();
    ASSERT_EQ(w.add<ObsPos>(e, {1.f, 2.f, 3.f}), ecs::EStatus::Ok);

    std::vector<ObsPos> removed;
    bool alive_during = false;
    ASSERT_EQ(w.observer<ecs::OnRemoved<ObsPos>>(
                   [&](ecs::Entity ent, const ObsPos& p)
                   {
                       EXPECT_EQ(ent, e);
                       alive_during = w.alive(ent);
                       removed.push_back(p);
                   })
                  .status(),
              ecs::EStatus::Ok);

    ASSERT_EQ(w.remove<ObsPos>(e), ecs::EStatus::Ok);
    EXPECT_TRUE(alive_during);
    EXPECT_TRUE(w.alive(e));
    EXPECT_FALSE(w.has<ObsPos>(e));
    ASSERT_EQ(removed.size(), 1u);
    EXPECT_EQ(removed[0].x, 1.f);
    EXPECT_EQ(removed[0].y, 2.f);
    EXPECT_EQ(removed[0].z, 3.f);
}

TEST(Observer, DestroyFiresOnRemovedForEachComponentSortedByTypeId)
{
    auto w = make();
    const auto e = w.create();
    ASSERT_EQ(w.add<ObsZulu>(e, {2}), ecs::EStatus::Ok);
    ASSERT_EQ(w.add<ObsAlpha>(e, {1}), ecs::EStatus::Ok);

    std::vector<const char*> names;
    ASSERT_EQ(w.observer<ecs::OnRemoved<ObsAlpha>>(
                   [&](ecs::Entity ent, const ObsAlpha& c)
                   {
                       EXPECT_TRUE(w.alive(ent));
                       EXPECT_EQ(ent, e);
                       EXPECT_EQ(c.v, 1);
                       names.push_back("ObsAlpha");
                   })
                  .status(),
              ecs::EStatus::Ok);
    ASSERT_EQ(w.observer<ecs::OnRemoved<ObsZulu>>(
                   [&](ecs::Entity ent, const ObsZulu& c)
                   {
                       EXPECT_TRUE(w.alive(ent));
                       EXPECT_EQ(ent, e);
                       EXPECT_EQ(c.v, 2);
                       names.push_back("ObsZulu");
                   })
                  .status(),
              ecs::EStatus::Ok);

    ASSERT_EQ(w.destroy(e), ecs::EStatus::Ok);
    ASSERT_EQ(names.size(), 2u);
    EXPECT_STREQ(names[0], "ObsAlpha");
    EXPECT_STREQ(names[1], "ObsZulu");
    EXPECT_FALSE(w.alive(e));
}

TEST(Observer, OnModifiedOnSetAndGetMutNotOnAdd)
{
    auto w = make();
    const auto e = w.create();
    std::vector<ObsPos> added;
    std::vector<ObsPos> modified;
    ASSERT_EQ(w.observer<ecs::OnAdded<ObsPos>>(
                   [&](ecs::Entity, const ObsPos& p)
                   {
                       added.push_back(p);
                   })
                  .status(),
              ecs::EStatus::Ok);
    ASSERT_EQ(w.observer<ecs::OnModified<ObsPos>>(
                   [&](ecs::Entity ent, const ObsPos& p)
                   {
                       EXPECT_EQ(ent, e);
                       modified.push_back(p);
                   })
                  .status(),
              ecs::EStatus::Ok);

    ASSERT_EQ(w.add<ObsPos>(e, {1.f, 2.f, 3.f}), ecs::EStatus::Ok);
    ASSERT_EQ(added.size(), 1u);
    EXPECT_TRUE(modified.empty());

    ASSERT_EQ(w.set<ObsPos>(e, {9.f, 0.f, 0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(modified.size(), 1u);
    EXPECT_EQ(modified[0].x, 9.f);
    EXPECT_EQ(modified[0].y, 0.f);
    EXPECT_EQ(modified[0].z, 0.f);

    modified.clear();
    *w.get_mut<ObsPos>(e) = {4.f, 5.f, 6.f};
    ASSERT_EQ(w.update(0.f), ecs::EStatus::Ok);
    ASSERT_EQ(modified.size(), 1u);
    EXPECT_EQ(modified[0].x, 4.f);
    EXPECT_EQ(modified[0].y, 5.f);
    EXPECT_EQ(modified[0].z, 6.f);
}

TEST(Observer, QueryEachMutableMarksModified)
{
    auto w = make();
    const auto e = w.create();
    ASSERT_EQ(w.add<ObsPos>(e, {0.f, 0.f, 0.f}), ecs::EStatus::Ok);

    std::vector<ObsPos> modified;
    ASSERT_EQ(w.observer<ecs::OnModified<ObsPos>>(
                   [&](ecs::Entity ent, const ObsPos& p)
                   {
                       EXPECT_EQ(ent, e);
                       modified.push_back(p);
                   })
                  .status(),
              ecs::EStatus::Ok);

    w.query<ObsPos>().each(
        [](ecs::Entity, ObsPos& p)
        {
            p.x = 10.f;
        });
    ASSERT_EQ(modified.size(), 1u);
    EXPECT_EQ(modified[0].x, 10.f);
    EXPECT_EQ(modified[0].y, 0.f);
    EXPECT_EQ(modified[0].z, 0.f);
}

TEST(Observer, QueryConstDoesNotMarkModified)
{
    auto w = make();
    const auto e = w.create();
    ASSERT_EQ(w.add<ObsPos>(e, {1.f, 2.f, 3.f}), ecs::EStatus::Ok);

    std::vector<ObsPos> modified;
    ASSERT_EQ(w.observer<ecs::OnModified<ObsPos>>(
                   [&](ecs::Entity, const ObsPos& p)
                   {
                       modified.push_back(p);
                   })
                  .status(),
              ecs::EStatus::Ok);

    int n = 0;
    w.query<const ObsPos>().each(
        [&](ecs::Entity, const ObsPos& p)
        {
            ++n;
            EXPECT_EQ(p.x, 1.f);
        });
    EXPECT_EQ(n, 1);
    EXPECT_TRUE(modified.empty());
}

TEST(Observer, OneFrameStripFiresOnRemoved)
{
    auto w = make();
    const auto e = w.create();
    std::vector<int> removed;
    ASSERT_EQ(w.observer<ecs::OnRemoved<ObsHit>>(
                   [&](ecs::Entity ent, const ObsHit& h)
                   {
                       EXPECT_EQ(ent, e);
                       EXPECT_TRUE(w.alive(ent));
                       removed.push_back(h.dmg);
                   })
                  .status(),
              ecs::EStatus::Ok);

    ASSERT_EQ(w.add<ObsHit>(e, {7}), ecs::EStatus::Ok);
    EXPECT_TRUE(removed.empty());
    ASSERT_EQ(w.update(0.016f), ecs::EStatus::Ok);
    EXPECT_FALSE(w.has<ObsHit>(e));
    ASSERT_EQ(removed.size(), 1u);
    EXPECT_EQ(removed[0], 7);
}

TEST(Observer, LambdaOrderIsRegistrationOrder)
{
    auto w = make();
    const auto e = w.create();
    std::vector<int> order;
    ASSERT_EQ(w.observer<ecs::OnAdded<ObsPos>>(
                   [&](ecs::Entity, const ObsPos&)
                   {
                       order.push_back(1);
                   })
                  .status(),
              ecs::EStatus::Ok);
    ASSERT_EQ(w.observer<ecs::OnAdded<ObsPos>>(
                   [&](ecs::Entity, const ObsPos&)
                   {
                       order.push_back(2);
                   })
                  .status(),
              ecs::EStatus::Ok);
    ASSERT_EQ(w.observer<ecs::OnAdded<ObsPos>>(
                   [&](ecs::Entity, const ObsPos&)
                   {
                       order.push_back(3);
                   })
                  .status(),
              ecs::EStatus::Ok);

    ASSERT_EQ(w.add<ObsPos>(e, {0.f, 0.f, 0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(order.size(), 3u);
    EXPECT_EQ(order[0], 1);
    EXPECT_EQ(order[1], 2);
    EXPECT_EQ(order[2], 3);
}

TEST(Observer, ObserverMayEnqueueAdd)
{
    auto w = make();
    const auto e = w.create();
    std::vector<int> log;
    ASSERT_EQ(w.observer<ecs::OnAdded<ObsA>>(
                   [&](ecs::Entity ent, const ObsA& a)
                   {
                       EXPECT_EQ(a.v, 1);
                       log.push_back(1);
                       EXPECT_EQ(w.add<ObsB>(ent, {2}), ecs::EStatus::Ok);
                       EXPECT_FALSE(w.has<ObsB>(ent));
                   })
                  .status(),
              ecs::EStatus::Ok);
    ASSERT_EQ(w.observer<ecs::OnAdded<ObsB>>(
                   [&](ecs::Entity ent, const ObsB& b)
                   {
                       EXPECT_EQ(ent, e);
                       EXPECT_EQ(b.v, 2);
                       log.push_back(2);
                   })
                  .status(),
              ecs::EStatus::Ok);

    ASSERT_EQ(w.add<ObsA>(e, {1}), ecs::EStatus::Ok);
    EXPECT_TRUE(w.has<ObsA>(e));
    EXPECT_TRUE(w.has<ObsB>(e));
    ASSERT_EQ(log.size(), 2u);
    EXPECT_EQ(log[0], 1);
    EXPECT_EQ(log[1], 2);
}

TEST(Observer, NestedDestroyOnRemovedSeesAlive)
{
    auto w = make();
    const auto a = w.create();
    const auto b = w.create();
    ASSERT_EQ(w.add<ObsB>(b, {5}), ecs::EStatus::Ok);

    bool victim_alive_during_removed = false;
    int removed_v = 0;
    ASSERT_EQ(w.observer<ecs::OnAdded<ObsA>>(
                   [&](ecs::Entity, const ObsA&)
                   {
                       EXPECT_EQ(w.destroy(b), ecs::EStatus::Ok);
                   })
                  .status(),
              ecs::EStatus::Ok);
    ASSERT_EQ(w.observer<ecs::OnRemoved<ObsB>>(
                   [&](ecs::Entity ent, const ObsB& c)
                   {
                       victim_alive_during_removed = w.alive(ent);
                       EXPECT_EQ(ent, b);
                       removed_v = c.v;
                   })
                  .status(),
              ecs::EStatus::Ok);

    ASSERT_EQ(w.add<ObsA>(a, {1}), ecs::EStatus::Ok);
    EXPECT_TRUE(victim_alive_during_removed);
    EXPECT_EQ(removed_v, 5);
    EXPECT_FALSE(w.alive(b));
}

TEST(Observer, OneFrameAddDuringStripIsInternal)
{
    auto w = make();
    const auto e = w.create();
    ecs::EStatus add_during_strip = ecs::EStatus::Ok;
    ASSERT_EQ(w.observer<ecs::OnRemoved<ObsHit>>(
                   [&](ecs::Entity ent, const ObsHit&)
                   {
                       add_during_strip = w.add<ObsHit>(ent, {99});
                   })
                  .status(),
              ecs::EStatus::Ok);

    ASSERT_EQ(w.add<ObsHit>(e, {7}), ecs::EStatus::Ok);
    ASSERT_EQ(w.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(add_during_strip, ecs::EStatus::Internal);
    EXPECT_FALSE(w.has<ObsHit>(e));
    ASSERT_EQ(w.update(0.016f), ecs::EStatus::Ok);
    EXPECT_FALSE(w.has<ObsHit>(e));
}

namespace
{
    struct ObsPosWriter
    {
        static constexpr const char* ecs_name = "ObsPosWriter";
        using Writes = ecs::Writes<ObsPos>;
        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [](ecs::Entity, ObsPos& p)
                {
                    p.x += 1.f;
                });
        }
    };

    struct ObsVelWriter
    {
        static constexpr const char* ecs_name = "ObsVelWriter";
        using Writes = ecs::Writes<ObsVel>;
        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [](ecs::Entity, ObsVel& v)
                {
                    v.x += 2.f;
                });
        }
    };

    struct ModLog
    {
        ecs::EntityIndex index = 0;
        char kind = 0;
        float x = 0.f;
    };

    std::vector<ModLog> run_parallel_modified(std::uint32_t threads)
    {
        ecs::WorldConfig cfg{};
        cfg.thread_count = threads;
        ecs::World w{cfg};
        w.register_component<ObsPos>();
        w.register_component<ObsVel>();
        w.register_system<ObsPosWriter>();
        w.register_system<ObsVelWriter>();
        w.build();

        std::vector<ModLog> log;
        static_cast<void>(w.observer<ecs::OnModified<ObsPos>>(
            [&](ecs::Entity e, const ObsPos& p)
            {
                log.push_back(ModLog{e.index, 'p', p.x});
            }));
        static_cast<void>(w.observer<ecs::OnModified<ObsVel>>(
            [&](ecs::Entity e, const ObsVel& v)
            {
                log.push_back(ModLog{e.index, 'v', v.x});
            }));

        for (int i = 0; i < 32; ++i)
        {
            const auto e = w.create();
            static_cast<void>(w.add<ObsPos>(e, {static_cast<float>(i), 0.f, 0.f}));
            static_cast<void>(w.add<ObsVel>(e, {static_cast<float>(i), 1.f, 0.f}));
        }

        static_cast<void>(w.update(0.016f));
        return log;
    }
} // namespace

TEST(Observer, ParallelModifiedDeterministic)
{
    const auto a = run_parallel_modified(1);
    const auto b = run_parallel_modified(8);
    ASSERT_EQ(a.size(), b.size());
    ASSERT_FALSE(a.empty());

    for (std::size_t i = 0; i < a.size(); ++i)
    {
        EXPECT_EQ(a[i].index, b[i].index) << i;
        EXPECT_EQ(a[i].kind, b[i].kind) << i;
        EXPECT_EQ(a[i].x, b[i].x) << i;
    }
}

struct ObsTiny
{
    char c;
};
ECS_COMPONENT(ObsTiny);

struct alignas(64) ObsWide
{
    float v[16];
};
ECS_COMPONENT(ObsWide);

TEST(Observer, OnAddedPayloadRespectsOveralignment)
{
    ecs::World w;
    ASSERT_EQ(w.register_component<ObsTiny>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_component<ObsWide>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);

    const auto e = w.create();
    std::uintptr_t addr = 1;
    ObsWide seen{};
    ASSERT_EQ(w.observer<ecs::OnAdded<ObsTiny>>(
                   [](ecs::Entity, const ObsTiny&)
                   {
                   })
                  .status(),
              ecs::EStatus::Ok);
    ASSERT_EQ(w.observer<ecs::OnAdded<ObsWide>>(
                   [&](ecs::Entity, const ObsWide& x)
                   {
                       addr = reinterpret_cast<std::uintptr_t>(&x);
                       seen = x;
                   })
                  .status(),
              ecs::EStatus::Ok);

    ASSERT_EQ(w.add<ObsTiny>(e, {'a'}), ecs::EStatus::Ok);
    ObsWide value{};
    value.v[0] = 3.f;
    value.v[15] = 9.f;
    ASSERT_EQ(w.add<ObsWide>(e, value), ecs::EStatus::Ok);
    EXPECT_EQ(addr % 64u, 0u);
    EXPECT_FLOAT_EQ(seen.v[0], 3.f);
    EXPECT_FLOAT_EQ(seen.v[15], 9.f);
}

TEST(Observer, ZeroObserversNoCostPath)
{
    auto w = make();
    const auto e = w.create();
    ASSERT_EQ(w.add<ObsPos>(e, {1.f, 2.f, 3.f}), ecs::EStatus::Ok);
    ASSERT_EQ(w.set<ObsPos>(e, {4.f, 5.f, 6.f}), ecs::EStatus::Ok);
    ASSERT_NE(w.get_mut<ObsPos>(e), nullptr);
    *w.get_mut<ObsPos>(e) = {7.f, 8.f, 9.f};
    w.query<ObsPos>().each(
        [](ecs::Entity, ObsPos& p)
        {
            p.x += 1.f;
        });
    ASSERT_EQ(w.update(0.016f), ecs::EStatus::Ok);
    EXPECT_TRUE(w.has<ObsPos>(e));
    ASSERT_EQ(w.remove<ObsPos>(e), ecs::EStatus::Ok);
    ASSERT_EQ(w.destroy(e), ecs::EStatus::Ok);
    ASSERT_EQ(w.update(0.016f), ecs::EStatus::Ok);
    EXPECT_FALSE(w.alive(e));
}

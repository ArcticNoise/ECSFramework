#include <ecs/Exclude.hpp>
#include <ecs/World.hpp>
#include <ecs/WorldConfig.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

#include <vector>

struct Position
{
    float x, y, z;
};
ECS_COMPONENT(Position);
struct Velocity
{
    float x, y, z;
};
ECS_COMPONENT(Velocity);
struct Disabled
{
    int v;
};
ECS_COMPONENT(Disabled);

static ecs::World make()
{
    ecs::World w;
    w.register_component<Position>();
    w.register_component<Velocity>();
    w.register_component<Disabled>();
    w.build();
    return w;
}

TEST(Query, ConstructFromWorldPointer)
{
    auto w = make();
    const auto e = w.create();
    ASSERT_EQ(w.add<Position>(e, {1.f, 2.f, 3.f}), ecs::EStatus::Ok);
    ecs::Query<Position> q{&w};
    EXPECT_EQ(q.count(), 1u);
    int n = 0;
    q.each(
        [&](ecs::Entity, Position& p)
        {
            ++n;
            p.x += 1.f;
        });
    EXPECT_EQ(n, 1);
    ASSERT_NE(w.get<Position>(e), nullptr);
    EXPECT_FLOAT_EQ(w.get<Position>(e)->x, 2.f);
}

TEST(Query, CacheSeesArchetypesCreatedAfterFirstLookup)
{
    auto w = make();
    EXPECT_EQ(w.query<Position>().count(), 0u);
    const auto entity = w.create();
    ASSERT_EQ(w.add<Position>(entity, {1.f, 2.f, 3.f}), ecs::EStatus::Ok);
    EXPECT_EQ(w.query<Position>().count(), 1u);
    ASSERT_EQ(w.add<Velocity>(entity, {4.f, 5.f, 6.f}), ecs::EStatus::Ok);
    EXPECT_EQ((w.query<Position, const Velocity>().count()), 1u);
    EXPECT_EQ(w.query<Position>().count(), 1u);
    EXPECT_EQ(w.query<Velocity>().count(), 1u);
}

TEST(Query, EmptyWorld)
{
    auto w = make();
    auto q = w.query<Position>();
    EXPECT_EQ(q.count(), 0u);
    int n = 0;
    q.each(
        [&](ecs::Entity, Position&)
        {
            ++n;
        });
    EXPECT_EQ(n, 0);
}

TEST(Query, MatchesIntersectionAndExclude)
{
    auto w = make();
    auto only_p = w.create();
    auto pv = w.create();
    auto pvd = w.create();

    ASSERT_EQ(w.add<Position>(only_p, {1, 0, 0}), ecs::EStatus::Ok);

    ASSERT_EQ(w.add<Position>(pv, {2, 0, 0}), ecs::EStatus::Ok);
    ASSERT_EQ(w.add<Velocity>(pv, {0, 2, 0}), ecs::EStatus::Ok);

    ASSERT_EQ(w.add<Position>(pvd, {3, 0, 0}), ecs::EStatus::Ok);
    ASSERT_EQ(w.add<Velocity>(pvd, {0, 3, 0}), ecs::EStatus::Ok);
    ASSERT_EQ(w.add<Disabled>(pvd, {1}), ecs::EStatus::Ok);

    auto q = w.query<Position, const Velocity, ecs::Exclude<Disabled>>();
    EXPECT_EQ(q.count(), 1u);

    int n = 0;
    q.each(
        [&](ecs::Entity e, Position& p, const Velocity& v)
        {
            ++n;
            EXPECT_EQ(e, pv);
            EXPECT_EQ(p.x, 2);
            EXPECT_EQ(p.y, 0);
            EXPECT_EQ(p.z, 0);
            EXPECT_EQ(v.x, 0);
            EXPECT_EQ(v.y, 2);
            EXPECT_EQ(v.z, 0);
        });
    EXPECT_EQ(n, 1);
}

TEST(Query, IterationOrderByArchetypeThenRow)
{
    auto w = make();
    auto e1 = w.create();
    auto e2 = w.create();
    auto e3 = w.create();
    auto e4 = w.create();

    ASSERT_EQ(w.add<Position>(e3, {3, 0, 0}), ecs::EStatus::Ok);
    ASSERT_EQ(w.add<Position>(e1, {1, 0, 0}), ecs::EStatus::Ok);
    ASSERT_EQ(w.add<Velocity>(e2, {0, 2, 0}), ecs::EStatus::Ok);
    ASSERT_EQ(w.add<Position>(e4, {4, 0, 0}), ecs::EStatus::Ok);
    ASSERT_EQ(w.add<Velocity>(e4, {0, 4, 0}), ecs::EStatus::Ok);

    auto q = w.query<Position>();
    EXPECT_EQ(q.count(), 3u);

    std::vector<ecs::EntityIndex> order;
    q.each(
        [&](ecs::Entity e, Position&)
        {
            order.push_back(e.index);
        });
    const std::vector<ecs::EntityIndex> expected{e3.index, e1.index, e4.index};
    EXPECT_EQ(order, expected);

    auto e5 = w.create();
    ASSERT_EQ(w.add<Position>(e5, {5, 0, 0}), ecs::EStatus::Ok);
    ASSERT_EQ(w.add<Disabled>(e5, {1}), ecs::EStatus::Ok);
    EXPECT_EQ(q.count(), 4u);
    order.clear();
    q.each(
        [&](ecs::Entity e, Position&)
        {
            order.push_back(e.index);
        });
    const std::vector<ecs::EntityIndex> expected_after{e3.index, e1.index, e4.index, e5.index};
    EXPECT_EQ(order, expected_after);
}

TEST(Query, MutableEachWrites)
{
    ecs::WorldConfig cfg{};
    cfg.max_entities = 8;
    cfg.chunk_bytes = 32;
    ecs::World w{cfg};
    ASSERT_EQ(w.register_component<Position>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);

    auto a = w.create();
    auto b = w.create();
    ASSERT_EQ(w.add<Position>(a, {1, 2, 3}), ecs::EStatus::Ok);
    ASSERT_EQ(w.add<Position>(b, {4, 5, 6}), ecs::EStatus::Ok);

    auto q = w.query<Position>();
    EXPECT_EQ(q.count(), 2u);
    q.each(
        [](ecs::Entity, Position& p)
        {
            p.x = 42;
        });

    ASSERT_NE(w.get<Position>(a), nullptr);
    ASSERT_NE(w.get<Position>(b), nullptr);
    EXPECT_EQ(w.get<Position>(a)->x, 42);
    EXPECT_EQ(w.get<Position>(a)->y, 2);
    EXPECT_EQ(w.get<Position>(a)->z, 3);
    EXPECT_EQ(w.get<Position>(b)->x, 42);
    EXPECT_EQ(w.get<Position>(b)->y, 5);
    EXPECT_EQ(w.get<Position>(b)->z, 6);
}

TEST(Query, ConstDoesNotNeedMut)
{
    auto w = make();
    auto e = w.create();
    ASSERT_EQ(w.add<Position>(e, {1, 2, 3}), ecs::EStatus::Ok);

    auto q = w.query<const Position>();
    EXPECT_EQ(q.count(), 1u);
    int n = 0;
    q.each(
        [&](ecs::Entity entity, const Position& p)
        {
            ++n;
            EXPECT_EQ(entity, e);
            EXPECT_EQ(p.x, 1);
            EXPECT_EQ(p.y, 2);
            EXPECT_EQ(p.z, 3);
        });
    EXPECT_EQ(n, 1);
    EXPECT_EQ(w.get<Position>(e)->x, 1);
}

TEST(Query, NestedQueryOtherSignatureIsStable)
{
    auto w = make();
    auto a = w.create();
    auto b = w.create();
    auto c = w.create();
    ASSERT_EQ(w.add<Position>(a, {1, 0, 0}), ecs::EStatus::Ok);
    ASSERT_EQ(w.add<Position>(b, {2, 0, 0}), ecs::EStatus::Ok);
    ASSERT_EQ(w.add<Velocity>(c, {0, 3, 0}), ecs::EStatus::Ok);

    auto q = w.query<Position>();
    int n = 0;
    q.each(
        [&](ecs::Entity e, Position& p)
        {
            ++n;
            auto qv = w.query<const Velocity>();
            EXPECT_EQ(qv.count(), 1u);
            int vn = 0;
            qv.each(
                [&](ecs::Entity ve, const Velocity& v)
                {
                    ++vn;
                    EXPECT_EQ(ve, c);
                    EXPECT_EQ(v.y, 3);
                });
            EXPECT_EQ(vn, 1);

            auto qd = w.query<Disabled>();
            EXPECT_EQ(qd.count(), 0u);
            int dn = 0;
            qd.each(
                [&](ecs::Entity, Disabled&)
                {
                    ++dn;
                });
            EXPECT_EQ(dn, 0);

            auto qp = w.query<const Position>();
            EXPECT_EQ(qp.count(), 2u);
            EXPECT_EQ(p.x, e == a ? 1.0f : 2.0f);
        });
    EXPECT_EQ(n, 2);
}

TEST(Query, NestedSameQueryAfterNewArchetypeIsStable)
{
    auto w = make();
    auto a = w.create();
    auto b = w.create();
    ASSERT_EQ(w.add<Position>(a, {1, 0, 0}), ecs::EStatus::Ok);
    ASSERT_EQ(w.add<Position>(b, {2, 0, 0}), ecs::EStatus::Ok);

    auto q = w.query<Position>();
    std::vector<ecs::EntityIndex> outer;
    ecs::Entity extra = ecs::kNullEntity;
    q.each(
        [&](ecs::Entity e, Position&)
        {
            outer.push_back(e.index);

            if (e == a)
            {
                extra = w.create();
                ASSERT_EQ(w.add<Velocity>(extra, {0, 1, 0}), ecs::EStatus::Ok);
                ASSERT_EQ(w.add<Position>(extra, {9, 0, 0}), ecs::EStatus::Ok);
                EXPECT_EQ(q.count(), 2u);
                std::vector<ecs::EntityIndex> inner;
                q.each(
                    [&](ecs::Entity ie, Position&)
                    {
                        inner.push_back(ie.index);
                    });
                const std::vector<ecs::EntityIndex> inner_expected{a.index, b.index};
                EXPECT_EQ(inner, inner_expected);
            }
        });
    const std::vector<ecs::EntityIndex> expected{a.index, b.index};
    EXPECT_EQ(outer, expected);
    EXPECT_EQ(q.count(), 3u);
    EXPECT_TRUE(w.alive(extra));
    ASSERT_NE(w.get<Position>(extra), nullptr);
    EXPECT_EQ(w.get<Position>(extra)->x, 9);
    ASSERT_NE(w.get<Velocity>(extra), nullptr);
    EXPECT_EQ(w.get<Velocity>(extra)->y, 1);
}

TEST(Query, RemoveDuringEachVisitsEveryEntity)
{
    auto w = make();
    std::vector<ecs::Entity> ents;
    ents.reserve(100);

    for (int i = 0; i < 100; ++i)
    {
        const ecs::Entity e = w.create();
        ASSERT_EQ(w.add<Position>(e, {static_cast<float>(i), 0.f, 0.f}), ecs::EStatus::Ok);
        ents.push_back(e);
    }

    std::vector<ecs::EntityIndex> seen;
    w.query<Position>().each(
        [&](ecs::Entity e, Position&)
        {
            seen.push_back(e.index);
            EXPECT_EQ(w.remove<Position>(e), ecs::EStatus::Ok);
            EXPECT_TRUE(w.has<Position>(e));
        });

    EXPECT_EQ(seen.size(), ents.size());

    for (std::size_t i = 0; i < ents.size(); ++i)
    {
        EXPECT_EQ(seen[i], ents[i].index);
        EXPECT_TRUE(w.alive(ents[i]));
        EXPECT_FALSE(w.has<Position>(ents[i]));
    }
}

TEST(Query, DestroyDuringEachVisitsEveryEntity)
{
    auto w = make();
    std::vector<ecs::Entity> ents;
    ents.reserve(100);

    for (int i = 0; i < 100; ++i)
    {
        const ecs::Entity e = w.create();
        ASSERT_EQ(w.add<Position>(e, {static_cast<float>(i), 0.f, 0.f}), ecs::EStatus::Ok);
        ents.push_back(e);
    }

    std::vector<ecs::EntityIndex> seen;
    w.query<Position>().each(
        [&](ecs::Entity e, Position&)
        {
            seen.push_back(e.index);
            EXPECT_TRUE(w.alive(e));
            EXPECT_EQ(w.destroy(e), ecs::EStatus::Ok);
            EXPECT_TRUE(w.alive(e));
        });

    EXPECT_EQ(seen.size(), ents.size());
    EXPECT_EQ(w.living_count(), 0u);

    for (const ecs::Entity e : ents)
    {
        EXPECT_FALSE(w.alive(e));
        EXPECT_FALSE(w.has<Position>(e));
    }
}

TEST(Query, AddDuringEachVisitsEveryEntity)
{
    auto w = make();
    std::vector<ecs::Entity> ents;
    ents.reserve(100);

    for (int i = 0; i < 100; ++i)
    {
        const ecs::Entity e = w.create();
        ASSERT_EQ(w.add<Position>(e, {static_cast<float>(i), 0.f, 0.f}), ecs::EStatus::Ok);
        ents.push_back(e);
    }

    int seen = 0;
    w.query<Position>().each(
        [&](ecs::Entity e, Position& p)
        {
            ++seen;
            EXPECT_EQ(w.add<Velocity>(e, {0.f, p.x, 0.f}), ecs::EStatus::Ok);
            EXPECT_FALSE(w.has<Velocity>(e));
        });

    EXPECT_EQ(seen, 100);

    for (const ecs::Entity e : ents)
    {
        EXPECT_TRUE(w.has<Position>(e));
        ASSERT_NE(w.get<Velocity>(e), nullptr);
        ASSERT_NE(w.get<Position>(e), nullptr);
        EXPECT_EQ(w.get<Velocity>(e)->y, w.get<Position>(e)->x);
    }
}

TEST(Query, NestedEachDefersStructuralChangesUntilOutermostReturns)
{
    auto w = make();
    std::vector<ecs::Entity> ents;
    ents.reserve(8);

    for (int i = 0; i < 8; ++i)
    {
        const ecs::Entity e = w.create();
        ASSERT_EQ(w.add<Position>(e, {static_cast<float>(i), 0.f, 0.f}), ecs::EStatus::Ok);
        ents.push_back(e);
    }

    int outer = 0;
    int inner = 0;
    w.query<Position>().each(
        [&](ecs::Entity e, Position&)
        {
            ++outer;

            if (e != ents[0])
            {
                return;
            }

            w.query<Position>().each(
                [&](ecs::Entity ie, Position&)
                {
                    ++inner;
                    EXPECT_EQ(w.remove<Position>(ie), ecs::EStatus::Ok);
                    EXPECT_TRUE(w.has<Position>(ie));
                });
            EXPECT_EQ(w.query<Position>().count(), 8u);
        });

    EXPECT_EQ(outer, 8);
    EXPECT_EQ(inner, 8);

    for (const ecs::Entity e : ents)
    {
        EXPECT_TRUE(w.alive(e));
        EXPECT_FALSE(w.has<Position>(e));
    }
}

TEST(Query, DeferredDestroyThenAddReportsPlaybackStatus)
{
    auto w = make();
    const auto e = w.create();
    ASSERT_EQ(w.add<Position>(e, {1.f, 2.f, 3.f}), ecs::EStatus::Ok);

    ecs::EStatus destroy_status = ecs::EStatus::Internal;
    ecs::EStatus add_status = ecs::EStatus::Internal;
    bool alive_during = false;
    bool has_velocity_during = true;
    bool saw_position = false;

    w.query<Position>().each(
        [&](ecs::Entity ent, const Position& p)
        {
            (void)p;
            alive_during = w.alive(ent);
            saw_position = w.get<Position>(ent) != nullptr;
            has_velocity_during = w.has<Velocity>(ent);
            destroy_status = w.destroy(ent);
            add_status = w.add<Velocity>(ent, {4.f, 5.f, 6.f});
            EXPECT_TRUE(w.alive(ent));
            EXPECT_TRUE(w.has<Position>(ent));
            EXPECT_NE(w.get<Position>(ent), nullptr);
            EXPECT_FALSE(w.has<Velocity>(ent));
            EXPECT_EQ(w.get<Velocity>(ent), nullptr);
        });

    EXPECT_TRUE(alive_during);
    EXPECT_TRUE(saw_position);
    EXPECT_FALSE(has_velocity_during);
    EXPECT_EQ(destroy_status, ecs::EStatus::Ok);
    EXPECT_EQ(add_status, ecs::EStatus::Ok);
    EXPECT_FALSE(w.alive(e));
    EXPECT_FALSE(w.has<Velocity>(e));
    EXPECT_EQ(w.get<Velocity>(e), nullptr);
    EXPECT_EQ(w.last_status(), ecs::EStatus::InvalidEntity);
    EXPECT_STREQ(w.last_error(), "InvalidEntity");
}

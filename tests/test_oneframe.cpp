#include <ecs/World.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

#include <vector>

struct Hit
{
    int dmg;
};
ECS_COMPONENT_ONEFRAME(Hit);
struct FrameEvt
{
    int n;
};
ECS_COMPONENT_ONEFRAME_SINGLETON(FrameEvt);

struct Position
{
    float x, y, z;
};
ECS_COMPONENT(Position);

struct Zap
{
    int n;
};
ECS_COMPONENT_ONEFRAME(Zap);

static ecs::World make()
{
    ecs::World w;
    w.register_component<Position>();
    w.build();
    return w;
}

TEST(OneFrame, RemovedAtEndOfUpdate)
{
    ecs::World w;
    w.register_component<Hit>();
    w.build();
    auto e = w.create();
    ASSERT_EQ(w.add<Hit>(e, {5}), ecs::EStatus::Ok);
    EXPECT_TRUE(w.has<Hit>(e));
    ASSERT_EQ(w.update(0.016f), ecs::EStatus::Ok);
    EXPECT_FALSE(w.has<Hit>(e));
}

TEST(OneFrame, SingletonRemovedAtEndOfUpdate)
{
    ecs::World w;
    w.register_component<FrameEvt>();
    w.build();
    w.set_singleton<FrameEvt>({1});
    w.update(0.016f);
    EXPECT_FALSE(w.has_singleton<FrameEvt>());
}

TEST(OneFrame, RegularComponentSurvives)
{
    auto w = make();
    auto e = w.create();
    w.add<Position>(e, {1, 2, 3});
    w.update(0.016f);
    EXPECT_TRUE(w.has<Position>(e));
}

TEST(OneFrame, ZeroEntitiesNoCrash)
{
    ecs::World w;
    w.register_component<Hit>();
    w.build();
    EXPECT_EQ(w.update(0.016f), ecs::EStatus::Ok);
}

TEST(OneFrame, BulkStripPreservesOtherComponentsAndOrdersRemoval)
{
    ecs::WorldConfig cfg{};
    cfg.chunk_bytes = 64;
    cfg.max_entities = 64;
    ecs::World w{cfg};
    ASSERT_EQ(w.register_component<Position>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_component<Hit>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_component<Zap>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_component<FrameEvt>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);
    ASSERT_LT(w.component_id<Hit>().value(), w.component_id<Zap>().value());

    std::vector<ecs::Entity> entities;
    entities.reserve(32);

    for (int i = 0; i < 32; ++i)
    {
        const ecs::Entity entity = w.create();
        ASSERT_FALSE(entity.is_null());
        ASSERT_EQ(w.add<Position>(entity, {static_cast<float>(entity.index), 2.f, 3.f}),
                  ecs::EStatus::Ok);
        ASSERT_EQ(w.add<Hit>(entity, {static_cast<int>(entity.index)}), ecs::EStatus::Ok);
        ASSERT_EQ(w.add<Zap>(entity, {static_cast<int>(entity.index) + 1000}), ecs::EStatus::Ok);
        entities.push_back(entity);
    }

    ASSERT_EQ(w.remove<Hit>(entities[1]), ecs::EStatus::Ok);
    ASSERT_EQ(w.add<Hit>(entities[1], {static_cast<int>(entities[1].index)}), ecs::EStatus::Ok);
    ASSERT_EQ(w.set_singleton<FrameEvt>({4}), ecs::EStatus::Ok);

    struct Removal
    {
        int kind = 0;
        ecs::EntityIndex index = 0;
        int value = 0;
    };
    std::vector<Removal> removals;
    ASSERT_EQ(w.observer<ecs::OnRemoved<Hit>>(
                   [&](ecs::Entity entity, const Hit& hit)
                   {
                       removals.push_back(Removal{0, entity.index, hit.dmg});
                   })
                  .status(),
              ecs::EStatus::Ok);
    ASSERT_EQ(w.observer<ecs::OnRemoved<Zap>>(
                   [&](ecs::Entity entity, const Zap& zap)
                   {
                       removals.push_back(Removal{1, entity.index, zap.n});
                   })
                  .status(),
              ecs::EStatus::Ok);

    ASSERT_EQ(w.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(w.frame(), 1u);
    EXPECT_FALSE(w.has_singleton<FrameEvt>());

    for (ecs::Entity entity : entities)
    {
        EXPECT_TRUE(w.alive(entity));
        EXPECT_TRUE(w.has<Position>(entity));
        ASSERT_NE(w.get<Position>(entity), nullptr);
        EXPECT_FLOAT_EQ(w.get<Position>(entity)->x, static_cast<float>(entity.index));
        EXPECT_FLOAT_EQ(w.get<Position>(entity)->y, 2.f);
        EXPECT_FALSE(w.has<Hit>(entity));
        EXPECT_FALSE(w.has<Zap>(entity));
    }

    ASSERT_EQ(removals.size(), entities.size() * 2);
    std::size_t cursor = 0;

    for (ecs::Entity entity : entities)
    {
        EXPECT_EQ(removals[cursor].kind, 0);
        EXPECT_EQ(removals[cursor].index, entity.index);
        EXPECT_EQ(removals[cursor].value, static_cast<int>(entity.index));
        ++cursor;
    }

    for (ecs::Entity entity : entities)
    {
        EXPECT_EQ(removals[cursor].kind, 1);
        EXPECT_EQ(removals[cursor].index, entity.index);
        EXPECT_EQ(removals[cursor].value, static_cast<int>(entity.index) + 1000);
        ++cursor;
    }
}

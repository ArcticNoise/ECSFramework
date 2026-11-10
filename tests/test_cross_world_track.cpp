#include "cold_pos.hpp"

#include <ecs/Reads.hpp>
#include <ecs/World.hpp>
#include <ecs/WorldConfig.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

#include <barrier>
#include <cstddef>
#include <cstdint>
#include <dlfcn.h>
#include <memory>
#include <vector>

struct ColdPad
{
    int v;
};
ECS_COMPONENT(ColdPad);

namespace
{
    enum class EColdMode
    {
        Count,
        Destroy,
    };

    struct ColdSlot
    {
        std::size_t changed = 0;
        std::size_t added = 0;
    };

    using ColdCountFn = std::size_t (*)(ecs::World&);

    EColdMode g_mode = EColdMode::Count;
    std::barrier<>* g_gate = nullptr;
    ecs::World* g_target = nullptr;
    std::unique_ptr<ecs::World>* g_doomed = nullptr;
    ColdSlot g_slots[4]{};
    ColdCountFn g_changed = nullptr;
    ColdCountFn g_added = nullptr;

    constexpr const char* kColdReaderName[4] = {
        "ColdReader0",
        "ColdReader1",
        "ColdReader2",
        "ColdReader3",
    };

    // The plugin is loaded after build, so Changed<ColdPos> / Added<ColdPos> do not
    // exist yet. The barrier overlaps the four queries in one wave.
    void read_cold(int index)
    {
        g_gate->arrive_and_wait();

        if (g_target != nullptr && g_changed != nullptr && g_added != nullptr)
        {
            g_slots[index].changed = g_changed(*g_target);
            g_slots[index].added = g_added(*g_target);
        }

        g_gate->arrive_and_wait();

        if (g_mode == EColdMode::Destroy && index == 0 && g_doomed != nullptr)
        {
            g_doomed->reset();
            g_target = nullptr;
        }
    }

    template <int Index>
    struct ColdReader
    {
        static constexpr const char* ecs_name = kColdReaderName[Index];
        using Reads = ecs::Reads<ColdPad>;

        void update(ecs::SystemContext&)
        {
            read_cold(Index);
        }
    };

    ecs::World make_cold(std::vector<ecs::Entity>& entities)
    {
        ecs::WorldConfig config{};
        config.max_entities = 32;
        ecs::World world{config};
        EXPECT_EQ(world.register_component<ColdPos>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.build(), ecs::EStatus::Ok);

        for (int i = 0; i < 4; ++i)
        {
            const ecs::Entity entity = world.create();
            EXPECT_FALSE(entity.is_null());
            EXPECT_EQ(world.add<ColdPos>(entity, {i}), ecs::EStatus::Ok);
            entities.push_back(entity);
        }

        return world;
    }
} // namespace

TEST(CrossWorldTrack, ParallelReadersLeaveTrackingOffAndDoNotKeepTheWorld)
{
    std::vector<ecs::Entity> kept_entities;
    ecs::World keep = make_cold(kept_entities);
    std::vector<ecs::Entity> doomed_entities;
    auto doomed = std::make_unique<ecs::World>(make_cold(doomed_entities));
    void* library = dlopen(ECS_COLD_POS_PLUGIN, RTLD_NOW);
    ASSERT_NE(library, nullptr) << dlerror();
    g_changed = reinterpret_cast<ColdCountFn>(dlsym(library, "ecs_cold_pos_changed"));
    g_added = reinterpret_cast<ColdCountFn>(dlsym(library, "ecs_cold_pos_added"));
    ASSERT_NE(g_changed, nullptr) << dlerror();
    ASSERT_NE(g_added, nullptr) << dlerror();

    ecs::WorldConfig config{};
    config.thread_count = 4;
    config.max_entities = 32;
    ecs::World home{config};
    ASSERT_EQ(home.register_component<ColdPad>(), ecs::EStatus::Ok);
    ASSERT_EQ(home.register_system<ColdReader<0>>(), ecs::EStatus::Ok);
    ASSERT_EQ(home.register_system<ColdReader<1>>(), ecs::EStatus::Ok);
    ASSERT_EQ(home.register_system<ColdReader<2>>(), ecs::EStatus::Ok);
    ASSERT_EQ(home.register_system<ColdReader<3>>(), ecs::EStatus::Ok);
    ASSERT_EQ(home.build(), ecs::EStatus::Ok);
    const ecs::Entity pad = home.create();
    ASSERT_EQ(home.add<ColdPad>(pad, {1}), ecs::EStatus::Ok);

    std::barrier<> gate(4);
    g_gate = &gate;
    g_mode = EColdMode::Count;
    g_target = &keep;
    g_doomed = nullptr;

    for (ColdSlot& slot : g_slots)
    {
        slot = {};
    }

    ASSERT_EQ(home.update(0.f), ecs::EStatus::Ok);

    for (const ColdSlot& slot : g_slots)
    {
        EXPECT_EQ(slot.changed, 0u);
        EXPECT_EQ(slot.added, 0u);
    }

    // The cross-world queries did not enable tracking. The set is unmarked.
    // The query that follows enables tracking and still sees no earlier write.
    ASSERT_EQ(keep.set<ColdPos>(kept_entities[0], {10}), ecs::EStatus::Ok);
    EXPECT_EQ(g_changed(keep), 0u);
    ASSERT_EQ(keep.set<ColdPos>(kept_entities[1], {11}), ecs::EStatus::Ok);
    EXPECT_EQ(g_changed(keep), 1u);
    const ecs::Entity extra = keep.create();
    ASSERT_EQ(keep.add<ColdPos>(extra, {3}), ecs::EStatus::Ok);
    EXPECT_EQ(g_added(keep), 0u);
    const ecs::Entity extra_marked = keep.create();
    ASSERT_EQ(keep.add<ColdPos>(extra_marked, {4}), ecs::EStatus::Ok);
    EXPECT_EQ(g_added(keep), 1u);

    g_mode = EColdMode::Destroy;
    g_target = doomed.get();
    g_doomed = &doomed;

    for (ColdSlot& slot : g_slots)
    {
        slot = {};
    }

    ASSERT_EQ(home.update(0.f), ecs::EStatus::Ok);
    EXPECT_EQ(doomed, nullptr);

    for (const ColdSlot& slot : g_slots)
    {
        EXPECT_EQ(slot.changed, 0u);
        EXPECT_EQ(slot.added, 0u);
    }
}

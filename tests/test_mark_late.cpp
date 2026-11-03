#include "mark_late_components.hpp"

#include <ecs/DependsOn.hpp>
#include <ecs/World.hpp>

#include <gtest/gtest.h>

#include <cstddef>

#ifndef _WIN32
#include <dlfcn.h>
#endif

namespace
{
    using QueryFn = std::size_t (*)(ecs::World&);

    QueryFn g_query = nullptr;
    std::size_t g_changed = 0;

    struct WriteLateA
    {
        static constexpr const char* ecs_name = "WriteLateA";
        using Writes = ecs::Writes<LateA>;

        void update(ecs::SystemContext& context)
        {
            context.each(
                [](LateA& value)
                {
                    value.v += 1;
                });
        }
    };

    struct WriteLateB
    {
        static constexpr const char* ecs_name = "WriteLateB";
        using Writes = ecs::Writes<LateB>;

        void update(ecs::SystemContext& context)
        {
            context.each(
                [](LateB& value)
                {
                    value.v += 1;
                });
        }
    };

    struct ReadLateChanged
    {
        static constexpr const char* ecs_name = "ReadLateChanged";
        using Reads = ecs::Reads<LateB>;
        using DependsOn = ecs::DependsOn<WriteLateB>;

        void update(ecs::SystemContext& context)
        {
            if (g_query != nullptr)
            {
                g_changed = g_query(context.world());
            }
        }
    };
} // namespace

TEST(MarkLate, TrackingStartedInsideAWaveAppliesNextWave)
{
#ifndef ECS_MARK_LATE_PLUGIN
    GTEST_SKIP() << "late-tracking plugin is built for this compiler";
#else
    constexpr int kEntities = 200;
    ecs::WorldConfig config{};
    config.thread_count = 4;
    ecs::World world(config);
    ASSERT_EQ(world.register_component<LateA>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<LateB>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<WriteLateA>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<WriteLateB>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<ReadLateChanged>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    void* library = dlopen(ECS_MARK_LATE_PLUGIN, RTLD_NOW);
    ASSERT_NE(library, nullptr) << dlerror();
    g_query = reinterpret_cast<QueryFn>(dlsym(library, "ecs_mark_late_changed"));
    ASSERT_NE(g_query, nullptr) << dlerror();

    for (int i = 0; i < kEntities; ++i)
    {
        const ecs::Entity entity = world.create();
        ASSERT_EQ(world.add<LateA>(entity, {1}), ecs::EStatus::Ok);
        ASSERT_EQ(world.add<LateB>(entity, {1}), ecs::EStatus::Ok);
    }

    ASSERT_EQ(world.update(0.f), ecs::EStatus::Ok);
    const std::size_t first = g_changed;
    ASSERT_EQ(world.update(0.f), ecs::EStatus::Ok);
    const std::size_t second = g_changed;

    EXPECT_EQ(first, 0u);
    EXPECT_EQ(second, static_cast<std::size_t>(kEntities));
#endif
}

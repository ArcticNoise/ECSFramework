#include <ecs/ecs.hpp>

#include <gtest/gtest.h>

#include <vector>

namespace
{

    std::vector<const char*> g_order;

    struct MacroEarlySys
    {
        ECS_SYSTEM_NAME(MacroEarlySys);
        static constexpr ecs::EPhase phase = ecs::EPhase::Early;
        void update(ecs::SystemContext& ctx)
        {
            (void)ctx;
            g_order.push_back(ecs_name);
        }
    };

    struct MacroLateSys
    {
        ECS_SYSTEM(MacroLateSys, ecs::EPhase::Late);
        using DependsOn = ecs::DependsOn<MacroEarlySys>;
        void update(ecs::SystemContext& ctx)
        {
            (void)ctx;
            g_order.push_back(ecs_name);
        }
    };

} // namespace

TEST(Macros, SystemMacroRunsInLateAndDependsOn)
{
    g_order.clear();
    ecs::World w;
    ASSERT_EQ(w.register_system<MacroLateSys>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_system<MacroEarlySys>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);
    ASSERT_EQ(w.update(0.016f), ecs::EStatus::Ok);
    ASSERT_EQ(g_order.size(), 2u);
    EXPECT_STREQ(g_order[0], "MacroEarlySys");
    EXPECT_STREQ(g_order[1], "MacroLateSys");
}

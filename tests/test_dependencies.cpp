#include <ecs/system.hpp>
#include <ecs/world.hpp>

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace {

std::vector<const char*> g_order;

void log_name(const char* name) {
    g_order.push_back(name);
}

struct Prod {
    static constexpr const char* ecs_name = "ZProd";
    void update(ecs::SystemContext& ctx) {
        (void)ctx;
        log_name(ecs_name);
    }
};

struct Cons {
    static constexpr const char* ecs_name = "ACons";
    using DependsOn = ecs::DependsOn<Prod>;
    void update(ecs::SystemContext& ctx) {
        (void)ctx;
        log_name(ecs_name);
    }
};

struct DiamondA {
    static constexpr const char* ecs_name = "A";
    void update(ecs::SystemContext& ctx) {
        (void)ctx;
        log_name(ecs_name);
    }
};

struct DiamondC {
    static constexpr const char* ecs_name = "C";
    using DependsOn = ecs::DependsOn<DiamondA>;
    void update(ecs::SystemContext& ctx) {
        (void)ctx;
        log_name(ecs_name);
    }
};

struct DiamondD {
    static constexpr const char* ecs_name = "D";
    using DependsOn = ecs::DependsOn<DiamondA>;
    void update(ecs::SystemContext& ctx) {
        (void)ctx;
        log_name(ecs_name);
    }
};

struct DiamondE {
    static constexpr const char* ecs_name = "E";
    using DependsOn = ecs::DependsOn<DiamondC, DiamondD>;
    void update(ecs::SystemContext& ctx) {
        (void)ctx;
        log_name(ecs_name);
    }
};

struct CycleB;

struct CycleA {
    static constexpr const char* ecs_name = "A";
    using DependsOn = ecs::DependsOn<CycleB>;
    void update(ecs::SystemContext& ctx) { (void)ctx; }
};

struct CycleB {
    static constexpr const char* ecs_name = "B";
    using DependsOn = ecs::DependsOn<CycleA>;
    void update(ecs::SystemContext& ctx) { (void)ctx; }
};

struct ThreeC;

struct ThreeA {
    static constexpr const char* ecs_name = "A";
    using DependsOn = ecs::DependsOn<ThreeC>;
    void update(ecs::SystemContext& ctx) { (void)ctx; }
};

struct ThreeB {
    static constexpr const char* ecs_name = "B";
    using DependsOn = ecs::DependsOn<ThreeA>;
    void update(ecs::SystemContext& ctx) { (void)ctx; }
};

struct ThreeC {
    static constexpr const char* ecs_name = "C";
    using DependsOn = ecs::DependsOn<ThreeB>;
    void update(ecs::SystemContext& ctx) { (void)ctx; }
};

struct Loop {
    static constexpr const char* ecs_name = "Loop";
    using DependsOn = ecs::DependsOn<Loop>;
    void update(ecs::SystemContext& ctx) { (void)ctx; }
};

struct LateTarget {
    static constexpr ecs::Phase phase = ecs::Phase::Late;
    static constexpr const char* ecs_name = "LateTarget";
    void update(ecs::SystemContext& ctx) {
        (void)ctx;
        log_name(ecs_name);
    }
};

struct EarlyDep {
    static constexpr ecs::Phase phase = ecs::Phase::Early;
    static constexpr const char* ecs_name = "EarlyDep";
    using DependsOn = ecs::DependsOn<LateTarget>;
    void update(ecs::SystemContext& ctx) {
        (void)ctx;
        log_name(ecs_name);
    }
};

struct EarlyOk {
    static constexpr ecs::Phase phase = ecs::Phase::Early;
    static constexpr const char* ecs_name = "EarlyOk";
    void update(ecs::SystemContext& ctx) {
        (void)ctx;
        log_name(ecs_name);
    }
};

struct LateOk {
    static constexpr ecs::Phase phase = ecs::Phase::Late;
    static constexpr const char* ecs_name = "LateOk";
    using DependsOn = ecs::DependsOn<EarlyOk>;
    void update(ecs::SystemContext& ctx) {
        (void)ctx;
        log_name(ecs_name);
    }
};

struct Ghost {};

struct NeedsGhost {
    static constexpr const char* ecs_name = "NeedsGhost";
    using DependsOn = ecs::DependsOn<Ghost>;
    void update(ecs::SystemContext& ctx) { (void)ctx; }
};

} // namespace

TEST(Deps, ExplicitRunsBefore) {
    g_order.clear();
    ecs::World w;
    ASSERT_EQ(w.register_system<Cons>(), ecs::Status::Ok);
    ASSERT_EQ(w.register_system<Prod>(), ecs::Status::Ok);
    ASSERT_EQ(w.build(), ecs::Status::Ok);
    ASSERT_EQ(w.update(0.016f), ecs::Status::Ok);
    ASSERT_EQ(g_order.size(), 2u);
    EXPECT_STREQ(g_order[0], "ZProd");
    EXPECT_STREQ(g_order[1], "ACons");
}

TEST(Deps, DiamondNoCycle) {
    g_order.clear();
    ecs::World w;
    ASSERT_EQ(w.register_system<DiamondE>(), ecs::Status::Ok);
    ASSERT_EQ(w.register_system<DiamondD>(), ecs::Status::Ok);
    ASSERT_EQ(w.register_system<DiamondC>(), ecs::Status::Ok);
    ASSERT_EQ(w.register_system<DiamondA>(), ecs::Status::Ok);
    ASSERT_EQ(w.build(), ecs::Status::Ok);
    EXPECT_STREQ(w.last_error(), "");
    ASSERT_EQ(w.update(0.016f), ecs::Status::Ok);
    ASSERT_EQ(g_order.size(), 4u);
    EXPECT_STREQ(g_order[0], "A");
    EXPECT_STREQ(g_order[1], "C");
    EXPECT_STREQ(g_order[2], "D");
    EXPECT_STREQ(g_order[3], "E");
}

TEST(Deps, CycleTwo) {
    ecs::World w;
    ASSERT_EQ(w.register_system<CycleA>(), ecs::Status::Ok);
    ASSERT_EQ(w.register_system<CycleB>(), ecs::Status::Ok);
    EXPECT_EQ(w.build(), ecs::Status::CycleDetected);
    EXPECT_STREQ(w.last_error(), "A -> B -> A");
    EXPECT_EQ(w.update(0.016f), ecs::Status::CycleDetected);
}

TEST(Deps, CycleThree) {
    ecs::World w;
    ASSERT_EQ(w.register_system<ThreeA>(), ecs::Status::Ok);
    ASSERT_EQ(w.register_system<ThreeB>(), ecs::Status::Ok);
    ASSERT_EQ(w.register_system<ThreeC>(), ecs::Status::Ok);
    EXPECT_EQ(w.build(), ecs::Status::CycleDetected);
    ASSERT_NE(w.last_error(), nullptr);
    EXPECT_TRUE(std::string(w.last_error()).find("->") != std::string::npos);
    EXPECT_STREQ(w.last_error(), "A -> B -> C -> A");
}

TEST(Deps, SelfDependencyIsCycle) {
    ecs::World w;
    ASSERT_EQ(w.register_system<Loop>(), ecs::Status::Ok);
    EXPECT_EQ(w.build(), ecs::Status::CycleDetected);
    EXPECT_STREQ(w.last_error(), "Loop -> Loop");
}

TEST(Deps, EarlyDependsOnLateIsCycle) {
    ecs::World w;
    ASSERT_EQ(w.register_system<EarlyDep>(), ecs::Status::Ok);
    ASSERT_EQ(w.register_system<LateTarget>(), ecs::Status::Ok);
    EXPECT_EQ(w.build(), ecs::Status::CycleDetected);
    EXPECT_STREQ(w.last_error(), "EarlyDep -> LateTarget -> EarlyDep");
}

TEST(Deps, LateDependsOnEarlyOk) {
    g_order.clear();
    ecs::World w;
    ASSERT_EQ(w.register_system<LateOk>(), ecs::Status::Ok);
    ASSERT_EQ(w.register_system<EarlyOk>(), ecs::Status::Ok);
    ASSERT_EQ(w.build(), ecs::Status::Ok);
    EXPECT_STREQ(w.last_error(), "");
    ASSERT_EQ(w.update(0.016f), ecs::Status::Ok);
    ASSERT_EQ(g_order.size(), 2u);
    EXPECT_STREQ(g_order[0], "EarlyOk");
    EXPECT_STREQ(g_order[1], "LateOk");
}

TEST(Deps, UnregisteredDependsOnIsInvalidSystem) {
    ecs::World w;
    ASSERT_EQ(w.register_system<NeedsGhost>(), ecs::Status::Ok);
    EXPECT_EQ(w.build(), ecs::Status::InvalidSystem);
}

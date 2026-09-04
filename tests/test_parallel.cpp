#include <ecs/world.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

struct ParPosition {
    float x, y, z;
};
ECS_COMPONENT(ParPosition);

struct ParVelocity {
    float x, y, z;
};
ECS_COMPONENT(ParVelocity);

namespace {

struct PosWriter {
    static constexpr const char* ecs_name = "PosWriter";
    using Writes = ecs::Writes<ParPosition>;
    void update(ecs::SystemContext& ctx) {
        ctx.each([&](ecs::Entity, ParPosition& p) { p.x += 1.f; });
    }
};

struct VelWriter {
    static constexpr const char* ecs_name = "VelWriter";
    using Writes = ecs::Writes<ParVelocity>;
    void update(ecs::SystemContext& ctx) {
        ctx.each([&](ecs::Entity, ParVelocity& v) { v.x += 2.f; });
    }
};

std::uint64_t run_independent(const ecs::WorldConfig& cfg) {
    ecs::World w(cfg);
    static_cast<void>(w.register_component<ParPosition>());
    static_cast<void>(w.register_component<ParVelocity>());
    static_cast<void>(w.register_system<PosWriter>());
    static_cast<void>(w.register_system<VelWriter>());
    static_cast<void>(w.build());
    for (int i = 0; i < 1000; ++i) {
        const ecs::Entity e = w.create();
        static_cast<void>(w.add<ParPosition>(e, {static_cast<float>(i), 0.f, 0.f}));
        static_cast<void>(w.add<ParVelocity>(e, {static_cast<float>(i), 1.f, 0.f}));
    }
    static_cast<void>(w.update(0.016f));
    return w.state_hash();
}

std::vector<int> g_writer_log;

struct WriterA {
    static constexpr const char* ecs_name = "WriterA";
    using Writes = ecs::Writes<ParPosition>;
    void update(ecs::SystemContext& ctx) {
        g_writer_log.push_back(0);
        ctx.each([&](ecs::Entity, ParPosition& p) { p.x += 1.f; });
    }
};

struct WriterB {
    static constexpr const char* ecs_name = "WriterB";
    using Writes = ecs::Writes<ParPosition>;
    void update(ecs::SystemContext& ctx) {
        g_writer_log.push_back(1);
        ctx.each([&](ecs::Entity, ParPosition& p) { p.x *= 10.f; });
    }
};

} // namespace

TEST(Parallel, IndependentSystemsSameHash1AndNThreads) {
    ecs::WorldConfig c1{};
    c1.thread_count = 1;
    ecs::WorldConfig c8{};
    c8.thread_count = 8;
    const auto h1 = run_independent(c1);
    const auto h8 = run_independent(c8);
    EXPECT_EQ(h1, h8);
}

TEST(Parallel, RepeatedRunsIdentical) {
    ecs::WorldConfig cfg{};
    cfg.thread_count = 4;
    const auto first = run_independent(cfg);
    for (int i = 0; i < 19; ++i) {
        EXPECT_EQ(run_independent(cfg), first);
    }
}

TEST(Parallel, ConflictingWritersSerializedBySystemId) {
    g_writer_log.clear();
    ecs::WorldConfig cfg{};
    cfg.thread_count = 8;
    ecs::World w(cfg);
    ASSERT_EQ(w.register_component<ParPosition>(), ecs::Status::Ok);
    ASSERT_EQ(w.register_system<WriterB>(), ecs::Status::Ok);
    ASSERT_EQ(w.register_system<WriterA>(), ecs::Status::Ok);
    ASSERT_EQ(w.build(), ecs::Status::Ok);
    ASSERT_TRUE(w.system_id<WriterA>().has_value());
    ASSERT_TRUE(w.system_id<WriterB>().has_value());
    EXPECT_LT(w.system_id<WriterA>().value(), w.system_id<WriterB>().value());

    const ecs::Entity e = w.create();
    ASSERT_EQ(w.add<ParPosition>(e, {1.f, 0.f, 0.f}), ecs::Status::Ok);
    ASSERT_EQ(w.update(0.016f), ecs::Status::Ok);

    ASSERT_EQ(g_writer_log.size(), 2u);
    EXPECT_EQ(g_writer_log[0], 0);
    EXPECT_EQ(g_writer_log[1], 1);
    ASSERT_NE(w.get<ParPosition>(e), nullptr);
    EXPECT_FLOAT_EQ(w.get<ParPosition>(e)->x, 20.f);
}

TEST(Parallel, StrictUnspecifiedConflictFailsBuild) {
    ecs::WorldConfig cfg{};
    cfg.strict_unspecified_conflicts = true;
    ecs::World w(cfg);
    ASSERT_EQ(w.register_component<ParPosition>(), ecs::Status::Ok);
    ASSERT_EQ(w.register_system<WriterB>(), ecs::Status::Ok);
    ASSERT_EQ(w.register_system<WriterA>(), ecs::Status::Ok);
    EXPECT_EQ(w.build(), ecs::Status::AccessConflict);
    ASSERT_NE(w.last_error(), nullptr);
    const std::string msg{w.last_error()};
    EXPECT_NE(msg.find("WriterA"), std::string::npos);
    EXPECT_NE(msg.find("WriterB"), std::string::npos);
    EXPECT_NE(msg.find("ParPosition"), std::string::npos);
}

TEST(StateHash, EmptyWorldStable) {
    ecs::World a;
    ecs::World b;
    ASSERT_EQ(a.build(), ecs::Status::Ok);
    ASSERT_EQ(b.build(), ecs::Status::Ok);
    EXPECT_EQ(a.state_hash(), b.state_hash());
    EXPECT_EQ(a.state_hash(), a.state_hash());
}

TEST(StateHash, ComponentBytesChangeHash) {
    ecs::World a;
    ecs::World b;
    ecs::World c;
    ASSERT_EQ(a.register_component<ParPosition>(), ecs::Status::Ok);
    ASSERT_EQ(b.register_component<ParPosition>(), ecs::Status::Ok);
    ASSERT_EQ(c.register_component<ParPosition>(), ecs::Status::Ok);
    ASSERT_EQ(a.build(), ecs::Status::Ok);
    ASSERT_EQ(b.build(), ecs::Status::Ok);
    ASSERT_EQ(c.build(), ecs::Status::Ok);

    const ecs::Entity ea = a.create();
    const ecs::Entity eb = b.create();
    const ecs::Entity ec = c.create();
    ASSERT_EQ(a.add<ParPosition>(ea, {1.f, 2.f, 3.f}), ecs::Status::Ok);
    ASSERT_EQ(b.add<ParPosition>(eb, {1.f, 2.f, 3.f}), ecs::Status::Ok);
    ASSERT_EQ(c.add<ParPosition>(ec, {1.f, 2.f, 4.f}), ecs::Status::Ok);

    EXPECT_EQ(a.state_hash(), b.state_hash());
    EXPECT_NE(a.state_hash(), c.state_hash());
}

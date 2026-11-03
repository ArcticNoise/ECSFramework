#include <ecs/World.hpp>
#include <ecs/macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

struct BenchPosition
{
    float x;
    float y;
    float z;
};
ECS_COMPONENT(BenchPosition);

struct BenchVelocity
{
    float x;
    float y;
    float z;
};
ECS_COMPONENT(BenchVelocity);

struct BenchHealth
{
    int value;
};
ECS_COMPONENT(BenchHealth);

struct BenchHit
{
    int damage;
};
ECS_COMPONENT_ONEFRAME(BenchHit);

namespace
{
    constexpr int kRuns = 9;
    constexpr int kQueryEntities = 1000000;
    constexpr int kStructuralEntities = 100000;
    constexpr int kOneFrameEntities = 250000;

    template <typename Fn>
    [[nodiscard]] long long median_ns(Fn&& fn)
    {
        fn();
        std::vector<long long> samples;
        samples.reserve(static_cast<std::size_t>(kRuns));

        for (int i = 0; i < kRuns; ++i)
        {
            const auto t0 = std::chrono::steady_clock::now();
            fn();
            const auto t1 = std::chrono::steady_clock::now();
            samples.push_back(
                std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
        }

        std::sort(samples.begin(), samples.end());
        return samples[static_cast<std::size_t>(kRuns / 2)];
    }

    [[nodiscard]] ecs::World make_world()
    {
        ecs::WorldConfig cfg{};
        cfg.thread_count = 1;
        ecs::World world{cfg};
        return world;
    }

    void bench_query()
    {
        ecs::World world = make_world();
        static_cast<void>(world.register_component<BenchPosition>());
        static_cast<void>(world.register_component<BenchVelocity>());
        static_cast<void>(world.register_component<BenchHealth>());
        static_cast<void>(world.build());

        for (int i = 0; i < kQueryEntities; ++i)
        {
            const ecs::Entity entity = world.create();
            static_cast<void>(world.add<BenchPosition>(entity, {static_cast<float>(i), 1.f, 2.f}));
            static_cast<void>(world.add<BenchVelocity>(entity, {0.5f, 0.25f, 0.125f}));
            static_cast<void>(world.add<BenchHealth>(entity, {i}));
        }

        const long long ns = median_ns(
            [&]()
            {
                world.query<BenchPosition, const BenchVelocity, const BenchHealth>().each(
                    [](ecs::Entity,
                       BenchPosition& position,
                       const BenchVelocity& velocity,
                       const BenchHealth& health)
                    {
                        position.x += velocity.x;
                        position.y += velocity.y;
                        position.z += static_cast<float>(health.value & 1);
                    });
            });

        const ecs::Entity first{1, 0};
        const BenchPosition* sample = world.get<BenchPosition>(first);
        const float checksum = sample != nullptr ? sample->x : 0.f;
        std::cout << "query_1m_median_ns " << ns << " checksum " << checksum << '\n';
    }

    void bench_structural()
    {
        ecs::World world = make_world();
        static_cast<void>(world.register_component<BenchPosition>());
        static_cast<void>(world.register_component<BenchVelocity>());
        static_cast<void>(world.build());
        std::vector<ecs::Entity> entities;
        entities.reserve(static_cast<std::size_t>(kStructuralEntities));

        for (int i = 0; i < kStructuralEntities; ++i)
        {
            const ecs::Entity entity = world.create();
            static_cast<void>(world.add<BenchPosition>(entity, {1.f, 2.f, 3.f}));
            entities.push_back(entity);
        }

        const long long ns = median_ns(
            [&]()
            {
                for (ecs::Entity entity : entities)
                {
                    static_cast<void>(world.add<BenchVelocity>(entity, {1.f, 0.f, 0.f}));
                }

                for (ecs::Entity entity : entities)
                {
                    static_cast<void>(world.remove<BenchVelocity>(entity));
                }
            });

        std::cout << "structural_100k_median_ns " << ns << " living " << world.living_count()
                  << '\n';
    }

    void bench_one_frame()
    {
        ecs::World world = make_world();
        static_cast<void>(world.register_component<BenchPosition>());
        static_cast<void>(world.register_component<BenchHit>());
        static_cast<void>(world.build());
        std::vector<ecs::Entity> entities;
        entities.reserve(static_cast<std::size_t>(kOneFrameEntities));

        for (int i = 0; i < kOneFrameEntities; ++i)
        {
            const ecs::Entity entity = world.create();
            static_cast<void>(world.add<BenchPosition>(entity, {static_cast<float>(i), 0.f, 0.f}));
            static_cast<void>(world.add<BenchHit>(entity, {i}));
            entities.push_back(entity);
        }

        auto restore = [&]()
        {
            for (int i = 0; i < kOneFrameEntities; ++i)
            {
                static_cast<void>(world.add<BenchHit>(entities[static_cast<std::size_t>(i)], {i}));
            }
        };

        static_cast<void>(world.update(0.016f));
        restore();
        std::vector<long long> samples;
        samples.reserve(static_cast<std::size_t>(kRuns));

        for (int run = 0; run < kRuns; ++run)
        {
            const auto t0 = std::chrono::steady_clock::now();
            const ecs::EStatus status = world.update(0.016f);
            const auto t1 = std::chrono::steady_clock::now();
            samples.push_back(
                std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
            static_cast<void>(status);

            if (run + 1 < kRuns)
            {
                restore();
            }
        }

        std::sort(samples.begin(), samples.end());
        const long long ns = samples[static_cast<std::size_t>(kRuns / 2)];
        const ecs::Entity first = entities.front();
        const bool stripped = !world.has<BenchHit>(first) && world.has<BenchPosition>(first);
        std::cout << "oneframe_250k_median_ns " << ns << " stripped " << (stripped ? 1 : 0) << '\n';
    }
} // namespace

int main()
{
    std::cout << "runs " << kRuns << '\n';
    bench_query();
    bench_structural();
    bench_one_frame();
    return 0;
}

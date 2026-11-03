#include <ecs/ecs.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <string>
#include <utility>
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

namespace
{
    constexpr std::uint32_t kEntities = 100000;
    constexpr int kRounds = 8;

    struct Case
    {
        const char* name = "";
        double (*run)() = nullptr;
    };

    ecs::World make_plain()
    {
        ecs::World world;
        world.register_component<BenchPosition>();
        world.register_component<BenchVelocity>();
        world.build();

        for (std::uint32_t i = 0; i < kEntities; ++i)
        {
            const ecs::Entity entity = world.create();
            static_cast<void>(world.add<BenchPosition>(entity, {static_cast<float>(i), 1.f, 2.f}));
        }

        return world;
    }

    ecs::World make_pair()
    {
        ecs::World world;
        world.register_component<BenchPosition>();
        world.register_component<BenchVelocity>();
        world.build();

        for (std::uint32_t i = 0; i < kEntities; ++i)
        {
            const ecs::Entity entity = world.create();
            static_cast<void>(world.add<BenchPosition>(entity, {static_cast<float>(i), 1.f, 2.f}));
            static_cast<void>(world.add<BenchVelocity>(entity, {0.5f, 0.25f, 0.125f}));
        }

        return world;
    }

    ecs::World make_changed()
    {
        ecs::World world;
        world.register_component<BenchPosition>();
        world.register_component<BenchVelocity>();
        world.build();

        for (std::uint32_t i = 0; i < kEntities; ++i)
        {
            const ecs::Entity entity = world.create();
            static_cast<void>(world.add<BenchPosition>(entity, {static_cast<float>(i), 1.f, 2.f}));

            if (i % 2 == 0)
            {
                static_cast<void>(
                    world.set<BenchPosition>(entity, {static_cast<float>(i) + 1.f, 1.f, 2.f}));
            }
        }

        return world;
    }

    ecs::World make_optional()
    {
        ecs::World world;
        world.register_component<BenchPosition>();
        world.register_component<BenchVelocity>();
        world.build();

        for (std::uint32_t i = 0; i < kEntities; ++i)
        {
            const ecs::Entity entity = world.create();
            static_cast<void>(world.add<BenchPosition>(entity, {static_cast<float>(i), 1.f, 2.f}));

            if (i % 2 == 0)
            {
                static_cast<void>(world.add<BenchVelocity>(entity, {0.5f, 0.25f, 0.125f}));
            }
        }

        return world;
    }

    double bench_plain_write()
    {
        static ecs::World world = make_plain();
        std::uint64_t sink = 0;
        world.query<BenchPosition>().each(
            [&](ecs::Entity, BenchPosition& position)
            {
                position.x += 1.f;
                sink += static_cast<std::uint64_t>(position.x);
            });
        return static_cast<double>(sink);
    }

    double bench_plain_read()
    {
        static ecs::World world = make_plain();
        std::uint64_t sink = 0;
        world.query<const BenchPosition>().each(
            [&](ecs::Entity, const BenchPosition& position)
            {
                sink += static_cast<std::uint64_t>(position.x);
            });
        return static_cast<double>(sink);
    }

    double bench_pair_rw()
    {
        static ecs::World world = make_pair();
        std::uint64_t sink = 0;
        world.query<BenchPosition, const BenchVelocity>().each(
            [&](ecs::Entity, BenchPosition& position, const BenchVelocity& velocity)
            {
                position.x += velocity.x;
                sink += static_cast<std::uint64_t>(position.x + velocity.y);
            });
        return static_cast<double>(sink);
    }

    double bench_changed()
    {
        static ecs::World world = make_changed();
        std::uint64_t sink = 0;
        world.query<ecs::Changed<BenchPosition>>().each(
            [&](ecs::Entity, BenchPosition& position)
            {
                position.x += 1.f;
                sink += static_cast<std::uint64_t>(position.x);
            });
        return static_cast<double>(sink);
    }

    double bench_optional()
    {
        static ecs::World world = make_optional();
        std::uint64_t sink = 0;
        world.query<BenchPosition, ecs::Optional<const BenchVelocity>>().each(
            [&](ecs::Entity, BenchPosition& position, const BenchVelocity* velocity)
            {
                if (velocity != nullptr)
                {
                    position.x += velocity->x;
                }

                sink += static_cast<std::uint64_t>(position.x);
            });
        return static_cast<double>(sink);
    }

    [[nodiscard]] double median_of(std::vector<double> values)
    {
        std::sort(values.begin(), values.end());
        const std::size_t n = values.size();
        const std::size_t mid = n / 2;

        if (n % 2 == 0)
        {
            return (values[mid - 1] + values[mid]) * 0.5;
        }

        return values[mid];
    }
} // namespace

int main()
{
    const Case cases[] = {
        {"plain_write", &bench_plain_write},
        {"plain_read", &bench_plain_read},
        {"pair_rw", &bench_pair_rw},
        {"changed", &bench_changed},
        {"optional", &bench_optional},
    };

    for (int warm = 0; warm < 2; ++warm)
    {
        for (const Case& item : cases)
        {
            static_cast<void>(item.run());
        }
    }

    std::vector<std::vector<double>> samples(std::size(cases));
    std::vector<double> checksums(std::size(cases), 0.0);

    for (int round = 0; round < kRounds; ++round)
    {
        for (std::size_t i = 0; i < std::size(cases); ++i)
        {
            const auto start = std::chrono::steady_clock::now();
            checksums[i] = cases[i].run();
            const auto stop = std::chrono::steady_clock::now();
            const std::chrono::duration<double, std::nano> elapsed = stop - start;
            samples[i].push_back(elapsed.count());
        }
    }

    std::cout << "entities=" << kEntities << " rounds=" << kRounds << " interleaved=1\n";

    for (std::size_t i = 0; i < std::size(cases); ++i)
    {
        const double med = median_of(samples[i]);
        const auto [lo, hi] = std::minmax_element(samples[i].begin(), samples[i].end());
        std::cout << "case=" << cases[i].name << " median_ns=" << med << " min_ns=" << *lo
                  << " max_ns=" << *hi << " checksum=" << checksums[i] << '\n';
    }

    return 0;
}

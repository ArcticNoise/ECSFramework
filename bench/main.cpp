#include <ecs/Changed.hpp>
#include <ecs/DependsOn.hpp>
#include <ecs/EPhase.hpp>
#include <ecs/Optional.hpp>
#include <ecs/SystemContext.hpp>
#include <ecs/World.hpp>
#include <ecs/Writes.hpp>
#include <ecs/macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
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

struct BenchNote
{
    int value;
};
ECS_MESSAGE(BenchNote);

#if defined(ECS_BENCH_FEATURES)
struct BenchLink
{
};
ECS_RELATION(BenchLink);

struct BenchChild
{
};
ECS_RELATION_CHILD(BenchChild);
#endif

struct BenchDelta
{
    float x;
    float y;
    float z;
};
ECS_COMPONENT(BenchDelta);

struct BenchTag
{
    int value;
};
ECS_COMPONENT(BenchTag);

struct BenchMarkA
{
};
ECS_COMPONENT(BenchMarkA);

struct BenchMarkB
{
};
ECS_COMPONENT(BenchMarkB);

struct BenchMarkC
{
};
ECS_COMPONENT(BenchMarkC);

struct BenchMarkD
{
};
ECS_COMPONENT(BenchMarkD);

struct BenchQueryChild
{
};
ECS_RELATION(BenchQueryChild);

#if defined(ECS_BENCH_FEATURES)
struct BenchPendPos
{
    int value;
};
ECS_COMPONENT(BenchPendPos);

int g_cross_n = 0;
std::vector<ecs::Entity> g_cross_ids;

struct BenchPendSpawn
{
    static constexpr const char* ecs_name = "BenchPendSpawn";
    static constexpr ecs::EPhase phase = ecs::EPhase::Early;
    using Writes = ecs::Writes<BenchPendPos>;

    void update(ecs::SystemContext& ctx)
    {
        g_cross_ids.clear();

        for (int i = 0; i < g_cross_n; ++i)
        {
            g_cross_ids.push_back(ctx.create());
        }
    }
};

struct BenchPendUse
{
    static constexpr const char* ecs_name = "BenchPendUse";
    static constexpr ecs::EPhase phase = ecs::EPhase::Update;
    using Writes = ecs::Writes<BenchPendPos>;
    using DependsOn = ecs::DependsOn<BenchPendSpawn>;

    void update(ecs::SystemContext& ctx)
    {
        for (ecs::Entity entity : g_cross_ids)
        {
            static_cast<void>(ctx.add(entity, BenchPendPos{1}));
        }
    }
};
#endif

namespace
{
    constexpr int kRounds = 10;
    constexpr int kQueryEntities = 1000000;
    constexpr int kStructuralEntities = 100000;
    constexpr int kOneFrameEntities = 250000;
    constexpr int kMessageCount = 250000;
    constexpr int kPlainEntities = 100000;

    struct Sample
    {
        std::vector<long long> ns;
    };

    [[nodiscard]] long long median_of(std::vector<long long> values)
    {
        std::sort(values.begin(), values.end());
        const std::size_t n = values.size();
        const std::size_t mid = n / 2;

        if ((n % 2) == 0)
        {
            return (values[mid - 1] + values[mid]) / 2;
        }

        return values[mid];
    }

    [[nodiscard]] bool selected(const char* name)
    {
        const char* filter = std::getenv("ECS_BENCH_FILTER");

        if (filter == nullptr || filter[0] == '\0')
        {
            return true;
        }

        return std::strstr(name, filter) != nullptr;
    }

    [[nodiscard]] ecs::World make_world()
    {
        ecs::WorldConfig cfg{};
        cfg.thread_count = 1;
        ecs::World world{cfg};
        return world;
    }

    struct Case
    {
        const char* name = "";
        void (*prepare)() = nullptr;
        void (*run)() = nullptr;
    };

    ecs::World* g_query = nullptr;
    ecs::World* g_parallel = nullptr;
    ecs::World* g_column = nullptr;
    ecs::World* g_structural = nullptr;
    std::vector<ecs::Entity>* g_structural_entities = nullptr;
#if defined(ECS_BENCH_FEATURES)
    ecs::World* g_playback = nullptr;
#endif
    ecs::World* g_span = nullptr;
    std::vector<ecs::Entity>* g_span_entities = nullptr;
    ecs::World* g_oneframe = nullptr;
    std::vector<ecs::Entity>* g_oneframe_entities = nullptr;
    ecs::World* g_messages = nullptr;
    ecs::World* g_plain = nullptr;
    ecs::World* g_pair = nullptr;
    ecs::World* g_changed = nullptr;
    ecs::World* g_changed_sparse = nullptr;
    double g_changed_sparse_sum = 0;
    double g_plain_read_sum = 0;
    ecs::World* g_optional = nullptr;
    ecs::World* g_tags = nullptr;
    std::vector<ecs::Entity>* g_tag_entities = nullptr;
    int g_tag_errors = 0;
    int g_tag_saw = 0;

    void prepare_query()
    {
    }

    void run_query()
    {
        g_query->query<BenchPosition, const BenchVelocity, const BenchHealth>().each(
            [](ecs::Entity,
               BenchPosition& position,
               const BenchVelocity& velocity,
               const BenchHealth& health)
            {
                position.x += velocity.x;
                position.y += velocity.y;
                position.z += static_cast<float>(health.value & 1);
            });
    }

    // Built after the other cases are timed so those rows are not resident during them.
    void prepare_parallel()
    {
        if (g_parallel != nullptr)
        {
            return;
        }

        ecs::WorldConfig cfg{};
        cfg.thread_count = 0;
        static ecs::World parallel{cfg};
        static_cast<void>(parallel.register_component<BenchPosition>());
        static_cast<void>(parallel.register_component<BenchVelocity>());
        static_cast<void>(parallel.register_component<BenchHealth>());
        static_cast<void>(parallel.build());

        for (int i = 0; i < kQueryEntities; ++i)
        {
            const ecs::Entity entity = parallel.create();
            static_cast<void>(
                parallel.add<BenchPosition>(entity, {static_cast<float>(i), 1.f, 2.f}));
            static_cast<void>(parallel.add<BenchVelocity>(entity, {0.5f, 0.25f, 0.125f}));
            static_cast<void>(parallel.add<BenchHealth>(entity, {i}));
        }

        g_parallel = &parallel;
    }

    void run_parallel_each()
    {
        g_parallel->query<BenchPosition, const BenchVelocity, const BenchHealth>().parallel_each(
            [](ecs::Entity,
               BenchPosition& position,
               const BenchVelocity& velocity,
               const BenchHealth& health)
            {
                position.x += velocity.x;
                position.y += velocity.y;
                position.z += static_cast<float>(health.value & 1);
            });
    }

    void run_column_span()
    {
        g_column->query<BenchPosition, const BenchVelocity, const BenchHealth>().each_chunk(
            [](std::uint32_t count,
               ecs::ColumnSpan<BenchPosition> position,
               ecs::ColumnSpan<const BenchVelocity> velocity,
               ecs::ColumnSpan<const BenchHealth> health)
            {
                for (std::uint32_t i = 0; i < count; ++i)
                {
                    position[i].x += velocity[i].x;
                    position[i].y += velocity[i].y;
                    position[i].z += static_cast<float>(health[i].value & 1);
                }
            });
    }

    void prepare_structural()
    {
    }

#if defined(ECS_BENCH_FEATURES)
    void prepare_playback()
    {
    }

    void run_playback()
    {
        g_playback->query<const BenchPosition>().each(
            [](ecs::Entity entity, const BenchPosition&)
            {
                static_cast<void>(g_playback->add<BenchVelocity>(entity, {1.f, 0.f, 0.f}));
            });
        g_playback->query<const BenchVelocity>().each(
            [](ecs::Entity entity, const BenchVelocity&)
            {
                static_cast<void>(g_playback->remove<BenchVelocity>(entity));
            });
    }

    ecs::World* g_pending = nullptr;
    std::vector<ecs::Entity> g_pending_made;

    void prepare_pending()
    {
        if (g_pending == nullptr)
        {
            static ecs::World world = []
            {
                ecs::World made = make_world();
                static_cast<void>(made.register_component<BenchPosition>());
                static_cast<void>(made.register_component<BenchVelocity>());
                static_cast<void>(made.build());
                const ecs::Entity seed = made.create();
                static_cast<void>(made.add<BenchPosition>(seed, {1.f, 0.f, 0.f}));
                return made;
            }();
            g_pending = &world;
        }

        for (ecs::Entity entity : g_pending_made)
        {
            static_cast<void>(g_pending->destroy(entity));
        }

        g_pending_made.clear();
    }

    void run_pending_targets(int count)
    {
        g_pending_made.clear();
        g_pending_made.reserve(static_cast<std::size_t>(count));
        g_pending->query<const BenchPosition>().each(
            [&](ecs::Entity, const BenchPosition&)
            {
                for (int i = 0; i < count; ++i)
                {
                    const ecs::Entity entity = g_pending->create();
                    g_pending_made.push_back(entity);
                    static_cast<void>(g_pending->add<BenchVelocity>(entity, {1.f, 0.f, 0.f}));
                }
            });
    }

    void run_pending_10k()
    {
        run_pending_targets(10000);
    }

    void run_pending_20k()
    {
        run_pending_targets(20000);
    }

    void run_pending_40k()
    {
        run_pending_targets(40000);
    }

    void run_pending_80k()
    {
        run_pending_targets(80000);
    }

    ecs::World* g_world_destroy = nullptr;
    std::vector<ecs::Entity> g_world_destroy_ids;
    ecs::World* g_world_cross = nullptr;

    void create_deferred(ecs::World& world, int count, std::vector<ecs::Entity>& out)
    {
        out.clear();
        out.reserve(static_cast<std::size_t>(count));

        if (world.living_count() == 0)
        {
            const ecs::Entity seed = world.create();
            static_cast<void>(world.add<BenchPosition>(seed, {1.f, 0.f, 0.f}));
        }

        world.query<const BenchPosition>().each(
            [&](ecs::Entity, const BenchPosition&)
            {
                for (int i = 0; i < count; ++i)
                {
                    out.push_back(world.create());
                }
            });
    }

    void prepare_world_destroy()
    {
        if (g_world_destroy == nullptr)
        {
            static ecs::World world = []
            {
                ecs::World made = make_world();
                static_cast<void>(made.register_component<BenchPosition>());
                static_cast<void>(made.build());
                return made;
            }();
            g_world_destroy = &world;
        }
    }

    void prepare_world_destroy_n(int count)
    {
        prepare_world_destroy();

        for (ecs::Entity entity : g_world_destroy_ids)
        {
            static_cast<void>(g_world_destroy->destroy(entity));
        }

        create_deferred(*g_world_destroy, count, g_world_destroy_ids);
    }

    void run_world_destroy()
    {
        for (ecs::Entity entity : g_world_destroy_ids)
        {
            static_cast<void>(g_world_destroy->destroy(entity));
        }

        g_world_destroy_ids.clear();
    }

    void prepare_world_cross()
    {
        if (g_world_cross != nullptr)
        {
            return;
        }

        static ecs::World world = []
        {
            ecs::World made = make_world();
            static_cast<void>(made.register_component<BenchPendPos>());
            static_cast<void>(made.register_system<BenchPendSpawn>());
            static_cast<void>(made.register_system<BenchPendUse>());
            static_cast<void>(made.build());
            return made;
        }();
        g_world_cross = &world;
    }

    void prepare_world_cross_n(int count)
    {
        prepare_world_cross();

        for (ecs::Entity entity : g_cross_ids)
        {
            static_cast<void>(g_world_cross->destroy(entity));
        }

        g_cross_ids.clear();
        g_cross_n = count;
    }

    void run_world_cross()
    {
        static_cast<void>(g_world_cross->update(0.016f));
    }

    void prepare_destroy_10k()
    {
        prepare_world_destroy_n(10000);
    }

    void prepare_destroy_20k()
    {
        prepare_world_destroy_n(20000);
    }

    void prepare_destroy_40k()
    {
        prepare_world_destroy_n(40000);
    }

    void prepare_destroy_80k()
    {
        prepare_world_destroy_n(80000);
    }

    void prepare_cross_10k()
    {
        prepare_world_cross_n(10000);
    }

    void prepare_cross_20k()
    {
        prepare_world_cross_n(20000);
    }

    void prepare_cross_40k()
    {
        prepare_world_cross_n(40000);
    }

    void prepare_cross_80k()
    {
        prepare_world_cross_n(80000);
    }
#endif

    void run_structural()
    {
        for (ecs::Entity entity : *g_structural_entities)
        {
            static_cast<void>(g_structural->add<BenchVelocity>(entity, {1.f, 0.f, 0.f}));
        }

        for (ecs::Entity entity : *g_structural_entities)
        {
            static_cast<void>(g_structural->remove<BenchVelocity>(entity));
        }
    }

    void prepare_span()
    {
    }

    void run_span_batch()
    {
        for (ecs::Entity entity : *g_span_entities)
        {
            static_cast<void>(
                g_span->add<BenchVelocity, BenchHealth, BenchDelta, BenchTag>(entity,
                                                                              {1.f, 0.f, 0.f},
                                                                              {1},
                                                                              {0.25f, 0.5f, 0.75f},
                                                                              {7}));
        }

        for (ecs::Entity entity : *g_span_entities)
        {
            static_cast<void>(
                g_span->remove<BenchVelocity, BenchHealth, BenchDelta, BenchTag>(entity));
        }
    }

    void run_span_singles()
    {
        for (ecs::Entity entity : *g_span_entities)
        {
            static_cast<void>(g_span->add<BenchVelocity>(entity, {1.f, 0.f, 0.f}));
            static_cast<void>(g_span->add<BenchHealth>(entity, {1}));
            static_cast<void>(g_span->add<BenchDelta>(entity, {0.25f, 0.5f, 0.75f}));
            static_cast<void>(g_span->add<BenchTag>(entity, {7}));
        }

        for (ecs::Entity entity : *g_span_entities)
        {
            static_cast<void>(g_span->remove<BenchVelocity>(entity));
            static_cast<void>(g_span->remove<BenchHealth>(entity));
            static_cast<void>(g_span->remove<BenchDelta>(entity));
            static_cast<void>(g_span->remove<BenchTag>(entity));
        }
    }

    void prepare_oneframe()
    {
        for (int i = 0; i < kOneFrameEntities; ++i)
        {
            static_cast<void>(
                g_oneframe->add<BenchHit>((*g_oneframe_entities)[static_cast<std::size_t>(i)],
                                          {i}));
        }
    }

    void run_oneframe()
    {
        static_cast<void>(g_oneframe->update(0.016f));
    }

    void prepare_messages()
    {
        static_cast<void>(g_messages->update(0.016f));
    }

    void run_messages()
    {
        for (int i = 0; i < kMessageCount; ++i)
        {
            static_cast<void>(g_messages->emit<BenchNote>({i}));
        }

        volatile int sink = 0;
        g_messages->each_message<BenchNote>(
            [&](const BenchNote& note)
            {
                sink = sink + note.value;
            });
        static_cast<void>(sink);
    }

    void setup()
    {
        static ecs::World query = make_world();
        static_cast<void>(query.register_component<BenchPosition>());
        static_cast<void>(query.register_component<BenchVelocity>());
        static_cast<void>(query.register_component<BenchHealth>());
        static_cast<void>(query.build());

        for (int i = 0; i < kQueryEntities; ++i)
        {
            const ecs::Entity entity = query.create();
            static_cast<void>(query.add<BenchPosition>(entity, {static_cast<float>(i), 1.f, 2.f}));
            static_cast<void>(query.add<BenchVelocity>(entity, {0.5f, 0.25f, 0.125f}));
            static_cast<void>(query.add<BenchHealth>(entity, {i}));
        }

        g_query = &query;

        static ecs::World column = make_world();
        static_cast<void>(column.register_component<BenchPosition>());
        static_cast<void>(column.register_component<BenchVelocity>());
        static_cast<void>(column.register_component<BenchHealth>());
        static_cast<void>(column.build());

        for (int i = 0; i < kQueryEntities; ++i)
        {
            const ecs::Entity entity = column.create();
            static_cast<void>(column.add<BenchPosition>(entity, {static_cast<float>(i), 1.f, 2.f}));
            static_cast<void>(column.add<BenchVelocity>(entity, {0.5f, 0.25f, 0.125f}));
            static_cast<void>(column.add<BenchHealth>(entity, {i}));
        }

        g_column = &column;

        static ecs::World structural = make_world();
        static_cast<void>(structural.register_component<BenchPosition>());
        static_cast<void>(structural.register_component<BenchVelocity>());
        static_cast<void>(structural.build());
        static std::vector<ecs::Entity> structural_entities;
        structural_entities.reserve(static_cast<std::size_t>(kStructuralEntities));

        for (int i = 0; i < kStructuralEntities; ++i)
        {
            const ecs::Entity entity = structural.create();
            static_cast<void>(structural.add<BenchPosition>(entity, {1.f, 2.f, 3.f}));
            structural_entities.push_back(entity);
        }

        g_structural = &structural;
        g_structural_entities = &structural_entities;

#if defined(ECS_BENCH_FEATURES)
        static ecs::World playback = make_world();
        static_cast<void>(playback.register_component<BenchPosition>());
        static_cast<void>(playback.register_component<BenchVelocity>());
        static_cast<void>(playback.build());

        for (int i = 0; i < kStructuralEntities; ++i)
        {
            const ecs::Entity entity = playback.create();
            static_cast<void>(playback.add<BenchPosition>(entity, {1.f, 2.f, 3.f}));
        }

        g_playback = &playback;
#endif

        static ecs::World span = make_world();
        static_cast<void>(span.register_component<BenchPosition>());
        static_cast<void>(span.register_component<BenchVelocity>());
        static_cast<void>(span.register_component<BenchHealth>());
        static_cast<void>(span.register_component<BenchDelta>());
        static_cast<void>(span.register_component<BenchTag>());
        static_cast<void>(span.build());
        static std::vector<ecs::Entity> span_entities;
        span_entities.reserve(static_cast<std::size_t>(kStructuralEntities));

        for (int i = 0; i < kStructuralEntities; ++i)
        {
            const ecs::Entity entity = span.create();
            static_cast<void>(span.add<BenchPosition>(entity, {1.f, 2.f, 3.f}));
            span_entities.push_back(entity);
        }

        g_span = &span;
        g_span_entities = &span_entities;

        static ecs::World oneframe = make_world();
        static_cast<void>(oneframe.register_component<BenchPosition>());
        static_cast<void>(oneframe.register_component<BenchHit>());
        static_cast<void>(oneframe.build());
        static std::vector<ecs::Entity> oneframe_entities;
        oneframe_entities.reserve(static_cast<std::size_t>(kOneFrameEntities));

        for (int i = 0; i < kOneFrameEntities; ++i)
        {
            const ecs::Entity entity = oneframe.create();
            static_cast<void>(
                oneframe.add<BenchPosition>(entity, {static_cast<float>(i), 0.f, 0.f}));
            oneframe_entities.push_back(entity);
        }

        g_oneframe = &oneframe;
        g_oneframe_entities = &oneframe_entities;

        static ecs::World messages = make_world();
        static_cast<void>(messages.register_message<BenchNote>());
        static_cast<void>(messages.build());
        g_messages = &messages;

        static ecs::World plain = make_world();
        static_cast<void>(plain.register_component<BenchPosition>());
        static_cast<void>(plain.build());

        for (int i = 0; i < kPlainEntities; ++i)
        {
            const ecs::Entity entity = plain.create();
            static_cast<void>(plain.add<BenchPosition>(entity, {static_cast<float>(i), 1.f, 2.f}));
        }

        g_plain = &plain;

        static ecs::World pair = make_world();
        static_cast<void>(pair.register_component<BenchPosition>());
        static_cast<void>(pair.register_component<BenchVelocity>());
        static_cast<void>(pair.build());

        for (int i = 0; i < kPlainEntities; ++i)
        {
            const ecs::Entity entity = pair.create();
            static_cast<void>(pair.add<BenchPosition>(entity, {static_cast<float>(i), 1.f, 2.f}));
            static_cast<void>(pair.add<BenchVelocity>(entity, {0.5f, 0.25f, 0.125f}));
        }

        g_pair = &pair;

        static ecs::World changed = make_world();
        static_cast<void>(changed.register_component<BenchDelta>());
        static_cast<void>(changed.build());

        for (int i = 0; i < kPlainEntities; ++i)
        {
            const ecs::Entity entity = changed.create();
            static_cast<void>(changed.add<BenchDelta>(entity, {static_cast<float>(i), 1.f, 2.f}));

            if ((i % 2) == 0)
            {
                static_cast<void>(
                    changed.set<BenchDelta>(entity, {static_cast<float>(i) + 1.f, 1.f, 2.f}));
            }
        }

        g_changed = &changed;

        static ecs::World changed_sparse = make_world();
        static_cast<void>(changed_sparse.register_component<BenchDelta>());
        static_cast<void>(changed_sparse.build());

        for (int i = 0; i < kPlainEntities; ++i)
        {
            const ecs::Entity entity = changed_sparse.create();
            static_cast<void>(
                changed_sparse.add<BenchDelta>(entity, {static_cast<float>(i), 1.f, 2.f}));

            // Contiguous prefix, so only the leading chunks carry a Changed mark.
            if (i < kPlainEntities / 100)
            {
                static_cast<void>(
                    changed_sparse.set<BenchDelta>(entity,
                                                   {static_cast<float>(i) + 1.f, 1.f, 2.f}));
            }
        }

        g_changed_sparse = &changed_sparse;

        static ecs::World optional = make_world();
        static_cast<void>(optional.register_component<BenchPosition>());
        static_cast<void>(optional.register_component<BenchVelocity>());
        static_cast<void>(optional.build());

        for (int i = 0; i < kPlainEntities; ++i)
        {
            const ecs::Entity entity = optional.create();
            static_cast<void>(
                optional.add<BenchPosition>(entity, {static_cast<float>(i), 1.f, 2.f}));

            if ((i % 2) == 0)
            {
                static_cast<void>(optional.add<BenchVelocity>(entity, {0.5f, 0.25f, 0.125f}));
            }
        }

        g_optional = &optional;
    }

    void prepare_tags()
    {
        if (g_tags != nullptr)
        {
            return;
        }

        static ecs::World tags = make_world();
        static_cast<void>(tags.register_component<BenchPosition>());
        static_cast<void>(tags.register_component<BenchMarkA>());
        static_cast<void>(tags.register_component<BenchMarkB>());
        static_cast<void>(tags.register_component<BenchMarkC>());
        static_cast<void>(tags.register_component<BenchMarkD>());
        static_cast<void>(tags.build());
        static std::vector<ecs::Entity> tag_entities;
        tag_entities.reserve(static_cast<std::size_t>(kStructuralEntities));

        for (int i = 0; i < kStructuralEntities; ++i)
        {
            const ecs::Entity entity = tags.create();
            static_cast<void>(tags.add<BenchPosition>(entity, {static_cast<float>(i), 1.f, 2.f}));
            tag_entities.push_back(entity);
        }

        g_tags = &tags;
        g_tag_entities = &tag_entities;
    }

    void run_tags()
    {
        for (ecs::Entity entity : *g_tag_entities)
        {
            const ecs::EStatus added =
                g_tags->add<BenchMarkA, BenchMarkB, BenchMarkC, BenchMarkD>(entity, {}, {}, {}, {});

            if (added != ecs::EStatus::Ok)
            {
                ++g_tag_errors;
            }
        }

        if (g_tags->has<BenchMarkA>(g_tag_entities->front()) &&
            g_tags->has<BenchMarkD>(g_tag_entities->back()) &&
            g_tags->get<BenchPosition>(g_tag_entities->front()) != nullptr)
        {
            g_tag_saw = 1;
        }
        else
        {
            ++g_tag_errors;
        }

        for (ecs::Entity entity : *g_tag_entities)
        {
            const ecs::EStatus removed =
                g_tags->remove<BenchMarkA, BenchMarkB, BenchMarkC, BenchMarkD>(entity);

            if (removed != ecs::EStatus::Ok)
            {
                ++g_tag_errors;
            }
        }
    }

    void prepare_plain()
    {
    }

    void run_plain_write()
    {
        g_plain->query<BenchPosition>().each(
            [](ecs::Entity, BenchPosition& position)
            {
                position.x += 1.f;
            });
    }

    void run_plain_read()
    {
        g_plain->query<const BenchPosition>().each(
            [](ecs::Entity, const BenchPosition& position)
            {
                g_plain_read_sum += static_cast<double>(position.x);
            });
    }

    void run_pair()
    {
        g_pair->query<BenchPosition, const BenchVelocity>().each(
            [](ecs::Entity, BenchPosition& position, const BenchVelocity& velocity)
            {
                position.x += velocity.x;
            });
    }

    void run_changed()
    {
        g_changed->query<ecs::Changed<BenchDelta>>().each(
            [](ecs::Entity, BenchDelta& position)
            {
                position.x += 1.f;
            });
    }

    void run_changed_sparse()
    {
        g_changed_sparse->query<ecs::Changed<const BenchDelta>>().each(
            [](ecs::Entity, const BenchDelta& delta)
            {
                g_changed_sparse_sum += static_cast<double>(delta.x);
            });
    }

    void run_optional()
    {
        g_optional->query<BenchPosition, ecs::Optional<const BenchVelocity>>().each(
            [](ecs::Entity, BenchPosition& position, const BenchVelocity* velocity)
            {
                if (velocity != nullptr)
                {
                    position.x += velocity->x;
                }
            });
    }

    ecs::World* g_bulk = nullptr;
    std::vector<ecs::Entity>* g_bulk_ids = nullptr;
    ecs::World* g_singles = nullptr;

    void prepare_bulk()
    {
        if (g_bulk == nullptr)
        {
            static ecs::World world = make_world();
            static_cast<void>(world.register_component<BenchPosition>());
            static_cast<void>(world.build());
            static std::vector<ecs::Entity> ids(static_cast<std::size_t>(kStructuralEntities));
            g_bulk = &world;
            g_bulk_ids = &ids;
        }

        static_cast<void>(g_bulk->reset());
    }

    void run_bulk()
    {
        static_cast<void>(g_bulk->create_n(static_cast<std::uint32_t>(kStructuralEntities),
                                           g_bulk_ids->data(),
                                           BenchPosition{1.f, 0.f, 0.f}));
    }

    void prepare_singles()
    {
        if (g_singles == nullptr)
        {
            static ecs::World world = make_world();
            static_cast<void>(world.register_component<BenchPosition>());
            static_cast<void>(world.build());
            g_singles = &world;
        }

        static_cast<void>(g_singles->reset());
    }

    void run_singles()
    {
        for (int i = 0; i < kStructuralEntities; ++i)
        {
            const ecs::Entity entity = g_singles->create();
            static_cast<void>(g_singles->add<BenchPosition>(entity, {1.f, 0.f, 0.f}));
        }
    }

    ecs::World* g_rel_query = nullptr;
    std::vector<ecs::Entity>* g_rel_parents = nullptr;
    std::uint64_t g_rel_term_sum = 0;
    std::uint64_t g_rel_walk_sum = 0;

    void prepare_rel_query()
    {
        if (g_rel_query != nullptr)
        {
            return;
        }

        static ecs::World world = make_world();
        static std::vector<ecs::Entity> parents;
        static_cast<void>(world.register_relation<BenchQueryChild>());
        static_cast<void>(world.build());
        parents.reserve(1000);

        for (int parent_i = 0; parent_i < 1000; ++parent_i)
        {
            parents.push_back(world.create());
        }

        for (ecs::Entity parent : parents)
        {
            for (int child_i = 0; child_i < 100; ++child_i)
            {
                const ecs::Entity child = world.create();
                static_cast<void>(world.add_relation<BenchQueryChild>(child, parent));
            }
        }

        g_rel_query = &world;
        g_rel_parents = &parents;
    }

    void run_rel_term()
    {
        g_rel_term_sum = 0;

        for (ecs::Entity parent : *g_rel_parents)
        {
            g_rel_query->query<ecs::RelationTo<BenchQueryChild>>(parent).each(
                [](ecs::Entity child)
                {
                    g_rel_term_sum += child.index;
                });
        }
    }

    void run_rel_walk()
    {
        g_rel_walk_sum = 0;

        for (ecs::Entity parent : *g_rel_parents)
        {
            g_rel_query->each_relation_to<BenchQueryChild>(parent,
                                                           [](ecs::Entity child)
                                                           {
                                                               g_rel_walk_sum += child.index;
                                                           });
        }
    }

    std::uint64_t g_name_hits = 0;

#if defined(ECS_BENCH_FEATURES)
    ecs::World* g_relation = nullptr;
    std::vector<ecs::Entity>* g_relation_entities = nullptr;
    ecs::PrefabId g_prefab{};
    ecs::World* g_prefab_world = nullptr;

    void prepare_features()
    {
        if (g_relation != nullptr)
        {
            return;
        }

        static ecs::World relation = make_world();
        static_cast<void>(relation.register_component<BenchPosition>());
        static_cast<void>(relation.register_relation<BenchLink>());
        static_cast<void>(relation.build());
        static std::vector<ecs::Entity> entities;
        entities.reserve(static_cast<std::size_t>(kPlainEntities));

        for (int i = 0; i < kPlainEntities; ++i)
        {
            const ecs::Entity entity = relation.create();
            static_cast<void>(
                relation.add<BenchPosition>(entity, {static_cast<float>(i), 0.f, 0.f}));
            entities.push_back(entity);
        }

        g_relation = &relation;
        g_relation_entities = &entities;

        static ecs::World prefab_world = make_world();
        static_cast<void>(prefab_world.register_component<BenchPosition>());
        static_cast<void>(prefab_world.register_relation<BenchLink>());
        static_cast<void>(prefab_world.build());
        g_prefab = prefab_world.create_prefab();
        const ecs::Result<ecs::PrefabId> child = prefab_world.prefab_add_node(g_prefab);
        static_cast<void>(prefab_world.prefab_set<BenchPosition>(g_prefab, {1.f, 2.f, 3.f}));
        static_cast<void>(prefab_world.prefab_set<BenchPosition>(child.value(), {4.f, 5.f, 6.f}));
        static_cast<void>(prefab_world.prefab_relate<BenchChild>(child.value(), g_prefab));
        g_prefab_world = &prefab_world;
    }

    void run_relation()
    {
        prepare_features();

        for (ecs::Entity entity : *g_relation_entities)
        {
            static_cast<void>(g_relation->add_relation<BenchLink>(entity, entity));
        }

        for (ecs::Entity entity : *g_relation_entities)
        {
            static_cast<void>(g_relation->remove_relation<BenchLink>(entity, entity));
        }
    }

    void run_prefab()
    {
        prepare_features();
        ecs::Entity roots[32]{};
        static_cast<void>(g_prefab_world->instantiate_n(g_prefab, 32, roots));

        for (ecs::Entity root : roots)
        {
            static_cast<void>(g_prefab_world->destroy(root));
        }
    }

    void run_save()
    {
        prepare_features();
        const auto saved = g_relation->save();
        ecs::World loaded = make_world();
        static_cast<void>(loaded.register_component<BenchPosition>());
        static_cast<void>(loaded.register_relation<BenchLink>());
        static_cast<void>(loaded.build());
        static_cast<void>(loaded.load(saved.value()));
    }

    ecs::World* g_names = nullptr;
    std::vector<std::string>* g_name_keys = nullptr;

    void prepare_names()
    {
        if (g_names != nullptr)
        {
            return;
        }

        static ecs::World world = make_world();
        static std::vector<std::string> keys;
        keys.reserve(static_cast<std::size_t>(kStructuralEntities));

        for (int i = 0; i < kStructuralEntities; ++i)
        {
            const ecs::Entity entity = world.create();
            keys.push_back("n" + std::to_string(i));
            static_cast<void>(world.set_name(entity, keys.back()));
        }

        g_names = &world;
        g_name_keys = &keys;
    }

    void run_names()
    {
        g_name_hits = 0;

        for (const std::string& key : *g_name_keys)
        {
            const ecs::Entity found = g_names->find_by_name(key);
            g_name_hits += found.index;
        }
    }

    constexpr int kObserverEntities = 4096;
    ecs::World* g_type_observer = nullptr;
    std::vector<ecs::Entity>* g_type_observer_entities = nullptr;
    ecs::World* g_entity_observer = nullptr;
    std::vector<ecs::Entity>* g_entity_observer_entities = nullptr;
    double g_observer_sum = 0;

    void prepare_type_observer()
    {
        if (g_type_observer != nullptr)
        {
            return;
        }

        static ecs::World world = make_world();
        static_cast<void>(world.register_component<BenchPosition>());
        static_cast<void>(world.build());
        static std::vector<ecs::Entity> entities;
        entities.reserve(static_cast<std::size_t>(kObserverEntities));

        for (int i = 0; i < kObserverEntities; ++i)
        {
            const ecs::Entity entity = world.create();
            static_cast<void>(world.add<BenchPosition>(entity, {static_cast<float>(i), 0.f, 0.f}));
            entities.push_back(entity);
        }

        static_cast<void>(world.observer<ecs::OnModified<BenchPosition>>(
            [](ecs::Entity, const BenchPosition& position)
            {
                g_observer_sum += static_cast<double>(position.x);
            }));
        g_type_observer = &world;
        g_type_observer_entities = &entities;
    }

    void run_type_observer()
    {
        prepare_type_observer();
        g_observer_sum = 0;

        for (ecs::Entity entity : *g_type_observer_entities)
        {
            static_cast<void>(g_type_observer->set<BenchPosition>(entity, {1.f, 0.f, 0.f}));
        }
    }

    void prepare_entity_observer()
    {
        if (g_entity_observer != nullptr)
        {
            return;
        }

        static ecs::World world = make_world();
        static_cast<void>(world.register_component<BenchPosition>());
        static_cast<void>(world.build());
        static std::vector<ecs::Entity> entities;
        entities.reserve(static_cast<std::size_t>(kObserverEntities));

        for (int i = 0; i < kObserverEntities; ++i)
        {
            const ecs::Entity entity = world.create();
            static_cast<void>(world.add<BenchPosition>(entity, {static_cast<float>(i), 0.f, 0.f}));
            entities.push_back(entity);
        }

        static_cast<void>(world.observe<ecs::OnModified<BenchPosition>>(
            entities.front(),
            [](ecs::Entity, const BenchPosition& position)
            {
                g_observer_sum += static_cast<double>(position.x);
            }));
        g_entity_observer = &world;
        g_entity_observer_entities = &entities;
    }

    void run_entity_observer()
    {
        prepare_entity_observer();
        g_observer_sum = 0;

        for (ecs::Entity entity : *g_entity_observer_entities)
        {
            static_cast<void>(g_entity_observer->set<BenchPosition>(entity, {1.f, 0.f, 0.f}));
        }
    }
#endif

    ecs::World* g_disabled = nullptr;
    double g_disabled_sum = 0;

    void prepare_disabled()
    {
        if (g_disabled != nullptr)
        {
            return;
        }

        static ecs::World world = make_world();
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

            if (i % 10 == 0)
            {
                static_cast<void>(world.set_enabled(entity, false));
            }
        }

        g_disabled = &world;
    }

    void run_disabled()
    {
        g_disabled_sum = 0;
        g_disabled->query<const BenchPosition, const BenchVelocity, const BenchHealth>().each(
            [](ecs::Entity, const BenchPosition& position, const BenchVelocity&, const BenchHealth&)
            {
                g_disabled_sum += static_cast<double>(position.x);
            });
    }
} // namespace

int main()
{
    const char* filter = std::getenv("ECS_BENCH_FILTER");

    if (filter == nullptr || filter[0] == '\0')
    {
        setup();
    }

    const Case cases[] = {
        {"query_1m", &prepare_query, &run_query},
        {"column_span_1m", &prepare_query, &run_column_span},
        {"structural_100k", &prepare_structural, &run_structural},
        {"span_batch_100k", &prepare_span, &run_span_batch},
        {"span_singles_100k", &prepare_span, &run_span_singles},
        {"oneframe_250k", &prepare_oneframe, &run_oneframe},
        {"message_250k", &prepare_messages, &run_messages},
        {"plain_write", &prepare_plain, &run_plain_write},
        {"plain_read", &prepare_plain, &run_plain_read},
        {"pair_rw", &prepare_plain, &run_pair},
        {"changed", &prepare_plain, &run_changed},
        {"changed_sparse", &prepare_plain, &run_changed_sparse},
        {"optional", &prepare_plain, &run_optional},
        {"bulk_create_100k", &prepare_bulk, &run_bulk},
        {"bulk_singles_100k", &prepare_singles, &run_singles},
#if defined(ECS_BENCH_FEATURES)
        {"command_playback_100k", &prepare_playback, &run_playback},
        {"pending_target_10k", &prepare_pending, &run_pending_10k},
        {"pending_target_20k", &prepare_pending, &run_pending_20k},
        {"pending_target_40k", &prepare_pending, &run_pending_40k},
        {"pending_target_80k", &prepare_pending, &run_pending_80k},
        {"world_pending_destroy_10k", &prepare_destroy_10k, &run_world_destroy},
        {"world_pending_destroy_20k", &prepare_destroy_20k, &run_world_destroy},
        {"world_pending_destroy_40k", &prepare_destroy_40k, &run_world_destroy},
        {"world_pending_destroy_80k", &prepare_destroy_80k, &run_world_destroy},
        {"world_pending_cross_10k", &prepare_cross_10k, &run_world_cross},
        {"world_pending_cross_20k", &prepare_cross_20k, &run_world_cross},
        {"world_pending_cross_40k", &prepare_cross_40k, &run_world_cross},
        {"world_pending_cross_80k", &prepare_cross_80k, &run_world_cross},
        {"relation_add_remove", &prepare_features, &run_relation},
        {"prefab_instantiate", &prepare_features, &run_prefab},
        {"save_roundtrip", &prepare_features, &run_save},
        {"name_lookup_100k", &prepare_names, &run_names},
        {"observer_modified_4k", &prepare_type_observer, &run_type_observer},
        {"entity_observer_modified_4k", &prepare_entity_observer, &run_entity_observer},
#endif
    };
    const Case tag_cases[] = {
        {"tag_move_100k", &prepare_tags, &run_tags},
    };
    const Case parallel_cases[] = {
        {"parallel_each_1m", &prepare_parallel, &run_parallel_each},
    };
    const Case rel_cases[] = {
        {"relation_term_100k", &prepare_rel_query, &run_rel_term},
        {"relation_walk_100k", &prepare_rel_query, &run_rel_walk},
    };
    // Its own group, after the others, so the 1,000,000-row world is built after their rounds.
    const Case disabled_cases[] = {
        {"disabled_10pct", &prepare_disabled, &run_disabled},
    };

    for (int warm = 0; warm < 1; ++warm)
    {
        for (const Case& item : cases)
        {
            if (!selected(item.name))
            {
                continue;
            }

            item.prepare();
            item.run();
        }
    }

    std::vector<Sample> samples(std::size(cases) + std::size(tag_cases) +
                                std::size(parallel_cases) + std::size(rel_cases) +
                                std::size(disabled_cases));

    for (int round = 0; round < kRounds; ++round)
    {
        for (std::size_t i = 0; i < std::size(cases); ++i)
        {
            if (!selected(cases[i].name))
            {
                continue;
            }

            cases[i].prepare();
            const auto t0 = std::chrono::steady_clock::now();
            cases[i].run();
            const auto t1 = std::chrono::steady_clock::now();
            samples[i].ns.push_back(
                std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
        }
    }

    for (int warm = 0; warm < 1; ++warm)
    {
        for (const Case& item : tag_cases)
        {
            if (!selected(item.name))
            {
                continue;
            }

            item.prepare();
            item.run();
        }
    }

    for (int round = 0; round < kRounds; ++round)
    {
        for (std::size_t i = 0; i < std::size(tag_cases); ++i)
        {
            if (!selected(tag_cases[i].name))
            {
                continue;
            }

            tag_cases[i].prepare();
            const auto t0 = std::chrono::steady_clock::now();
            tag_cases[i].run();
            const auto t1 = std::chrono::steady_clock::now();
            samples[std::size(cases) + i].ns.push_back(
                std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
        }
    }

    for (int warm = 0; warm < 1; ++warm)
    {
        for (const Case& item : parallel_cases)
        {
            if (!selected(item.name))
            {
                continue;
            }

            item.prepare();
            item.run();
        }
    }

    for (int round = 0; round < kRounds; ++round)
    {
        for (std::size_t i = 0; i < std::size(parallel_cases); ++i)
        {
            if (!selected(parallel_cases[i].name))
            {
                continue;
            }

            parallel_cases[i].prepare();
            const auto t0 = std::chrono::steady_clock::now();
            parallel_cases[i].run();
            const auto t1 = std::chrono::steady_clock::now();
            samples[std::size(cases) + std::size(tag_cases) + i].ns.push_back(
                std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
        }
    }

    for (int warm = 0; warm < 1; ++warm)
    {
        for (const Case& item : rel_cases)
        {
            if (!selected(item.name))
            {
                continue;
            }

            item.prepare();
            item.run();
        }
    }

    for (int round = 0; round < kRounds; ++round)
    {
        for (std::size_t i = 0; i < std::size(rel_cases); ++i)
        {
            if (!selected(rel_cases[i].name))
            {
                continue;
            }

            rel_cases[i].prepare();
            const auto t0 = std::chrono::steady_clock::now();
            rel_cases[i].run();
            const auto t1 = std::chrono::steady_clock::now();
            samples[std::size(cases) + std::size(tag_cases) + std::size(parallel_cases) + i]
                .ns.push_back(
                    std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
        }
    }

    for (const Case& item : disabled_cases)
    {
        if (!selected(item.name))
        {
            continue;
        }

        item.prepare();
        item.run();
    }

    for (int round = 0; round < kRounds; ++round)
    {
        for (std::size_t i = 0; i < std::size(disabled_cases); ++i)
        {
            if (!selected(disabled_cases[i].name))
            {
                continue;
            }

            disabled_cases[i].prepare();
            const auto t0 = std::chrono::steady_clock::now();
            disabled_cases[i].run();
            const auto t1 = std::chrono::steady_clock::now();
            samples[std::size(cases) + std::size(tag_cases) + std::size(parallel_cases) +
                    std::size(rel_cases) + i]
                .ns.push_back(
                    std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
        }
    }

    std::cout << "rounds " << kRounds << " interleaved 1\n";

    for (std::size_t i = 0; i < std::size(cases); ++i)
    {
        if (!selected(cases[i].name))
        {
            continue;
        }

        const long long med = median_of(samples[i].ns);
        const auto [lo, hi] = std::minmax_element(samples[i].ns.begin(), samples[i].ns.end());
        std::cout << "case=" << cases[i].name << " median_ns=" << med << " min_ns=" << *lo
                  << " max_ns=" << *hi << '\n';
    }

    for (std::size_t i = 0; i < std::size(tag_cases); ++i)
    {
        if (!selected(tag_cases[i].name))
        {
            continue;
        }

        const long long med = median_of(samples[std::size(cases) + i].ns);
        const auto [lo, hi] = std::minmax_element(samples[std::size(cases) + i].ns.begin(),
                                                  samples[std::size(cases) + i].ns.end());
        std::cout << "case=" << tag_cases[i].name << " median_ns=" << med << " min_ns=" << *lo
                  << " max_ns=" << *hi << '\n';
    }

    for (std::size_t i = 0; i < std::size(parallel_cases); ++i)
    {
        if (!selected(parallel_cases[i].name))
        {
            continue;
        }

        const std::size_t sample_i = std::size(cases) + std::size(tag_cases) + i;
        const long long med = median_of(samples[sample_i].ns);
        const auto [lo, hi] =
            std::minmax_element(samples[sample_i].ns.begin(), samples[sample_i].ns.end());
        std::cout << "case=" << parallel_cases[i].name << " median_ns=" << med << " min_ns=" << *lo
                  << " max_ns=" << *hi << '\n';
    }

    for (std::size_t i = 0; i < std::size(rel_cases); ++i)
    {
        if (!selected(rel_cases[i].name))
        {
            continue;
        }

        const std::size_t sample_i =
            std::size(cases) + std::size(tag_cases) + std::size(parallel_cases) + i;
        const long long med = median_of(samples[sample_i].ns);
        const auto [lo, hi] =
            std::minmax_element(samples[sample_i].ns.begin(), samples[sample_i].ns.end());
        std::cout << "case=" << rel_cases[i].name << " median_ns=" << med << " min_ns=" << *lo
                  << " max_ns=" << *hi << '\n';
    }

    for (std::size_t i = 0; i < std::size(disabled_cases); ++i)
    {
        if (!selected(disabled_cases[i].name))
        {
            continue;
        }

        const std::size_t sample_i = std::size(cases) + std::size(tag_cases) +
                                     std::size(parallel_cases) + std::size(rel_cases) + i;
        const long long med = median_of(samples[sample_i].ns);
        const auto [lo, hi] =
            std::minmax_element(samples[sample_i].ns.begin(), samples[sample_i].ns.end());
        std::cout << "case=" << disabled_cases[i].name << " median_ns=" << med << " min_ns=" << *lo
                  << " max_ns=" << *hi << '\n';
    }

    if (filter != nullptr && filter[0] != '\0')
    {
        return 0;
    }

    const ecs::Entity first{1, 0};
    const BenchPosition* sample = g_query->get<BenchPosition>(first);
    const BenchPosition* parallel_sample = g_parallel->get<BenchPosition>(first);
    const float checksum = sample != nullptr ? sample->x : 0.f;
    const float parallel_checksum = parallel_sample != nullptr ? parallel_sample->x : 0.f;
    const ecs::Entity hit = g_oneframe_entities->front();
    const int stripped =
        (!g_oneframe->has<BenchHit>(hit) && g_oneframe->has<BenchPosition>(hit)) ? 1 : 0;
    const ecs::Entity span_entity = g_span_entities->front();
    const int span_clear =
        (g_span->has<BenchPosition>(span_entity) && !g_span->has<BenchVelocity>(span_entity) &&
         !g_span->has<BenchHealth>(span_entity) && !g_span->has<BenchDelta>(span_entity) &&
         !g_span->has<BenchTag>(span_entity))
            ? 1
            : 0;
    const ecs::Entity tag_entity = g_tag_entities->front();
    const int tag_clear =
        (g_tag_saw != 0 && g_tag_errors == 0 && g_tags->has<BenchPosition>(tag_entity) &&
         !g_tags->has<BenchMarkA>(tag_entity) && !g_tags->has<BenchMarkD>(tag_entity))
            ? 1
            : 0;
    const int rel_match = (g_rel_term_sum != 0 && g_rel_term_sum == g_rel_walk_sum) ? 1 : 0;
    std::cout << "checksum " << checksum << " parallel_checksum " << parallel_checksum
              << " stripped " << stripped << " living " << g_structural->living_count()
              << " span_clear " << span_clear << " tag_clear " << tag_clear << " tag_errors "
              << g_tag_errors << " sparse_sum " << g_changed_sparse_sum << " plain_read_sum "
              << g_plain_read_sum << " rel_sum " << g_rel_term_sum << " disabled_sum "
              << g_disabled_sum << " name_hits " << g_name_hits << '\n';
    return (tag_clear == 1 && rel_match == 1) ? 0 : 1;
}

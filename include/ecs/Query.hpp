#pragma once

#include <cstddef>

namespace ecs
{
    class World;

    template <typename... Cs>
    class Query
    {
    public:
        Query() = default;
        explicit Query(World* world)
            : world_(world)
        {
        }

        template <typename Fn>
        void each(Fn&& fn) const;

        template <typename Fn>
        void each_chunk(Fn&& fn) const;

        template <typename Fn>
        void parallel_each(Fn&& fn) const;

        template <typename Fn>
        void parallel_each_chunk(Fn&& fn) const;

        [[nodiscard]] std::size_t count() const;

    private:
        World* world_ = nullptr;
    };
} // namespace ecs

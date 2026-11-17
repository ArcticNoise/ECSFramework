#pragma once

#include <ecs/Entity.hpp>

#include <cstddef>

namespace ecs
{
    class World;

    // Sources matched by RelationTo / RelationAny, plus the other terms in the pack.
    // RelationTo's target is the entity passed to query(); it is not a template argument.
    template <typename... Cs>
    class RelationQuery
    {
    public:
        RelationQuery() = default;

        RelationQuery(World* world, Entity target)
            : world_(world),
              target_(target)
        {
        }

        template <typename Fn>
        void each(Fn&& fn) const;

        template <typename Fn>
        void each_chunk(Fn&& fn) const;

        [[nodiscard]] std::size_t count() const;

    private:
        World* world_ = nullptr;
        Entity target_{};
    };
} // namespace ecs

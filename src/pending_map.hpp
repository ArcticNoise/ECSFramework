#pragma once

#include <ecs/Entity.hpp>

#include <utility>
#include <vector>

namespace ecs::detail
{
    // The world pending table is this vector. Empty means no pending id has been issued and
    // nothing has been allocated. The bytes are an open-addressed index, not a list to scan.
    void pending_note(std::vector<std::pair<Entity, Entity>>& table, Entity pending, Entity real);
    void pending_forget(std::vector<std::pair<Entity, Entity>>& table, Entity real);

    // The oldest real entity recorded for `entity`, or `entity` when it was never realized.
    [[nodiscard]] Entity pending_resolve(const std::vector<std::pair<Entity, Entity>>& table,
                                         Entity entity);
} // namespace ecs::detail

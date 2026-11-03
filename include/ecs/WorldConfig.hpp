#pragma once

#include <ecs/EntityIndex.hpp>

#include <cstdint>

namespace ecs
{

    struct WorldConfig
    {
        EntityIndex max_entities = 1'048'576; // including index 0 hole
        std::uint32_t chunk_bytes = 16 * 1024;
        std::uint32_t thread_count = 0;            // 0 = hardware_concurrency, min 1
        bool strict_unspecified_conflicts = false; // see scheduler
    };

} // namespace ecs

#pragma once

#include <ecs/entity.hpp>

#include <cstdint>

namespace ecs {

enum class Phase : std::uint8_t {
    Early = 0,
    Update = 1,
    Late = 2,
};

struct WorldConfig {
    EntityIndex max_entities = 1'048'576; // including index 0 hole
    std::uint32_t chunk_bytes = 16 * 1024;
    std::uint32_t thread_count = 0;            // 0 = hardware_concurrency, min 1
    bool strict_unspecified_conflicts = false; // see scheduler
};

} // namespace ecs

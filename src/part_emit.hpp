#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ecs::detail
{
    struct PartEmitLane
    {
        std::vector<std::uint16_t> ids;
        std::vector<std::uint32_t> sizes;
        std::vector<std::byte> bytes;
    };

    void set_part_emit_lane(PartEmitLane* lane);
    [[nodiscard]] PartEmitLane* part_emit_lane();
} // namespace ecs::detail

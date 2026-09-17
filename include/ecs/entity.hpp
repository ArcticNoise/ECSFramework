#pragma once

#include <cstdint>

namespace ecs {

using EntityIndex = std::uint32_t;
using EntityGeneration = std::uint32_t;
using ComponentTypeId = std::uint16_t; // dense, assigned at registration
using SystemId = std::uint16_t;
using FrameIndex = std::uint64_t;
using TickIndex = std::uint64_t;

struct Entity {
    EntityIndex index = 0; // 0 is null
    EntityGeneration generation = 0;
    [[nodiscard]] constexpr bool is_null() const { return index == 0; }
    [[nodiscard]] constexpr bool operator==(const Entity&) const noexcept = default;
    [[nodiscard]] constexpr bool operator<(const Entity& other) const noexcept {
        return index < other.index || (index == other.index && generation < other.generation);
    }
};

inline constexpr Entity kNullEntity{};

} // namespace ecs

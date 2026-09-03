#pragma once

#include <ecs/config.hpp>
#include <ecs/entity.hpp>

#include <cstddef>
#include <vector>

namespace ecs::detail {

inline constexpr std::size_t kMaxSystems = 65535;

struct ScheduleEntry {
    SystemId id = 0;
    Phase phase = Phase::Update;
    std::size_t index = 0;
};

class Scheduler {
public:
    void bake(std::vector<ScheduleEntry> entries);
    [[nodiscard]] const std::vector<ScheduleEntry>& order() const { return order_; }
    void clear();

private:
    std::vector<ScheduleEntry> order_;
};

} // namespace ecs::detail

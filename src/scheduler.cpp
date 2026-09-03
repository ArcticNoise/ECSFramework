#include "scheduler.hpp"

#include <algorithm>
#include <cstdint>

namespace ecs::detail {

void Scheduler::bake(std::vector<ScheduleEntry> entries) {
    std::sort(entries.begin(), entries.end(), [](const ScheduleEntry& a, const ScheduleEntry& b) {
        const auto pa = static_cast<std::uint8_t>(a.phase);
        const auto pb = static_cast<std::uint8_t>(b.phase);
        if (pa != pb) {
            return pa < pb;
        }
        return a.id < b.id;
    });
    order_ = std::move(entries);
}

void Scheduler::clear() {
    order_.clear();
}

} // namespace ecs::detail

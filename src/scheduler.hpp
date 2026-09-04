#pragma once

#include <ecs/config.hpp>
#include <ecs/entity.hpp>
#include <ecs/status.hpp>

#include <cstddef>
#include <string>
#include <vector>

namespace ecs::detail {

inline constexpr std::size_t kMaxSystems = 65535;

struct ScheduleEntry {
    SystemId id = 0;
    Phase phase = Phase::Update;
    std::size_t index = 0;
    const char* name = "";
    std::vector<SystemId> depends_on;
    std::vector<ComponentTypeId> writes;
    std::vector<ComponentTypeId> reads;
};

struct ScheduleWave {
    Phase phase = Phase::Update;
    std::vector<ScheduleEntry> systems;
};

class Scheduler {
public:
    Status bake(std::vector<ScheduleEntry> entries,
                bool strict_unspecified_conflicts = false,
                const std::vector<const char*>& component_names = {});
    [[nodiscard]] const std::vector<ScheduleEntry>& order() const { return order_; }
    [[nodiscard]] const std::vector<ScheduleWave>& waves() const { return waves_; }
    [[nodiscard]] const char* last_error() const { return last_error_.c_str(); }
    void clear();

private:
    std::vector<ScheduleEntry> order_;
    std::vector<ScheduleWave> waves_;
    std::string last_error_;
};

} // namespace ecs::detail

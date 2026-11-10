#pragma once

#include <ecs/ComponentTypeId.hpp>
#include <ecs/EPhase.hpp>
#include <ecs/EStatus.hpp>
#include <ecs/SystemId.hpp>

#include <cstddef>
#include <string>
#include <vector>

namespace ecs::detail
{
    inline constexpr std::size_t kMaxSystems = 65535;

    // Component ids and relation ids are both dense from 0. One sorted access
    // set compares them, so relation ids sit above every ComponentTypeId.
    using AccessId = std::uint32_t;
    inline constexpr AccessId kRelationAccessBase = 65536;

    inline AccessId component_access_id(ComponentTypeId id)
    {
        return static_cast<AccessId>(id);
    }

    inline AccessId relation_access_id(std::uint16_t id)
    {
        return kRelationAccessBase + static_cast<AccessId>(id);
    }

    struct ScheduleEntry
    {
        SystemId id = 0;
        EPhase phase = EPhase::Update;
        std::size_t index = 0;
        const char* name = "";
        std::vector<SystemId> depends_on;
        std::vector<AccessId> writes;
        std::vector<AccessId> reads;
    };

    struct ScheduleWave
    {
        EPhase phase = EPhase::Update;
        std::vector<ScheduleEntry> systems;
    };

    class Scheduler
    {
    public:
        EStatus bake(std::vector<ScheduleEntry> entries,
                     bool strict_unspecified_conflicts = false,
                     const std::vector<const char*>& component_names = {},
                     const std::vector<const char*>& relation_names = {});
        [[nodiscard]] const std::vector<ScheduleEntry>& order() const
        {
            return order_;
        }
        [[nodiscard]] const std::vector<ScheduleWave>& waves() const
        {
            return waves_;
        }
        [[nodiscard]] const char* last_error() const
        {
            return last_error_.c_str();
        }
        void clear();

    private:
        std::vector<ScheduleEntry> order_;
        std::vector<ScheduleWave> waves_;
        std::string last_error_;
    };
} // namespace ecs::detail

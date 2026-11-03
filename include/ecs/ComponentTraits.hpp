#pragma once

#include <ecs/EComponentFlags.hpp>

namespace ecs
{

    template <typename T>
    struct ComponentTraits
    {
        static constexpr const char* name()
        {
            return "UNREGISTERED";
        }
        static constexpr EComponentFlags flags()
        {
            return EComponentFlags::None;
        }
    };

} // namespace ecs

#pragma once

#include <ecs/EPhase.hpp>

namespace ecs
{

    template <typename T>
    struct SystemTraits
    {
        static constexpr const char* name()
        {
            return T::ecs_name;
        }
        static constexpr EPhase phase()
        {
            if constexpr (requires { T::phase; })
            {
                return T::phase;
            }
            else
            {
                return EPhase::Update;
            }
        }
    };

} // namespace ecs

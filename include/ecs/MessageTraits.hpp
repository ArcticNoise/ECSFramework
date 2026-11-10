#pragma once

namespace ecs
{
    template <typename T>
    struct MessageTraits
    {
        static constexpr const char* name()
        {
            return "UNREGISTERED";
        }
    };
} // namespace ecs

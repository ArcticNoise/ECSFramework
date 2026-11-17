#pragma once

namespace ecs
{
    template <typename T>
    struct ArrayTraits
    {
        static constexpr const char* name()
        {
            return "UNREGISTERED";
        }
    };
} // namespace ecs

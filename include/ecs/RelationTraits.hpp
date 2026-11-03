#pragma once

#include <ecs/ERelationCleanup.hpp>
#include <ecs/ERelationFlags.hpp>

namespace ecs
{
    template <typename T>
    struct RelationTraits
    {
        static constexpr const char* name()
        {
            return "UNREGISTERED";
        }
        static constexpr ERelationCleanup cleanup()
        {
            return ERelationCleanup::RemoveLink;
        }
        static constexpr ERelationFlags flags()
        {
            return ERelationFlags::None;
        }
    };
} // namespace ecs

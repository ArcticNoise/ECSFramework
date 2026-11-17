#pragma once

#include <ecs/Added.hpp>
#include <ecs/Changed.hpp>
#include <ecs/ColumnSpan.hpp>
#include <ecs/CommandSink.hpp>
#include <ecs/ComponentSerializer.hpp>
#include <ecs/ComponentTraits.hpp>
#include <ecs/ComponentTypeId.hpp>
#include <ecs/DependsOn.hpp>
#include <ecs/EComponentFlags.hpp>
#include <ecs/ELoadMode.hpp>
#include <ecs/EPhase.hpp>
#include <ecs/ERelationCleanup.hpp>
#include <ecs/ERelationFlags.hpp>
#include <ecs/EStatus.hpp>
#include <ecs/Entity.hpp>
#include <ecs/EntityGeneration.hpp>
#include <ecs/EntityIndex.hpp>
#include <ecs/Exclude.hpp>
#include <ecs/Excludes.hpp>
#include <ecs/FrameIndex.hpp>
#include <ecs/IncludeDisabled.hpp>
#include <ecs/MessageTraits.hpp>
#include <ecs/ObserverId.hpp>
#include <ecs/OnAdded.hpp>
#include <ecs/OnModified.hpp>
#include <ecs/OnRelationAdded.hpp>
#include <ecs/OnRelationModified.hpp>
#include <ecs/OnRelationRemoved.hpp>
#include <ecs/OnRemoved.hpp>
#include <ecs/OnlyDisabled.hpp>
#include <ecs/Optional.hpp>
#include <ecs/Or.hpp>
#include <ecs/PrefabId.hpp>
#include <ecs/Query.hpp>
#include <ecs/QueryTerm.hpp>
#include <ecs/Reads.hpp>
#include <ecs/RelationTraits.hpp>
#include <ecs/Result.hpp>
#include <ecs/SaveSelection.hpp>
#include <ecs/SystemContext.hpp>
#include <ecs/SystemDependsOn.hpp>
#include <ecs/SystemExcludes.hpp>
#include <ecs/SystemForEachType.hpp>
#include <ecs/SystemId.hpp>
#include <ecs/SystemReads.hpp>
#include <ecs/SystemTraits.hpp>
#include <ecs/SystemWrites.hpp>
#include <ecs/World.hpp>
#include <ecs/WorldConfig.hpp>
#include <ecs/Writes.hpp>
#include <ecs/macros.hpp>

namespace ecs
{
    inline constexpr const char* kLibraryName = "ECSFramework";
}

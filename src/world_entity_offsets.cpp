#include "world_impl.hpp"

#include <algorithm>
#include <cstring>

namespace
{
    struct SavedRemap
    {
        const ecs::Entity* saved = nullptr;
        const ecs::Entity* remap_of = nullptr;
        std::uint32_t count = 0;
    };

    ecs::Entity map_saved_entity(ecs::Entity stored, const void* user)
    {
        const auto* map = static_cast<const SavedRemap*>(user);
        const bool known = map != nullptr && !stored.is_null() && stored.index < map->count &&
                           map->saved[stored.index] == stored;
        return known ? map->remap_of[stored.index] : ecs::kNullEntity;
    }
} // namespace

namespace ecs::detail
{
    void rewrite_entity_fields(std::byte* bytes,
                               std::uint32_t size,
                               const std::uint32_t* offsets,
                               std::uint32_t count,
                               Entity (*map)(Entity stored, const void* user),
                               const void* user)
    {
        const std::uint32_t entity_bytes = static_cast<std::uint32_t>(sizeof(Entity));

        if (bytes == nullptr || offsets == nullptr || map == nullptr || count == 0 ||
            size < entity_bytes)
        {
            return;
        }

        for (std::uint32_t i = 0; i < count; ++i)
        {
            const std::uint32_t offset = offsets[i];

            if (offset > size || size - offset < entity_bytes)
            {
                continue;
            }

            Entity stored{};
            std::memcpy(&stored, bytes + offset, sizeof(Entity));
            const Entity mapped = map(stored, user);
            std::memcpy(bytes + offset, &mapped, sizeof(Entity));
        }
    }
} // namespace ecs::detail

namespace ecs
{
    World::Impl::SerializerEntry& World::Impl::serializer_entry(const void* key)
    {
        for (SerializerEntry& entry : serializers_)
        {
            if (entry.key == key)
            {
                return entry;
            }
        }

        SerializerEntry& entry = serializers_.emplace_back();
        entry.key = key;
        return entry;
    }

    EStatus World::set_entity_offsets_impl(const void* key,
                                           std::uint32_t stored_size,
                                           const std::uint32_t* offsets,
                                           std::uint32_t count)
    {
        if (key == nullptr || offsets == nullptr || count == 0)
        {
            return EStatus::InvalidComponent;
        }

        const std::uint32_t entity_size = static_cast<std::uint32_t>(sizeof(Entity));
        const std::uint32_t entity_align = static_cast<std::uint32_t>(alignof(Entity));

        if (stored_size < entity_size || count > stored_size / entity_size)
        {
            return EStatus::InvalidComponent;
        }

        if (count > Impl::kMaxEntityOffsets)
        {
            return EStatus::CapacityExceeded;
        }

        for (std::uint32_t i = 0; i < count; ++i)
        {
            const std::uint32_t offset = offsets[i];

            if (offset % entity_align != 0 || offset > stored_size - entity_size)
            {
                return EStatus::InvalidComponent;
            }

            for (std::uint32_t j = 0; j < i; ++j)
            {
                const std::uint32_t prior = offsets[j];

                if (!(offset + entity_size <= prior || prior + entity_size <= offset))
                {
                    return EStatus::InvalidComponent;
                }
            }
        }

        Impl::SerializerEntry& entry = impl_->serializer_entry(key);
        std::copy(offsets, offsets + count, entry.entity_offsets);
        entry.entity_offset_count = count;
        return EStatus::Ok;
    }

    std::span<const std::uint32_t> World::entity_offsets_for(const void* key) const
    {
        for (const Impl::SerializerEntry& entry : impl_->serializers_)
        {
            if (entry.key == key)
            {
                return {entry.entity_offsets, entry.entity_offset_count};
            }
        }

        return {};
    }

    void World::remap_entity_fields(std::vector<std::byte>& bytes,
                                    const void* key,
                                    std::span<const Entity> saved,
                                    std::span<const Entity> remap_of) const
    {
        if (bytes.empty() || bytes.size() > 0xffffffffu || saved.size() > 0xffffffffu)
        {
            return;
        }

        const std::span<const std::uint32_t> offsets = entity_offsets_for(key);

        if (offsets.empty())
        {
            return;
        }

        const SavedRemap map{saved.data(),
                             remap_of.data(),
                             static_cast<std::uint32_t>(saved.size())};
        detail::rewrite_entity_fields(bytes.data(),
                                      static_cast<std::uint32_t>(bytes.size()),
                                      offsets.data(),
                                      static_cast<std::uint32_t>(offsets.size()),
                                      &map_saved_entity,
                                      &map);
    }
} // namespace ecs

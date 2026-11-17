#include "world_impl.hpp"

#include <algorithm>
#include <cstring>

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
        if (bytes.empty())
        {
            return;
        }

        for (std::uint32_t offset : entity_offsets_for(key))
        {
            Entity stored{};
            std::memcpy(&stored, bytes.data() + offset, sizeof(Entity));
            const bool known =
                !stored.is_null() && stored.index < saved.size() && saved[stored.index] == stored;
            const Entity mapped = known ? remap_of[stored.index] : kNullEntity;
            std::memcpy(bytes.data() + offset, &mapped, sizeof(Entity));
        }
    }
} // namespace ecs

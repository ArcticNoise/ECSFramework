#include "command_buffer.hpp"
#include "world_impl.hpp"

#include <ecs/CommandSink.hpp>

namespace
{
    [[nodiscard]] bool read_disabled_bit(const std::vector<std::uint8_t>& bits, std::uint32_t local)
    {
        const std::uint32_t index = local >> 3u;

        if (index >= bits.size())
        {
            return false;
        }

        const std::uint8_t mask = static_cast<std::uint8_t>(1u << (local & 7u));
        return (bits[index] & mask) != 0;
    }

    void write_disabled_bit(std::vector<std::uint8_t>& bits, std::uint32_t local, bool disabled)
    {
        const std::uint32_t bytes = (local >> 3u) + 1u;

        if (bits.size() < bytes)
        {
            bits.resize(bytes, 0);
        }

        const std::uint32_t index = local >> 3u;
        const std::uint8_t mask = static_cast<std::uint8_t>(1u << (local & 7u));

        if (disabled)
        {
            bits[index] = static_cast<std::uint8_t>(bits[index] | mask);
        }
        else
        {
            bits[index] = static_cast<std::uint8_t>(bits[index] & static_cast<std::uint8_t>(~mask));
        }
    }
} // namespace

namespace ecs::detail
{
    void ArchetypeStore::set_row_enabled(ArchetypeId id, std::uint32_t row, bool enabled)
    {
        if (id >= archetypes_.size())
        {
            return;
        }

        Archetype& archetype = archetypes_[id];
        const std::uint32_t cap = archetype.chunk_capacity;

        if (cap == 0 || archetype.chunks.empty())
        {
            return;
        }

        const std::uint32_t chunk_index = row / cap;
        const std::uint32_t local = row % cap;

        if (chunk_index >= archetype.chunks.size() ||
            local >= archetype.chunks[chunk_index].count())
        {
            return;
        }

        if (enabled &&
            (archetype.disabled == nullptr || chunk_index >= archetype.disabled->pages.size() ||
             archetype.disabled->pages[chunk_index].count == 0))
        {
            return;
        }

        if (archetype.disabled == nullptr)
        {
            archetype.disabled = std::make_unique<Archetype::DisableState>();
        }

        if (archetype.disabled->pages.size() <= chunk_index)
        {
            archetype.disabled->pages.resize(static_cast<std::size_t>(chunk_index) + 1u);
        }

        Archetype::DisablePage& page = archetype.disabled->pages[chunk_index];
        const bool was = read_disabled_bit(page.bits, local);
        const bool now = !enabled;

        if (was == now)
        {
            return;
        }

        write_disabled_bit(page.bits, local, now);

        if (now)
        {
            ++page.count;
            ++archetype.disabled->rows;
            any_disabled_ = 1;
        }
        else if (page.count > 0)
        {
            --page.count;
            --archetype.disabled->rows;

            if (archetype.disabled->rows == 0)
            {
                any_disabled_ = 0;

                for (const Archetype& other : archetypes_)
                {
                    if (other.disabled != nullptr && other.disabled->rows != 0)
                    {
                        any_disabled_ = 1;
                        break;
                    }
                }
            }
        }
    }

    bool ArchetypeStore::row_is_enabled(ArchetypeId id, std::uint32_t row) const
    {
        if (any_disabled_ == 0 || id >= archetypes_.size())
        {
            return true;
        }

        const Archetype& archetype = archetypes_[id];
        const std::uint32_t cap = archetype.chunk_capacity;

        if (cap == 0)
        {
            return true;
        }

        const std::uint32_t chunk_index = row / cap;
        const std::uint32_t local = row % cap;

        if (archetype.disabled == nullptr || chunk_index >= archetype.disabled->pages.size() ||
            archetype.disabled->pages[chunk_index].count == 0)
        {
            return true;
        }

        return !read_disabled_bit(archetype.disabled->pages[chunk_index].bits, local);
    }

    std::uint32_t ArchetypeStore::chunk_disabled_count(ArchetypeId id, std::uint32_t chunk) const
    {
        if (any_disabled_ == 0 || id >= archetypes_.size())
        {
            return 0;
        }

        const Archetype& archetype = archetypes_[id];

        if (archetype.disabled == nullptr || chunk >= archetype.disabled->pages.size())
        {
            return 0;
        }

        return archetype.disabled->pages[chunk].count;
    }

    void ArchetypeStore::copy_row_enabled(ArchetypeId from,
                                          std::uint32_t from_row,
                                          ArchetypeId to,
                                          std::uint32_t to_row)
    {
        if (any_disabled_ == 0)
        {
            return;
        }

        set_row_enabled(to, to_row, row_is_enabled(from, from_row));
    }

    void ArchetypeStore::release_row_enabled(ArchetypeId id, std::uint32_t row)
    {
        if (any_disabled_ == 0 || id >= archetypes_.size())
        {
            return;
        }

        Archetype& archetype = archetypes_[id];

        if (archetype.disabled == nullptr || archetype.disabled->rows == 0 ||
            archetype.chunk_capacity == 0)
        {
            return;
        }

        const std::uint32_t chunk_index = row / archetype.chunk_capacity;
        const std::uint32_t local = row % archetype.chunk_capacity;

        if (chunk_index >= archetype.chunks.size() ||
            chunk_index >= archetype.disabled->pages.size())
        {
            return;
        }

        Archetype::DisablePage& page = archetype.disabled->pages[chunk_index];

        if (page.count == 0)
        {
            return;
        }

        const std::uint32_t rows = archetype.chunks[chunk_index].count();

        if (local >= rows || rows == 0)
        {
            return;
        }

        const std::uint32_t last = rows - 1u;
        const bool removed = read_disabled_bit(page.bits, local);

        if (local != last)
        {
            write_disabled_bit(page.bits, local, read_disabled_bit(page.bits, last));
        }

        write_disabled_bit(page.bits, last, false);

        if (removed && page.count > 0)
        {
            --page.count;
            --archetype.disabled->rows;

            if (archetype.disabled->rows == 0)
            {
                any_disabled_ = 0;

                for (const Archetype& other : archetypes_)
                {
                    if (other.disabled != nullptr && other.disabled->rows != 0)
                    {
                        any_disabled_ = 1;
                        break;
                    }
                }
            }
        }
    }

    void ArchetypeStore::trim_disabled_pages(ArchetypeId id)
    {
        if (any_disabled_ == 0 || id >= archetypes_.size())
        {
            return;
        }

        Archetype& archetype = archetypes_[id];

        if (archetype.disabled == nullptr)
        {
            return;
        }

        while (archetype.disabled->pages.size() > archetype.chunks.size())
        {
            const std::uint32_t dropped = archetype.disabled->pages.back().count;
            archetype.disabled->pages.pop_back();

            if (archetype.disabled->rows >= dropped)
            {
                archetype.disabled->rows -= dropped;
            }
            else
            {
                archetype.disabled->rows = 0;
            }
        }

        if (archetype.disabled->rows != 0)
        {
            return;
        }

        any_disabled_ = 0;

        for (const Archetype& other : archetypes_)
        {
            if (other.disabled != nullptr && other.disabled->rows != 0)
            {
                any_disabled_ = 1;
                break;
            }
        }
    }

    void ArchetypeStore::clear_disabled_state()
    {
        any_disabled_ = 0;

        for (Archetype& archetype : archetypes_)
        {
            archetype.disabled.reset();
        }
    }

    void ArchetypeStore::clear_disabled_suffix(ArchetypeId id, std::uint32_t chunk, std::uint32_t n)
    {
        if (any_disabled_ == 0 || n == 0 || id >= archetypes_.size())
        {
            return;
        }

        Archetype& archetype = archetypes_[id];

        if (archetype.disabled == nullptr || chunk >= archetype.chunks.size() ||
            chunk >= archetype.disabled->pages.size())
        {
            return;
        }

        Archetype::DisablePage& page = archetype.disabled->pages[chunk];

        if (page.count == 0)
        {
            return;
        }

        const std::uint32_t rows = archetype.chunks[chunk].count();
        const std::uint32_t drop = n < rows ? n : rows;
        const std::uint32_t begin = rows - drop;

        for (std::uint32_t local = begin; local < rows; ++local)
        {
            if (!read_disabled_bit(page.bits, local))
            {
                continue;
            }

            write_disabled_bit(page.bits, local, false);

            if (page.count > 0)
            {
                --page.count;
            }

            if (archetype.disabled->rows > 0)
            {
                --archetype.disabled->rows;
            }
        }

        if (archetype.disabled->rows != 0)
        {
            return;
        }

        any_disabled_ = 0;

        for (const Archetype& other : archetypes_)
        {
            if (other.disabled != nullptr && other.disabled->rows != 0)
            {
                any_disabled_ = 1;
                break;
            }
        }
    }
} // namespace ecs::detail

namespace ecs
{
    namespace detail
    {
        void CommandBuffer::set_enabled(Entity entity, bool enabled)
        {
            Command cmd;
            cmd.kind = EKind::SetEnabled;
            cmd.entity = entity;
            cmd.type = enabled ? 1u : 0u;
            commands_.push_back(cmd);
        }
    } // namespace detail

    EStatus World::set_enabled(Entity entity, bool enabled)
    {
        if (foreign_running())
        {
            note_foreign_system();
            return EStatus::AccessConflict;
        }

        if (Commands* buf = impl_->active_commands(impl_->current_commands_))
        {
            if (entity.is_null())
            {
                return EStatus::InvalidEntity;
            }

            buf->set_enabled(entity, enabled);
            return EStatus::Ok;
        }

        return set_enabled_now(entity, enabled);
    }

    EStatus World::set_enabled_now(Entity entity, bool enabled)
    {
        entity = resolve_pending(entity);

        if (!impl_->pool_.alive(entity) || entity.index >= impl_->locations_.size())
        {
            return EStatus::InvalidEntity;
        }

        const Impl::Location loc = impl_->locations_[entity.index];
        impl_->store_.set_row_enabled(loc.archetype, loc.row, enabled);
        return EStatus::Ok;
    }

    bool World::is_enabled(Entity entity) const
    {
        entity = resolve_pending(entity);

        if (!impl_->pool_.alive(entity) || entity.index >= impl_->locations_.size())
        {
            return false;
        }

        const Impl::Location& loc = impl_->locations_[entity.index];
        return impl_->store_.row_is_enabled(loc.archetype, loc.row);
    }

    bool World::query_any_disabled() const
    {
        return impl_->store_.any_disabled();
    }

    std::uint32_t World::query_chunk_disabled(std::uint32_t archetype, std::uint32_t chunk) const
    {
        return impl_->store_.chunk_disabled_count(archetype, chunk);
    }

    bool World::query_row_enabled(std::uint32_t archetype,
                                  std::uint32_t chunk,
                                  std::uint32_t local) const
    {
        const std::uint32_t cap = impl_->store_.chunk_capacity(archetype);

        if (cap == 0)
        {
            return true;
        }

        return impl_->store_.row_is_enabled(archetype, chunk * cap + local);
    }

    EStatus World::CommandSink::set_enabled(Entity entity, bool enabled)
    {
        return world_->set_enabled_now(entity, enabled);
    }
} // namespace ecs

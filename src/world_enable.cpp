#include "command_buffer.hpp"
#include "world_impl.hpp"

#include <ecs/CommandSink.hpp>

namespace
{
    [[nodiscard]] bool read_bit(const std::vector<std::uint64_t>& words, std::uint32_t local)
    {
        return ((words[local >> 6u] >> (local & 63u)) & 1u) != 0;
    }

    void write_bit(std::vector<std::uint64_t>& words, std::uint32_t local, bool value)
    {
        const std::uint64_t mask = std::uint64_t{1} << (local & 63u);

        if (value)
        {
            words[local >> 6u] |= mask;
        }
        else
        {
            words[local >> 6u] &= ~mask;
        }
    }
} // namespace

namespace ecs::detail
{
    void ArchetypeStore::drop_disabled(Archetype& archetype, std::uint32_t chunk, std::uint32_t n)
    {
        archetype.disabled->pages[chunk].count -= n;
        archetype.disabled->rows -= n;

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
                return;
            }
        }
    }

    void ArchetypeStore::set_row_enabled(ArchetypeId id, std::uint32_t row, bool enabled)
    {
        Archetype& archetype = archetypes_[id];
        const std::uint32_t cap = archetype.chunk_capacity;
        const std::uint32_t chunk = row / cap;
        const std::uint32_t local = row % cap;

        if (archetype.disabled == nullptr)
        {
            if (enabled)
            {
                return;
            }

            archetype.disabled = std::make_unique<Archetype::DisableState>();
        }

        std::vector<Archetype::DisablePage>& pages = archetype.disabled->pages;

        if (pages.size() <= chunk)
        {
            if (enabled)
            {
                return;
            }

            pages.resize(static_cast<std::size_t>(chunk) + 1u);
        }

        Archetype::DisablePage& page = pages[chunk];

        if (page.words.empty())
        {
            if (enabled)
            {
                return;
            }

            page.words.assign((static_cast<std::size_t>(cap) + 63u) / 64u, 0);
        }

        if (read_bit(page.words, local) == !enabled)
        {
            return;
        }

        write_bit(page.words, local, !enabled);

        if (enabled)
        {
            drop_disabled(archetype, chunk, 1);
            return;
        }

        ++page.count;
        ++archetype.disabled->rows;
        any_disabled_ = 1;
    }

    bool ArchetypeStore::row_is_enabled(ArchetypeId id, std::uint32_t row) const
    {
        const std::uint32_t cap = archetypes_[id].chunk_capacity;
        const std::uint64_t* words = disabled_words(id, row / cap);
        const std::uint32_t local = row % cap;
        return words == nullptr || ((words[local >> 6u] >> (local & 63u)) & 1u) == 0;
    }

    const std::uint64_t* ArchetypeStore::disabled_words(ArchetypeId id, std::uint32_t chunk) const
    {
        const Archetype& archetype = archetypes_[id];

        if (archetype.disabled == nullptr || chunk >= archetype.disabled->pages.size() ||
            archetype.disabled->pages[chunk].count == 0)
        {
            return nullptr;
        }

        return archetype.disabled->pages[chunk].words.data();
    }

    std::uint32_t ArchetypeStore::chunk_disabled_count(ArchetypeId id, std::uint32_t chunk) const
    {
        const Archetype& archetype = archetypes_[id];

        if (archetype.disabled == nullptr || chunk >= archetype.disabled->pages.size())
        {
            return 0;
        }

        return archetype.disabled->pages[chunk].count;
    }

    void ArchetypeStore::copy_enabled_rows(ArchetypeId from,
                                           std::uint32_t from_row,
                                           ArchetypeId to,
                                           std::uint32_t to_row,
                                           std::uint32_t count)
    {
        for (std::uint32_t i = 0; i < count; ++i)
        {
            set_row_enabled(to, to_row + i, row_is_enabled(from, from_row + i));
        }
    }

    void ArchetypeStore::release_row_enabled(ArchetypeId id, std::uint32_t row)
    {
        Archetype& archetype = archetypes_[id];
        const std::uint32_t cap = archetype.chunk_capacity;
        const std::uint32_t chunk = row / cap;

        if (disabled_words(id, chunk) == nullptr)
        {
            return;
        }

        std::vector<std::uint64_t>& words = archetype.disabled->pages[chunk].words;
        const std::uint32_t local = row % cap;
        const std::uint32_t last = archetype.chunks[chunk].count() - 1u;
        const bool removed = read_bit(words, local);
        write_bit(words, local, read_bit(words, last));
        write_bit(words, last, false);

        if (removed)
        {
            drop_disabled(archetype, chunk, 1);
        }
    }

    void ArchetypeStore::clear_disabled_suffix(ArchetypeId id, std::uint32_t chunk, std::uint32_t n)
    {
        if (disabled_words(id, chunk) == nullptr)
        {
            return;
        }

        Archetype& archetype = archetypes_[id];
        std::vector<std::uint64_t>& words = archetype.disabled->pages[chunk].words;
        const std::uint32_t rows = archetype.chunks[chunk].count();
        std::uint32_t cleared = 0;

        for (std::uint32_t local = rows - n; local < rows; ++local)
        {
            if (read_bit(words, local))
            {
                write_bit(words, local, false);
                ++cleared;
            }
        }

        if (cleared != 0)
        {
            drop_disabled(archetype, chunk, cleared);
        }
    }

    void ArchetypeStore::trim_disabled_pages(ArchetypeId id)
    {
        Archetype& archetype = archetypes_[id];

        if (archetype.disabled == nullptr)
        {
            return;
        }

        // Rows of a popped chunk were already released, so a dropped page holds no set bit.
        if (archetype.disabled->pages.size() > archetype.chunks.size())
        {
            archetype.disabled->pages.resize(archetype.chunks.size());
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

    const std::uint64_t* World::query_disabled_words(std::uint32_t archetype,
                                                     std::uint32_t chunk) const
    {
        return impl_->store_.disabled_words(archetype, chunk);
    }

    void World::query_fill_changed_rows(std::uint32_t archetype,
                                        std::uint32_t column,
                                        bool disabled)
    {
        if (!impl_->any_track_changed_)
        {
            return;
        }

        const std::vector<ComponentTypeId>& signature = impl_->store_.signature(archetype);

        if (column >= signature.size() || !impl_->tracks_changed(signature[column]))
        {
            return;
        }

        const std::uint32_t cap = impl_->store_.chunk_capacity(archetype);
        const std::uint32_t nchunks = impl_->store_.chunk_count(archetype);

        for (std::uint32_t chunk = 0; chunk < nchunks; ++chunk)
        {
            const std::uint64_t* words = impl_->store_.disabled_words(archetype, chunk);
            const std::uint32_t rows = impl_->store_.chunk_row_count(archetype, chunk);
            std::uint32_t begin = 0;

            for (std::uint32_t local = 0; local <= rows; ++local)
            {
                const bool match =
                    local < rows && (words != nullptr &&
                                     ((words[local >> 6u] >> (local & 63u)) & 1u) != 0) == disabled;

                if (match)
                {
                    continue;
                }

                if (local > begin)
                {
                    impl_->store_.fill_mark_span(archetype,
                                                 chunk * cap + begin,
                                                 local - begin,
                                                 column,
                                                 detail::EColumnMark::Changed);
                }

                begin = local + 1;
            }
        }
    }

    EStatus World::CommandSink::set_enabled(Entity entity, bool enabled)
    {
        return world_->set_enabled_now(entity, enabled);
    }
} // namespace ecs

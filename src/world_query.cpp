#include "world_impl.hpp"

namespace
{
    const char* status_name(ecs::EStatus status)
    {
        switch (status)
        {
        case ecs::EStatus::Ok:
            return "Ok";
        case ecs::EStatus::InvalidEntity:
            return "InvalidEntity";
        case ecs::EStatus::InvalidComponent:
            return "InvalidComponent";
        case ecs::EStatus::InvalidSystem:
            return "InvalidSystem";
        case ecs::EStatus::AlreadyExists:
            return "AlreadyExists";
        case ecs::EStatus::NotFound:
            return "NotFound";
        case ecs::EStatus::CapacityExceeded:
            return "CapacityExceeded";
        case ecs::EStatus::CycleDetected:
            return "CycleDetected";
        case ecs::EStatus::AccessConflict:
            return "AccessConflict";
        case ecs::EStatus::DuplicateRegistration:
            return "DuplicateRegistration";
        case ecs::EStatus::NotSingleton:
            return "NotSingleton";
        case ecs::EStatus::IsSingleton:
            return "IsSingleton";
        case ecs::EStatus::WorldNotBuilt:
            return "WorldNotBuilt";
        case ecs::EStatus::Internal:
            return "Internal";
        case ecs::EStatus::CorruptData:
            return "CorruptData";
        }

        return "Internal";
    }
} // namespace

namespace ecs
{
    EStatus World::query_resolve_type(const void* type_key, ComponentTypeId& id) const
    {
        const auto info = impl_->components_.type_info(type_key);

        if (!info.has_value())
        {
            return EStatus::InvalidComponent;
        }

        if (has_flag(info.value().flags, EComponentFlags::Singleton))
        {
            return EStatus::IsSingleton;
        }

        id = info.value().id;
        return EStatus::Ok;
    }

    void World::note_status(EStatus status, const char* message) const
    {
        if (Impl::ThreadFrame* frame = Impl::current_thread_frame())
        {
            if (frame->access_status != nullptr && *frame->access_status == EStatus::Ok)
            {
                *frame->access_status = status;

                if (frame->access_error != nullptr)
                {
                    const char* system_name =
                        frame->system_name != nullptr ? frame->system_name : "system";
                    const char* detail = message != nullptr ? message : "";
                    *frame->access_error = std::string(system_name) + " " + detail;
                }
            }

            return;
        }

        impl_->last_status_ = status;

        if (message != nullptr)
        {
            impl_->last_error_ = message;
        }
    }

    void World::note_query_success() const
    {
        if (Impl::current_thread_frame() != nullptr || impl_->in_update_)
        {
            return;
        }

        if (impl_->last_status_ == EStatus::IsSingleton)
        {
            impl_->last_error_.clear();
        }

        impl_->last_status_ = EStatus::Ok;
    }

    void World::note_foreign_system() const
    {
        note_status(EStatus::AccessConflict, "cross-world");
    }

    EStatus World::check_declared_access(const void* type_key, bool write) const
    {
        Impl::ThreadFrame* frame = impl_->thread_frame();

        if (frame == nullptr || !frame->enforce_access)
        {
            return EStatus::Ok;
        }

        auto listed = [](const void* const* keys, std::size_t count, const void* key)
        {
            if (keys == nullptr)
            {
                return false;
            }

            for (std::size_t i = 0; i < count; ++i)
            {
                if (keys[i] == key)
                {
                    return true;
                }
            }

            return false;
        };

        const bool in_writes = listed(frame->write_keys, frame->write_count, type_key);

        if (write)
        {
            if (in_writes)
            {
                return EStatus::Ok;
            }
        }
        else if (in_writes || listed(frame->read_keys, frame->read_count, type_key))
        {
            return EStatus::Ok;
        }

        if (frame->access_status != nullptr && *frame->access_status == EStatus::Ok)
        {
            *frame->access_status = EStatus::AccessConflict;

            if (frame->access_error != nullptr)
            {
                const char* component_name = "component";
                const auto info = impl_->components_.type_info(type_key);

                if (info.has_value())
                {
                    component_name = impl_->components_.name_at(info.value().id);
                }
                else
                {
                    std::uint16_t extra = 0;

                    if (impl_->relations_ != nullptr && impl_->relations_->find_id(type_key, extra))
                    {
                        component_name = impl_->relations_->name_at(extra);
                    }
                    else if (impl_->messages_ != nullptr &&
                             impl_->messages_->find_id(type_key, extra))
                    {
                        component_name = impl_->messages_->name_at(extra);
                    }
                }

                const char* system_name =
                    frame->system_name != nullptr ? frame->system_name : "system";
                *frame->access_error =
                    std::string(system_name) + (write ? " write " : " read ") + component_name;
            }
        }

        return EStatus::AccessConflict;
    }

    bool World::begin_query_iteration()
    {
        if (impl_->active_commands(impl_->current_commands_) != nullptr)
        {
            return false;
        }

        impl_->iteration_commands_.clear();
        impl_->current_commands_ = &impl_->iteration_commands_;
        ++impl_->query_depth_;
        return true;
    }

    void World::end_query_iteration(bool began)
    {
        if (began)
        {
            impl_->current_commands_ = nullptr;

            if (impl_->query_depth_ > 0)
            {
                --impl_->query_depth_;
            }

            ++impl_->defer_observer_drain_;
            const EStatus played = play_commands(&impl_->iteration_commands_);
            impl_->iteration_commands_.clear();
            --impl_->defer_observer_drain_;

            if (played != EStatus::Ok)
            {
                note_status(played, status_name(played));
            }
        }

        after_query_each();
    }

    std::size_t World::Impl::copy_matches(const World::QueryIds& ids,
                                          std::uint32_t* out,
                                          std::size_t cap) const
    {
        thread_local std::vector<ComponentTypeId> scratch;

        auto find_index = [&]() -> std::size_t
        {
            for (std::size_t i = 0; i < query_cache_.size(); ++i)
            {
                const QueryCacheEntry& entry = query_cache_[i];

                if (same_ids(entry.writes, ids.writes, ids.write_count, scratch) &&
                    same_ids(entry.reads, ids.reads, ids.read_count, scratch) &&
                    same_ids(entry.excludes, ids.excludes, ids.exclude_count, scratch) &&
                    same_or(entry.or_ids,
                            entry.or_groups,
                            ids.or_ids,
                            ids.or_id_count,
                            ids.or_groups,
                            ids.or_group_count))
                {
                    return i;
                }
            }

            return static_cast<std::size_t>(-1);
        };
        auto publish = [&](std::size_t index) -> std::size_t
        {
            const std::vector<detail::ArchetypeId>& matches = query_cache_[index].matches;
            const std::size_t n = matches.size();
            const std::size_t write_n = n < cap ? n : cap;

            if (out != nullptr && write_n > 0)
            {
                std::memcpy(out, matches.data(), write_n * sizeof(std::uint32_t));
            }

            return n;
        };

        {
            std::shared_lock<std::shared_mutex> shared(query_cache_mutex_);
            const std::size_t index = find_index();

            if (index != static_cast<std::size_t>(-1) &&
                query_cache_[index].archetype_gen == store_.archetype_count())
            {
                return publish(index);
            }
        }

        std::unique_lock<std::shared_mutex> exclusive(query_cache_mutex_);
        std::size_t index = find_index();

        if (index == static_cast<std::size_t>(-1))
        {
            QueryCacheEntry entry;
            assign_sorted(ids.writes, ids.write_count, entry.writes);
            assign_sorted(ids.reads, ids.read_count, entry.reads);
            assign_sorted(ids.excludes, ids.exclude_count, entry.excludes);
            assign_or(ids.or_ids,
                      ids.or_id_count,
                      ids.or_groups,
                      ids.or_group_count,
                      entry.or_ids,
                      entry.or_groups);
            extend_query(entry);
            query_cache_.push_back(std::move(entry));
            index = query_cache_.size() - 1;
        }
        else if (query_cache_[index].archetype_gen != store_.archetype_count())
        {
            extend_query(query_cache_[index]);
        }

        return publish(index);
    }

    std::size_t World::query_copy_matches(const QueryIds& ids,
                                          std::uint32_t* out,
                                          std::size_t cap) const
    {
        constexpr std::size_t kInlineExcludes = 64;
        QueryIds merged = ids;
        ComponentTypeId inline_excludes[kInlineExcludes];
        std::vector<ComponentTypeId> spill;
        const Impl::ThreadFrame* frame = impl_->thread_frame();

        if (frame != nullptr && frame->excludes != nullptr && frame->exclude_count > 0)
        {
            if (ids.exclude_count == 0)
            {
                merged.excludes = frame->excludes;
                merged.exclude_count = frame->exclude_count;
            }
            else
            {
                const std::size_t total = ids.exclude_count + frame->exclude_count;
                ComponentTypeId* dest = inline_excludes;

                if (total > kInlineExcludes)
                {
                    spill.resize(total);
                    dest = spill.data();
                }

                if (ids.excludes != nullptr && ids.exclude_count > 0)
                {
                    std::memcpy(dest, ids.excludes, ids.exclude_count * sizeof(ComponentTypeId));
                }

                std::memcpy(dest + ids.exclude_count,
                            frame->excludes,
                            frame->exclude_count * sizeof(ComponentTypeId));
                merged.excludes = dest;
                merged.exclude_count = total;
            }
        }

        return impl_->copy_matches(merged, out, cap);
    }

    void World::query_bind_columns(std::uint32_t archetype,
                                   const ComponentTypeId* types,
                                   const std::uint8_t* skip,
                                   std::size_t count,
                                   std::uint32_t* columns) const
    {
        for (std::size_t i = 0; i < count; ++i)
        {
            if (skip != nullptr && skip[i] != 0)
            {
                columns[i] = 0;
                continue;
            }

            const ComponentTypeId type = types != nullptr ? types[i] : 0;
            columns[i] = impl_->store_.component_index(archetype, type);
        }
    }

    template <bool Optional, typename... Opt>
    bool World::query_bind_chunk(std::uint32_t archetype,
                                 std::uint32_t chunk,
                                 const std::uint32_t* columns,
                                 const std::uint8_t* skip,
                                 std::size_t count,
                                 void** bases,
                                 const Entity** entities,
                                 std::uint32_t* nrows,
                                 Opt... optional) const
    {
        static_assert(sizeof...(Opt) == (Optional ? 1u : 0u));
        std::uint32_t rows = 0;
        const Entity* ents = impl_->store_.chunk_entities(archetype, chunk, rows);

        if (entities != nullptr)
        {
            *entities = ents;
        }

        if (nrows != nullptr)
        {
            *nrows = rows;
        }

        if (ents == nullptr || rows == 0)
        {
            return false;
        }

        for (std::size_t i = 0; i < count; ++i)
        {
            if (skip != nullptr && skip[i] != 0)
            {
                if (bases != nullptr)
                {
                    bases[i] = nullptr;
                }

                continue;
            }

            if (columns == nullptr || columns[i] == 0xffffffffu)
            {
                if constexpr (Optional)
                {
                    const std::uint8_t* optional_cols = nullptr;
                    ((optional_cols = optional), ...);

                    if (optional_cols != nullptr && optional_cols[i] != 0)
                    {
                        if (bases != nullptr)
                        {
                            bases[i] = nullptr;
                        }

                        continue;
                    }
                }

                return false;
            }

            void* base = impl_->store_.chunk_column(archetype, chunk, columns[i]);

            if (base == nullptr)
            {
                return false;
            }

            if (bases != nullptr)
            {
                bases[i] = base;
            }
        }

        return true;
    }

    template bool World::query_bind_chunk<false>(std::uint32_t,
                                                 std::uint32_t,
                                                 const std::uint32_t*,
                                                 const std::uint8_t*,
                                                 std::size_t,
                                                 void**,
                                                 const Entity**,
                                                 std::uint32_t*) const;

    template bool World::query_bind_chunk<true, std::uint8_t*>(std::uint32_t,
                                                               std::uint32_t,
                                                               const std::uint32_t*,
                                                               const std::uint8_t*,
                                                               std::size_t,
                                                               void**,
                                                               const Entity**,
                                                               std::uint32_t*,
                                                               std::uint8_t*) const;

    std::uint32_t World::query_chunk_count(std::uint32_t archetype) const
    {
        return impl_->store_.chunk_count(archetype);
    }

    std::uint32_t World::query_entity_count(std::uint32_t archetype) const
    {
        return impl_->store_.entity_count(archetype);
    }

    bool World::query_tracks_modified() const
    {
        return impl_->has_kind(EObserverKind::Modified);
    }

    void World::query_fill_changed(std::uint32_t archetype, std::uint32_t column)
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

        impl_->store_.fill_column(archetype, column, detail::EColumnMark::Changed);
    }

    void World::query_fill_changed_chunk(std::uint32_t archetype,
                                         std::uint32_t chunk,
                                         std::uint32_t column)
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

        const std::uint32_t rows = impl_->store_.chunk_row_count(archetype, chunk);

        if (rows == 0)
        {
            return;
        }

        impl_->store_.fill_mark(archetype, chunk, column, rows, detail::EColumnMark::Changed);
    }

    bool World::query_chunk_has_marks(std::uint32_t archetype,
                                      std::uint32_t chunk,
                                      const std::uint32_t* columns,
                                      std::size_t count,
                                      bool added) const
    {
        for (std::size_t i = 0; i < count; ++i)
        {
            if (!impl_->store_.column_has_marks(archetype,
                                                chunk,
                                                columns[i],
                                                added ? detail::EColumnMark::Added
                                                      : detail::EColumnMark::Changed))
            {
                return false;
            }
        }

        return true;
    }

    bool World::query_row_marked(std::uint32_t archetype,
                                 std::uint32_t chunk,
                                 std::uint32_t column,
                                 std::uint32_t local,
                                 bool added) const
    {
        return impl_->store_.test_mark(archetype,
                                       chunk,
                                       column,
                                       local,
                                       added ? detail::EColumnMark::Added
                                             : detail::EColumnMark::Changed);
    }
} // namespace ecs

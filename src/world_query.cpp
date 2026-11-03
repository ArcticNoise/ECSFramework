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

    bool World::query_row_kept(std::uint32_t archetype,
                               std::uint32_t row,
                               const QueryIds& ids) const
    {
        const auto arch = static_cast<detail::ArchetypeId>(archetype);

        if (ids.changed != nullptr)
        {
            for (std::size_t i = 0; i < ids.changed_count; ++i)
            {
                if (!impl_->store_.test_mark(arch,
                                             row,
                                             ids.changed[i],
                                             detail::EColumnMark::Changed))
                {
                    return false;
                }
            }
        }

        if (ids.added != nullptr)
        {
            for (std::size_t i = 0; i < ids.added_count; ++i)
            {
                if (!impl_->store_.test_mark(arch, row, ids.added[i], detail::EColumnMark::Added))
                {
                    return false;
                }
            }
        }

        return true;
    }

    std::size_t World::query_count_ids(const QueryIds& ids) const
    {
        std::vector<ComponentTypeId> extra;
        QueryIds merged = ids;

        const Impl::ThreadFrame* frame = impl_->thread_frame();

        if (frame != nullptr && frame->excludes != nullptr && frame->exclude_count > 0)
        {
            extra.reserve(ids.exclude_count + frame->exclude_count);

            if (ids.excludes != nullptr && ids.exclude_count > 0)
            {
                extra.assign(ids.excludes, ids.excludes + ids.exclude_count);
            }

            extra.insert(extra.end(), frame->excludes, frame->excludes + frame->exclude_count);
            merged.excludes = extra.data();
            merged.exclude_count = extra.size();
        }

        const std::vector<detail::ArchetypeId> matches = impl_->snapshot_matches(merged);

        if (ids.changed_count == 0 && ids.added_count == 0)
        {
            std::size_t n = 0;

            for (detail::ArchetypeId arch : matches)
            {
                n += impl_->store_.entity_count(arch);
            }

            return n;
        }

        std::size_t n = 0;

        for (detail::ArchetypeId arch : matches)
        {
            const std::uint32_t cap = impl_->store_.chunk_capacity(arch);
            const std::uint32_t nchunks = impl_->store_.chunk_count(arch);

            if (cap == 0)
            {
                continue;
            }

            for (std::uint32_t c = 0; c < nchunks; ++c)
            {
                const std::uint32_t rows = impl_->store_.chunk_row_count(arch, c);

                for (std::uint32_t local = 0; local < rows; ++local)
                {
                    const std::uint32_t row = c * cap + local;

                    if (query_row_kept(arch, row, ids))
                    {
                        ++n;
                    }
                }
            }
        }

        return n;
    }

    void World::query_visit_ids(const QueryIds& ids,
                                void (*cb)(Entity, std::uint32_t, std::uint32_t, void*),
                                void* user) const
    {
        if (cb == nullptr)
        {
            return;
        }

        std::vector<ComponentTypeId> extra;
        QueryIds merged = ids;

        const Impl::ThreadFrame* frame = impl_->thread_frame();

        if (frame != nullptr && frame->excludes != nullptr && frame->exclude_count > 0)
        {
            extra.reserve(ids.exclude_count + frame->exclude_count);

            if (ids.excludes != nullptr && ids.exclude_count > 0)
            {
                extra.assign(ids.excludes, ids.excludes + ids.exclude_count);
            }

            extra.insert(extra.end(), frame->excludes, frame->excludes + frame->exclude_count);
            merged.excludes = extra.data();
            merged.exclude_count = extra.size();
        }

        const std::vector<detail::ArchetypeId> matches = impl_->snapshot_matches(merged);

        for (detail::ArchetypeId arch : matches)
        {
            const std::uint32_t cap = impl_->store_.chunk_capacity(arch);
            const std::uint32_t nchunks = impl_->store_.chunk_count(arch);

            if (cap == 0)
            {
                continue;
            }

            for (std::uint32_t c = 0; c < nchunks; ++c)
            {
                const std::uint32_t n = impl_->store_.chunk_row_count(arch, c);

                for (std::uint32_t local = 0; local < n; ++local)
                {
                    const std::uint32_t row = c * cap + local;

                    if ((ids.changed_count != 0 || ids.added_count != 0) &&
                        !query_row_kept(arch, row, ids))
                    {
                        continue;
                    }

                    cb(impl_->store_.entity_at(arch, row), arch, row, user);
                }
            }
        }
    }

    void* World::query_component_ptr(std::uint32_t archetype,
                                     std::uint32_t row,
                                     ComponentTypeId id) const
    {
        return const_cast<void*>(impl_->store_.component_ptr(archetype, row, id));
    }
} // namespace ecs

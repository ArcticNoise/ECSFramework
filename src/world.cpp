#include "world_impl.hpp"

namespace
{
    struct MarkInterest
    {
        const void* key = nullptr;
        bool changed = false;
        bool added = false;
    };

    std::vector<MarkInterest>& mark_interests()
    {
        static std::vector<MarkInterest> interests;
        return interests;
    }
} // namespace

namespace ecs
{
    thread_local const World* World::t_running_world = nullptr;

    bool World::foreign_running() const noexcept
    {
        const World* running = t_running_world;
        return running != nullptr && running != this;
    }

    std::deque<World::Impl::ThreadSlot>& World::Impl::thread_slots()
    {
        thread_local std::deque<ThreadSlot> slots;
        return slots;
    }

    std::vector<World::Impl::ThreadFrame*>& World::Impl::thread_frame_stack()
    {
        thread_local std::vector<ThreadFrame*> stack;
        return stack;
    }

    World::Impl::ThreadFrame* World::Impl::push_thread_frame()
    {
        auto& slots = thread_slots();
        ThreadFrame* frame = nullptr;

        for (ThreadSlot& slot : slots)
        {
            if (slot.impl == this)
            {
                slot.stack.emplace_back();
                frame = &slot.stack.back();
                break;
            }
        }

        if (frame == nullptr)
        {
            slots.push_back(ThreadSlot{this, {}});
            slots.back().stack.emplace_back();
            frame = &slots.back().stack.back();
        }

        thread_frame_stack().push_back(frame);
        return frame;
    }

    void World::Impl::pop_thread_frame()
    {
        auto& slots = thread_slots();
        ThreadFrame* popped = nullptr;

        for (auto it = slots.begin(); it != slots.end(); ++it)
        {
            if (it->impl != this)
            {
                continue;
            }

            if (!it->stack.empty())
            {
                popped = &it->stack.back();
                it->stack.pop_back();
            }

            if (it->stack.empty())
            {
                slots.erase(it);
            }

            break;
        }

        if (popped == nullptr)
        {
            return;
        }

        auto& stack = thread_frame_stack();

        if (!stack.empty() && stack.back() == popped)
        {
            stack.pop_back();
            return;
        }

        for (auto it = stack.begin(); it != stack.end(); ++it)
        {
            if (*it == popped)
            {
                stack.erase(it);
                return;
            }
        }
    }

    World::Impl::ThreadFrame* World::Impl::thread_frame() const
    {
        auto& slots = thread_slots();

        for (ThreadSlot& slot : slots)
        {
            if (slot.impl == this && !slot.stack.empty())
            {
                return &slot.stack.back();
            }
        }

        return nullptr;
    }

    World::Impl::ThreadFrame* World::Impl::current_thread_frame()
    {
        auto& stack = thread_frame_stack();

        if (stack.empty())
        {
            return nullptr;
        }

        return stack.back();
    }

    World::Commands* World::Impl::active_commands(Commands* fallback) const
    {
        if (const ThreadFrame* frame = thread_frame())
        {
            if (frame->commands != nullptr)
            {
                return frame->commands;
            }
        }

        return fallback;
    }

    World::World(WorldConfig config)
        : impl_(std::make_unique<Impl>(config))
    {
    }

    World::World(World&&) noexcept = default;

    World& World::operator=(World&& other) noexcept
    {
        if (this != &other)
        {
            if (impl_ != nullptr && impl_->arrays_ != nullptr)
            {
                arrays_release_world();
            }

            if (impl_ != nullptr && impl_->extras() != nullptr)
            {
                extras_free();
            }

            impl_ = std::move(other.impl_);
        }

        return *this;
    }

    World::~World()
    {
        if (impl_ != nullptr && impl_->arrays_ != nullptr)
        {
            arrays_release_world();
        }

        if (impl_ != nullptr && impl_->extras() != nullptr)
        {
            extras_free();
        }
    }

    Extras& World::Impl::ensure_extras()
    {
        if (Extras* existing = extras())
        {
            return *existing;
        }

        // Parallel parts can reach here together through observe.
        static std::mutex mutex;
        const std::lock_guard<std::mutex> lock(mutex);
        Extras* made = extras_.load(std::memory_order_relaxed);

        if (made == nullptr)
        {
            made = new Extras();
            extras_.store(made, std::memory_order_release);
        }

        return *made;
    }

    void World::extras_free() noexcept
    {
        Extras* extras = impl_->extras();

        if (extras->watches != nullptr)
        {
            watches_free();
        }

        if (extras->names != nullptr)
        {
            names_free();
        }

        delete extras;
        impl_->extras_.store(nullptr, std::memory_order_release);
    }

    void World::note_mark_interest(const void* key, bool changed, bool added)
    {
        if (key == nullptr)
        {
            return;
        }

        std::vector<MarkInterest>& interests = mark_interests();

        for (MarkInterest& interest : interests)
        {
            if (interest.key == key)
            {
                interest.changed = interest.changed || changed;
                interest.added = interest.added || added;
                return;
            }
        }

        interests.push_back(MarkInterest{key, changed, added});
    }

    void World::note_resolved_changed(ComponentTypeId id) const
    {
        impl_->note_track_changed(id);
    }

    void World::note_resolved_added(ComponentTypeId id) const
    {
        impl_->note_track_added(id);
    }

    void World::apply_mark_interest()
    {
        for (const MarkInterest& interest : mark_interests())
        {
            const Result<detail::ComponentRegistry::TypeInfo> info =
                impl_->components_.type_info(interest.key);

            if (!info.has_value())
            {
                continue;
            }

            if (interest.changed)
            {
                impl_->note_track_changed(info.value().id);
            }

            if (interest.added)
            {
                impl_->note_track_added(info.value().id);
            }
        }
    }

    bool World::relation_mark_interested(const void* key, bool changed, bool added) const
    {
        if (key == nullptr)
        {
            return false;
        }

        for (const MarkInterest& interest : mark_interests())
        {
            if (interest.key != key)
            {
                continue;
            }

            if (changed && interest.changed)
            {
                return true;
            }

            if (added && interest.added)
            {
                return true;
            }
        }

        return false;
    }

    EStatus World::build()
    {
        impl_->last_error_.clear();
        const EStatus s = impl_->components_.build();

        if (s != EStatus::Ok)
        {
            return s;
        }

        apply_mark_interest();
        impl_->refresh_store_infos();
        impl_->refresh_singletons();

        std::vector<std::size_t> order(impl_->systems_.size());

        for (std::size_t i = 0; i < order.size(); ++i)
        {
            order[i] = i;
        }

        std::sort(order.begin(),
                  order.end(),
                  [&](std::size_t a, std::size_t b)
                  {
                      return std::string_view(impl_->systems_[a].name) <
                             std::string_view(impl_->systems_[b].name);
                  });

        for (std::size_t i = 0; i < order.size(); ++i)
        {
            impl_->systems_[order[i]].id = static_cast<SystemId>(i);
        }

        auto resolve_keys =
            [&](const std::vector<const void*>& keys, std::vector<ComponentTypeId>& out)
        {
            out.clear();
            out.reserve(keys.size());

            for (const void* key : keys)
            {
                const auto info = impl_->components_.type_info(key);

                if (!info.has_value())
                {
                    continue;
                }

                if (has_flag(info.value().flags, EComponentFlags::Singleton))
                {
                    continue;
                }

                out.push_back(info.value().id);
            }
        };

        if (impl_->relations_ != nullptr)
        {
            impl_->relations_->assign_ids();
        }

        if (impl_->messages_ != nullptr)
        {
            const EStatus messages = impl_->messages_->build();

            if (messages != EStatus::Ok)
            {
                return messages;
            }

            impl_->messages_->set_system_count(impl_->systems_.size());
        }

        if (impl_->arrays_ != nullptr)
        {
            assign_array_ids();
        }

        auto resolve_access =
            [&](const std::vector<const void*>& keys, std::vector<detail::AccessId>& out)
        {
            out.clear();
            out.reserve(keys.size());

            for (const void* key : keys)
            {
                const auto info = impl_->components_.type_info(key);

                if (info.has_value())
                {
                    out.push_back(detail::component_access_id(info.value().id));
                }

                if (impl_->relations_ != nullptr)
                {
                    std::uint16_t relation = 0;

                    if (impl_->relations_->find_id(key, relation))
                    {
                        out.push_back(detail::relation_access_id(relation));
                    }
                }

                if (impl_->messages_ != nullptr)
                {
                    std::uint16_t message = 0;

                    if (impl_->messages_->find_id(key, message))
                    {
                        out.push_back(detail::message_access_id(message));
                    }
                }

                if (impl_->arrays_ != nullptr)
                {
                    std::uint16_t array_id = 0;

                    if (array_id_of(key, array_id))
                    {
                        out.push_back(detail::array_access_id(array_id));
                    }
                }
            }

            std::sort(out.begin(), out.end());
            out.erase(std::unique(out.begin(), out.end()), out.end());
        };

        for (Impl::SystemRecord& rec : impl_->systems_)
        {
            resolve_keys(rec.write_keys, rec.writes);
            resolve_keys(rec.read_keys, rec.reads);
            resolve_keys(rec.exclude_keys, rec.excludes);
        }

        std::vector<detail::ScheduleEntry> entries;
        entries.reserve(impl_->systems_.size());

        for (std::size_t i = 0; i < impl_->systems_.size(); ++i)
        {
            const Impl::SystemRecord& rec = impl_->systems_[i];
            detail::ScheduleEntry entry;
            entry.id = rec.id;
            entry.phase = rec.phase;
            entry.index = i;
            entry.name = rec.name;
            entry.depends_on.reserve(rec.depends_on_keys.size());

            for (const void* key : rec.depends_on_keys)
            {
                bool found = false;

                for (const Impl::SystemRecord& other : impl_->systems_)
                {
                    if (other.key == key)
                    {
                        entry.depends_on.push_back(other.id);
                        found = true;
                        break;
                    }
                }

                if (!found)
                {
                    impl_->built_ = false;
                    impl_->scheduler_.clear();
                    return EStatus::InvalidSystem;
                }
            }

            resolve_access(rec.write_keys, entry.writes);
            resolve_access(rec.read_keys, entry.reads);
            entries.push_back(std::move(entry));
        }

        std::vector<const char*> component_names(impl_->components_.type_count(), "");

        for (std::size_t i = 0; i < component_names.size(); ++i)
        {
            component_names[i] = impl_->components_.name_at(i);
        }

        std::vector<const char*> relation_names;

        if (impl_->relations_ != nullptr)
        {
            relation_names.resize(impl_->relations_->type_count(), "");

            for (std::size_t i = 0; i < relation_names.size(); ++i)
            {
                relation_names[i] = impl_->relations_->name_at(static_cast<std::uint16_t>(i));
            }
        }

        std::vector<const char*> message_names;

        if (impl_->messages_ != nullptr)
        {
            message_names.resize(impl_->messages_->type_count(), "");

            for (std::size_t i = 0; i < message_names.size(); ++i)
            {
                message_names[i] = impl_->messages_->name_at(static_cast<std::uint16_t>(i));
            }
        }

        std::vector<const char*> array_names;

        if (impl_->arrays_ != nullptr)
        {
            copy_array_names(array_names);
        }

        const EStatus baked = impl_->scheduler_.bake(std::move(entries),
                                                     impl_->config_.strict_unspecified_conflicts,
                                                     component_names,
                                                     relation_names,
                                                     message_names,
                                                     array_names);

        if (baked != EStatus::Ok)
        {
            impl_->last_error_ = impl_->scheduler_.last_error();
            impl_->built_ = false;
            return baked;
        }

        if (impl_->relations_ != nullptr)
        {
            const EStatus relations = impl_->relations_->build();

            if (relations != EStatus::Ok)
            {
                return relations;
            }

            const std::uint16_t relation_count = impl_->relations_->type_count();

            for (std::uint16_t id = 0; id < relation_count; ++id)
            {
                const void* key = impl_->relations_->key_at(id);

                if (relation_mark_interested(key, false, true))
                {
                    impl_->relations_->set_track_added(id);
                }

                if (relation_mark_interested(key, true, false))
                {
                    impl_->relations_->set_track_changed(id);
                }
            }
        }

        impl_->built_ = true;
        return EStatus::Ok;
    }

    void World::run_system_job(void* user)
    {
        auto* job = static_cast<Impl::SystemJob*>(user);

        if (job == nullptr || job->world == nullptr || job->commands == nullptr)
        {
            return;
        }

        job->commands->clear();
        const World* previous_world = t_running_world;
        t_running_world = job->world;
        Impl::ThreadFrame* frame = job->world->impl_->push_thread_frame();
        frame->system_index = job->system_index;
        frame->commands = job->commands;
        frame->modified = job->modified;
        frame->relation_events = job->relation_events;
        frame->excludes = job->excludes;
        frame->exclude_count = job->exclude_count;
        frame->write_keys = job->write_keys;
        frame->write_count = job->write_count;
        frame->read_keys = job->read_keys;
        frame->read_count = job->read_count;
        frame->system_name = job->system_name;
        frame->access_status = job->access_status;
        frame->access_error = job->access_error;
        frame->pending_removes = job->pending_removes;
        frame->pending_enables = job->pending_enables;
        frame->pending_track_changed = job->pending_track_changed;
        frame->pending_track_added = job->pending_track_added;
        frame->enforce_access = true;

        if (job->modified != nullptr)
        {
            job->modified->clear();
        }

        SystemContext ctx(*job->world, job->dt);

        if (job->update != nullptr && job->instance != nullptr)
        {
            job->update(job->instance, ctx);
        }

        if (job->world->impl_->arrays_ != nullptr)
        {
            job->world->arrays_stash_system(job->system_index);
        }

        t_running_world = previous_world;
        job->world->impl_->pop_thread_frame();
    }

    EStatus World::update(float dt)
    {
        if (foreign_running())
        {
            note_foreign_system();
            return EStatus::AccessConflict;
        }

        impl_->dt_ = dt;

        if (!impl_->built_)
        {
            const EStatus s = build();

            if (s != EStatus::Ok)
            {
                return s;
            }
        }

        impl_->in_update_ = true;
        impl_->last_status_ = EStatus::Ok;

        if (impl_->arrays_ != nullptr)
        {
            arrays_prepare_frame();
        }

        EStatus drain_status = drain_observers();

        if (drain_status != EStatus::Ok)
        {
            impl_->in_update_ = false;
            return drain_status;
        }

        const std::uint32_t threads = impl_->resolved_threads();

        for (const auto& wave : impl_->scheduler_.waves())
        {
            std::vector<Impl::SystemJob> jobs;
            jobs.reserve(wave.systems.size());

            for (const auto& entry : wave.systems)
            {
                Impl::SystemRecord& rec = impl_->systems_[entry.index];
                rec.commands.clear();
                rec.commands.set_pending_origin(rec.id);
                rec.modified.clear();
                rec.relation_events.clear();
                rec.pending_removes.clear();
                rec.pending_enables.clear();
                rec.pending_track_changed.clear();
                rec.pending_track_added.clear();
                rec.access_status = EStatus::Ok;
                rec.access_error.clear();

                if (!rec.enabled)
                {
                    continue;
                }

                Impl::SystemJob job;
                job.world = this;
                job.system_index = entry.index;
                job.update = rec.update;
                job.instance = rec.instance ? rec.instance.get() : nullptr;
                job.commands = &rec.commands;
                job.modified = &rec.modified;
                job.relation_events = &rec.relation_events;
                job.excludes = rec.excludes.empty() ? nullptr : rec.excludes.data();
                job.exclude_count = rec.excludes.size();
                job.system_name = rec.name;
                job.write_keys = rec.write_keys.empty() ? nullptr : rec.write_keys.data();
                job.write_count = rec.write_keys.size();
                job.read_keys = rec.read_keys.empty() ? nullptr : rec.read_keys.data();
                job.read_count = rec.read_keys.size();
                job.access_status = &rec.access_status;
                job.access_error = &rec.access_error;
                job.pending_removes = &rec.pending_removes;
                job.pending_enables = &rec.pending_enables;
                job.pending_track_changed = &rec.pending_track_changed;
                job.pending_track_added = &rec.pending_track_added;
                job.dt = dt;
                jobs.push_back(job);
            }

            bool declared_access = false;

            for (const Impl::SystemJob& job : jobs)
            {
                if (job.write_count > 0 || job.read_count > 0)
                {
                    declared_access = true;
                    break;
                }
            }

            const bool parallel = threads > 1 && jobs.size() > 1 && declared_access;

            if (!parallel)
            {
                for (Impl::SystemJob& job : jobs)
                {
                    run_system_job(&job);
                }
            }
            else
            {
                if (!impl_->thread_pool_)
                {
                    impl_->thread_pool_ = std::make_unique<detail::ThreadPool>(threads);
                }

                std::vector<detail::ThreadPool::Task> tasks(jobs.size());

                for (std::size_t i = 0; i < jobs.size(); ++i)
                {
                    tasks[i].fn = &World::run_system_job;
                    tasks[i].user = &jobs[i];
                }

                impl_->thread_pool_->run(tasks.data(), tasks.size());
            }

            impl_->current_commands_ = nullptr;

            for (const auto& entry : wave.systems)
            {
                Impl::SystemRecord& rec = impl_->systems_[entry.index];

                for (const ComponentTypeId id : rec.pending_track_changed)
                {
                    impl_->note_track_changed(id);
                }

                for (const ComponentTypeId id : rec.pending_track_added)
                {
                    impl_->note_track_added(id);
                }

                rec.pending_track_changed.clear();
                rec.pending_track_added.clear();
            }

            ++impl_->defer_observer_drain_;

            for (const auto& entry : wave.systems)
            {
                Impl::SystemRecord& rec = impl_->systems_[entry.index];
                apply_system_deferred(entry.index);
                impl_->playback_record_ = &rec;
                static_cast<void>(play_commands(&rec.commands));
                impl_->playback_record_ = nullptr;
                rec.commands.clear();

                if (impl_->arrays_ != nullptr)
                {
                    arrays_drain_system(entry.index);
                }

                if (!rec.relation_events.empty())
                {
                    impl_->relation_queue_.insert(impl_->relation_queue_.end(),
                                                  rec.relation_events.begin(),
                                                  rec.relation_events.end());
                    rec.relation_events.clear();

                    if (!impl_->relation_draining_ && !impl_->hold_relation_observers_)
                    {
                        impl_->drain_relation_events();
                    }

                    if (!impl_->relation_draining_ && impl_->relation_overflow_)
                    {
                        impl_->relation_overflow_ = false;
                        impl_->last_status_ = EStatus::Internal;
                    }
                }

                if (impl_->messages_ != nullptr)
                {
                    impl_->messages_->commit_pending(entry.index);
                }

                for (const ModifiedMark& m : rec.modified)
                {
                    impl_->modified_.push_back(m);
                }

                rec.modified.clear();
            }

            --impl_->defer_observer_drain_;
            drain_status = drain_observers();

            if (drain_status != EStatus::Ok)
            {
                impl_->in_update_ = false;
                impl_->last_status_ = drain_status;
                return drain_status;
            }

            for (const auto& entry : wave.systems)
            {
                const Impl::SystemRecord& rec = impl_->systems_[entry.index];

                if (rec.access_status != EStatus::Ok)
                {
                    impl_->last_status_ = rec.access_status;
                    impl_->last_error_ = rec.access_error;
                    impl_->in_update_ = false;
                    return rec.access_status;
                }
            }
        }

        impl_->stripping_ = true;
        ++impl_->defer_observer_drain_;
        const EStatus strip_status = impl_->strip_one_frame(*this);
        --impl_->defer_observer_drain_;
        drain_status = drain_observers();
        impl_->stripping_ = false;
        impl_->in_update_ = false;

        if (strip_status != EStatus::Ok)
        {
            impl_->last_status_ = strip_status;
            return strip_status;
        }

        if (drain_status != EStatus::Ok)
        {
            return drain_status;
        }

        impl_->store_.clear_change_marks();

        if (impl_->relations_ != nullptr)
        {
            impl_->relations_->clear_marks();
        }

        if (impl_->messages_ != nullptr)
        {
            impl_->messages_->clear_committed();
        }

        ++impl_->frame_;
        return EStatus::Ok;
    }

    const char* World::last_error() const
    {
        return impl_->last_error_.c_str();
    }

    EStatus World::last_status() const
    {
        return impl_->last_status_;
    }

    FrameIndex World::frame() const
    {
        return impl_->frame_;
    }

    void World::begin_frame()
    {
        impl_->commands_.clear();
    }

    void World::end_frame()
    {
        static_cast<void>(play_commands(&impl_->commands_));
        impl_->commands_.clear();
    }
} // namespace ecs

#include "testing.hpp"
#include "world_impl.hpp"

namespace ecs {
namespace {

struct SystemJob {
    World* world = nullptr;
    void (*update)(void*, SystemContext&) = nullptr;
    void* instance = nullptr;
    detail::CommandBuffer* commands = nullptr;
    std::vector<ModifiedMark>* modified = nullptr;
    const ComponentTypeId* excludes = nullptr;
    std::size_t exclude_count = 0;
    float dt = 0.f;
};

} // namespace

thread_local detail::CommandBuffer* t_commands = nullptr;
thread_local const ComponentTypeId* t_query_excludes = nullptr;
thread_local std::size_t t_query_exclude_count = 0;
thread_local std::vector<ModifiedMark>* t_modified = nullptr;

namespace {

using RegisterDescFn =
    Status (*)(World&, const char*, std::uint32_t, std::uint32_t, ComponentFlags);

RegisterDescFn& erased_component_registrar() {
    static RegisterDescFn fn = nullptr;
    return fn;
}

} // namespace

World::World(WorldConfig config)
    : impl_(std::make_unique<Impl>(config)) {
    // The private registrar is reachable from ecs::testing in this translation unit.
    erased_component_registrar() = [](World& world,
                                      const char* name,
                                      std::uint32_t size,
                                      std::uint32_t align,
                                      ComponentFlags flags) {
        return world.register_component_desc(name, size, align, flags);
    };
}

namespace testing {

Status register_component_desc(World& world, ComponentDesc desc) {
    const RegisterDescFn fn = erased_component_registrar();
    if (fn == nullptr) {
        return Status::Internal;
    }
    return fn(world, desc.name, desc.size, desc.align, desc.flags);
}

} // namespace testing

World::World(World&&) noexcept = default;
World& World::operator=(World&&) noexcept = default;
World::~World() = default;

Status World::build() {
    impl_->last_error_.clear();
    const Status s = impl_->components_.build();
    if (s != Status::Ok) {
        return s;
    }
    impl_->refresh_store_infos();
    impl_->refresh_singletons();

    std::vector<std::size_t> order(impl_->systems_.size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        order[i] = i;
    }
    std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        return std::string_view(impl_->systems_[a].name) <
               std::string_view(impl_->systems_[b].name);
    });
    for (std::size_t i = 0; i < order.size(); ++i) {
        impl_->systems_[order[i]].id = static_cast<SystemId>(i);
    }

    auto resolve_keys = [&](const std::vector<const void*>& keys,
                            std::vector<ComponentTypeId>& out) {
        out.clear();
        out.reserve(keys.size());
        for (const void* key : keys) {
            const auto info = impl_->components_.type_info(key);
            if (!info.has_value()) {
                continue;
            }
            if (has_flag(info.value().flags, ComponentFlags::Singleton)) {
                continue;
            }
            out.push_back(info.value().id);
        }
    };
    auto resolve_access = [&](const std::vector<const void*>& keys,
                              std::vector<ComponentTypeId>& out) {
        out.clear();
        out.reserve(keys.size());
        for (const void* key : keys) {
            const auto info = impl_->components_.type_info(key);
            if (!info.has_value()) {
                continue;
            }
            out.push_back(info.value().id);
        }
        Impl::sort_unique(out);
    };
    for (Impl::SystemRecord& rec : impl_->systems_) {
        resolve_keys(rec.write_keys, rec.writes);
        resolve_keys(rec.read_keys, rec.reads);
        resolve_keys(rec.exclude_keys, rec.excludes);
    }

    std::vector<detail::ScheduleEntry> entries;
    entries.reserve(impl_->systems_.size());
    for (std::size_t i = 0; i < impl_->systems_.size(); ++i) {
        const Impl::SystemRecord& rec = impl_->systems_[i];
        detail::ScheduleEntry entry;
        entry.id = rec.id;
        entry.phase = rec.phase;
        entry.index = i;
        entry.name = rec.name;
        entry.depends_on.reserve(rec.depends_on_keys.size());
        for (const void* key : rec.depends_on_keys) {
            bool found = false;
            for (const Impl::SystemRecord& other : impl_->systems_) {
                if (other.key == key) {
                    entry.depends_on.push_back(other.id);
                    found = true;
                    break;
                }
            }
            if (!found) {
                impl_->built_ = false;
                impl_->scheduler_.clear();
                return Status::InvalidSystem;
            }
        }
        resolve_access(rec.write_keys, entry.writes);
        resolve_access(rec.read_keys, entry.reads);
        entries.push_back(std::move(entry));
    }

    std::vector<const char*> component_names(impl_->components_.type_count(), "");
    for (std::size_t i = 0; i < component_names.size(); ++i) {
        component_names[i] = impl_->components_.name_at(i);
    }
    const Status baked = impl_->scheduler_.bake(std::move(entries),
                                                impl_->config_.strict_unspecified_conflicts,
                                                component_names);
    if (baked != Status::Ok) {
        impl_->last_error_ = impl_->scheduler_.last_error();
        impl_->built_ = false;
        return baked;
    }
    impl_->built_ = true;
    return Status::Ok;
}

void World::run_system_job(void* user) {
    auto* job = static_cast<SystemJob*>(user);
    if (job == nullptr || job->world == nullptr || job->commands == nullptr) {
        return;
    }
    job->commands->clear();
    t_commands = job->commands;
    t_modified = job->modified;
    t_query_excludes = job->excludes;
    t_query_exclude_count = job->exclude_count;
    if (t_modified != nullptr) {
        t_modified->clear();
    }
    SystemContext ctx(*job->world, job->dt);
    if (job->update != nullptr && job->instance != nullptr) {
        job->update(job->instance, ctx);
    }
    t_query_excludes = nullptr;
    t_query_exclude_count = 0;
    t_modified = nullptr;
    t_commands = nullptr;
}

Status World::update(float dt) {
    impl_->dt_ = dt;
    if (!impl_->built_) {
        const Status s = build();
        if (s != Status::Ok) {
            return s;
        }
    }
    impl_->in_update_ = true;
    Status drain_status = drain_observers();
    if (drain_status != Status::Ok) {
        impl_->in_update_ = false;
        return drain_status;
    }
    const std::uint32_t threads = impl_->resolved_threads();
    for (const auto& wave : impl_->scheduler_.waves()) {
        std::vector<SystemJob> jobs(wave.systems.size());
        for (std::size_t i = 0; i < wave.systems.size(); ++i) {
            Impl::SystemRecord& rec = impl_->systems_[wave.systems[i].index];
            rec.commands.clear();
            rec.commands.set_pending_origin(rec.id);
            rec.modified.clear();
            jobs[i].world = this;
            jobs[i].update = rec.update;
            jobs[i].instance = rec.instance ? rec.instance.get() : nullptr;
            jobs[i].commands = &rec.commands;
            jobs[i].modified = &rec.modified;
            jobs[i].excludes = rec.excludes.empty() ? nullptr : rec.excludes.data();
            jobs[i].exclude_count = rec.excludes.size();
            jobs[i].dt = dt;
        }

        bool declared_access = false;
        for (const auto& entry : wave.systems) {
            const Impl::SystemRecord& rec = impl_->systems_[entry.index];
            if (!rec.write_keys.empty() || !rec.read_keys.empty()) {
                declared_access = true;
                break;
            }
        }
        const bool parallel = threads > 1 && wave.systems.size() > 1 && declared_access;
        if (!parallel) {
            for (SystemJob& job : jobs) {
                run_system_job(&job);
            }
        } else {
            if (!impl_->thread_pool_) {
                impl_->thread_pool_ = std::make_unique<detail::ThreadPool>(threads);
            }
            std::vector<detail::ThreadPool::Task> tasks(jobs.size());
            for (std::size_t i = 0; i < jobs.size(); ++i) {
                tasks[i].fn = &World::run_system_job;
                tasks[i].user = &jobs[i];
            }
            impl_->thread_pool_->run(tasks.data(), tasks.size());
        }

        t_commands = nullptr;
        impl_->current_commands_ = nullptr;
        ++impl_->defer_observer_drain_;
        for (const auto& entry : wave.systems) {
            Impl::SystemRecord& rec = impl_->systems_[entry.index];
            static_cast<void>(play_commands(&rec.commands));
            rec.commands.clear();
            for (const ModifiedMark& m : rec.modified) {
                impl_->modified_.push_back(m);
                if (m.entity.index != 0 && m.entity.index < impl_->locations_.size() &&
                    impl_->pool_.alive(m.entity)) {
                    const Impl::Location& loc = impl_->locations_[m.entity.index];
                    impl_->store_.set_dirty(loc.archetype, loc.row, true);
                }
            }
            rec.modified.clear();
        }
        --impl_->defer_observer_drain_;
        drain_status = drain_observers();
        if (drain_status != Status::Ok) {
            impl_->in_update_ = false;
            return drain_status;
        }
    }

    impl_->stripping_ = true;
    ++impl_->defer_observer_drain_;
    impl_->strip_one_frame(*this);
    --impl_->defer_observer_drain_;
    drain_status = drain_observers();
    impl_->stripping_ = false;
    impl_->in_update_ = false;
    if (drain_status != Status::Ok) {
        return drain_status;
    }
    ++impl_->frame_;
    return Status::Ok;
}

const char* World::last_error() const {
    return impl_->last_error_.c_str();
}

FrameIndex World::frame() const {
    return impl_->frame_;
}

void World::begin_frame() {
    impl_->commands_.clear();
}

void World::end_frame() {
    static_cast<void>(play_commands(&impl_->commands_));
    impl_->commands_.clear();
}

} // namespace ecs

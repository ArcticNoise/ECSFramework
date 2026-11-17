#include "part_emit.hpp"
#include "world_impl.hpp"

#include <utility>
#include <vector>

namespace
{
    template <typename T>
    void append_ids(std::vector<T>* dest, const std::vector<T>& src)
    {
        if (dest == nullptr || src.empty())
        {
            return;
        }

        dest->insert(dest->end(), src.begin(), src.end());
    }

    void replay_emits(ecs::detail::MessageStore& store,
                      bool pending,
                      std::size_t system,
                      const ecs::detail::PartEmitLane& lane)
    {
        std::size_t offset = 0;

        for (std::size_t i = 0; i < lane.ids.size(); ++i)
        {
            const std::uint32_t size = lane.sizes[i];
            const void* bytes = nullptr;

            if (size > 0)
            {
                bytes = lane.bytes.data() + offset;
                offset += size;
            }

            if (pending)
            {
                static_cast<void>(store.emit_pending(system, lane.ids[i], bytes));
            }
            else
            {
                static_cast<void>(store.emit(lane.ids[i], bytes));
            }
        }
    }
} // namespace

namespace ecs::detail
{
    void record_part_emit(PartEmitLane& lane,
                          std::uint16_t id,
                          std::uint32_t size,
                          const void* bytes)
    {
        lane.ids.push_back(id);
        lane.sizes.push_back(size);

        if (size > 0 && bytes != nullptr)
        {
            const auto* src = static_cast<const std::byte*>(bytes);
            lane.bytes.insert(lane.bytes.end(), src, src + size);
        }
    }
} // namespace ecs::detail

namespace ecs
{
    void World::parallel_run(const ParallelChunk* chunks,
                             std::uint32_t count,
                             bool may_split,
                             void* user,
                             void (*run_range)(void*, const ParallelChunk*, std::uint32_t))
    {
        if (count == 0)
        {
            return;
        }

        Commands* dest = impl_->active_commands(impl_->current_commands_);
        const SystemId origin = dest->pending_origin();
        const EntityIndex cursor = dest->pending_cursor();
        const EntityIndex already = dest->pending_creates();
        const EntityIndex stride =
            impl_->config_.max_entities < 2 ? 2 : impl_->config_.max_entities;
        const std::uint32_t threads = impl_->resolved_threads();
        std::uint32_t parts = threads < count ? threads : count;

        // Parts need disjoint pending id ranges of stride ids below the pending flag.
        if (!may_split || parts < 2 ||
            (impl_->thread_pool_ != nullptr && impl_->thread_pool_->busy()) ||
            cursor >= detail::kPendingFlag || stride > (detail::kPendingFlag - cursor) / parts)
        {
            parts = 1;
        }

        if (parts > 1 && impl_->thread_pool_ == nullptr)
        {
            impl_->thread_pool_ = std::make_unique<detail::ThreadPool>(threads);
        }

        // A part's set_mark must never resize the page list another part reads.
        if (parts > 1 && impl_->store_.tracks())
        {
            for (std::uint32_t i = 0; i < count; ++i)
            {
                static_cast<void>(
                    impl_->store_.mark_page(chunks[i].archetype, chunks[i].chunk, true));
            }
        }

        Impl::ThreadFrame snap{};

        if (Impl::ThreadFrame* frame = impl_->thread_frame())
        {
            snap = *frame;
        }
        else
        {
            snap.system_name = "parallel_each";
        }

        struct PartState
        {
            Commands commands;
            std::vector<ModifiedMark> modified;
            std::vector<ObserverId> removes;
            std::vector<std::pair<const void*, bool>> enables;
            std::vector<ComponentTypeId> track_changed;
            std::vector<ComponentTypeId> track_added;
            EStatus status = EStatus::Ok;
            std::string error;
            detail::PartEmitLane emits;
        };

        struct PartJob
        {
            World* world = nullptr;
            PartState* part = nullptr;
            const ParallelChunk* chunk_list = nullptr;
            std::uint32_t begin = 0;
            std::uint32_t end = 0;
            void* user = nullptr;
            void (*run_range)(void*, const ParallelChunk*, std::uint32_t) = nullptr;
            Impl::ThreadFrame snap{};
            SystemId origin = 0;
            EntityIndex base = 1;
            EntityIndex already = 0;
        };

        std::vector<PartState> states(parts);
        std::vector<PartJob> jobs(parts);
        std::vector<detail::ThreadPool::Task> tasks(parts);

        for (std::uint32_t i = 0; i < parts; ++i)
        {
            const std::uint32_t begin =
                static_cast<std::uint32_t>((static_cast<std::uint64_t>(i) * count) / parts);
            const std::uint32_t end =
                static_cast<std::uint32_t>((static_cast<std::uint64_t>(i + 1) * count) / parts);
            jobs[i].world = this;
            jobs[i].part = &states[i];
            jobs[i].chunk_list = chunks;
            jobs[i].begin = begin;
            jobs[i].end = end;
            jobs[i].user = user;
            jobs[i].run_range = run_range;
            jobs[i].snap = snap;
            jobs[i].origin = origin;
            jobs[i].base = cursor + static_cast<EntityIndex>(i) * stride;
            jobs[i].already = already;
            tasks[i].fn = [](void* task_user)
            {
                auto* job = static_cast<PartJob*>(task_user);
                detail::PartEmitLane* const outer_lane = detail::part_emit_lane();
                detail::set_part_emit_lane(&job->part->emits);
                const World* const previous = t_running_world;
                t_running_world = job->world;
                Impl::ThreadFrame* part_frame = job->world->impl_->push_thread_frame();
                *part_frame = job->snap;
                part_frame->commands = &job->part->commands;
                part_frame->modified = &job->part->modified;
                part_frame->access_status = &job->part->status;
                part_frame->access_error = &job->part->error;
                part_frame->pending_removes = &job->part->removes;
                part_frame->pending_enables = &job->part->enables;
                part_frame->pending_track_changed = &job->part->track_changed;
                part_frame->pending_track_added = &job->part->track_added;
                job->part->commands.set_pending_origin(job->origin);
                job->part->commands.arm_part(job->base, job->already);
                job->run_range(job->user, job->chunk_list + job->begin, job->end - job->begin);
                detail::set_part_emit_lane(outer_lane);
                job->world->impl_->pop_thread_frame();
                t_running_world = previous;
            };
            tasks[i].user = &jobs[i];
        }

        if (parts == 1)
        {
            tasks[0].fn(tasks[0].user);
        }
        else
        {
            impl_->thread_pool_->run(tasks.data(), tasks.size());
        }

        Impl::ThreadFrame* frame = impl_->thread_frame();
        detail::PartEmitLane* const outer_lane = detail::part_emit_lane();
        EStatus first_status = EStatus::Ok;
        std::string first_error;

        for (std::uint32_t i = 0; i < parts; ++i)
        {
            PartState& part = states[i];

            dest->take_from(part.commands, jobs[i].base, already);

            if (frame != nullptr && frame->modified != nullptr)
            {
                frame->modified->insert(frame->modified->end(),
                                        part.modified.begin(),
                                        part.modified.end());
            }
            else
            {
                impl_->modified_.insert(impl_->modified_.end(),
                                        part.modified.begin(),
                                        part.modified.end());
            }

            if (frame != nullptr)
            {
                append_ids(frame->pending_removes, part.removes);
                append_ids(frame->pending_enables, part.enables);
                append_ids(frame->pending_track_changed, part.track_changed);
                append_ids(frame->pending_track_added, part.track_added);
            }
            else
            {
                for (const ObserverId id : part.removes)
                {
                    static_cast<void>(remove_observer_now(id));
                }

                for (const auto& [key, enabled] : part.enables)
                {
                    static_cast<void>(set_system_enabled_impl(key, enabled));
                }

                for (const ComponentTypeId id : part.track_changed)
                {
                    impl_->note_track_changed(id);
                }

                for (const ComponentTypeId id : part.track_added)
                {
                    impl_->note_track_added(id);
                }
            }

            if (outer_lane != nullptr)
            {
                outer_lane->ids.insert(outer_lane->ids.end(),
                                       part.emits.ids.begin(),
                                       part.emits.ids.end());
                outer_lane->sizes.insert(outer_lane->sizes.end(),
                                         part.emits.sizes.begin(),
                                         part.emits.sizes.end());
                outer_lane->bytes.insert(outer_lane->bytes.end(),
                                         part.emits.bytes.begin(),
                                         part.emits.bytes.end());
            }
            else if (impl_->messages_ != nullptr)
            {
                replay_emits(*impl_->messages_, snap.enforce_access, snap.system_index, part.emits);
            }

            if (first_status == EStatus::Ok && part.status != EStatus::Ok)
            {
                first_status = part.status;
                first_error = std::move(part.error);
            }
        }

        if (first_status == EStatus::Ok)
        {
            return;
        }

        if (frame == nullptr)
        {
            impl_->last_status_ = first_status;
            impl_->last_error_ = std::move(first_error);
        }
        else if (frame->access_status != nullptr && *frame->access_status == EStatus::Ok)
        {
            *frame->access_status = first_status;

            if (frame->access_error != nullptr)
            {
                *frame->access_error = std::move(first_error);
            }
        }
    }
} // namespace ecs

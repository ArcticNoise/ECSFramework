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

namespace ecs
{
    const World* World::parallel_swap_running(const World* next)
    {
        const World* previous = t_running_world;
        t_running_world = next;
        return previous;
    }

    bool World::parallel_launch(
        const ParallelChunk* chunks,
        std::uint32_t count,
        void* user,
        void (*run_range)(void*, World&, const ParallelChunk*, std::uint32_t))
    {
        if (chunks == nullptr || run_range == nullptr || count < 2)
        {
            return false;
        }

        const std::uint32_t threads = impl_->resolved_threads();

        if (threads < 2)
        {
            return false;
        }

        if (impl_->thread_pool_ != nullptr && impl_->thread_pool_->busy())
        {
            return false;
        }

        Commands* dest = impl_->active_commands(impl_->current_commands_);
        const SystemId origin = dest != nullptr ? dest->pending_origin() : 0;
        const EntityIndex cursor = dest != nullptr ? dest->pending_cursor() : 1;
        const EntityIndex already = dest != nullptr ? dest->pending_creates() : 0;
        EntityIndex stride = impl_->config_.max_entities;

        if (stride < 2)
        {
            stride = 2;
        }

        std::uint32_t parts = threads;

        if (parts > count)
        {
            parts = count;
        }

        if (cursor >= detail::kPendingFlag || parts == 0 ||
            stride > (detail::kPendingFlag - cursor) / parts)
        {
            return false;
        }

        if (impl_->thread_pool_ == nullptr)
        {
            impl_->thread_pool_ = std::make_unique<detail::ThreadPool>(threads);
        }

        if (impl_->thread_pool_->worker_count() < 2)
        {
            return false;
        }

        parts = impl_->thread_pool_->worker_count();

        if (parts > count)
        {
            parts = count;
        }

        if (stride > (detail::kPendingFlag - cursor) / parts)
        {
            return false;
        }

        if (impl_->store_.tracks())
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
            void (*run_range)(void*, World&, const ParallelChunk*, std::uint32_t) = nullptr;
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

                if (job == nullptr || job->world == nullptr || job->part == nullptr ||
                    job->run_range == nullptr)
                {
                    return;
                }

                detail::set_part_emit_lane(&job->part->emits);
                const World* const previous = job->world->parallel_swap_running(job->world);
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
                job->run_range(job->user,
                               *job->world,
                               job->chunk_list + job->begin,
                               job->end - job->begin);
                detail::set_part_emit_lane(nullptr);
                job->world->impl_->pop_thread_frame();
                static_cast<void>(job->world->parallel_swap_running(previous));
            };
            tasks[i].user = &jobs[i];
        }

        impl_->thread_pool_->run(tasks.data(), tasks.size());

        Impl::ThreadFrame* frame = impl_->thread_frame();

        for (std::uint32_t i = 0; i < parts; ++i)
        {
            PartState& part = states[i];

            if (dest != nullptr)
            {
                dest->take_from(part.commands, jobs[i].base, already);
            }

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
                for (const ComponentTypeId id : part.track_changed)
                {
                    impl_->note_track_changed(id);
                }

                for (const ComponentTypeId id : part.track_added)
                {
                    impl_->note_track_added(id);
                }
            }

            if (impl_->messages_ != nullptr)
            {
                replay_emits(*impl_->messages_, snap.enforce_access, snap.system_index, part.emits);
            }

            if (frame != nullptr && frame->access_status != nullptr &&
                *frame->access_status == EStatus::Ok && part.status != EStatus::Ok)
            {
                *frame->access_status = part.status;

                if (frame->access_error != nullptr)
                {
                    *frame->access_error = std::move(part.error);
                }
            }
        }

        return true;
    }
} // namespace ecs

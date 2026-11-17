#pragma once

#include "archetype.hpp"
#include "command_buffer.hpp"
#include "component_registry.hpp"
#include "entity_pool.hpp"
#include "message_store.hpp"
#include "prefab_store.hpp"
#include "relation_store.hpp"
#include "scheduler.hpp"
#include "thread_pool.hpp"

#include <ecs/ComponentSerializer.hpp>
#include <ecs/EComponentFlags.hpp>
#include <ecs/World.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <new>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace ecs
{
    struct ModifiedMark
    {
        Entity entity{};
        ComponentTypeId type = 0;
    };

    class World::Impl
    {
    public:
        struct Location
        {
            detail::ArchetypeId archetype = 0;
            std::uint32_t row = 0;
        };

        explicit Impl(WorldConfig config)
            : config_(config),
              pool_(config.max_entities),
              store_(config.chunk_bytes, nullptr, 0),
              locations_(config.max_entities)
        {
        }

        [[nodiscard]] bool resolve_regular(const void* type_key,
                                           ComponentTypeId& id,
                                           EStatus& status) const
        {
            const auto info = components_.type_info(type_key);

            if (!info.has_value())
            {
                status = EStatus::InvalidComponent;
                return false;
            }

            if (has_flag(info.value().flags, EComponentFlags::Singleton))
            {
                status = EStatus::IsSingleton;
                return false;
            }

            id = info.value().id;
            status = EStatus::Ok;
            return true;
        }

        [[nodiscard]] bool resolve_singleton(const void* type_key,
                                             ComponentTypeId& id,
                                             EStatus& status) const
        {
            const auto info = components_.type_info(type_key);

            if (!info.has_value())
            {
                status = EStatus::InvalidComponent;
                return false;
            }

            if (!has_flag(info.value().flags, EComponentFlags::Singleton))
            {
                status = EStatus::NotSingleton;
                return false;
            }

            id = info.value().id;
            status = EStatus::Ok;
            return true;
        }

        [[nodiscard]] bool validate_regular_id(ComponentTypeId id, EStatus& status) const
        {
            if (id >= components_.type_count())
            {
                status = EStatus::InvalidComponent;
                return false;
            }

            const auto t = components_.type_at(id);

            if (has_flag(t.flags, EComponentFlags::Singleton))
            {
                status = EStatus::IsSingleton;
                return false;
            }

            status = EStatus::Ok;
            return true;
        }

        [[nodiscard]] bool validate_singleton_id(ComponentTypeId id, EStatus& status) const
        {
            if (id >= components_.type_count())
            {
                status = EStatus::InvalidComponent;
                return false;
            }

            const auto t = components_.type_at(id);

            if (!has_flag(t.flags, EComponentFlags::Singleton))
            {
                status = EStatus::NotSingleton;
                return false;
            }

            status = EStatus::Ok;
            return true;
        }

        void apply_swap(Entity moved, detail::ArchetypeId archetype, std::uint32_t row)
        {
            if (moved.is_null())
            {
                return;
            }

            locations_[moved.index].archetype = archetype;
            locations_[moved.index].row = row;
        }

        void detach(Entity entity)
        {
            if (any_track())
            {
                detach_tracked(entity);
                return;
            }

            Location& loc = locations_[entity.index];
            const Entity moved = store_.erase_swap(loc.archetype, loc.row);
            apply_swap(moved, loc.archetype, loc.row);
            loc = Location{};
        }

        void move_to(Entity entity, detail::ArchetypeId dst)
        {
            Location& loc = locations_[entity.index];
            const detail::ArchetypeId src = loc.archetype;
            const std::uint32_t src_row = loc.row;
            const std::uint32_t dst_row = store_.insert(dst, entity);
            store_.copy_row(src, src_row, dst, dst_row);
            const Entity moved = store_.erase_swap(src, src_row);
            apply_swap(moved, src, src_row);
            loc.archetype = dst;
            loc.row = dst_row;
        }

        struct AlignedDeleter
        {
            std::size_t alignment = 16;

            void operator()(std::byte* ptr) const noexcept
            {
                if (ptr != nullptr)
                {
                    ::operator delete(ptr, std::align_val_t{alignment});
                }
            }
        };

        struct SingletonSlot
        {
            // See Chunk::data_: nested deleters need an explicit unique_ptr constructor.
            std::unique_ptr<std::byte, AlignedDeleter> data{nullptr, AlignedDeleter{}};
            std::uint32_t size = 0;
            bool present = false;
        };

        struct EventBlob
        {
            std::unique_ptr<std::byte, AlignedDeleter> storage{nullptr, AlignedDeleter{64}};
            std::size_t size = 0;
            std::size_t cap = 0;
            std::size_t alignment = 64;

            [[nodiscard]] std::byte* data()
            {
                return storage.get();
            }
            [[nodiscard]] const std::byte* data() const
            {
                return storage.get();
            }
            [[nodiscard]] std::size_t byte_size() const
            {
                return size;
            }

            void clear()
            {
                size = 0;
            }

            void swap(EventBlob& other) noexcept
            {
                storage.swap(other.storage);
                std::swap(size, other.size);
                std::swap(cap, other.cap);
                std::swap(alignment, other.alignment);
            }

            std::size_t append(const void* bytes, std::size_t nbytes, std::size_t align)
            {
                if (align < 1)
                {
                    align = 1;
                }

                if (align > alignment)
                {
                    reallocate(std::max(cap, size + nbytes + align), align);
                }

                std::size_t offset = size;
                const std::size_t rem = offset % align;

                if (rem != 0)
                {
                    offset += align - rem;
                }

                const std::size_t need = offset + nbytes;

                if (need > cap)
                {
                    std::size_t ncap = cap == 0 ? 256 : cap;

                    while (ncap < need)
                    {
                        ncap *= 2;
                    }

                    reallocate(ncap, alignment);
                }

                if (bytes != nullptr && nbytes != 0 && storage)
                {
                    std::memcpy(storage.get() + offset, bytes, nbytes);
                }

                size = need;
                return offset;
            }

        private:
            void reallocate(std::size_t ncap, std::size_t nalign)
            {
                if (nalign < 16)
                {
                    nalign = 16;
                }

                void* p = ::operator new(ncap, std::align_val_t{nalign});
                auto next = std::unique_ptr<std::byte, AlignedDeleter>(static_cast<std::byte*>(p),
                                                                       AlignedDeleter{nalign});

                if (storage && size > 0)
                {
                    std::memcpy(next.get(), storage.get(), size);
                }

                storage = std::move(next);
                cap = ncap;
                alignment = nalign;
            }
        };

        struct SystemInstanceDeleter
        {
            void (*destruct)(void*) = nullptr;
            std::size_t alignment = 1;

            void operator()(std::byte* ptr) const noexcept
            {
                if (ptr == nullptr)
                {
                    return;
                }

                if (destruct != nullptr)
                {
                    destruct(ptr);
                }

                ::operator delete(ptr, std::align_val_t{alignment});
            }
        };

        struct RelationEvent
        {
            EObserverKind kind = EObserverKind::Added;
            const void* type_key = nullptr;
            Entity source{};
            Entity target{};
        };

        struct SystemRecord
        {
            const void* key = nullptr;
            const char* name = "";
            EPhase phase = EPhase::Update;
            SystemId id = 0;
            void (*update)(void*, SystemContext&) = nullptr;
            // See Chunk::data_: nested deleters need an explicit unique_ptr constructor.
            std::unique_ptr<std::byte, SystemInstanceDeleter> instance{nullptr,
                                                                       SystemInstanceDeleter{}};
            std::vector<const void*> write_keys;
            std::vector<const void*> read_keys;
            std::vector<const void*> exclude_keys;
            std::vector<const void*> depends_on_keys;
            std::vector<ComponentTypeId> writes;
            std::vector<ComponentTypeId> reads;
            std::vector<ComponentTypeId> excludes;
            Commands commands;
            std::vector<ModifiedMark> modified;
            std::vector<ObserverId> pending_removes;
            std::vector<std::pair<const void*, bool>> pending_enables;
            std::vector<ComponentTypeId> pending_track_changed;
            std::vector<ComponentTypeId> pending_track_added;
            EStatus access_status = EStatus::Ok;
            std::string access_error;
            bool enabled = true;
            std::vector<RelationEvent> relation_events;
        };

        struct SystemJob
        {
            World* world = nullptr;
            std::size_t system_index = 0;
            void (*update)(void*, SystemContext&) = nullptr;
            void* instance = nullptr;
            Commands* commands = nullptr;
            std::vector<ModifiedMark>* modified = nullptr;
            const ComponentTypeId* excludes = nullptr;
            std::size_t exclude_count = 0;
            const char* system_name = nullptr;
            const void* const* write_keys = nullptr;
            std::size_t write_count = 0;
            const void* const* read_keys = nullptr;
            std::size_t read_count = 0;
            EStatus* access_status = nullptr;
            std::string* access_error = nullptr;
            std::vector<ObserverId>* pending_removes = nullptr;
            std::vector<std::pair<const void*, bool>>* pending_enables = nullptr;
            std::vector<ComponentTypeId>* pending_track_changed = nullptr;
            std::vector<ComponentTypeId>* pending_track_added = nullptr;
            float dt = 0.f;
            std::vector<RelationEvent>* relation_events = nullptr;
        };

        struct ThreadFrame
        {
            std::size_t system_index = 0;
            Commands* commands = nullptr;
            std::vector<ModifiedMark>* modified = nullptr;
            const ComponentTypeId* excludes = nullptr;
            std::size_t exclude_count = 0;
            const void* const* write_keys = nullptr;
            std::size_t write_count = 0;
            const void* const* read_keys = nullptr;
            std::size_t read_count = 0;
            const char* system_name = nullptr;
            EStatus* access_status = nullptr;
            std::string* access_error = nullptr;
            std::vector<ObserverId>* pending_removes = nullptr;
            std::vector<std::pair<const void*, bool>>* pending_enables = nullptr;
            std::vector<ComponentTypeId>* pending_track_changed = nullptr;
            std::vector<ComponentTypeId>* pending_track_added = nullptr;
            bool enforce_access = false;
            std::vector<RelationEvent>* relation_events = nullptr;
        };

        struct ThreadSlot
        {
            const Impl* impl = nullptr;
            std::deque<ThreadFrame> stack;
        };

        ThreadFrame* push_thread_frame();
        void pop_thread_frame();
        [[nodiscard]] ThreadFrame* thread_frame() const;
        [[nodiscard]] static ThreadFrame* current_thread_frame();
        [[nodiscard]] Commands* active_commands(Commands* fallback) const;
        static std::deque<ThreadSlot>& thread_slots();
        static std::vector<ThreadFrame*>& thread_frame_stack();

        void refresh_store_infos()
        {
            std::vector<detail::ComponentInfo> infos;
            const std::size_t n = components_.type_count();
            infos.reserve(n);

            for (std::size_t i = 0; i < n; ++i)
            {
                const auto t = components_.type_at(i);

                if (has_flag(t.flags, EComponentFlags::Singleton))
                {
                    continue;
                }

                infos.push_back(detail::ComponentInfo{t.id, t.size, t.align});
            }

            store_.set_component_infos(infos.empty() ? nullptr : infos.data(), infos.size());
        }

        void refresh_singletons()
        {
            std::vector<SingletonSlot> previous = std::move(singletons_);
            singletons_.clear();
            const std::size_t n = components_.type_count();
            singletons_.resize(n);

            for (std::size_t i = 0; i < n; ++i)
            {
                const auto t = components_.type_at(i);
                SingletonSlot& slot = singletons_[t.id];
                slot.size = t.size;
                slot.present = false;

                if (!has_flag(t.flags, EComponentFlags::Singleton) || t.size == 0)
                {
                    continue;
                }

                std::size_t align = t.align == 0 ? 16 : static_cast<std::size_t>(t.align);

                if (align < 16)
                {
                    align = 16;
                }

                void* p = ::operator new(t.size, std::align_val_t{align});
                slot.data = std::unique_ptr<std::byte, AlignedDeleter>(static_cast<std::byte*>(p),
                                                                       AlignedDeleter{align});

                if (t.id < previous.size())
                {
                    SingletonSlot& old = previous[t.id];

                    if (old.present && old.data && old.size == t.size)
                    {
                        std::memcpy(p, old.data.get(), t.size);
                        slot.present = true;
                    }
                }
            }
        }

        struct QueryCacheEntry
        {
            std::vector<ComponentTypeId> writes;
            std::vector<ComponentTypeId> reads;
            std::vector<ComponentTypeId> excludes;
            std::vector<ComponentTypeId> or_ids;
            std::vector<std::uint32_t> or_groups;
            std::vector<detail::ArchetypeId> matches;
            std::size_t archetype_gen = 0;
        };

        static void sort_unique(std::vector<ComponentTypeId>& ids)
        {
            std::sort(ids.begin(), ids.end());
            ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
        }

        static bool same_ids(const std::vector<ComponentTypeId>& cached,
                             const ComponentTypeId* ids,
                             std::size_t count,
                             std::vector<ComponentTypeId>& scratch)
        {
            scratch.clear();

            if (ids != nullptr && count > 0)
            {
                scratch.assign(ids, ids + count);
            }

            sort_unique(scratch);
            return scratch == cached;
        }

        static void assign_sorted(const ComponentTypeId* ids,
                                  std::size_t count,
                                  std::vector<ComponentTypeId>& out)
        {
            out.clear();

            if (ids != nullptr && count > 0)
            {
                out.assign(ids, ids + count);
            }

            sort_unique(out);
        }

        [[nodiscard]] bool query_accepts(const QueryCacheEntry& entry,
                                         detail::ArchetypeId arch) const
        {
            for (ComponentTypeId t : entry.writes)
            {
                if (!store_.has_type(arch, t))
                {
                    return false;
                }
            }

            for (ComponentTypeId t : entry.reads)
            {
                if (!store_.has_type(arch, t))
                {
                    return false;
                }
            }

            for (ComponentTypeId t : entry.excludes)
            {
                if (store_.has_type(arch, t))
                {
                    return false;
                }
            }

            std::size_t cursor = 0;

            for (const std::uint32_t group : entry.or_groups)
            {
                bool any = false;

                for (std::uint32_t i = 0; i < group; ++i)
                {
                    if (store_.has_type(arch, entry.or_ids[cursor + i]))
                    {
                        any = true;
                        break;
                    }
                }

                if (!any)
                {
                    return false;
                }

                cursor += group;
            }

            return true;
        }

        static void assign_or(const ComponentTypeId* ids,
                              std::size_t id_count,
                              const std::uint32_t* groups,
                              std::size_t group_count,
                              std::vector<ComponentTypeId>& out_ids,
                              std::vector<std::uint32_t>& out_groups)
        {
            out_ids.clear();
            out_groups.clear();

            if (group_count == 0 || ids == nullptr || groups == nullptr)
            {
                return;
            }

            out_ids.assign(ids, ids + id_count);
            out_groups.assign(groups, groups + group_count);
        }

        static bool same_or(const std::vector<ComponentTypeId>& cached_ids,
                            const std::vector<std::uint32_t>& cached_groups,
                            const ComponentTypeId* ids,
                            std::size_t id_count,
                            const std::uint32_t* groups,
                            std::size_t group_count)
        {
            if (cached_groups.size() != group_count || cached_ids.size() != id_count)
            {
                return false;
            }

            if (group_count == 0)
            {
                return true;
            }

            if (ids == nullptr || groups == nullptr)
            {
                return false;
            }

            if (std::memcmp(cached_groups.data(), groups, group_count * sizeof(std::uint32_t)) != 0)
            {
                return false;
            }

            if (id_count == 0)
            {
                return true;
            }

            return std::memcmp(cached_ids.data(), ids, id_count * sizeof(ComponentTypeId)) == 0;
        }

        void extend_query(QueryCacheEntry& entry) const
        {
            const std::size_t n = store_.archetype_count();

            for (std::size_t id = entry.archetype_gen; id < n; ++id)
            {
                const auto arch = static_cast<detail::ArchetypeId>(id);

                if (query_accepts(entry, arch))
                {
                    entry.matches.push_back(arch);
                }
            }

            entry.archetype_gen = n;
        }

        std::size_t copy_matches(const World::QueryIds& ids,
                                 std::uint32_t* out,
                                 std::size_t cap) const;

        EStatus transfer_component_rows(detail::ArchetypeId src,
                                        detail::ArchetypeId dst,
                                        ComponentTypeId removed);

        EStatus strip_one_frame(World& world)
        {
            EStatus status = EStatus::Ok;
            const std::size_t n = components_.type_count();

            for (std::size_t i = 0; i < n; ++i)
            {
                const auto t = components_.type_at(i);

                if (!has_flag(t.flags, EComponentFlags::OneFrame))
                {
                    continue;
                }

                EStatus step = EStatus::Ok;

                if (has_flag(t.flags, EComponentFlags::Singleton))
                {
                    if (t.id < singletons_.size() && singletons_[t.id].present)
                    {
                        step = world.apply_remove_singleton(t.id);
                    }
                }
                else
                {
                    step = world.bulk_remove_type(t.id);
                }

                if (step != EStatus::Ok && status == EStatus::Ok)
                {
                    status = step;
                }
            }

            return status;
        }

        struct ObserverSlot
        {
            EObserverKind kind = EObserverKind::Added;
            const void* type_key = nullptr;
            void* fn = nullptr;
            void (*invoke)(void*, Entity, const void*) = nullptr;
            void (*destroy)(void*) = nullptr;
            std::uint32_t generation = 0;
            bool alive = false;
        };

        struct DeferredObserverDestroy
        {
            std::uint32_t index = 0;
            void* fn = nullptr;
            void (*destroy)(void*) = nullptr;
        };

        struct QueuedEvent
        {
            EObserverKind kind = EObserverKind::Added;
            Entity entity{};
            ComponentTypeId type = 0;
            std::uint32_t size = 0;
            std::uint32_t offset = 0;
        };

        ~Impl()
        {
            for (ObserverSlot& o : observer_slots_)
            {
                if (o.destroy != nullptr && o.fn != nullptr)
                {
                    o.destroy(o.fn);
                    o.fn = nullptr;
                }
            }

            for (DeferredObserverDestroy& pending : observer_deferred_)
            {
                if (pending.destroy != nullptr && pending.fn != nullptr)
                {
                    pending.destroy(pending.fn);
                    pending.fn = nullptr;
                }
            }
        }

        [[nodiscard]] bool observer_live(ObserverId id) const
        {
            if (id.index == 0 || id.index >= observer_slots_.size())
            {
                return false;
            }

            const ObserverSlot& slot = observer_slots_[id.index];
            return slot.alive && slot.generation == id.generation;
        }

        [[nodiscard]] bool has_kind(EObserverKind kind) const
        {
            const auto i = static_cast<std::uint8_t>(kind);
            return i < 3 && observer_kind_count_[i] > 0;
        }

        [[nodiscard]] bool doomed(Entity entity) const
        {
            for (Entity d : pending_destroy_)
            {
                if (d == entity)
                {
                    return true;
                }
            }

            for (Entity d : destroy_batch_)
            {
                if (d == entity)
                {
                    return true;
                }
            }

            return false;
        }

        [[nodiscard]] bool observer_matches(const ObserverSlot& o,
                                            EObserverKind kind,
                                            ComponentTypeId type) const
        {
            if (o.kind != kind)
            {
                return false;
            }

            const auto info = components_.type_info(o.type_key);

            if (!info.has_value())
            {
                return false;
            }

            return info.value().id == type;
        }

        void queue_event(EObserverKind kind, Entity entity, ComponentTypeId type, const void* bytes)
        {
            if (!has_kind(kind))
            {
                return;
            }

            bool any = false;

            for (std::uint32_t index : observer_order_)
            {
                if (index >= observer_slots_.size())
                {
                    continue;
                }

                const ObserverSlot& o = observer_slots_[index];

                if (o.alive && observer_matches(o, kind, type))
                {
                    any = true;
                    break;
                }
            }

            if (!any)
            {
                return;
            }

            const auto info = components_.type_at(type);
            std::size_t align = info.align == 0 ? 1 : static_cast<std::size_t>(info.align);
            const std::size_t offset = event_data_.append(bytes, info.size, align);
            QueuedEvent ev;
            ev.kind = kind;
            ev.entity = entity;
            ev.type = type;
            ev.size = info.size;
            ev.offset = static_cast<std::uint32_t>(offset);
            events_.push_back(ev);
        }

        void flush_deferred_observers()
        {
            std::vector<DeferredObserverDestroy> pending;
            pending.swap(observer_deferred_);

            for (DeferredObserverDestroy& item : pending)
            {
                if (item.destroy != nullptr && item.fn != nullptr)
                {
                    item.destroy(item.fn);
                    item.fn = nullptr;
                }

                observer_free_.push_back(item.index);
            }
        }

        void fire(EObserverKind kind, Entity entity, ComponentTypeId type, const void* bytes)
        {
            alignas(64) unsigned char dummy[64]{};
            const void* payload = bytes != nullptr ? bytes : &dummy;
            struct Ident
            {
                std::uint32_t index = 0;
                std::uint32_t generation = 0;
            };
            std::vector<Ident> snapshot;
            snapshot.reserve(observer_order_.size());

            for (std::uint32_t index : observer_order_)
            {
                if (index >= observer_slots_.size())
                {
                    continue;
                }

                snapshot.push_back(Ident{index, observer_slots_[index].generation});
            }

            for (const Ident& id : snapshot)
            {
                if (id.index >= observer_slots_.size())
                {
                    continue;
                }

                ObserverSlot& o = observer_slots_[id.index];

                if (!o.alive || o.generation != id.generation || o.invoke == nullptr ||
                    !observer_matches(o, kind, type))
                {
                    continue;
                }

                invoking_observer_ = true;
                o.invoke(o.fn, entity, payload);
                invoking_observer_ = false;
                flush_deferred_observers();
            }
        }

        void fire_relation(EObserverKind kind, const void* type_key, Entity source, Entity target);
        void invoke_relation(EObserverKind kind,
                             const void* type_key,
                             Entity source,
                             Entity target);
        void drain_relation_events();

        [[nodiscard]] bool is_one_frame(ComponentTypeId type) const
        {
            if (type >= components_.type_count())
            {
                return false;
            }

            return has_flag(components_.type_at(type).flags, EComponentFlags::OneFrame);
        }

        WorldConfig config_;
        detail::EntityPool pool_;
        detail::ComponentRegistry components_;
        std::vector<std::unique_ptr<char[]>> interned_names_;
        detail::ArchetypeStore store_;
        std::vector<Location> locations_;
        mutable std::vector<QueryCacheEntry> query_cache_;
        std::vector<SingletonSlot> singletons_;
        std::vector<SystemRecord> systems_;
        detail::Scheduler scheduler_;
        Commands commands_;
        Commands iteration_commands_;
        Commands* current_commands_ = nullptr;
        int query_depth_ = 0;
        std::unique_ptr<detail::ThreadPool> thread_pool_;
        mutable std::shared_mutex query_cache_mutex_;
        std::mutex entity_mutex_;
        std::vector<std::pair<Entity, Entity>> pending_realized_;
        mutable std::string last_error_;
        mutable EStatus last_status_ = EStatus::Ok;
        mutable std::vector<std::uint8_t> track_changed_;
        mutable std::vector<std::uint8_t> track_added_;
        mutable bool any_track_changed_ = false;
        mutable bool any_track_added_ = false;

        void note_track_changed(ComponentTypeId id) const
        {
            if (ThreadFrame* frame = thread_frame();
                frame != nullptr && frame->pending_track_changed != nullptr)
            {
                frame->pending_track_changed->push_back(id);
                return;
            }

            // A system on another world is on this thread. Resizing here races,
            // and a pointer kept past the call dangles if that system destroys this world.
            if (current_thread_frame() != nullptr)
            {
                return;
            }

            if (track_changed_.size() <= id)
            {
                track_changed_.resize(static_cast<std::size_t>(id) + 1u, 0);
            }

            if (track_changed_[id] != 0)
            {
                return;
            }

            track_changed_[id] = 1;
            any_track_changed_ = true;
            store_.request_mark_storage();
        }

        void note_track_added(ComponentTypeId id) const
        {
            if (ThreadFrame* frame = thread_frame();
                frame != nullptr && frame->pending_track_added != nullptr)
            {
                frame->pending_track_added->push_back(id);
                return;
            }

            // Same constraint as note_track_changed: do not write this world from a foreign system.
            if (current_thread_frame() != nullptr)
            {
                return;
            }

            if (track_added_.size() <= id)
            {
                track_added_.resize(static_cast<std::size_t>(id) + 1u, 0);
            }

            if (track_added_[id] != 0)
            {
                return;
            }

            track_added_[id] = 1;
            any_track_added_ = true;
            store_.request_mark_storage();
        }

        [[nodiscard]] bool tracks_changed(ComponentTypeId id) const
        {
            return any_track_changed_ && id < track_changed_.size() && track_changed_[id] != 0;
        }

        [[nodiscard]] bool tracks_added(ComponentTypeId id) const
        {
            return any_track_added_ && id < track_added_.size() && track_added_[id] != 0;
        }
        [[nodiscard]] bool any_track() const
        {
            return store_.tracks();
        }
        void move_to_tracked(Entity entity, detail::ArchetypeId dst);
        void detach_tracked(Entity entity);
        FrameIndex frame_ = 0;
        float dt_ = 0.f;
        bool built_ = false;
        std::vector<ObserverSlot> observer_slots_;
        std::vector<std::uint32_t> observer_order_;
        std::vector<std::uint32_t> observer_free_;
        std::vector<DeferredObserverDestroy> observer_deferred_;
        bool invoking_observer_ = false;
        std::uint32_t observer_kind_count_[3]{};
        std::vector<QueuedEvent> events_;
        EventBlob event_data_;
        std::vector<ModifiedMark> modified_;
        std::vector<Entity> pending_destroy_;
        std::vector<Entity> destroy_batch_;
        Commands observer_commands_;
        int defer_observer_drain_ = 0;
        bool in_update_ = false;
        bool draining_ = false;
        bool stripping_ = false;
        SystemRecord* playback_record_ = nullptr;
        std::vector<RelationEvent> relation_queue_;
        bool relation_draining_ = false;
        bool relation_overflow_ = false;
        bool hold_relation_observers_ = false;
        std::uint32_t relation_fired_ = 0;
        std::unique_ptr<detail::RelationStore> relations_;
        std::unique_ptr<detail::MessageStore> messages_;
        std::unique_ptr<detail::PrefabStore> prefabs_;

        static constexpr std::uint32_t kMaxEntityOffsets = 16;

        // Offsets stay inline so the entry is trivially destructible: a new owning member
        // would grow ~Impl in world.cpp and shift every hot function linked after it.
        struct SerializerEntry
        {
            const void* key = nullptr;
            ComponentSerializer serializer{};
            std::uint32_t entity_offset_count = 0;
            std::uint32_t entity_offsets[kMaxEntityOffsets] = {};
        };

        std::vector<SerializerEntry> serializers_;
        // Owned ArrayStore (world_array.cpp), freed by ~World. Raw, so ~Impl does not run it
        // and earlier member offsets stay put.
        void* arrays_ = nullptr;

        // Name table (world_name.cpp). Null until the first stored name. The block starts with
        // free / release / feed function pointers; memcpy keeps this file from naming that type.
        void* names_ = nullptr;

        void free_names()
        {
            if (names_ == nullptr)
            {
                return;
            }

            void (*free_store)(void*) = nullptr;
            std::memcpy(&free_store, names_, sizeof(free_store));
            void* store = names_;
            names_ = nullptr;

            if (free_store != nullptr)
            {
                free_store(store);
            }
        }

        void release_name(Entity entity)
        {
            if (names_ == nullptr)
            {
                return;
            }

            struct Prefix
            {
                void (*free_store)(void*);
                void (*release_entity)(void*, Entity);
            };
            Prefix prefix{};
            std::memcpy(&prefix, names_, sizeof(prefix));

            if (prefix.release_entity != nullptr)
            {
                prefix.release_entity(names_, entity);
            }
        }

        void feed_names(std::uint64_t& hash,
                        void (*feed)(std::uint64_t&, const void*, std::size_t)) const
        {
            if (names_ == nullptr || feed == nullptr)
            {
                return;
            }

            struct Prefix
            {
                void (*free_store)(void*);
                void (*release_entity)(void*, Entity);
                void (*feed_hash)(void*,
                                  std::uint64_t*,
                                  void (*)(std::uint64_t&, const void*, std::size_t));
            };
            Prefix prefix{};
            std::memcpy(&prefix, names_, sizeof(prefix));

            if (prefix.feed_hash != nullptr)
            {
                prefix.feed_hash(names_, &hash, feed);
            }
        }

        SerializerEntry& serializer_entry(const void* key);

        [[nodiscard]] std::uint32_t resolved_threads() const
        {
            std::uint32_t n = config_.thread_count;

            if (n == 0)
            {
                n = std::thread::hardware_concurrency();
            }

            if (n < 1)
            {
                n = 1;
            }

            return n;
        }
    };
} // namespace ecs

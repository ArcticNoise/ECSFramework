#include "array_hooks.hpp"
#include "part_emit.hpp"
#include "world_impl.hpp"

#include <ecs/CommandSink.hpp>
#include <ecs/PrefabId.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
    constexpr std::uint32_t kPageSlots = 64;
    constexpr std::uint32_t kObserverCeiling = 1000000;

    enum class EArrayEffect : std::uint8_t
    {
        None = 0,
        Added = 1,
        Removed = 2,
        Modified = 3,
    };

    struct Slot
    {
        void* data = nullptr;
        std::uint32_t align = 1;
        std::uint32_t count = 0;
        std::uint32_t capacity = 0;
        std::uint8_t added = 0;
        std::uint8_t changed = 0;

        Slot() = default;
        Slot(const Slot&) = delete;
        Slot& operator=(const Slot&) = delete;
        Slot(Slot&& other) noexcept
            : data(other.data),
              align(other.align),
              count(other.count),
              capacity(other.capacity),
              added(other.added),
              changed(other.changed)
        {
            other.data = nullptr;
            other.count = 0;
            other.capacity = 0;
            other.added = 0;
            other.changed = 0;
        }
        Slot& operator=(Slot&&) = delete;

        ~Slot()
        {
            release();
        }

        void release() noexcept
        {
            if (data != nullptr)
            {
                const std::uint32_t used = align == 0 ? 1u : align;
                ::operator delete(data, std::align_val_t{used});
                data = nullptr;
            }

            count = 0;
            capacity = 0;
            added = 0;
            changed = 0;
        }
    };

    struct Page
    {
        Slot slots[kPageSlots];
        std::uint32_t live = 0;
    };

    struct TypeRec
    {
        const void* key = nullptr;
        const void* event_key = nullptr;
        const char* name = "";
        std::uint32_t stride = 0;
        std::uint32_t align = 1;
        std::uint16_t id = 0;
        mutable std::uint8_t track_added = 0;
        mutable std::uint8_t track_changed = 0;
        std::vector<std::unique_ptr<Page>> pages;
    };

    struct PrefabRec
    {
        std::uint32_t node = 0;
        std::uint16_t type = 0;
        std::uint32_t count = 0;
        std::vector<std::byte> bytes;
    };

    struct ArrayEvent
    {
        std::uint8_t kind = 0;
        const void* event_key = nullptr;
        ecs::Entity entity{};
    };

    struct SlotCopy
    {
        std::uint16_t type = 0;
        std::uint32_t index = 0;
        std::uint32_t count = 0;
        std::uint8_t added = 0;
        std::uint8_t changed = 0;
        std::vector<std::byte> bytes;
    };

    struct ArrayImage
    {
        std::vector<SlotCopy> slots;
        std::vector<PrefabRec> prefabs;
        std::vector<ArrayEvent> pending;
    };

    struct Store
    {
        std::vector<TypeRec> types;
        std::vector<PrefabRec> prefabs;
        std::vector<ArrayEvent> pending;
        std::vector<std::vector<ArrayEvent>> by_system;
        std::vector<ArrayEvent>* active = nullptr;
        std::unique_ptr<ArrayImage> undo;
        bool ids_assigned = false;
        bool hold = false;
        bool draining = false;
        bool overflow = false;
        std::uint32_t fired = 0;
    };

    struct Entry
    {
        const void* impl = nullptr;
        std::unique_ptr<Store> store;
    };

    std::vector<Entry>& table()
    {
        static std::vector<Entry> entries;
        return entries;
    }

    std::vector<ArrayEvent>& thread_events()
    {
        static thread_local std::vector<ArrayEvent> events;
        return events;
    }

    [[nodiscard]] Store* find_store(const void* impl)
    {
        if (impl == nullptr)
        {
            return nullptr;
        }

        for (Entry& entry : table())
        {
            if (entry.impl == impl)
            {
                return entry.store.get();
            }
        }

        return nullptr;
    }

    [[nodiscard]] const Store* find_store_const(const void* impl)
    {
        return find_store(impl);
    }

    Store& insert_store(const void* impl)
    {
        auto created = std::make_unique<Store>();
        table().push_back(Entry{impl, std::move(created)});
        ecs::detail::arrays_user_inc();
        return *table().back().store;
    }

    void erase_store(const void* impl)
    {
        std::vector<Entry>& entries = table();

        for (std::size_t i = 0; i < entries.size(); ++i)
        {
            if (entries[i].impl != impl)
            {
                continue;
            }

            entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(i));
            ecs::detail::arrays_user_dec();
            return;
        }
    }

    [[nodiscard]] bool tracked(std::uint8_t& flag)
    {
        return std::atomic_ref<std::uint8_t>(flag).load(std::memory_order_relaxed) != 0;
    }

    void set_tracked(std::uint8_t& flag)
    {
        std::atomic_ref<std::uint8_t>(flag).store(1, std::memory_order_relaxed);
    }

    [[nodiscard]] bool bytes_fit(std::uint32_t count, std::uint32_t stride, std::size_t& out)
    {
        if (count == 0 || stride == 0)
        {
            out = 0;
            return true;
        }

        const std::uint64_t bytes = static_cast<std::uint64_t>(count) * stride;

        if (bytes > 0xffffffffu || static_cast<std::size_t>(bytes) != bytes)
        {
            return false;
        }

        out = static_cast<std::size_t>(bytes);
        return true;
    }

    [[nodiscard]] Slot* existing_slot(TypeRec& type, std::uint32_t index)
    {
        if (index == 0)
        {
            return nullptr;
        }

        const std::uint32_t page_index = index / kPageSlots;

        if (page_index >= type.pages.size() || type.pages[page_index] == nullptr)
        {
            return nullptr;
        }

        return &type.pages[page_index]->slots[index % kPageSlots];
    }

    [[nodiscard]] const Slot* existing_slot(const TypeRec& type, std::uint32_t index)
    {
        return existing_slot(const_cast<TypeRec&>(type), index);
    }

    [[nodiscard]] Page* ensure_page(TypeRec& type, std::uint32_t index)
    {
        const std::uint32_t page_index = index / kPageSlots;

        if (page_index >= type.pages.size())
        {
            type.pages.resize(static_cast<std::size_t>(page_index) + 1);
        }

        if (type.pages[page_index] == nullptr)
        {
            type.pages[page_index] = std::make_unique<Page>();
        }

        return type.pages[page_index].get();
    }

    void note_live(TypeRec& type, std::uint32_t index, bool was_empty, bool now_empty)
    {
        const std::uint32_t page_index = index / kPageSlots;

        if (page_index >= type.pages.size() || type.pages[page_index] == nullptr)
        {
            return;
        }

        Page& page = *type.pages[page_index];

        if (was_empty && !now_empty)
        {
            ++page.live;
        }
        else if (!was_empty && now_empty)
        {
            if (page.live > 0)
            {
                --page.live;
            }

            if (page.live == 0)
            {
                type.pages[page_index].reset();
            }
        }
    }

    [[nodiscard]] ecs::EStatus write_slot(Slot& slot,
                                          std::uint32_t count,
                                          std::uint32_t stride,
                                          std::uint32_t align,
                                          const void* bytes,
                                          bool zero_tail)
    {
        std::size_t bytes_needed = 0;

        if (!bytes_fit(count, stride, bytes_needed))
        {
            return ecs::EStatus::CapacityExceeded;
        }

        const std::uint32_t old_count = slot.count;
        const bool reuse = slot.data != nullptr && count <= slot.capacity;

        if (count == 0)
        {
            slot.release();
            return ecs::EStatus::Ok;
        }

        if (!reuse)
        {
            std::uint32_t cap = count;

            if (slot.capacity > count)
            {
                cap = slot.capacity;
            }
            else if (slot.capacity > 0)
            {
                cap = slot.capacity;

                while (cap < count)
                {
                    if (cap > (UINT32_MAX / 2u))
                    {
                        cap = count;
                        break;
                    }

                    cap *= 2u;
                }
            }

            std::size_t cap_bytes = 0;

            if (!bytes_fit(cap, stride, cap_bytes))
            {
                return ecs::EStatus::CapacityExceeded;
            }

            const std::uint32_t used_align = align == 0 ? 1u : align;
            void* memory = ::operator new(cap_bytes, std::align_val_t{used_align}, std::nothrow);

            if (memory == nullptr)
            {
                return ecs::EStatus::CapacityExceeded;
            }

            if (bytes != nullptr)
            {
                std::memcpy(memory, bytes, bytes_needed);
            }
            else if (slot.data != nullptr && old_count != 0)
            {
                const std::uint32_t keep = old_count < count ? old_count : count;
                std::memcpy(memory, slot.data, static_cast<std::size_t>(keep) * stride);

                if (count > keep)
                {
                    std::memset(static_cast<std::byte*>(memory) +
                                    static_cast<std::size_t>(keep) * stride,
                                0,
                                static_cast<std::size_t>(count - keep) * stride);
                }
            }
            else
            {
                std::memset(memory, 0, bytes_needed);
            }

            if (slot.data != nullptr)
            {
                const std::uint32_t used = slot.align == 0 ? 1u : slot.align;
                ::operator delete(slot.data, std::align_val_t{used});
                slot.data = nullptr;
            }

            slot.data = memory;
            slot.align = used_align;
            slot.capacity = cap;
            slot.count = count;
            return ecs::EStatus::Ok;
        }

        if (bytes != nullptr)
        {
            std::memcpy(slot.data, bytes, bytes_needed);
        }
        else if (zero_tail && count > old_count)
        {
            std::memset(static_cast<std::byte*>(slot.data) +
                            static_cast<std::size_t>(old_count) * stride,
                        0,
                        static_cast<std::size_t>(count - old_count) * stride);
        }

        slot.count = count;
        return ecs::EStatus::Ok;
    }

    [[nodiscard]] EArrayEffect effect_of(std::uint32_t old_count, std::uint32_t count)
    {
        if (old_count == count)
        {
            return EArrayEffect::None;
        }

        if (old_count == 0)
        {
            return EArrayEffect::Added;
        }

        if (count == 0)
        {
            return EArrayEffect::Removed;
        }

        return EArrayEffect::Modified;
    }

    struct MutateResult
    {
        ecs::EStatus status = ecs::EStatus::Ok;
        EArrayEffect effect = EArrayEffect::None;
    };

    [[nodiscard]] MutateResult mutate_slot(TypeRec& type,
                                           std::uint32_t index,
                                           std::uint32_t count,
                                           const void* bytes,
                                           bool zero_tail)
    {
        MutateResult result;
        const Slot* prior = existing_slot(type, index);
        const std::uint32_t old_count = prior != nullptr ? prior->count : 0;
        result.effect = effect_of(old_count, count);

        if (result.effect == EArrayEffect::None)
        {
            return result;
        }

        if (count == 0)
        {
            return result;
        }

        Page* page = ensure_page(type, index);
        Slot& slot = page->slots[index % kPageSlots];
        const std::uint8_t added = slot.added;
        const std::uint8_t changed = slot.changed;
        result.status = write_slot(slot, count, type.stride, type.align, bytes, zero_tail);

        if (result.status != ecs::EStatus::Ok)
        {
            result.effect = EArrayEffect::None;

            if (slot.count == 0 && page->live == 0)
            {
                type.pages[index / kPageSlots].reset();
            }

            return result;
        }

        slot.added = added;
        slot.changed = changed;

        if (result.effect == EArrayEffect::Added && tracked(type.track_added))
        {
            slot.added = 1;
        }
        else if (result.effect == EArrayEffect::Modified && tracked(type.track_changed))
        {
            slot.changed = 1;
        }

        note_live(type, index, old_count == 0, slot.count == 0);
        return result;
    }

    void clear_type_pages(TypeRec& type)
    {
        type.pages.clear();
    }

    void clear_store_data(Store& store)
    {
        for (TypeRec& type : store.types)
        {
            clear_type_pages(type);
        }

        store.prefabs.clear();
        store.pending.clear();

        for (std::vector<ArrayEvent>& lane : store.by_system)
        {
            lane.clear();
        }

        thread_events().clear();
        store.active = nullptr;
        store.draining = false;
        store.overflow = false;
        store.fired = 0;
    }

    [[nodiscard]] const TypeRec* find_type(const Store& store, const void* key)
    {
        for (const TypeRec& type : store.types)
        {
            if (type.key == key)
            {
                return &type;
            }
        }

        return nullptr;
    }

    [[nodiscard]] TypeRec* find_type(Store& store, const void* key)
    {
        return const_cast<TypeRec*>(find_type(static_cast<const Store&>(store), key));
    }

    [[nodiscard]] const TypeRec* find_type_name(const Store& store, std::string_view name)
    {
        for (const TypeRec& type : store.types)
        {
            if (type.name != nullptr && std::string_view(type.name) == name)
            {
                return &type;
            }
        }

        return nullptr;
    }

    void erase_prefab_node(Store& store, std::uint32_t node)
    {
        std::vector<PrefabRec> kept;
        kept.reserve(store.prefabs.size());

        for (PrefabRec& rec : store.prefabs)
        {
            if (rec.node != node)
            {
                kept.push_back(std::move(rec));
            }
        }

        store.prefabs = std::move(kept);
    }

    void erase_prefab_node_type(Store& store, std::uint32_t node, std::uint16_t type);

    void insert_prefab(Store& store, PrefabRec rec)
    {
        erase_prefab_node_type(store, rec.node, rec.type);

        std::size_t at = 0;

        while (at < store.prefabs.size())
        {
            const PrefabRec& current = store.prefabs[at];

            if (current.node > rec.node || (current.node == rec.node && current.type > rec.type))
            {
                break;
            }

            ++at;
        }

        store.prefabs.insert(store.prefabs.begin() + static_cast<std::ptrdiff_t>(at),
                             std::move(rec));
    }

    void erase_prefab_node_type(Store& store, std::uint32_t node, std::uint16_t type)
    {
        std::vector<PrefabRec> kept;
        kept.reserve(store.prefabs.size());

        for (PrefabRec& rec : store.prefabs)
        {
            if (rec.node != node || rec.type != type)
            {
                kept.push_back(std::move(rec));
            }
        }

        store.prefabs = std::move(kept);
    }
} // namespace

namespace ecs
{
    EStatus World::register_array_impl(const void* key,
                                       const void* event_key,
                                       const char* name,
                                       std::uint32_t stride,
                                       std::uint32_t align)
    {
        if (impl_->built_)
        {
            return EStatus::WorldNotBuilt;
        }

        if (key == nullptr || event_key == nullptr || name == nullptr || name[0] == '\0' ||
            std::string_view(name) == "UNREGISTERED" || stride == 0 || align == 0)
        {
            return EStatus::InvalidComponent;
        }

        Store* store = find_store(impl_.get());

        if (store == nullptr)
        {
            store = &insert_store(impl_.get());
        }

        if (store->types.size() >= 65535)
        {
            return EStatus::CapacityExceeded;
        }

        for (const TypeRec& type : store->types)
        {
            if (type.key == key || (type.name != nullptr && std::string_view(type.name) == name))
            {
                return EStatus::DuplicateRegistration;
            }
        }

        TypeRec type;
        type.key = key;
        type.event_key = event_key;
        type.name = name;
        type.stride = stride;
        type.align = align;
        store->types.push_back(std::move(type));
        store->ids_assigned = false;
        return EStatus::Ok;
    }

    void World::assign_array_ids()
    {
        Store* store = find_store(impl_.get());

        if (store == nullptr || store->ids_assigned)
        {
            return;
        }

        std::vector<TypeRec> sorted;
        sorted.reserve(store->types.size());
        std::vector<std::uint16_t> order(store->types.size());

        for (std::uint16_t i = 0; i < order.size(); ++i)
        {
            order[i] = i;
        }

        std::sort(order.begin(),
                  order.end(),
                  [&](std::uint16_t a, std::uint16_t b)
                  {
                      const char* left =
                          store->types[a].name != nullptr ? store->types[a].name : "";
                      const char* right =
                          store->types[b].name != nullptr ? store->types[b].name : "";
                      return std::string_view(left) < std::string_view(right);
                  });

        for (std::uint16_t index : order)
        {
            sorted.push_back(std::move(store->types[index]));
        }

        store->types = std::move(sorted);

        for (std::size_t i = 0; i < store->types.size(); ++i)
        {
            TypeRec& type = store->types[i];
            type.id = static_cast<std::uint16_t>(i);

            if (relation_mark_interested(type.key, false, true))
            {
                set_tracked(type.track_added);
            }

            if (relation_mark_interested(type.key, true, false))
            {
                set_tracked(type.track_changed);
            }
        }

        store->ids_assigned = true;
    }

    bool World::array_id_of(const void* key, std::uint16_t& id) const
    {
        const Store* store = find_store_const(impl_.get());

        if (store == nullptr || !store->ids_assigned)
        {
            return false;
        }

        const TypeRec* type = find_type(*store, key);

        if (type == nullptr)
        {
            return false;
        }

        id = type->id;
        return true;
    }

    const char* World::array_name_for(const void* key) const
    {
        const Store* store = find_store_const(impl_.get());

        if (store == nullptr)
        {
            return nullptr;
        }

        const TypeRec* type = find_type(*store, key);

        if (type == nullptr || type->name == nullptr)
        {
            return nullptr;
        }

        return type->name;
    }

    void World::arrays_release_world() noexcept
    {
        erase_store(impl_.get());
    }

    void World::array_emit(void* store_ptr, std::uint8_t kind, const void* event_key, Entity entity)
    {
        auto* store = static_cast<Store*>(store_ptr);

        if (store == nullptr || event_key == nullptr)
        {
            return;
        }

        if (!impl_->has_kind(static_cast<EObserverKind>(kind)))
        {
            return;
        }

        ArrayEvent event;
        event.kind = kind;
        event.event_key = event_key;
        event.entity = entity;

        if (store->hold)
        {
            store->pending.push_back(event);
            return;
        }

        if (store->active != nullptr)
        {
            store->active->push_back(event);
            return;
        }

        if (Impl::ThreadFrame* frame = impl_->thread_frame();
            frame != nullptr && frame->enforce_access)
        {
            thread_events().push_back(event);
            return;
        }

        store->pending.push_back(event);

        if (!store->draining)
        {
            array_drain(store, &store->pending);
        }
    }

    void World::array_invoke(std::uint8_t kind_raw, const void* event_key, Entity entity)
    {
        ArrayEvent event;
        event.kind = kind_raw;
        event.event_key = event_key;
        event.entity = entity;
        Commands* const previous = impl_->current_commands_;
        const bool redirect = impl_->in_update_ && previous == nullptr;

        if (redirect)
        {
            impl_->current_commands_ = &impl_->observer_commands_;
        }

        struct Ident
        {
            std::uint32_t index = 0;
            std::uint32_t generation = 0;
        };
        std::vector<Ident> snapshot;
        snapshot.reserve(impl_->observer_order_.size());

        for (std::uint32_t index : impl_->observer_order_)
        {
            if (index >= impl_->observer_slots_.size())
            {
                continue;
            }

            snapshot.push_back(Ident{index, impl_->observer_slots_[index].generation});
        }

        const auto kind = static_cast<EObserverKind>(event.kind);

        for (const Ident& id : snapshot)
        {
            if (id.index >= impl_->observer_slots_.size())
            {
                continue;
            }

            Impl::ObserverSlot& slot = impl_->observer_slots_[id.index];

            if (!slot.alive || slot.generation != id.generation || slot.invoke == nullptr ||
                slot.kind != kind || slot.type_key != event.event_key)
            {
                continue;
            }

            impl_->invoking_observer_ = true;
            slot.invoke(slot.fn, event.entity, nullptr);
            impl_->invoking_observer_ = false;
            impl_->flush_deferred_observers();
        }

        if (redirect)
        {
            impl_->current_commands_ = previous;
        }
    }

    void World::array_drain(void* store_ptr, void* list_ptr)
    {
        auto* store = static_cast<Store*>(store_ptr);
        auto* list = static_cast<std::vector<ArrayEvent>*>(list_ptr);

        if (store == nullptr || list == nullptr || store->draining)
        {
            return;
        }

        store->draining = true;
        store->active = list;
        store->fired = 0;

        while (!list->empty() && !store->overflow)
        {
            std::vector<ArrayEvent> batch;
            batch.swap(*list);

            for (const ArrayEvent& event : batch)
            {
                if (++store->fired > kObserverCeiling)
                {
                    store->overflow = true;
                    list->clear();
                    break;
                }

                array_invoke(event.kind, event.event_key, event.entity);
            }
        }

        store->active = nullptr;
        store->draining = false;
    }

    EStatus World::array_touch(void* store_ptr,
                               void* type_ptr,
                               Entity entity,
                               std::uint32_t count,
                               const void* bytes,
                               bool zero_tail)
    {
        auto& store = *static_cast<Store*>(store_ptr);
        auto& type = *static_cast<TypeRec*>(type_ptr);
        const MutateResult mutated = mutate_slot(type, entity.index, count, bytes, zero_tail);

        if (mutated.status != EStatus::Ok)
        {
            return mutated.status;
        }

        if (mutated.effect == EArrayEffect::Added)
        {
            array_emit(&store,
                       static_cast<std::uint8_t>(EObserverKind::Added),
                       type.event_key,
                       entity);
        }
        else if (mutated.effect == EArrayEffect::Removed)
        {
            array_emit(&store,
                       static_cast<std::uint8_t>(EObserverKind::Removed),
                       type.event_key,
                       entity);
            Slot* slot = existing_slot(type, entity.index);

            if (slot != nullptr && slot->count != 0)
            {
                slot->release();
                note_live(type, entity.index, false, true);
            }
        }
        else if (mutated.effect == EArrayEffect::Modified)
        {
            array_emit(&store,
                       static_cast<std::uint8_t>(EObserverKind::Modified),
                       type.event_key,
                       entity);
        }

        if (store.overflow)
        {
            store.overflow = false;
            return EStatus::Internal;
        }

        return EStatus::Ok;
    }

    EStatus World::array_resize_impl(const void* key, Entity entity, std::uint32_t count)
    {
        if (detail::part_emit_lane() != nullptr)
        {
            note_status(EStatus::AccessConflict, "parallel_each");
            return EStatus::AccessConflict;
        }

        if (foreign_running())
        {
            note_foreign_system();
            return EStatus::AccessConflict;
        }

        if (check_declared_access(key, true) != EStatus::Ok)
        {
            return EStatus::AccessConflict;
        }

        if (!impl_->built_)
        {
            return EStatus::WorldNotBuilt;
        }

        Store* store = find_store(impl_.get());

        if (store == nullptr || !store->ids_assigned)
        {
            return EStatus::InvalidComponent;
        }

        TypeRec* type = find_type(*store, key);

        if (type == nullptr)
        {
            return EStatus::InvalidComponent;
        }

        if (Commands* buf = impl_->active_commands(impl_->current_commands_))
        {
            if (entity.is_null())
            {
                return EStatus::InvalidEntity;
            }

            buf->array_resize(entity, type->id, count);
            return EStatus::Ok;
        }

        entity = resolve_pending(entity);

        if (!impl_->pool_.alive(entity) || impl_->doomed(entity))
        {
            return EStatus::InvalidEntity;
        }

        return array_touch(store, type, entity, count, nullptr, true);
    }

    EStatus World::apply_array_resize(Entity entity, std::uint16_t array_id, std::uint32_t count)
    {
        Store* store = find_store(impl_.get());

        if (store == nullptr || !store->ids_assigned || array_id >= store->types.size())
        {
            return EStatus::InvalidComponent;
        }

        entity = resolve_pending(entity);

        if (!impl_->pool_.alive(entity) || impl_->doomed(entity))
        {
            return EStatus::InvalidEntity;
        }

        return array_touch(store, &store->types[array_id], entity, count, nullptr, true);
    }

    std::uint32_t World::array_count_impl(const void* key, Entity entity) const
    {
        if (check_declared_access(key, false) != EStatus::Ok)
        {
            return 0;
        }

        const Store* store = find_store_const(impl_.get());

        if (store == nullptr || !store->ids_assigned)
        {
            return 0;
        }

        const TypeRec* type = find_type(*store, key);

        if (type == nullptr)
        {
            return 0;
        }

        entity = resolve_pending(entity);

        if (!impl_->pool_.alive(entity))
        {
            return 0;
        }

        const Slot* slot = existing_slot(*type, entity.index);

        if (slot == nullptr)
        {
            return 0;
        }

        return slot->count;
    }

    void World::array_read_impl(const void* key,
                                Entity entity,
                                const void*& out,
                                std::uint32_t& count) const
    {
        out = nullptr;
        count = 0;

        if (check_declared_access(key, false) != EStatus::Ok)
        {
            return;
        }

        const Store* store = find_store_const(impl_.get());

        if (store == nullptr || !store->ids_assigned)
        {
            return;
        }

        const TypeRec* type = find_type(*store, key);

        if (type == nullptr)
        {
            return;
        }

        entity = resolve_pending(entity);

        if (!impl_->pool_.alive(entity))
        {
            return;
        }

        const Slot* slot = existing_slot(*type, entity.index);

        if (slot == nullptr || slot->count == 0 || slot->data == nullptr)
        {
            return;
        }

        out = slot->data;
        count = slot->count;
    }

    EStatus World::array_write_impl(const void* key,
                                    Entity entity,
                                    void*& out,
                                    std::uint32_t& count)
    {
        out = nullptr;
        count = 0;

        if (detail::part_emit_lane() != nullptr)
        {
            note_status(EStatus::AccessConflict, "parallel_each");
            return EStatus::AccessConflict;
        }

        if (foreign_running())
        {
            note_foreign_system();
            return EStatus::AccessConflict;
        }

        if (check_declared_access(key, true) != EStatus::Ok)
        {
            return EStatus::AccessConflict;
        }

        if (!impl_->built_)
        {
            return EStatus::WorldNotBuilt;
        }

        Store* store = find_store(impl_.get());

        if (store == nullptr || !store->ids_assigned)
        {
            return EStatus::InvalidComponent;
        }

        TypeRec* type = find_type(*store, key);

        if (type == nullptr)
        {
            return EStatus::InvalidComponent;
        }

        entity = resolve_pending(entity);

        if (!impl_->pool_.alive(entity) || impl_->doomed(entity))
        {
            return EStatus::InvalidEntity;
        }

        Slot* slot = existing_slot(*type, entity.index);

        if (slot == nullptr || slot->count == 0 || slot->data == nullptr)
        {
            return EStatus::Ok;
        }

        if (tracked(type->track_changed))
        {
            slot->changed = 1;
        }

        array_emit(store,
                   static_cast<std::uint8_t>(EObserverKind::Modified),
                   type->event_key,
                   entity);

        if (store->overflow)
        {
            store->overflow = false;
            return EStatus::Internal;
        }

        out = slot->data;
        count = slot->count;
        return EStatus::Ok;
    }

    void World::each_array_added_impl(const void* key, void* user, void (*fn)(void*, Entity))
    {
        each_array_mark_impl(key, user, fn, true);
    }

    void World::each_array_changed_impl(const void* key, void* user, void (*fn)(void*, Entity))
    {
        each_array_mark_impl(key, user, fn, false);
    }

    void World::each_array_mark_impl(const void* key,
                                     void* user,
                                     void (*fn)(void*, Entity),
                                     bool added)
    {
        if (fn == nullptr || check_declared_access(key, false) != EStatus::Ok)
        {
            return;
        }

        Store* store = find_store(impl_.get());

        if (store == nullptr || !store->ids_assigned)
        {
            return;
        }

        TypeRec* type = find_type(*store, key);

        if (type == nullptr)
        {
            return;
        }

        if (added)
        {
            set_tracked(type->track_added);
        }
        else
        {
            set_tracked(type->track_changed);
        }

        std::vector<Entity> found;

        for (std::uint32_t page_index = 0; page_index < type->pages.size(); ++page_index)
        {
            const Page* page = type->pages[page_index].get();

            if (page == nullptr)
            {
                continue;
            }

            for (std::uint32_t local = 0; local < kPageSlots; ++local)
            {
                const Slot& slot = page->slots[local];
                const bool marked = added ? slot.added != 0 : slot.changed != 0;

                if (!marked || slot.count == 0)
                {
                    continue;
                }

                const EntityIndex index = page_index * kPageSlots + local;

                if (!impl_->pool_.slot_alive(index))
                {
                    continue;
                }

                found.push_back(Entity{index, impl_->pool_.generation_at(index)});
            }
        }

        for (Entity entity : found)
        {
            fn(user, entity);
        }
    }

    EStatus World::prefab_set_array_impl(const void* key,
                                         PrefabId node,
                                         const void* bytes,
                                         std::uint32_t count)
    {
        if (detail::part_emit_lane() != nullptr)
        {
            note_status(EStatus::AccessConflict, "parallel_each");
            return EStatus::AccessConflict;
        }

        if (foreign_running())
        {
            note_foreign_system();
            return EStatus::AccessConflict;
        }

        if (!impl_->built_)
        {
            return EStatus::WorldNotBuilt;
        }

        if (impl_->prefabs_ == nullptr || !impl_->prefabs_->alive(node))
        {
            return EStatus::NotFound;
        }

        Store* store = find_store(impl_.get());

        if (store == nullptr || !store->ids_assigned)
        {
            return EStatus::InvalidComponent;
        }

        const TypeRec* type = find_type(*store, key);

        if (type == nullptr)
        {
            return EStatus::InvalidComponent;
        }

        std::size_t bytes_needed = 0;

        if (!bytes_fit(count, type->stride, bytes_needed))
        {
            return EStatus::CapacityExceeded;
        }

        if (count == 0)
        {
            erase_prefab_node_type(*store, node.index, type->id);
            return EStatus::Ok;
        }

        if (bytes == nullptr)
        {
            return EStatus::InvalidComponent;
        }

        PrefabRec rec;
        rec.node = node.index;
        rec.type = type->id;
        rec.count = count;
        rec.bytes.resize(bytes_needed);
        std::memcpy(rec.bytes.data(), bytes, bytes_needed);
        insert_prefab(*store, std::move(rec));
        return EStatus::Ok;
    }

    void World::arrays_copy_prefab(PrefabId node, Entity dest)
    {
        Store* store = find_store(impl_.get());

        if (store == nullptr || !impl_->pool_.alive(dest))
        {
            return;
        }

        for (const PrefabRec& rec : store->prefabs)
        {
            if (rec.node != node.index || rec.type >= store->types.size())
            {
                continue;
            }

            TypeRec& type = store->types[rec.type];
            static_cast<void>(array_touch(store,
                                          &type,
                                          dest,
                                          rec.count,
                                          rec.bytes.empty() ? nullptr : rec.bytes.data(),
                                          false));
        }
    }

    void World::arrays_drop_prefab(PrefabId id)
    {
        Store* store = find_store(impl_.get());

        if (store == nullptr || impl_->prefabs_ == nullptr || !impl_->prefabs_->alive(id))
        {
            return;
        }

        const std::uint32_t count = impl_->prefabs_->node_count(id);

        for (std::uint32_t i = 0; i < count; ++i)
        {
            erase_prefab_node(*store, impl_->prefabs_->node_at(id, i).index);
        }
    }

    EStatus World::arrays_release_entity(Entity entity)
    {
        Store* store = find_store(impl_.get());

        if (store == nullptr || entity.is_null())
        {
            return EStatus::Ok;
        }

        EStatus status = EStatus::Ok;

        for (TypeRec& type : store->types)
        {
            Slot* slot = existing_slot(type, entity.index);

            if (slot == nullptr || slot->count == 0)
            {
                continue;
            }

            array_emit(store,
                       static_cast<std::uint8_t>(EObserverKind::Removed),
                       type.event_key,
                       entity);
            slot = existing_slot(type, entity.index);

            if (slot != nullptr && slot->count != 0)
            {
                slot->release();
                note_live(type, entity.index, false, true);
            }
        }

        if (store->overflow)
        {
            store->overflow = false;

            if (status == EStatus::Ok)
            {
                status = EStatus::Internal;
            }
        }

        return status;
    }

    void World::arrays_reset()
    {
        Store* store = find_store(impl_.get());

        if (store == nullptr)
        {
            return;
        }

        clear_store_data(*store);
        store->hold = false;
        store->undo.reset();
    }

    EStatus World::arrays_check_clone(Entity source)
    {
        const Store* store = find_store_const(impl_.get());

        if (store == nullptr)
        {
            return EStatus::Ok;
        }

        source = resolve_pending(source);

        if (!impl_->pool_.alive(source))
        {
            return EStatus::Ok;
        }

        for (const TypeRec& type : store->types)
        {
            const Slot* slot = existing_slot(type, source.index);

            if (slot == nullptr || slot->count == 0)
            {
                continue;
            }

            if (Impl::SystemRecord* record = impl_->playback_record_)
            {
                bool allowed = false;

                for (const void* write : record->write_keys)
                {
                    if (write == type.key)
                    {
                        allowed = true;
                        break;
                    }
                }

                if (!allowed)
                {
                    if (record->access_status == EStatus::Ok)
                    {
                        record->access_status = EStatus::AccessConflict;
                        const char* system_name = record->name != nullptr ? record->name : "system";
                        const char* array_name =
                            type.name != nullptr && type.name[0] != '\0' ? type.name : "array";
                        record->access_error = std::string(system_name) + " write " + array_name;
                    }

                    return EStatus::AccessConflict;
                }
            }
            else if (check_declared_access(type.key, true) != EStatus::Ok)
            {
                return EStatus::AccessConflict;
            }
        }

        return EStatus::Ok;
    }

    EStatus World::arrays_copy_entity(Entity from, Entity to)
    {
        Store* store = find_store(impl_.get());

        if (store == nullptr || !impl_->pool_.alive(from) || !impl_->pool_.alive(to))
        {
            return EStatus::Ok;
        }

        EStatus status = EStatus::Ok;

        for (TypeRec& type : store->types)
        {
            const Slot* slot = existing_slot(type, from.index);

            if (slot == nullptr || slot->count == 0 || slot->data == nullptr)
            {
                continue;
            }

            const EStatus copied = array_touch(store, &type, to, slot->count, slot->data, false);

            if (copied != EStatus::Ok && status == EStatus::Ok)
            {
                status = copied;
            }
        }

        return status;
    }

    void World::arrays_feed_hash(std::uint64_t& hash,
                                 void (*feed)(std::uint64_t&, const void*, std::size_t)) const
    {
        const Store* store = find_store_const(impl_.get());

        if (store == nullptr || feed == nullptr)
        {
            return;
        }

        for (const TypeRec& type : store->types)
        {
            for (std::uint32_t page_index = 0; page_index < type.pages.size(); ++page_index)
            {
                const Page* page = type.pages[page_index].get();

                if (page == nullptr)
                {
                    continue;
                }

                for (std::uint32_t local = 0; local < kPageSlots; ++local)
                {
                    const Slot& slot = page->slots[local];

                    if (slot.count == 0 || slot.data == nullptr)
                    {
                        continue;
                    }

                    const EntityIndex index = page_index * kPageSlots + local;

                    if (!impl_->pool_.slot_alive(index))
                    {
                        continue;
                    }

                    const EntityGeneration generation = impl_->pool_.generation_at(index);
                    const std::uint16_t id = type.id;
                    const std::uint32_t count = slot.count;
                    feed(hash, &id, sizeof(id));
                    feed(hash, &index, sizeof(index));
                    feed(hash, &generation, sizeof(generation));
                    feed(hash, &count, sizeof(count));
                    feed(hash,
                         slot.data,
                         static_cast<std::size_t>(type.stride) * static_cast<std::size_t>(count));
                }
            }
        }
    }

    void World::arrays_prepare_frame()
    {
        Store* store = find_store(impl_.get());

        if (store == nullptr)
        {
            return;
        }

        store->by_system.resize(impl_->systems_.size());

        for (std::vector<ArrayEvent>& lane : store->by_system)
        {
            lane.clear();
        }
    }

    void World::arrays_stash_system(std::size_t index)
    {
        std::vector<ArrayEvent>& tls = thread_events();

        if (tls.empty())
        {
            return;
        }

        Store* store = find_store(impl_.get());

        if (store == nullptr || index >= store->by_system.size())
        {
            tls.clear();
            return;
        }

        std::vector<ArrayEvent>& lane = store->by_system[index];
        lane.insert(lane.end(), tls.begin(), tls.end());
        tls.clear();
    }

    void World::arrays_drain_system(std::size_t index)
    {
        Store* store = find_store(impl_.get());

        if (store == nullptr)
        {
            return;
        }

        if (index < store->by_system.size())
        {
            array_drain(store, &store->by_system[index]);
        }

        if (store->overflow)
        {
            store->overflow = false;

            if (impl_->last_status_ == EStatus::Ok)
            {
                impl_->last_status_ = EStatus::Internal;
            }
        }
    }

    void World::arrays_clear_marks()
    {
        Store* store = find_store(impl_.get());

        if (store == nullptr)
        {
            return;
        }

        for (TypeRec& type : store->types)
        {
            for (const std::unique_ptr<Page>& page : type.pages)
            {
                if (page == nullptr)
                {
                    continue;
                }

                for (Slot& slot : page->slots)
                {
                    slot.added = 0;
                    slot.changed = 0;
                }
            }
        }
    }

    void World::export_saved_arrays(const Entity* filter,
                                    std::uint32_t filter_count,
                                    std::vector<SavedArray>& entities,
                                    std::vector<SavedArray>& prefabs) const
    {
        entities.clear();
        prefabs.clear();
        const Store* store = find_store_const(impl_.get());

        if (store == nullptr)
        {
            return;
        }

        std::vector<char> keep;

        if (filter != nullptr)
        {
            for (std::uint32_t i = 0; i < filter_count; ++i)
            {
                const Entity entity = filter[i];

                if (entity.is_null())
                {
                    continue;
                }

                if (keep.size() <= entity.index)
                {
                    keep.resize(static_cast<std::size_t>(entity.index) + 1, 0);
                }

                keep[entity.index] = 1;
            }
        }

        for (const TypeRec& type : store->types)
        {
            for (std::uint32_t page_index = 0; page_index < type.pages.size(); ++page_index)
            {
                const Page* page = type.pages[page_index].get();

                if (page == nullptr)
                {
                    continue;
                }

                for (std::uint32_t local = 0; local < kPageSlots; ++local)
                {
                    const Slot& slot = page->slots[local];

                    if (slot.count == 0 || slot.data == nullptr)
                    {
                        continue;
                    }

                    const EntityIndex index = page_index * kPageSlots + local;

                    if (filter != nullptr && (index >= keep.size() || keep[index] == 0))
                    {
                        continue;
                    }

                    if (!impl_->pool_.slot_alive(index))
                    {
                        continue;
                    }

                    SavedArray row;
                    row.name = type.name;
                    row.entity = Entity{index, impl_->pool_.generation_at(index)};
                    row.count = slot.count;
                    row.stride = type.stride;
                    row.key = type.key;
                    const std::size_t bytes = static_cast<std::size_t>(type.stride) *
                                              static_cast<std::size_t>(slot.count);
                    row.bytes.resize(bytes);
                    std::memcpy(row.bytes.data(), slot.data, bytes);
                    entities.push_back(std::move(row));
                }
            }
        }

        for (const PrefabRec& rec : store->prefabs)
        {
            if (rec.type >= store->types.size() || rec.count == 0)
            {
                continue;
            }

            const TypeRec& type = store->types[rec.type];
            SavedArray row;
            row.name = type.name;
            row.node = rec.node;
            row.prefab = true;
            row.count = rec.count;
            row.stride = type.stride;
            row.key = type.key;
            row.bytes = rec.bytes;
            prefabs.push_back(std::move(row));
        }
    }

    EStatus World::import_entity_array(const char* name,
                                       Entity entity,
                                       std::uint32_t count,
                                       const void* bytes,
                                       std::uint32_t size)
    {
        Store* store = find_store(impl_.get());

        if (store == nullptr || name == nullptr)
        {
            return EStatus::InvalidComponent;
        }

        TypeRec* type = const_cast<TypeRec*>(find_type_name(*store, name));

        if (type == nullptr)
        {
            return EStatus::InvalidComponent;
        }

        std::size_t needed = 0;

        if (!bytes_fit(count, type->stride, needed) || needed != size)
        {
            return EStatus::CorruptData;
        }

        if (!impl_->pool_.alive(entity))
        {
            return EStatus::InvalidEntity;
        }

        return array_touch(store, type, entity, count, size == 0 ? nullptr : bytes, false);
    }

    EStatus World::import_prefab_array(std::uint32_t node,
                                       const char* name,
                                       std::uint32_t count,
                                       const void* bytes,
                                       std::uint32_t size)
    {
        Store* store = find_store(impl_.get());

        if (store == nullptr || name == nullptr || impl_->prefabs_ == nullptr ||
            !impl_->prefabs_->node_index_alive(node))
        {
            return store == nullptr || name == nullptr ? EStatus::InvalidComponent
                                                       : EStatus::CorruptData;
        }

        const TypeRec* type = find_type_name(*store, name);

        if (type == nullptr)
        {
            return EStatus::InvalidComponent;
        }

        std::size_t needed = 0;

        if (!bytes_fit(count, type->stride, needed) || needed != size)
        {
            return EStatus::CorruptData;
        }

        if (count == 0)
        {
            erase_prefab_node_type(*store, node, type->id);
            return EStatus::Ok;
        }

        PrefabRec rec;
        rec.node = node;
        rec.type = type->id;
        rec.count = count;
        rec.bytes.resize(needed);

        if (bytes != nullptr && needed != 0)
        {
            std::memcpy(rec.bytes.data(), bytes, needed);
        }

        insert_prefab(*store, std::move(rec));
        return EStatus::Ok;
    }

    void World::arrays_load_begin()
    {
        Store* store = find_store(impl_.get());

        if (store == nullptr)
        {
            return;
        }

        auto image = std::make_unique<ArrayImage>();

        for (std::uint16_t type_index = 0; type_index < store->types.size(); ++type_index)
        {
            TypeRec& type = store->types[type_index];

            for (std::uint32_t page_index = 0; page_index < type.pages.size(); ++page_index)
            {
                Page* page = type.pages[page_index].get();

                if (page == nullptr)
                {
                    continue;
                }

                for (std::uint32_t local = 0; local < kPageSlots; ++local)
                {
                    Slot& slot = page->slots[local];

                    if (slot.count == 0 && slot.added == 0 && slot.changed == 0)
                    {
                        continue;
                    }

                    SlotCopy copy;
                    copy.type = type_index;
                    copy.index = page_index * kPageSlots + local;
                    copy.count = slot.count;
                    copy.added = slot.added;
                    copy.changed = slot.changed;

                    if (slot.data != nullptr && slot.count != 0)
                    {
                        const std::size_t bytes =
                            static_cast<std::size_t>(type.stride) * slot.count;
                        copy.bytes.resize(bytes);
                        std::memcpy(copy.bytes.data(), slot.data, bytes);
                    }

                    image->slots.push_back(std::move(copy));
                }
            }
        }

        image->prefabs = store->prefabs;
        image->pending = store->pending;
        store->undo = std::move(image);
        store->hold = true;
    }

    void World::arrays_load_rollback()
    {
        Store* store = find_store(impl_.get());

        if (store == nullptr)
        {
            return;
        }

        std::unique_ptr<ArrayImage> image = std::move(store->undo);
        clear_store_data(*store);
        store->hold = false;

        if (image == nullptr)
        {
            return;
        }

        for (const SlotCopy& copy : image->slots)
        {
            if (copy.type >= store->types.size() || copy.index == 0)
            {
                continue;
            }

            TypeRec& type = store->types[copy.type];

            if (copy.count != 0)
            {
                static_cast<void>(mutate_slot(type,
                                              copy.index,
                                              copy.count,
                                              copy.bytes.empty() ? nullptr : copy.bytes.data(),
                                              false));
            }

            if (Slot* slot = existing_slot(type, copy.index))
            {
                slot->added = copy.added;
                slot->changed = copy.changed;
            }
        }

        store->prefabs = std::move(image->prefabs);
        store->pending = std::move(image->pending);
    }

    EStatus World::arrays_load_commit()
    {
        Store* store = find_store(impl_.get());

        if (store == nullptr)
        {
            return EStatus::Ok;
        }

        store->undo.reset();
        store->hold = false;
        array_drain(store, &store->pending);

        if (store->overflow)
        {
            store->overflow = false;
            impl_->last_status_ = EStatus::Internal;
            return EStatus::Internal;
        }

        return EStatus::Ok;
    }

    void World::arrays_clear_entities()
    {
        Store* store = find_store(impl_.get());

        if (store == nullptr)
        {
            return;
        }

        for (TypeRec& type : store->types)
        {
            type.pages.clear();
        }
    }

    void World::copy_array_names(std::vector<const char*>& out) const
    {
        out.clear();
        const Store* store = find_store_const(impl_.get());

        if (store == nullptr)
        {
            return;
        }

        out.assign(store->types.size(), "");

        for (const TypeRec& type : store->types)
        {
            if (type.id < out.size())
            {
                out[type.id] = type.name;
            }
        }
    }

    bool World::array_layout(const char* name, const void*& key, std::uint32_t& stride) const
    {
        key = nullptr;
        stride = 0;
        const Store* store = find_store_const(impl_.get());

        if (store == nullptr || name == nullptr)
        {
            return false;
        }

        const TypeRec* type = find_type_name(*store, name);

        if (type == nullptr)
        {
            return false;
        }

        key = type->key;
        stride = type->stride;
        return true;
    }

    EStatus World::CommandSink::array_resize(Entity entity,
                                             std::uint16_t array_id,
                                             std::uint32_t count)
    {
        return world_->apply_array_resize(entity, array_id, count);
    }
} // namespace ecs

#include "part_emit.hpp"
#include "world_impl.hpp"

#include <ecs/CommandSink.hpp>

#include <algorithm>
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

        Slot() = default;
        Slot(const Slot&) = delete;
        Slot& operator=(const Slot&) = delete;
        Slot(Slot&& other) noexcept
            : data(other.data),
              align(other.align),
              count(other.count),
              capacity(other.capacity)
        {
            other.data = nullptr;
            other.count = 0;
            other.capacity = 0;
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
        std::vector<std::unique_ptr<Page>> pages;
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
        std::vector<std::byte> bytes;
    };

    struct ArrayImage
    {
        std::vector<SlotCopy> slots;
        std::vector<ArrayEvent> pending;
    };

    struct Store
    {
        std::vector<TypeRec> types;
        std::vector<ArrayEvent> pending;
        std::vector<std::vector<ArrayEvent>> by_system;
        std::vector<ArrayEvent>* active = nullptr;
        std::unique_ptr<ArrayImage> undo;
        bool ids_assigned = false;
        bool hold = false;
        bool draining = false;
        bool overflow = false;
        std::uint32_t fired = 0;
        // Array observers, counted here so they never wake the component observer path.
        std::uint32_t observers[3]{};
        std::vector<std::pair<std::uint32_t, std::uint8_t>> observer_slots;
        // The array whose OnArrayRemoved is running now; it is read-only until it is freed.
        const TypeRec* removing = nullptr;
        std::uint32_t removing_index = 0;
    };

    // Emits OnArrayRemoved for one slot, then frees it. The observer sees the old elements.
    struct RemovingScope
    {
        Store& store;
        const TypeRec* type;
        std::uint32_t index;

        RemovingScope(Store& owner, const TypeRec& rec, std::uint32_t entity_index)
            : store(owner),
              type(owner.removing),
              index(owner.removing_index)
        {
            store.removing = &rec;
            store.removing_index = entity_index;
        }

        ~RemovingScope()
        {
            store.removing = type;
            store.removing_index = index;
        }

        RemovingScope(const RemovingScope&) = delete;
        RemovingScope& operator=(const RemovingScope&) = delete;
    };

    [[nodiscard]] bool being_removed(const Store& store, const TypeRec& type, std::uint32_t index)
    {
        return store.removing == &type && store.removing_index == index;
    }

    std::vector<ArrayEvent>& thread_events()
    {
        static thread_local std::vector<ArrayEvent> events;
        return events;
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

        for (std::size_t i = 0; i < impl_->components_.type_count(); ++i)
        {
            if (impl_->components_.key_at(i) == key)
            {
                note_status(EStatus::DuplicateRegistration, "type is already a component");
                return EStatus::DuplicateRegistration;
            }
        }

        Store* store = static_cast<Store*>(impl_->arrays_);

        if (store == nullptr)
        {
            store = new Store();
            impl_->arrays_ = store;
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
        Store* store = static_cast<Store*>(impl_->arrays_);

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
            store->types[i].id = static_cast<std::uint16_t>(i);
        }

        store->ids_assigned = true;
    }

    bool World::array_id_of(const void* key, std::uint16_t& id) const
    {
        const Store* store = static_cast<const Store*>(impl_->arrays_);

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
        const Store* store = static_cast<const Store*>(impl_->arrays_);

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

    EStatus World::check_array_access(const void* key, bool write) const
    {
        Impl::ThreadFrame* frame = impl_->thread_frame();
        const bool first = frame != nullptr && frame->access_status != nullptr &&
                           *frame->access_status == EStatus::Ok;
        const EStatus status = check_declared_access(key, write);

        // check_declared_access names components, relations, and messages; name the array here
        // so world_query.cpp stays unchanged.
        if (status != EStatus::Ok && first && frame->access_error != nullptr)
        {
            const char* system = frame->system_name != nullptr ? frame->system_name : "system";
            const char* name = array_name_for(key);
            *frame->access_error = std::string(system) + (write ? " write " : " read ") +
                                   (name != nullptr ? name : "array");
        }

        return status;
    }

    void World::arrays_release_world() noexcept
    {
        delete static_cast<Store*>(impl_->arrays_);
        impl_->arrays_ = nullptr;
    }

    void World::array_observer_added(EObserverKind kind, std::uint32_t slot)
    {
        Store* store = static_cast<Store*>(impl_->arrays_);

        if (store == nullptr)
        {
            store = new Store();
            impl_->arrays_ = store;
        }

        const auto index = static_cast<std::uint8_t>(kind);
        store->observer_slots.emplace_back(slot, index);
        ++store->observers[index];
    }

    bool World::array_observer_removed(std::uint32_t slot)
    {
        Store* store = static_cast<Store*>(impl_->arrays_);

        if (store == nullptr)
        {
            return false;
        }

        for (auto it = store->observer_slots.begin(); it != store->observer_slots.end(); ++it)
        {
            if (it->first == slot)
            {
                --store->observers[it->second];
                store->observer_slots.erase(it);
                return true;
            }
        }

        return false;
    }

    void World::array_emit(void* store_ptr, std::uint8_t kind, const void* event_key, Entity entity)
    {
        auto* store = static_cast<Store*>(store_ptr);

        if (store == nullptr || event_key == nullptr)
        {
            return;
        }

        if (kind > 2 || store->observers[kind] == 0)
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
            {
                const RemovingScope removing(store, type, entity.index);
                array_emit(&store,
                           static_cast<std::uint8_t>(EObserverKind::Removed),
                           type.event_key,
                           entity);
            }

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

        if (check_array_access(key, true) != EStatus::Ok)
        {
            return EStatus::AccessConflict;
        }

        if (!impl_->built_)
        {
            return EStatus::WorldNotBuilt;
        }

        Store* store = static_cast<Store*>(impl_->arrays_);

        if (store == nullptr || !store->ids_assigned)
        {
            return EStatus::InvalidComponent;
        }

        TypeRec* type = find_type(*store, key);

        if (type == nullptr)
        {
            return EStatus::InvalidComponent;
        }

        if (being_removed(*store, *type, entity.index))
        {
            note_status(EStatus::AccessConflict, "array is read-only in its own OnArrayRemoved");
            return EStatus::AccessConflict;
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
        Store* store = static_cast<Store*>(impl_->arrays_);

        if (store == nullptr || !store->ids_assigned || array_id >= store->types.size())
        {
            return EStatus::InvalidComponent;
        }

        entity = resolve_pending(entity);

        if (!impl_->pool_.alive(entity) || impl_->doomed(entity))
        {
            return EStatus::InvalidEntity;
        }

        TypeRec* type = &store->types[array_id];

        if (being_removed(*store, *type, entity.index))
        {
            note_status(EStatus::AccessConflict, "array is read-only in its own OnArrayRemoved");
            return EStatus::AccessConflict;
        }

        return array_touch(store, type, entity, count, nullptr, true);
    }

    std::uint32_t World::array_count_impl(const void* key, Entity entity) const
    {
        if (check_array_access(key, false) != EStatus::Ok)
        {
            return 0;
        }

        const Store* store = static_cast<const Store*>(impl_->arrays_);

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

        if (check_array_access(key, false) != EStatus::Ok)
        {
            return;
        }

        const Store* store = static_cast<const Store*>(impl_->arrays_);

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

        if (check_array_access(key, true) != EStatus::Ok)
        {
            return EStatus::AccessConflict;
        }

        if (!impl_->built_)
        {
            return EStatus::WorldNotBuilt;
        }

        Store* store = static_cast<Store*>(impl_->arrays_);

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

        if (being_removed(*store, *type, entity.index))
        {
            note_status(EStatus::AccessConflict, "array is read-only in its own OnArrayRemoved");
            return EStatus::AccessConflict;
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

    EStatus World::arrays_release_entity(Entity entity)
    {
        Store* store = static_cast<Store*>(impl_->arrays_);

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

            {
                const RemovingScope removing(*store, type, entity.index);
                array_emit(store,
                           static_cast<std::uint8_t>(EObserverKind::Removed),
                           type.event_key,
                           entity);
            }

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
        Store* store = static_cast<Store*>(impl_->arrays_);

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
        const Store* store = static_cast<const Store*>(impl_->arrays_);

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
            else if (check_array_access(type.key, true) != EStatus::Ok)
            {
                return EStatus::AccessConflict;
            }
        }

        return EStatus::Ok;
    }

    EStatus World::arrays_copy_entity(Entity from, Entity to)
    {
        Store* store = static_cast<Store*>(impl_->arrays_);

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
        const Store* store = static_cast<const Store*>(impl_->arrays_);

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
        Store* store = static_cast<Store*>(impl_->arrays_);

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

        Store* store = static_cast<Store*>(impl_->arrays_);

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
        Store* store = static_cast<Store*>(impl_->arrays_);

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

    void World::export_saved_arrays(const Entity* filter,
                                    std::uint32_t filter_count,
                                    std::vector<SavedArray>& entities) const
    {
        entities.clear();
        const Store* store = static_cast<const Store*>(impl_->arrays_);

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
    }

    EStatus World::import_entity_array(const char* name,
                                       Entity entity,
                                       std::uint32_t count,
                                       const void* bytes,
                                       std::uint32_t size)
    {
        Store* store = static_cast<Store*>(impl_->arrays_);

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

    void World::arrays_load_begin()
    {
        Store* store = static_cast<Store*>(impl_->arrays_);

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

                    if (slot.count == 0)
                    {
                        continue;
                    }

                    SlotCopy copy;
                    copy.type = type_index;
                    copy.index = page_index * kPageSlots + local;
                    copy.count = slot.count;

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

        image->pending = store->pending;
        store->undo = std::move(image);
        store->hold = true;
    }

    void World::arrays_load_rollback()
    {
        Store* store = static_cast<Store*>(impl_->arrays_);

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
        }

        store->pending = std::move(image->pending);
    }

    EStatus World::arrays_load_commit()
    {
        Store* store = static_cast<Store*>(impl_->arrays_);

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
        Store* store = static_cast<Store*>(impl_->arrays_);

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
        const Store* store = static_cast<const Store*>(impl_->arrays_);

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
        const Store* store = static_cast<const Store*>(impl_->arrays_);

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

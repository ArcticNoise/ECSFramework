#include "relation_store.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <string_view>

static_assert(std::atomic_ref<std::uint8_t>::is_always_lock_free);
static_assert(std::atomic_ref<std::uint8_t>::required_alignment <= alignof(std::uint8_t));

namespace ecs::detail
{
    RelationStore::End RelationStore::end_of(Entity entity)
    {
        return End{entity.index, entity.generation};
    }

    Entity RelationStore::entity_of(End end)
    {
        return Entity{end.index, end.generation};
    }

    bool RelationStore::end_less(End a, End b)
    {
        return a.index < b.index || (a.index == b.index && a.generation < b.generation);
    }

    bool RelationStore::end_eq(End a, End b)
    {
        return a.index == b.index && a.generation == b.generation;
    }

    EStatus RelationStore::register_type(const Desc& desc)
    {
        if (built_)
        {
            return EStatus::WorldNotBuilt;
        }

        if (desc.key == nullptr || desc.name == nullptr || desc.name[0] == '\0' ||
            std::string_view(desc.name) == "UNREGISTERED")
        {
            return EStatus::InvalidComponent;
        }

        if (types_.size() >= 65535)
        {
            return EStatus::CapacityExceeded;
        }

        const std::string_view name{desc.name};

        for (const Type& type : types_)
        {
            if (type.key == desc.key || std::string_view(type.name) == name)
            {
                return EStatus::DuplicateRegistration;
            }
        }

        Type type;
        type.key = desc.key;
        type.name = desc.name;
        type.cleanup = desc.cleanup;
        type.flags = desc.flags;
        types_.push_back(std::move(type));
        ids_assigned_ = false;
        return EStatus::Ok;
    }

    void RelationStore::assign_ids()
    {
        std::sort(types_.begin(),
                  types_.end(),
                  [](const Type& a, const Type& b)
                  {
                      return std::string_view(a.name) < std::string_view(b.name);
                  });

        for (std::size_t i = 0; i < types_.size(); ++i)
        {
            types_[i].id = static_cast<std::uint16_t>(i);
        }

        ids_assigned_ = true;
    }

    EStatus RelationStore::build()
    {
        assign_ids();
        built_ = true;
        return EStatus::Ok;
    }

    bool RelationStore::built() const
    {
        return built_;
    }

    std::uint16_t RelationStore::type_count() const
    {
        return static_cast<std::uint16_t>(types_.size());
    }

    bool RelationStore::find_id(const void* key, std::uint16_t& id) const
    {
        if (!ids_assigned_ || key == nullptr)
        {
            return false;
        }

        for (const Type& type : types_)
        {
            if (type.key == key)
            {
                id = type.id;
                return true;
            }
        }

        return false;
    }

    std::size_t RelationStore::testing_outgoing_slot_capacity(std::uint16_t id,
                                                              EntityIndex source) const
    {
        if (id >= types_.size())
        {
            return 0;
        }

        const Bucket* bucket = types_[id].outgoing.find(source);

        if (bucket != nullptr)
        {
            return bucket->map_index.capacity();
        }

        if (types_[id].outgoing.spare_bucket.has_value())
        {
            return types_[id].outgoing.spare_bucket->map_index.capacity();
        }

        return 0;
    }

    std::size_t RelationStore::testing_outgoing_link_capacity(std::uint16_t id,
                                                              EntityIndex source) const
    {
        if (id >= types_.size())
        {
            return 0;
        }

        const Bucket* bucket = types_[id].outgoing.find(source);

        if (bucket != nullptr)
        {
            return bucket->links.capacity();
        }

        if (types_[id].outgoing.spare_bucket.has_value())
        {
            return types_[id].outgoing.spare_bucket->links.capacity();
        }

        return 0;
    }

    RelationStore::Footprint RelationStore::testing_footprint() const
    {
        Footprint out;
        out.type_vector_bytes = types_.capacity() * sizeof(Type);
        out.cascade_bytes = cascade_.capacity() * sizeof(std::uint8_t);

        auto add_bucket = [](const Bucket& bucket,
                             std::size_t& links,
                             std::size_t& map_index,
                             std::size_t& map_slot)
        {
            links += bucket.links.capacity() * sizeof(Link);
            map_index += bucket.map_index.capacity() * sizeof(std::uint32_t);
            map_slot += bucket.map_slot.capacity() * sizeof(std::uint32_t);
        };

        auto add_spine = [&](const Spine& spine)
        {
            out.page_index_bytes += spine.pages.capacity() * sizeof(std::unique_ptr<Spine::Page>);
            out.page_index_slots += spine.pages.size();
            out.bucket_vector_bytes += spine.buckets.capacity() * sizeof(Bucket);
            out.owner_vector_bytes += spine.owners.capacity() * sizeof(EntityIndex);

            for (const std::unique_ptr<Spine::Page>& page : spine.pages)
            {
                if (page != nullptr)
                {
                    out.page_object_bytes += sizeof(Spine::Page);
                    ++out.live_pages;
                }
            }

            for (const Bucket& bucket : spine.buckets)
            {
                add_bucket(bucket, out.link_bytes, out.map_index_bytes, out.map_slot_bytes);
                ++out.live_buckets;
            }

            if (spine.spare_page != nullptr)
            {
                out.spare_page_bytes += sizeof(Spine::Page);
            }

            if (spine.spare_bucket.has_value())
            {
                add_bucket(*spine.spare_bucket,
                           out.spare_link_bytes,
                           out.spare_map_index_bytes,
                           out.spare_map_slot_bytes);
                ++out.spare_buckets;
                out.spare_link_capacity += spine.spare_bucket->links.capacity();
                out.spare_map_capacity += spine.spare_bucket->map_index.capacity();
            }
        };

        for (const Type& type : types_)
        {
            add_spine(type.outgoing);
            add_spine(type.incoming);
            out.added_bytes += type.added.capacity() * sizeof(Pair);
            out.changed_bytes += type.changed.capacity() * sizeof(Pair);
        }

        return out;
    }

    std::size_t RelationStore::testing_retained_bytes() const
    {
        const Footprint foot = testing_footprint();
        return foot.page_index_bytes + foot.page_object_bytes + foot.spare_page_bytes +
               foot.bucket_vector_bytes + foot.owner_vector_bytes + foot.link_bytes +
               foot.map_index_bytes + foot.map_slot_bytes + foot.spare_link_bytes +
               foot.spare_map_index_bytes + foot.spare_map_slot_bytes + foot.added_bytes +
               foot.changed_bytes + foot.cascade_bytes + foot.type_vector_bytes;
    }

    bool RelationStore::find_name(const char* name, std::uint16_t& id) const
    {
        if (!built_ || name == nullptr)
        {
            return false;
        }

        const std::string_view wanted{name};

        for (const Type& type : types_)
        {
            if (std::string_view(type.name) == wanted)
            {
                id = type.id;
                return true;
            }
        }

        return false;
    }

    const void* RelationStore::key_at(std::uint16_t id) const
    {
        if (id >= types_.size())
        {
            return nullptr;
        }

        return types_[id].key;
    }

    const char* RelationStore::name_at(std::uint16_t id) const
    {
        if (id >= types_.size() || types_[id].name == nullptr)
        {
            return "";
        }

        return types_[id].name;
    }

    ERelationCleanup RelationStore::cleanup_at(std::uint16_t id) const
    {
        if (id >= types_.size())
        {
            return ERelationCleanup::RemoveLink;
        }

        return types_[id].cleanup;
    }

    bool RelationStore::exclusive_at(std::uint16_t id) const
    {
        if (id >= types_.size())
        {
            return false;
        }

        return has_relation_flag(types_[id].flags, ERelationFlags::Exclusive);
    }

    void RelationStore::set_track_added(std::uint16_t id)
    {
        if (id < types_.size())
        {
            std::atomic_ref<std::uint8_t>(types_[id].track_added)
                .store(1, std::memory_order_relaxed);
        }
    }

    void RelationStore::set_track_changed(std::uint16_t id)
    {
        if (id < types_.size())
        {
            std::atomic_ref<std::uint8_t>(types_[id].track_changed)
                .store(1, std::memory_order_relaxed);
        }
    }

    const RelationStore::Bucket* RelationStore::Spine::find(EntityIndex index) const
    {
        const std::size_t page = static_cast<std::size_t>(index >> kShift);

        if (page >= pages.size() || pages[page] == nullptr)
        {
            return nullptr;
        }

        const std::uint32_t id = pages[page]->slot[index & kMask];

        if (id == 0 || id > buckets.size())
        {
            return nullptr;
        }

        return &buckets[id - 1];
    }

    RelationStore::Bucket* RelationStore::Spine::find_mut(EntityIndex index)
    {
        const std::size_t page = static_cast<std::size_t>(index >> kShift);

        if (page >= pages.size() || pages[page] == nullptr)
        {
            return nullptr;
        }

        const std::uint32_t id = pages[page]->slot[index & kMask];

        if (id == 0 || id > buckets.size())
        {
            return nullptr;
        }

        return &buckets[id - 1];
    }

    RelationStore::Bucket& RelationStore::Spine::ensure(EntityIndex index)
    {
        const std::size_t page = static_cast<std::size_t>(index >> kShift);

        if (pages.size() <= page)
        {
            pages.resize(page + 1);
        }

        if (pages[page] == nullptr)
        {
            if (spare_page != nullptr)
            {
                pages[page] = std::move(spare_page);
            }
            else
            {
                pages[page] = std::make_unique<Page>();
            }
        }

        std::uint32_t& id = pages[page]->slot[index & kMask];

        if (id == 0)
        {
            if (spare_bucket.has_value())
            {
                buckets.push_back(std::move(*spare_bucket));
                spare_bucket.reset();
            }
            else
            {
                buckets.emplace_back();
            }

            owners.push_back(index);
            id = static_cast<std::uint32_t>(buckets.size());
            ++pages[page]->live;
        }

        return buckets[id - 1];
    }

    constexpr std::size_t kParkedLimit = 64;

#if defined(_MSC_VER)
    __declspec(noinline)
#else
    [[gnu::noinline]] [[gnu::cold]]
#endif
    void RelationStore::release_bulk_capacity(Bucket& bucket)
    {
        if (bucket.links.capacity() > kParkedLimit)
        {
            std::vector<Link> kept;
            kept.reserve(kParkedLimit);
            bucket.links.swap(kept);
        }

        if (bucket.map_index.capacity() > kParkedLimit || bucket.map_slot.capacity() > kParkedLimit)
        {
            std::vector<std::uint32_t> index(kParkedLimit, Bucket::kEmpty);
            std::vector<std::uint32_t> slots(kParkedLimit, 0);
            bucket.map_index.swap(index);
            bucket.map_slot.swap(slots);
        }
    }

    void RelationStore::Spine::drop_if_empty(EntityIndex index)
    {
        const std::size_t page = static_cast<std::size_t>(index >> kShift);

        if (page >= pages.size() || pages[page] == nullptr)
        {
            return;
        }

        std::uint32_t& id = pages[page]->slot[index & kMask];

        if (id == 0 || id > buckets.size() || !buckets[id - 1].links.empty())
        {
            return;
        }

        const std::uint32_t last = static_cast<std::uint32_t>(buckets.size());

        if (!spare_bucket.has_value())
        {
            Bucket& emptied = buckets[id - 1];

            if (emptied.links.capacity() > kParkedLimit ||
                emptied.map_index.capacity() > kParkedLimit ||
                emptied.map_slot.capacity() > kParkedLimit) [[unlikely]]
            {
                release_bulk_capacity(emptied);
            }

            spare_bucket = std::move(emptied);
        }

        if (id != last)
        {
            buckets[id - 1] = std::move(buckets[last - 1]);
            owners[id - 1] = owners[last - 1];
            const EntityIndex moved = owners[id - 1];
            pages[static_cast<std::size_t>(moved >> kShift)]->slot[moved & kMask] = id;
        }

        buckets.pop_back();
        owners.pop_back();
        id = 0;

        if (pages[page]->live > 0)
        {
            --pages[page]->live;
        }

        if (pages[page]->live == 0)
        {
            if (spare_page == nullptr)
            {
                spare_page = std::move(pages[page]);
            }
            else
            {
                pages[page].reset();
            }
        }

        if (buckets.empty() && buckets.capacity() > 1)
        {
            std::vector<Bucket>().swap(buckets);
            std::vector<EntityIndex>().swap(owners);
        }
    }

    int RelationStore::find_out(const Type& type, Entity source, Entity target) const
    {
        const Bucket* bucket = type.outgoing.find(source.index);

        if (bucket == nullptr)
        {
            return -1;
        }

        if (bucket->map_index.empty())
        {
            return -1;
        }

        const std::uint32_t mask = static_cast<std::uint32_t>(bucket->map_index.size() - 1);
        std::uint32_t cursor = (target.index * 0x9E3779B1u) & mask;

        for (std::size_t step = 0; step < bucket->map_index.size(); ++step)
        {
            const std::uint32_t key = bucket->map_index[cursor];

            if (key == Bucket::kEmpty)
            {
                return -1;
            }

            if (key == target.index)
            {
                const std::uint32_t slot = bucket->map_slot[cursor];

                if (slot < bucket->links.size() && bucket->links[slot].index == target.index &&
                    bucket->links[slot].generation == target.generation)
                {
                    return static_cast<int>(slot);
                }

                return -1;
            }

            cursor = (cursor + 1u) & mask;
        }

        return -1;
    }

    void RelationStore::rehash(Bucket& bucket, std::size_t cap)
    {
        std::vector<std::uint32_t> index(cap, Bucket::kEmpty);
        std::vector<std::uint32_t> slots(cap, 0);
        const auto mask = static_cast<std::uint32_t>(cap - 1);

        for (std::uint32_t slot = 0; slot < bucket.links.size(); ++slot)
        {
            std::uint32_t cursor = (bucket.links[slot].index * 0x9E3779B1u) & mask;

            while (index[cursor] != Bucket::kEmpty)
            {
                cursor = (cursor + 1u) & mask;
            }

            index[cursor] = bucket.links[slot].index;
            slots[cursor] = slot;
        }

        bucket.map_index.swap(index);
        bucket.map_slot.swap(slots);
    }

    void RelationStore::note_slot(Bucket& bucket, EntityIndex target, std::uint32_t slot)
    {
        if (bucket.map_index.empty() || bucket.links.size() * 2 > bucket.map_index.size())
        {
            std::size_t cap = bucket.map_index.empty() ? 2 : bucket.map_index.size() * 2;

            while (cap < bucket.links.size() * 2)
            {
                cap *= 2;
            }

            rehash(bucket, cap);
            return;
        }

        const auto mask = static_cast<std::uint32_t>(bucket.map_index.size() - 1);
        std::uint32_t cursor = (target * 0x9E3779B1u) & mask;
        std::uint32_t tomb = Bucket::kEmpty;

        for (std::size_t step = 0; step < bucket.map_index.size(); ++step)
        {
            const std::uint32_t key = bucket.map_index[cursor];

            if (key == target)
            {
                bucket.map_slot[cursor] = slot;
                return;
            }

            if (key == Bucket::kTomb && tomb == Bucket::kEmpty)
            {
                tomb = cursor;
            }

            if (key == Bucket::kEmpty)
            {
                const std::uint32_t at = tomb == Bucket::kEmpty ? cursor : tomb;
                bucket.map_index[at] = target;
                bucket.map_slot[at] = slot;
                return;
            }

            cursor = (cursor + 1u) & mask;
        }

        rehash(bucket, bucket.map_index.size());
    }

    void RelationStore::retarget(Bucket& bucket, EntityIndex target, std::uint32_t slot)
    {
        if (bucket.map_index.empty())
        {
            return;
        }

        const auto mask = static_cast<std::uint32_t>(bucket.map_index.size() - 1);
        std::uint32_t cursor = (target * 0x9E3779B1u) & mask;

        for (std::size_t step = 0; step < bucket.map_index.size(); ++step)
        {
            const std::uint32_t key = bucket.map_index[cursor];

            if (key == Bucket::kEmpty)
            {
                return;
            }

            if (key == target)
            {
                bucket.map_slot[cursor] = slot;
                return;
            }

            cursor = (cursor + 1u) & mask;
        }
    }

    void RelationStore::clear_slot(Bucket& bucket, EntityIndex target)
    {
        if (bucket.map_index.empty())
        {
            return;
        }

        const auto mask = static_cast<std::uint32_t>(bucket.map_index.size() - 1);
        std::uint32_t cursor = (target * 0x9E3779B1u) & mask;

        for (std::size_t step = 0; step < bucket.map_index.size(); ++step)
        {
            const std::uint32_t key = bucket.map_index[cursor];

            if (key == Bucket::kEmpty)
            {
                return;
            }

            if (key == target)
            {
                bucket.map_index[cursor] = Bucket::kTomb;
                return;
            }

            cursor = (cursor + 1u) & mask;
        }
    }

    void RelationStore::swap_pop(std::vector<Link>& bucket, std::uint32_t slot, Spine& mirror)
    {
        const std::uint32_t last = static_cast<std::uint32_t>(bucket.size() - 1);

        if (slot != last)
        {
            bucket[slot] = bucket[last];
            const Link moved = bucket[slot];
            Bucket* other = mirror.find_mut(moved.index);

            if (other != nullptr && moved.mirror < other->links.size())
            {
                other->links[moved.mirror].mirror = slot;
            }
        }

        bucket.pop_back();
    }

    void RelationStore::erase_out_slot(Type& type, EntityIndex source, std::uint32_t slot)
    {
        Bucket* bucket = type.outgoing.find_mut(source);

        if (bucket == nullptr || slot >= bucket->links.size())
        {
            return;
        }

        const Link gone = bucket->links[slot];
        clear_slot(*bucket, gone.index);
        Bucket* incoming = type.incoming.find_mut(gone.index);

        if (incoming != nullptr && gone.mirror < incoming->links.size())
        {
            swap_pop(incoming->links, gone.mirror, type.outgoing);
        }

        bucket = type.outgoing.find_mut(source);

        if (bucket == nullptr || slot >= bucket->links.size())
        {
            type.incoming.drop_if_empty(gone.index);
            return;
        }

        std::vector<Link>& links = bucket->links;
        const std::uint32_t last = static_cast<std::uint32_t>(links.size() - 1);

        if (slot != last)
        {
            links[slot] = links[last];
            const Link moved = links[slot];
            Bucket* moved_in = type.incoming.find_mut(moved.index);

            if (moved_in != nullptr && moved.mirror < moved_in->links.size())
            {
                moved_in->links[moved.mirror].mirror = slot;
            }

            retarget(*bucket, moved.index, slot);
        }

        links.pop_back();
        type.outgoing.drop_if_empty(source);
        type.incoming.drop_if_empty(gone.index);
    }

    void RelationStore::note_added(Type& type, Entity source, Entity target)
    {
        if (std::atomic_ref<std::uint8_t>(type.track_added).load(std::memory_order_relaxed) == 0)
        {
            return;
        }

        type.added.push_back(Pair{end_of(source), end_of(target)});
    }

    void RelationStore::note_changed(Type& type, Entity source, Entity target)
    {
        if (std::atomic_ref<std::uint8_t>(type.track_changed).load(std::memory_order_relaxed) == 0)
        {
            return;
        }

        type.changed.push_back(Pair{end_of(source), end_of(target)});
    }

    RelationStore::AddOutcome RelationStore::add(std::uint16_t id, Entity source, Entity target)
    {
        AddOutcome outcome;

        if (!built_ || id >= types_.size())
        {
            outcome.status = EStatus::InvalidComponent;
            return outcome;
        }

        Type& type = types_[id];

        if (find_out(type, source, target) >= 0)
        {
            outcome.status = EStatus::AlreadyExists;
            return outcome;
        }

        if (exclusive_at(id))
        {
            const Bucket* existing = type.outgoing.find(source.index);
            std::vector<Link> previous =
                existing != nullptr ? existing->links : std::vector<Link>{};

            for (const Link& link : previous)
            {
                if (link.index == target.index && link.generation == target.generation)
                {
                    continue;
                }

                outcome.replaced = true;
                outcome.previous = Entity{link.index, link.generation};
                const int slot = find_out(type, source, outcome.previous);

                if (slot >= 0)
                {
                    erase_out_slot(type, source.index, static_cast<std::uint32_t>(slot));
                }
            }
        }

        Bucket& out_bucket = type.outgoing.ensure(source.index);
        Bucket& in_bucket = type.incoming.ensure(target.index);
        const std::uint32_t out_slot = static_cast<std::uint32_t>(out_bucket.links.size());
        const std::uint32_t in_slot = static_cast<std::uint32_t>(in_bucket.links.size());
        out_bucket.links.push_back(Link{target.index, target.generation, in_slot});
        in_bucket.links.push_back(Link{source.index, source.generation, out_slot});
        note_slot(out_bucket, target.index, out_slot);

        if (outcome.replaced)
        {
            note_changed(type, source, target);
        }
        else
        {
            note_added(type, source, target);
        }

        outcome.status = EStatus::Ok;
        return outcome;
    }

    EStatus RelationStore::remove(std::uint16_t id, Entity source, Entity target)
    {
        if (!built_ || id >= types_.size())
        {
            return EStatus::InvalidComponent;
        }

        Type& type = types_[id];
        const int slot = find_out(type, source, target);

        if (slot < 0)
        {
            return EStatus::NotFound;
        }

        erase_out_slot(type, source.index, static_cast<std::uint32_t>(slot));
        return EStatus::Ok;
    }

    bool RelationStore::has(std::uint16_t id, Entity source, Entity target) const
    {
        if (id >= types_.size())
        {
            return false;
        }

        return find_out(types_[id], source, target) >= 0;
    }

    Entity RelationStore::first_target(std::uint16_t id, Entity source) const
    {
        const Bucket* bucket =
            id < types_.size() ? types_[id].outgoing.find(source.index) : nullptr;

        if (bucket == nullptr)
        {
            return kNullEntity;
        }

        const std::vector<Link>& links = bucket->links;

        if (links.empty())
        {
            return kNullEntity;
        }

        Link best = links[0];

        for (const Link& link : links)
        {
            if (end_less(End{link.index, link.generation}, End{best.index, best.generation}))
            {
                best = link;
            }
        }

        return Entity{best.index, best.generation};
    }

    std::size_t RelationStore::pair_count() const
    {
        std::size_t n = 0;

        for (const Type& type : types_)
        {
            for (const Bucket& bucket : type.outgoing.buckets)
            {
                n += bucket.links.size();
            }
        }

        return n;
    }

    bool RelationStore::empty() const
    {
        return pair_count() == 0;
    }

    void RelationStore::each_pairs(std::uint16_t id,
                                   void* user,
                                   void (*fn)(void*, Entity, Entity)) const
    {
        if (id >= types_.size() || fn == nullptr)
        {
            return;
        }

        const Type& type = types_[id];

        type.outgoing.for_each(
            [&](EntityIndex, const Bucket& bucket)
            {
                std::vector<Link> links = bucket.links;
                std::sort(links.begin(),
                          links.end(),
                          [](const Link& a, const Link& b)
                          {
                              return end_less(End{a.index, a.generation},
                                              End{b.index, b.generation});
                          });

                for (const Link& link : links)
                {
                    const Bucket* incoming = type.incoming.find(link.index);

                    if (incoming == nullptr || link.mirror >= incoming->links.size())
                    {
                        continue;
                    }

                    const Link& back = incoming->links[link.mirror];
                    fn(user,
                       Entity{back.index, back.generation},
                       Entity{link.index, link.generation});
                }
            });
    }

    void RelationStore::each_from(std::uint16_t id,
                                  Entity source,
                                  void* user,
                                  void (*fn)(void*, Entity)) const
    {
        const Bucket* bucket =
            id < types_.size() ? types_[id].outgoing.find(source.index) : nullptr;

        if (id >= types_.size() || fn == nullptr || bucket == nullptr)
        {
            return;
        }

        std::vector<Link> links = bucket->links;
        std::sort(links.begin(),
                  links.end(),
                  [](const Link& a, const Link& b)
                  {
                      return end_less(End{a.index, a.generation}, End{b.index, b.generation});
                  });

        for (const Link& link : links)
        {
            fn(user, Entity{link.index, link.generation});
        }
    }

    void RelationStore::each_to(std::uint16_t id,
                                Entity target,
                                void* user,
                                void (*fn)(void*, Entity)) const
    {
        const Bucket* bucket =
            id < types_.size() ? types_[id].incoming.find(target.index) : nullptr;

        if (id >= types_.size() || fn == nullptr || bucket == nullptr)
        {
            return;
        }

        std::vector<Link> links = bucket->links;
        std::sort(links.begin(),
                  links.end(),
                  [](const Link& a, const Link& b)
                  {
                      return end_less(End{a.index, a.generation}, End{b.index, b.generation});
                  });

        for (const Link& link : links)
        {
            fn(user, Entity{link.index, link.generation});
        }
    }

    void RelationStore::each_source(std::uint16_t id, void* user, void (*fn)(void*, Entity)) const
    {
        if (id >= types_.size() || fn == nullptr)
        {
            return;
        }

        const Type& type = types_[id];

        // An outgoing bucket holds one source's links, so one call per bucket visits each
        // source once, in index order.
        type.outgoing.for_each(
            [&](EntityIndex, const Bucket& bucket)
            {
                for (const Link& link : bucket.links)
                {
                    const Bucket* incoming = type.incoming.find(link.index);

                    if (incoming != nullptr && link.mirror < incoming->links.size())
                    {
                        const Link& back = incoming->links[link.mirror];
                        fn(user, Entity{back.index, back.generation});
                        return;
                    }
                }
            });
    }

    void RelationStore::each_added(std::uint16_t id,
                                   void* user,
                                   void (*fn)(void*, Entity, Entity)) const
    {
        if (id >= types_.size() || fn == nullptr)
        {
            return;
        }

        std::vector<Pair> marks = types_[id].added;
        std::sort(marks.begin(),
                  marks.end(),
                  [](const Pair& a, const Pair& b)
                  {
                      if (!end_eq(a.source, b.source))
                      {
                          return end_less(a.source, b.source);
                      }

                      return end_less(a.target, b.target);
                  });
        marks.erase(std::unique(marks.begin(),
                                marks.end(),
                                [](const Pair& a, const Pair& b)
                                {
                                    return end_eq(a.source, b.source) && end_eq(a.target, b.target);
                                }),
                    marks.end());

        for (const Pair& pair : marks)
        {
            const Entity source = entity_of(pair.source);
            const Entity target = entity_of(pair.target);

            if (has(id, source, target))
            {
                fn(user, source, target);
            }
        }
    }

    void RelationStore::each_changed(std::uint16_t id,
                                     void* user,
                                     void (*fn)(void*, Entity, Entity)) const
    {
        if (id >= types_.size() || fn == nullptr)
        {
            return;
        }

        std::vector<Pair> marks = types_[id].changed;
        std::sort(marks.begin(),
                  marks.end(),
                  [](const Pair& a, const Pair& b)
                  {
                      if (!end_eq(a.source, b.source))
                      {
                          return end_less(a.source, b.source);
                      }

                      return end_less(a.target, b.target);
                  });
        marks.erase(std::unique(marks.begin(),
                                marks.end(),
                                [](const Pair& a, const Pair& b)
                                {
                                    return end_eq(a.source, b.source) && end_eq(a.target, b.target);
                                }),
                    marks.end());

        for (const Pair& pair : marks)
        {
            const Entity source = entity_of(pair.source);
            const Entity target = entity_of(pair.target);

            if (has(id, source, target))
            {
                fn(user, source, target);
            }
        }
    }

    void RelationStore::visit_pairs(void* user,
                                    void (*fn)(void*, std::uint16_t, Entity, Entity)) const
    {
        if (fn == nullptr)
        {
            return;
        }

        for (std::uint16_t id = 0; id < types_.size(); ++id)
        {
            const Type& type = types_[id];

            type.outgoing.for_each(
                [&](EntityIndex, const Bucket& bucket)
                {
                    std::vector<Link> links = bucket.links;
                    std::sort(links.begin(),
                              links.end(),
                              [](const Link& a, const Link& b)
                              {
                                  return end_less(End{a.index, a.generation},
                                                  End{b.index, b.generation});
                              });

                    for (const Link& link : links)
                    {
                        const Bucket* incoming = type.incoming.find(link.index);

                        if (incoming == nullptr || link.mirror >= incoming->links.size())
                        {
                            continue;
                        }

                        const Link& back = incoming->links[link.mirror];
                        fn(user,
                           id,
                           Entity{back.index, back.generation},
                           Entity{link.index, link.generation});
                    }
                });
        }
    }

    void RelationStore::collect_dependents(Entity target, std::vector<Entity>& out) const
    {
        out.clear();

        for (const Type& type : types_)
        {
            const Bucket* incoming = type.incoming.find(target.index);

            if (type.cleanup != ERelationCleanup::DestroySource || incoming == nullptr)
            {
                continue;
            }

            std::vector<Link> links = incoming->links;
            std::sort(links.begin(),
                      links.end(),
                      [](const Link& a, const Link& b)
                      {
                          return end_less(End{a.index, a.generation}, End{b.index, b.generation});
                      });

            for (const Link& link : links)
            {
                if (link.index == target.index && link.generation == target.generation)
                {
                    continue;
                }

                out.push_back(Entity{link.index, link.generation});
            }
        }
    }

    void RelationStore::collect_touches(Entity entity, std::vector<Touch>& out) const
    {
        out.clear();

        for (std::uint16_t id = 0; id < types_.size(); ++id)
        {
            const Type& type = types_[id];

            const Bucket* outgoing = type.outgoing.find(entity.index);

            if (outgoing != nullptr)
            {
                std::vector<Link> links = outgoing->links;
                std::sort(links.begin(),
                          links.end(),
                          [](const Link& a, const Link& b)
                          {
                              return end_less(End{a.index, a.generation},
                                              End{b.index, b.generation});
                          });

                for (const Link& link : links)
                {
                    Touch touch;
                    touch.relation = id;
                    touch.source = entity;
                    touch.target = Entity{link.index, link.generation};
                    out.push_back(touch);
                }
            }

            const Bucket* incoming = type.incoming.find(entity.index);

            if (incoming == nullptr)
            {
                continue;
            }

            std::vector<Link> links = incoming->links;
            std::sort(links.begin(),
                      links.end(),
                      [](const Link& a, const Link& b)
                      {
                          return end_less(End{a.index, a.generation}, End{b.index, b.generation});
                      });

            for (const Link& link : links)
            {
                if (link.index == entity.index && link.generation == entity.generation)
                {
                    continue;
                }

                Touch touch;
                touch.relation = id;
                touch.source = Entity{link.index, link.generation};
                touch.target = entity;
                out.push_back(touch);
            }
        }
    }

    bool RelationStore::next_touch(Entity entity, Touch& out) const
    {
        std::vector<Touch> touches;
        collect_touches(entity, touches);

        if (touches.empty())
        {
            return false;
        }

        out = touches.front();
        return true;
    }

    EStatus RelationStore::unlink(const Touch& touch)
    {
        return remove(touch.relation, touch.source, touch.target);
    }

    bool RelationStore::cascade_contains(EntityIndex index) const
    {
        return index < cascade_.size() && cascade_[index] != 0;
    }

    void RelationStore::cascade_mark(EntityIndex index)
    {
        if (cascade_.size() <= index)
        {
            cascade_.resize(static_cast<std::size_t>(index) + 1, 0);
        }

        cascade_[index] = 1;
    }

    void RelationStore::cascade_unmark(EntityIndex index)
    {
        if (index < cascade_.size())
        {
            cascade_[index] = 0;
        }
    }

    void RelationStore::clear_marks()
    {
        for (Type& type : types_)
        {
            type.added.clear();
            type.changed.clear();
        }
    }

    void RelationStore::clear_pairs()
    {
        for (Type& type : types_)
        {
            type.outgoing = Spine{};
            type.incoming = Spine{};
            type.added.clear();
            type.changed.clear();
        }

        cascade_.clear();
    }
} // namespace ecs::detail

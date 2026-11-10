#pragma once

#include <ecs/ERelationCleanup.hpp>
#include <ecs/ERelationFlags.hpp>
#include <ecs/EStatus.hpp>
#include <ecs/Entity.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace ecs::detail
{
    class RelationStore
    {
    public:
        static constexpr std::uint32_t kObserverCeiling = 1000000;

        RelationStore();
        ~RelationStore();
        RelationStore(RelationStore&&) noexcept;
        RelationStore& operator=(RelationStore&&) noexcept;
        RelationStore(const RelationStore&) = delete;
        RelationStore& operator=(const RelationStore&) = delete;

        struct Desc
        {
            const void* key = nullptr;
            const char* name = nullptr;
            ERelationCleanup cleanup = ERelationCleanup::RemoveLink;
            ERelationFlags flags = ERelationFlags::None;
        };

        struct Touch
        {
            std::uint16_t relation = 0;
            Entity source{};
            Entity target{};
        };

        EStatus register_type(const Desc& desc);
        void assign_ids();
        EStatus build();
        [[nodiscard]] bool built() const;
        [[nodiscard]] std::uint16_t type_count() const;
        [[nodiscard]] bool find_id(const void* key, std::uint16_t& id) const;
        [[nodiscard]] bool find_name(const char* name, std::uint16_t& id) const;
        [[nodiscard]] const void* key_at(std::uint16_t id) const;
        [[nodiscard]] const char* name_at(std::uint16_t id) const;
        [[nodiscard]] ERelationCleanup cleanup_at(std::uint16_t id) const;
        [[nodiscard]] bool exclusive_at(std::uint16_t id) const;
        [[nodiscard]] std::size_t testing_outgoing_slot_capacity(std::uint16_t id,
                                                                 EntityIndex source) const;
        [[nodiscard]] std::size_t testing_outgoing_link_capacity(std::uint16_t id,
                                                                 EntityIndex source) const;

        struct Footprint
        {
            std::size_t page_index_bytes = 0;
            std::size_t page_object_bytes = 0;
            std::size_t spare_page_bytes = 0;
            std::size_t bucket_vector_bytes = 0;
            std::size_t owner_vector_bytes = 0;
            std::size_t link_bytes = 0;
            std::size_t map_index_bytes = 0;
            std::size_t map_slot_bytes = 0;
            std::size_t spare_link_bytes = 0;
            std::size_t spare_map_index_bytes = 0;
            std::size_t spare_map_slot_bytes = 0;
            std::size_t added_bytes = 0;
            std::size_t changed_bytes = 0;
            std::size_t cascade_bytes = 0;
            std::size_t type_vector_bytes = 0;
            std::size_t live_buckets = 0;
            std::size_t live_pages = 0;
            std::size_t page_index_slots = 0;
            std::size_t spare_buckets = 0;
            std::size_t spare_link_capacity = 0;
            std::size_t spare_map_capacity = 0;
        };

        [[nodiscard]] Footprint testing_footprint() const;
        [[nodiscard]] std::size_t testing_retained_bytes() const;

        void set_track_added(std::uint16_t id);
        void set_track_changed(std::uint16_t id);

        struct AddOutcome
        {
            EStatus status = EStatus::Ok;
            bool replaced = false;
            Entity previous{};
        };

        [[nodiscard]] AddOutcome add(std::uint16_t id, Entity source, Entity target);
        EStatus set_payload_layout(const void* key, std::uint32_t size, std::uint32_t align);
        EStatus set_payload(std::uint16_t id,
                            Entity source,
                            Entity target,
                            const void* payload,
                            std::uint32_t size);
        void write_payload(std::uint16_t id, Entity source, Entity target, const void* payload);
        void erase_payload(std::uint16_t id, Entity source, Entity target);
        void clear_payloads();
        [[nodiscard]] const void* payload_ptr(std::uint16_t id, Entity source, Entity target) const;
        [[nodiscard]] std::uint32_t payload_size_at(std::uint16_t id) const;
        [[nodiscard]] EStatus remove(std::uint16_t id, Entity source, Entity target);
        [[nodiscard]] bool has(std::uint16_t id, Entity source, Entity target) const;
        [[nodiscard]] Entity first_target(std::uint16_t id, Entity source) const;
        [[nodiscard]] std::size_t pair_count() const;
        [[nodiscard]] bool empty() const;

        void each_pairs(std::uint16_t id, void* user, void (*fn)(void*, Entity, Entity)) const;
        void each_from(std::uint16_t id,
                       Entity source,
                       void* user,
                       void (*fn)(void*, Entity)) const;
        void each_to(std::uint16_t id, Entity target, void* user, void (*fn)(void*, Entity)) const;
        void each_added(std::uint16_t id, void* user, void (*fn)(void*, Entity, Entity)) const;
        void each_changed(std::uint16_t id, void* user, void (*fn)(void*, Entity, Entity)) const;
        void visit_pairs(void* user, void (*fn)(void*, std::uint16_t, Entity, Entity)) const;

        void collect_dependents(Entity target, std::vector<Entity>& out) const;
        void collect_touches(Entity entity, std::vector<Touch>& out) const;
        [[nodiscard]] bool next_touch(Entity entity, Touch& out) const;
        [[nodiscard]] EStatus unlink(const Touch& touch);

        [[nodiscard]] bool cascade_contains(EntityIndex index) const;
        void cascade_mark(EntityIndex index);
        void cascade_unmark(EntityIndex index);

        void clear_marks();
        void clear_pairs();

    private:
        struct End
        {
            EntityIndex index = 0;
            EntityGeneration generation = 0;
        };

        struct Link
        {
            EntityIndex index = 0;
            EntityGeneration generation = 0;
            std::uint32_t mirror = 0;
        };

        struct Bucket
        {
            static constexpr std::uint32_t kEmpty = 0xffffffffu;
            static constexpr std::uint32_t kTomb = 0xfffffffeu;

            std::vector<Link> links;
            std::vector<std::uint32_t> map_index;
            std::vector<std::uint32_t> map_slot;
        };

        struct Pair
        {
            End source{};
            End target{};
        };

        struct Spine
        {
            static constexpr std::uint32_t kShift = 6;
            static constexpr std::uint32_t kPage = 1u << kShift;
            static constexpr std::uint32_t kMask = kPage - 1u;

            struct Page
            {
                std::uint32_t slot[kPage] = {};
                std::uint32_t live = 0;
            };

            std::vector<std::unique_ptr<Page>> pages;
            std::vector<Bucket> buckets;
            std::vector<EntityIndex> owners;
            std::unique_ptr<Page> spare_page;
            std::optional<Bucket> spare_bucket;

            [[nodiscard]] const Bucket* find(EntityIndex index) const;
            [[nodiscard]] Bucket* find_mut(EntityIndex index);
            Bucket& ensure(EntityIndex index);
            void drop_if_empty(EntityIndex index);

            template <typename Fn>
            void for_each(Fn&& fn) const
            {
                for (std::size_t page = 0; page < pages.size(); ++page)
                {
                    const Page* node = pages[page].get();

                    if (node == nullptr)
                    {
                        continue;
                    }

                    for (std::uint32_t slot = 0; slot < kPage; ++slot)
                    {
                        const std::uint32_t id = node->slot[slot];

                        if (id == 0)
                        {
                            continue;
                        }

                        const auto index = static_cast<EntityIndex>((page << kShift) | slot);
                        fn(index, buckets[id - 1]);
                    }
                }
            }
        };

        struct Type
        {
            const void* key = nullptr;
            const char* name = nullptr;
            ERelationCleanup cleanup = ERelationCleanup::RemoveLink;
            ERelationFlags flags = ERelationFlags::None;
            std::uint16_t id = 0;
            Spine outgoing;
            Spine incoming;
            std::vector<Pair> added;
            std::vector<Pair> changed;
            std::uint8_t track_added = 0;
            std::uint8_t track_changed = 0;
        };

        [[nodiscard]] static End end_of(Entity entity);
        [[nodiscard]] static Entity entity_of(End end);
        [[nodiscard]] static bool end_less(End a, End b);
        [[nodiscard]] static bool end_eq(End a, End b);
        [[nodiscard]] int find_out(const Type& type, Entity source, Entity target) const;
        void swap_pop(std::vector<Link>& bucket, std::uint32_t slot, Spine& mirror);
        void rehash(Bucket& bucket, std::size_t cap);
        static void release_bulk_capacity(Bucket& bucket);
        void note_slot(Bucket& bucket, EntityIndex target, std::uint32_t slot);
        void retarget(Bucket& bucket, EntityIndex target, std::uint32_t slot);
        void clear_slot(Bucket& bucket, EntityIndex target);
        void erase_out_slot(Type& type, EntityIndex source, std::uint32_t slot);
        void note_added(Type& type, Entity source, Entity target);
        void note_changed(Type& type, Entity source, Entity target);

        std::vector<Type> types_;
        std::vector<std::uint8_t> cascade_;
        bool built_ = false;
        bool ids_assigned_ = false;

        struct PayloadTables;
        std::unique_ptr<PayloadTables> payloads_;
    };
} // namespace ecs::detail

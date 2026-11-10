#pragma once

#include <ecs/EStatus.hpp>
#include <ecs/Entity.hpp>
#include <ecs/EntityGeneration.hpp>
#include <ecs/EntityIndex.hpp>

#include <cstdint>
#include <vector>

namespace ecs::detail
{
    class EntityPool
    {
    public:
        explicit EntityPool(EntityIndex max_entities);

        EntityPool(const EntityPool&) = delete;
        EntityPool& operator=(const EntityPool&) = delete;
        EntityPool(EntityPool&&) noexcept = default;
        EntityPool& operator=(EntityPool&&) noexcept = default;
        ~EntityPool() = default;

        [[nodiscard]] Entity create();
        void reset();
        [[nodiscard]] Entity reserve();
        EStatus commit(Entity entity);
        EStatus destroy(Entity entity);
        [[nodiscard]] bool alive(Entity entity) const;
        [[nodiscard]] EntityIndex living_count() const;
        [[nodiscard]] EntityIndex high_water() const;
        [[nodiscard]] bool slot_alive(EntityIndex index) const;
        [[nodiscard]] EntityGeneration generation_at(EntityIndex index) const;
        EStatus restore_slot(EntityIndex index, EntityGeneration generation, bool alive);
        void set_next_index(EntityIndex next);
        void set_free_list(const EntityIndex* indices, std::uint32_t count);

        struct Image
        {
            EntityIndex next_index = 1;
            EntityIndex living_count = 0;
            std::vector<EntityGeneration> generations;
            std::vector<std::uint8_t> occupied;
            std::vector<EntityIndex> free_list;
        };

        [[nodiscard]] Image capture() const;
        void restore(const Image& image);
        [[nodiscard]] std::uint32_t free_count() const;
        [[nodiscard]] EntityIndex free_at(std::uint32_t index) const;

    private:
        EntityIndex max_entities_ = 0;
        EntityIndex next_index_ = 1;
        EntityIndex living_count_ = 0;
        std::vector<EntityGeneration> generations_;
        std::vector<std::uint8_t> occupied_;
        std::vector<EntityIndex> free_list_;
    };
} // namespace ecs::detail

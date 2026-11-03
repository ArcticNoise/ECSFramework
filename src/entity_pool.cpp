#include "entity_pool.hpp"

namespace ecs::detail
{
    EntityPool::EntityPool(EntityIndex max_entities)
        : max_entities_(max_entities)
    {
        if (max_entities_ < 1)
        {
            return;
        }

        generations_.assign(max_entities_, 0);
        occupied_.assign(max_entities_, 0);
    }

    Entity EntityPool::create()
    {
        if (max_entities_ < 2)
        {
            return kNullEntity;
        }

        EntityIndex index = 0;

        if (!free_list_.empty())
        {
            index = free_list_.back();
            free_list_.pop_back();
        }
        else if (next_index_ < max_entities_)
        {
            index = next_index_;
            ++next_index_;
        }
        else
        {
            return kNullEntity;
        }

        occupied_[index] = 1;
        ++living_count_;
        return Entity{index, generations_[index]};
    }

    Entity EntityPool::reserve()
    {
        if (max_entities_ < 2)
        {
            return kNullEntity;
        }

        EntityIndex index = 0;

        if (!free_list_.empty())
        {
            index = free_list_.back();
            free_list_.pop_back();
        }
        else if (next_index_ < max_entities_)
        {
            index = next_index_;
            ++next_index_;
        }
        else
        {
            return kNullEntity;
        }

        occupied_[index] = 2;
        return Entity{index, generations_[index]};
    }

    EStatus EntityPool::commit(Entity entity)
    {
        if (entity.index == 0 || entity.index >= max_entities_)
        {
            return entity.is_null() ? EStatus::CapacityExceeded : EStatus::InvalidEntity;
        }

        if (occupied_[entity.index] != 2 || generations_[entity.index] != entity.generation)
        {
            return EStatus::InvalidEntity;
        }

        occupied_[entity.index] = 1;
        ++living_count_;
        return EStatus::Ok;
    }

    EStatus EntityPool::destroy(Entity entity)
    {
        if (!alive(entity))
        {
            return EStatus::InvalidEntity;
        }

        occupied_[entity.index] = 0;
        ++generations_[entity.index];
        free_list_.push_back(entity.index);
        --living_count_;
        return EStatus::Ok;
    }

    bool EntityPool::alive(Entity entity) const
    {
        if (entity.index == 0 || entity.index >= max_entities_)
        {
            return false;
        }

        return occupied_[entity.index] == 1 && generations_[entity.index] == entity.generation;
    }

    EntityIndex EntityPool::living_count() const
    {
        return living_count_;
    }

    EntityIndex EntityPool::high_water() const
    {
        return next_index_;
    }

    bool EntityPool::slot_alive(EntityIndex index) const
    {
        if (index == 0 || index >= max_entities_)
        {
            return false;
        }

        return occupied_[index] == 1;
    }

    EntityGeneration EntityPool::generation_at(EntityIndex index) const
    {
        if (index >= generations_.size())
        {
            return 0;
        }

        return generations_[index];
    }
} // namespace ecs::detail

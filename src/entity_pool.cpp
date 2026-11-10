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

    void EntityPool::reset()
    {
        const EntityIndex limit = next_index_ < max_entities_ ? next_index_ : max_entities_;

        for (EntityIndex index = 1; index < limit; ++index)
        {
            if (occupied_[index] == 0)
            {
                continue;
            }

            occupied_[index] = 0;
            ++generations_[index];
            free_list_.push_back(index);
        }

        living_count_ = 0;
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

    EStatus EntityPool::restore_slot(EntityIndex index, EntityGeneration generation, bool alive)
    {
        if (index == 0 || index >= max_entities_)
        {
            return index == 0 ? EStatus::InvalidEntity : EStatus::CapacityExceeded;
        }

        if (occupied_[index] != 0)
        {
            return EStatus::AlreadyExists;
        }

        generations_[index] = generation;

        if (alive)
        {
            occupied_[index] = 1;
            ++living_count_;
        }
        else
        {
            occupied_[index] = 0;
        }

        if (index + 1 > next_index_)
        {
            next_index_ = index + 1;
        }

        return EStatus::Ok;
    }

    void EntityPool::set_next_index(EntityIndex next)
    {
        if (next < 1)
        {
            next = 1;
        }

        if (next > max_entities_)
        {
            next = max_entities_;
        }

        next_index_ = next;
    }

    EntityPool::Image EntityPool::capture() const
    {
        Image image;
        image.next_index = next_index_;
        image.living_count = living_count_;
        image.generations = generations_;
        image.occupied = occupied_;
        image.free_list = free_list_;
        return image;
    }

    void EntityPool::restore(const Image& image)
    {
        next_index_ = image.next_index;
        living_count_ = image.living_count;
        generations_ = image.generations;
        occupied_ = image.occupied;
        free_list_ = image.free_list;
    }

    void EntityPool::set_free_list(const EntityIndex* indices, std::uint32_t count)
    {
        free_list_.clear();

        if (indices == nullptr || count == 0)
        {
            return;
        }

        free_list_.assign(indices, indices + count);
    }

    std::uint32_t EntityPool::free_count() const
    {
        return static_cast<std::uint32_t>(free_list_.size());
    }

    EntityIndex EntityPool::free_at(std::uint32_t index) const
    {
        if (index >= free_list_.size())
        {
            return 0;
        }

        return free_list_[index];
    }
} // namespace ecs::detail

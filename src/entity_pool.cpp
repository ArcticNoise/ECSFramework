#include "entity_pool.hpp"

namespace ecs::detail {

EntityPool::EntityPool(EntityIndex max_entities)
    : max_entities_(max_entities) {
    if (max_entities_ < 1) {
        return;
    }
    generations_.assign(max_entities_, 0);
    occupied_.assign(max_entities_, 0);
}

Entity EntityPool::create() {
    if (max_entities_ < 2) {
        return kNullEntity;
    }

    EntityIndex index = 0;
    if (!free_list_.empty()) {
        index = free_list_.back();
        free_list_.pop_back();
    } else if (next_index_ < max_entities_) {
        index = next_index_;
        ++next_index_;
    } else {
        return kNullEntity;
    }

    occupied_[index] = 1;
    ++living_count_;
    return Entity{index, generations_[index]};
}

Status EntityPool::destroy(Entity entity) {
    if (!alive(entity)) {
        return Status::InvalidEntity;
    }

    occupied_[entity.index] = 0;
    ++generations_[entity.index];
    free_list_.push_back(entity.index);
    --living_count_;
    return Status::Ok;
}

bool EntityPool::alive(Entity entity) const {
    if (entity.index == 0 || entity.index >= max_entities_) {
        return false;
    }
    return occupied_[entity.index] != 0 && generations_[entity.index] == entity.generation;
}

EntityIndex EntityPool::living_count() const {
    return living_count_;
}

} // namespace ecs::detail

#pragma once

#include <ecs/component.hpp>
#include <ecs/config.hpp>
#include <ecs/entity.hpp>
#include <ecs/status.hpp>

#include <memory>
#include <type_traits>

namespace ecs {

class World {
public:
    explicit World(WorldConfig config = {});
    World(const World&) = delete;
    World& operator=(const World&) = delete;
    World(World&&) noexcept;
    World& operator=(World&&) noexcept;
    ~World();

    template <typename T>
    Status register_component() {
        static_assert(std::is_trivially_copyable_v<T>);
        static_assert(std::is_trivially_destructible_v<T>);
        return register_component_impl(component_type_key<T>(),
                                       ComponentTraits<T>::name(),
                                       ComponentTraits<T>::flags());
    }

    Status build();

    template <typename T>
    [[nodiscard]] Result<ComponentTypeId> component_id() const {
        return component_id_impl(component_type_key<T>());
    }

    [[nodiscard]] Entity create();
    Status destroy(Entity entity);
    [[nodiscard]] bool alive(Entity entity) const;
    [[nodiscard]] const WorldConfig& config() const;
    [[nodiscard]] EntityIndex living_count() const;

private:
    template <typename T>
    static const void* component_type_key() {
        static const char key{};
        return &key;
    }

    Status register_component_impl(const void* type_key, const char* name, ComponentFlags flags);
    Result<ComponentTypeId> component_id_impl(const void* type_key) const;

    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace ecs

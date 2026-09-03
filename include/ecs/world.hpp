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
                                       ComponentTraits<T>::flags(),
                                       static_cast<std::uint32_t>(sizeof(T)),
                                       static_cast<std::uint32_t>(alignof(T)));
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

    template <typename T>
    Status add(Entity entity, const T& value = {}) {
        return add_impl(entity,
                        component_type_key<T>(),
                        &value,
                        static_cast<std::uint32_t>(sizeof(T)));
    }

    template <typename T>
    Status set(Entity entity, const T& value) {
        return set_impl(entity,
                        component_type_key<T>(),
                        &value,
                        static_cast<std::uint32_t>(sizeof(T)));
    }

    template <typename T>
    Status remove(Entity entity) {
        return remove_impl(entity, component_type_key<T>());
    }

    template <typename T>
    [[nodiscard]] bool has(Entity entity) const {
        return has_impl(entity, component_type_key<T>());
    }

    template <typename T>
    [[nodiscard]] const T* get(Entity entity) const {
        return static_cast<const T*>(get_impl(entity, component_type_key<T>()));
    }

    template <typename T>
    [[nodiscard]] T* get_mut(Entity entity) {
        return static_cast<T*>(get_mut_impl(entity, component_type_key<T>()));
    }

private:
    template <typename T>
    static const void* component_type_key() {
        static const char key{};
        return &key;
    }

    Status register_component_impl(const void* type_key,
                                   const char* name,
                                   ComponentFlags flags,
                                   std::uint32_t size,
                                   std::uint32_t align);
    Result<ComponentTypeId> component_id_impl(const void* type_key) const;
    Status add_impl(Entity entity, const void* type_key, const void* bytes, std::uint32_t size);
    Status set_impl(Entity entity, const void* type_key, const void* bytes, std::uint32_t size);
    Status remove_impl(Entity entity, const void* type_key);
    bool has_impl(Entity entity, const void* type_key) const;
    const void* get_impl(Entity entity, const void* type_key) const;
    void* get_mut_impl(Entity entity, const void* type_key);

    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace ecs

#pragma once

#include <ecs/entity.hpp>
#include <ecs/status.hpp>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ecs {

class World;

namespace detail {

class CommandBuffer {
public:
    Entity create(World& world);
    void destroy(Entity entity);
    void add(Entity entity, ComponentTypeId type, const void* bytes, std::uint32_t size);
    void remove(Entity entity, ComponentTypeId type);
    void set_singleton(ComponentTypeId type, const void* bytes, std::uint32_t size);
    void remove_singleton(ComponentTypeId type);

    Status playback(World& world);
    [[nodiscard]] std::size_t size() const;
    [[nodiscard]] Status status_at(std::size_t index) const;
    void clear();

private:
    enum class Kind : std::uint8_t {
        Create,
        Destroy,
        Add,
        Remove,
        SetSingleton,
        RemoveSingleton,
    };

    struct Command {
        Kind kind = Kind::Create;
        Entity entity{};
        ComponentTypeId type = 0;
        std::uint32_t size = 0;
        std::uint32_t data_offset = 0;
    };

    std::uint32_t append_bytes(const void* bytes, std::uint32_t size);
    [[nodiscard]] const void* payload(const Command& cmd) const;

    std::vector<Command> commands_;
    std::vector<std::byte> data_;
    std::vector<Status> statuses_;
};

} // namespace detail
} // namespace ecs

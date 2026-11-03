#pragma once

#include <ecs/entity.hpp>
#include <ecs/status.hpp>
#include <ecs/world.hpp>

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace ecs {

class World;

namespace detail {

inline constexpr EntityIndex kPendingFlag = 0x80000000u;

[[nodiscard]] constexpr bool is_pending(Entity entity) {
    return (entity.index & kPendingFlag) != 0;
}

class CommandBuffer {
public:
    Entity create(World& world);
    void destroy(Entity entity);
    void add(Entity entity, ComponentTypeId type, const void* bytes, std::uint32_t size);
    void remove(Entity entity, ComponentTypeId type);
    void set_singleton(ComponentTypeId type, const void* bytes, std::uint32_t size);
    void remove_singleton(ComponentTypeId type);
    void set_pending_origin(SystemId origin);

    template <typename Sink>
    Status playback(Sink& sink) {
        realized_.clear();
        statuses_.assign(commands_.size(), Status::Internal);
        Status first = Status::Ok;
        for (std::size_t i = 0; i < commands_.size(); ++i) {
            const Command& cmd = commands_[i];
            Status s = Status::Internal;
            switch (cmd.kind) {
            case Kind::Create: {
                const Entity real = sink.create();
                if (real.is_null()) {
                    s = Status::CapacityExceeded;
                } else {
                    realized_.push_back({cmd.entity, real});
                    sink.note_pending(cmd.entity, real);
                    s = Status::Ok;
                }
                break;
            }
            case Kind::Destroy:
                s = sink.destroy(remap(cmd.entity));
                break;
            case Kind::Add:
                s = sink.add(remap(cmd.entity), cmd.type, payload(cmd), cmd.size);
                break;
            case Kind::Remove:
                s = sink.remove(remap(cmd.entity), cmd.type);
                break;
            case Kind::SetSingleton:
                s = sink.set_singleton(cmd.type, payload(cmd), cmd.size);
                break;
            case Kind::RemoveSingleton:
                s = sink.remove_singleton(cmd.type);
                break;
            }
            statuses_[i] = s;
            if (s != Status::Ok && first == Status::Ok) {
                first = s;
            }
        }
        return first;
    }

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
    [[nodiscard]] Entity remap(Entity entity) const;

    std::vector<Command> commands_;
    std::vector<std::byte> data_;
    std::vector<Status> statuses_;
    std::vector<std::pair<Entity, Entity>> realized_;
    SystemId origin_ = 0;
    EntityIndex next_pending_ = 1;
    EntityIndex pending_creates_ = 0;
};

} // namespace detail

class World::Commands : public detail::CommandBuffer {};

} // namespace ecs

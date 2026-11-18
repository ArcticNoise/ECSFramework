---
name: ecs-framework
description: >
  Use the ECSFramework C++20 ECS library: find_package(ECSFramework),
  ECS_COMPONENT / ECS_SYSTEM / ECS_MESSAGE, ecs_register_all, Early/Update/Late phases,
  and OneFrame observers. Use when the user runs /ecs-framework.
---

# ECSFramework

Standalone deterministic ECS, used as a CMake package. Contracts live in `docs/design.md`; types live in `include/ecs/`. Do not copy scheduler internals (waves, Kahn, conflict edges) into calling code or this skill — read the spec.

## When to apply

Linking and calling ECSFramework: package, components, systems, phases, codegen registration, observers, determinism. Not for implementing or patching this library (that is `AGENTS.md` / `PLAN.md`).

## CMake

```cmake
find_package(ECSFramework CONFIG REQUIRED)
target_link_libraries(app PRIVATE ECSFramework::ECSFramework)
```

- Alias `ECSFramework::ECSFramework`. Default artifact is **static**; `ECS_BUILD_SHARED` is opt-in.
- Include **only** `include/ecs/**` (`#include <ecs/ecs.hpp>`). Do not add this repo's `src/` (or any `ecs/detail`) to an include path. Public headers do not name `ecs::detail`. The installed package does not ship `src/`, tests, or Google Test.
- `add_subdirectory` / FetchContent is allowed; the include rule does not change.
- Do not mix Debug and Release artifacts.
- The package also exports `ecs_generate_registration` (`EcsRegister.cmake`) and, when that target was built, `ECSFramework::ecs_codegen`.

## Public names

Public enumerations start with `E`. Each public class, struct, enum, tag, and distinct type alias has its own header, and the file name matches the type (`World.hpp`, `Entity.hpp`, `EPhase.hpp`, and the rest of `include/ecs/`). `World::CommandSink` is `CommandSink.hpp`.

`#include <ecs/ecs.hpp>` includes every public header. `ECS_COMPONENT` / `ECS_SYSTEM` / `ECS_SYSTEM_NAME` / `ECS_ARRAY` live in `macros.hpp`, which the umbrella includes.

A header includes another header only when it needs a complete type; otherwise it forward-declares. Library sources use Allman braces (`BreakBeforeBraces: Allman`). Every nesting level inside a namespace is indented one level (`NamespaceIndentation: All`; `IndentWidth` 4, `UseTab: Never`):

```cpp
namespace ecs
{
    class World
    {
    };
}
```

A further nested namespace block is indented another level. `namespace ecs::detail` is one namespace definition, so its body is indented once. Short functions, lambdas, blocks, `if`s, and loops put the brace on the next line. An anonymous namespace in a `.cpp` file is at file scope, never inside a named namespace. No blank line immediately after `{` or immediately before `}`, and never two blank lines in a row (`KeepEmptyLinesAtTheStartOfBlocks: false`, `MaxEmptyLinesToKeep: 1`). Put one blank line before and after each `if` / `else` chain, `for`, `while`, `do`, and `switch`, unless the block directly follows `{` or is directly followed by `}`. `else` stays with its `if`. `tools/check_style.py` enforces those three rules; clang-format does not express the control-block spacing. Do not run clang-format on Markdown. One public type per header. Private helpers under `src/` may stay grouped. Query access is `T` (write), `const T` (read), and `Exclude<T>`. `Or<A, B, ...>` is a read-only presence filter, not a value passed to `each`.

## Components

v1: trivially copyable **and** trivially destructible (`static_assert` on the macros and on `register_component<T>`).

```cpp
struct Position { float x, y, z; };
ECS_COMPONENT(Position);
ECS_COMPONENT_ONEFRAME(DamageEvent);
ECS_COMPONENT_SINGLETON(Clock);
ECS_COMPONENT_ONEFRAME_SINGLETON(FrameEvent);
ECS_COMPONENT_EX(Tag, ecs::EComponentFlags::None);
ECS_MESSAGE(Hit);
```

- Regular: stored on entities (archetype SoA). Singleton: at most one per `World`; use `set_singleton` / `singleton` / `singleton_mut`, never `add<T>(entity)` (`IsSingleton`). OneFrame may combine with Singleton.
- Message: not a component. `register_message<T>()` / `emit<T>()` / `each_message<T>()` store typed payloads beside the archetype store, so a burst does not move entities. List the type in `Writes` to emit and in `Reads` or `Writes` to iterate.
- An empty component (`struct Tag {};`) is a tag. It stays in the archetype signature and stores no per-row bytes, so chunk capacity ignores it. `get`, `get_mut`, `singleton`, `singleton_mut`, and a query term `T` or `const T` all yield one shared empty value of that type. The pointer is null when the tag is absent. `add` and `set` copy nothing. `Exclude`, `Or`, `Optional`, `Changed`, `Added`, observers, save/load, prefabs, OneFrame, and multi-component packs follow the same presence rule as a sized component.
- Type identity is the registration **name string**, not `typeid`. Dense ids are assigned at `World::build()` by lexicographic name.
- Register with codegen or `world.register_component<T>()`. Duplicate names → `DuplicateRegistration`.
- Do not put domain types into the ECSFramework repo; test fixtures only.

## Systems

Default-constructible type with `void update(ecs::SystemContext&)`. Missing `update` fails to compile. EPhase defaults to `Update`.

```cpp
struct MovementSystem {
    ECS_SYSTEM(MovementSystem, ecs::EPhase::Update);
    using Reads     = ecs::Reads<Velocity>;
    using Writes    = ecs::Writes<Position>;
    using Excludes  = ecs::Excludes<Disabled>;
    using DependsOn = ecs::DependsOn<PriorSystem>;
    void update(ecs::SystemContext& ctx) {
        ctx.each([&](ecs::Entity, Position& p, const Velocity& v) {
            p.x += v.x * ctx.dt();
        });
    }
};
```

`ECS_SYSTEM_NAME(Type)` if the default phase is enough. `DependsOn` is a nested using — not a macro argument.

Phases are a hard happens-before, only three:

| EPhase | Systems |
|-------|---------|
| `Early` | input, spawning, structural setup |
| `Update` | main simulation logic |
| `Late` | presentation and output, rendering-like consumers, cleanup |

The framework resolves `DependsOn`. Cycle → `EStatus::CycleDetected`; `world.last_error()` is the path (`"A -> B -> C -> A"`, canonical form in the spec). Do not invent extra phases.

During `update()`, `ctx.create` / `destroy` / `add` / `remove` are deferred. `add<A, B, C>(entity, a, b, c)` and `remove<A, B>(entity)` (on `World` and on `SystemContext`) move the entity once and, inside `update` or `query().each`, record one command. A single `add<T>` / `remove<T>` keeps the cached one-type edge. Types already present on add, or absent on remove, are skipped. The call returns the first non-`Ok` status in the order written. A type missing from `Writes` rejects the whole call with `AccessConflict` and writes nothing. A singleton in the pack returns `IsSingleton` and is not stored on the entity. A direct call fires `OnAdded` / `OnRemoved` in the order written, after the whole set is applied. A call that is recorded and played back (inside `update`, inside `query().each`, or inside an observer) orders those events by component id, then entity, the same as N single commands. Relation edits use `add_relation` / `remove_relation` and the same `Reads` / `Writes` lists. A registered relation in those lists is scheduled with component access: a write conflicts with a read or write of that relation, lower `SystemId` runs first, and the later system sees the earlier wave's pairs. Disjoint relations share a wave and may run on the pool. A registered message in those lists is an emit or a read: two emitters of the same type may share a wave, and their payloads merge in `SystemId` order after the wave. An emitter conflicts with a reader. Reads see the world after previous waves, not sibling writes in the same wave. `ctx.each` and `ctx.world().query` both apply the system's `Excludes`, and only on that `World`.

`const T` is allowed when `T` is in `Reads` or `Writes`. A mutable `T`, `get_mut`, `singleton_mut`, or `add` / `set` / `remove` requires `Writes`. `add_relation` / `remove_relation` / `set_relation` require the relation in `Writes`. `has_relation`, `relation_target`, `get_relation`, `each_relation*`, `each_descendants`, and `each_ancestors` require `Reads` or `Writes`. `emit` requires the message in `Writes`. `each_message` and `message_count` require `Reads` or `Writes`. Anything else does not perform that access. After the violating wave, `update()` returns `EStatus::AccessConflict`. `last_status()` is the same status. `last_error()` is `"<SystemName> write <Name>"` or `"<SystemName> read <Name>"`. The check is runtime because `update` takes `SystemContext&`. That wave's systems have already run: legal in-place writes and their command buffers are applied, and that wave's observers have run. Later waves, OneFrame strip, and the frame increment are skipped. A read of another world's relations is still allowed. A write of another world's relations is `cross-world`.

Outside `update()`, structural changes inside `query().each()` or `query().each_chunk()` (including a nested `each`) are deferred until the outermost iteration returns. `count()`, `has`, and `get` during that iteration see the pre-iteration world. Playback runs every recorded command. The first command that fails sets `last_status()` to that status and `last_error()` to its enumerator name (`"InvalidEntity"`). `destroy` then `add` on the same entity both return `Ok` inside `each`; after the flush the entity is dead, the add did not stick, and `last_status()` is `InvalidEntity`.

A singleton used as a query term matches nothing. Outside a system, `last_status()` is `IsSingleton` and `last_error()` is `"IsSingleton"`. While any system is running on the thread, that failure is stored on the innermost system's slot, even if the query is against another `World`. `update()` returns `IsSingleton`, `last_status()` is `IsSingleton`, and `last_error()` is `"<SystemName> IsSingleton"`. A successful query in that situation does not write any world's shared `last_status()` / `last_error()`. Use `singleton` / `set_singleton` instead. Command buffers, modified marks, excludes, and these access checks are per `World` on the calling thread. A rejected cross-world mutation does not write into A's buffer, and it does not write B's shared status fields either.

A running system may not `each` or mutate another `World`. That does not depend on `thread_count`: the update thread and a pool worker both refuse. `each`, `get_mut`, `singleton_mut`, `create` / `destroy`, `add` / `set` / `remove`, singleton set/remove, `observer`, and `update` do not write the other world. `each` does not run. `get_mut`, `singleton_mut`, and `create` yield null. The status APIs return `EStatus::AccessConflict` on the running system's slot. `last_error()` is `"<SystemName> cross-world"`. Later waves, OneFrame stripping, and `frame++` are skipped. Read-only `count`, `get`, `has`, and `singleton` may still read. A singleton query still reports `IsSingleton` on that slot.

## Codegen

Header macros plus **one** generated translation unit. Not static constructors in headers.

```cmake
ecs_generate_registration(
    TARGET app
    HEADERS
        ${CMAKE_CURRENT_SOURCE_DIR}/ecs/components.hpp
        ${CMAKE_CURRENT_SOURCE_DIR}/ecs/systems.hpp
)
```

The generated file defines `void ecs_register_all(ecs::World&)`. Components first, then relations, then messages, then arrays, then systems; each group sorted by type name. A header with no `ECS_ARRAY` emits no `register_array` lines. Call it once, then `build()` / `update(dt)`.

CLI: `ecs_codegen --input a.hpp --input b.hpp --output register_all.cpp`. Duplicate input **basenames** fail. Same inputs → byte-identical LF output.

Declare `ecs_register_all` in the calling translation unit (the generated file has the definition). Tests inside this repo may keep explicit `world.register_*`.

## Observers, OneFrame, and messages

```cpp
world.observer<ecs::OnAdded<Health>>([](ecs::Entity e, const Health& h) { /* */ });
world.observer<ecs::OnModified<Health>>(...);
world.observer<ecs::OnRemoved<Health>>(...);
```

- `OnAdded` / `OnRemoved`: after structural playback, before the next wave. Destroy still has the entity alive for `OnRemoved`; generation bumps after those callbacks.
- `OnModified`: after the producing wave. Add is `OnAdded` only. Mutable `T&` from `each` / `get_mut` / `set` marks modified; merely matching a write query does not.
- Lambda observers run in `observer()` call order (part of the API sequence). Must not register systems. Structural commands they enqueue are deferred.
- `observe<OnAdded<T>>(entity, fn)` (also `OnModified<T>` / `OnRemoved<T>`) watches one entity and returns `Result<EntityObserverId>`. `unobserve` drops it. `ctx.observe` / `ctx.unobserve` forward. Details are below with `remove_observer`.
- **OneFrame**: visible after the adding wave in this `update()`, including Late. Stripped after all Late systems and observers, before `frame++`, by moving whole archetype row ranges (not one entity at a time). `OnRemoved` fires in component-id order, then entity order. Adding OneFrame during cleanup is illegal (`Internal` on that call). A failed strip is `update()`'s status. `Changed` / `Added` marks on columns that survive the strip move with those columns.
- **Messages**: `emit` during a system goes to that system's pending lane and becomes readable after the wave, in `SystemId` order. A system does not see its own pending emits. An emit from an `each_message` callback is not visited by that call. Messages clear after the OneFrame strip on a successful `update()`, before `frame++`. `emit` during that cleanup is `Internal`. Use messages for bursts that should not move archetypes; use OneFrame when the event belongs on an entity.

```cpp
ecs::Result<ecs::ObserverId> id =
    world.observer<ecs::OnAdded<Health>>([](ecs::Entity, const Health&) {});
world.remove_observer(id.value());
world.set_system_enabled<MovementSystem>(false);
world.query<Position, ecs::Optional<const Velocity>>().each(
    [](ecs::Entity, Position& p, const Velocity* v) {
        if (v != nullptr) {
            p.x += v->x;
        }
    });
world.query<ecs::Changed<const Position>>().each([](const Position& p) { /* */ });
world.query<Position, const Velocity>().each_chunk(
    [](std::uint32_t count, ecs::ColumnSpan<Position> positions, ecs::ColumnSpan<const Velocity> velocities) {
        for (std::uint32_t i = 0; i < count; ++i) {
            positions[i].x += velocities[i].x;
        }
    });
```

`Or<A, B, ...>` matches an archetype that contains at least one of the listed components. It is not passed to `each` or `each_chunk`. It ANDs with `Exclude`, `Optional`, `Changed`, and `Added`. `Changed` / `Added` still require their own column and row mark; `Or` does not read or write those bits. Each member is a read: the system lists it in `Reads` or `Writes`. It is not a write and does not mark `Changed`. An undeclared member is `AccessConflict` (`"<System> read <Name>"`). A singleton member is `IsSingleton`. Wrappers do not nest inside `Or`.

`RelationTo<R>` matches sources of relation R that point at one entity. Pass that entity to `query`:

```cpp
world.query<ecs::RelationTo<ChildOf>>(parent).each([](ecs::Entity child) {});
world.query<Position, ecs::RelationTo<const Weight>>(parent).each(
    [](ecs::Entity, Position& position, const Weight& weight) { position.x += weight.value; });
world.query<ecs::RelationAny<ChildOf>>().each([](ecs::Entity child) {});
```

At most one `RelationTo`. `RelationAny<R>` visits each source of R once and passes no payload. `const` on `RelationAny` does not change it. A non-empty `RelationTo<const R>` passes `const R&`. A non-empty `RelationTo<R>` passes `R&` to the stored payload; after the callback every visited pair is marked `Changed` (when tracked) and fires `OnRelationModified`, changed bytes or not, like a mutable component term. An empty relation is presence only and is always a read. Order is `each_relation_to` (sources in `Entity` order), not archetype order. A null, dead, or stale target matches nothing. Component terms, `Exclude`, `Or`, `Optional`, `Changed`, and `Added` AND with the relation term; a mutable component marks only visited rows. List the relation in `Reads`, or in `Writes` when the payload is mutable. An undeclared term does not iterate. A writer of R conflicts with a query of R the same way a component writer conflicts with a reader. There is no `each_chunk` or `parallel_each` on a relation query. `count` on another world may read; `each` on another world is `AccessConflict` (`"<System> cross-world"`). `ctx.each` cannot name a target; use `ctx.world().query<RelationTo<R>>(target)`. The relation is not part of the query cache key. Cost over a hand `each_relation_to` walk: a per-call cache lookup, plus a location lookup per source when the pack names a component.

`clone(entity)` copies that live entity's components, tags, enabled bit, and outgoing relations, including relation payloads, into one new row of the same archetype. A self-target is retargeted to the clone. Incoming pairs, singletons, and prefab links are not copied. `OnAdded` fires as for an add. Inside `update` the call is one recorded command and returns a pending id. Every copied component and outgoing relation must be in `Writes`. Playback checks that set again and fails the command with `AccessConflict` when an earlier command added something this system did not write.

`create_n(count, out)` and `create_n(count, out, values...)` insert `count` entities into one archetype and write the ids to the caller array. `count == 0` is `Ok`. A pack requires `build()` and `Writes` for each type. The call is all or nothing. Inside `update` it is one command.

`reset()` drops rows, pairs, prefabs, singleton values, and queued messages. It keeps component, system, observer, relation, and message registrations, enabled flags, and the baked schedule. Live entity and prefab ids are retired by bumping their generation, so a pre-reset handle stays dead after later creates. The world stays usable without `register` or `build`. `state_hash()` matches a freshly built world. `frame()` returns to 0. During `update`, `query().each`, a component observer drain (direct or recorded), a relation observer drain (direct or recorded), or OneFrame strip it returns `AccessConflict` and drops nothing.

`set_enabled(entity, bool)` / `is_enabled(entity)` disable one entity without an archetype move. A new row, including prefab `instantiate`, is enabled. `get` / `has` / `get_mut` still see a disabled row. `set_enabled` does not mark `Changed` or `Added` and does not clear marks. Inside `update`, `each`, `each_chunk`, or `parallel_each` it is recorded and plays with the command buffer; `is_enabled` in that system still sees the previous bit. Outside those scopes it is immediate. A call on another world from a running system is `AccessConflict`. `clone` copies the bit. `reset` clears it.

`IncludeDisabled` keeps disabled rows. `OnlyDisabled` keeps only those rows. Neither is passed to `each`. If both are present, `OnlyDisabled` wins. The default skips disabled rows, and `Changed` / `Added` AND with that filter. `RelationTo<R>` / `RelationAny<R>` queries filter the same way. `each_relation*`, `each_descendants`, and `each_ancestors` do not read the bit, like `get` and `has`. A mutable query marks `Changed` only on rows it visits. While no row is disabled, a query without `OnlyDisabled` reads no bits. A chunk with no disabled row stays one run. Moves between archetypes, the OneFrame strip, `clone`, and `load` keep the bit; `reset` clears it.

`each_chunk` is the same query as `each`, one call per contiguous matching run (one non-empty chunk when the query has no `Changed` or `Added` term and that chunk has no disabled row). Disabled rows split the chunk into contiguous runs. The bitset is not exposed. The first argument is the row count. Each later argument is a `ColumnSpan` for a non-exclude term. `data()`, `size()`, and `stride()` are the column pointer, the row count, and the stored element size. An empty component has `stride()` 0 and `data()` equal to `get` for that tag. A mutable span marks `Changed` for every row in the run; a `ColumnSpan<const T>` does not. Access checks match `each`. A callable that does not accept `(count, spans...)` but accepts `(std::uint32_t count, const ecs::Entity* entities, spans...)` also gets the run's entities: `entities[i]` is the entity of row `i` of the run, including runs split by disabled rows and `Changed` / `Added` runs. The plain shape wins when both fit, so `(count, auto&&... spans)` still receives only spans. A query with no terms takes `(count)` or `(count, entities)`. `parallel_each_chunk` accepts the same shapes. The entity array and each span's `data()` stay at the same address, with the same rows, until the next structural change on that `World`: `create`, `create_n`, `destroy`, `add` of a missing component, `remove`, `clone`, prefab `instantiate`, `reset`, `load`, command playback, and the OneFrame strip at the end of `update`. A destroy or move can free a chunk or swap another row into a slot. `get_mut`, `set` on a present component, `set_enabled`, and creating a new archetype do not move rows; a component write changes the bytes, not the address. When `each_chunk` is the outermost iteration outside `update`, it plays the commands recorded inside it as it returns, then runs queued observers and plays their commands; any structural edit there counts, so record nothing structural if the pointers must outlive the call. Inside `update`, recorded commands play after the wave. Other threads may read through the pointers after the call while no thread changes that `World`.

`parallel_each` and `parallel_each_chunk` visit those same rows on the world's existing worker pool (no second pool). Chunks are ordered by archetype id, then chunk index, and part `i` of `P` gets `[i * N / P, (i + 1) * N / P)`. The call returns after every part finishes. It runs as one part on the caller when the pool has one thread, the query has fewer than two chunks, the pool is already running (a wave or an outer `parallel_each`), a mutable term is an empty component, or pending entity ids would not fit in disjoint ranges. One part follows the same rules as several. The callback may write only the current entity's components, and the system must already declare those writes. Structural changes and `emit` are recorded on the part and merged in part order, so playback and message order match serial `each`. Inside a system, `message_count` still does not see that system's pending emits. Outside a system, `emit`, `remove_observer`, and `set_system_enabled` from the callback apply when the call returns, at every `thread_count`, and the first error in chunk order becomes `last_status()` with `last_error()` `"parallel_each <detail>"`. The callback cannot call another `World` (`AccessConflict`), even outside a system. Pending `Entity` values inside the callback are not the serial bit patterns. A declared entity-offset field in a deferred `add`, `set`, `create_n`, `set_singleton`, or `add_relation` value or a `PrefabOverride` value is renumbered with the part and resolved at playback through the same dense index as a command target; an unmapped pending id becomes null. Bytes of a type with no declared offsets are not rewritten. Real ids after playback match serial `each`. The world keeps each realized pending id until that entity is destroyed, including across frames, and resolves or drops it in expected constant time; a world that never issues one allocates nothing for the table, and the table shrinks as those entities are destroyed. A part does not see the other parts' pending creates, so near `max_entities` a create can return a pending id where serial `each` returns null; that create then fails at playback with `CapacityExceeded`, in chunk order, so the world matches serial `each` unless the callback branches on the returned id. `Changed` for a mutable term is filled for every matched archetype before any part starts; after the call, bits and per-chunk set-bit counts match serial `each`. `ctx.parallel_each` uses the same callable rules as `ctx.each`. Chunk spans go through `ctx.world().query<...>().parallel_each_chunk`. `state_hash()` does not depend on `thread_count`.

`observe<OnAdded<T>>(entity, fn)`, and the same for `OnModified<T>` and `OnRemoved<T>`, returns `Result<EntityObserverId>` (`kNullEntityObserver` is index 0). Relation and array events are not accepted. The callback is `void(Entity, const T&)` and runs only for that entity, after the type-wide observers of that event, in activation order, even when the type-wide observer was registered later. `unobserve` is `NotFound` for a null, unknown, stale, or already-unobserved id. Inside `update`, `each`, `parallel_each`, and callbacks both calls are commands: `observe` returns the real id at once and the watch activates at playback, seeing every event of that playback whatever the command order; `unobserve` skips the watch at once (including the running callback) and frees it at playback. A recorded `OnModified` watch starts with the next drain, with or without a type-wide `OnModified`. Ids taken by systems or parts running in parallel can differ by `thread_count`; callback order cannot. `ctx.observe` and `ctx.unobserve` forward to the world. A null, dead, or unregistered target is `InvalidEntity` or `InvalidComponent`. A singleton is `IsSingleton`. A running system calling another world gets `AccessConflict`. Destroy drops that entity's watches after its `OnRemoved` callbacks, so a reused slot does not see the old handle. `set_enabled` does not fire. `clone` and prefab `instantiate` do not copy watches. `reset` drops them and keeps type-wide observers. They are not saved, and `load` leaves them alone (it never replaces a live entity). Each (kind, component) with a watch registers one internal type-wide observer, so a watch costs what one type-wide observer costs: `OnModified` recording turns on for that type and every entity's events of that kind count toward the 1'000'000 drain ceiling; callbacks still run only for the watched entity. A world that never calls `observe` allocates nothing, and `Impl` does not grow (names and watches share one lazy block).

`observer` returns `Result<ObserverId>` (`kNullObserver` is index 0). `remove_observer` is `NotFound` for a null, unknown, or stale id. During a drain, removal is immediate and the snapshot of `(index, generation)` skips an id removed before its turn. Inside `update`, removal and `set_system_enabled` apply after the wave joins, in `SystemId` order, before playback. A disabled system does not run and does not rebuild the schedule. `Changed` is set by mutable access of an existing component, not by the add. `Added` is set by the structural add. Both are one bit per row. The bytes are owned by that `World`'s archetype store, one page per chunk, not inside `chunk_bytes` and not in a process-global table. A type is tracked from `build()` when the program instantiates `Changed<T>` or `Added<T>`. A resolved query after `build()` tracks a missed type immediately when no system is running on the calling thread. Inside `update`, a query on that same world is queued and applied after the wave joins, so marks for that type start on the next wave. A query from a system running on a different world does not turn tracking on and does not resize the queried world's vectors. The call keeps no pointer to that world. `count()` is the number of rows already marked, which is 0 when the type has never been tracked there. Tracking on the queried world still starts at its next `build()` after the term exists, at a query resolved while no system is running, or from one of its own systems. The interest list of type keys is process-wide, written at instantiation and only read by `build()`. Writes and adds before tracking starts are not reconstructed. An untracked type skips bit fills and move-time bit copies. The flag is checked once per structural call or once per archetype fill, not per row. A query that does not use `Changed` or `Added` does not test marks inside the row loop. A chunk with no marked row for a `Changed` or `Added` term in the query is skipped, so its rows are not read. A swap-remove of a tracked column moves the surviving row's bit into the hole and clears the vacated index. An archetype move and a OneFrame range strip copy a tracked bit with the column. Both clear once after a successful `update`, on the caller after the wave joins, not per system. Threads that own different `World`s do not share those pages. Inside one `World`, a system wave still has a single writer per component. `parallel_each` may write one component from several parts; each part owns whole chunks, and each chunk has its own set-bit counts. There is no atomic on the mark bytes. `each` may omit `Entity`. `ctx.each` maps `T*` to `Optional<T>`.

## Dynamic arrays

A component cannot own memory. `ECS_ARRAY(Item)` plus `register_array<Item>()` gives each entity a `World`-owned run of a trivially copyable, non-empty `Item`. The bytes are not in the chunk. A type is a component or an array, not both (`DuplicateRegistration`).

```cpp
ECS_ARRAY(Item);
world.register_array<Item>();
world.array_resize<Item>(entity, 4);                 // zero-filled; 0 frees
std::span<Item> items = world.array_mut<Item>(entity);
std::span<const Item> read = world.array<Item>(entity);
world.observer<ecs::OnArrayAdded<Item>>([](ecs::Entity) {});
world.observer<ecs::OnArrayModified<Item>>([](ecs::Entity) {});
world.observer<ecs::OnArrayRemoved<Item>>([](ecs::Entity) {});
```

`Reads<Item>` / `Writes<Item>` are the access lists. Two writers conflict. `array_resize` is structural and is deferred inside `update` and `query().each`; the callback still sees the old count. `array_mut` of an existing span applies immediately and fires `OnArrayModified`. `0→n` fires `OnArrayAdded` only. `n→0` fires `OnArrayRemoved` while the bytes are still readable, then the buffer is freed; inside that observer, resizing or `array_mut` of the same array on the same entity is `AccessConflict`. There is no `Added<T>` / `Changed<T>` filter for arrays; use the observers. `parallel_each` may read. Every write from `parallel_each`, including the one-part path, returns `AccessConflict` and changes nothing (`last_error()` is `"<SystemName> parallel_each"`). `destroy` frees the arrays. An archetype move keeps them. `clone` copies them and requires `Writes`. `instantiate` gives empty arrays. `reset` drops the bytes and keeps the registration. `state_hash()` includes only non-empty live arrays. Each world owns its array store; a world that never calls `register_array` allocates nothing for them.

## Entity names

```cpp
world.set_name(entity, "hero");          // 1..64 bytes, unique in this world
std::string_view text = world.name(entity);
ecs::Entity found = world.find_by_name("hero");
world.clear_name(entity);
```

`kMaxEntityName` is 64. The `World` owns the bytes. `name()` is a view of that storage and stays valid until that entity's name changes, that entity is destroyed, or the world is reset, loaded, move-assigned, or destroyed. Naming a different entity does not invalidate it. A duplicate returns `AlreadyExists` and changes nothing. Empty is `InvalidComponent`. Longer than 64 is `CapacityExceeded`. `find_by_name` is not a scan of every entity. `name()` of a null, stale, dead, or unnamed entity is empty, and `find_by_name` of a missing string is `kNullEntity`. `destroy` drops the name before `OnRemoved`. A recycled slot does not answer a stale handle. Inside `update`, `each`, and `parallel_each`, `set_name` and `clear_name` are commands. Lookups during the callback see only committed names. Two claims of one name in a pass: the first recorded wins, the other gets `AlreadyExists`. Part buffers merge in chunk order, so 1 thread and N threads agree. `ctx.set_name` forwards the same calls. Names are not a `Reads` / `Writes` term. `clone` and `instantiate` do not copy a name. Enable bits and arrays are independent. `state_hash()` includes live names. `reset` frees the table. A world that never stores a name allocates nothing for it.

## Relations, save/load, prefabs

```cpp
ECS_RELATION(Likes);
ECS_RELATION_CHILD(ChildOf);
world.register_relation<ChildOf>();
world.add_relation<ChildOf>(child, parent);
world.add_relation<Weight>(source, target, Weight{2});
world.set_relation<Weight>(source, target, Weight{3});
const Weight* payload = world.get_relation<Weight>(source, target);
world.each_relation_to<ChildOf>(parent, [](ecs::Entity child) {});
world.each_descendants<ChildOf>(parent, [](ecs::Entity child) {});
world.each_ancestors<ChildOf>(child, [](ecs::Entity parent) {});
```

`ECS_RELATION` uses `ERelationCleanup::RemoveLink`. `ECS_RELATION_CHILD` is exclusive and `DestroySource`: destroying the target destroys each source on a heap worklist, and a cycle does not loop. The relation type is the payload. An empty type stores no per-pair bytes. `add_relation<R>(source, target, payload)` copies a trivially copyable value; the two-argument call zero-initializes it. `get_relation` returns null when the pair is missing, or the shared empty value for an empty type that exists. `set_relation` writes in place and requires `Writes`. A sized write marks `Changed` when that type is tracked and fires `OnRelationModified`. Inside a system that event fires after the wave, in `SystemId` order, not on the system thread. `each_descendants` / `each_ancestors` walk `each_relation_to` / `each_relation_from` breadth-first in `Entity` order, snapshot before callbacks, and skip cycles and destroyed entities. These walks see disabled entities; `query<RelationTo<R>>` / `query<RelationAny<R>>` skip a disabled source. `has` / `add` / `remove` find the source bucket slot in expected O(1) (open-addressed target index to slot, sized to that entity's degree, rebuilt in place when only tombstones remain). Erase is swap-remove, O(1) once the slot is known. Adding N targets on one source is O(N). A fan-out, a hub, or a chain of N is O(N log N) and does not recurse on the C stack. Nested relation callbacks are a FIFO queue drained breadth-first. The outermost call returns after the drain. A callback still runs if an earlier callback destroyed one of its endpoints; check `alive` before using it. The 1'000'000 ceiling counts those callbacks. Overflow returns `Internal` from the outermost caller, and destroy still removes the entity. A large fan-out with no observer storm returns `Ok`. Bucket lookup is O(1) through a sparse page. An empty page is released, and each direction keeps one empty page and one empty bucket to reuse, so a lone link can toggle without allocating. The cached bucket keeps the capacity it warmed up to, up to 64 link slots and a slot table of 64. A larger bucket is parked at that cap, so unlinking a hub does not leave the hub table behind and a later small link does not allocate to grow the cache. The page index is kept. After every link is removed, retained memory is that cache plus the page index. One add and remove at an index already used stays O(1). Re-adding a pair whose source or target is in that destroy set returns `InvalidEntity`. A self-link shows up in both `each_relation_from` and `each_relation_to`. `each_relation_added<R>` / `each_relation_changed<R>` are the change filters. The call turns the flag on immediately, including from a system and on another world. The flag is a relaxed atomic byte, so two readers in one wave do not race, and the call does not keep a pointer to the other world's store. `query<Added<R>>` stays an archetype query and does not walk pairs. `query<RelationTo<R>>(target)` walks sources of R that point at `target`. `query<RelationAny<R>>()` walks each source of R once. Inside `update`, `add_relation` / `remove_relation` are deferred like `add`. `set_relation` writes immediately. Declare the relation in `Reads` or `Writes`. An undeclared read or write on that world is `AccessConflict` and does not change the graph. A system must not mutate another world's relations.

```cpp
loaded.set_entity_offsets<Owner>(&Owner::target); // remap Owner::target on Append
auto blob = world.save();
loaded.load(blob.value());                         // ELoadMode::RestoreIds
loaded.load(blob.value(), ecs::ELoadMode::Append); // new ids, relations and declared fields remapped
```

Version 1 is the original save layout. Version 2 adds payload bytes after each relation pair and is used only when a saved pair has a payload. Version 3 adds one enabled byte per saved entity and is used only when a saved entity is disabled; relation pairs in that blob use the version-2 payload field. Version 4 is the version-3 layout (one enabled byte per entity) plus a dynamic-array trailer after the prefab graphs, and is used only when a saved entity or prefab template has array bytes and no saved entity has a name. Version 5 is that layout, including an array trailer whose count may be 0, plus a name trailer, and is used only when a saved entity has a name. `load` accepts all five. Versions 1 through 4 still load and leave names absent. A name that already belongs to a live entity is `AlreadyExists` before any mutation, in `RestoreIds` and in `Append`, and the world is unchanged. A failed `load` leaves names as they were. A version-1 or version-2 blob loads every entity enabled. A version 1, 2, or 3 blob leaves arrays absent. A version-1 pair zero-initializes a registered payload. Pass `ComponentSerializer` to `set_serializer<T>` when the bytes are not the raw stored size (0 for an empty component, `sizeof(T)` otherwise). `set_entity_offsets<T>` names `Entity` fields of a component, a relation payload, or a dynamic-array element (member pointers, or byte offsets via the pointer-and-count overload; at most 16 per type, more is `CapacityExceeded`). `Append` remaps those fields after decode, including prefab template values and array elements in the blob: null stays null, and a handle missing from the blob or whose generation does not match the saved entity becomes null. `RestoreIds` leaves the fields unchanged. The declaration is not stored in the blob. `clone` copies the bytes and does not remap them. Playback remaps declared `Entity` fields that held a pending id when recorded in a deferred `add`, `set`, `create_n`, `set_singleton`, or `add_relation` value or a `PrefabOverride` value; an unmapped pending id becomes null, and a type with no offsets is not scanned. `get_mut`, a mutable `each` term, `array_mut`, and `set` of a component the entity already has write immediately, so a pending id written there stays a pending bit pattern. An undeclared type is not scanned. `write` for an empty component receives the same address as `get` or `singleton`. A one-byte field is the older empty-class encoding and loads as the tag with that byte ignored. Corrupt input returns `EStatus::CorruptData` or `InvalidComponent`. Counts are bounded by the unread bytes before allocation. Prefab indices stop at 2^20 on both `create_prefab` (`CapacityExceeded`) and `load`, so a save cannot contain an index load will reject. A failed `load` does not change the pool: the next `create()` id matches the pre-load id, and `state_hash()` is unchanged. `load` pauses the active command buffer, so calling it from a system applies immediately. Observers do not run until the load succeeds. A failure truncates the queued callbacks back to the size they had when that `load` started, so a nested `load` does not drop the outer drain. A repeated singleton record is `CorruptData`. Load maps entities by index, not by a linear scan.

```cpp
ecs::PrefabId root = world.create_prefab();
world.prefab_set<Position>(root, position);
ecs::Result<ecs::PrefabId> derived = world.derive_prefab(root);
ecs::Result<ecs::PrefabId> node = world.prefab_node(derived.value(), 0);
world.prefab_remove<Velocity>(node.value());
world.prefab_set<Position>(node.value(), position);
ecs::Entity copy = world.instantiate(derived.value(), ecs::PrefabOverride<Position>{node.value(), once});
```

`derive_prefab` copies the graph at the call and stores no base id. Later edits to the source do not change the copy, and `destroy_prefab` of the source leaves the copy in place. A cycle cannot be stored. `prefab_node(member, ordinal)` is ordinal 0 for the root, then `prefab_add_node` order. `prefab_remove` drops a component; a following `prefab_set` of that type adds it again. `PrefabOverride<T>` replaces or adds one component for that `instantiate` or `instantiate_n` only. The last override of a node and type wins. It does not write the template, and it does not remove a component. Inside `update` or `each` the call is still deferred: the override bytes are copied into the command, playback reads the template then, and the override wins. A `PrefabOverride` of a type with declared entity offsets is remapped at playback the same way as a deferred `add`: a live id stays, and a pending id that was not realized becomes null. A type with no declared offsets, and the template value, stay raw. New entities are enabled, their arrays are empty, and they have no name. Derived graphs do not add a save version, so versions 1 through 4 still load. Prefab definitions stay out of `state_hash`. Instantiate does not copy a name.

`prefab_add_node` grows the graph. `prefab_relate<R>` links two nodes in that graph. `instantiate_n` writes one entity per copy. `ctx.instantiate` inside `update` is deferred. Destroying a `ChildOf` parent destroys the instantiated children. `destroy_prefab` drops the whole graph and leaves entities already instantiated. `prefab_remove<T>` drops one component from one node. Either call from a system on another world returns `AccessConflict` and does not change the template. `derive_prefab` and `prefab_node` on another world do the same.

Move construction and move assignment transfer entities, systems, observers, relations, and `state_hash()`. A moved-from world owns nothing: it may be destroyed or move-assigned, and no other use is in the contract.

## Determinism

Same public API call sequence, same registered names, same `WorldConfig` except `thread_count`, same `dt` sequence → bit-identical simulation. `thread_count` 1 vs N must not change that.

- `dt` is passed in. Never `std::chrono`, `rand`, or wall-clock inside sim.
- Do not use `std::unordered_*` (or pointer addresses / `std::hash` on pointers) for iteration, ids, or schedule order.
- Regression oracle: `world.state_hash()`. Compare 1 thread vs N. Not sleep. Not "approximately equal".

## Do not

- Patch the framework: `friend` types, `#define` that changes headers, include `src/` / detail, public `using` of detail types.
- Static-init registration as the only path (translation-unit order is not a determinism boundary).
- Write a component, read or write a relation, or emit or read a message, that the system did not declare in `Reads` / `Writes`.
- Depend on execution order inside a parallel wave — siblings do not observe each other's writes. Use `DependsOn` or a later phase.
- Extra phases, non-trivial components, production third-party libraries, header-only use, a shared library as the only ship form.

## References

- Contracts: `docs/design.md`
- Public API: `include/ecs/` (umbrella `ecs/ecs.hpp`)
- Build and install: `README.md`

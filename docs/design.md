# ECSFramework — Design Spec

Standalone deterministic C++ ECS library, shipped as a CMake package. This file is the architectural source of truth. Agent rules live in `AGENTS.md`. Implementation order lives in `PLAN.md`.

## Goals

- Maximum iteration and structural-change performance at large component-type counts and large entity counts.
- Easy system authoring and registration (macros + optional codegen).
- Parallel system execution with explicit Early / Update / Late phases.
- Explicit inter-system dependencies, resolved by the framework; cyclic dependencies reported with the cycle path.
- Component kinds: regular, OneFrame, singleton (combinable: OneFrame singleton is allowed).
- Reactive hooks: component added, modified, removed.
- Bit-identical simulation given the same API call sequence and the same `dt` sequence, independent of thread count.
- Installed surface is public headers plus a binary (static by default). Private sources are not installed.
- Production code has zero third-party libraries. Tests use Google Test.

## Non-goals (v1)

- Networking / replication helpers.
- Scripting language bindings.
- Reflection of arbitrary user structs beyond the component/system registry.
- SIMD kernels inside the framework (chunk alignment is prepared for callers that vectorize their own systems).
- Job-graph API beyond the system scheduler.
- Physics, or any domain simulation module. Entity-to-entity relationships are part of the framework (see Relationships). A transform hierarchy is not.

## Tech stack

| Item | Choice | Why |
|------|--------|-----|
| Language | C++20 | concepts, `span`, `bit`, designated init; no C++23 `std::expected` |
| Compiler | MSVC 2022 (`/permissive-`, `/W4 /WX`) and Clang (`-Wall -Wextra -Wpedantic -Werror`) | warnings are errors on our targets |
| Build | CMake ≥ 3.24 | Visual Studio multi-config, or Ninja / Makefiles single-config |
| Tests | Google Test (pinned), executable `ecs_tests` | not installed with the package |
| Production deps | none (STL + OS only) | library requirement |
| Default artifact | static library + public headers | avoids a Windows DLL CRT/ABI split; static linking keeps inlining |
| Optional artifact | shared library via `ECS_BUILD_SHARED` | off by default (Windows ABI/CRT) |
| Exceptions | not used in the library | determinism; errors are `EStatus` / `Result` |
| RTTI | not required | type ids come from the registry, not `typeid` |

## Package (not "DLL + headers")

A raw DLL plus loose headers is a poor default on Windows: CRT mismatch, ABI breaks on layout change, lost inlining.

**v1 ships as a CMake package:**

```cmake
find_package(ECSFramework CONFIG REQUIRED)
target_link_libraries(app PRIVATE ECSFramework::ECSFramework)
```

Also supported: `add_subdirectory` / FetchContent of this repo. Includes stay limited to the `ecs/` public headers.

What this gives:

- Public surface is **only** `include/ecs/**/*.hpp`. `src/` is never installed.
- Installed CMake package exports `ECSFramework::ECSFramework` and `EcsRegister.cmake` (`ecs_generate_registration`). Tests, `src/`, and Google Test are not installed.
- Private headers are not on the install include path, so the library is not patched through internals.
- Static lib is the default. `ECS_BUILD_SHARED` builds a shared library and defines `ECS_SHARED` / `ECS_BUILDING`.
- Debug and Release are separate artifacts. Mixing them is unsupported.

Header-only is rejected: compile times explode, internals leak into every translation unit, and a downstream translation unit could specialize templates against private details.

## Repository layout (target)

```
include/ecs/          public API only
src/                  private implementation
tests/                Google Test executables
tools/codegen/        optional host tool, no 3rd party
docs/                 design + future skill notes
cmake/                package config templates
```

CMake targets:

- `ECSFramework` — library, alias `ECSFramework::ECSFramework`
- `ecs_tests` — unit tests (not installed)
- `ecs_codegen` — codegen executable (optional host tool, not part of the library runtime)

Options: `ECS_BUILD_TESTS` (ON when top-level), `ECS_BUILD_SHARED` (OFF), `ECS_BUILD_CODEGEN` (ON when top-level).

## Core types

Namespace: `ecs`.

```cpp
using EntityIndex        = std::uint32_t;
using EntityGeneration   = std::uint32_t;
using ComponentTypeId    = std::uint16_t;   // dense, assigned at registration
using SystemId           = std::uint16_t;
using FrameIndex         = std::uint64_t;

struct Entity {
    EntityIndex      index      = 0;  // 0 is null
    EntityGeneration generation = 0;
    [[nodiscard]] constexpr bool is_null() const { return index == 0; }
    [[nodiscard]] constexpr bool operator==(const Entity&) const noexcept = default;
    [[nodiscard]] constexpr bool operator<(const Entity& other) const noexcept {
        return index < other.index || (index == other.index && generation < other.generation);
    }
};

inline constexpr Entity kNullEntity{};

enum class EPhase : std::uint8_t { Early = 0, Update = 1, Late = 2 };

enum class EComponentFlags : std::uint8_t {
    None      = 0,
    OneFrame  = 1 << 0,
    Singleton = 1 << 1,
};

[[nodiscard]] constexpr bool has_flag(EComponentFlags value, EComponentFlags flag);

struct WorldConfig {
    EntityIndex max_entities     = 1'048'576;  // including index 0 hole
    std::uint32_t chunk_bytes    = 16 * 1024;
    std::uint32_t thread_count   = 0;          // 0 = hardware_concurrency, min 1
    bool strict_unspecified_conflicts = false; // see scheduler
};
```

A query encodes access as `T` (write), `const T` (read), and `Exclude<T>`.

Limits (hard, tested):

| Resource | Min | Default | Max |
|----------|-----|---------|-----|
| Component types | 0 | — | 65535 (`ComponentTypeId` max) |
| Systems | 0 | — | 65535 |
| Components on one entity | 0 | — | all registered non-singleton types |
| Entities (live) | 0 | — | `max_entities - 1` |
| Phases | 3 | 3 | 3 (Early, Update, Late) |
| Threads | 1 | hw or 1 | implementation-defined, results identical |

`max_entities == 1` is valid (only null slot). `max_entities == 0` constructs successfully; `create()` always returns `kNullEntity` and `config().max_entities` is stored as given (a constructor cannot return `EStatus` without exceptions).

## Error policy

No exceptions. Recoverable APIs return `ecs::EStatus` or `ecs::Result<T>`.

```cpp
enum class EStatus : std::uint8_t {
    Ok = 0,
    InvalidEntity,
    InvalidComponent,
    InvalidSystem,
    AlreadyExists,
    NotFound,
    CapacityExceeded,
    CycleDetected,
    AccessConflict,  // strict conflicts, undeclared access, or a system each/mutation on another World
    DuplicateRegistration,
    NotSingleton,
    IsSingleton,
    WorldNotBuilt,   // update() before bake, or register_* after the first successful build()
    Internal,
    CorruptData, // blob magic, version, length, or encoding is not a readable world
};

template <typename T>
class Result { /* ok + value, or status + optional message/cycle path */ };
```

Debug builds: `ECS_ASSERT` on contract violations (null deref of `get`, use after destroy). Release: documented as undefined if the caller ignored a failed `EStatus`. Tests cover both the `EStatus` paths and the asserts (death tests only where Google Test + MSVC make them reliable; otherwise return-status tests).

`last_status()` is the `EStatus` for operations whose return type is not `EStatus` (`query` / `count` / `each`, and the flush of a deferred iteration). `last_error()` is the message for that status, a cycle path, or a conflict message, or `""`. A successful query outside `update()`, and with no system running on the calling thread, sets `last_status()` back to `Ok` before iteration; the flush may replace that if command playback fails. While any system frame is on the thread, no `World`'s shared `last_status()` / `last_error()` is written, including a query of a different `World`. A failure is stored on the innermost running system's slot and published on the main thread when that system's wave finishes. A successful query in that situation does not change the slot or the queried world's status.

## Determinism contract

Simulation results are deterministic.

Given the same sequence of public API calls, the same registered types in the same order, the same `WorldConfig` except `thread_count`, and the same `dt` values:

1. Entity index/generation assignment is identical.
2. Archetype ids and chunk layout are identical.
3. Query iteration order is identical (entity index ascending within an archetype; archetypes ordered by archetype id).
4. After `world.update(dt)`, all component bytes, singleton bytes, live entity sets, and observer side effects recorded through the public API are bit-identical.
5. Changing `thread_count` (including 1 vs N) must not change (4).
6. The library never reads wall-clock time, `rand`, `std::hash` on pointers, or unordered containers for simulation state. `std::unordered_*` is forbidden for anything that affects iteration, ids, or baked schedule order.
7. Parallel command-buffer playback is merged in `SystemId` ascending order, then entity index ascending within a system.
8. `parallel_each` and `parallel_each_chunk` split chunks in archetype-id order, then chunk index. After the call returns, component bytes, played commands, and message order match the serial `each` / `each_chunk` of that same query. Pending entity id bit patterns observed inside the callback are not part of this guarantee.

Type identity: a component/system type is identified by a stable string name supplied at registration (`"Position"`), not by `typeid` (MSVC `typeid` is stable enough in one binary but not a contract). Dense `ComponentTypeId` values are assigned by sorting registered names lexicographically at `World::build()` so TU registration order does not affect ids. Registration is a recording phase: until the first successful `build()`, `register_component` / `register_system` may be called freely. After the first successful `build()`, further `register_*` is rejected with `WorldNotBuilt` (ids and the baked schedule stay frozen). A second `build()` with the same registered set may still succeed and **preserves singleton values**.

This is the reason static-initializer auto-registration across TUs is **not** the source of truth: C++ static init order is not a determinism boundary. Codegen emits one TU with a sorted table. Manual `world.register_*` is sorted by name at `build()`.

## Component model

### Regular

Stored in archetype chunks, SoA, one column per component type that has a stored size greater than zero. Adding or removing one component, or a set of components, moves the entity to the target archetype once. A single component is the one-element case of that move. The one-component graph edge stays cached. A set looks the target signature up directly and does not walk an edge per type. Shared columns are copied once.

An empty component (`std::is_empty_v<T>`, and any `register_component_desc` size of 0) is a tag. `register_component<T>()` stores size 0, not `sizeof(T)` (an empty class is 1 byte in C++). The tag stays in the archetype signature. Stored size 0 means the chunk reserves no alignment and no per-row bytes, so capacity matches the same signature without that tag. The column slot points at one shared address, not a per-row array. `copy_row` already skips size 0.

`T` and `const T` in a query, and `get` / `get_mut` / `singleton` / `singleton_mut`, yield one program-wide empty value of that type, shared by every entity and every world. The pointer is null when the entity does not have the tag, or when an `Optional` term's archetype does not. `add` and `set` copy no bytes. Mutable access still marks the row. `Changed` / `Added` keep one bit per row outside `chunk_bytes`, the same as any other tracked component. `Exclude` and `Optional` follow signature membership. An observer receives that same shared value. Save and load record a 0-byte payload and restore presence. OneFrame, prefabs, singletons, and command-buffer packs use the stored size. A shared value is the whole rule because a tag has no fields: a per-entity object would not be distinct, and dropping `T` from the callback would make a tag a different kind of term than every other component.

### Singleton

At most one instance per `World`. Not stored on entities. `add<T>(entity)` of a singleton type returns `IsSingleton`. Access: `world.singleton<T>()`, `world.set_singleton<T>(...)`, `world.has_singleton<T>()`.

A singleton may also be OneFrame.

### OneFrame

Exists from the moment it is added until the end of the **current** `update()` (after all Late systems and their observers, before the frame index increments). Then it is removed:

- Regular OneFrame: every archetype that contains the component moves its rows, a chunk range at a time, onto the archetype without that component. Shared columns are copied as contiguous ranges. `OnRemoved` payloads are copied before the move. Callback order stays `ComponentTypeId` ascending, then entity index ascending, because the drain sorts the queued events.
- Singleton OneFrame: destroyed, `OnRemoved` fires in the same component-id order among OneFrame singletons.
- `update()` returns the first status other than `Ok` from that strip. An `OnRemoved` callback that adds a OneFrame component still observes `EStatus::Internal`; that callback status does not replace a successful strip.

OneFrame components added **during** OneFrame cleanup are illegal (`EStatus::Internal` / assert): cleanup is not a user phase. Systems in Late may still add OneFrame components; they live until the end of **this** `update()`, not the next.

### Messages

Typed messages sit beside the archetype store. They are not components: `emit` does not create an entity and does not move a row. Use a message when a system should publish a burst of events for later systems to read. Use a OneFrame component when the event is per-entity state that queries, `Changed` / `Added`, observers, prefabs, or save/load should see.

```cpp
struct Hit { int damage; };
ECS_MESSAGE(Hit);
world.register_message<Hit>();
world.emit<Hit>({3});
world.each_message<Hit>([](const Hit& hit) { /* ... */ });
world.message_count<Hit>();
```

`T` is trivially copyable and trivially destructible (`static_assert` on the macro and on `register_message<T>`). Type identity is the registration name string. Dense ids are assigned at `build()` by lexicographic name. Duplicate names → `DuplicateRegistration`. `register_message` after the first successful `build()` is `WorldNotBuilt`. `emit` of an unregistered type is `InvalidComponent`. `emit` before `build()` is `WorldNotBuilt`. `each_message` and `message_count` of an unregistered type see nothing.

A system lists the type in `Writes` to emit and in `Reads` or `Writes` to iterate or count. `const T` access is allowed when the type is in `Writes`. An undeclared emit or read is `AccessConflict` and does not change the queue; `last_error()` is `"<SystemName> write <Name>"` or `"<SystemName> read <Name>"`. A running system that emits into another world is `"<SystemName> cross-world"`. A read of another world's messages is allowed.

Emitters of the same message type do not write-write conflict, so they may share a wave. An emitter conflicts with a reader of that type. The default unspecified-conflict edge is still lower `SystemId` → higher `SystemId`. In strict mode, two emitters of the same type do not fail `build()`; an emitter and a reader without `DependsOn` do.

During `update`, `emit` appends to that system's pending lane. After the wave joins, pending lanes are merged into the committed queue in `SystemId` order, with each system's own emit order preserved. `each_message` and `message_count` see only the committed queue, so a system does not see its own pending emits or a sibling's. An emit outside a system, including from an observer after the wave, appends to the committed queue immediately. `each_message` snapshots the committed count when the call starts and reloads the payload pointer each step, so an emit from the callback is not visited and does not invalidate the walk.

Messages exist until the end of the current successful `update()`: after all Late systems, their observers, and the OneFrame strip, before `frame++`. They then clear. A failed `update()` that skips the strip (for example `AccessConflict`) leaves the committed queue in place. `emit` during OneFrame cleanup is `Internal` and does not enqueue. `reset` drops queued messages and keeps message type registrations. Messages are not part of save/load. `state_hash()` feeds committed payloads after relation pairs, by message id, then emit order. After a successful `update()` or `reset()` the queue is empty, so that extra feed is absent.

### Dynamic arrays

A component stays trivially copyable and does not own memory. A dynamic array is a per-entity run of a trivially copyable element type whose bytes live outside the chunk, owned by the `World`. A type is a component or an array, not both: the second of `register_component<T>` and `register_array<T>` returns `DuplicateRegistration`, and `last_error()` says which kind already holds it.

```cpp
struct Item { int v; };
ECS_ARRAY(Item);
world.register_array<Item>();
world.array_resize<Item>(entity, 4);
std::span<Item> items = world.array_mut<Item>(entity);
std::span<const Item> read = world.array<Item>(entity);
world.array_count<Item>(entity);
world.observer<OnArrayAdded<Item>>([](Entity entity) {});
world.observer<OnArrayModified<Item>>([](Entity entity) {});
world.observer<OnArrayRemoved<Item>>([](Entity entity) {});
```

`ECS_ARRAY` specializes `ArrayTraits` and `static_assert`s trivial copy, trivial destruction, and a non-empty element. It does not register the type. `register_array` is `WorldNotBuilt` after the first successful `build()`, `InvalidComponent` for the name `"UNREGISTERED"` or an empty name, `DuplicateRegistration` for a repeated type or name, and `CapacityExceeded` past 65535 types. Dense ids are assigned at `build()` by lexicographic name. `array_resize`, `array`, `array_mut`, and `array_count` of an unregistered type are `InvalidComponent` (the count and the spans are empty). A null entity is `InvalidEntity`. A dead or stale entity is `InvalidEntity` on write and an empty span or a zero count on read.

New elements are zero-initialized. `array_resize` to the current count is a no-op. Shrinking drops the live count and keeps capacity; the next grow inside that capacity zeroes the new tail. A byte count that does not fit in `uint32_t`, or an allocation failure, is `CapacityExceeded` and leaves the previous bytes in place. `array_resize(entity, 0)` frees the buffer.

The bytes are not an archetype column. Adding or removing a component does not move or clear them. `destroy` fires `OnArrayRemoved` while the entity is still alive, then frees every array on that entity. A recycled index starts empty. `reset` drops the bytes and keeps the registrations and ids, so `state_hash()` matches a freshly built world with the same registrations. Move of a `World` keeps the arrays. Each world owns its array store, created by its first `register_array` or array observer and freed by `~World`; worlds on different threads share nothing. A world that never does either allocates no store, and `each` / `add` / `remove` / query / chunk iteration do not consult it.

`array_resize` is structural. Inside `update` or `query().each` it is recorded and returns `Ok` without changing the visible count; playback applies it, including onto an entity created earlier in the same buffer. `array`, `array_count`, and `array_mut` during that callback see the pre-command bytes. `array_mut` of an existing non-empty span applies immediately. An empty span does not fire an observer. `parallel_each` may read an array. Any write from `parallel_each`, including `array_resize` and `array_mut`, and including the one-part path, returns `AccessConflict`, records nothing, and sets `last_error()` to `"<SystemName> parallel_each"`. The store is not split by chunk.

Access uses the same `Reads<T>` / `Writes<T>` lists as a component of that element type. Two writers conflict, so they do not share a wave. An undeclared read or write is `AccessConflict` with `"<SystemName> read <Name>"` or `"<SystemName> write <Name>"`. A write into another world is `"<SystemName> cross-world"`. A read of another world's arrays is allowed. `clone` of an entity that has a non-empty array requires `Writes` for that type, copies the bytes, fires `OnArrayAdded`, and does not remap `Entity` fields inside elements.

There is no `query<Added<T>>` / `query<Changed<T>>` for arrays; observers carry the changes. `0→n` fires `OnArrayAdded`. A later edit of a non-empty array fires `OnArrayModified`; `array_mut` on a non-empty span fires it once per call. `n→0` and `destroy` fire `OnArrayRemoved` while the bytes are still there, then free them. The callbacks are `void(Entity)`. They do not receive the element type, and `OnAdded<T>` does not run for the array. During a system they queue with that system and run after its playback. Outside a system they run before the call returns. The same 1'000'000 ceiling returns `Internal`; the bytes still change and `destroy` still frees. A `load` whose array observers hit the ceiling keeps the loaded data, still drains the other observers, and returns `Internal`. Array observers are counted apart from component observers, so registering one does not turn on the component `OnRemoved` recording path.

Inside `OnArrayRemoved<T>` for entity `e`, `T` on `e` is read-only: `array<T>(e)` shows the old elements, and `array_resize<T>(e, n)` and `array_mut<T>(e)` return `AccessConflict` (an empty span for `array_mut`) with `last_error()` saying so, because the slot is freed when the observer returns. Other arrays and other entities stay writable. A Removed event that was queued (inside a system, or behind another observer) runs after the free, sees an empty array, and may resize it again.

`instantiate` gives every new entity empty arrays; prefabs carry no array templates. Set them after `instantiate` with `array_resize`.

`state_hash()` feeds non-empty live arrays after committed messages: array id ascending, then entity index ascending, then generation, count, and the live bytes. Empty registrations are not fed. A world with no array bytes hashes the same as one that never registered an array, once messages are also empty.

### Entity names

A name is a `World`-owned byte string on one live entity, not a component. `kMaxEntityName` is 64. The public calls take and return `std::string_view`. `name()` points at bytes the `World` owns. The view stays valid until that entity's name is set or cleared, that entity is destroyed, or the world is reset, loaded, move-assigned, or destroyed. Setting a name on a different entity does not invalidate it.

```cpp
inline constexpr std::uint32_t kMaxEntityName = 64;
EStatus set_name(Entity entity, std::string_view name);
EStatus clear_name(Entity entity);
std::string_view name(Entity entity) const;
Entity find_by_name(std::string_view name) const;
```

`SystemContext` forwards the same four. Names are unique in one world. A duplicate on a different live entity returns `AlreadyExists` and changes nothing. The same bytes on the same entity return `Ok` and keep the existing storage, so an outstanding view stays valid. An empty name is `InvalidComponent`. A name longer than 64 bytes is `CapacityExceeded`. Neither allocates. The length is the view size, so an interior `NUL` is data. `find_by_name` is O(log n) in the number of stored names. It never scans every entity. `name()` and the release on `destroy` read one array slot. An unknown name, including `""`, returns `kNullEntity`.

`name()` of a null, stale, dead, or unnamed entity is empty. `set_name` / `clear_name` of null return `InvalidEntity` and record nothing. A stale or dead id is `InvalidEntity` immediately outside a command buffer, and at playback when the call was recorded. `clear_name` of a live entity that has no name is `Ok`. `destroy` drops the name before `OnRemoved`, while the entity is still alive, so a callback sees an empty name and `find_by_name` misses. An entity that is already being destroyed cannot take a name again: `set_name` on it is `InvalidEntity`. A recycled index does not keep the old bytes: a stale handle reads empty even after the new occupant is named. Names do not require `build()`. They are not a `Reads` / `Writes` term. A running system that sets or clears a name on another world gets `AccessConflict` and writes nothing. A read of another world's names is allowed.

Inside `update`, `query().each` / `each_chunk`, and `parallel_each`, `set_name` and `clear_name` are command-buffer commands. The bytes are copied into the command. `name()` and `find_by_name` during the callback see only names already committed, not commands still in the buffer. Playback remaps a pending id, then applies the command. Commands apply in order. A duplicate at playback is `AlreadyExists` and leaves that entity's previous name, so when two entities claim one name in a pass the first recorded claim wins. A `destroy` of the holder recorded before a claim frees the name for it; one recorded after does not. `parallel_each` records one buffer per part and merges in chunk order, so the winner of a shared name is the same at every `thread_count`. A pending id from `create()` in the same buffer can be named; after playback `name()` on that pending id still resolves while the world remembers it.

`state_hash()` feeds live names after arrays, in entity-index order: index, generation, `u32` byte length, then the bytes. An empty table feeds nothing, so a world that has cleared every name hashes like one that never stored one. `reset` frees the table. Move transfers it. `clone` does not copy the name. Prefab instantiate does not copy a name, and a prefab graph does not store one. Enable bits and dynamic arrays are independent: disabling an entity does not hide its name, and resizing an array does not clear it.

The table is one pointer on the world, like dynamic arrays. It holds one `std::map` from name to `Entity`, which owns the strings, and an array from entity index to that map entry (one pointer per index up to the highest named index). The first successful `set_name` allocates it. A world that never stores a name does not allocate it; `destroy`, `reset`, `state_hash`, and the `World` destructor test the pointer and skip the table, and `create` / `add` / `remove` / query / chunk iteration do not read it. Allocation failure inside the table is handled like every other container in the library: nothing is caught. After the last name is cleared the empty table may remain until `reset` or destruction.

### Registration

```cpp
struct Position { float x, y, z; };
ECS_COMPONENT(Position); // name = "Position", flags = None
ECS_COMPONENT_ONEFRAME(DamageEvent);
ECS_COMPONENT_SINGLETON(Clock);
ECS_COMPONENT_ONEFRAME_SINGLETON(FrameEvent);
```

The macro expands to a `ComponentTraits` specialization (`name()`, `flags()`) and the triviality `static_assert`s. It does not register the type. Components must be registered on the `World` before use (`world.register_component<Position>()` or the codegen table). Duplicate names → `DuplicateRegistration`. Registration is a recording phase; after the first successful `build()`, further `register_component` / `register_system` is rejected with `WorldNotBuilt`.

Layout: user types are trivial-copyable **or** provide move that the chunk storage will use. v1 requirement: **trivially copyable and trivially destructible**. Non-trivial components are rejected at register (`static_assert`). This keeps chunk moves as `memmove` and keeps determinism (no allocator hidden in a component).

Alignment: each column aligned to `max(alignof(T), 16)`.

### Modified

A component is "modified" when a `Write` accessor returns a mutable reference for that entity in a system/query, or when `world.set<T>(e, ...)` / `singleton` set is called.

- Merely matching a `Write<T>` query does not mark every matched row modified; only rows actually obtained via mutable access.
- `each` with a mutable `T&` marks every visited entity (the visitor obtained a mutable ref).
- `OnModified` does not fire for the add that created the component (that is `OnAdded` only), nor for the remove.

Implementation: a list of `(entity, ComponentTypeId)` marks. While a system runs, marks are appended to that system's buffer and merged in `SystemId` order after the wave. `OnModified` drains the merged list. There is no per-chunk dirty bitset, and chunk capacity is not spent on one.

`Changed` / `Added` query filters use a per-column bitset, one bit per row, plus a count of set bits for that column. The bytes live on the `ArchetypeStore` that the `World` owns, one page per chunk, parallel to the chunk vector. They are not inside `chunk_bytes`, so capacity stays the fit of the entity column and the component columns, and they are not process-global. Wherever a bit is written, the count subtracts the overwritten bits before adding the bits that replace them. A column with no marks does not make other columns copy bits. On a swap-remove the surviving row's bit moves into the hole and the vacated index is cleared, so the removed entity's mark does not stick to the entity that fills the hole. Bits also move with the column on an archetype move and on a OneFrame range strip.

A component type stays untracked until the program instantiates `Changed<T>` or `Added<T>`. That interest is a process-wide list of type keys, written when the term is instantiated (before `main` for types the program names) and only read by `build()` after that. `build()` turns the per-type flag on for every registered component the program named that way, and allocates that world's mark pages. A query term that resolves after `build()`, and not while a system is running on the calling thread, turns the flag on immediately on that world. A query that resolves while one of that world's own systems is running queues the request on that system and applies it after the wave joins; marks for that type are recorded from the next wave, not from the wave that discovered it. A query that resolves on a world while a system is running on a different world does not turn the flag on and does not resize that world's tracking vectors. The call does not keep a pointer to the other world. `count()` is the number of rows already marked, so it is 0 when that type has never been tracked there. Tracking on the queried world still starts at its next `build()` after the term exists, when a query resolves there while no system is running, or when one of its own systems resolves the query. Marks are recorded only while the flag is on. Adds and writes from before that moment are not reconstructed. An untracked type skips bit fills and move-time bit copies. The flag is read once per structural call and once per archetype fill, not once per row. Two threads that each own a `World` do not share mark pages. Inside one `World`, the scheduler still refuses two writers of the same component in a wave, so a column's bits have one writer. `clear` of the bits runs on the caller after the wave joins, and only on a successful `update`. There is no atomic on the mark bytes. See "Change filters".

## Storage: archetypes

Not sparse-set. Large component-type counts make a per-type sparse set plus random gathers worse for multi-component iteration; archetypes keep matched columns contiguous.

- **Signature**: sorted vector of `ComponentTypeId` (non-singleton only). Hash of the sorted id list for lookup (FNV-1a 64, deterministic).
- **Archetype graph**: edge `+C` / `-C` cached. Missing edge creates a new archetype.
- **Chunks**: fixed `chunk_bytes` (default 16 KiB) minus header. Capacity = max entities that fit the entity column and every component column whose stored size is greater than zero. A tag does not change that capacity.
- **Entity column**: `Entity` per row.
- **Row swap-remove** on structural change; iteration order is then compacted. After each structural playback, a query sees entities sorted by `(archetype_id, row)` which is **not** global entity-index order across archetypes. **Public guarantee:** `Query::each` visits archetypes by increasing archetype id, and rows in row order. To keep this stable, archetype ids are assigned in creation order, and creation order is determined by the sequence of structural changes (deterministic). Tests lock this.
- Empty archetypes are kept (graph edges stay valid). Tests include 0-entity archetypes.

Entity 0 never occupies a row.

## Entity lifecycle

```cpp
Entity e = world.create();           // fails → kNullEntity if capacity exceeded
EStatus  world.create_n(uint32_t count, Entity* out);
EStatus  world.create_n(uint32_t count, Entity* out, const T& first, const Rest&...);
Entity   world.clone(Entity);        // kNullEntity on failure
EStatus  world.reset();
EStatus  world.destroy(Entity);
bool    world.alive(Entity) const;   // false for null, stale generation, never-created
```

Generational index: destroy increments generation; recycled index gets the new generation. `get`/`add`/`remove` on stale entity → `InvalidEntity`.

Create/destroy during `update()` are deferred to a command buffer (see below). Outside `update()`, they apply immediately, except during `Query::each` / `query_each`: structural changes made while an iteration is on the stack (including a nested `each`) are recorded and flushed when the outermost iteration returns.

`set_enabled(entity, bool)` / `is_enabled(entity)` are per entity. The row stays in its chunk. A new row (`create`, `create_n`, `append`, prefab `instantiate`) is enabled. `is_enabled` is false for null, stale, and dead. `set_enabled` of null is `InvalidEntity` and records nothing. A stale or dead id is `InvalidEntity` immediately outside a command buffer, and at playback when the call was recorded. Enabling an enabled row, or disabling a disabled row, is `Ok` and does not allocate. `get`, `has`, and `get_mut` still see a disabled row. `set_enabled` does not mark `Changed` or `Added` and does not fire observers. It does not clear marks. `get_mut` and in-place `set` on a disabled row still mark `Changed` and fire `OnModified`. `OnAdded` / `OnRemoved` still fire for a structural edit of a disabled entity. An archetype move copies the bit, so the entity stays disabled. Swap-remove moves the last row's bit into the hole. `clone` copies the bit. `reset` clears every bit with the rows; the next `create` is enabled. A running system that calls `set_enabled` on another world gets `AccessConflict` and does not write.

The bit is read by every query, so `set_enabled` is recorded during `update()`, during `query().each` / `each_chunk` / `parallel_each`, and on a parallel part, the same as a structural command. Playback is `SystemId` order, then record order. `is_enabled` during that system sees the bit from before playback. Outside those scopes the write is immediate. Parts do not write the bit; each part records into its own buffer.

`create_n` creates `count` entities and writes their ids to `out`. `count == 0` returns `Ok` and does not read `out`. `out == nullptr` with `count > 0` is `InvalidEntity`. The call is all or nothing: a failure leaves `out` unchanged and creates no entity. Without a component pack the entities are inserted into the empty archetype, including before `build()`, the same as `create()`. With a pack the world must already be built (`WorldNotBuilt` otherwise). Each type is resolved before any entity is created. The first error in pack order is returned: `InvalidComponent`, `IsSingleton`, or `AlreadyExists` for a repeated type. The entities are inserted once into the archetype whose signature is that pack. They are not created empty and then moved. Every entity stores the same values. A tag contributes presence and no bytes. `Added` is set on each packed component that is tracked. `Changed` is not set. `OnAdded` fires. A direct call drains once per entity, in the written pack order. A recorded call is one command; playback queues the events and the drain orders them by component id, then entity. Inside a system every packed type must be in `Writes`, or the call returns `AccessConflict` and records nothing. If `living + count` does not fit, the result is `CapacityExceeded`. Inside `update` the command reserves pending ids and counts earlier pending creates in that same buffer. `SystemContext` has the same overloads. A running system that calls `create_n` on another world gets `AccessConflict` and creates nothing.

`clone` copies one live entity into a new row of the same archetype (one insert, not an empty create plus a move per component). Components, including tags, are copied. The clone is disabled when the source is disabled. Stored size 0 copies presence only. `Added` is set on every copied component that is tracked. `Changed` is not copied and is not set. The source row's marks stay as they were. `OnAdded` fires for each copied component. A direct call drains in signature order (`ComponentTypeId` ascending) after the row exists, so a callback sees every copied component. A recorded call queues those events with the rest of the buffer; the drain orders them by component id, then entity. Outgoing relation pairs are copied, including any payload: the clone is the new source, and the target stays the same entity, except a pair whose target is the source, which retargets to the clone. Incoming pairs are not copied. `OnRelationAdded` fires for each new pair. Singletons are not on the entity and are not copied. Prefab templates are not read, and the clone does not store a prefab id. A null, stale, or dead source returns `kNullEntity`. Outside a system, `last_status()` is `InvalidEntity`. Inside a system the null return does not fail the frame. No free slot returns `kNullEntity` and, outside a system, `CapacityExceeded`. Inside `update`, `query().each`, or an observer the call is one command and returns a pending id. Playback copies the source as it exists after earlier commands in the merged buffers. At the call, every component on the source and every relation type with an outgoing pair must be in `Writes`. A missing write is `AccessConflict`, nothing is recorded, and `last_error()` is `"<System> write <Name>"`. A pending source has no visible components yet, so that check is empty. Playback checks `Writes` again against the source as it exists then. A component or outgoing relation added by an earlier command and absent from that system's `Writes` fails the clone command with `AccessConflict`, creates nothing, and sets `last_error()` to `"<System> write <Name>"`. `update()` returns that status after the wave. A running system that clones into another world gets `AccessConflict` and creates nothing.

`reset` keeps component registrations, system registrations and enabled flags, the baked schedule, observers, relation type registrations, message type registrations, serializers, and `Changed` / `Added` tracking. The world stays built: `register_*` is still `WorldNotBuilt`, and `update()` does not need another `build()`. It drops every live entity the way `destroy` does: that slot's generation bumps and the index returns to the free list. Slots that were already destroyed keep the generation they had, and `next_index_` stays, so a pre-reset `Entity` — live, destroyed, or recycled — never becomes alive again. Prefab ids are retired the same way (`destroy_prefab`'s generation bump); the store is not recreated, so `instantiate` of a pre-reset `PrefabId` stays `NotFound` after later `create_prefab` calls. The next `create()` id is not the id a freshly built world would issue. Archetype rows are dropped (archetype ids and edges stay), every relation pair is dropped, every queued message is dropped, and every singleton value is dropped (`present` is false; the storage from `build()` stays). `frame()` returns to 0. Command buffers, pending ids, and queued events are cleared. Marks on the dropped rows are gone. Enable bits are cleared with the rows. Stored names are freed with the rows, and the name table itself is released. `state_hash()` then equals a freshly built world with the same registrations and no rows. Generations are not part of that empty hash. Enabled flags and type-wide observers are kept; they are not part of `state_hash()`. Per-entity watches are dropped with the rows. During `update`, `query().each`, a component observer drain (direct or recorded), a relation observer drain (direct or recorded), or OneFrame strip the call returns `AccessConflict` and drops nothing. From a system, `last_error()` is `"<System> reset"`. From another world it is `"<System> cross-world"`.

## World API (public, representative)

```cpp
class World {
public:
    explicit World(WorldConfig config = {});
    World(const World&) = delete;
    World& operator=(const World&) = delete;
    World(World&&) noexcept;
    World& operator=(World&&) noexcept;
    ~World();

    class CommandSink; // type-erased immediate mutations for command playback

    EStatus register_component<T>();
    EStatus register_system<T>();          // T is a system type
    Result<ComponentTypeId> component_id<T>() const; // NotFound until build()
    Result<SystemId> system_id<T>() const;

    EStatus build();                       // assign ids, bake schedule, freeze name→id
    EStatus update(float dt);              // first update calls build() if needed; does not rebuild after a successful bake
    const char* last_error() const;       // cycle path, conflict message, query/access message, or ""
    EStatus last_status() const;          // query/flush status, or the status update() published from a system slot

    Entity create();
    EStatus create_n(std::uint32_t count, Entity* out);
    template <typename T, typename... Rest>
    EStatus create_n(std::uint32_t count, Entity* out, const T&, const Rest&...);
    Entity clone(Entity);
    EStatus reset();
    EStatus destroy(Entity);
    EStatus set_name(Entity, std::string_view);
    EStatus clear_name(Entity);
    std::string_view name(Entity) const;
    Entity find_by_name(std::string_view) const;

    EStatus add<T>(Entity, const T& = {});
    EStatus add<T, U, Rest...>(Entity, const T&, const U&, const Rest&...);
    EStatus set<T>(Entity, const T&);      // add or overwrite; overwrite marks modified
    EStatus remove<Ts...>(Entity);         // one or more types
    bool   has<T>(Entity) const;
    const T* get<T>(Entity) const;
    T*       get_mut<T>(Entity);          // marks modified

    EStatus set_singleton<T>(const T&);
    EStatus remove_singleton<T>();
    bool   has_singleton<T>() const;
    const T* singleton<T>() const;
    T*       singleton_mut<T>();

    template <typename... Cs>
    Query query();                        // typed handle; Query is constructible from World*
    template <typename... Cs>
    std::size_t query_count() const;      // World owns matching; Query::count forwards here
    template <typename... Cs, typename Fn>
    void query_each(Fn&&);                // World owns iteration; Query::each forwards here
    template <typename... Cs, typename Fn>
    void query_parallel_each(Fn&&);       // same rows; chunks may run on the world pool
    template <typename... Cs, typename Fn>
    void query_parallel_each_chunk(Fn&&);

    template <typename Event, typename Fn>
    Result<ObserverId> observer(Fn&&);     // Event = OnAdded<T> / OnModified<T> / OnRemoved<T>
    EStatus remove_observer(ObserverId);
    template <typename Event, typename Fn>
    Result<EntityObserverId> observe(Entity, Fn&&); // same three component events, one entity
    EStatus unobserve(EntityObserverId);
    EStatus register_array<T>();
    EStatus array_resize<T>(Entity, std::uint32_t count);
    std::uint32_t array_count<T>(Entity) const;
    std::span<const T> array<T>(Entity) const;
    std::span<T> array_mut<T>(Entity);
    EStatus register_message<T>();
    EStatus emit<T>(const T& = {});
    std::uint32_t message_count<T>() const;
    template <typename T, typename Fn> void each_message(Fn&&) const;
    template <typename T> EStatus set_system_enabled(bool);
    template <typename T> bool system_enabled() const;

    FrameIndex frame() const;
    EntityIndex living_count() const;
    const WorldConfig& config() const;
    std::uint64_t state_hash() const;     // FNV-1a over live entities + component bytes + singletons
};
```

Move construction and move assignment transfer the implementation. The destination keeps the entities, component values, singletons, systems, observers, relations, prefabs, names, frame index, configuration, and `state_hash()`. The moved-from world owns nothing. Destroying it is valid. Move-assigning into it is valid. Move-assigning from it leaves the target with no implementation and destroys the target's previous one. Any other use of a moved-from world is outside the contract.

`state_hash()` exists for tests and regression checks. Hash order: live entities by index, then each entity's components by `ComponentTypeId`, then singletons by `ComponentTypeId`. Relation pairs are fed after singletons only when at least one pair exists: relation id ascending, then source `Entity`, then target `Entity`, then the payload bytes when that type stores a payload. A world that has never registered a relation, or has registered relations but stores no pairs, feeds no extra bytes. Committed messages are fed after relation pairs, by message id ascending, then the payload bytes in emit order. After a successful `update()` or `reset()` that extra feed is absent. Prefab definitions are not part of the hash. Non-empty dynamic arrays are fed after messages: array id, entity index, generation, count, then the live bytes. Prefab array templates are not fed. A world with no array bytes feeds nothing extra. Change-filter marks are not part of the hash. After that entity's components, a disabled entity feeds `0xffff` as a `ComponentTypeId`, a value no component has, so a disabled row cannot hash like an enabled row with one more component. An enabled entity feeds nothing, including in a world that also holds disabled entities. A world with no disabled entity feeds no extra bytes, so its hash matches the all-enabled hash. Re-enabling the last disabled entity removes that feed. Live names are fed after arrays, in entity-index order: index, generation, byte length, then the bytes. An empty name table feeds nothing.

`add<T, U, Rest...>(entity, t, u, rest...)` and `remove<Ts...>(entity)` take one or more component types. `SystemContext` forwards the same templates. The call moves the entity once, including when the pack has a single type. Types a single `add` would reject as `AlreadyExists` (already on the entity, or repeated in the pack) and types a single `remove` would reject as `NotFound` (absent, or repeated) are skipped. The other types still change. `IsSingleton` and `InvalidComponent` skip that type and do not write it onto the entity. A dead or stale entity returns `InvalidEntity` and changes nothing. Every type is checked against `Writes` before a move or a command. The first missing type returns `AccessConflict` and the call changes nothing. The returned status is the first non-`Ok` in pack order, except that a drain failure (`Internal`) from an observer replaces it.

A direct call, one that is not recorded, runs `OnAdded` and `OnRemoved` in pack order after the move. A callback sees the entity after every type in the pack has been applied. An `OnAdded` callback therefore sees the later types. An `OnRemoved` callback sees the other removed types already gone. The payload is the new value, or the value copied before the move. A recorded call is one made inside `update`, inside `query().each`, or inside an observer. That pack is one command. Playback queues those events with the rest of the buffer. The drain orders them by `ComponentTypeId`, then entity, the same as N single commands recorded in that buffer. A deferred pack returns `Ok` when every type resolved, including a repeated type. `AlreadyExists` and `NotFound` are the playback status of that one command. A OneFrame type added while OneFrame cleanup is running is not added and contributes `Internal`. Other types in the pack still apply. A pack does not add, remove, or read relations.

## Queries

```cpp
// Write: Position, Read: Velocity, Exclude: Disabled
auto q = world.query<Position, const Velocity, Exclude<Disabled>>();
q.each([](Entity e, Position& p, const Velocity& v) { /* p is mutable → modified */ });

std::size_t n = q.count();

q.each_chunk([](std::uint32_t count, ColumnSpan<Position> positions, ColumnSpan<const Velocity> velocities) {
    for (std::uint32_t i = 0; i < count; ++i) {
        positions[i].x += velocities[i].x;
    }
});
```

Rules:

- `T` → write, `const T` → read, `Exclude<T>` → archetype must not contain T.
- `IncludeDisabled` keeps disabled rows in the match. `OnlyDisabled` keeps only disabled rows. Neither is passed to `each` or `each_chunk`. Wrappers do not nest, so they are not members of `Or`, `Changed`, or `Added`. If both terms are present, `OnlyDisabled` wins. The default (neither term) skips disabled rows. `Changed` / `Added` AND with that filter: a disabled row with the mark set is still skipped unless `IncludeDisabled` is present, and `OnlyDisabled` keeps it only when the mark is also set. A mutable `each` does not visit a skipped row, so it does not refresh that row's mark. `count()` uses the same filter. While no row in the world is disabled, a default query, and any query that passes `IncludeDisabled`, takes the unfiltered path: one run per chunk and no bit reads. `OnlyDisabled`, or a default query while any row is disabled, asks each chunk for its disabled bits. A chunk with no disabled row is one full run (or a skip, for `OnlyDisabled`). Otherwise the bits are 64-bit words, one bit per row, and runs of kept rows are found a word at a time. `count()` without `Changed` / `Added` subtracts the archetype's disabled-row count and reads no bits. `RelationTo<R>` and `RelationAny<R>` queries apply the same filter to each source; the walk picks the filtered or unfiltered source loop once, so while no row is disabled it reads no bits.
- `Or<A, B, ...>` is a read-only archetype presence filter. The archetype matches when it contains at least one listed component. The term is not passed to `each` or `each_chunk`. At least one type is required. Wrappers do not nest, so `Or` of `Exclude`, `Optional`, `Changed`, `Added`, or `Or` does not compile. `const` on a member does not change the term. A duplicate member is one presence test. The filter ANDs with the rest of the query: `Exclude<T>` still rejects T, `Optional<T>` stays a pointer and does not change the filter, and `Changed<T>` / `Added<T>` still require column T and the row mark. `Or` does not read or write mark bits, so a `Changed` / `Added` chunk with no marks is still skipped and per-column mark counts stay exact. Several `Or` terms AND. Each member is a read, checked with the system's `Reads` or `Writes`. It is not a write, does not mark `Changed`, and is not stored in the query's write set. The scheduler's conflict edges stay the declared `Reads` / `Writes`: two readers that filter with `Or` do not conflict, and a reader conflicts with a writer of that component. An undeclared member is `AccessConflict` and `last_error()` is `"<System> read <Name>"`. An unregistered member matches nothing. A singleton member is `IsSingleton` and matches nothing. A tag is signature membership.
- `RelationTo<R>` matches entities that have relation R to one target. `query<RelationTo<R>>(target)` takes that target; a call with no target does not compile. At most one `RelationTo` is allowed in the pack. `RelationAny<R>` matches each source that has R to any target, once. `query<RelationAny<R>>()` takes no entity. `const` on `RelationAny` does not change the term. Several `RelationAny` terms AND. When a `RelationTo` is present, that target walk is the iteration and each `RelationAny` is another filter (`relation_target` is not null). When the pack has only `RelationAny` terms, the first one in pack order is the walk and the rest filter. Component terms AND with the relation terms: required columns, `Exclude`, `Or`, `Optional`, `Changed`, and `Added` use the same rules as a component query, including a system's `Excludes` list. A singleton term is `IsSingleton` and matches nothing. An unregistered relation matches nothing. A null, dead, or stale target matches nothing, including an index whose generation was recycled. Order for `RelationTo` is `each_relation_to`: sources in `Entity` order, not archetype order. Order for `RelationAny` is `Entity` order of the sources, one visit per source, the same order as `each_relation` with repeated sources dropped. A non-empty `RelationTo<const R>` passes `const R&` (a read). A non-empty `RelationTo<R>` passes `R&` (a write) that points at the stored payload. After the callback the pair is marked `Changed` when R is tracked and `OnRelationModified` fires, for every visited row, whether or not the bytes changed. That is the rule for a mutable component term. A mutable component term on a relation query marks only the visited rows, not the whole archetype. An empty relation is presence only, is not passed, and is always a read. Access uses the same type key as `Reads` / `Writes`. An undeclared term is `AccessConflict`, `last_error()` is `"<System> read <Name>"` or `"<System> write <Name>"`, and the callback does not run. The scheduler edge is that declaration: a system that writes R conflicts with a system whose query reads or writes R. With `strict_unspecified_conflicts`, `build()` returns `AccessConflict` and names both systems and the relation. Otherwise the lower `SystemId` runs first. There is no `each_chunk`: the walk order is not a contiguous column, so every span would be one row. `count` uses the same filter and does not open the iteration buffer. `each` defers structural edits until the outermost iteration returns, same as a component query. A running system may `count` a relation query on another world. `each` on another world does not run and report `"<System> cross-world"`. `SystemContext::each` cannot name a target; use `world().query<RelationTo<R>>(target)`. There is no `parallel_each`. The query runs on the system thread; the wave scheduler is what runs systems in parallel. Cost per visited source, beyond the `each_relation_to` walk: one location lookup and binary search of the matched archetypes when the pack names a component (skipped when every archetype matches), one payload lookup for a non-empty `RelationTo`, and per call the query cache lookup and the iteration open. A world that never names these terms does not allocate relation storage for them and does not grow per-entity data. The component `Query` object is unchanged.
- `Optional<T>` / `Optional<const T>` is not an archetype filter. `each` receives `T*` / `const T*`, null when that archetype has no column. `count` ignores it. An unregistered optional stays null. A singleton optional is `IsSingleton`. A null pointer does not mark modified. Access follows `Reads` / `Writes`.
- `Changed<T>` / `Added<T>` (and their `const` forms) require the column, then keep rows whose mark is set. Several of these terms are AND. `count` counts those rows. Const is a read. Mutable is a write and marks modified. Wrappers do not nest. Tracking for `T` starts at `build()` when the program instantiates the term. A resolved query after `build()` turns tracking on immediately when no system is running on the calling thread. A query resolved by one of this world's systems queues the request, and the wave applies it after the systems join; marks for that type start on the next wave. A query resolved while a system runs on a different world does not turn tracking on and does not resize the queried world's vectors. That call keeps no pointer to the queried world. `count()` there is the number of rows already marked (0 when the type has never been tracked). Tracking on the queried world still starts at its next `build()` after the term exists, at a query resolved while no system is running, or from one of its own systems. Earlier adds and writes are not reconstructed. A type the program never names this way is untracked and does not fill or copy mark bits. The bits are owned by that `World`'s archetype store. Another `World` on another thread has its own pages. A query with no `Changed` or `Added` term does not test marks inside the row loop. A chunk whose filtered column count is zero for any `Changed` or `Added` term is skipped, and that chunk's rows are not read. A chunk that has a mark for every such term is still scanned per row.
- Singleton types in a query are illegal (`IsSingleton`); use `world.singleton`. `count()` is 0 and `each` does not run. This includes `const T` and `Exclude<T>`. Outside a system, `last_status()` is `IsSingleton` and `last_error()` is `"IsSingleton"`. If any system is running on the calling thread, the status is stored on that innermost system's slot instead, even when the query targets another `World`. The queried world's `last_status()` / `last_error()` stay unchanged. After the wave, `update()` returns `IsSingleton`, `last_status()` is `IsSingleton`, and `last_error()` is `"<SystemName> IsSingleton"`. If several systems in the wave fail, the one earliest in that wave is reported (wave order is `SystemId` ascending). Later waves, OneFrame strip, and the frame increment are skipped, same as `AccessConflict`. An unregistered term still matches nothing and does not report `IsSingleton`.
- Empty match (0 archetypes, or 0 entities): `each` is a no-op, `count()==0`. Tested.
`each_chunk` walks the same archetypes, in the same order, as `each`. It invokes the callable once per contiguous run of matching rows. With no `Changed` or `Added` term and no disabled row in that chunk, a run is one non-empty chunk. Disabled rows split the chunk into the same kind of contiguous runs as `Changed` / `Added`. The bitset is not exposed. The first argument is that run's row count. Each following argument is a `ColumnSpan` for one non-exclude term, in query order. `Exclude` is not passed. `Optional` is passed: `data()` is null and `size()` is 0 when that archetype has no column, while the row-count argument is still the run length. A query that names `RelationTo` or `RelationAny` is not this walk: see the relation-term rule.

`ColumnSpan<T>` is the column view: `data()` is the first element, `size()` is the row count, and `stride()` is the stored element size in bytes. `operator[]` addresses `data + index * stride`. For a component with stored size greater than zero, `stride()` is `sizeof(T)`. An empty component stores no column, so `stride()` is 0, `size()` is the run length, and `data()` is the same shared value `get` returns; every index names that one object. A mutable span (`T`, not `const T`) is a write. Handing it out marks every row of the run `Changed` when that type is tracked, the same as a mutable `each` reference, and records `OnModified` when such an observer exists. `ColumnSpan<const T>` is a read and marks nothing. Declared access, excludes, singletons, cross-world rejection, and structural edits deferred until the iteration returns are the same rules as `each`. `each_chunk` and `parallel_each_chunk` pick the callback shape at compile time: `fn(count, spans...)` when the callable accepts it, otherwise `fn(count, entities, spans...)` with `const Entity* entities` pointing at the run's first row in the chunk's entity array (`entities[i]` is row `i` of the run). With no terms the shapes are `fn(count)` and `fn(count, entities)`. Chunk storage is one heap block per chunk; growing an archetype's chunk list or the archetype list moves the chunk handle, not the block. So the entity array and `data()` keep their address and rows until the next structural change on that `World` (create, `create_n`, destroy, add of a missing component, remove, `clone`, prefab `instantiate`, `reset`, `load`, command playback, the OneFrame strip): destroy and moves swap a row into the hole and free an emptied tail chunk, and `reset` / `load` free every chunk. `get_mut`, in-place `set`, `set_enabled`, and mark tracking do not move rows. The outermost iteration outside `update` plays its recorded commands as it returns and then drains queued observers, which can play their own commands; any structural edit there ends that validity.

`parallel_each` and `parallel_each_chunk` visit the same rows, in the same per-chunk order, as `each` and `each_chunk`. The world's existing worker pool runs the chunks. There is no second pool. Non-empty matching chunks are ordered by archetype id, then chunk index. Part `i` of `P` receives the half-open range `[i * N / P, (i + 1) * N / P)`. `P` is the minimum of the pool's worker count and `N`. The call returns only after every part has finished. The whole range runs as one part on the calling thread when `thread_count` resolves to 1, when fewer than two chunks match, when the pool is already running (a wave, or an outer `parallel_each`), when any mutable term is an empty component (one shared value), or when the command buffer cannot give each part a disjoint pending-id range below the pending flag. One part follows the same rules as several, so the result does not depend on which path ran.

The callback may write only components of the current entity, and only types the system already declares as writes. It must not write another entity, a singleton, or any scratch shared with another part. Structural changes go through the command buffer, as they do for `each`. Each part records into its own buffer. After the join those buffers append in part order, which is chunk order, and part-local pending ids are rewritten into one dense range that continues the parent buffer. Playback then matches a serial `each`. The pending `Entity` values the callback observes are not the serial bit patterns: later parts start at a higher base. A pending id stored in a recorded value is rewritten only when that type declared entity offsets: merge renumbers it with the other part-local ids, and playback resolves it through the same map as command targets. An unmapped pending id becomes null. Bytes of a type with no declared offsets are not rewritten. Real ids assigned at playback still match serial `each` when the same creates happen in chunk order. A part does not see creates recorded by other parts, so near `max_entities` a part can return a pending id where serial `each` returns `kNullEntity`. Playback runs the merged creates in chunk order, and the ones that do not fit fail there with `CapacityExceeded`. The world after the call matches serial `each` when the callback does not branch on the returned id.

A mutable term with no `Changed` or `Added` filter fills `Changed` for every matched archetype on the caller before any part starts, when the query is not filtering enable bits. When it is (a default query while any row is disabled, or `OnlyDisabled`), the caller fills `Changed` only on the rows the query keeps, so a skipped row is not marked. That is the fill serial `each` does, but serial `each` reaches a later archetype only after the earlier ones, so during the callback a later archetype already shows its bits. After the call, the bits and the per-column set-bit counts match serial `each`. `Added` is not set by the write. A query with a `Changed` or `Added` term marks per row, and each row's chunk page belongs to the part that owns the chunk. Pages for the visited chunks are created on the caller before the parts run, so no part resizes the page list.

`emit`, `create`, `destroy`, `add`, and `remove` from a part are safe. Messages recorded on a part are replayed in part order when the call joins. Inside a system they join that system's pending lane: `message_count` and `each_message` still do not see the system's own emits until the wave commits. Outside a system, an `emit` from the callback is visible when `parallel_each` returns, in the same order as serial `each`, for every `thread_count`; serial `each` makes it visible immediately. `remove_observer` and `set_system_enabled` from the callback outside a system also apply when the call returns, in chunk order. The callback cannot call another `World`, even outside a system and even on the calling thread: that call is `AccessConflict`. Outside a system the first error in chunk order becomes `last_status()`, with `last_error()` `"parallel_each <detail>"`, for example `"parallel_each cross-world"`. A nested `parallel_each` runs as one part inside the outer part, and its commands and emits join the outer part in chunk order. `state_hash()` does not change with `thread_count`.

`SystemContext::parallel_each` uses the same callable rules as `each`, including an optional leading `Entity` and `T*` as `Optional`. There is no `SystemContext::parallel_each_chunk`. A system calls `ctx.world().query<...>().parallel_each_chunk`. Excludes on that query are still the system's excludes.

- Queries cached by the sorted write/read/exclude id lists and the `Or` groups. Each group is sorted and made unique when the query ids are collected; the cache compares those bytes with `memcmp` and does not sort again on lookup. Group order is the order of the `Or` terms. Each entry stores the archetype ids that match and how many archetypes have already been considered. A later lookup appends only archetypes created since that count (ids are append-only). A steady-state lookup — the signature is cached and no archetype has been created — copies the match ids into caller storage and does not allocate. That copy is the iteration snapshot. The cache lock allows concurrent readers in one wave; structural changes wait until the wave's workers join. A relation term adds nothing to the key: it does not change which archetypes match, so `query<Position, RelationTo<A>>(x)` and `query<Position, RelationTo<B>>(y)` share the entry of `query<Position>()`.

## Systems

A system is a default-constructible type with:

```cpp
struct MovementSystem {
    static constexpr EPhase phase = EPhase::Update;          // default Update if omitted
    using Reads     = ecs::Reads<Velocity>;                // optional
    using Writes    = ecs::Writes<Position>;
    using Excludes  = ecs::Excludes<Disabled>;             // optional
    using DependsOn = ecs::DependsOn<InputSystem>;         // optional, other system types

    void update(SystemContext& ctx);
};
```

`SystemContext` gives `dt`, `world` (restricted), and `each` matching the declared access. Structural changes go through `ctx.create/destroy/add/remove` and are deferred.

`query().each` and `ctx.each` accept a callable whose first parameter is `Entity`, and one whose parameters are only the term values. The leading parameter is the entity when `std::remove_cvref_t` of it is `Entity`. `ctx.each` maps `T*` / `const T*` to `Optional<T>` / `Optional<const T>`.

### Enable

`set_system_enabled<T>(bool)` does not rebuild the schedule or change `SystemId`, waves, or conflict edges. A disabled system does not run; it still counts as finished for phase barriers and `DependsOn`. Outside a system the flag changes immediately. Inside a wave it is applied after the wave joins, in `SystemId` order, before playback, so the current wave still runs. `system_enabled<T>()` is false when `T` is not registered. `state_hash` does not include the flag.

Declared access is enforced while that system runs, on that `World` only. `const T` (and `get` / `singleton`) is allowed when `T` is in `Reads` or `Writes`. Mutable `T`, `get_mut`, `singleton_mut`, and `add` / `set` / `remove` (including singletons) require `Writes`. `Excludes` apply to `ctx.each` and to `ctx.world().query` / `count`. A listed type that is registered as a relation is a relation access in the same lists. A listed type that is registered as a message is a message access in the same lists. `add_relation` / `remove_relation` / `set_relation` require `Writes`. `has_relation`, `relation_target`, `get_relation`, `each_relation*`, `each_descendants`, and `each_ancestors` require `Reads` or `Writes`. `emit` requires `Writes`. `each_message` and `message_count` require `Reads` or `Writes`. A violation does not perform the access. The failure is stored on that system's slot. After the wave, `update()` returns `EStatus::AccessConflict`, `last_status()` is the same, and `last_error()` is `"<SystemName> write <Name>"` or `"<SystemName> read <Name>"`, using the component, relation, or message name. The check is runtime: `void update(SystemContext&)` type-erases the system, so the declared sets are not visible as a `static_assert` at the `each` call. `Excludes` is a filter, not an access, and is not by itself a conflict. A read of another world's relations stays allowed. A write of another world's relations stays `"<SystemName> cross-world"`.

`AccessConflict` stops the frame after the violating wave. Systems in that wave have already run, including siblings in the same wave. Their in-place writes are visible, their command buffers have been played, and that wave's observers have run. The rejected access itself did not happen. Later waves (later in the same phase and every later phase), OneFrame strip, and `frame++` are skipped.

A running system may not `each` or mutate another `World`, on the update thread or on a pool worker. `thread_count` does not change that. `each`, `get_mut`, `singleton_mut`, `create` / `destroy`, `add` / `set` / `remove`, singleton set/remove, `observer`, and `update` on another `World` do not write that world's command buffer, query-iteration counters (`query_depth_`), component storage, or observer queues. The failure is `EStatus::AccessConflict` on the running system's slot. `last_error()` is `"<SystemName> cross-world"`. `each` does not invoke the visitor. `get_mut` and `singleton_mut` return null. `create` returns `kNullEntity`. Read-only `count`, `get`, `has`, and `singleton` may still read. A singleton query still reports `IsSingleton` on that same slot and does not write the other world's `last_status()`. Deferring the foreign call is not used: a buffer on the other world races with that world's `update`, and a buffer on the caller would replay the other world's entities.

Registration:

```cpp
world.register_system<MovementSystem>();
```

EPhase defaults to `Update`. Systems with no `update` method fail to compile.

### Phases

- `Early`: input, spawning, and other structural setup.
- `Update`: main simulation logic.
- `Late`: presentation and output, rendering-like consumers, and cleanup.

All Early systems complete (including their observers) before any Update system; all Update before any Late. EPhase is a hard happens-before, stronger than `DependsOn`. A `DependsOn` edge from a Late system to an Early system is redundant and legal. A `DependsOn` from Early to Late is a cycle with the implicit phase edge and must error.

### Dependencies

`DependsOn<A, B>` means this system starts only after A and B have finished (and their observers for writes they produced have run).

The baked schedule:

1. Nodes = registered systems.
2. Implicit edges: every Early → every Update → every Late (actually: edges from each system to each system of the later phase — implemented as a barrier between phases, not an all-to-all edge set, but the happens-before is the same).
3. Explicit `DependsOn` edges.
4. Access conflicts (see parallel).
5. Kahn topological sort. Tie-break: lower `SystemId` first (`SystemId` is dense, assigned by sorting **system type names** lexicographically at `build()`).
6. If a cycle remains: `EStatus::CycleDetected`, `last_error()` lists the cycle as names: `"A -> B -> C -> A"`. Canonical form: start at the lexicographically smallest name on the cycle, then follow edges, wrapping back to that name. `update()` is refused until the graph is fixed (unregister/fix and `build()` again).

### Parallel execution

Within a phase, systems are grouped into **waves**. A wave is a set of systems that:

- have all deps satisfied,
- have **no access conflicts** with each other.

Conflict: two systems conflict if they share a component type or a relation type and at least one access is `Write` (including singleton write), or if they share a message type and one access is `Write` while the other is `Read`. Two writes of the same message type do not conflict. Exclude is not an access. Observers are not systems and are not schedule nodes. After a wave's command buffers are merged, structural observers (`OnAdded` / `OnRemoved`) run, then `OnModified` for components that wave actually wrote.

If two systems conflict and have **no** explicit `DependsOn` either way:

- Default (`strict_unspecified_conflicts == false`): insert a deterministic edge **lower SystemId → higher SystemId** (lower runs first).
- Strict: `build()` fails with `EStatus::AccessConflict`; `last_error()` names both systems and the component, relation, or message.

Parallelism: a wave may run on the worker pool. `thread_count == 1` still uses the same wave decomposition (tests compare 1 vs N).

Workers never allocate from a shared heap in a racing way for simulation data: each system gets a command buffer in thread-local state keyed by that `World`. A system of world A that calls world B uses B's slot (or B's immediate path), not A's buffer, excludes, modified set, or access sets. `parallel_each` uses this same pool. While a wave is running, the pool is busy and `parallel_each` stays on the system thread.

After each wave: merge command buffers in `SystemId` order, apply structural changes, fire structural observers (`OnAdded`/`OnRemoved`), then proceed.

Playback rewrites a pending id where a command names an entity: the target of `add`, `remove`, `destroy`, `set_enabled`, and `array_resize`, both ends of a relation, and the source of `clone`. For a type that declared entity offsets, playback also rewrites those fields inside a deferred `add`, `set`, `create_n`, `set_singleton`, or `add_relation` value or a `PrefabOverride` value, using the same pending map, after `parallel_each` has renumbered part-local ids in those fields. Recording notes only fields that hold a pending id, as offsets from the payload in a trailer after it (a count, then the offsets), and sets a flag in the command's padding; a value with only live or null ids records nothing. A live id in such a field is left unchanged. A pending id that maps to nothing in that buffer (its create was dropped, or another system's buffer recorded it) becomes the null entity. A type with no declared offsets is not scanned, and its bytes stay as written. Template bytes, `clone` component bytes, and anything written in place (`get_mut`, a mutable `each` term, `array_mut`, or `set` of a component the entity already has) are not rewritten by playback; a pending id written there keeps its bit pattern. Lookup reads one slot of a dense index of the ids this buffer issued for the current recording, keyed by the pending index minus that recording's base, and checks the generation against the buffer origin. Ids are issued densely and the buffer counts every create it records, so the base is the next pending index minus that count and the index is no larger than the creates recorded, which `max_entities` caps. The index is filled as creates play and its storage is reused on the next playback; a create recorded during the playback extends it. After playback, a pending id resolves through the world's table of realized ids (`resolve_pending`). That table spans buffers and frames and drops an id only when its entity is destroyed, so a pending id held across frames still resolves. Note, lookup, and removal are expected O(1). The table's existing vector holds a size header and two linear-probing regions of (key, value) pairs: one keyed by pending id, one keyed by real entity. Erase shifts the rest of the probe cluster back, so there are no tombstones and pairs with the same key stay in insertion order. The regions double when half full and, like a vector's capacity, never shrink, so a world that destroys and re-creates a batch every frame does not reallocate; the table holds 64 to 128 bytes per mapping at its peak live count until `reset` (the list it replaced held 16 to 32). A world that never issues a pending id allocates nothing for it and `World::Impl` does not grow. A pending id that was never realized is unchanged. When several recordings have issued the same pending id, lookup returns the oldest mapping; destroying that entity reveals the next one. `load` does not touch the table, `reset` clears it, and moving the world keeps it. `parallel_each` has already packed each part's ids into that one range. A dropped create leaves an empty slot. An id this buffer did not realize, including one recorded by another system's buffer, misses the slot: a command target is passed on unchanged, and a declared field becomes the null entity. `save` writes the stored bytes.

### SystemContext

```cpp
class SystemContext {
public:
    SystemContext(World& world, float dt);
    float dt() const;
    FrameIndex frame() const;
    World& world();          // structural ops deferred; get/has immediate on pre-wave snapshot.
                             // query()/count()/each() inherit this system's Excludes
                             // and are checked against this system's Reads/Writes.
    Entity create();
    EStatus create_n(std::uint32_t count, Entity* out);
    template <typename T, typename... Rest>
    EStatus create_n(std::uint32_t count, Entity* out, const T&, const Rest&...);
    Entity clone(Entity);
    EStatus destroy(Entity);
    EStatus add<T>(Entity, const T& = {});
    EStatus add<T, U, Rest...>(Entity, const T&, const U&, const Rest&...);
    EStatus remove<Ts...>(Entity);
    EStatus emit<T>(const T& = {});
    EStatus array_resize<T>(Entity, std::uint32_t count);
    std::uint32_t array_count<T>(Entity) const;
    std::span<const T> array<T>(Entity) const;
    std::span<T> array_mut<T>(Entity);
    std::uint32_t message_count<T>() const;
    template <typename T, typename Fn>
    void each_message(Fn&&) const;
    template <typename Event, typename Fn>
    Result<EntityObserverId> observe(Entity, Fn&&);
    EStatus unobserve(EntityObserverId);
    template <typename Fn>
    void each(Fn&&);         // declared Reads/Writes/Excludes; Entity parameter optional
    template <typename Fn>
    void parallel_each(Fn&&); // same callable rules as each; chunks may run on the world pool
};
```

Reads see the world **after** previous waves' command playback, **not** writes from sibling systems in the same wave (they do not share writable overlapping data).

## Observers

```cpp
struct OnAdded<T> {};
struct OnModified<T> {};
struct OnRemoved<T> {};

world.observer<OnAdded<Health>>([](Entity e, const Health& h) { /* ... */ });
world.observer<OnModified<Health>>(/* [](Entity, const Health&) */);
world.observer<OnRemoved<Health>>(/* [](Entity, const Health&) */);
```

An observer is a callable registered with `World::observer<Event>` and invoked as `void(Entity, const T&)`. `observer` returns `Result<ObserverId>`. Index 0 is null (`kNullObserver`). `remove_observer` returns `NotFound` for a null, unknown, or stale id. Outside a system, including during a drain, removal is immediate: the callback that removes itself finishes, and an id removed before its turn in that entity's `(index, generation)` snapshot is skipped. An observer registered during the callback does not run for that entity. Inside `update`, the id is recorded on that system and applied on the main thread after the wave joins, in `SystemId` order, before playback and observers. A second apply of an id already removed does not fail `update()`.

Rules:

- `OnAdded`: after the structural add is applied, before the next wave. Payload is the new component (stored in a blob aligned to at least `max(16, alignof(T))`, so `alignas(32)` / `alignas(64)` types are safe).
- `OnRemoved`: after remove is applied; payload is the last value. Entity is still `alive` during `OnRemoved` unless the trigger was `destroy` — then the entity is alive for the callback (generation not yet bumped from the observer's point of view: **decision: entity is still alive in OnRemoved; generation bumps after all OnRemoved for that destroy**). Destroy of an entity fires `OnRemoved` for every component it had, `ComponentTypeId` ascending.
- `OnModified`: after the producing system/wave, before the next wave. Payload is the new value.
- Observer callbacks are **serial**, in the order `observer()` was called. That order is part of the API sequence and therefore deterministic.
- Observers must not register new systems. They may enqueue structural commands (deferred).
- Recursive storms: an observer that adds a component fires nested `OnAdded` after the current observer list of this event type finishes, still in the same wave drain, with a loop ceiling (default 1'000'000) → `Internal` if exceeded.

### Per-entity observers

```cpp
Result<EntityObserverId> id = world.observe<OnAdded<Health>>(entity, [](Entity e, const Health& h) {});
world.unobserve(id.value());
```

`observe<Event>(entity, fn)` watches one entity for one component event. `Event` is `OnAdded<T>`, `OnModified<T>`, or `OnRemoved<T>`. Relation events and array events are rejected at compile time. `T` is trivially copyable and trivially destructible, the same as a type-wide observer. The callback is `void(Entity, const T&)`. `SystemContext` forwards `observe` and `unobserve`.

`EntityObserverId` is its own handle (`EntityObserverId.hpp`). Index 0 is null (`kNullEntityObserver`). It is not an `ObserverId`: `remove_observer` does not name a watch, and `unobserve` does not name a type-wide observer.

`unobserve` returns `NotFound` for a null, unknown, or stale id, and `AccessConflict` when a running system calls it on another world. `observe` returns `InvalidEntity` for a null, dead, stale, or doomed entity, `InvalidComponent` when `T` is not registered, `IsSingleton` for a singleton, and `AccessConflict` for another world while a system is running. Every failure destroys the callable. A cross-world call does not register the watch.

For one queued event the type-wide observers of that component and kind run first, in `observer()` order, then the watches of that entity, in activation order. A type-wide observer registered after a watch still runs before it. Every callback runs inside a drain, so `observe` and `unobserve` there are commands. A watch registered during a callback does not run for the event being delivered. `unobserve` during a callback marks the watch at once, so the running watch and any later watch it names are skipped for the rest of that delivery; the slot and callable are freed when the command plays. A second `unobserve` of the same id before that is `NotFound`.

Inside `update`, `each`, `parallel_each`, or a callback, `observe` returns the watch's real id at once and records its activation. The id stays valid after playback. Ids taken by systems or parts running in parallel come from a shared lock, so their numbers can differ with `thread_count`; activation order, callback order, and `state_hash()` do not. `observe` of a pending entity id is remapped like any other command entity. If that entity is dead, still pending, or doomed when the command plays, the callable is destroyed and the id is `NotFound`. `unobserve` of a recorded id frees it when its command plays, or at once outside a buffer.

Each playback first registers whatever internal observers the watches recorded since the last playback need (see below), so every event that playback queues reaches a watch that the same step recorded, before or after the command that caused the event, whether or not a type-wide observer also exists. An `OnModified` watch recorded in a buffer is the exception and starts with the next drain: in-place writes (`get_mut`, `each`, spans) are marked while the system runs, before any playback, and are only marked at all when some `OnModified<T>` observer exists. Skipping the whole step keeps the watch's behaviour the same with or without a type-wide observer. A direct `observe` outside a buffer is live at once and sees marks already pending, as a type-wide observer registered then would.

A watch rides on the type-wide observer list. Each (kind, component) with at least one watch, live or recorded, owns one internal observer whose callback looks up the entity's watches. `has_kind`, `queue_event`, and `fire` are unchanged and a world without watches runs the same code as before. That internal observer counts as one observer of its kind, so `OnModified` recording, destroy `OnRemoved`, `query` change tracking, and the OneFrame strip turn on for that component type, and every entity's events of that kind and type are queued and count toward the 1'000'000 drain ceiling, exactly as for one type-wide observer. Callbacks run only for the watched entity. The internal observer is removed with the last watch of its (kind, component). It takes an `ObserverId` slot, so `observer()` ids after a watch differ from a world without one.

Destroy removes every watch of that entity after its `OnRemoved` callbacks. The entity is alive during those callbacks. A destroy that records no `OnRemoved` drops the watches before the generation bump. A stale handle, including one whose slot index is later reused, does not fire and `unobserve` returns `NotFound`.

`set_enabled` does not fire a watch. `get_mut` and in-place `set` on a disabled row still fire `OnModified` when the kind is active. OneFrame strip fires an `OnRemoved` watch and leaves it in place, because the entity is not destroyed. `clone` and prefab `instantiate` do not copy watches; the new entities start without them. Move of a `World` keeps its watches. Move-assign drops the destination's watches before taking the source. `reset` drops watches and their internal observers and keeps type-wide observers.

Observers are not saved, and `load` leaves watches alone. A watch lives only on a live entity, and `load` never replaces one: `RestoreIds` refuses an occupied slot with `AlreadyExists`, and `Append` creates new entities. A restored entity that reuses a destroyed watched handle is not watched, because destroy already dropped that watch.

The watch table sits in `Impl::extras_`, one lazily created block shared with the name table, so `Impl` keeps its size. A world that never calls `observe` or `set_name` leaves it null. The pointer is atomic because a parallel `observe` can create it while another part reads names.

## Command buffer

During `update()`, `create` / `destroy` / `add` / `remove` / singleton set-remove / `clone` / `create_n` / `set_enabled` are recorded, not applied immediately (except `set` on an **existing** component may apply in-place and mark modified — it is not structural). `set_enabled` is not an archetype move. It is recorded because every concurrent query reads the bit, and the scheduler has no separate enable access. `add<T, U, Rest...>` and `remove<Ts...>` record one command for the whole pack. A one-type call records the same single-component command as before. `create_n` records one command for the whole batch. `clone` records one command.

Playback order: system `SystemId` ascending, then recorded order within that system. Tests cover: add+remove same component same frame; destroy then use; double-add.

Outside `update()`, structural ops apply immediately and fire observers immediately, except during `Query::each` / `query_each`. Changes recorded there (including from a nested `each` on the same `World`) flush when the outermost iteration returns, in recorded order, and observers drain after that flush. `count()`, `has`, `get`, and other reads during the iteration see the world from before those deferred commands. In-place `set` of an existing component still applies immediately and is not structural. The buffer belongs to that `World`; it is not a process-wide thread-local slot.

Playback still runs every recorded command. `last_status()` / `last_error()` report the first command that did not return `Ok`. `last_error()` is the enumerator name (`"InvalidEntity"`). Example: `destroy(e)` then `add<Q>(e)` inside `each` both return `Ok` while deferred; after the flush `e` is dead, `Q` was not added, and `last_status()` is `InvalidEntity`.

`add_relation` / `remove_relation` are recorded the same way as `add` / `remove`. Playback remaps pending entities on both ends. A relation command does not run until playback, so a later `destroy` in the same buffer still sees the pair and applies cleanup then. Relation observers run when the pair is applied, before the wave's component-observer drain. Structural calls made from a relation observer during `update` are recorded on the observer command buffer and play in that drain.

## Relationships

A relation is a pair `(source, R, target)`: both ends are entities, `R` is a trivially copyable and trivially destructible type. The pair is not an archetype column. `each`, component `add` / `remove`, and the OneFrame strip do not consult relation storage. The storage is allocated on the first `register_relation`. A world that never registers one keeps a null store.

```cpp
enum class ERelationCleanup : std::uint8_t {
    RemoveLink = 0,    // destroying the target drops pairs that point at it
    DestroySource = 1, // destroying the target destroys each source (ChildOf)
};

enum class ERelationFlags : std::uint8_t {
    None = 0,
    Exclusive = 1 << 0, // at most one target per source
};

template <typename T>
struct RelationTraits {
    static constexpr const char* name();
    static constexpr ERelationCleanup cleanup();
    static constexpr ERelationFlags flags();
};
```

```cpp
ECS_RELATION(Likes);       // RemoveLink, not exclusive
ECS_RELATION_CHILD(ChildOf); // Exclusive and DestroySource
ECS_RELATION_EX(Type, ecs::ERelationCleanup::RemoveLink, ecs::ERelationFlags::None);
```

The macro specializes `RelationTraits` and `static_assert`s trivial copy and destruction. It does not register the type.

```cpp
world.register_relation<ChildOf>(); // before build(); after build → WorldNotBuilt
world.add_relation<ChildOf>(child, parent);
world.add_relation<Weight>(source, target, Weight{2});
world.set_relation<Weight>(source, target, Weight{3});
const Weight* payload = world.get_relation<Weight>(source, target);
world.remove_relation<ChildOf>(child, parent);
bool linked = world.has_relation<ChildOf>(child, parent);
Entity parent_of = world.relation_target<ChildOf>(child); // lowest target, or null
world.each_relation<ChildOf>([](Entity source, Entity target) {});
world.each_relation_to<ChildOf>(parent, [](Entity source) {});
world.each_relation_from<ChildOf>(child, [](Entity target) {});
world.each_descendants<ChildOf>(parent, [](Entity child) {});
world.each_ancestors<ChildOf>(child, [](Entity parent) {});
```

`register_relation` assigns dense ids at `build()` by sorting relation names lexicographically. Those ids are not `ComponentTypeId`s and do not shift component ids. Duplicate type or duplicate name → `DuplicateRegistration`. The name `"UNREGISTERED"` → `InvalidComponent`. Cap is 65535 types.

The relation type is the payload. An empty type (`std::is_empty_v<R>`) stores no per-pair bytes. A non-empty type stores `sizeof(R)` bytes aligned to `alignof(R)` on the outgoing link. `add_relation<R>(source, target)` zero-initializes that payload. `add_relation<R>(source, target, payload)` copies it. A duplicate pair is still `AlreadyExists` and does not change the stored payload. `get_relation<R>` returns null when the pair is missing. For an empty type that exists, it returns the same shared empty value `get` uses for a tag. `set_relation` writes in place, like `set` of an existing component: it is not recorded on the command buffer. A missing pair is `NotFound`. Setting an empty type that exists is `Ok` and does not fire observers or set `Changed`. A sized `set_relation` marks `Changed` when that type is tracked and fires `OnRelationModified`. Prefab links still store only the pair; `instantiate` zero-initializes a payload type.

Rules:

- Both ends must be alive. Null or stale → `InvalidEntity`. A source may link to itself. `each_relation_from` and `each_relation_to` both report that pair: the target walk includes the source when source and target are the same entity.
- Pairs and walks are ordered by `Entity` (`operator<`): source, then target. `each_relation_to` walks sources in that order. `query<RelationTo<R>>(target)` is that walk with the query filters applied; `query<RelationAny<R>>()` visits each source of R once. See Queries. `relation_target` returns the first target, or `kNullEntity`. `each_descendants<R>` is a breadth-first walk of `each_relation_to`, not including the root, in that same order at each level. `each_ancestors<R>` walks outgoing targets the same way. Both snapshot the visit list before any callback, skip an entity that is not alive, and skip an index already seen, so a cycle does not loop and a callback that destroys a later node does not invalidate the walk. A destroyed or null root visits nothing. The walk works for any relation type. It is the hierarchy walk for an exclusive `DestroySource` relation such as `ChildOf`. These walks do not read the enabled bit, the same as `get` and `has`: a disabled source, target, or node is visited. Filter with `query<RelationTo<R>>` or `query<RelationAny<R>>`, which skip a disabled source unless the query passes `IncludeDisabled`.
- A duplicate pair → `AlreadyExists`.
- `Exclusive`: a second target replaces the first. The old pair is removed, then the new pair is inserted.
- `add_relation` / `remove_relation` / the matching `SystemContext` methods defer inside `update` and inside `query().each`, like structural component edits. `set_relation` / `get_relation` / `each_descendants` / `each_ancestors` follow the same `Reads` / `Writes` rules as the other relation accessors (`set_relation` requires `Writes`). `set_relation` applies immediately. In-wave reads see the pre-wave graph. Playback merges buffers in `SystemId` order. A relation listed in `Reads` or `Writes` is a scheduler access in the same sorted set as component accesses. Relation ids stay in their own registry and are stored above every component id, so the two spaces cannot alias and component `add` / `remove` does not grow a relation branch. A shared relation with a write on one side inserts the same edge as a component: lower `SystemId` first, or `AccessConflict` when `strict_unspecified_conflicts` is set. Disjoint relations may share a wave. A wave whose systems declare only relation access runs on the pool. `Reads` are enforced, same as component reads. Two systems may record commands for one relation in one wave only when they do not conflict.
- A running system that mutates relations on another `World` gets `AccessConflict` (`"<SystemName> cross-world"`) and does not write the other store. Reads (`has_relation`, `relation_target`, `get_relation`, `each_relation*`, `each_descendants`, `each_ancestors`) may read another world. `each_relation_added` and `each_relation_changed` on another world turn that world's flag on immediately and do not keep a pointer to its store.

Cleanup runs when `destroy` is applied (immediately, or when a deferred destroy plays). It runs even when the entity has no component `OnRemoved` observers.

1. Build the destroy set with an explicit heap worklist, not C stack recursion. Membership in that set is O(1) in the entity index. Snapshot sources of each `DestroySource` relation whose target is the dying entity, ordered by relation id, then source `Entity`. The walk is depth-first. A cycle does not loop: an entity already in the set is skipped, then its pairs are still removed when that entity is finished.
2. Remove every remaining pair that touches the entity, relation id ascending. Outgoing pairs (this entity is source) come before incoming pairs. Within a direction, the other end is `Entity` ascending. Each removal can fire `OnRelationRemoved`. `add_relation` whose source or target is in the destroy set returns `InvalidEntity` and does not insert, so an `OnRelationRemoved` callback cannot put the pair back. Destroy does not return before the unlink and the component removal have both finished.
3. Then the existing component `OnRemoved` path runs, in the same depth-first order (dependents before the entity that reached them). The entity is still alive through relation callbacks and component `OnRemoved`. The generation bumps after those callbacks, as for component destroy.

A direction stores a bucket only for an entity that currently has a link on that side. The entity index selects a page (64 slots) and then a slot in that page, both in O(1). A page is allocated on the first link in that range. When its live-link count returns to zero, the page is released, except one empty page kept on that direction and reused for the next range that needs a page. The page-index vector is kept, so the next add at an index already touched does not grow that index again. One empty bucket is kept the same way and reused for the next entity that needs a bucket. Parking releases link storage and the slot table only when either capacity is above 64 entries. A bucket at or below that size keeps the capacity it warmed up to, so a later add of those links does not allocate. A larger bucket is parked at 64. A hub's full table is not left behind after the last link of that entity is removed. Further empty pages and buckets are freed. When no buckets remain and the bucket vector's capacity is greater than one, that capacity is released. After every link is removed, a direction retains the page-index vector, at most one page, and at most one bucket whose link storage and slot table are capped at 64 entries. Each bucket is a dense vector of links plus an open-addressed table from the other end's entity index to the slot. The table is sized to that entity's degree, not to the world and not to targets that have been removed. It doubles when the live degree no longer fits at half load. When no empty slot remains but the live links still fit, it is rebuilt at the same size, so tombstones do not enlarge it. `has`, `add`, and `remove` find the bucket in O(1) and the link slot in expected O(1). Erase is swap-remove through the back-index, O(1) once the slot is known. Adding N targets on one source is O(N). Destroy sorts the pairs it will drop, so a fan-out, a hub, or a chain of N is O(N log N) for that snapshot and O(N) for the unlinks. The unlink uses the slot table; it does not scan the bucket. Iteration order is entity index, then `Entity` order inside the bucket. It does not follow hash order or pointer addresses.

After step 2 the entity id is not stored on any pair. A recycled index does not see the previous generation's links.

Observers:

```cpp
world.observer<OnRelationAdded<ChildOf>>([](Entity source, Entity target) {});
world.observer<OnRelationRemoved<ChildOf>>([](Entity source, Entity target) {});
world.observer<OnRelationModified<ChildOf>>([](Entity source, Entity target) {});
```

`OnRelationAdded` fires for a new pair. An exclusive replace fires `OnRelationRemoved` for the old target, then `OnRelationModified` for the new target (not a second `OnRelationAdded`). A sized `set_relation` fires `OnRelationModified` for that pair. Inside a running system the event waits in that system's record and fires after the wave, in `SystemId` order, after that system's commands play back; systems in one wave can write different relations without running observers concurrently. Callbacks run in `observer()` order, same as component observers, and may enqueue structural commands. They must not register systems. Re-adding a pair whose source or target is already in the destroy set fails with `InvalidEntity`. Nested relation callbacks are queued and drained on a heap loop, the same way component observers are, so the C stack does not grow with the callback chain. The queue is FIFO and the drain is breadth-first: a callback that adds another pair appends that callback, and it runs after the current batch, not inside the caller. A callback can therefore run after an earlier callback in the same drain destroyed one of its endpoints. The callback is still invoked. Observers check `alive` before using an endpoint. The outermost `add_relation`, `remove_relation`, or `destroy` returns only after that drain finishes. The 1'000'000 ceiling counts drained callbacks, not pairs removed. When it is hit, further callbacks are skipped and that outermost call returns `Internal`. A nested call does not clear that failure. Destroy still unlinks every pair and removes the entity before it returns, including when the result is `Internal`. A fan-out larger than 1'000'000 pairs and with no observer storm returns `Ok`.

Changed / Added:

Relation pairs are not archetype rows, so `query<Added<R>>` / `query<Changed<R>>` do not iterate them and the archetype mark bits are not allocated for `R`. The same interest list is used. Instantiating `Added<R>`, `Changed<R>`, `each_relation_added<R>`, or `each_relation_changed<R>` records interest. `build()` copies that onto the relation type. A later `each_relation_added<R>` / `each_relation_changed<R>` turns the flag on if `build()` already ran. A call turns the flag on immediately, including a call from a system and a call on another world. The flag is one byte stored with a relaxed atomic, so two readers in one wave do not race. The wave join happens before playback, so a pair applied after that call is marked. Pairs added or exclusively replaced after the flag is on are marked; earlier pairs are not reconstructed.

- `each_relation_added<R>` walks pairs inserted since the last successful clear, source then target, skipping a pair that has since been removed.
- `each_relation_changed<R>` walks exclusive replaces and sized `set_relation` writes the same way (the current pair). The insert path sets `Added` only. The replace path and a sized payload write set `Changed` only.
- Both clear once at the end of a successful `update`, on the caller, after the OneFrame strip, and only when a relation store exists. A failed `update` leaves the marks, same as column marks. The clear is a null check on the store; it is not inside the OneFrame strip or the row loop.

## Prefabs

A prefab is a template graph stored beside archetypes. It is allocated on the first `create_prefab`. `each`, component `add` / `remove`, and the OneFrame strip do not read it. Definitions are not part of `state_hash`. Graph and node indices stop at 2^20. `create_prefab` / `prefab_add_node` return `CapacityExceeded` at that index (`create_prefab` returns a null id and sets `last_status`). Load rejects a larger index as `CorruptData`. The same constant is used on create and on load so `save` cannot emit an index `load` will refuse, and so a blob cannot resize the store from an untrusted index.

```cpp
PrefabId root = world.create_prefab();          // node 0 of a new graph
Result<PrefabId> child = world.prefab_add_node(root);
world.prefab_set<Position>(root, position);     // requires build(); component must be registered
world.prefab_relate<ChildOf>(child.value(), root); // both nodes, same graph
Entity copy = world.instantiate(root);          // returns the clone of that node
Entity roots[8];
world.instantiate_n(root, 8, roots);
Result<PrefabId> derived = world.derive_prefab(root); // flattened copy, no base id
Result<PrefabId> derived_child = world.prefab_node(derived.value(), 1);
world.prefab_remove<Velocity>(derived_child.value()); // subtract
world.prefab_set<Position>(derived_child.value(), other); // then add or replace
Entity patched = world.instantiate(derived.value(), PrefabOverride<Position>{derived.value(), once});
```

`derive_prefab(base)` copies that graph and returns the new root. The copy is resolved at the call: every node, its component bytes, and its relations are duplicated, and each relation target is the matching new node. The new graph stores no base id. A later edit of the source does not change the copy, and an edit of the copy does not change the source. `derive_prefab` of a copy copies that copy again. Destroying the source leaves the copy alive; destroying the copy leaves the source alive.

A live link was the other model. It would store a base id and apply the derivative's overrides at `instantiate`, so a later edit of the base would appear in every derivative. That needs a cycle check (`CycleDetected` when the base chain loops), a rule for `destroy_prefab` of a base that still has derivatives (refuse with a status, or flatten those derivatives first), and a new field in the prefab section of the blob. Versions 1 through 4 have no such field. The copy has none of those problems: a cycle cannot be stored, so `derive_prefab` does not return `CycleDetected`; `destroy_prefab` does not look for derivatives; and a derived graph is saved as an ordinary graph. Old blobs load unchanged. The cost is that base edits do not propagate. A caller that wants those edits derives again.

`prefab_node(member, ordinal)` returns the node at that position in the member's graph. Ordinal 0 is the root, then `prefab_add_node` order, the same order `instantiate` clones. It is how a caller names a node of the copy. `prefab_remove<T>` on that node drops an inherited component. `prefab_set<T>` after that writes the component back, or adds a component the node did not have. A `prefab_set` of a component the node already has replaces the bytes. Subtract, then add: a remove followed by a set of the same type leaves the set value; a remove that is not followed by a set leaves the component absent. `prefab_add_node` and `prefab_relate` add structure the source does not have. A node cannot be deleted. `derive_prefab` and `prefab_node` do not require `build()`. A null or stale id, or an ordinal past the end, is `NotFound`. The copy uses the same 2^20 index bound. If the new graph would not fit, `derive_prefab` returns `CapacityExceeded` and leaves the store unchanged. A running system that calls either on another world gets `AccessConflict`. Both calls are immediate inside `update` and `query().each`, the same as `create_prefab` and `prefab_set`.

`PrefabOverride<T>{node, value}` changes one component for that `instantiate` or `instantiate_n` and does not write the template. `node` must be a live node of the instantiated graph. The value replaces that component, or adds it when the node does not have it. The arguments apply in order; the last one for a given node and type wins. The merged list is still applied in `ComponentTypeId` order, as one add per component, so `OnAdded` sees the override value. A removal stays on the stored graph (`prefab_remove`); an override argument does not remove. An unknown type is `InvalidComponent`. A singleton is `IsSingleton`. A node from another graph, or a null or stale node, is `NotFound`. A size that does not match the registered component is `InvalidComponent`. Every override is checked at the call, so a refusal creates no entity and records no command, and `last_status()` names it. `instantiate_n` applies the same overrides to every copy. `T` must be trivially copyable and trivially destructible, the same as a component.

`instantiate` clones every node in the graph. Creation order is node order (the root is first, then `prefab_add_node` order). Components are applied in `ComponentTypeId` order, then relations in relation-id order. Dynamic arrays start empty, including when an override adds or replaces a component. The returned entity is the clone of the `PrefabId` that was passed, which is the root when that id is the root. Every instantiated entity is enabled. `DestroySource` links such as `ChildOf` are real relations on the clones, so destroying the parent destroys the children. Override bytes of a type with declared entity offsets are remapped at playback the same way as a deferred `add` (see the command-buffer playback rules). A type with no declared offsets, and every template value, is copied raw.

Inside `update` and `query().each`, `instantiate` / `instantiate_n`, with or without overrides, are command-buffer commands. The override bytes are copied into the command at the call. Playback reads the template as it is then and applies those captured bytes on top, so a `prefab_set` that ran before playback is visible and the override still wins. The caller receives pending entity ids for the requested node of each copy and may `add` to those ids in the same buffer. Child entities are created at playback and are not pending ids. Playback order is the command order, so ids match a single-threaded `instantiate` sequence. Two systems may instantiate in one wave; buffers merge in `SystemId` order. `derive_prefab` and `prefab_node` are not commands. Prefab definitions, copies, and per-call overrides are not part of `state_hash`. An instantiated entity contributes its component bytes the same way any other entity does. Empty dynamic arrays add nothing to the hash.

A null or stale `PrefabId` is `NotFound` (`instantiate` returns `kNullEntity`). A running system that instantiates into another `World` gets `AccessConflict` and does not create entities. `prefab_set` / `prefab_relate` require a built world. `prefab_relate` requires the relation type to be registered.

`destroy_prefab` destroys the whole graph that contains the id. Every node in that graph becomes stale. A second destroy, or a null or stale id, returns `NotFound`. Entities already instantiated from the graph stay, and `state_hash()` does not change. `destroy_prefab` does not require `build()`. `prefab_remove<T>` drops that component from that one node and leaves the other nodes, the other components, and the node's relations. A missing component, a missing node, or a world with no prefab store returns `NotFound`. Before `build()` it returns `WorldNotBuilt`. An unregistered type is `InvalidComponent`. A singleton is `IsSingleton`. A running system that calls `destroy_prefab` or `prefab_remove` on another world gets `AccessConflict` and does not change the template.

## Serialization

`save` / `load` copy a built world to a host-endian byte blob. No third-party format library. Worlds that never save or load do not touch `each` / `add` / `remove` / OneFrame. `save` and `load` during `update` or `query().each`, and `load` from a running system on another world, return `AccessConflict` and do not mutate.

```cpp
struct ComponentSerializer {
    EStatus (*write)(const void* src, std::byte* dst, std::uint32_t capacity,
                     std::uint32_t* written, void* user) = nullptr;
    EStatus (*read)(const std::byte* src, std::uint32_t size, void* dst,
                    std::uint32_t* consumed, void* user) = nullptr;
    void* user = nullptr;
};

struct SaveSelection {
    const Entity* entities = nullptr;          // null = every live entity
    std::uint32_t entity_count = 0;
    const char* const* components = nullptr;   // null = every registered component
    std::uint32_t component_count = 0;
    bool singletons = true;
    bool relations = true;
};

Result<std::vector<std::byte>> save(const SaveSelection& selection = {}) const;
EStatus load(std::span<const std::byte> bytes, ELoadMode mode = ELoadMode::RestoreIds);
template <typename T>
EStatus set_serializer(const ComponentSerializer& serializer);
template <typename T, typename... Members>
EStatus set_entity_offsets(Members T::*... fields);
template <typename T>
EStatus set_entity_offsets(const std::uint32_t* offsets, std::uint32_t count);
```

`set_serializer<T>` binds a pair of callbacks to that component. A null `write` / `read` means the raw stored size: 0 bytes for an empty component, `sizeof(T)` otherwise. A blob written when that empty component was still stored as one byte (the size of an empty class) is accepted, and that byte is ignored. Any other length is `CorruptData`. A custom `write` for an empty component, whether the value is on an entity or is a singleton, receives the same address as `get<T>()` or `singleton<T>()`. A custom `write` that needs a larger buffer returns `CapacityExceeded` and sets `*written` to the size required; `save` retries once. `read` must set `*consumed` to the field size. The callbacks are not part of `state_hash`.

Blob layout, little-endian integers packed with `memcpy` (no unaligned typed loads). Version 1 is the original layout. Version 2 adds a payload after each relation pair. Version 3 is that version-2 relation layout plus one `u8` after each entity's components (`1` enabled, `0` disabled), including enabled entities in that blob. `save` writes version 3 when any saved entity is disabled. Otherwise it writes version 1 when every saved pair has an empty payload, and version 2 otherwise. A subset that does not include a disabled entity stays version 1 or 2. Version 4 is version 3 plus a dynamic-array trailer after the prefab graphs, written only when a saved entity has array bytes and no saved entity has a name; it carries the enabled byte for every entity. Version 5 is that version-4 layout, including an array trailer whose count may be 0, plus a name trailer, written only when a saved entity has a name. `load` accepts versions 1 through 5. Versions 1 and 2 load as all enabled. Versions 1, 2, and 3 leave arrays absent. Versions 1 through 4 leave names absent.

- `u32` magic `0x31534345` (`'ECS1'`), `u32` version `1` through `5`, `u32` flags (bit 0 = full pool image).
- Counts: component directory, pool slots, free-list entries, live entities, singletons, relations, prefab graphs.
- Directory, sorted by component name: `u16` name length, name bytes, `u32` size, `u32` align, `u8` flags.
- Pool image when bit 0 is set: `u32` next index, then each slot `u32` index, `u32` generation, `u8` alive, then the free list from bottom to top.
- Live entities in index order: index, generation, component count, then directory index, byte count, bytes. Components are in `ComponentTypeId` order. Versions 3, 4, and 5 then write `u8` enabled (`1` or `0`).
- Singletons in component-id order, same byte framing.
- Relations in relation-id order, then source, then target: name, source index, source generation, target index, target generation. Versions 2, 3, 4, and 5 then write `u32` payload size and that many bytes, including a size of 0. A version-1 pair has no payload field; `load` zero-initializes a registered payload. A version-2 or version-3 size of 0 into a payload type also zero-initializes. A size that does not match a registered non-zero payload size is `CorruptData`. Extra bytes on an empty registered type are ignored.
- Prefab graphs follow the relations. Each graph is an index, a generation, and its nodes in instantiation order. A node stores its index, generation, component bytes (directory index, size, bytes), and relations (relation name, target node index). `prefab_count` is 0 when the world has no prefab. A short prefab section returns `CorruptData`. Prefab definitions are not part of `state_hash`.
- Versions 4 and 5 then write `u32` entity-array count, and for each, in array-id order then entity index: `u16` name length, name, `u32` index, `u32` generation, `u32` element count, `u32` byte count, bytes. A subset save includes arrays only for entities in the subset. A duplicate `(entity, name)` or a byte count that is not `count * stride` is `CorruptData`. An unknown array name is `InvalidComponent`. Version 5 writes this trailer even when the count is 0.
- Version 5 then writes `u32` name count, and for each, in increasing entity-index order: `u16` byte length, that many bytes, `u32` index, `u32` generation. Length is 1 through `kMaxEntityName`. Records out of index order are `CorruptData`. A subset save includes only names of saved entities. A duplicate string, two names for one entity, a name whose entity is not in the blob, or a length outside that range is `CorruptData`. A name that already belongs to a live entity, in `RestoreIds` or `Append`, is `AlreadyExists` before any mutation, and the world is unchanged. `Append` assigns the name on the remapped entity. A failed `load` leaves names as they were. `set_name` during `load` is not recorded on a command buffer.

`ELoadMode::RestoreIds` places saved entities at their index and generation. The destination slots must be free; overlap is `AlreadyExists` and the world is unchanged. A full save into an empty world with the same `max_entities` and the same registered names restores the pool, including the free-list order, so `state_hash()` matches and later `create()` recycles in the same order. `ELoadMode::Append` allocates fresh entities in saved index order and remaps relation targets. `set_entity_offsets<T>` names the `Entity` fields of a component, a relation payload, or a dynamic-array element. The member-pointer overload requires `T` to be standard-layout and each member to be `Entity`. The pointer-and-count overload accepts byte offsets (`offsetof` or a nested field). Each offset must be aligned to `alignof(Entity)`, lie entirely inside the stored size, and not overlap another declared field. A type holds at most 16 declared fields; a longer list is `CapacityExceeded`. A bad list is `InvalidComponent` and leaves any earlier declaration for that type unchanged. A second valid call replaces the list. The declaration is not written into the blob, so `save` bytes match a world that never declared offsets, and version 1 and version 2 blobs keep loading. `RestoreIds` leaves those fields unchanged. `Append` remaps each declared field after `read` (or after the raw copy) through the same old-index map used for relation endpoints: a null handle stays null, and a handle whose index is missing from the blob or whose generation does not match the saved entity at that index becomes null. An undeclared type is not scanned. Prefab template values in the blob are remapped the same way before the graph is imported. Dynamic-array elements are remapped one element at a time on `Append`. `clone` copies `Entity` fields as raw bytes and does not remap them. Prefab template values are copied raw. A deferred `add`, `set`, `create_n`, `set_singleton`, or `add_relation` value, and a `PrefabOverride` of a type with declared offsets, remap those fields at playback.

Unknown component, relation, or array names return `InvalidComponent`. A short buffer, bad magic, a version other than 1 through 5, inconsistent count, or a default field whose byte count is not the stored size returns `CorruptData`. A failed `load` restores array bytes and names with the pool image. `load` leaves per-entity watches alone. On success, array observers that the apply queued run before the function returns. The stored size is 0 for an empty component and `sizeof(T)` otherwise. The one-byte empty-class encoding described above is the only extra length that still loads. Every count is bounded by the bytes still unread before any allocation from that count. Duplicate entities, two directory entries that resolve to the same component id, a repeated directory index in one record, a repeated singleton directory index, slot generations that do not match the entity records, relation endpoints, and duplicate pairs are checked with tables indexed by entity index (relation-pair duplicates are a sort of those keys) before the pool is written. Those checks return `CorruptData`. `load` clears `current_commands_` for the duration of the call and restores it afterward, so a `load` inside a system or an observer runs immediately instead of being recorded on the command buffer. Component and relation observer callbacks are not invoked while `load` is applying the blob. They stay queued. On failure the queues are truncated back to the sizes they had when that `load` began, so a nested `load` does not drop callbacks the outer drain still has to deliver, and a failed `load` adds no observer effects of its own. On success the queued component callbacks run, then the queued relation callbacks, and the outermost `load` returns after that drain. If a later apply still fails, `load` undoes relations, singletons, placed entities, and prefabs in reverse order, then restores the pool image (next index, free list, generations, occupied slots). The next `create()` returns the same index and generation, and `state_hash()`, `living_count()`, relations, singletons, and prefab ids match the pre-load world. Entity and relation lookups inside `load` are index-keyed. Applying the blob then uses the same `add` and `add_relation` path as a live world, so a large load has that cost, which is superlinear at 1'000'000 entities. It is not a separate quadratic scan of the saved entity list.

`save` with a non-null `entities` pointer is a subset: no pool image, entities written in index order, relations kept only when both ends are in the subset. A null `entities` pointer is the full save even when `entity_count` is 0.

## Registration ergonomics

Layer 1 — always available, used by all unit tests:

```cpp
world.register_component<Position>();
world.register_system<MovementSystem>();
world.build();
```

Layer 2 — macros (zero extra tools):

```cpp
ECS_COMPONENT(Position);

struct MovementSystem {
    ECS_SYSTEM(MovementSystem, ecs::EPhase::Update);
    using Reads     = ecs::Reads<Velocity>;
    using Writes    = ecs::Writes<Position>;
    using DependsOn = ecs::DependsOn<InputSystem>;
    void update(ecs::SystemContext& ctx);
};
```

`ECS_SYSTEM(Type, PhaseExpr)` and `ECS_SYSTEM_NAME(Type)` are **member** macros (name + phase). `Reads` / `Writes` / `Excludes` / `DependsOn` are nested using-declarations, not macro arguments. No static constructors.

Layer 3 — codegen (`tools/codegen`):

- CLI: `ecs_codegen --input a.hpp --input b.hpp --output register_all.cpp`.
- Simple text scan (no C++ parser): `ECS_COMPONENT(` / `ECS_COMPONENT_EX(` / `ECS_COMPONENT_ONEFRAME(` / `ECS_COMPONENT_SINGLETON(` / `ECS_COMPONENT_ONEFRAME_SINGLETON(` / `ECS_RELATION(` / `ECS_RELATION_EX(` / `ECS_RELATION_CHILD(` / `ECS_MESSAGE(` / `ECS_ARRAY(` / `ECS_SYSTEM_NAME(` / `ECS_SYSTEM(` / `struct Name` with `ecs_name`.
- Output: a single `.cpp` with `ecs_register_all(ecs::World&)` that `#include`s scanned headers and registers every component, then every relation, then every message, then every array, then every system, each group in **lexicographic type-name order**. LF line endings. A header with no relation macros emits no `register_relation` lines. A header with no `ECS_ARRAY` emits no `register_array` lines.
- Invoked from CMake: `ecs_generate_registration(TARGET t HEADERS ...)`.
- The tool is deterministic: same inputs → byte-identical output.
- Duplicate `--input` basenames (same `#include` spelling) are an error: non-zero exit; the message names both paths.

v1 must ship layers 1 and 2. Layer 3 ships in the same plan so registration can be generated from headers.

Static constructors in headers are forbidden as the only registration path.

## Scheduler algorithm (normative)

`build()`:

1. Collect components, sort names, assign `ComponentTypeId` 0..n-1.
2. Collect systems, sort names, assign `SystemId` 0..m-1.
3. Build directed graph:
   - For each system, add edges from each `DependsOn` target to this system (dep runs first).
   - Phase barriers: all Early finish before Update, etc. (implemented as a dummy barrier node per phase boundary, or by not mixing phases in one Kahn run — **implementation: schedule each phase separately, in order Early, Update, Late**).
4. Inside a phase: add conflict edges (lower id → higher id) unless an explicit path already exists either way.
5. Kahn: pop ready set sorted by `SystemId`. Each time the ready set is taken as a **wave** if pairwise conflict-free; if the ready set has conflicts, split: greedily take smallest id, then next that does not conflict with already taken in this wave, remainder waits. This greedy choice is deterministic.
6. Cycle: if leftover nodes, reconstruct one cycle via parent pointers; format names.

`update(dt)`:

1. If not yet baked, `build()` automatically (**decision: first `update` calls `build` if needed**). After the first successful `build()`, `update` does not rebuild. Further `register_*` is rejected with `WorldNotBuilt`.
2. For phase in Early, Update, Late:
   - For wave in phase:
     - Run systems in the wave (parallel if `thread_count > 1` and wave size > 1).
     - Merge and playback commands.
     - Fire OnAdded/OnRemoved from that playback.
     - Fire OnModified from the modified marks of this wave's writes.
3. Strip OneFrame (commands + observers).
4. Clear `Added` and `Changed` marks, then relation Added/Changed marks when a relation store exists.
5. `frame++`.

Skip steps 3–5 when the frame stops early (`AccessConflict`, or an observer drain that returns `Internal`). A failed OneFrame strip returns before the clear and before `frame++`.

## Public headers

Each public type has its own header. The file name matches the type name. Enumerations start with `E`. `ecs/ecs.hpp` is the umbrella. `ecs/macros.hpp` holds the `ECS_COMPONENT*`, `ECS_SYSTEM*`, `ECS_MESSAGE`, and `ECS_ARRAY` macros and is not a type. `system_pack_count_v` lives in `SystemForEachType.hpp` (it is a variable template, not a second type).

```
ecs/ecs.hpp                  umbrella (also ecs::kLibraryName)
ecs/macros.hpp               ECS_COMPONENT* and ECS_SYSTEM* macros
ecs/EStatus.hpp              EStatus
ecs/Result.hpp               Result<T>
ecs/EntityIndex.hpp          EntityIndex
ecs/EntityGeneration.hpp     EntityGeneration
ecs/ComponentTypeId.hpp      ComponentTypeId
ecs/SystemId.hpp             SystemId
ecs/FrameIndex.hpp           FrameIndex
ecs/IncludeDisabled.hpp      IncludeDisabled
ecs/Entity.hpp               Entity, kNullEntity
ecs/EPhase.hpp               EPhase
ecs/WorldConfig.hpp          WorldConfig
ecs/EComponentFlags.hpp      EComponentFlags, has_flag
ecs/ComponentTraits.hpp      ComponentTraits
ecs/Reads.hpp                Reads
ecs/Writes.hpp               Writes
ecs/Excludes.hpp             Excludes
ecs/DependsOn.hpp            DependsOn
ecs/SystemReads.hpp          SystemReads
ecs/SystemWrites.hpp         SystemWrites
ecs/SystemExcludes.hpp       SystemExcludes
ecs/SystemDependsOn.hpp      SystemDependsOn
ecs/SystemForEachType.hpp    SystemForEachType
ecs/SystemTraits.hpp         SystemTraits
ecs/SystemContext.hpp        SystemContext
ecs/Exclude.hpp              Exclude
ecs/Optional.hpp             Optional
ecs/Or.hpp                   Or
ecs/Changed.hpp              Changed
ecs/Added.hpp                Added
ecs/ArrayTraits.hpp          ArrayTraits
ecs/OnArrayAdded.hpp         OnArrayAdded
ecs/OnArrayModified.hpp      OnArrayModified
ecs/OnArrayRemoved.hpp       OnArrayRemoved
ecs/QueryTerm.hpp            QueryTerm
ecs/Query.hpp                Query
ecs/ColumnSpan.hpp           ColumnSpan
ecs/ObserverId.hpp           ObserverId, kNullObserver
ecs/EntityObserverId.hpp     EntityObserverId, kNullEntityObserver
ecs/OnAdded.hpp              OnAdded
ecs/OnModified.hpp           OnModified
ecs/OnRemoved.hpp            OnRemoved
ecs/OnlyDisabled.hpp         OnlyDisabled
ecs/ERelationCleanup.hpp     ERelationCleanup
ecs/ERelationFlags.hpp       ERelationFlags, has_relation_flag
ecs/RelationTraits.hpp       RelationTraits
ecs/OnRelationAdded.hpp      OnRelationAdded
ecs/OnRelationRemoved.hpp    OnRelationRemoved
ecs/OnRelationModified.hpp   OnRelationModified
ecs/PrefabId.hpp             PrefabId, kNullPrefab
ecs/PrefabOverride.hpp       PrefabOverride
ecs/ELoadMode.hpp            ELoadMode
ecs/SaveSelection.hpp        SaveSelection
ecs/ComponentSerializer.hpp  ComponentSerializer
ecs/World.hpp                World
ecs/CommandSink.hpp          World::CommandSink
```

`EPhase` has its own header. There is no `ecs/phase.hpp`.

No `ecs/detail/**` on the install interface, and public headers do not name `ecs::detail`. Deferred command storage stays in the library. `World`'s private playback and structural helpers take `World::Commands`, a private nested type defined only in `src/`. Including private headers is unsupported.

**No `friend` classes.** Types collaborate through explicit APIs only: `Query` and `SystemContext` use `World`'s public methods; command playback goes through `World::CommandSink` (type-erased immediate mutations). Tests do not get a privileged back door into `World::Impl`. Capacity of the component registry is tested on `ComponentRegistry` itself (`testing_pad_to` + `register_type`). Stress tests mint many types with `ecs::testing::register_component_desc(World&, ComponentDesc)` from the non-installed `src/testing.hpp`. `ComponentDesc = { name, size, align, flags }`. That function is not a `World` method and is not installed. It calls the private registrar through `World::TestAccess`, a nested class declared on `World` and defined only in that header. The same hook reads an outgoing relation slot-table capacity with `ecs::testing::relation_slot_capacity<R>(world, source)`, the chunk capacity of an entity's archetype with `ecs::testing::chunk_capacity(world, entity)`, and the sum of stored component sizes on that row with `ecs::testing::row_bytes(world, entity)`. Defining `World::TestAccess` outside `src/testing.hpp` is unsupported.

`SystemContext` is constructible as `SystemContext(World&, float dt)` and defers structural work the same way `World` does during `update` (the active command buffer for that `World` on this thread), not by holding a `detail::CommandBuffer*`. `Reads`, `Writes`, `Excludes`, `DependsOn`, and `SystemTraits` each have their own header. They are not members of `SystemContext`.

## Testing requirements (normative)

Framework: Google Test. Executable `ecs_tests`.

Every public API has tests. Required boundary classes:

- 0 components registered, 0 systems, `update` is a no-op, `frame` increments.
- 1 component, 1 entity, 1 system.
- Max component types: at least a stress of 1024 distinct types (generated in a test); a test that the 65536th registration returns `CapacityExceeded`.
- 0 entities; create until capacity; next `create` returns null / `CapacityExceeded`.
- Destroy and recycle: generation bump, stale handle fails.
- Entity with 0 components; add one; add many; remove all.
- Singleton: set/get/remove; second instance rejected; singleton in an entity query reports `IsSingleton` via `last_status()` and matches nothing.
- OneFrame: visible in same `update` after the adding wave; gone before `update` returns; `OnRemoved` fired; OneFrame singleton too.
- Cycle of 2, cycle of 3, self-dep, cycle across phases (Early depends on Late); message contains the path.
- Diamond dependency (A←C→B, D depends on A and B): no false cycle; order respects both.
- Parallel: identical `state_hash` for `thread_count` 1, 2, 8 on a world with independent systems and with conflicting systems.
- Observers: add, modify, remove, destroy-with-many-components, no false OnModified on add.
- Deferred: add+remove same frame; destroy entity then add in same buffer (invalid).
- Relations: query by target; `RemoveLink` drops pairs when the target dies; `DestroySource` destroys sources and does not leave a dangling id; exclusive replace; deferred `add_relation` then `destroy` in one buffer; 1 vs N `state_hash`.
- Serialization: full save/load restores `state_hash`; `Append` remaps relation targets and declared `Entity` offsets; truncated, bad magic, unknown version, and unknown component names return `CorruptData` or `InvalidComponent` without mutating the world. Versions 1 through 4 still load. A version-5 name that collides with a live name is `AlreadyExists` and leaves the world unchanged.
- Names: set, get, lookup, clear; a duplicate is `AlreadyExists`; `destroy` and a recycled slot hide the old name from a stale handle; deferred `set_name` inside `each` and `parallel_each` at `thread_count` 1, 2, and 8; a world that never names an entity allocates no table.
- Determinism: 100 repeated runs, same hash; hash independent of thread count.
- `query.each` on empty world; exclude-only; write marks modified; read does not.
- `parallel_each`: same component bytes as serial `each` at several `thread_count` values; `Changed` / `Added` counts after a parallel write; `state_hash` identical; empty query; a single chunk; command-buffer and message order; creates near `max_entities`; pending ids inside relation, clone, `create_n`, and prefab commands; declared `Entity` fields in deferred add, set, create_n, relation-payload, and prefab-override values compared value by value at 1, 2, and 8 threads (a dropped pending id becomes null; a type with no offsets stays as written); `OnModified` with a `Changed` filter; nested calls and their emits; cross-world rejection at one and several threads.

No test may use wall-clock as an oracle for simulation values.

## Skill (end of implementation)

After the library is test-green, add a skill `ecs-framework` that teaches an agent how to call this library: CMake `find_package`, public includes, how to declare components and systems, the Early / Update / Late phases, dependencies, OneFrame, observers, determinism rules, and what not to include. The skill points at this design and the public headers; it does not re-specify the internals.

## Key decisions

1. **Static CMake package, not DLL-first** — ABI/CRT; inlining; internals not installed.
2. **Archetypes + SoA chunks** — large component-type counts and multi-component iteration.
3. **Name-sorted dense ids at `build()`** — TU order must not affect determinism.
4. **Three phases as barriers, deps inside phases, greedy deterministic waves** — parallel without races.
5. **Unspecified conflicts get a deterministic id-order edge** — a missing `DependsOn` still has a stable order; strict mode is available.
6. **Trivially copyable components only in v1** — `memmove` chunks, no hidden alloc.
7. **No exceptions, no RTTI, no production third-party** — library constraints.
8. **Google Test only in tests.**
9. **OneFrame stripped after Late** — values added during this `update()` stay visible through Late.
10. **Codegen emits one sorted registration TU** — easy registration without static-init UB.
11. **Relations live beside archetypes** — pair storage is allocated only after `register_relation`, so component iteration does not pay for an unused link graph. `DestroySource` is the parent/child cleanup; every other relation drops the pair.
12. **Dynamic arrays live beside chunks** — the element bytes are owned by the `World` and allocated only after `register_array`. A world that never registers an array or an array observer does not allocate its store, and chunk iteration does not consult it. `parallel_each` may read an array and may not write one.
13. **Entity names are a side table** — unique per world, at most 64 bytes, owned by the `World`, allocated on the first stored name. Lookup does not scan entities. `parallel_each` records names and merges them in chunk order. Save version 5 is that trailer and is written only when a saved entity has a name. Prefab instantiate does not copy a name.

## Alternatives considered

| Topic | Rejected | Reason |
|-------|----------|--------|
| Sparse-set (EnTT) | as primary | worse multi-component locality at scale; user asked for archetypes |
| Header-only | | compile time, leaked internals |
| DLL + headers only | | Windows ABI/CRT; no LTO |
| `typeid` as identity | | not a determinism/ABI contract |
| Static auto-registration only | | TU order |
| Fibers / custom job system | v1 | STL threads enough; results must match 1 thread |
| Non-trivial components | v1 | YAGNI, allocator in components breaks hashing/determinism |
| More than 3 phases | | Early / Update / Late are the barriers; further ordering is `DependsOn` |
| Exceptions as error policy | | deterministic simulation, no throw |

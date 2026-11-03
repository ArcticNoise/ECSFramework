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
- Hierarchical transforms, physics, or any domain simulation module.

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
using TickIndex          = std::uint64_t;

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

A query encodes access as `T` (write), `const T` (read), `Exclude<T>`, `Optional<T>` / `Optional<const T>`, `Changed<T>` / `Changed<const T>`, and `Added<T>` / `Added<const T>`.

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
    AccessConflict,  // strict_unspecified_conflicts, or a system access outside Reads/Writes
    DuplicateRegistration,
    NotSingleton,
    IsSingleton,
    WorldNotBuilt,   // update() before bake, or register_* after the first successful build()
    Internal,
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

Type identity: a component/system type is identified by a stable string name supplied at registration (`"Position"`), not by `typeid` (MSVC `typeid` is stable enough in one binary but not a contract). Dense `ComponentTypeId` values are assigned by sorting registered names lexicographically at `World::build()` so TU registration order does not affect ids. Registration is a recording phase: until the first successful `build()`, `register_component` / `register_system` may be called freely. After the first successful `build()`, further `register_*` is rejected with `WorldNotBuilt` (ids and the baked schedule stay frozen). A second `build()` with the same registered set may still succeed and **preserves singleton values**.

This is the reason static-initializer auto-registration across TUs is **not** the source of truth: C++ static init order is not a determinism boundary. Codegen emits one TU with a sorted table. Manual `world.register_*` is sorted by name at `build()`.

## Component model

### Regular

Stored in archetype chunks, SoA, one column per component type. Adding/removing a component moves the entity to another archetype (graph edge, created on demand).

### Singleton

At most one instance per `World`. Not stored on entities. `add<T>(entity)` of a singleton type returns `IsSingleton`. Access: `world.singleton<T>()`, `world.set_singleton<T>(...)`, `world.has_singleton<T>()`.

A singleton may also be OneFrame.

### OneFrame

Exists from the moment it is added until the end of the **current** `update()` (after all Late systems and their observers, before the frame index increments). Then it is removed:

- Regular OneFrame: stripped from all entities, `OnRemoved` fires, deterministic order: `ComponentTypeId` ascending, then entity index ascending.
- Singleton OneFrame: destroyed, `OnRemoved` fires in the same component-id order among OneFrame singletons.

OneFrame components added **during** OneFrame cleanup are illegal (`EStatus::Internal` / assert): cleanup is not a user phase. Systems in Late may still add OneFrame components; they live until the end of **this** `update()`, not the next.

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

- Merely matching a `Write<T>` query does not mark all rows dirty; only rows actually obtained via mutable access.
- `each` with a mutable `T&` marks every visited entity (the visitor obtained a mutable ref).
- `OnModified` does not fire for the add that created the component (that is `OnAdded` only), nor for the remove.

Implementation: per-chunk dirty bitset, one bit per row, cleared after observers of that type in the current wave drain.

## Storage: archetypes

Not sparse-set. Large component-type counts make a per-type sparse set plus random gathers worse for multi-component iteration; archetypes keep matched columns contiguous.

- **Signature**: sorted vector of `ComponentTypeId` (non-singleton only). Hash of the sorted id list for lookup (FNV-1a 64, deterministic).
- **Archetype graph**: edge `+C` / `-C` cached. Missing edge creates a new archetype.
- **Chunks**: fixed `chunk_bytes` (default 16 KiB) minus header. Capacity = max entities that fit all columns + entity column + dirty bits.
- **Entity column**: `Entity` per row.
- **Row swap-remove** on structural change; iteration order is then compacted. After each structural playback, a query sees entities sorted by `(archetype_id, row)` which is **not** global entity-index order across archetypes. **Public guarantee:** `Query::each` visits archetypes by increasing archetype id, and rows in row order. To keep this stable, archetype ids are assigned in creation order, and creation order is determined by the sequence of structural changes (deterministic). Tests lock this.
- Empty archetypes are kept (graph edges stay valid). Tests include 0-entity archetypes.

Entity 0 never occupies a row.

## Entity lifecycle

```cpp
Entity e = world.create();           // fails → kNullEntity if capacity exceeded
EStatus  world.destroy(Entity);
bool    world.alive(Entity) const;   // false for null, stale generation, never-created
```

Generational index: destroy increments generation; recycled index gets the new generation. `get`/`add`/`remove` on stale entity → `InvalidEntity`.

Create/destroy during `update()` are deferred to a command buffer (see below). Outside `update()`, they apply immediately, except during `Query::each` / `query_each`: structural changes made while an iteration is on the stack (including a nested `each`) are recorded and flushed when the outermost iteration returns.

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
    EStatus destroy(Entity);

    EStatus add<T>(Entity, const T& = {});
    EStatus set<T>(Entity, const T&);      // add or overwrite; overwrite marks modified
    EStatus remove<T>(Entity);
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

    template <typename Event, typename Fn>
    Result<ObserverId> observer(Fn&&);     // Event = OnAdded<T> / OnModified<T> / OnRemoved<T>
    EStatus remove_observer(ObserverId);   // NotFound if null, unknown, or stale

    template <typename T>
    EStatus set_system_enabled(bool);      // InvalidSystem if T is not registered
    template <typename T>
    bool system_enabled() const;           // false if T is not registered or is disabled

    FrameIndex frame() const;
    EntityIndex living_count() const;
    const WorldConfig& config() const;
    std::uint64_t state_hash() const;     // FNV-1a over live entities + component bytes + singletons
};
```

`state_hash()` exists for tests and regression checks. Hash order: live entities by index, then each entity's components by `ComponentTypeId`, then singletons by `ComponentTypeId`.

## Queries

```cpp
// Write: Position, Read: Velocity, Exclude: Disabled
auto q = world.query<Position, const Velocity, Exclude<Disabled>>();
q.each([](Entity e, Position& p, const Velocity& v) { /* p is mutable → modified */ });

std::size_t n = q.count();
```

Rules:

- `T` → write, `const T` → read, `Exclude<T>` → archetype must not contain T.
- `Optional<T>` → write, `Optional<const T>` → read. Not an archetype filter. `each` receives `T*` or `const T*`, null when the matched archetype has no such column. `count` ignores the optional term. An unregistered optional stays null and does not reject the query. A singleton optional is `IsSingleton`, same as any other singleton term. A non-null mutable pointer marks that row modified. A null pointer does not.
- `Changed<T>` / `Added<T>` (and their `const` forms) require the archetype to contain T, then keep only rows whose changed or added bit is set. Several of these terms are AND. `count` counts those rows. Const is a read; mutable is a write and marks modified, same as `T&`. See "Change filters" below.
- `Optional`, `Changed`, `Added`, and `Exclude` do not nest. `Optional<Changed<T>>` does not compile.
- Singleton types in a query are illegal (`IsSingleton`); use `world.singleton`. `count()` is 0 and `each` does not run. This includes `const T`, `Exclude<T>`, `Optional<T>`, `Changed<T>`, and `Added<T>`. Outside a system, `last_status()` is `IsSingleton` and `last_error()` is `"IsSingleton"`. If any system is running on the calling thread, the status is stored on that innermost system's slot instead, even when the query targets another `World`. The queried world's `last_status()` / `last_error()` stay unchanged. After the wave, `update()` returns `IsSingleton`, `last_status()` is `IsSingleton`, and `last_error()` is `"<SystemName> IsSingleton"`. If several systems in the wave fail, the one earliest in that wave is reported (wave order is `SystemId` ascending). Later waves, OneFrame strip, and the frame increment are skipped, same as `AccessConflict`. An unregistered term still matches nothing and does not report `IsSingleton`.
- Empty match (0 archetypes, or 0 entities): `each` is a no-op, `count()==0`. Tested.
- Queries cached by signature; invalidated on new archetype creation.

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

`query().each` and `ctx.each` accept a callable that starts with `Entity`, and a callable that does not. The leading parameter is the entity only when `std::remove_cvref_t` of that parameter is `Entity`. Otherwise every parameter is a term. `ctx.each` maps `T&` / `const T&` to write / read and `T*` / `const T*` to `Optional<T>` / `Optional<const T>`. `Changed`, `Added`, and `Exclude` are written on the query type list, not inferred from a reference parameter. An empty parameter list is `query<>()` (every live entity, no component access).

### Enable

```cpp
world.set_system_enabled<MovementSystem>(false);
world.system_enabled<MovementSystem>();
```

Systems start enabled. `set_system_enabled` does not rebuild the schedule and does not change `SystemId`, waves, or conflict edges. A disabled system is skipped: `update` is not called, so it records no commands and no writes. An empty wave is a no-op. Phase barriers and `DependsOn` stay; a skipped system still counts as finished for those barriers. `frame` still increments when every system is disabled. `system_enabled` is false when the type was not registered.

Outside a running system (including an observer callback) the flag changes immediately and later waves of this `update` see it. Inside `update`, the request is stored on that system and applied on the main thread after the current wave joins, in wave order (`SystemId` ascending), before command playback. The current wave is unchanged, including a system in this wave that was disabled by a sibling. The later `SystemId` wins if two systems in the wave toggle the same target. `system_enabled` during a wave reads the flag from wave start, not a sibling's pending toggle.

`state_hash` does not include the flag. With the same enabled set, 1 thread and N threads match, because a skipped system runs on neither.

Declared access is enforced while that system runs, on that `World` only. `const T` (and `get` / `singleton`) is allowed when `T` is in `Reads` or `Writes`. Mutable `T`, `get_mut`, `singleton_mut`, and `add` / `set` / `remove` (including singletons) require `Writes`. `Excludes` apply to `ctx.each` and to `ctx.world().query` / `count`. A violation does not perform the access. The failure is stored on that system's slot. After the wave, `update()` returns `EStatus::AccessConflict`, `last_status()` is the same, and `last_error()` is `"<SystemName> write <Component>"` or `"<SystemName> read <Component>"`. The check is runtime: `void update(SystemContext&)` type-erases the system, so the declared sets are not visible as a `static_assert` at the `each` call. `Excludes` is a filter, not an access, and is not by itself a conflict.

`AccessConflict` stops the frame after the violating wave. Systems in that wave have already run, including siblings in the same wave. Their in-place writes are visible, their command buffers have been played, and that wave's observers have run. The rejected access itself did not happen. Later waves (later in the same phase and every later phase), OneFrame strip, and `frame++` are skipped.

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

Conflict: two systems conflict if they share a component type and at least one access is `Write` (including singleton write). Exclude is not an access. Observers are not systems and are not schedule nodes. After a wave's command buffers are merged, structural observers (`OnAdded` / `OnRemoved`) run, then `OnModified` for components that wave actually wrote.

If two systems conflict and have **no** explicit `DependsOn` either way:

- Default (`strict_unspecified_conflicts == false`): insert a deterministic edge **lower SystemId → higher SystemId** (lower runs first).
- Strict: `build()` fails with `EStatus::AccessConflict`; `last_error()` names both systems and the component.

Parallelism: a wave may run on the worker pool. `thread_count == 1` still uses the same wave decomposition (tests compare 1 vs N).

Workers never allocate from a shared heap in a racing way for simulation data: each system gets a command buffer in thread-local state keyed by that `World`. A system of world A that calls world B uses B's slot (or B's immediate path), not A's buffer, excludes, modified set, or access sets.

After each wave: merge command buffers in `SystemId` order, apply structural changes, fire structural observers (`OnAdded`/`OnRemoved`), then proceed.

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
    EStatus destroy(Entity);
    EStatus add<T>(Entity, const T& = {});
    EStatus remove<T>(Entity);
    template <typename Fn>
    void each(Fn&&);         // declared Reads/Writes/Excludes; Entity parameter optional
};
```

Reads see the world **after** previous waves' command playback, **not** writes from sibling systems in the same wave (they do not share writable overlapping data).

## Observers

```cpp
struct OnAdded<T> {};
struct OnModified<T> {};
struct OnRemoved<T> {};

Result<ObserverId> id = world.observer<OnAdded<Health>>([](Entity e, const Health& h) { /* ... */ });
world.observer<OnModified<Health>>(/* [](Entity, const Health&) */);
world.observer<OnRemoved<Health>>(/* [](Entity, const Health&) */);
world.remove_observer(id.value());
```

```cpp
struct ObserverId {
    std::uint32_t index = 0;       // 0 is null
    std::uint32_t generation = 0;
    constexpr bool is_null() const;
    constexpr bool operator==(const ObserverId&) const noexcept = default;
};
inline constexpr ObserverId kNullObserver{};
```

An observer is a callable registered with `World::observer<Event>` and invoked as `void(Entity, const T&)`. `observer` returns `Result<ObserverId>`. Failure (`Internal`, or `CapacityExceeded` if the id space is exhausted) destroys the callable and registers nothing. Success is a non-null id. `kNullObserver` is index 0.

Rules:

- `OnAdded`: after the structural add is applied, before the next wave. Payload is the new component (stored in a blob aligned to at least `max(16, alignof(T))`, so `alignas(32)` / `alignas(64)` types are safe).
- `OnRemoved`: after remove is applied; payload is the last value. Entity is still `alive` during `OnRemoved` unless the trigger was `destroy` — then the entity is alive for the callback (generation not yet bumped from the observer's point of view: **decision: entity is still alive in OnRemoved; generation bumps after all OnRemoved for that destroy**). Destroy of an entity fires `OnRemoved` for every component it had, `ComponentTypeId` ascending.
- `OnModified`: after the producing system/wave, before the next wave. Payload is the new value.
- Observer callbacks are **serial**, in the order `observer()` was called. That order is part of the API sequence and therefore deterministic.
- Observers must not register new systems. They may enqueue structural commands (deferred).
- Recursive storms: an observer that adds a component fires nested `OnAdded` after the current observer list of this event type finishes, still in the same wave drain, with a loop ceiling (default 1'000'000) → `Internal` if exceeded.
- `remove_observer` drops that id. Survivors keep registration order. A null, unknown, or stale generation (already removed, or a recycled slot) is `NotFound`.
- Outside a system `update` the removal is immediate, including during a drain and during `query().each`. The callable is destroyed when the removal takes effect. A callback that removes itself runs to completion; its callable is destroyed after that invocation returns.
- One `fire` (one entity, one event) snapshots `(index, generation)` in registration order at entry. A snapshot entry whose generation no longer matches is skipped. An observer registered during the callback is not in the snapshot, so it does not run for this entity; it runs on later `fire` calls. Removing an observer that this snapshot has not reached skips it for this entity and every later event. Removing one that already ran does not undo that call.
- Inside a system `update`, the id is checked against the list (workers only read it) and, when live, recorded on that system's thread-local list. The call returns `Ok` or `NotFound` from that check. After the wave joins, the main thread applies the lists in wave order (`SystemId` ascending), before command playback and before observers. A second playback of an id the first playback already removed is a no-op and does not fail `update()`. Workers do not mutate the observer list.

## Change filters

`Added` and `Changed` are per-row, per-component bits stored beside the chunk. They are not part of the `chunk_bytes` budget, so chunk capacity is unchanged. They are not `state_hash` input. Bits move with the row on archetype move and swap-remove.

**Set**

- `Added` is set in `apply_add`, when the component is structurally added, including deferred playback. `set` / `get_mut` of an existing component do not set it. The add that created the component does not set `Changed` (same split as `OnAdded` versus `OnModified`).
- `Changed` is set when a mutable access marks the component modified: `set` of an existing component, `get_mut`, a mutable `T&`, or a non-null mutable `T*` from `each`. The bit is stored before that access returns. A later query in the same system sees it. Other systems see it only if they run after this system. A read/write conflict already places them in a later wave; the lower `SystemId` runs first, so a reader with the lower id does not see this `update`'s write. Order the reader with a later phase or `DependsOn`. Sibling systems do not share the component, so they do not read or write its bits.
- Singleton terms are `IsSingleton` and do not use these bits. There is no per-row singleton flag.

**Clear: per frame, not per system.**

A successful `update` clears every `Added` and `Changed` bit after OneFrame strip and its observers, before `frame++`. Bits are not cleared after a system or a wave, so every later system in that `update` sees the same set. Two readers both see it. The next `update` does not. A query after `update` returns sees none. An immediate `add` / `set` / `get_mut` between updates sets the bits; they stay visible to queries and to the next `update`'s systems until that `update` completes. `AccessConflict` and a failed observer drain skip the clear and do not increment `frame`.

Workers never write the bits of a component they do not have exclusive access to. Publication of a bit is the write itself, on the row the entity occupies at that moment; later playback copies the bit with the row.

## Command buffer

During `update()`, `create` / `destroy` / `add` / `remove` / singleton set-remove are recorded, not applied immediately (except `set` on an **existing** component may apply in-place and mark modified — it is not structural).

Playback order: system `SystemId` ascending, then recorded order within that system. Tests cover: add+remove same component same frame; destroy then use; double-add.

Outside `update()`, structural ops apply immediately and fire observers immediately, except during `Query::each` / `query_each`. Changes recorded there (including from a nested `each` on the same `World`) flush when the outermost iteration returns, in recorded order, and observers drain after that flush. `count()`, `has`, `get`, and other reads during the iteration see the world from before those deferred commands. In-place `set` of an existing component still applies immediately and is not structural. The buffer belongs to that `World`; it is not a process-wide thread-local slot.

Playback still runs every recorded command. `last_status()` / `last_error()` report the first command that did not return `Ok`. `last_error()` is the enumerator name (`"InvalidEntity"`). Example: `destroy(e)` then `add<Q>(e)` inside `each` both return `Ok` while deferred; after the flush `e` is dead, `Q` was not added, and `last_status()` is `InvalidEntity`.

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
- Simple text scan (no C++ parser): `ECS_COMPONENT(` / `ECS_COMPONENT_EX(` / `ECS_COMPONENT_ONEFRAME(` / `ECS_COMPONENT_SINGLETON(` / `ECS_COMPONENT_ONEFRAME_SINGLETON(` / `ECS_SYSTEM_NAME(` / `ECS_SYSTEM(` / `struct Name` with `ecs_name`.
- Output: a single `.cpp` with `ecs_register_all(ecs::World&)` that `#include`s scanned headers and registers every component then every system, each group in **lexicographic type-name order**. LF line endings.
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
     - Fire OnModified from dirty bits of this wave's writes.
3. Strip OneFrame (commands + observers).
4. Clear `Added` and `Changed` bits.
5. `frame++`.

Skip steps 3–5 when the frame stops early (`AccessConflict`, or an observer drain that returns `Internal`).

## Public headers

Each public type has its own header. The file name matches the type name. Enumerations start with `E`. `ecs/ecs.hpp` is the umbrella. `ecs/macros.hpp` holds the `ECS_COMPONENT*` and `ECS_SYSTEM*` macros and is not a type. `system_pack_count_v` lives in `SystemForEachType.hpp` (it is a variable template, not a second type).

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
ecs/TickIndex.hpp            TickIndex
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
ecs/Changed.hpp              Changed
ecs/Added.hpp                Added
ecs/QueryTerm.hpp            QueryTerm
ecs/Query.hpp                Query
ecs/ObserverId.hpp           ObserverId, kNullObserver
ecs/OnAdded.hpp              OnAdded
ecs/OnModified.hpp           OnModified
ecs/OnRemoved.hpp            OnRemoved
ecs/World.hpp                World
ecs/CommandSink.hpp          World::CommandSink
```

`EPhase` has its own header. There is no `ecs/phase.hpp`.

No `ecs/detail/**` on the install interface, and public headers do not name `ecs::detail`. Deferred command storage stays in the library. `World`'s private playback and structural helpers take `World::Commands`, a private nested type defined only in `src/`. Including private headers is unsupported.

**No `friend` classes.** Types collaborate through explicit APIs only: `Query` and `SystemContext` use `World`'s public methods; command playback goes through `World::CommandSink` (type-erased immediate mutations). Tests do not get a privileged back door into `World::Impl`. Capacity of the component registry is tested on `ComponentRegistry` itself (`testing_pad_to` + `register_type`). Stress tests mint many types with `ecs::testing::register_component_desc(World&, ComponentDesc)` from the non-installed `src/testing.hpp`. `ComponentDesc = { name, size, align, flags }`. That function is not a `World` method and is not installed. It calls the private registrar through `World::TestAccess`, a nested class declared on `World` and defined only in that header. Defining `World::TestAccess` outside `src/testing.hpp` is unsupported.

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
- Determinism: 100 repeated runs, same hash; hash independent of thread count.
- `query.each` on empty world; exclude-only; write marks modified; read does not.
- Observer unsubscribe: 0 observers, one, many, stale id, remove during a drain (self, a later id, an earlier id), register during a drain, remove from a system with 1 and N threads.
- System enable: unknown type, disable before `build`, disable all, re-enable, disable takes effect on a later wave, same-wave target still runs, 1 vs N `state_hash`.
- `Optional`: present and absent columns, unregistered, singleton, access checks, null does not mark modified, empty world.
- `Changed` / `Added`: none set, one, many, add is not changed, set is not added, bits survive an archetype move and a swap-remove, cleared when `frame` increments, two readers see the same set, reader ordered before the writer misses this frame, 1 vs N `state_hash`, stale entity, empty query.
- `each` with and without a leading `Entity`, including `T*` as `Optional`.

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

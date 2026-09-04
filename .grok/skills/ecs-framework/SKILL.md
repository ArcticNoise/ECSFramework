---
name: ecs-framework
description: >
  Integrate the ECSFramework C++20 ECS library into a game engine.
  Use when attaching ECS to an engine, wiring find_package(ECSFramework),
  declaring ECS_COMPONENT / ECS_SYSTEM types, generating ecs_register_all,
  choosing Early/Update/Late phases (render = Late), or wiring OneFrame
  observers. Use when the user runs /ecs-framework.
---

# ECSFramework — engine integration

Standalone deterministic ECS, consumed **from outside** as a CMake package. Contracts live in `docs/design.md`; types live in `include/ecs/`. Do not copy scheduler internals (waves, Kahn, conflict edges) into engine code or this skill — read the spec.

## When to apply

Integrating ECSFramework into a C++ engine: package link, components, systems, phases, codegen registration, frame events, observers, determinism. Not for implementing or patching this library (that is the ECS repo's `AGENTS.md` / `PLAN.md`).

## CMake

```cmake
find_package(ECSFramework CONFIG REQUIRED)
target_link_libraries(Engine PRIVATE ECSFramework::ECSFramework)
```

- Alias `ECSFramework::ECSFramework`. Default artifact is **static**; `ECS_BUILD_SHARED` is opt-in.
- Include **only** `include/ecs/**` (`#include <ecs/ecs.hpp>`). Never add this repo's `src/` (or any `ecs/detail`) to the engine include path. Installed package does not ship `src/`, tests, or Google Test.
- `add_subdirectory` / FetchContent is allowed; the include rule does not change.
- Do not mix Debug/Release artifacts.
- Package also exports `ecs_generate_registration` (`EcsRegister.cmake`) and, when built, `ECSFramework::ecs_codegen`.

## Components

v1: trivially copyable **and** trivially destructible (`static_assert` on the macros and on `register_component<T>`).

```cpp
struct Position { float x, y, z; };
ECS_COMPONENT(Position);                 // regular
ECS_COMPONENT_ONEFRAME(DamageEvent);
ECS_COMPONENT_SINGLETON(RenderScene);
ECS_COMPONENT_ONEFRAME_SINGLETON(FrameEvent);
ECS_COMPONENT_EX(Tag, ecs::ComponentFlags::None);
```

- Regular: stored on entities (archetype SoA). Singleton: at most one per `World`; use `set_singleton` / `singleton` / `singleton_mut`, never `add<T>(entity)` (`IsSingleton`). OneFrame may combine with Singleton.
- Type identity is the registration **name string**, not `typeid`. Dense ids are assigned at `World::build()` by lexicographic name.
- Engine registers via codegen or `world.register_component<T>()`. Duplicate names → `DuplicateRegistration`.
- Do not put gameplay types (Transform, Mesh, …) into the ECSFramework repo; they belong in the engine.

## Systems

Default-constructible type with `void update(ecs::SystemContext&)`. Missing `update` fails to compile. Phase defaults to `Update`.

```cpp
struct MovementSystem {
    ECS_SYSTEM(MovementSystem, ecs::Phase::Update);
    using Reads     = ecs::Reads<Velocity>;
    using Writes    = ecs::Writes<Position>;
    using Excludes  = ecs::Excludes<Disabled>;
    using DependsOn = ecs::DependsOn<InputSystem>;
    void update(ecs::SystemContext& ctx) {
        ctx.each([&](ecs::Entity, Position& p, const Velocity& v) {
            p.x += v.x * ctx.dt();
        });
    }
};
```

`ECS_SYSTEM_NAME(Type)` if the default phase is enough. `DependsOn` is a nested using — not a macro argument.

Phases are a hard happens-before, only three:

| Phase | Engine work |
|-------|-------------|
| `Early` | input, spawn |
| `Update` | gameplay |
| `Late` | render and anything that must run last |

The framework resolves `DependsOn`. Cycle → `Status::CycleDetected`; `world.last_error()` is the path (`"A -> B -> C -> A"`, canonical form in the spec). Do not invent extra phases.

During `update()`, `ctx.create` / `destroy` / `add` / `remove` are deferred. Reads see the world after previous waves, not sibling writes in the same wave. `get_mut` on a type not in `Writes` is a contract violation. `ctx.each` and `ctx.world().query` both apply the system's `Excludes`.

## Codegen

Engine registration path: macros + **one** generated TU. Not static constructors in headers.

```cmake
ecs_generate_registration(
    TARGET Engine
    HEADERS
        ${CMAKE_CURRENT_SOURCE_DIR}/ecs/components.hpp
        ${CMAKE_CURRENT_SOURCE_DIR}/ecs/systems.hpp
)
```

Generated file defines `void ecs_register_all(ecs::World&)`. Components first, then systems; each group sorted by type name. Call it once, then `build()` / `update(dt)`.

CLI: `ecs_codegen --input a.hpp --input b.hpp --output register_all.cpp`. Duplicate input **basenames** fail. Same inputs → byte-identical LF output.

Declare `ecs_register_all` in engine code (the generated TU has the definition). Tests inside this repo may keep explicit `world.register_*`.

## Observers and OneFrame

```cpp
world.observer<ecs::OnAdded<Health>>([](ecs::Entity e, const Health& h) { /* */ });
world.observer<ecs::OnModified<Health>>(...);
world.observer<ecs::OnRemoved<Health>>(...);
```

- `OnAdded` / `OnRemoved`: after structural playback, before the next wave. Destroy still has the entity alive for `OnRemoved`; generation bumps after those callbacks.
- `OnModified`: after the producing wave. Add is `OnAdded` only. Mutable `T&` from `each` / `get_mut` / `set` marks modified; merely matching a write query does not.
- Lambda observers run in `observer()` call order (part of the API sequence). Must not register systems. Structural commands they enqueue are deferred.
- **OneFrame**: visible after the adding wave in this `update()`, including Late (render sees this frame's events). Stripped after all Late systems and observers, before `frame++`. `OnRemoved` fires. Adding OneFrame during cleanup is illegal.

## Determinism

Same public API call sequence, same registered names, same `WorldConfig` except `thread_count`, same `dt` sequence → bit-identical simulation. `thread_count` 1 vs N must not change that.

- `dt` is passed in. Never `std::chrono`, `rand`, or wall-clock inside sim.
- Do not use `std::unordered_*` (or pointer addresses / `std::hash` on pointers) for iteration, ids, or schedule order.
- Regression oracle: `world.state_hash()`. Compare 1 thread vs N. Not sleep. Not "approximately equal".

## Do not

- Patch the framework: `friend` engine types, `#define` that changes headers, include `src/` / detail, public `using` of detail types.
- Static-init registration as the only path (TU order is not a determinism boundary).
- Write a component the system did not declare in `Writes`.
- Depend on execution order inside a parallel wave — siblings do not observe each other's writes. Use `DependsOn` or a later phase.
- Extra phases, non-trivial components, production third-party libs, header-only consume, DLL as the only ship form.

## References

- Contracts: `docs/design.md`
- Public API: `include/ecs/` (umbrella `ecs/ecs.hpp`)
- Human consume: `README.md`

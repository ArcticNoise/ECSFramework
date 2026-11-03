# ECSFramework Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Implement a deterministic archetype ECS (C++20, CMake, Google Test) with Early/Update/Late phases, a parallel scheduler, OneFrame/singleton, observers, and delivery as a CMake package.

**Architecture:** Public API only in `include/ecs`. Storage is archetypes and SoA chunks. Type ids are assigned in `World::build()` by sorting names. The scheduler builds waves inside a phase, serializes write/read conflicts deterministically, and returns cycles as `Status::CycleDetected` with a path. `thread_count` does not affect `state_hash()`.

**Tech Stack:** C++20, MSVC 2022 and Clang, CMake ≥ 3.24, Google Test (tests only), STL, no production dependencies.

**Spec:** `docs/design.md`

## Global Constraints

- C++20. MSVC: `/permissive-`, `/W4 /WX` on our code. Other compilers: `-Wall -Wextra -Wpedantic -Werror` on our code. No exceptions. RTTI is not required.
- Production: zero third-party libraries. Google Test is FetchContent, pinned, not installed.
- v1 components: trivially copyable and trivially destructible.
- Forbidden: `std::unordered_*` for iteration, id, or schedule order; `typeid` as identity; static-init registration as the only path.
- Namespace `ecs`. Public headers are only the list in the spec.
- Default artifact is the static library `ECSFramework::ECSFramework`.
- Each task is TDD: failing test → minimum code → green → commit.
- Do not check a task's box until its tests are green.
- Committing with red tests is forbidden. `tools/githooks/pre-commit` enforces that (CTest Debug). `git commit --no-verify` is forbidden. Until `CMakeLists.txt` exists, the hook skips the test run.
- After every C++ edit, `clang-format -i --style=file`. Style: the root `.clang-format` (it already exists; do not recreate it). The hook runs `--dry-run --Werror` on staged C++ and blocks the commit if the format does not match.

## File map

Created as tasks need them (not as empty placeholders ahead of time):

| Path | Responsibility |
|------|----------------|
| `.gitignore` | already exists — do not recreate |
| `.gitattributes` | already exists — do not recreate; LF for git hooks |
| `.clang-format` | already exists — do not recreate; source of C++ style |
| `tools/githooks/pre-commit` | already exists — blocks commits if clang-format dirty or tests fail |
| `CMakeLists.txt` | root, options, install |
| `cmake/ECSFrameworkConfig.cmake.in` | find_package |
| `include/ecs/status.hpp` | `Status`, `Result<T>` |
| `include/ecs/entity.hpp` | `Entity`, ids |
| `include/ecs/config.hpp` | `WorldConfig`, `Phase` |
| `include/ecs/component.hpp` | flags, traits, `ECS_COMPONENT` |
| `include/ecs/world.hpp` | `World` |
| `include/ecs/query.hpp` | `Query`, `Exclude` |
| `include/ecs/system.hpp` | system traits, `SystemContext`, `ECS_SYSTEM` |
| `include/ecs/observer.hpp` | `OnAdded`/`OnModified`/`OnRemoved` |
| `include/ecs/macros.hpp` | macro umbrella |
| `include/ecs/ecs.hpp` | umbrella |
| `src/*.cpp` + private headers under `src/` | implementation |
| `tests/test_*.cpp` | Google Test |
| `tools/codegen/` | registration codegen |
| `samples/consume/` | small install smoke sample |

---

### Task 1: CMake skeleton + Google Test smoke

**Files:**
- Create: `CMakeLists.txt`
- Create: `include/ecs/ecs.hpp`
- Create: `src/world.cpp`
- Create: `tests/CMakeLists.txt`
- Create: `tests/test_smoke.cpp`

**Interfaces:**
- Consumes: nothing
- Produces: target `ECSFramework` (alias `ECSFramework::ECSFramework`), executable `ecs_tests`, CTest discovery

- [ ] **Step 1: Write the failing test**

```cpp
// tests/test_smoke.cpp
#include <gtest/gtest.h>
#include <ecs/ecs.hpp>

TEST(Smoke, LibraryLinksAndNamespaceExists) {
    EXPECT_STREQ(ecs::kLibraryName, "ECSFramework");
}
```

```cpp
// include/ecs/ecs.hpp — only the include guard in this step; kLibraryName is NOT defined yet
#pragma once
```

- [ ] **Step 2: Run test to verify it fails**

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Debug
```

Expected: compile error `kLibraryName` is not a member of `ecs`.

- [ ] **Step 3: Write minimal implementation**

`.gitignore` and `tools/githooks/pre-commit` already exist — do not overwrite them.

Root `CMakeLists.txt` (after `project(...)`, pin hooks so every configure of a git clone enables the pre-commit test gate):

```cmake
if(PROJECT_IS_TOP_LEVEL AND EXISTS "${CMAKE_SOURCE_DIR}/.git")
    execute_process(
        COMMAND git config core.hooksPath tools/githooks
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
endif()
```

Root `CMakeLists.txt` continued:

```cmake
cmake_minimum_required(VERSION 3.24)
project(ECSFramework VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(ECS_BUILD_TESTS "Build unit tests" ${PROJECT_IS_TOP_LEVEL})
option(ECS_BUILD_SHARED "Build shared library" OFF)
option(ECS_BUILD_CODEGEN "Build codegen tool" ${PROJECT_IS_TOP_LEVEL})

if(ECS_BUILD_SHARED)
    set(ECS_LIB_TYPE SHARED)
else()
    set(ECS_LIB_TYPE STATIC)
endif()

add_library(ECSFramework ${ECS_LIB_TYPE}
    src/world.cpp
)
add_library(ECSFramework::ECSFramework ALIAS ECSFramework)

target_include_directories(ECSFramework
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_compile_features(ECSFramework PUBLIC cxx_std_20)

if(MSVC)
    target_compile_options(ECSFramework PRIVATE /W4 /WX /permissive- /Zc:preprocessor)
endif()

if(ECS_BUILD_SHARED)
    target_compile_definitions(ECSFramework PUBLIC ECS_SHARED PRIVATE ECS_BUILDING)
endif()

if(ECS_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
```

`include/ecs/ecs.hpp`:

```cpp
#pragma once

namespace ecs {
inline constexpr const char* kLibraryName = "ECSFramework";
}
```

`src/world.cpp` — empty translation unit with `#include <ecs/ecs.hpp>` so the lib is not empty.

`tests/CMakeLists.txt`: FetchContent googletest **GIT_TAG v1.15.2**, `gtest_force_shared_crt ON`, executable `ecs_tests` linking `ECSFramework` + `GTest::gtest_main`, `gtest_discover_tests`, MSVC `/W4 /WX` on our test sources only.

- [ ] **Step 4: Run tests and make sure they pass**

```powershell
cmake --build build --config Debug
ctest --test-dir build -C Debug --output-on-failure
.\build\tests\Debug\ecs_tests.exe
```

Expected: PASS, `ecs_tests` binary exists.

- [ ] **Step 5: Commit**

```powershell
git add CMakeLists.txt include/ecs/ecs.hpp src/world.cpp tests
git commit -m "build: CMake library skeleton and Google Test smoke"
```

---

### Task 2: Status, Entity, WorldConfig

**Files:**
- Create: `include/ecs/status.hpp`
- Create: `include/ecs/entity.hpp`
- Create: `include/ecs/config.hpp`
- Create: `tests/test_entity.cpp`
- Modify: `include/ecs/ecs.hpp` (include the new headers)
- Modify: `tests/CMakeLists.txt` if sources are globbed; otherwise add `test_entity.cpp`

**Interfaces:**
- Consumes: Task 1 targets
- Produces: `ecs::Status`, `ecs::Result<T>`, `ecs::Entity`, `ecs::kNullEntity`, id aliases, `ecs::Phase`, `ecs::WorldConfig` — signatures **exactly** as in `docs/design.md`

- [ ] **Step 1: Write the failing tests**

```cpp
#include <gtest/gtest.h>
#include <ecs/entity.hpp>
#include <ecs/status.hpp>
#include <ecs/config.hpp>

TEST(Entity, NullIsIndexZero) {
    EXPECT_TRUE(ecs::kNullEntity.is_null());
    EXPECT_EQ(ecs::kNullEntity.index, 0u);
}

TEST(Entity, EqualityAndOrder) {
    ecs::Entity a{1, 0};
    ecs::Entity b{1, 0};
    ecs::Entity c{2, 0};
    ecs::Entity d{1, 1};
    EXPECT_EQ(a, b);
    EXPECT_TRUE(a < c);
    EXPECT_TRUE(a < d);
}

TEST(Status, OkIsZero) {
    EXPECT_EQ(static_cast<std::uint8_t>(ecs::Status::Ok), 0);
}

TEST(Result, OkHoldsValue) {
    ecs::Result<int> r = ecs::Result<int>::ok(7);
    EXPECT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), 7);
}

TEST(Result, ErrHoldsStatus) {
    ecs::Result<int> r = ecs::Result<int>::err(ecs::Status::InvalidEntity, "stale");
    EXPECT_FALSE(r.has_value());
    EXPECT_EQ(r.status(), ecs::Status::InvalidEntity);
    EXPECT_STREQ(r.message(), "stale");
}

TEST(Phase, OrderEarlyUpdateLate) {
    EXPECT_LT(static_cast<std::uint8_t>(ecs::Phase::Early),
              static_cast<std::uint8_t>(ecs::Phase::Update));
    EXPECT_LT(static_cast<std::uint8_t>(ecs::Phase::Update),
              static_cast<std::uint8_t>(ecs::Phase::Late));
}

TEST(WorldConfig, DefaultsMatchSpec) {
    ecs::WorldConfig c{};
    EXPECT_EQ(c.max_entities, 1048576u);
    EXPECT_EQ(c.chunk_bytes, 16384u);
    EXPECT_EQ(c.thread_count, 0u);
    EXPECT_FALSE(c.strict_unspecified_conflicts);
}
```

- [ ] **Step 2: Run test to verify it fails**

Expected: missing headers / missing types.

- [ ] **Step 3: Write minimal implementation**

Implement the types **literally** from "Core types" and "Error policy" in `docs/design.md`. `Result<T>` is value-or-status. `message()` returns `const char*` (empty string when there is none). Do not use exceptions.

- [ ] **Step 4: Run tests — PASS**

- [ ] **Step 5: Commit** `feat: add Status, Entity, Phase, WorldConfig`

---

### Task 3: Entity pool (create / destroy / generation)

**Files:**
- Create: `include/ecs/world.hpp` (entity API only at this step)
- Create: `src/entity_pool.hpp`, `src/entity_pool.cpp`
- Modify: `src/world.cpp`
- Create: `tests/test_entity_pool.cpp`
- Modify: `CMakeLists.txt` (add the cpp)

**Interfaces:**
- Consumes: `Entity`, `WorldConfig`, `Status`
- Produces:

```cpp
class World {
public:
    explicit World(WorldConfig config = {});
    World(const World&) = delete;
    World& operator=(const World&) = delete;
    World(World&&) noexcept;
    World& operator=(World&&) noexcept;
    ~World();

    [[nodiscard]] Entity create();
    Status destroy(Entity);
    [[nodiscard]] bool alive(Entity) const;
    [[nodiscard]] const WorldConfig& config() const;
    [[nodiscard]] EntityIndex living_count() const;
};
```

`create()` returns `kNullEntity` when full. Index 0 is never issued. `max_entities == 0` still constructs, but `create()` is always null. The spec does **not** say `max_entities == 0` is rejected: a constructor cannot return `Status` without exceptions, so it must not rewrite the config into a valid one. When `max_entities < 1`, `create()` is always null and `config().max_entities` stays as given; test `MaxEntitiesZeroRejectsCreate`. When `max_entities == 1`, live entities are 0 (only slot 0).

- [ ] **Step 1: Write the failing tests**

```cpp
TEST(EntityPool, EmptyWorldHasNoLiving) {
    ecs::World w;
    EXPECT_EQ(w.living_count(), 0u);
    EXPECT_FALSE(w.alive(ecs::kNullEntity));
}

TEST(EntityPool, CreateDestroyRecycleGeneration) {
    ecs::WorldConfig cfg{};
    cfg.max_entities = 8;
    ecs::World w{cfg};
    auto a = w.create();
    auto b = w.create();
    EXPECT_EQ(a.index, 1u);
    EXPECT_EQ(b.index, 2u);
    EXPECT_TRUE(w.alive(a));
    EXPECT_EQ(w.destroy(a), ecs::Status::Ok);
    EXPECT_FALSE(w.alive(a));
    EXPECT_EQ(w.destroy(a), ecs::Status::InvalidEntity);
    auto c = w.create();
    EXPECT_EQ(c.index, a.index);
    EXPECT_EQ(c.generation, a.generation + 1);
    EXPECT_FALSE(w.alive(a));
    EXPECT_TRUE(w.alive(c));
}

TEST(EntityPool, CapacityZeroAndOne) {
    ecs::WorldConfig z{}; z.max_entities = 0;
    ecs::World wz{z};
    EXPECT_TRUE(wz.create().is_null());

    ecs::WorldConfig one{}; one.max_entities = 1;
    ecs::World w1{one};
    EXPECT_TRUE(w1.create().is_null()); // only index 0 reserved
}

TEST(EntityPool, CapacityFull) {
    ecs::WorldConfig cfg{}; cfg.max_entities = 4; // indices 0..3, live max 3
    ecs::World w{cfg};
    EXPECT_FALSE(w.create().is_null());
    EXPECT_FALSE(w.create().is_null());
    EXPECT_FALSE(w.create().is_null());
    EXPECT_TRUE(w.create().is_null());
}

TEST(EntityPool, DestroyNullIsInvalid) {
    ecs::World w;
    EXPECT_EQ(w.destroy(ecs::kNullEntity), ecs::Status::InvalidEntity);
}
```

- [ ] **Step 2: FAIL** (World entity API missing)

- [ ] **Step 3: Implement** `EntityPool` as a free-list of indices 1..max-1, generation array. `World` pimpl or direct member in `src/`. Move special members defined in cpp.

- [ ] **Step 4: PASS**

- [ ] **Step 5: Commit** `feat: generational entity pool`

---

### Task 4: Component type registry

**Files:**
- Create: `include/ecs/component.hpp`
- Create: `src/component_registry.hpp`, `src/component_registry.cpp`
- Create: `tests/test_component_registry.cpp`
- Modify: `World` — `register_component<T>()`, `build()` starts assigning ids

**Interfaces:**
- Consumes: `Status`, `ComponentTypeId`
- Produces:

```cpp
enum class ComponentFlags : std::uint8_t {
    None = 0,
    OneFrame = 1 << 0,
    Singleton = 1 << 1,
};

template <typename T>
struct ComponentTraits {
    static constexpr const char* name() { return T::ecs_name; }
    static constexpr ComponentFlags flags() { return T::ecs_flags; }
};

#define ECS_COMPONENT(Type, ...) /* see macros below */
```

Macro:

```cpp
#define ECS_COMPONENT(Type, ...) \
    static_assert(std::is_trivially_copyable_v<Type>); \
    static_assert(std::is_trivially_destructible_v<Type>); \
    inline constexpr const char* ecs_name_##Type = #Type; \
    /* specialize ComponentTraits<Type> with name #Type and flags from __VA_ARGS__ */
```

The macro must accept zero or more flags: `OneFrame`, `Singleton`. Use `ecs::ComponentFlags` identifiers in the arguments: `ECS_COMPONENT(DamageEvent, ecs::ComponentFlags::OneFrame)`.

Minimum working form without preprocessor flag magic:

```cpp
template <typename T>
struct ComponentTraits {
    static constexpr const char* name() { return "UNREGISTERED"; }
    static constexpr ComponentFlags flags() { return ComponentFlags::None; }
};

#define ECS_COMPONENT_EX(Type, FlagsExpr)                                      \
    template <>                                                                \
    struct ecs::ComponentTraits<Type> {                                        \
        static constexpr const char* name() { return #Type; }                  \
        static constexpr ecs::ComponentFlags flags() { return (FlagsExpr); }   \
    };                                                                         \
    static_assert(std::is_trivially_copyable_v<Type>);                         \
    static_assert(std::is_trivially_destructible_v<Type>)

#define ECS_COMPONENT(Type) ECS_COMPONENT_EX(Type, ecs::ComponentFlags::None)
```

Plus separate macros `ECS_COMPONENT_ONEFRAME(Type)`, `ECS_COMPONENT_SINGLETON(Type)`, `ECS_COMPONENT_ONEFRAME_SINGLETON(Type)`. That is the v1 macro set; a generalized varargs form is Task 15.

`World::register_component<T>()`:
- reject when `ComponentTraits<T>::name()` is `"UNREGISTERED"` → `InvalidComponent`
- duplicate type → `DuplicateRegistration`
- duplicate name on another type → `DuplicateRegistration`
- more than 65535 types → `CapacityExceeded`

`World::build()`:
- sort names lexicographically
- assign dense `ComponentTypeId` 0..n-1
- a second `build()` is stable when the type set is the same

Tests:

```cpp
struct Position { float x, y, z; };
ECS_COMPONENT(Position);
struct Health { int v; };
ECS_COMPONENT(Health);
struct Zebra { int v; };
ECS_COMPONENT(Zebra);

TEST(ComponentRegistry, BuildAssignsIdsBySortedName) {
    ecs::World w;
    ASSERT_EQ(w.register_component<Zebra>(), ecs::Status::Ok);
    ASSERT_EQ(w.register_component<Health>(), ecs::Status::Ok);
    ASSERT_EQ(w.register_component<Position>(), ecs::Status::Ok);
    ASSERT_EQ(w.build(), ecs::Status::Ok);
    EXPECT_EQ(w.component_id<Health>().value(), 0);    // Health < Position < Zebra
    EXPECT_EQ(w.component_id<Position>().value(), 1);
    EXPECT_EQ(w.component_id<Zebra>().value(), 2);
}

TEST(ComponentRegistry, ZeroComponentsBuildOk) {
    ecs::World w;
    EXPECT_EQ(w.build(), ecs::Status::Ok);
}

TEST(ComponentRegistry, DuplicateRejected) {
    ecs::World w;
    ASSERT_EQ(w.register_component<Health>(), ecs::Status::Ok);
    EXPECT_EQ(w.register_component<Health>(), ecs::Status::DuplicateRegistration);
}

TEST(ComponentRegistry, UnregisteredTraitsRejected) {
    struct Ghost { int x; }; // no ECS_COMPONENT
    ecs::World w;
    EXPECT_EQ(w.register_component<Ghost>(), ecs::Status::InvalidComponent);
}

TEST(ComponentRegistry, OneFrameAndSingletonFlags) {
    struct Ev { int x; };
    ECS_COMPONENT_ONEFRAME(Ev);
    struct Sc { int x; };
    ECS_COMPONENT_SINGLETON(Sc);
    ecs::World w;
    ASSERT_EQ(w.register_component<Ev>(), ecs::Status::Ok);
    ASSERT_EQ(w.register_component<Sc>(), ecs::Status::Ok);
    ASSERT_EQ(w.build(), ecs::Status::Ok);
    EXPECT_TRUE(ecs::has_flag(ecs::ComponentTraits<Ev>::flags(), ecs::ComponentFlags::OneFrame));
    EXPECT_TRUE(ecs::has_flag(ecs::ComponentTraits<Sc>::flags(), ecs::ComponentFlags::Singleton));
}
```

Add `World::component_id<T>() -> Result<ComponentTypeId>` (`NotFound` before `build()`).

- [ ] **Step 2: FAIL**
- [ ] **Step 3: Implement registry in src, public API on World**
- [ ] **Step 4: PASS**
- [ ] **Step 5: Commit** `feat: component registry with name-sorted ids`

---

### Task 5: Archetype signature, graph, SoA chunks

**Files:**
- Create: `src/archetype.hpp`, `src/archetype.cpp`, `src/chunk.hpp`, `src/chunk.cpp`
- Create: `tests/test_archetype.cpp`
- Tests may use a narrow test-only internal API exposed via `ecs::detail` **not installed**. Storage unit tests may `#include` from `src/` only in `tests`, via `target_include_directories(ecs_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)`. The public `include/` does not contain that API. No `friend`.

**Interfaces:**
- Consumes: `ComponentTypeId`, `Entity`, `WorldConfig.chunk_bytes`
- Produces: `ArchetypeStore` with:
  - `ArchetypeId create_or_get(sorted signature)`
  - `edge_add(ArchetypeId, ComponentTypeId) -> ArchetypeId`
  - `edge_remove(...)`
  - `insert(ArchetypeId, Entity) -> row`
  - `erase_swap(ArchetypeId, row)`
  - typed column `void* column(ArchetypeId, ComponentTypeId)`
  - `entity_at(ArchetypeId, row)`
  - empty signature archetype id 0 exists after init

- [ ] **Step 1: Failing tests** (through the internal API, not through World):

```cpp
TEST(Archetype, EmptySignatureExists) {
    ecs::detail::ComponentInfo infos[] = { /* size/align/id for 2 dummy types */ };
    ecs::detail::ArchetypeStore store(16384, infos, 2);
    EXPECT_EQ(store.archetype_count(), 1u);
    EXPECT_EQ(store.entity_count(0), 0u);
}

TEST(Archetype, AddComponentMovesEntityAndBuildsEdge) {
    // e in {}, add type 0 → archetype {0}; add type 1 → {0,1}
    // remove type 0 → {1}
    // edges cached: second entity follows same edges, no new archetype
}

TEST(Archetype, ChunkCapacityAtLeastOne) {
    // component of size chunk_bytes/2 still yields capacity >= 1
}

TEST(Archetype, SwapRemoveKeepsPackedRows) {
    // insert 3, erase middle, remaining 2 packed, entity column consistent
}

TEST(Archetype, SoAColumnsAligned16) {
    // uintptr_t of column % 16 == 0
}
```

Write the exact test bodies against the real `detail` API, which the agent fixes in `src/archetype.hpp` in this same step **before** the cpp: header + tests first, then cpp.

- [ ] **Step 2: FAIL**
- [ ] **Step 3: Implement chunks**: header + entity column + per-component columns + dirty bitset bytes. Capacity computed so `header + entities + sum(align_up(cap*size)) + dirty_bits <= chunk_bytes`. If that cap would be 0, still allocate cap=1 (chunk may exceed `chunk_bytes` in that degenerate case) — test this.
- [ ] **Step 4: PASS**
- [ ] **Step 5: Commit** `feat: archetype graph and SoA chunks`

---

### Task 6: World component CRUD

**Files:**
- Modify: `include/ecs/world.hpp`, `src/world.cpp`
- Create: `tests/test_world_components.cpp`

**Interfaces:**
- Consumes: Tasks 3–5
- Produces: `add/set/remove/has/get/get_mut` as in spec. Structural ops **immediate** (command buffer — Task 9). `get`/`get_mut` on a stale entity → nullptr, not UB. `add` of an existing component → `AlreadyExists`. `remove` of a missing component → `NotFound`. Singleton type on an entity → `IsSingleton`. Unregistered type → `InvalidComponent`. `get_mut` marks dirty (dirty is consumed in Task 14; a public `is_modified<T>(Entity)` test hook is enough here, and it is **not** part of the public API — not `#ifdef ECS_TESTING`, and not a test-only friend. Decision: do not put `bool World::was_mutated<T>(Entity) const` on the public API. The test checks that `get_mut` returns a pointer whose write is visible to the next `get`. Test dirty bits in Task 14.)

- [ ] **Step 1: Failing tests**

```cpp
struct Position { float x, y, z; };
ECS_COMPONENT(Position);
struct Velocity { float x, y, z; };
ECS_COMPONENT(Velocity);

static ecs::World make() {
    ecs::World w;
    w.register_component<Position>();
    w.register_component<Velocity>();
    w.build();
    return w;
}

TEST(WorldComponents, AddHasGetRemove) {
    auto w = make();
    auto e = w.create();
    EXPECT_FALSE(w.has<Position>(e));
    ASSERT_EQ(w.add<Position>(e, {1, 2, 3}), ecs::Status::Ok);
    EXPECT_TRUE(w.has<Position>(e));
    ASSERT_NE(w.get<Position>(e), nullptr);
    EXPECT_EQ(w.get<Position>(e)->x, 1);
    ASSERT_EQ(w.add<Position>(e, {0, 0, 0}), ecs::Status::AlreadyExists);
    ASSERT_EQ(w.set<Position>(e, {9, 0, 0}), ecs::Status::Ok);
    EXPECT_EQ(w.get<Position>(e)->x, 9);
    *w.get_mut<Position>(e) = {4, 5, 6};
    EXPECT_EQ(w.get<Position>(e)->x, 4);
    ASSERT_EQ(w.remove<Position>(e), ecs::Status::Ok);
    EXPECT_FALSE(w.has<Position>(e));
    EXPECT_EQ(w.remove<Position>(e), ecs::Status::NotFound);
}

TEST(WorldComponents, TwoComponentsMoveArchetype) {
    auto w = make();
    auto e = w.create();
    ASSERT_EQ(w.add<Position>(e, {1, 0, 0}), ecs::Status::Ok);
    ASSERT_EQ(w.add<Velocity>(e, {0, 1, 0}), ecs::Status::Ok);
    EXPECT_TRUE(w.has<Position>(e));
    EXPECT_TRUE(w.has<Velocity>(e));
    EXPECT_EQ(w.get<Velocity>(e)->y, 1);
    ASSERT_EQ(w.remove<Position>(e), ecs::Status::Ok);
    EXPECT_FALSE(w.has<Position>(e));
    EXPECT_TRUE(w.has<Velocity>(e));
}

TEST(WorldComponents, ZeroComponentEntityAlive) {
    auto w = make();
    auto e = w.create();
    EXPECT_TRUE(w.alive(e));
    EXPECT_FALSE(w.has<Position>(e));
}

TEST(WorldComponents, InvalidEntity) {
    auto w = make();
    auto e = w.create();
    w.destroy(e);
    EXPECT_EQ(w.add<Position>(e, {}), ecs::Status::InvalidEntity);
    EXPECT_EQ(w.get<Position>(e), nullptr);
}

TEST(WorldComponents, DestroyRemovesComponents) {
    auto w = make();
    auto e = w.create();
    w.add<Position>(e, {1, 2, 3});
    w.destroy(e);
    auto e2 = w.create();
    EXPECT_EQ(e2.index, e.index);
    EXPECT_FALSE(w.has<Position>(e2));
}
```

- [ ] **Step 2: FAIL**
- [ ] **Step 3: Wire World to ArchetypeStore.** Record entity→(archetype,row) map as a dense array indexed by `EntityIndex`.
- [ ] **Step 4: PASS**
- [ ] **Step 5: Commit** `feat: world component add/remove via archetypes`

---

### Task 7: Queries

**Files:**
- Create: `include/ecs/query.hpp`
- Create: `src/query.cpp` if needed
- Create: `tests/test_query.cpp`
- Modify: `world.hpp` — `query<Cs...>()`

**Interfaces:**

```cpp
template <typename T> struct Exclude {};

class Query {
public:
    template <typename Fn>
    void each(Fn&& fn) const; // fn(Entity, Cs...)
    [[nodiscard]] std::size_t count() const;
};
```

Access rules from the spec: `T` write, `const T` read, `Exclude<T>` filter. A singleton in a query → `each` is a no-op and `count()==0`, plus a debug assert. The test expects `count()==0` without a crash when the query is built through an API that returns empty. Prefer: `world.query<SingletonType>()` is an empty query. Do not throw.

Order: archetype id ascending, row ascending.

- [ ] **Step 1: Failing tests**

```cpp
TEST(Query, EmptyWorld) {
    auto w = make();
    auto q = w.query<Position>();
    EXPECT_EQ(q.count(), 0u);
    int n = 0;
    q.each([&](ecs::Entity, Position&) { ++n; });
    EXPECT_EQ(n, 0);
}

TEST(Query, MatchesIntersectionAndExclude) {
    // 3 entities: P, P+V, P+V+Disabled; query<Position, const Velocity, Exclude<Disabled>>
    // matches exactly the P+V one
}

TEST(Query, IterationOrderByArchetypeThenRow) {
    // create in mixed order; collect entity indices; must be grouped by archetype id
    // and packed rows. Lock the order with EXPECT_EQ on a vector.
}

TEST(Query, MutableEachWrites) {
    q.each([](ecs::Entity, Position& p) { p.x = 42; });
}

TEST(Query, ConstDoesNotNeedMut) {
    auto q = w.query<const Position>();
    q.each([](ecs::Entity, const Position&) {});
}
```

- [ ] **Step 2: FAIL**
- [ ] **Step 3: Implement query cache keyed by sorted read/write/exclude id lists.** Invalidate on new archetype.
- [ ] **Step 4: PASS**
- [ ] **Step 5: Commit** `feat: typed queries over archetypes`

---

### Task 8: Singletons

**Files:**
- Modify: `world.hpp` / `world.cpp`
- Create: `tests/test_singleton.cpp`

**Interfaces:** `set_singleton` / `remove_singleton` / `has_singleton` / `singleton` / `singleton_mut` from the spec.

- [ ] **Step 1: Failing tests**

```cpp
struct Time { float dt; };
ECS_COMPONENT_SINGLETON(Time);

TEST(Singleton, SetGetRemove) {
    ecs::World w;
    w.register_component<Time>();
    w.build();
    EXPECT_FALSE(w.has_singleton<Time>());
    ASSERT_EQ(w.set_singleton<Time>({0.16f}), ecs::Status::Ok);
    ASSERT_NE(w.singleton<Time>(), nullptr);
    EXPECT_FLOAT_EQ(w.singleton<Time>()->dt, 0.16f);
    w.singleton_mut<Time>()->dt = 0.5f;
    EXPECT_FLOAT_EQ(w.singleton<Time>()->dt, 0.5f);
    ASSERT_EQ(w.remove_singleton<Time>(), ecs::Status::Ok);
    EXPECT_FALSE(w.has_singleton<Time>());
    EXPECT_EQ(w.remove_singleton<Time>(), ecs::Status::NotFound);
}

TEST(Singleton, CannotAddToEntity) {
    ecs::World w;
    w.register_component<Time>();
    w.build();
    auto e = w.create();
    EXPECT_EQ(w.add<Time>(e, {}), ecs::Status::IsSingleton);
}

TEST(Singleton, RegularComponentNotSingletonApi) {
    auto w = make();
    EXPECT_EQ(w.set_singleton<Position>({1, 2, 3}), ecs::Status::NotSingleton);
}

TEST(Singleton, QueryIgnoresSingletonType) {
    ecs::World w;
    w.register_component<Time>();
    w.build();
    w.set_singleton<Time>({1});
    EXPECT_EQ(w.query<Time>().count(), 0u);
}
```

- [ ] **Step 2: FAIL**
- [ ] **Step 3: Store singletons in a dense array by ComponentTypeId, not in archetypes.**
- [ ] **Step 4: PASS**
- [ ] **Step 5: Commit** `feat: singleton components`

---

### Task 9: Command buffer (deferred structural ops during update)

Systems do not exist yet. Introduce `World::begin_frame()` / `end_frame()` as the inside of `update`. A public test hook is unnecessary if an empty `update(float)` exists immediately.

**Files:**
- Modify: `world.hpp` — `Status update(float dt); FrameIndex frame() const;`
- Create: `src/command_buffer.hpp`, `src/command_buffer.cpp`
- Create: `tests/test_command_buffer.cpp`

**Interfaces:**
- Outside `update` — immediate (as now).
- Inside `update` — there are no caller systems yet, so the buffer is empty. To test deferral **before** Task 11, do not add a test helper in `tests` via `friend World`. Do not publish `World::defer(Fn)`. Task 9 tests check: `update` increments `frame`; `update` without `build` calls `build` itself; 0 systems is ok.

Full deferral tests are Task 11 (systems call `ctx.create`). In Task 9, implement the buffer types and playback API, and cover `detail::CommandBuffer` with unit tests:

```cpp
TEST(CommandBuffer, PlaybackOrderIsRecordOrder) {
    // record create, add, remove, destroy; play on a World; observe living/components
}

TEST(CommandBuffer, AddThenRemoveSameFrameNetZero) {
}

TEST(CommandBuffer, DestroyInvalidatesLaterAddOnSameHandle) {
    // add after destroy in same buffer → InvalidEntity on playback of add
}
```

`tests` include `src/` private header.

- [ ] **Step 2: FAIL**
- [ ] **Step 3: Implement CommandBuffer ops: Create, Destroy, Add(bytes+type), Remove(type), SetSingleton, RemoveSingleton.** Playback applies to World immediately-mode internals.
- [ ] **Step 4: PASS** plus `TEST(WorldUpdate, EmptyIncrementsFrame)`
- [ ] **Step 5: Commit** `feat: command buffer and empty world.update`

---

### Task 10: OneFrame lifetime

**Files:**
- Modify: `world.cpp` end of `update`
- Create: `tests/test_oneframe.cpp`

**Interfaces:** after all systems (none yet) and before `frame++`, strip every OneFrame component and OneFrame singleton. Order: `ComponentTypeId` ascending, then entity index ascending.

- [ ] **Step 1: Failing tests**

```cpp
struct Hit { int dmg; };
ECS_COMPONENT_ONEFRAME(Hit);
struct FrameEvt { int n; };
ECS_COMPONENT_ONEFRAME_SINGLETON(FrameEvt);

TEST(OneFrame, RemovedAtEndOfUpdate) {
    ecs::World w;
    w.register_component<Hit>();
    w.build();
    auto e = w.create();
    ASSERT_EQ(w.add<Hit>(e, {5}), ecs::Status::Ok);
    EXPECT_TRUE(w.has<Hit>(e));
    ASSERT_EQ(w.update(0.016f), ecs::Status::Ok);
    EXPECT_FALSE(w.has<Hit>(e));
}

TEST(OneFrame, SingletonRemovedAtEndOfUpdate) {
    ecs::World w;
    w.register_component<FrameEvt>();
    w.build();
    w.set_singleton<FrameEvt>({1});
    w.update(0.016f);
    EXPECT_FALSE(w.has_singleton<FrameEvt>());
}

TEST(OneFrame, RegularComponentSurvives) {
    auto w = make();
    auto e = w.create();
    w.add<Position>(e, {1, 2, 3});
    w.update(0.016f);
    EXPECT_TRUE(w.has<Position>(e));
}

TEST(OneFrame, ZeroEntitiesNoCrash) {
    ecs::World w;
    w.register_component<Hit>();
    w.build();
    EXPECT_EQ(w.update(0.016f), ecs::Status::Ok);
}
```

Observers for OneFrame are Task 14; this task only strips.

- [ ] **Step 2: FAIL**
- [ ] **Step 3: Implement strip in update()**
- [ ] **Step 4: PASS**
- [ ] **Step 5: Commit** `feat: OneFrame component stripping`

---

### Task 11: Systems + phases

**Files:**
- Create: `include/ecs/system.hpp`
- Modify: `world.hpp` — `register_system<T>()`, `system_id<T>()`
- Create: `src/scheduler.hpp` (stub waves: serial per phase)
- Create: `tests/test_systems.cpp`

**Interfaces:**

```cpp
template <typename... Ts> struct Reads {};
template <typename... Ts> struct Writes {};
template <typename... Ts> struct Excludes {};
template <typename... Ts> struct DependsOn {};

class SystemContext { /* spec */ };

// System type example in tests:
struct EarlySys {
    static constexpr ecs::Phase phase = ecs::Phase::Early;
    using Writes = ecs::Writes<Position>;
    inline static int ran = 0;
    void update(ecs::SystemContext& ctx) {
        ++ran;
        ctx.each([&](ecs::Entity, Position& p) { p.x += ctx.dt(); });
    }
};
```

`register_system<T>()` duplicate → `DuplicateRegistration`. After `build()`, `SystemId` is **name** sort order. System name: `SystemTraits<T>::name()`. The macro comes later; for now:

```cpp
template <typename T>
struct SystemTraits {
    static constexpr const char* name() { return T::ecs_name; }
    static constexpr Phase phase() {
        if constexpr (requires { T::phase; }) return T::phase;
        else return Phase::Update;
    }
};
```

In tests, `static constexpr const char* ecs_name = "EarlySys";`.

Phase order: append markers to an array when the system runs.

- [ ] **Step 1: Failing tests**

```cpp
TEST(Systems, PhaseOrderEarlyUpdateLate) {
    // three systems append their phase to a vector<int>
    // expect {0,1,2}
}

TEST(Systems, DefaultPhaseIsUpdate) {
}

TEST(Systems, ZeroSystemsUpdateOk) {
}

TEST(Systems, EachWritesThroughContext) {
    // one entity Position.x=0, dt=0.5, expect 0.5
}

TEST(Systems, SystemIdsSortedByName) {
    // register ZebraSys then AlphaSys; Alpha id 0
}

TEST(Systems, StructuralCreateDeferredUntilAfterSystem) {
    // system ctx.create(); during each() living_count still old;
    // after update living_count +1
}
```

Deferral test: `living_count()` during `update`, read from the system through `ctx.world().living_count()`, sees the pre-playback count. Lock that in the test.

- [ ] **Step 2: FAIL**
- [ ] **Step 3: Implement serial scheduler by phase, command merge after each system (wave size 1). Parallel — Task 13.**
- [ ] **Step 4: PASS**
- [ ] **Step 5: Commit** `feat: systems and Early/Update/Late phases`

---

### Task 12: Dependencies + cycle detection

**Files:**
- Modify: `src/scheduler.cpp`
- Create: `tests/test_dependencies.cpp`

**Interfaces:** `DependsOn<Other...>`. `build()` / `update` → `CycleDetected`. `Result`/`Status` message: `"A -> B -> C -> A"`. Add `const char* World::last_error() const`.

- [ ] **Step 1: Failing tests**

```cpp
TEST(Deps, ExplicitRunsBefore) {
    // B DependsOn<A>; both record order; expect A then B
}

TEST(Deps, DiamondNoCycle) {
    // C depends A, D depends A, E depends C and D
}

TEST(Deps, CycleTwo) {
    // A depends B, B depends A
    ecs::World w;
    // register...
    EXPECT_EQ(w.build(), ecs::Status::CycleDetected);
    EXPECT_STREQ(w.last_error(), "A -> B -> A"); // names from traits, sorted cycle start = lexicographically smallest name on the cycle
}

TEST(Deps, CycleThree) {
    EXPECT_TRUE(std::string(w.last_error()).find("->") != std::string::npos);
}

TEST(Deps, SelfDependencyIsCycle) {
}

TEST(Deps, EarlyDependsOnLateIsCycle) {
    // implicit phase barrier
}

TEST(Deps, LateDependsOnEarlyOk) {
}

TEST(Deps, UnregisteredDependsOnIsInvalidSystem) {
}
```

Cycle normalization: start the string at the lexicographically smallest name on the cycle, then follow edges. Tests depend on this rule — record it in `docs/design.md` in one sentence if it is not there yet (add it to the design; it is a contract clarification).

- [ ] **Step 2: FAIL**
- [ ] **Step 3: Kahn per phase; leftover → reconstruct cycle.** A dummy barrier is unnecessary: phases are separate, plus a check of an Early←Late edge.
- [ ] **Step 4: PASS**
- [ ] **Step 5: Commit** `feat: system dependency DAG and cycle reporting`

---

### Task 13: Access conflicts, waves, parallel determinism

**Files:**
- Modify: `src/scheduler.cpp`, `src/thread_pool.hpp`, `src/thread_pool.cpp`
- Create: `tests/test_parallel.cpp`
- Modify: `WorldConfig.thread_count` already exists

**Interfaces:**
- Conflict: a shared component, at least one Write (including a singleton write).
- Default: edge from the lower `SystemId` to the higher one.
- Strict: `build()` fails; the message contains both system names and the component name.
- Thread pool: N workers. A wave with 1 system does not spawn extra synchronization, and the result is the same.
- `state_hash()` — implement in this task if it does not exist yet.

- [ ] **Step 1: Failing tests**

```cpp
TEST(Parallel, IndependentSystemsSameHash1AndNThreads) {
    ecs::WorldConfig c1{}; c1.thread_count = 1;
    ecs::WorldConfig c8{}; c8.thread_count = 8;
    // same registrations, same 1000 entities, two systems writing different components
    auto h1 = run(c1);
    auto h8 = run(c8);
    EXPECT_EQ(h1, h8);
}

TEST(Parallel, RepeatedRunsIdentical) {
    // 20 runs thread_count=4, all hashes equal
}

TEST(Parallel, ConflictingWritersSerializedBySystemId) {
    // both write Position, no DependsOn; order of increments must match id order
}

TEST(Parallel, StrictUnspecifiedConflictFailsBuild) {
    cfg.strict_unspecified_conflicts = true;
    EXPECT_EQ(w.build(), ecs::Status::Internal); // or a dedicated status — use Internal only if spec has no other; spec does not have Conflict. Add Status::AccessConflict in this task and document in design.md.
}

TEST(StateHash, EmptyWorldStable) {
    ecs::World a, b;
    a.build(); b.build();
    EXPECT_EQ(a.state_hash(), b.state_hash());
}

TEST(StateHash, ComponentBytesChangeHash) {
}
```

Add `Status::AccessConflict` to `status.hpp` and to the spec table.

- [ ] **Step 2: FAIL**
- [ ] **Step 3: Implement greedy waves (spec scheduler algorithm step 5). Thread pool with packed task array, join after wave. TLS command buffers merged by SystemId.** No `rand`. Hash: FNV-1a 64 as in the spec.
- [ ] **Step 4: PASS**
- [ ] **Step 5: Commit** `feat: parallel waves with deterministic hashes`

---

### Task 14: Observers OnAdded / OnModified / OnRemoved

**Files:**
- Create: `include/ecs/observer.hpp`
- Modify: `world.hpp` — `observer<Event, Fn>`
- Create: `tests/test_observers.cpp`

**Interfaces:** as in the spec. Destroy: the entity is alive during every OnRemoved, and the generation bumps after. OnModified does not fire on add. OneFrame strip fires OnRemoved.

- [ ] **Step 1: Failing tests**

```cpp
TEST(Observer, OnAddedFiresAfterAdd) {}
TEST(Observer, OnRemovedFiresWithLastValue) {}
TEST(Observer, DestroyFiresOnRemovedForEachComponentSortedByTypeId) {}
TEST(Observer, OnModifiedOnSetAndGetMutNotOnAdd) {}
TEST(Observer, QueryEachMutableMarksModified) {}
TEST(Observer, QueryConstDoesNotMarkModified) {}
TEST(Observer, OneFrameStripFiresOnRemoved) {}
TEST(Observer, LambdaOrderIsRegistrationOrder) {}
TEST(Observer, ObserverMayEnqueueAdd) {}
TEST(Observer, ZeroObserversNoCostPath) {}
```

Each TEST has a full body: register components, attach a lambda that pushes into a `vector`, compare.

- [ ] **Step 2: FAIL**
- [ ] **Step 3: Dirty bitset drain after each wave; structural events after command playback. Recursive drain with ceiling 1'000'000.**
- [ ] **Step 4: PASS**
- [ ] **Step 5: Commit** `feat: component add/modify/remove observers`

---

### Task 15: Macros for easy systems

**Files:**
- Create: `include/ecs/macros.hpp`
- Modify: `include/ecs/ecs.hpp` to include macros
- Create: `tests/test_macros.cpp`

**Interfaces:**

```cpp
#define ECS_SYSTEM_NAME(Type) \
    static constexpr const char* ecs_name = #Type

// User code:
struct MovementSystem {
    ECS_SYSTEM_NAME(MovementSystem);
    static constexpr ecs::Phase phase = ecs::Phase::Update;
    using Reads = ecs::Reads<Velocity>;
    using Writes = ecs::Writes<Position>;
    using DependsOn = ecs::DependsOn<InputSystem>;
    void update(ecs::SystemContext& ctx);
};
```

Additionally, one macro that generates the using-aliases:

```cpp
#define ECS_SYSTEM(Type, PhaseExpr, ...) \
    struct Type { \
        static constexpr const char* ecs_name = #Type; \
        static constexpr ecs::Phase phase = (PhaseExpr); \
        /* __VA_ARGS__ are using-declarations already written by user? keep simple */ \
        void update(ecs::SystemContext& ctx); \
    }
```

Do not grow the macro into a DSL. v1 canon: `ECS_COMPONENT*` (already present) + `ECS_SYSTEM_NAME` + typed `using` members. Check that a system declared with the macro registers and lands in the schedule.

- [ ] **Step 1: Failing test** — a system declared with the macro runs in Late and `DependsOn` another system.
- [ ] **Step 2: FAIL**
- [ ] **Step 3: Implement macros, no static constructors**
- [ ] **Step 4: PASS**
- [ ] **Step 5: Commit** `feat: registration macros for components and systems`

---

### Task 16: Codegen tool

**Files:**
- Create: `tools/codegen/main.cpp`, `tools/codegen/CMakeLists.txt`
- Create: `cmake/EcsRegister.cmake`
- Create: `tests/codegen/in/components.hpp`, `tests/codegen/in/systems.hpp`
- Create: `tests/test_codegen.cpp` (golden file)

**Interfaces:**
- CLI: `ecs_codegen --input a.hpp --input b.hpp --output register_all.cpp`
- Scans lines `ECS_COMPONENT(` / `ECS_COMPONENT_EX(` / `ECS_COMPONENT_ONEFRAME(` / `ECS_COMPONENT_SINGLETON(` / `ECS_SYSTEM_NAME(` / `struct Foo` with `ecs_name`. A simple text scan, not a full C++ parser.
- Output:

```cpp
// AUTOGENERATED — do not edit
#include <ecs/ecs.hpp>
#include "..."
void ecs_register_all(ecs::World& world) {
    world.register_component<Health>();
    world.register_component<Position>();
    // sorted
    world.register_system<AlphaSys>();
    world.register_system<ZebraSys>();
}
```

- Determinism: the same inputs → byte-identical stdout/file (LF).
- CMake: `ecs_generate_registration(TARGET t HEADERS ...)` custom command.

- [x] **Step 1: Golden test** — run the tool in a CMake fixture, `EXPECT_EQ` against `tests/codegen/golden/register_all.cpp`.
- [x] **Step 2: FAIL** (tool missing)
- [x] **Step 3: Implement scanner + writer, no 3rd party**
- [x] **Step 4: PASS** including byte-identical second run
- [x] **Step 5: Commit** `feat: deterministic system/component codegen`

---

### Task 17: Install / export / consume without internals

**Files:**
- Modify: root `CMakeLists.txt` — `install(TARGETS)`, `install(DIRECTORY include/ecs)`, `configure_package_config_file`, `write_basic_package_version_file`, export `ECSFrameworkTargets`
- Create: `cmake/ECSFrameworkConfig.cmake.in`
- Create: `samples/consume/CMakeLists.txt`, `samples/consume/main.cpp`
- Create: `tests/test_public_headers.cpp` — `#include <ecs/ecs.hpp>` only, no `src/`

**Interfaces:**
- `cmake --install build --prefix dist`
- Caller: `CMAKE_PREFIX_PATH=dist` + `find_package(ECSFramework CONFIG REQUIRED)` + link the alias.
- `samples/consume` does **not** add `src/` to the include path. `#include <archetype.hpp>` must not find a file.

- [x] **Step 1: Failing** — install rules missing, consume sample fails `find_package`
- [x] **Step 2: Implement install**
- [x] **Step 3: Configure extra CMake build of `samples/consume` in a test or documented ctest fixture `tests/consume_check.cmake`:**

```cmake
# executed via add_test COMMAND ${CMAKE_COMMAND} -P
```

Simpler: `add_test(NAME consume_sample COMMAND ...)` that configures and builds the sample against the install prefix. Make that a working ctest.

- [x] **Step 4: PASS**, and `samples/consume` links the static library
- [x] **Step 5: Commit** `build: CMake package export and consume sample`

---

### Task 18: Boundary and stress battery

**Files:**
- Create: `tests/test_limits.cpp`
- Create: `tests/test_determinism.cpp`

No new functionality — tests only. If the code has a hole, fix it in the same commit as the test.

Required TESTs:

```
Limits.ZeroComponentsZeroSystems
Limits.SingleComponentSingleEntitySingleSystem
Limits.MaxEntitiesFillAndFail
Limits.RecycleThousandTimes
Limits.Register1024ComponentTypes   // generated structs via template<int N> TypeN + name traits specialization in a loop using a ComponentDesc runtime API? 
```

Do not write 1024 macros for 1024 types. Add **runtime** registration for the stress test (not a replacement for the macros):

```cpp
Status World::register_component_desc(ComponentDesc desc);
struct ComponentDesc {
    const char* name;
    std::uint16_t size;
    std::uint16_t align;
    ComponentFlags flags;
};
```

Is this public API? It does not need to be. Do not use `friend`. Put `register_component_desc` where tests can call it without installing `ecs/detail`. The test links the detail sources.

Also:

```
Limits.ComponentTypeIdExhaustion  // 65536th desc → CapacityExceeded (may be simulated by filling the registry to max without real columns — desc size 1)
Limits.ManyComponentsOnOneEntity  // add 32 types
Limits.EmptyQueryAndEmptyEach
Deps.CycleMessageStableAcrossRebuilds
Parallel.HashIndependentOfThreadCount
OneFrame.ManyEntitiesStrippedDeterministic
Observers.DestroyOrderMatchesTypeIdThenEntityIndex
```

`register_component_desc` is described in `docs/design.md` as an internal testing hook, not as a required call-site API.

- [x] **Step 1: Write all tests (they fail or already pass)**
- [x] **Step 2: Run; fix production code until green**
- [x] **Step 3: Commit** `test: boundary and determinism battery`

---

### Task 19: Umbrella polish + integration skill

**Files:**
- Modify: `include/ecs/ecs.hpp` — include every public header
- Create: `.grok/skills/ecs-framework/SKILL.md` (or the path this repo uses for project skills: `.grok/skills/ecs-framework/SKILL.md`)
- Modify: `README.md` if the commands or the example drifted from the code
- Modify: `AGENTS.md` only if the build commands changed

**Skill contents (required sections, no copy of the internals):**

1. When to apply: calling ECSFramework from C++ via the CMake package.
2. CMake: `find_package`, link the alias, do not include `src/`.
3. Components: `ECS_COMPONENT*`, trivially copyable, kinds.
4. Systems: type + `update` + phase + DependsOn; Early/Update/Late, in that order.
5. Codegen `ecs_generate_registration`.
6. Observers and OneFrame.
7. Determinism: `dt` from the caller, no unordered containers, hash for regressions.
8. Do not: patch the framework, static-init registration, write a component without `Writes`, depend on order inside a wave.
9. References: `docs/design.md`, `include/ecs/`.

Write the skill densely. Do not duplicate the Kahn algorithm.

- [x] **Step 1: Write skill file**
- [x] **Step 2: Grep public headers vs design — no undocumented symbols; no `unordered` in `src/`**
- [x] **Step 3: Full test run Debug**
- [x] **Step 4: Commit** `docs: library usage skill and API umbrella`

---

## Self-review

| Spec section | Task |
|--------------|------|
| CMake package / static default / no 3rd party | 1, 17 |
| Entity generations, limits | 2, 3, 18 |
| Component registry, names, flags | 4, 15 |
| Archetypes / chunks | 5, 6 |
| Queries | 7 |
| Singletons | 8 |
| Command buffer | 9, 11 |
| OneFrame | 10, 14 |
| Systems, phases | 11, 15 |
| Deps + cycles | 12 |
| Parallel + determinism | 13, 18 |
| Observers | 14 |
| Codegen | 16 |
| Consume without internals | 17 |
| Skill | 19 |

Contract clarifications a task adds to the design (do them in that same task): cycle-string normalization; `Status::AccessConflict`; `last_error()`; internal `register_component_desc`.

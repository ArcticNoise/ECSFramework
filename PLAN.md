# ECSFramework Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Реализовать детерминированный archetype-ECS (C++20, CMake, Google Test) с фазами Early/Update/Late, параллельным планировщиком, OneFrame/singleton, наблюдателями и поставкой в движок как CMake-пакет.

**Architecture:** Публичный API только в `include/ecs`. Хранение — архетипы и SoA-чанки. Ids типов назначаются на `World::build()` сортировкой имён. Планировщик строит волны внутри фазы, конфликты write/read сериализует детерминированно, циклы возвращает как `Status::CycleDetected` с путём. `thread_count` не влияет на `state_hash()`.

**Tech Stack:** C++20, MSVC 2022, CMake ≥ 3.24, Google Test (только tests), STL, без production-зависимостей.

**Spec:** `docs/design.md`

## Global Constraints

- C++20, `/permissive-`, `/W4 /WX` на нашем коде, без исключений, RTTI не требуется.
- Production: ноль сторонних библиотек. Google Test — FetchContent, pin, не install.
- Компоненты v1: trivially copyable и trivially destructible.
- Запрещены `std::unordered_*` для порядка итерации, id, schedule; запрещён `typeid` как идентичность; запрещена static-init регистрация как единственный путь.
- Namespace `ecs`. Публичные заголовки — только список из spec.
- Дефолтный артефакт — static library `ECSFramework::ECSFramework`.
- Каждая задача — TDD: падающий тест → минимум кода → зелёный → коммит.
- Не отмечать чекбокс задачи, пока её тесты не зелёные.
- Коммит при красных тестах запрещён. Это enforce'ит `tools/githooks/pre-commit` (CTest Debug). `git commit --no-verify` запрещён. Пока нет `CMakeLists.txt`, хук пропускает прогон тестов.
- После каждого изменения C++ файла — `clang-format -i --style=file`. Стиль: корневой `.clang-format` (уже есть, не пересоздавать). Хук гоняет `--dry-run --Werror` по staged C++ и блокирует коммит, если формат не совпал.

## File map

Создаются по мере задач (не заранее пустыми «на будущее»):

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
| `samples/consume/` | крошечный consumer для install-теста |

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

Expected: PASS, binary exists for VS/ReSharper.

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
- Produces: `ecs::Status`, `ecs::Result<T>`, `ecs::Entity`, `ecs::kNullEntity`, id aliases, `ecs::Phase`, `ecs::WorldConfig` — сигнатуры **точно** как в `docs/design.md`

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

Реализовать типы **буквально** из раздела «Core types» и «Error policy» в `docs/design.md`. `Result<T>` — value-or-status, `message()` возвращает `const char*` (пустая строка если нет). Не использовать исключения.

- [ ] **Step 4: Run tests — PASS**

- [ ] **Step 5: Commit** `feat: add Status, Entity, Phase, WorldConfig`

---

### Task 3: Entity pool (create / destroy / generation)

**Files:**
- Create: `include/ecs/world.hpp` (пока только entity API)
- Create: `src/entity_pool.hpp`, `src/entity_pool.cpp`
- Modify: `src/world.cpp`
- Create: `tests/test_entity_pool.cpp`
- Modify: `CMakeLists.txt` (добавить cpp)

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

`create()` при переполнении возвращает `kNullEntity`. Index 0 никогда не выдаётся. `max_entities == 0` — объект строится, но `create()` всегда null; **нет**: spec говорит `max_entities == 0` rejected. Конструктор при `max_entities == 0` приводит конфиг к валидному состоянию нельзя — хранить флаг invalid. Проще: при `max_entities < 1` `create()` всегда null и `config().max_entities` сохраняется как передано; тест `MaxEntitiesZeroRejectsCreate`. При `max_entities == 1` живых сущностей 0 (только слот 0).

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
- Modify: `World` — `register_component<T>()`, `build()` начинает назначать id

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

Макрос:

```cpp
#define ECS_COMPONENT(Type, ...) \
    static_assert(std::is_trivially_copyable_v<Type>); \
    static_assert(std::is_trivially_destructible_v<Type>); \
    inline constexpr const char* ecs_name_##Type = #Type; \
    /* specialize ComponentTraits<Type> with name #Type and flags from __VA_ARGS__ */
```

Реализация макроса должна принимать 0+ флагов: `OneFrame`, `Singleton`. Использовать `ecs::ComponentFlags` identifiers в аргументах: `ECS_COMPONENT(DamageEvent, ecs::ComponentFlags::OneFrame)`.

Минимальный рабочий вариант без препроцессорной магии флагов:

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

И отдельные макросы `ECS_COMPONENT_ONEFRAME(Type)`, `ECS_COMPONENT_SINGLETON(Type)`, `ECS_COMPONENT_ONEFRAME_SINGLETON(Type)`. Это v1 макросов; обобщённый varargs — Task 15.

`World::register_component<T>()`:
- отказывает, если `ComponentTraits<T>::name()` это `"UNREGISTERED"` → `InvalidComponent`
- duplicate type → `DuplicateRegistration`
- duplicate name другой тип → `DuplicateRegistration`
- больше 65535 типов → `CapacityExceeded`

`World::build()`:
- сортирует имена лексикографически
- назначает dense `ComponentTypeId` 0..n-1
- повторный `build()` стабилен, если набор типов тот же

Тесты:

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

Добавить `World::component_id<T>() -> Result<ComponentTypeId>` (`NotFound` до `build()`).

- [ ] **Step 2: FAIL**
- [ ] **Step 3: Implement registry in src, public API on World**
- [ ] **Step 4: PASS**
- [ ] **Step 5: Commit** `feat: component registry with name-sorted ids`

---

### Task 5: Archetype signature, graph, SoA chunks

**Files:**
- Create: `src/archetype.hpp`, `src/archetype.cpp`, `src/chunk.hpp`, `src/chunk.cpp`
- Create: `tests/test_archetype.cpp`
- Tests may use a narrow test-only friend or internal API exposed via `ecs::detail` **not installed**. Для unit-тестов хранилища допустим `#include` из `src/` только в `tests` через `target_include_directories(ecs_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)`. Публичный `include/` этот API не содержит.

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

- [ ] **Step 1: Failing tests** (через внутренний API, не через World):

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

Точные тела тестов писать против реального `detail` API, который агент фиксирует в `src/archetype.hpp` в этом же шаге **до** имплементации cpp: сначала заголовок + тесты, потом cpp.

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
- Produces: `add/set/remove/has/get/get_mut` as in spec. Structural ops **immediate** (command buffer — Task 9). `get`/`get_mut` на stale → nullptr, не UB. `add` существующего → `AlreadyExists`. `remove` отсутствующего → `NotFound`. Singleton type on entity → `IsSingleton`. Unregistered type → `InvalidComponent`. `get_mut` marks dirty (dirty consumed in Task 14; здесь достаточно публичного `is_modified<T>(Entity)` test hook, **не** часть public engine API — `#ifdef ECS_TESTING` или метод только в tests friend. Решение: `bool World::was_mutated<T>(Entity) const` в public API не тащить. Тест проверяет, что `get_mut` возвращает указатель, по которому запись видна следующему `get`. Dirty bits тестировать в Task 14.)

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

Правила доступа из spec: `T` write, `const T` read, `Exclude<T>` filter. Singleton в query → `each` no-op и `count()==0` плюс debug assert; тест ожидает `count()==0` без крэша, если query построен через API, которое возвращает empty. Лучше: `world.query<SingletonType>()` — пустой query. Не бросать.

Порядок: archetype id ascending, row ascending.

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

**Interfaces:** `set_singleton` / `remove_singleton` / `has_singleton` / `singleton` / `singleton_mut` из spec.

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

Ещё нет систем; ввести `World::begin_frame()` / `end_frame()` как внутренность `update`, и публичный тестовый крючок не нужен, если сразу есть пустой `update(float)`.

**Files:**
- Modify: `world.hpp` — `Status update(float dt); FrameIndex frame() const;`
- Create: `src/command_buffer.hpp`, `src/command_buffer.cpp`
- Create: `tests/test_command_buffer.cpp`

**Interfaces:**
- Вне `update` — immediate (как сейчас).
- Внутри `update` — пока нет пользовательских систем, buffer пустой. Чтобы тестировать deferral **до** Task 11, добавить тестовый helper в `tests` через friend `World`: не делать. Вместо этого: `World::defer(Fn)` **не** публиковать. Тесты Task 9 проверяют: `update` инкрементирует `frame`; `update` без `build` сам вызывает `build`; 0 systems ok.

Полноценные тесты deferral — Task 11 (системы вызывают `ctx.create`). В Task 9 реализовать buffer типы и playback API, покрыть unit-тестами `detail::CommandBuffer`:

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

**Interfaces:** после всех систем (пока пусто) и перед `frame++` снять все OneFrame компоненты и OneFrame singletons. Порядок: `ComponentTypeId` asc, затем entity index asc.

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

Observers для OneFrame — Task 14; здесь только снятие.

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

`register_system<T>()` duplicate → `DuplicateRegistration`. `SystemId` после `build()` — сортировка **имён**. Имя системы: `SystemTraits<T>::name()`, макрос позже; пока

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

В тестах `static constexpr const char* ecs_name = "EarlySys";`.

Порядок фаз: записать в массив метки при run.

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

Для теста deferral: `living_count()` во время `update` из системы — через `ctx.world().living_count()` видит pre-playback. Зафиксировать это в тесте.

- [ ] **Step 2: FAIL**
- [ ] **Step 3: Implement serial scheduler by phase, command merge after each system (wave size 1). Parallel — Task 13.**
- [ ] **Step 4: PASS**
- [ ] **Step 5: Commit** `feat: systems and Early/Update/Late phases`

---

### Task 12: Dependencies + cycle detection

**Files:**
- Modify: `src/scheduler.cpp`
- Create: `tests/test_dependencies.cpp`

**Interfaces:** `DependsOn<Other...>`. `build()` / `update` → `CycleDetected`. `Result`/`Status` message: `"A -> B -> C -> A"`. Добавить `const char* World::last_error() const`.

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

Нормализация цикла: начинать строку с лексикографически минимального имени на цикле, дальше по направлению рёбер. Тесты завязаны на это правило — записать его и в `docs/design.md` одной фразой, если ещё нет (добавить в design, это уточнение контракта).

- [ ] **Step 2: FAIL**
- [ ] **Step 3: Kahn per phase; leftover → reconstruct cycle.** Dummy barrier не нужен: фазы отдельно, плюс проверка ребра Early←Late.
- [ ] **Step 4: PASS**
- [ ] **Step 5: Commit** `feat: system dependency DAG and cycle reporting`

---

### Task 13: Access conflicts, waves, parallel determinism

**Files:**
- Modify: `src/scheduler.cpp`, `src/thread_pool.hpp`, `src/thread_pool.cpp`
- Create: `tests/test_parallel.cpp`
- Modify: `WorldConfig.thread_count` already exists

**Interfaces:**
- Конфликт: общая компонента, хотя бы один Write (включая singleton write).
- Default: ребро lower `SystemId` → higher.
- Strict: `build()` ошибка, message содержит оба имени и имя компоненты.
- Thread pool: N воркеров, wave с 1 системой не спавнит лишней синхронизации, но результат тот же.
- `state_hash()` — реализовать в этом таске, если ещё нет.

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

`Status::AccessConflict` добавить в `status.hpp` и в таблицу spec.

- [ ] **Step 2: FAIL**
- [ ] **Step 3: Implement greedy waves (spec scheduler algorithm step 5). Thread pool with packed task array, join after wave. TLS command buffers merged by SystemId.** Никакого `rand`. Hash: FNV-1a 64 по spec.
- [ ] **Step 4: PASS**
- [ ] **Step 5: Commit** `feat: parallel waves with deterministic hashes`

---

### Task 14: Observers OnAdded / OnModified / OnRemoved

**Files:**
- Create: `include/ecs/observer.hpp`
- Modify: `world.hpp` — `observer<Event, Fn>`
- Create: `tests/test_observers.cpp`

**Interfaces:** как spec. Destroy: entity alive during all OnRemoved, generation bump after. OnModified не на add. OneFrame strip стреляет OnRemoved.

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

Каждый TEST с полным телом: регистрируем компоненты, вешаем лямбду, которая пушит в `vector`, сравниваем.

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

Дополнительно один макрос, который генерирует using-алиасы:

```cpp
#define ECS_SYSTEM(Type, PhaseExpr, ...) \
    struct Type { \
        static constexpr const char* ecs_name = #Type; \
        static constexpr ecs::Phase phase = (PhaseExpr); \
        /* __VA_ARGS__ are using-declarations already written by user? keep simple */ \
        void update(ecs::SystemContext& ctx); \
    }
```

Не усложнять макрос до DSL. Канон v1: `ECS_COMPONENT*` (уже есть) + `ECS_SYSTEM_NAME` + typed `using` members. Проверить, что система с макросом регистрируется и попадает в schedule.

- [ ] **Step 1: Failing test** — система, объявленная с макросом, бежит в Late и DependsOn другой системы.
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
- Сканирует строки `ECS_COMPONENT(` / `ECS_COMPONENT_EX(` / `ECS_COMPONENT_ONEFRAME(` / `ECS_COMPONENT_SINGLETON(` / `ECS_SYSTEM_NAME(` / `struct Foo` с `ecs_name`. Простой текстовый скан, не полноценный C++ parser.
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

- Детерминизм: одинаковые входы → байтово одинаковый stdout/file (LF).
- CMake: `ecs_generate_registration(TARGET t HEADERS ...)` custom command.

- [x] **Step 1: Golden test** — прогнать tool в CMake fixture, `EXPECT_EQ` с `tests/codegen/golden/register_all.cpp`.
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
- Consumer: `CMAKE_PREFIX_PATH=dist` + `find_package(ECSFramework CONFIG REQUIRED)` + link alias.
- `samples/consume` **не** добавляет `src/` в include. Попытки `#include <archetype.hpp>` не должны находить файл.

- [x] **Step 1: Failing** — install rules missing, consume sample fails `find_package`
- [x] **Step 2: Implement install**
- [x] **Step 3: Configure extra CMake build of `samples/consume` in a test or documented ctest fixture `tests/consume_check.cmake`:**

```cmake
# executed via add_test COMMAND ${CMAKE_COMMAND} -P
```

Проще: `add_test(NAME consume_sample COMMAND ...)` который конфигурит и собирает sample против install prefix. Сделать это работающим ctest.

- [x] **Step 4: PASS**, и `samples/consume` линкуется static
- [x] **Step 5: Commit** `build: CMake package export and consume sample`

---

### Task 18: Boundary and stress battery

**Files:**
- Create: `tests/test_limits.cpp`
- Create: `tests/test_determinism.cpp`

Не новый функционал — только тесты. Если дырка в коде — fix в том же коммите, что и тест.

Обязательные TEST:

```
Limits.ZeroComponentsZeroSystems
Limits.SingleComponentSingleEntitySingleSystem
Limits.MaxEntitiesFillAndFail
Limits.RecycleThousandTimes
Limits.Register1024ComponentTypes   // generated structs via template<int N> TypeN + name traits specialization in a loop using a ComponentDesc runtime API? 
```

Для 1024 типов не писать 1024 макроса. Добавить **runtime** регистрацию для стресса (не замена макросов):

```cpp
Status World::register_component_desc(ComponentDesc desc);
struct ComponentDesc {
    const char* name;
    std::uint16_t size;
    std::uint16_t align;
    ComponentFlags flags;
};
```

Это публичный API? Для движка не нужен. Сделать `ecs::testing` friend или `register_component_desc` в `ecs/detail` **не install**. Тест линкует detail.

Также:

```
Limits.ComponentTypeIdExhaustion  // 65536th desc → CapacityExceeded (можно симулировать, заполнив registry до max без реальных колонок — desc size 1)
Limits.ManyComponentsOnOneEntity  // add 32 types
Limits.EmptyQueryAndEmptyEach
Deps.CycleMessageStableAcrossRebuilds
Parallel.HashIndependentOfThreadCount
OneFrame.ManyEntitiesStrippedDeterministic
Observers.DestroyOrderMatchesTypeIdThenEntityIndex
```

`register_component_desc` описать в `docs/design.md` как internal testing hook, не как engine API.

- [x] **Step 1: Write all tests (they fail or already pass)**
- [x] **Step 2: Run; fix production code until green**
- [x] **Step 3: Commit** `test: boundary and determinism battery`

---

### Task 19: Umbrella polish + integration skill

**Files:**
- Modify: `include/ecs/ecs.hpp` — include всех public headers
- Create: `.grok/skills/ecs-framework/SKILL.md` (или путь, который принят у пользователя для project skills: `.grok/skills/ecs-framework/SKILL.md`)
- Modify: `README.md` если команды/пример разъехались с фактом
- Modify: `AGENTS.md` только если команды сборки изменились

**Skill contents (обязательные секции, без копипасты internals):**

1. Когда применять: интеграция ECSFramework в C++ движок.
2. CMake: `find_package`, линковка alias, запрет include `src/`.
3. Компоненты: `ECS_COMPONENT*`, trivially copyable, kinds.
4. Системы: тип + `update` + phase + DependsOn; Early/Update/Late; рендер = Late.
5. Кодоген `ecs_generate_registration`.
6. Observers и OneFrame (события кадра).
7. Детерминизм: dt снаружи, не unordered, hash для регрессий.
8. Чего не делать: патчить фреймворк, static-init регистрация, писать в чужие компоненты без Writes, ждать порядок внутри волны.
9. Ссылки: `docs/design.md`, `include/ecs/`.

Skill писать плотно, без дублирования алгоритма Kahn.

- [x] **Step 1: Write skill file**
- [x] **Step 2: Grep public headers vs design — нет недокументированных символов; нет `unordered` в `src/`**
- [x] **Step 3: Full test run Debug**
- [x] **Step 4: Commit** `docs: engine-integration skill and API umbrella`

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

Уточнения контракта, которые задача вносит в design (сделать в той же задаче): нормализация строки цикла; `Status::AccessConflict`; `last_error()`; internal `register_component_desc`.

# ECSFramework

Deterministic C++20 ECS library. Shipped as a CMake package: public headers plus a static library. Implementation sources are not installed.

Architecture: [docs/design.md](docs/design.md). Agent rules: [AGENTS.md](AGENTS.md). Implementation plan: [PLAN.md](PLAN.md).

## Package

`find_package(ECSFramework)` and link `ECSFramework::ECSFramework`. The default artifact is static. `ECS_BUILD_SHARED` builds a shared library instead; it is off by default because a Windows DLL splits CRT and ABI and blocks inlining.

```cmake
find_package(ECSFramework CONFIG REQUIRED)
target_link_libraries(app PRIVATE ECSFramework::ECSFramework)
```

```cpp
#include <ecs/ecs.hpp>

ecs::World world;
world.register_component<Position>();
world.register_system<MovementSystem>();
world.build();
world.update(dt);
```

A system is a default-constructible type with `update(ecs::SystemContext&)`, a phase (`EPhase::Early`, `EPhase::Update`, or `EPhase::Late`; default `Update`), and optional `DependsOn<...>`. Early is input, spawning, and structural setup. Update is the main simulation. Late is presentation, output, rendering-like consumers, and cleanup. Registration in this repository's tests is explicit `register_*`. Headers can also use `ECS_COMPONENT` / `ECS_SYSTEM`, and `ecs_generate_registration` can emit one sorted `ecs_register_all` translation unit.

Each public type has a header named after the type (`World.hpp`, `Entity.hpp`, `EPhase.hpp`). Enumerations are `EStatus`, `EPhase`, and `EComponentFlags`. `#include <ecs/ecs.hpp>` includes every public header. The `ECS_*` macros live in `macros.hpp`.

## Build, test, install

Requirements: CMake ≥ 3.24, a C++20 compiler, and no production third-party libraries. Google Test is fetched only for tests (v1.15.2).

On MSVC the library, tests, and `ecs_codegen` compile with `/W4 /WX /permissive- /Zc:preprocessor`. Other compilers use `-Wall -Wextra -Wpedantic -Werror`.

Visual Studio 2022 (multi-config):

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Debug
ctest --test-dir build -C Debug --output-on-failure
cmake --install build --prefix dist --config Debug
```

Clang with Ninja (single-config; verified with Clang 18.1.3). `CMAKE_BUILD_TYPE` may be omitted; the installed package then has no configuration name, and a consumer must also omit `CMAKE_BUILD_TYPE`.

```bash
cmake -S . -B build -G Ninja \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
cmake --install build --prefix dist
```

`CMAKE_PREFIX_PATH` must point at the install prefix for `find_package`. The prefix contains `include/ecs`, the `ECSFramework` library (static unless `ECS_BUILD_SHARED` is on), `EcsRegister.cmake`, and `ecs_codegen` when `ECS_BUILD_CODEGEN` is on. `src/`, tests, and Google Test are not installed.

The test binary is `build/tests/Debug/ecs_tests.exe` for the Visual Studio generator and `build/tests/ecs_tests` for Ninja. `ctest` also runs `consume_sample`, which installs this build and compiles `samples/consume` against that prefix with the same C/C++ compiler. A multi-config build installs and compiles the sample with the ctest `-C` config. A single-config build uses `CMAKE_BUILD_TYPE` when it is set, and leaves it unset when this build has none.

`World::last_status()` reports `IsSingleton` when a query term is a singleton (from `update()` when a system issued the query, including a query of another `World`), and `AccessConflict` when a system reads or writes a component outside its declared `Reads` / `Writes`. `AccessConflict` stops after that wave. Structural changes made inside `query().each()` are applied when the outermost iteration returns; `has` and `get` during the iteration still see the pre-iteration world. If a deferred command fails on playback, `last_status()` is that status and `last_error()` is the enumerator name. While a system is running, worker threads do not write any world's shared `last_status()` / `last_error()`.

`observer` returns `Result<ObserverId>`. `remove_observer` drops that id and keeps the remaining registration order. Outside a system the removal is immediate, including during an observer drain: a callback that removes itself finishes, and an observer removed before its turn in that entity's snapshot does not run. Inside `update`, removals apply after the wave joins, in `SystemId` order, before observers. `set_system_enabled<T>(bool)` skips a system's `update` without rebuilding the schedule. A disable issued inside a wave takes effect on a later wave. `query` / `each` accept `Optional<T>` (nullable `T*`), `Changed<T>`, and `Added<T>`. `Changed` and `Added` bits are cleared once, at the end of a successful `update`, not after each system. `each` may omit the leading `Entity` parameter. `ctx.each` treats `T*` as `Optional<T>`.

`ECS_BUILD_BENCH` (default ON at the top level) builds `ecs_bench`, an iteration benchmark. It is not installed and it is not a ctest.

Configure sets `core.hooksPath` to `tools/githooks` when this repo is the top-level git checkout. The hook runs `clang-format --dry-run --Werror` on staged C++ (style: `.clang-format`, Allman braces, `NamespaceIndentation: All`), then `tools/check_style.py` (file-scope anonymous namespaces, no redundant blank lines, blank lines around control blocks), and then builds and runs the tests. After every `.h` / `.hpp` / `.cpp` edit, run `clang-format -i --style=file <file>` and `python3 tools/check_style.py <file>`. Do not run clang-format on Markdown.

## License

MIT. See [LICENSE](LICENSE).

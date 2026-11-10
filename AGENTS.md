# ECSFramework — agent instructions

High-performance deterministic ECS in C++20. Shipped as a CMake package. Not domain code: the framework only.

## Sources of truth

Do not copy the same fact into several files. Update the file that owns it.

| What | Where |
|------|--------|
| Architecture, API contracts, determinism, scheduler, limits | `docs/design.md` |
| Implementation order, TDD tasks | `PLAN.md` |
| How an agent works in this repo | this file |
| How to build, install, test, and call the library | `README.md` |
| How to use the public headers and CMake package | skill `ecs-framework` |

Until `PLAN.md` is done, implement only from it. Do not invent a parallel architecture. Divergence from `docs/design.md` is forbidden. If the plan and the design conflict, fix the plan; do not silently change the design. If the contract itself is wrong, edit `docs/design.md` first and say so.

## Hard rules

1. **TDD.** A failing Google Test first, then the minimum code, then refactor. Do not write the module and add tests afterwards.
2. **Production has no third-party libraries.** STL and Win32/CRT only. No Boost, EASTL, EnTT, flecs, spdlog, or fmt in `src/` or `include/`.
3. **Google Test only in `tests/`.** CMake FetchContent, pinned version, not installed with the package.
4. **Public API = `include/ecs/**`.** Consumers do not see `src/` or `ecs::detail`: neither the implementation headers nor the internal types. Do not put `src/` or `ecs/detail` on the install interface.
5. **Determinism.** See the contract in `docs/design.md`. Forbidden: `rand`, wall-clock in the simulation, `std::unordered_*` for iteration / id / schedule order, `typeid` as type identity, static-init registration as the only path.
6. **No exceptions and no required RTTI** in the library.
7. **v1 components are trivially copyable and trivially destructible.** Otherwise `static_assert` at registration.
8. **Archetypes + SoA chunks.** A sparse set is not the primary store.
9. **Systems run in parallel inside a phase.** Phases are fixed: Early → Update → Late. The framework resolves `DependsOn`. A cycle is `EStatus::CycleDetected` and a path `"A -> B -> C -> A"`.
10. **Do not patch the library from the outside.** No `#define` before an include that changes the library. No public using-declaration of a detail type.
11. **No `friend class` / `friend` on types.** Boundaries are explicit interfaces. Query, SystemContext, CommandBuffer, and tests do not reach into another type's `private`. Comparison operators are members, not friends. No exceptions.
12. **Do not commit if unit tests are red or did not run.** The checks in this file duplicate the pre-commit hook; they do not replace it. The agent runs the tests **before** `git commit`. `git commit --no-verify` and `git commit --no-gpg-sign` to skip the hook are forbidden. Exception: there is no root `CMakeLists.txt` yet (the hook skips the test run).
13. **After every C++ edit, run clang-format** (`clang-format -i --style=file <path>`). Style comes only from the root `.clang-format`. The hook checks **staged** content (`--dry-run --Werror`) and rejects the commit on a mismatch. If clang-format is not available, a C++ commit is rejected too.
14. **Comments and docs are English.** A comment stays only when it explains a non-obvious why or constraint. If the name or the logic already says what the code does, delete the comment.
15. **One public type per header.** Every public class, struct, enum, tag, and distinct type alias has its own header. Do not put two or three public types in one file. Private helpers under `src/` may stay grouped.
16. **Header name matches the type.** `World` is `World.hpp`. `EPhase` is `EPhase.hpp`. The umbrella is `include/ecs/ecs.hpp`. Macros stay in `include/ecs/macros.hpp`.
17. **Enumerations start with `E`.** Every public enum under `include/ecs` uses that prefix and has its own header named after the enum. Private enums use the same prefix.
18. **Forward-declare.** A header includes another header only when it needs a complete type. When a declaration is enough, forward-declare and include from the `.cpp`.
19. **Allman braces.** `.clang-format` sets `BreakBeforeBraces: Allman`. Short functions, lambdas, blocks, `if`s, and loops keep the brace on the next line (`AllowShortFunctionsOnASingleLine: None`, `AllowShortLambdasOnASingleLine: None`, `AllowShortBlocksOnASingleLine: Never`, `AllowShortIfStatementsOnASingleLine: Never`, `AllowShortLoopsOnASingleLine: false`). Format C++ only. Do not run clang-format on Markdown.
20. **Namespace indentation.** Every nesting level inside a namespace is indented one level. `.clang-format` sets `NamespaceIndentation: All`. Leave `IndentWidth` at 4 and `UseTab` at `Never`. A further nested namespace block is indented another level. `namespace ecs::detail` is one namespace definition, so its body is indented once.
21. **Anonymous namespaces at file scope.** In a `.cpp` file an anonymous namespace is at file scope. Never nest one inside a named namespace. Qualify names that the move hides (`ecs::detail::ComponentTypeId`). A using-declaration inside the anonymous namespace is acceptable when it is clearly simpler. Internal linkage stays.
22. **No redundant blank lines.** No blank line immediately after `{` or immediately before `}`. Never two consecutive blank lines. `.clang-format` sets `KeepEmptyLinesAtTheStartOfBlocks: false` and `MaxEmptyLinesToKeep: 1`. clang-format still keeps a blank after a namespace `{` and before a namespace `}`; do not leave those.
23. **Blank lines around control blocks.** One blank line before and after each `if` / `else` chain, `for`, `while`, `do`, and `switch`. No blank before when the block directly follows `{`. No blank after when it is directly followed by `}`. `else` and `else if` belong to the same block, with no blank between them. Comment-only lines immediately above the block stay with it. clang-format cannot express this. `tools/check_style.py` enforces rules 21–23 (Python stdlib only). The pre-commit hook runs it on staged C++ next to clang-format.

## Stack

- C++20. MSVC 2022: `/permissive-`, `/W4 /WX` on our code. Other compilers: `-Wall -Wextra -Wpedantic -Werror` on our code (library, tests, `ecs_codegen`).
- CMake ≥ 3.24. Multi-config (Visual Studio) and single-config (Ninja) both work.
- Default artifact: **static** library `ECSFramework::ECSFramework`. Shared is `ECS_BUILD_SHARED`, not the default (Windows ABI/CRT).
- Tests: Google Test. Executable `ecs_tests`.
- Codegen: in-repo `tools/codegen`, no third-party parser.

## Layout

```
include/ecs/        public headers (the only installed include root)
src/                implementation
tests/              Google Test
tools/codegen/      registration tool
tools/githooks/     versioned git hooks (core.hooksPath)
cmake/              *Config.cmake.in
docs/design.md      spec
PLAN.md             plan
```

Names: namespace `ecs`; types `PascalCase`; functions and methods `snake_case`; public type headers `PascalCase.hpp` matching the type (`World.hpp`, `EPhase.hpp`). Umbrella `ecs/ecs.hpp`. Macros in `ecs/macros.hpp`, and only `ECS_*`. Enumerations start with `E`. Whitespace, Allman braces, namespace indentation (`NamespaceIndentation: All`), and includes belong to `.clang-format`. Every nesting level inside a namespace is indented one level. Anonymous namespaces, redundant blank lines, and blank lines around control blocks belong to `tools/check_style.py` (rules 21–23).

```cpp
namespace ecs
{
    class World
    {
    };
}
```

## Commands

From the repo root.

Visual Studio 2022:

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Debug
ctest --test-dir build -C Debug --output-on-failure
```

Test binary: `build\tests\Debug\ecs_tests.exe`.

Clang + Ninja (single-config Debug):

```bash
cmake -S . -B build -G Ninja \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
```

Test binary: `build/tests/ecs_tests`.

Git hooks (required in this clone; the first top-level configure sets this):

```powershell
git config core.hooksPath tools/githooks
```

`pre-commit`, in order:

1. clang-format `--dry-run --Werror` on staged `*.h` / `*.hpp` / `*.cpp` / … (when any are staged).
2. `tools/check_style.py` on the same staged C++ (anonymous namespaces, blank lines, control-block spacing).
3. Build `ecs_tests` (Debug) and CTest — only once `CMakeLists.txt` exists. Visual Studio when that generator is available; otherwise Ninja or Unix Makefiles with `CMAKE_BUILD_TYPE=Debug`.

Red tests, unformatted C++, style-checker violations, an empty test list, a broken build, or missing clang-format or Python with staged C++: exit ≠ 0, no commit.

Format one file after an edit:

```powershell
clang-format -i --style=file path\to\file.cpp
```

If `clang-format` is not on `PATH` on Windows: `& "${env:ProgramFiles}\LLVM\bin\clang-format.exe" -i --style=file path\to\file.cpp`.

Check one file (Windows: `python`):

```powershell
python tools/check_style.py path\to\file.cpp
python tools/check_style.py --fix path\to\file.cpp
```

`--fix` rewrites rules 22 and 23. It does not move an anonymous namespace.

## Workflow

- One task from `PLAN.md` at a time. Do not check the task box until that task's tests are green.
- After each C++ edit, `clang-format -i --style=file` on that file, then `python3 tools/check_style.py` on it, before moving on.
- Commit **only** after clang-format is clean, the style checker is clean, and the tests passed. The hook checks this. Do not bypass it.
- Commit subjects: `feat:` / `test:` / `fix:` / `docs:` / `build:`. Do not mix unrelated tasks in one commit.
- A new public symbol gets a test immediately, and a line in `docs/design.md` when it is a contract.
- Required edges: 0, 1, many, max, empty world, full capacity, stale entity, empty query, dependency cycle, 1 thread vs N threads (`state_hash` matches).
- Do not add phases beyond Early / Update / Late. Do not add non-trivial components. Do not add a third-party library "for now".
- `state_hash()` and the 1-vs-N thread comparison are the parallelism oracle. Not sleep, and not "approximately equal".

## System registration

Tests use the explicit API:

```cpp
world.register_component<Position>();
world.register_system<MovementSystem>();
world.build();
world.update(dt);
```

`ECS_COMPONENT` / `ECS_SYSTEM` / `ECS_MESSAGE` plus codegen emit one translation unit sorted by name. Do not register from static constructors in headers.

Which systems belong in which phase:

- `EPhase::Early` — input, spawning, and other structural setup.
- `EPhase::Update` — main simulation logic.
- `EPhase::Late` — presentation and output, rendering-like consumers, and cleanup.

Phases run Early, then Update, then Late. Dependencies are `DependsOn<OtherSystem>`, not a manual call order.

## Do not

- Do not make the ECS header-only.
- Do not make a DLL the only way to ship.
- Do not iterate `unordered` containers, and do not use a pointer address as an order.
- Do not read `std::chrono` inside `update` for the simulation; `dt` comes from the caller.
- Do not leave a public template that requires an include of `src/`.
- Do not write the skill before the plan is finished (last task in `PLAN.md`). The skill file already exists; keep it accurate when the public API changes.
- Do not add domain components (Transform, Mesh, …) to this repository — test fixtures only.
- Do not commit with red tests or unformatted C++, and do not bypass `tools/githooks/pre-commit`.

## When to edit this file

Only when the **agent workflow** changes: build commands, bans, directory layout, the TDD ritual. Do not copy API signatures here — they live in `docs/design.md`.

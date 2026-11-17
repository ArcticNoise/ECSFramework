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

Each public type has a header named after the type (`World.hpp`, `Entity.hpp`, `EPhase.hpp`). Public enumerations start with `E` and follow that header rule. `#include <ecs/ecs.hpp>` includes every public header. The `ECS_*` macros live in `macros.hpp`.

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

`ecs_bench` is a small executable, not a test and not installed. It is built when `ECS_BUILD_BENCH` is on (the default for a top-level build). It prints median, min, and max over 10 interleaved rounds: a 1,000,000-entity three-component query, 100,000 structural add/remove pairs, the same 100,000 entities adding and removing four components in one call (`span_batch_100k`) and as four calls (`span_singles_100k`), a 250,000-entity OneFrame strip, `message_250k` (emit and read 250,000 typed messages), and smaller `plain_write`, `plain_read`, `pair_rw`, `Changed<T>`, and `Optional<T>` iterations, plus `column_span_1m` (that same 1,000,000-entity query through `each_chunk`), `parallel_each_1m` (the same query through `parallel_each` on a world whose `thread_count` is 0), and `bulk_create_100k` against `bulk_singles_100k` (one `create_n` of 100,000 entities with a component versus the same count as `create` plus `add`). After those rounds it times `relation_term_100k` against `relation_walk_100k`: 1,000 parents with 100 children each, visited with `query<RelationTo<R>>` and with `each_relation_to`. No third-party libraries.

`observer` returns `Result<ObserverId>`. `remove_observer` drops that id. Outside a system, including during a drain, removal is immediate. Inside `update` it applies after the wave joins, in `SystemId` order, before observers. `set_system_enabled<T>(bool)` skips a system without rebuilding the schedule.

`query<RelationTo<R>>(target)` visits entities that have relation R pointing at `target`, in the same order as `each_relation_to`. `query<RelationAny<R>>()` visits each source of R once. A non-empty `RelationTo<R>` passes the payload; `const R` is a read; a mutable `R` is written in place, and each visited pair is marked `Changed` and fires `OnRelationModified`. An empty relation is presence only. The term combines with component reads and writes, `Exclude`, `Optional`, `Or`, and `Changed` / `Added`. The scheduler treats it as a relation read, or a relation write when the payload is mutable.

`register_relation<R>()` stores entity-to-entity pairs in per-entity buckets. The relation type is the payload: an empty type stores no per-pair bytes, and `add_relation` / `get_relation` / `set_relation` copy or write a trivially copyable value otherwise. The source bucket maps a target index to a slot in expected O(1), in a table sized to that entity's degree, rebuilt in place when only tombstones remain; erase is swap-remove, O(1) once the slot is known. Adding N targets on one source is O(N). Destroy of a fan-out, a hub, or a chain is O(N log N) and uses a heap worklist, so a long `ChildOf` chain does not grow the C stack. Nested relation callbacks are a FIFO queue drained breadth-first. The outermost call returns after the drain. A callback still runs if an earlier callback destroyed one of its endpoints; check `alive` before using it. The 1'000'000 ceiling counts drained callbacks. Hitting it returns `Internal` from that outermost call, and destroy still removes the entity. A large fan-out with no observer storm returns `Ok`. A bucket is a paged slot, O(1) to find. When a page's last link is removed, that page is released, except one empty page kept on that direction and reused for the next link. The page-index vector stays, so add and remove of one link at an index already used stays O(1). `ECS_RELATION` drops the pair when the target is destroyed. `ECS_RELATION_CHILD` is exclusive and destroys the source (`ChildOf`). An observer that re-adds a pair whose source or target is already being destroyed gets `InvalidEntity`. A self-link is reported by both `each_relation_from` and `each_relation_to`. `each_descendants` and `each_ancestors` walk that graph breadth-first in `Entity` order, snapshot before callbacks, and skip cycles and destroyed entities. Pairs added or replaced after the program names `Added<R>` or `Changed<R>` are visible from `each_relation_added` / `each_relation_changed` and clear at the end of a successful `update`. A world that never registers a relation does not touch `each`, `add`, `remove`, or the OneFrame strip.

`save` writes a host-endian blob. Version 1 is the original layout. Version 2 adds payload bytes after each relation pair and is used only when a saved pair has a payload. Version 3 adds a dynamic-array trailer and is used only when a saved entity or prefab template has array bytes; that blob also uses the version 2 relation framing. `load` accepts all three. A version 1 or 2 blob leaves arrays absent. A version-1 pair zero-initializes a registered payload. `load` with `ELoadMode::RestoreIds` into an empty world with the same registrations restores `state_hash`, including the free-list order. `ELoadMode::Append` allocates new ids and remaps relation targets and any `Entity` fields named by `set_entity_offsets<T>` on a component, a singleton, a prefab template value, a relation payload, or a dynamic-array element. A null handle stays null; a handle missing from the blob or with a mismatched generation becomes null. The declaration is not written into the blob, so older saves still load. `RestoreIds`, `clone`, and prefab instantiate leave those fields as stored bytes. `set_serializer<T>` replaces raw component bytes. A short buffer, bad magic, unknown version, unknown component name, or a count that does not fit in the remaining bytes returns `CorruptData` or `InvalidComponent`. `load` checks the blob, including slot generations and a repeated singleton, before it touches the pool. It pauses `current_commands_`, so a `load` inside a system runs immediately and is not queued. Observers stay queued until the load has succeeded. A failure truncates those queues back to the sizes they had at the start of that `load`, so a nested `load` does not drop the outer drain's pending callbacks. On failure the next `create()` id is unchanged, and so are relations, singletons, and prefab ids. Lookup during load is indexed by entity index. `-DECS_BENCH_FEATURES=ON` adds relation, prefab, and save cases to `ecs_bench`. `create_prefab` stops at index 2^20 with `CapacityExceeded`, the same bound `load` enforces.

`create_prefab` stores a template graph. `prefab_set` / `prefab_relate` record component values and relations. `prefab_remove<T>` drops one component from one node. `destroy_prefab` drops the whole graph and leaves entities already instantiated. `instantiate` clones the whole graph in node order and returns the clone of the given node. Inside a system it is a command-buffer command. Prefab definitions are not part of `state_hash`. `Or<A, B>` matches an archetype that has at least one of those components. It is a read-only presence filter: it is not passed to `each`, it does not mark `Changed`, and a system must list each member in `Reads` or `Writes`. `clone` copies one live entity's components and outgoing relations, including relation payloads, into the same archetype. `create_n` inserts many entities into one archetype.

`register_array<T>()` stores a per-entity run of a trivially copyable element type outside the chunk. `array_resize` grows or shrinks it (zero-filled, deferred inside `update` and `query().each`). `array` / `array_mut` / `array_count` read it. `each_array_added` / `each_array_changed` and `OnArrayAdded` / `OnArrayModified` / `OnArrayRemoved` are the change signals. `Reads<T>` / `Writes<T>` are the access lists. `parallel_each` may read an array and refuses every write with `AccessConflict`. `prefab_set_array` stores template bytes that `instantiate` copies. A world that never registers an array does not allocate that table.

`reset` drops rows, pairs, prefabs, dynamic arrays, singleton values, and queued messages and keeps registrations, so `state_hash()` matches a freshly built world. `register_message<T>()` stores typed messages beside the archetype store. Systems declare the type in `Writes` to emit and in `Reads` or `Writes` to iterate. Emitters of the same type may share a wave; payloads merge in `SystemId` order after that wave. Messages clear at the end of a successful `update()`, after the OneFrame strip. `Optional<T>` passes a nullable pointer. `Changed<T>` and `Added<T>` are per-column bits, one per row, stored on that `World`'s archetype store (one page per chunk, not inside the chunk allocation and not process-global). They clear once at the end of a successful `update`, on the caller after the wave joins. `build()` tracks a component type when the program instantiates `Changed<T>` or `Added<T>`. A query after `build()` tracks a missed type immediately when no system is running on the calling thread. Inside `update`, a query on that same world is queued and applied after the wave joins, so marks for that type start on the next wave. A query from a system running on a different world does not turn tracking on and does not resize the queried world's vectors. The call keeps no pointer to that world, so a system may destroy that world after the query returns. `count()` is the number of rows already marked, which is 0 when the type has never been tracked there. Tracking on the queried world still starts at its next `build()` after the term exists, at a query resolved while no system is running, or from one of its own systems. The list of interested type keys is process-wide and is only written when the term is instantiated. Marks are not reconstructed for writes from before tracking starts. A type the program never names that way does not fill or copy those bits. A query without those terms does not test marks inside the row loop. A swap-remove of a tracked column moves the surviving row's bit and clears the vacated index. Two threads that each own a `World` do not share mark pages. Inside one `World` a system wave has one writer per component. `parallel_each` may write that component from several parts; each part owns whole chunks, and the per-chunk set-bit counts are not shared. There is no atomic on the mark bytes. `query().parallel_each` and `query().parallel_each_chunk` visit the same rows as `each` and `each_chunk`, split by chunk across the world's existing worker pool, and return after every part finishes. One resolved thread, one chunk, a busy pool, or a mutable empty component runs on the caller. The callback writes only the current entity's declared components. Structural edits and `emit` are recorded per part and merged in chunk order. A pending `Entity` observed inside the callback is not the serial bit pattern; do not store it in a component. `ctx.parallel_each` follows `ctx.each`. `each` may omit the leading `Entity`. `ctx.each` treats `T*` as `Optional<T>`. `query().each_chunk` passes the row count and one `ColumnSpan` per non-exclude term for each chunk, or for each contiguous `Changed` / `Added` run. `stride()` is the stored size, which is 0 for an empty component, and a mutable span marks those rows `Changed`.

`World::last_status()` reports `IsSingleton` when a query term is a singleton (from `update()` when a system issued the query, including a query of another `World`), and `AccessConflict` when a system reads or writes a component outside its declared `Reads` / `Writes`. The same status is returned when a running system `each`s or mutates a different `World` (`last_error()` is `"<SystemName> cross-world"`). That rejection does not depend on `thread_count`. `count` and `get` on the other world may still read. `AccessConflict` stops after that wave. Structural changes made inside `query().each()` are applied when the outermost iteration returns; `has` and `get` during the iteration still see the pre-iteration world. If a deferred command fails on playback, `last_status()` is that status and `last_error()` is the enumerator name. While a system is running, worker threads do not write any world's shared `last_status()` / `last_error()`.

Configure sets `core.hooksPath` to `tools/githooks` when this repo is the top-level git checkout. The hook runs `clang-format --dry-run --Werror` on staged C++ (style: `.clang-format`, Allman braces, `NamespaceIndentation: All`), then `tools/check_style.py` (file-scope anonymous namespaces, no redundant blank lines, blank lines around control blocks), and then builds and runs the tests. After every `.h` / `.hpp` / `.cpp` edit, run `clang-format -i --style=file <file>` and `python3 tools/check_style.py <file>`. Do not run clang-format on Markdown.

## License

MIT. See [LICENSE](LICENSE).

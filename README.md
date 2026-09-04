# ECSFramework

Детерминированный высокопроизводительный ECS на C++20 для крупных движков. Подключается **снаружи** как CMake-пакет: публичные заголовки + статическая библиотека. Исходники реализации в пакет не входят.

Архитектура: [docs/design.md](docs/design.md). Правила для агентов: [AGENTS.md](AGENTS.md). План реализации: [PLAN.md](PLAN.md).

## Почему не «DLL + headers»

На Windows сырой DLL ломается о CRT/ABI и отбирает inlining/LTO. Канон — `find_package(ECSFramework)` и линковка `ECSFramework::ECSFramework` (static). Shared собирается опцией `ECS_BUILD_SHARED`, если когда-нибудь понадобится plugin-host.

## Потребитель (движок)

```cmake
find_package(ECSFramework CONFIG REQUIRED)
target_link_libraries(ForgeEngine PRIVATE ECSFramework::ECSFramework)
```

В коде движка:

```cpp
#include <ecs/ecs.hpp>

ecs::World world;
world.register_component<Position>();
world.register_system<MovementSystem>();
world.build();
world.update(dt);
```

Системы объявляются как типы с `update(ecs::SystemContext&)`, фазой `Early` / `Update` / `Late` и опциональным `DependsOn<...>`. Рендер — `Late`. Регистрация в движке — макросы + кодоген, в тестах фреймворка — явный `register_*`.

## Сборка этого репозитория

Требования: VS 2022, CMake ≥ 3.24. Сторонние библиотеки в runtime нет. Google Test подтягивается только для тестов.

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Debug
ctest --test-dir build -C Debug --output-on-failure
cmake --install build --prefix dist --config Debug
```

Пакет ставит только `include/ecs` и `ECSFramework::ECSFramework` (static по умолчанию). `src/`, тесты и Google Test в prefix не входят. Потребитель: `CMAKE_PREFIX_PATH=dist`.

Тестовый бинарник: `build\tests\Debug\ecs_tests.exe` (VS Test Explorer, ReSharper C++).

Коммит с красными юнит-тестами или неотформатированным C++ запрещён: `git config core.hooksPath tools/githooks` (первый `cmake` в этом клоне выставит сам). Хук гоняет clang-format по staged C++ (`--dry-run --Werror`, стиль `.clang-format`), затем собирает `ecs_tests` и CTest. Обход через `--no-verify` запрещён правилами репозитория. После каждой правки `.h/.hpp/.cpp` сразу `clang-format -i --style=file <file>`.

## Лицензия

MIT. См. [LICENSE](LICENSE).

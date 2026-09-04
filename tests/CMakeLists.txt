include(FetchContent)

set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)

FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG v1.15.2
)
FetchContent_MakeAvailable(googletest)

add_executable(ecs_tests
    test_smoke.cpp
    test_entity.cpp
    test_entity_pool.cpp
    test_component_registry.cpp
    test_archetype.cpp
    test_world_components.cpp
    test_query.cpp
    test_singleton.cpp
    test_command_buffer.cpp
    test_oneframe.cpp
    test_systems.cpp
    test_dependencies.cpp
    test_parallel.cpp
    test_observers.cpp
    test_macros.cpp
)

target_link_libraries(ecs_tests
    PRIVATE
        ECSFramework
        GTest::gtest_main
)

target_include_directories(ecs_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)

if(MSVC)
    target_compile_options(ecs_tests PRIVATE /W4 /WX /permissive- /Zc:preprocessor)
endif()

include(GoogleTest)
gtest_discover_tests(ecs_tests DISCOVERY_MODE PRE_TEST)

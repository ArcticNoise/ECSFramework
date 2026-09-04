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

if(TARGET ecs_codegen)
    set(ECS_CODEGEN_GENERATED "${CMAKE_CURRENT_BINARY_DIR}/codegen/register_all.cpp")

    add_library(ecs_codegen_reg OBJECT)
    target_link_libraries(ecs_codegen_reg PRIVATE ECSFramework)
    if(MSVC)
        target_compile_options(ecs_codegen_reg PRIVATE /W4 /WX /permissive- /Zc:preprocessor)
    endif()

    ecs_generate_registration(
        TARGET ecs_codegen_reg
        OUTPUT "${ECS_CODEGEN_GENERATED}"
        HEADERS
            "${CMAKE_SOURCE_DIR}/tests/codegen/in/components.hpp"
            "${CMAKE_SOURCE_DIR}/tests/codegen/in/systems.hpp"
    )

    target_sources(ecs_tests PRIVATE test_codegen.cpp)
    add_dependencies(ecs_tests ecs_codegen ecs_codegen_reg)
    target_compile_definitions(ecs_tests PRIVATE
        "ECS_CODEGEN_PATH=R\"($<TARGET_FILE:ecs_codegen>)\""
        "ECS_CODEGEN_IN_DIR=R\"(${CMAKE_SOURCE_DIR}/tests/codegen/in)\""
        "ECS_CODEGEN_GOLDEN=R\"(${CMAKE_SOURCE_DIR}/tests/codegen/golden/register_all.cpp)\""
        "ECS_CODEGEN_GENERATED=R\"(${ECS_CODEGEN_GENERATED})\""
        "ECS_CODEGEN_TMP_DIR=R\"(${CMAKE_CURRENT_BINARY_DIR}/codegen_rerun)\""
    )
endif()

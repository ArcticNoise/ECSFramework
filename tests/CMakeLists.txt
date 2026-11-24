include(FetchContent)

set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)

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
    test_tag.cpp
    test_world_components.cpp
    test_component_span.cpp
    test_query.cpp
    test_column_span.cpp
    test_singleton.cpp
    test_command_buffer.cpp
    test_oneframe.cpp
    test_systems.cpp
    test_dependencies.cpp
    test_parallel.cpp
    test_cross_world.cpp
    test_observers.cpp
    test_observer_unsubscribe.cpp
    test_entity_observer.cpp
    test_system_enable.cpp
    test_query_terms.cpp
    test_mark_model.cpp
    test_mark_threads.cpp
    test_macros.cpp
    test_public_headers.cpp
    test_limits.cpp
    test_determinism.cpp
    test_relations.cpp
    test_relation_access.cpp
    test_relation_model.cpp
    test_serialize.cpp
    test_serialize_model.cpp
    test_prefab.cpp
    test_world_move.cpp
    test_chunk_skip.cpp
    test_p22.cpp
    test_messages.cpp
    test_p24.cpp
    test_p25.cpp
    test_relation_scale.cpp
    test_load_fuzz.cpp
    test_parallel_each.cpp
    test_relation_query.cpp
    test_enable.cpp
    test_chunk_entities.cpp
    test_arrays.cpp
    test_prefab_override.cpp
    test_names.cpp
    test_pending_world.cpp
)

target_link_libraries(ecs_tests
    PRIVATE
        ECSFramework
        GTest::gtest_main
)

target_include_directories(ecs_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)

if(NOT MSVC)
    target_sources(ecs_tests PRIVATE test_mark_late.cpp test_cross_world_track.cpp)
    # TSAN's runtime needs ~258KB static TLS, so a sanitized plugin fails dlopen.
    add_subdirectory(late_plugin)
    add_dependencies(ecs_tests ecs_mark_late_plugin ecs_relation_track_plugin ecs_cold_pos_plugin)
    target_link_options(ecs_tests PRIVATE -rdynamic)
    target_compile_definitions(ecs_tests PRIVATE
        ECS_MARK_LATE_PLUGIN="$<TARGET_FILE:ecs_mark_late_plugin>"
        ECS_RELATION_TRACK_PLUGIN="$<TARGET_FILE:ecs_relation_track_plugin>"
        ECS_COLD_POS_PLUGIN="$<TARGET_FILE:ecs_cold_pos_plugin>")
endif()

if(MSVC)
    target_compile_options(ecs_tests PRIVATE /W4 /WX /permissive- /Zc:preprocessor)
else()
    target_compile_options(ecs_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

include(GoogleTest)
gtest_discover_tests(ecs_tests DISCOVERY_MODE PRE_TEST)

if(CMAKE_CONFIGURATION_TYPES)
    set(ECS_CONSUME_MULTI_CONFIG 1)
else()
    set(ECS_CONSUME_MULTI_CONFIG 0)
endif()

add_test(
    NAME consume_sample
    COMMAND "${CMAKE_COMMAND}"
        "-DECS_BUILD_DIR=${CMAKE_BINARY_DIR}"
        "-DECS_PREFIX=${CMAKE_BINARY_DIR}/consume_prefix"
        "-DECS_CONSUME_SRC=${CMAKE_SOURCE_DIR}/samples/consume"
        "-DECS_CONSUME_BIN=${CMAKE_BINARY_DIR}/consume_build"
        "-DECS_CONFIG=$<CONFIG>"
        "-DECS_BUILD_TYPE=${CMAKE_BUILD_TYPE}"
        "-DECS_MULTI_CONFIG=${ECS_CONSUME_MULTI_CONFIG}"
        "-DECS_C_COMPILER=${CMAKE_C_COMPILER}"
        "-DECS_CXX_COMPILER=${CMAKE_CXX_COMPILER}"
        "-DECS_CXX_FLAGS=${CMAKE_CXX_FLAGS}"
        "-DECS_EXE_LINKER_FLAGS=${CMAKE_EXE_LINKER_FLAGS}"
        "-DECS_GENERATOR=${CMAKE_GENERATOR}"
        "-DECS_GENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
        "-DECS_GENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
        -P "${CMAKE_SOURCE_DIR}/tests/consume_check.cmake"
)
set_tests_properties(consume_sample PROPERTIES TIMEOUT 300)

if(TARGET ecs_codegen)
    set(ECS_CODEGEN_GENERATED "${CMAKE_CURRENT_BINARY_DIR}/codegen/register_all.cpp")

    add_library(ecs_codegen_reg OBJECT)
    target_link_libraries(ecs_codegen_reg PRIVATE ECSFramework)
    if(MSVC)
        target_compile_options(ecs_codegen_reg PRIVATE /W4 /WX /permissive- /Zc:preprocessor)
    else()
        target_compile_options(ecs_codegen_reg PRIVATE -Wall -Wextra -Wpedantic -Werror)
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

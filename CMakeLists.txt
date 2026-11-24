cmake_minimum_required(VERSION 3.24)
project(ECSFramework VERSION 0.1.0 LANGUAGES CXX)

if(PROJECT_IS_TOP_LEVEL AND EXISTS "${CMAKE_SOURCE_DIR}/.git")
    execute_process(
        COMMAND git config core.hooksPath tools/githooks
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(ECS_BUILD_TESTS "Build unit tests" ${PROJECT_IS_TOP_LEVEL})
option(ECS_BUILD_SHARED "Build shared library" OFF)
option(ECS_BUILD_CODEGEN "Build codegen tool" ${PROJECT_IS_TOP_LEVEL})
option(ECS_BUILD_BENCH "Build the ecs_bench executable" ${PROJECT_IS_TOP_LEVEL})
option(ECS_BENCH_FEATURES "Time relation, prefab, save, and observer cases in ecs_bench" OFF)

if(ECS_BUILD_SHARED)
    set(ECS_LIB_TYPE SHARED)
else()
    set(ECS_LIB_TYPE STATIC)
endif()

add_library(ECSFramework ${ECS_LIB_TYPE}
    src/archetype.cpp
    src/chunk.cpp
    src/bulk_append.cpp
    src/command_buffer.cpp
    src/component_registry.cpp
    src/entity_pool.cpp
    src/prefab_store.cpp
    src/relation_store.cpp
    src/world_prefab.cpp
    src/scheduler.cpp
    src/world_relation.cpp
    src/world_serialize.cpp
    src/thread_pool.cpp
    src/world.cpp
    src/world_component.cpp
    src/world_entity.cpp
    src/pending_map.cpp
    src/world_observer.cpp
    src/world_query.cpp
    src/world_registry.cpp
    src/message_store.cpp
    src/world_message.cpp
    src/relation_payload.cpp
    src/world_relation_extra.cpp
    src/world_entity_offsets.cpp
    src/world_parallel.cpp
    src/world_relation_query.cpp
    src/world_enable.cpp
    src/world_array.cpp
    src/world_watch.cpp
    src/world_name.cpp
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
else()
    target_compile_options(ECSFramework PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

if(ECS_BUILD_SHARED)
    target_compile_definitions(ECSFramework PUBLIC ECS_SHARED PRIVATE ECS_BUILDING)
endif()

if(ECS_BUILD_CODEGEN)
    add_subdirectory(tools/codegen)
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/EcsRegister.cmake")

if(ECS_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if(ECS_BUILD_BENCH)
    add_executable(ecs_bench bench/main.cpp)
    target_link_libraries(ecs_bench PRIVATE ECSFramework)

    if(ECS_BENCH_FEATURES)
        target_compile_definitions(ecs_bench PRIVATE ECS_BENCH_FEATURES=1)
    endif()

    if(MSVC)
        target_compile_options(ecs_bench PRIVATE /W4 /WX /permissive- /Zc:preprocessor)
    else()
        target_compile_options(ecs_bench PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
endif()

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

set(ECS_INSTALL_CMAKEDIR "${CMAKE_INSTALL_LIBDIR}/cmake/ECSFramework")

install(TARGETS ECSFramework
    EXPORT ECSFrameworkTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)

if(TARGET ecs_codegen)
    install(TARGETS ecs_codegen
        EXPORT ECSFrameworkTargets
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    )
endif()

install(DIRECTORY include/ecs
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    FILES_MATCHING PATTERN "*.hpp"
)

install(FILES cmake/EcsRegister.cmake
    DESTINATION ${ECS_INSTALL_CMAKEDIR}
)

configure_package_config_file(
    cmake/ECSFrameworkConfig.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/ECSFrameworkConfig.cmake"
    INSTALL_DESTINATION ${ECS_INSTALL_CMAKEDIR}
)

write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/ECSFrameworkConfigVersion.cmake"
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion
)

install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/ECSFrameworkConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/ECSFrameworkConfigVersion.cmake"
    DESTINATION ${ECS_INSTALL_CMAKEDIR}
)

install(EXPORT ECSFrameworkTargets
    FILE ECSFrameworkTargets.cmake
    NAMESPACE ECSFramework::
    DESTINATION ${ECS_INSTALL_CMAKEDIR}
)

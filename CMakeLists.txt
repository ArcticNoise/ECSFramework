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

if(ECS_BUILD_SHARED)
    set(ECS_LIB_TYPE SHARED)
else()
    set(ECS_LIB_TYPE STATIC)
endif()

add_library(ECSFramework ${ECS_LIB_TYPE}
    src/archetype.cpp
    src/chunk.cpp
    src/command_buffer.cpp
    src/component_registry.cpp
    src/entity_pool.cpp
    src/scheduler.cpp
    src/thread_pool.cpp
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

if(ECS_BUILD_CODEGEN)
    add_subdirectory(tools/codegen)
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/EcsRegister.cmake")

if(ECS_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

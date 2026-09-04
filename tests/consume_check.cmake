cmake_minimum_required(VERSION 3.24)

# Packaging fixture: install the already-built tree to a prefix, then configure
# and build samples/consume against that prefix via find_package.

function(ecs_require_var name)
    if(NOT ${name})
        message(FATAL_ERROR "${name} is required")
    endif()
endfunction()

ecs_require_var(ECS_BUILD_DIR)
ecs_require_var(ECS_PREFIX)
ecs_require_var(ECS_CONSUME_SRC)
ecs_require_var(ECS_CONSUME_BIN)
ecs_require_var(ECS_GENERATOR)

if(NOT ECS_CONFIG)
    set(ECS_CONFIG Debug)
endif()

function(ecs_run)
    execute_process(
        COMMAND ${ARGN}
        RESULT_VARIABLE rc
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err
        ECHO_OUTPUT_VARIABLE
        ECHO_ERROR_VARIABLE
    )
    if(rc)
        message(FATAL_ERROR "command failed (${rc}): ${ARGN}\n${out}\n${err}")
    endif()
endfunction()

file(REMOVE_RECURSE "${ECS_PREFIX}" "${ECS_CONSUME_BIN}")
file(MAKE_DIRECTORY "${ECS_PREFIX}")
file(MAKE_DIRECTORY "${ECS_CONSUME_BIN}")

ecs_run("${CMAKE_COMMAND}" --install "${ECS_BUILD_DIR}" --prefix "${ECS_PREFIX}" --config "${ECS_CONFIG}")

if(NOT EXISTS "${ECS_PREFIX}/include/ecs/ecs.hpp")
    message(FATAL_ERROR "public header missing after install: ${ECS_PREFIX}/include/ecs/ecs.hpp")
endif()

file(GLOB_RECURSE ecs_config_file "${ECS_PREFIX}/*ECSFrameworkConfig.cmake")
if(NOT ecs_config_file)
    message(FATAL_ERROR "ECSFrameworkConfig.cmake was not installed; find_package will fail")
endif()

if(EXISTS "${ECS_PREFIX}/src")
    message(FATAL_ERROR "src/ leaked into the install prefix")
endif()
if(EXISTS "${ECS_PREFIX}/tests")
    message(FATAL_ERROR "tests/ leaked into the install prefix")
endif()

file(GLOB_RECURSE leaked_private "${ECS_PREFIX}/**/archetype.hpp")
if(leaked_private)
    message(FATAL_ERROR "private header leaked into install: ${leaked_private}")
endif()

if(EXISTS "${ECS_PREFIX}/include/gtest")
    message(FATAL_ERROR "Google Test headers were installed")
endif()
file(GLOB_RECURSE gtest_config "${ECS_PREFIX}/**/GTestConfig.cmake")
if(gtest_config)
    message(FATAL_ERROR "Google Test CMake package was installed: ${gtest_config}")
endif()

file(GLOB_RECURSE ecs_register "${ECS_PREFIX}/**/EcsRegister.cmake")
if(NOT ecs_register)
    message(FATAL_ERROR "EcsRegister.cmake was not installed")
endif()

file(GLOB_RECURSE static_lib "${ECS_PREFIX}/**/ECSFramework.lib")
if(NOT static_lib)
    file(GLOB_RECURSE static_lib "${ECS_PREFIX}/**/libECSFramework.a")
endif()
if(NOT static_lib)
    message(FATAL_ERROR "static library ECSFramework was not installed")
endif()

set(gen_args "-G" "${ECS_GENERATOR}")
if(ECS_GENERATOR_PLATFORM)
    list(APPEND gen_args "-A" "${ECS_GENERATOR_PLATFORM}")
endif()
if(ECS_GENERATOR_TOOLSET)
    list(APPEND gen_args "-T" "${ECS_GENERATOR_TOOLSET}")
endif()

ecs_run("${CMAKE_COMMAND}"
    -S "${ECS_CONSUME_SRC}"
    -B "${ECS_CONSUME_BIN}"
    ${gen_args}
    "-DCMAKE_PREFIX_PATH=${ECS_PREFIX}"
    "-DCMAKE_BUILD_TYPE=${ECS_CONFIG}"
)

ecs_run("${CMAKE_COMMAND}" --build "${ECS_CONSUME_BIN}" --config "${ECS_CONFIG}")

set(consume_exe "${ECS_CONSUME_BIN}/${ECS_CONFIG}/ecs_consume.exe")
if(NOT EXISTS "${consume_exe}")
    set(consume_exe "${ECS_CONSUME_BIN}/ecs_consume.exe")
endif()
if(NOT EXISTS "${consume_exe}")
    set(consume_exe "${ECS_CONSUME_BIN}/ecs_consume")
endif()
if(NOT EXISTS "${consume_exe}")
    message(FATAL_ERROR "consume sample executable was not built")
endif()

ecs_run("${consume_exe}")

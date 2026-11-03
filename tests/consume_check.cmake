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

# Single-config builds with an empty CMAKE_BUILD_TYPE export a noconfig package.
# Defaulting that to Debug makes the consumer look up a configuration that was
# never installed. Multi-config generators still need a config; ctest -C sets
# ECS_CONFIG, and an omitted config falls back to Debug (the Visual Studio default).
if(ECS_MULTI_CONFIG AND NOT ECS_CONFIG)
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

set(ecs_install_cmd "${CMAKE_COMMAND}" --install "${ECS_BUILD_DIR}" --prefix "${ECS_PREFIX}")
if(ECS_CONFIG)
    list(APPEND ecs_install_cmd --config "${ECS_CONFIG}")
elseif(ECS_BUILD_TYPE)
    list(APPEND ecs_install_cmd --config "${ECS_BUILD_TYPE}")
endif()
ecs_run(${ecs_install_cmd})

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

set(ecs_configure_cmd
    "${CMAKE_COMMAND}"
    -S "${ECS_CONSUME_SRC}"
    -B "${ECS_CONSUME_BIN}"
    ${gen_args}
    "-DCMAKE_PREFIX_PATH=${ECS_PREFIX}"
)
if(ECS_CXX_COMPILER)
    list(APPEND ecs_configure_cmd "-DCMAKE_CXX_COMPILER=${ECS_CXX_COMPILER}")
endif()
if(ECS_C_COMPILER)
    list(APPEND ecs_configure_cmd "-DCMAKE_C_COMPILER=${ECS_C_COMPILER}")
endif()
# A sanitized static library (ThreadSanitizer, for example) only links if the
# consumer is built and linked with the same runtime.
if(ECS_CXX_FLAGS)
    list(APPEND ecs_configure_cmd "-DCMAKE_CXX_FLAGS=${ECS_CXX_FLAGS}")
endif()
if(ECS_EXE_LINKER_FLAGS)
    list(APPEND ecs_configure_cmd "-DCMAKE_EXE_LINKER_FLAGS=${ECS_EXE_LINKER_FLAGS}")
endif()

# Multi-config consumers select the package config with --build --config.
# A single-config consumer must use the same CMAKE_BUILD_TYPE as the installed
# library, including "no build type", so the imported target configuration matches.
if(NOT ECS_MULTI_CONFIG)
    if(ECS_BUILD_TYPE)
        list(APPEND ecs_configure_cmd "-DCMAKE_BUILD_TYPE=${ECS_BUILD_TYPE}")
    elseif(ECS_CONFIG)
        list(APPEND ecs_configure_cmd "-DCMAKE_BUILD_TYPE=${ECS_CONFIG}")
    endif()
endif()

ecs_run(${ecs_configure_cmd})

set(ecs_build_cmd "${CMAKE_COMMAND}" --build "${ECS_CONSUME_BIN}")
if(ECS_MULTI_CONFIG)
    if(NOT ECS_CONFIG)
        message(FATAL_ERROR "ECS_CONFIG is required to build the consume sample with a multi-config generator")
    endif()
    list(APPEND ecs_build_cmd --config "${ECS_CONFIG}")
endif()
ecs_run(${ecs_build_cmd})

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

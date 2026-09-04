function(ecs_generate_registration)
    cmake_parse_arguments(PARSE_ARGV 0 ARG "" "TARGET;OUTPUT" "HEADERS")

    if(NOT ARG_TARGET)
        message(FATAL_ERROR "ecs_generate_registration: TARGET is required")
    endif()
    if(NOT TARGET "${ARG_TARGET}")
        message(FATAL_ERROR "ecs_generate_registration: TARGET '${ARG_TARGET}' does not exist")
    endif()
    if(NOT ARG_HEADERS)
        message(FATAL_ERROR "ecs_generate_registration: HEADERS is required")
    endif()
    set(_ecs_codegen_target "")
    if(TARGET ecs_codegen)
        set(_ecs_codegen_target ecs_codegen)
    elseif(TARGET ECSFramework::ecs_codegen)
        set(_ecs_codegen_target ECSFramework::ecs_codegen)
    else()
        message(FATAL_ERROR
            "ecs_generate_registration: ecs_codegen not found (enable ECS_BUILD_CODEGEN)")
    endif()

    if(NOT ARG_OUTPUT)
        set(ARG_OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/ecs_register_all.cpp")
    endif()

    set(abs_headers)
    set(include_dirs)
    foreach(header IN LISTS ARG_HEADERS)
        cmake_path(ABSOLUTE_PATH header BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
                   NORMALIZE OUTPUT_VARIABLE abs_header)
        list(APPEND abs_headers "${abs_header}")
        cmake_path(GET abs_header PARENT_PATH dir)
        list(APPEND include_dirs "${dir}")
    endforeach()
    list(SORT abs_headers)
    list(REMOVE_DUPLICATES abs_headers)
    list(REMOVE_DUPLICATES include_dirs)

    set(cmd_args)
    foreach(header IN LISTS abs_headers)
        list(APPEND cmd_args "--input" "${header}")
    endforeach()
    list(APPEND cmd_args "--output" "${ARG_OUTPUT}")

    add_custom_command(
        OUTPUT "${ARG_OUTPUT}"
        COMMAND ${_ecs_codegen_target} ${cmd_args}
        DEPENDS ${_ecs_codegen_target} ${abs_headers}
        COMMENT "Generating ECS registration ${ARG_OUTPUT}"
        VERBATIM
    )

    target_sources("${ARG_TARGET}" PRIVATE "${ARG_OUTPUT}")
    target_include_directories("${ARG_TARGET}" PRIVATE ${include_dirs})
endfunction()

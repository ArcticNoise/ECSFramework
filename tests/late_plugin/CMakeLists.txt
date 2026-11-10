# Own directory so CMAKE_CXX_FLAGS / linker flags here do not apply to ecs_tests.
foreach(_var CMAKE_CXX_FLAGS CMAKE_CXX_FLAGS_DEBUG CMAKE_CXX_FLAGS_RELEASE
             CMAKE_CXX_FLAGS_RELWITHDEBINFO CMAKE_CXX_FLAGS_MINSIZEREL
             CMAKE_SHARED_LINKER_FLAGS CMAKE_SHARED_LINKER_FLAGS_DEBUG
             CMAKE_SHARED_LINKER_FLAGS_RELEASE CMAKE_SHARED_LINKER_FLAGS_RELWITHDEBINFO
             CMAKE_SHARED_LINKER_FLAGS_MINSIZEREL CMAKE_MODULE_LINKER_FLAGS
             CMAKE_MODULE_LINKER_FLAGS_DEBUG CMAKE_MODULE_LINKER_FLAGS_RELEASE
             CMAKE_MODULE_LINKER_FLAGS_RELWITHDEBINFO CMAKE_MODULE_LINKER_FLAGS_MINSIZEREL
             CMAKE_EXE_LINKER_FLAGS CMAKE_EXE_LINKER_FLAGS_DEBUG CMAKE_EXE_LINKER_FLAGS_RELEASE
             CMAKE_EXE_LINKER_FLAGS_RELWITHDEBINFO CMAKE_EXE_LINKER_FLAGS_MINSIZEREL)
    if(DEFINED ${_var})
        string(REGEX REPLACE "(^|[ \t])-fsanitize(=[^ \t]*)?" " " ${_var} "${${_var}}")
        string(STRIP "${${_var}}" ${_var})
    endif()
endforeach()

foreach(_prop COMPILE_OPTIONS LINK_OPTIONS)
    get_property(_incoming DIRECTORY PROPERTY ${_prop})
    set(_kept)
    foreach(_opt IN LISTS _incoming)
        if(NOT _opt MATCHES "^-fsanitize")
            list(APPEND _kept "${_opt}")
        endif()
    endforeach()
    set_property(DIRECTORY PROPERTY ${_prop} ${_kept})
endforeach()

add_library(ecs_mark_late_plugin SHARED "${CMAKE_CURRENT_SOURCE_DIR}/../mark_late_plugin.cpp")
target_include_directories(ecs_mark_late_plugin PRIVATE "${CMAKE_SOURCE_DIR}/include")
target_compile_features(ecs_mark_late_plugin PRIVATE cxx_std_20)
target_compile_options(ecs_mark_late_plugin PRIVATE -Wall -Wextra -Wpedantic -Werror)

add_library(ecs_cold_pos_plugin SHARED "${CMAKE_CURRENT_SOURCE_DIR}/../cold_pos_plugin.cpp")
target_include_directories(ecs_cold_pos_plugin PRIVATE
    "${CMAKE_SOURCE_DIR}/include"
    "${CMAKE_SOURCE_DIR}/tests")
target_compile_features(ecs_cold_pos_plugin PRIVATE cxx_std_20)
target_compile_options(ecs_cold_pos_plugin PRIVATE -Wall -Wextra -Wpedantic -Werror)

add_library(ecs_relation_track_plugin SHARED "${CMAKE_CURRENT_SOURCE_DIR}/../relation_track_plugin.cpp")
target_include_directories(ecs_relation_track_plugin PRIVATE
    "${CMAKE_SOURCE_DIR}/include"
    "${CMAKE_SOURCE_DIR}/tests")
target_compile_features(ecs_relation_track_plugin PRIVATE cxx_std_20)
target_compile_options(ecs_relation_track_plugin PRIVATE -Wall -Wextra -Wpedantic -Werror)

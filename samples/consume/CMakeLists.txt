cmake_minimum_required(VERSION 3.24)
project(ecs_consume_sample LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(ECSFramework CONFIG REQUIRED)

add_executable(ecs_consume main.cpp)
target_link_libraries(ecs_consume PRIVATE ECSFramework::ECSFramework)

if(MSVC)
    target_compile_options(ecs_consume PRIVATE /W4 /WX /permissive- /Zc:preprocessor)
else()
    target_compile_options(ecs_consume PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

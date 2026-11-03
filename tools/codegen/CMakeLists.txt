add_executable(ecs_codegen main.cpp)

target_compile_features(ecs_codegen PRIVATE cxx_std_20)

if(MSVC)
    target_compile_options(ecs_codegen PRIVATE /W4 /WX /permissive- /Zc:preprocessor)
else()
    target_compile_options(ecs_codegen PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

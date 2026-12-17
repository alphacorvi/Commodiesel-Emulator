cmake_minimum_required(VERSION 3.24)

project(commodiesel LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

include(FetchContent)

# If SDL3 is already installed, prefer it; otherwise fetch its official source.
find_package(SDL3 CONFIG QUIET)
if(NOT TARGET SDL3::SDL3)
    set(SDL_SHARED ON CACHE BOOL "Build SDL3 shared library" FORCE)
    set(SDL_STATIC OFF CACHE BOOL "Build SDL3 static library" FORCE)
    FetchContent_Declare(
        SDL3
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG release-3.4.14
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(SDL3)
endif()

# The uploaded source uses the Luau VM/Compiler/Ast libraries.
# Fetch the dependency during configuration: third_party is not needed in GitHub.
set(LUAU_BUILD_CLI OFF CACHE BOOL "" FORCE)
set(LUAU_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(LUAU_BUILD_WEB OFF CACHE BOOL "" FORCE)
set(LUAU_BUILD_SHARED OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    luau
    GIT_REPOSITORY https://github.com/luau-lang/luau.git
    GIT_TAG 0.747
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(luau)

add_library(palette STATIC
    src/palette.cpp
    src/palette.hpp
)

add_library(bindings STATIC
    src/bindings.cpp
    src/bindings.hpp
    src/file_utils.cpp
    src/file_utils.hpp
    src/cpu_instrument.cpp
    src/terminal.cpp
    src/terminal.hpp
    src/terminal_model.hpp
    src/terminal_pixels.hpp
    src/terminal_font.hpp
    src/terminal_editor.hpp
    src/file_metadata.hpp
    src/cpu_instrument.hpp
    src/cpu_timing.hpp
    src/cpu_scheduler.hpp
)
target_link_libraries(bindings
    PUBLIC SDL3::SDL3 Luau.VM
    PRIVATE palette Luau.Compiler Luau.Ast
)
target_include_directories(bindings SYSTEM PRIVATE
    "${luau_SOURCE_DIR}/Ast/include"
    "${luau_SOURCE_DIR}/Bytecode/include"
    "${luau_SOURCE_DIR}/Common/include"
    "${luau_SOURCE_DIR}/Compiler/include"
    "${luau_SOURCE_DIR}/VM/include"
)

add_executable(commodiesel WIN32 src/main.cpp)
target_link_libraries(commodiesel PRIVATE bindings Luau.Compiler)
target_include_directories(commodiesel SYSTEM PRIVATE
    "${luau_SOURCE_DIR}/Ast/include"
    "${luau_SOURCE_DIR}/Bytecode/include"
    "${luau_SOURCE_DIR}/Common/include"
    "${luau_SOURCE_DIR}/Compiler/include"
    "${luau_SOURCE_DIR}/VM/include"
)

foreach(target palette bindings commodiesel)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /EHsc)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endforeach()

# The Windows executable needs the matching SDL3 runtime DLL next to it.
if(WIN32 AND TARGET SDL3::SDL3-shared)
    add_custom_command(TARGET commodiesel POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:SDL3::SDL3-shared>"
            "$<TARGET_FILE_DIR:commodiesel>"
        VERBATIM
    )
endif()

option(COMMO_BUILD_TESTS "Build SDL-independent terminal and CPU timing probes" OFF)
if(COMMO_BUILD_TESTS)
    enable_testing()
    find_package(Threads REQUIRED)
    add_executable(terminal_regression tests/terminal_regression.cpp)
    target_include_directories(terminal_regression PRIVATE src)
    add_executable(timing_probe tests/timing_probe.cpp src/cpu_instrument.cpp)
    target_include_directories(timing_probe PRIVATE src)
    target_link_libraries(timing_probe PRIVATE Luau.VM Luau.Compiler Luau.Ast Threads::Threads)
    foreach(target terminal_regression timing_probe)
        if(MSVC)
            target_compile_options(${target} PRIVATE /UNDEBUG)
        else()
            target_compile_options(${target} PRIVATE -UNDEBUG)
        endif()
    endforeach()
    add_test(NAME terminal_regression COMMAND terminal_regression)
    add_test(NAME timing_profiles COMMAND timing_probe)
    add_test(NAME timing_semantics_calibrated COMMAND timing_probe "${CMAKE_CURRENT_SOURCE_DIR}/tests/timing_semantics.lua" calibrated)
    add_test(NAME timing_semantics_logical COMMAND timing_probe "${CMAKE_CURRENT_SOURCE_DIR}/tests/timing_semantics.lua" logical)
endif()

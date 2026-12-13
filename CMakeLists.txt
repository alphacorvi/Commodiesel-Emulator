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
    src/cpu_instrument.hpp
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

add_executable(commodiesel src/main.cpp)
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

# Optional regression targets; the scheduler test has no SDL/Luau dependencies.
option(BUILD_TESTING "Build scheduler regression tests" OFF)
include(CTest)
if(BUILD_TESTING)
    add_executable(scheduler_test tests/scheduler_test.cpp)
    target_include_directories(scheduler_test PRIVATE src)
    add_test(NAME scheduler_test COMMAND scheduler_test)
    add_executable(instrument_test tests/instrument_test.cpp src/cpu_instrument.cpp)
    target_include_directories(instrument_test PRIVATE src)
    target_link_libraries(instrument_test PRIVATE Luau.Compiler Luau.Ast Luau.VM)
    add_executable(vm_preemption_test tests/vm_preemption_test.cpp)
    target_include_directories(vm_preemption_test PRIVATE src)
    target_link_libraries(vm_preemption_test PRIVATE bindings Luau.Compiler)
    add_test(NAME vm_preemption_test COMMAND vm_preemption_test)
    set_tests_properties(vm_preemption_test PROPERTIES TIMEOUT 20)
    add_test(NAME instrument_test COMMAND instrument_test)
    if(MSVC)
        target_compile_options(scheduler_test PRIVATE /UNDEBUG)
        target_compile_options(instrument_test PRIVATE /UNDEBUG)
        target_compile_options(vm_preemption_test PRIVATE /UNDEBUG)
    else()
        target_compile_options(scheduler_test PRIVATE -UNDEBUG)
        target_compile_options(instrument_test PRIVATE -UNDEBUG)
        target_compile_options(vm_preemption_test PRIVATE -UNDEBUG)
    endif()
endif()

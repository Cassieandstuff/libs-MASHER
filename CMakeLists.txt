# ── MASHER ("button masher") ──────────────────────────────────────────────────
# A Skyrim SKSE plugin's input layer: a query buffer over the game's one input dispatch, an overlay's way to take
# input from the game, the engine's input context, and a tap-versus-hold takeover of a button. Every plugin that
# links it carries its own copy; the first to load owns the dispatch hook and the rest share it (README.md).
#
# Consumed via FetchContent; consumers link `masher::masher` and `#include <masher/Masher.h>`. Layout:
#   API/masher/   — public headers: Masher.h (the API), Abi.h (the contract between copies)
#   src/core/     — game-free: buffer, takeover machine, list hand-off, rendezvous (masher::core, tested)
#   src/game/     — the CommonLibSSE side: the hook, the host, this copy's client (masher::masher)
#   tests/        — CTest suite over src/core
#
# masher::masher compiles against the consumer's CommonLibSSE: the target named by MASHER_COMMONLIB_TARGET must exist
# before MASHER is made available. Without it (a standalone build) only masher::core and the tests build.
# The MSVC runtime is deliberately NOT set here: it inherits CMAKE_MSVC_RUNTIME_LIBRARY from the consumer.

cmake_minimum_required(VERSION 3.28)

project(MASHER
    VERSION 1.0.0
    DESCRIPTION "Shared input layer for Skyrim SKSE plugins"
    LANGUAGES CXX)

if(PROJECT_IS_TOP_LEVEL)
    set(CMAKE_CXX_STANDARD 23)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_EXTENSIONS OFF)
endif()

option(MASHER_BUILD_TESTS "Build MASHER tests" ${PROJECT_IS_TOP_LEVEL})
set(MASHER_COMMONLIB_TARGET "CommonLibSSE::CommonLibSSE" CACHE STRING "The consumer's CommonLibSSE target masher::masher compiles against")

# ── masher::core (game-free) ──────────────────────────────────────────────────
add_library(masher_core STATIC
    src/core/Buffer.cpp
    src/core/Buffer.h
    src/core/Relink.h
    src/core/Rendezvous.cpp
    src/core/Rendezvous.h
    src/core/Takeover.cpp
    src/core/Takeover.h
    API/masher/Abi.h
    API/masher/Masher.h)
add_library(masher::core ALIAS masher_core)
target_include_directories(masher_core
    PUBLIC  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/API>
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_features(masher_core PUBLIC cxx_std_23)
if(MSVC)
    target_compile_options(masher_core PRIVATE /W4 /utf-8)
endif()

# ── masher::masher (CommonLibSSE) ─────────────────────────────────────────────
if(TARGET ${MASHER_COMMONLIB_TARGET})
    add_library(masher STATIC src/game/Masher.cpp)
    add_library(masher::masher ALIAS masher)
    target_include_directories(masher PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(masher PUBLIC masher_core PRIVATE ${MASHER_COMMONLIB_TARGET})
    target_compile_features(masher PUBLIC cxx_std_23)
    if(MSVC)
        # CommonLibSSE's headers are the consumer's, included with angle brackets: hold them to no warnings.
        target_compile_options(masher PRIVATE /W4 /utf-8 /external:anglebrackets /external:W0)
    endif()
else()
    message(STATUS "MASHER: no ${MASHER_COMMONLIB_TARGET} target — building masher::core only")
endif()

# ── Tests ─────────────────────────────────────────────────────────────────────
if(MASHER_BUILD_TESTS)
    enable_testing()
    add_executable(masher-test tests/masher_test.cpp)
    target_link_libraries(masher-test PRIVATE masher::core)
    target_include_directories(masher-test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    if(MSVC)
        target_compile_options(masher-test PRIVATE /W4 /utf-8)
    endif()
    add_test(NAME masher-test COMMAND masher-test)
endif()

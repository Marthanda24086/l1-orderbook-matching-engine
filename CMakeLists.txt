cmake_minimum_required(VERSION 3.24)

project(
    low_latency_matching_engine
    VERSION 0.1.0
    DESCRIPTION "High-performance deterministic C++20 limit order book and matching engine"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Export compile commands for language servers
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Configuration Options
option(WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ON)
option(ENABLE_ASAN "Enable AddressSanitizer" OFF)
option(ENABLE_UBSAN "Enable UndefinedBehaviorSanitizer" OFF)
option(ENABLE_TSAN "Enable ThreadSanitizer" OFF)
option(BUILD_TESTS "Build unit and integration test suite" ON)
option(BUILD_BENCHMARKS "Build performance benchmarks" OFF)

# Warning and Sanitizer Configuration Target
add_library(lme_warnings INTERFACE)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(lme_warnings INTERFACE
        -Wall
        -Wextra
        -Wpedantic
        -Wconversion
        -Wshadow
        -Wnon-virtual-dtor
        -Wold-style-cast
        -Wcast-align
        -Wunused
        -Woverloaded-virtual
    )
    if(WARNINGS_AS_ERRORS)
        target_compile_options(lme_warnings INTERFACE -Werror)
    endif()
endif()

add_library(lme_sanitizers INTERFACE)
if(ENABLE_ASAN)
    message(STATUS "AddressSanitizer enabled")
    target_compile_options(lme_sanitizers INTERFACE -fsanitize=address -fno-omit-frame-pointer)
    target_link_options(lme_sanitizers INTERFACE -fsanitize=address)
endif()

if(ENABLE_UBSAN)
    message(STATUS "UndefinedBehaviorSanitizer enabled")
    target_compile_options(lme_sanitizers INTERFACE -fsanitize=undefined -fno-omit-frame-pointer)
    target_link_options(lme_sanitizers INTERFACE -fsanitize=undefined)
endif()

if(ENABLE_TSAN)
    message(STATUS "ThreadSanitizer enabled")
    target_compile_options(lme_sanitizers INTERFACE -fsanitize=thread)
    target_link_options(lme_sanitizers INTERFACE -fsanitize=thread)
endif()

# Core Domain Model Library
add_library(lme_core INTERFACE)
target_include_directories(lme_core INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)
target_compile_features(lme_core INTERFACE cxx_std_20)
target_link_libraries(lme_core INTERFACE lme_warnings lme_sanitizers)

# Testing
if(BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

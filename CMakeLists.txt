cmake_minimum_required(VERSION 3.25)
project(canada_network_design VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(ND_BUILD_TESTS "Build the GoogleTest suite" ON)
option(ND_SANITIZE "Build this project's code with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(ND_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

include(FetchContent)

# HiGHS, the open-source LP/MIP solver, at a pinned release. Built as a static library with its own flags.
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(FAST_BUILD ON CACHE BOOL "" FORCE)
FetchContent_Declare(
  highs
  GIT_REPOSITORY https://github.com/ERGO-Code/HiGHS.git
  GIT_TAG v1.11.0
  GIT_SHALLOW TRUE
  SYSTEM)
FetchContent_MakeAvailable(highs)
# The solver stays optimised in Debug builds, so the sanitizer test run takes seconds, not minutes.
target_compile_options(highs PRIVATE -O2)

# Warnings and sanitizers for this project's targets only.
add_library(nd_options INTERFACE)
target_compile_options(nd_options INTERFACE -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion
                                            -Wnon-virtual-dtor -Wold-style-cast -Woverloaded-virtual)
if(ND_WARNINGS_AS_ERRORS)
  target_compile_options(nd_options INTERFACE -Werror)
endif()
if(ND_SANITIZE)
  target_compile_options(nd_options INTERFACE -fsanitize=address,undefined -fno-omit-frame-pointer
                                              -fno-sanitize-recover=all)
  target_link_options(nd_options INTERFACE -fsanitize=address,undefined)
endif()

find_package(Threads REQUIRED)

add_library(netdesign src/instance.cpp src/second_stage.cpp src/extensive.cpp src/benders.cpp)
target_include_directories(netdesign PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(netdesign PUBLIC highs::highs Threads::Threads PRIVATE nd_options)

add_executable(netdesign_cli apps/netdesign_cli.cpp)
set_target_properties(netdesign_cli PROPERTIES OUTPUT_NAME netdesign)
target_link_libraries(netdesign_cli PRIVATE netdesign nd_options)

if(ND_BUILD_TESTS)
  enable_testing()
  FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG v1.15.2
    GIT_SHALLOW TRUE
    SYSTEM
    FIND_PACKAGE_ARGS NAMES GTest)
  set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
  FetchContent_MakeAvailable(googletest)
  add_subdirectory(tests)
endif()

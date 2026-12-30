# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

cmake_minimum_required(VERSION 3.25)
project(kirimaspice_osdi LANGUAGES CXX)

if(NOT UNIX)
    message(FATAL_ERROR "The experimental OSDI loader needs dlopen on a Unix platform")
endif()

add_library(kirimaspice_osdi STATIC src/probe.cpp src/catalog.cpp src/instance.cpp)
target_compile_features(kirimaspice_osdi PUBLIC cxx_std_23)
target_include_directories(kirimaspice_osdi PUBLIC include)
target_link_libraries(kirimaspice_osdi PRIVATE ${CMAKE_DL_LIBS})
set_target_properties(kirimaspice_osdi PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(PROJECT_IS_TOP_LEVEL)
    option(BUILD_TESTS "Build the OSDI module tests" ON)
    if(BUILD_TESTS)
        enable_testing()
    endif()
endif()
if(BUILD_TESTS)
    add_subdirectory(tests)
endif()

# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

cmake_minimum_required(VERSION 3.25)
project(kirimaspice VERSION 0.0.7 LANGUAGES CXX C)
# What follows the number in every place that shows the version: "-dev" on
# main, and nothing in the commit of a release (docs/DEVELOPMENT.md, Versions
# and releases)
set(KIRIMASPICE_VERSION_SUFFIX "-dev")

# Retain the C++23 build for older toolchains and numerical comparisons.
if(NOT DEFINED CMAKE_CXX_STANDARD)
    set(CMAKE_CXX_STANDARD 26)
elseif(NOT CMAKE_CXX_STANDARD MATCHES "^(23|26)$")
    message(FATAL_ERROR "kirimaspice accepts CMAKE_CXX_STANDARD=26 or 23, got ${CMAKE_CXX_STANDARD}")
endif()
if(CMAKE_CXX_STANDARD STREQUAL "26" AND
   (CMAKE_VERSION VERSION_LESS 3.30 OR NOT "cxx_std_26" IN_LIST CMAKE_CXX_COMPILE_FEATURES))
    message(FATAL_ERROR
        "The default C++26 build needs CMake 3.30 or newer and a compiler with C++26 mode "
        "(for example GCC 14 or newer). For C++23, configure with -DCMAKE_CXX_STANDARD=23.")
endif()
message(STATUS "kirimaspice: C++${CMAKE_CXX_STANDARD}")
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# The C ABI links the simulator and its static dependencies into a shared library.
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# Build options
option(BUILD_TESTS "Build tests" ON)
option(KIRIMASPICE_WITH_OSDI "Enable experimental trusted OSDI models" OFF)
option(KIRIMASPICE_WITH_HDF5 "Enable optional HDF5 waveform archives" OFF)
option(BUILD_BENCHMARKS "Build benchmarks" OFF)
option(ENABLE_COVERAGE "Enable coverage" OFF)
option(SANITIZE_ADDRESS "Enable AddressSanitizer" OFF)

# Solver backends (docs: role separation)
option(KIRIMASPICE_WITH_SUNDIALS "Build with SUNDIALS adapters" OFF)
set(KIRIMASPICE_SOLVER "KLU" CACHE STRING "Default solver backend (KLU|KLU_SUN)")
set_property(CACHE KIRIMASPICE_SOLVER PROPERTY STRINGS KLU KLU_SUN)

# Coverage flags
if(ENABLE_COVERAGE)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        add_compile_options(--coverage -O0 -g)
        add_link_options(--coverage)
    endif()
endif()

# AddressSanitizer (for debugging runtime issues)
if(SANITIZE_ADDRESS)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        add_compile_options(-fsanitize=address -fno-omit-frame-pointer)
        add_link_options(-fsanitize=address -fno-omit-frame-pointer)
        message(STATUS "AddressSanitizer enabled")
    endif()
endif()

# An executable on macOS exports its weak symbols, the instances of templates,
# and the dynamic linker matches them against every library at each start:
# 0.1 s for the 50 000 of this program. Nothing links against an executable.
if(APPLE)
    add_link_options("$<$<STREQUAL:$<TARGET_PROPERTY:TYPE>,EXECUTABLE>:LINKER:-exported_symbol,_main>")
endif()

# FetchContent module
include(FetchContent)

# Find OpenMP (optional, improves SuiteSparse performance)
find_package(OpenMP)
if(OpenMP_FOUND)
    message(STATUS "OpenMP found - enabling parallel support")
else()
    message(WARNING "OpenMP not found - building without parallel support")
endif()

# Disable examples and tests for dependencies
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)

#==============================================================================
# Dependency: fmt
#==============================================================================
# A fetched dependency is part of the build only: its targets are built
# when kirimaspice needs them, and its install rules are left out, so
# cmake --install installs the program alone
function(kirimaspice_build_only dir)
    set_property(DIRECTORY "${dir}" PROPERTY EXCLUDE_FROM_ALL TRUE)
endfunction()

FetchContent_Declare(
    fmt
    GIT_REPOSITORY https://github.com/fmtlib/fmt.git
    GIT_TAG 1be298e1bd68957e4cd352e1f676f00e07dcfb57 # 12.2.0
)
set(FMT_MODULE OFF CACHE BOOL "Build fmt as a header and library, not a C++ module" FORCE)
FetchContent_MakeAvailable(fmt)
kirimaspice_build_only(${fmt_SOURCE_DIR})

#==============================================================================
# Dependency: spdlog
#==============================================================================
# v1.17.0 converts fmt::format_string to a string_view, which {fmt} 12.2
# deprecates: every logging call warned. The fix (gabime/spdlog#3541 and
# #3543) is on the v1.x branch but in no release yet; move to the next
# release when there is one.
FetchContent_Declare(
    spdlog
    GIT_REPOSITORY https://github.com/gabime/spdlog.git
    GIT_TAG d5af52d903ed69f96c7350155e94aeff248b31eb # v1.x, 2026-02-23, after v1.17.0
)
set(SPDLOG_FMT_EXTERNAL ON CACHE BOOL "" FORCE)
set(SPDLOG_COMPILED_LIB ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(spdlog)
kirimaspice_build_only(${spdlog_SOURCE_DIR})

#==============================================================================
# Dependency: PEGTL
#==============================================================================
FetchContent_Declare(
    pegtl
    GIT_REPOSITORY https://github.com/taocpp/PEGTL.git
    GIT_TAG cf639f7f4ee125f68e1ccfba8d99ebc0de57b9fe # 3.2.7
)
FetchContent_MakeAvailable(pegtl)
kirimaspice_build_only(${pegtl_SOURCE_DIR})

#==============================================================================
# Dependency: ExprTk (header-only)
#==============================================================================
FetchContent_Declare(
    exprtk
    GIT_REPOSITORY https://github.com/ArashPartow/exprtk.git
    GIT_TAG 1e4a80b5ec9b4832ed59c6faa65f625a01b18ef0 # master as of 2026-11-13
)
FetchContent_MakeAvailable(exprtk)

#==============================================================================
# Dependency: nlohmann_json (header-only)
#==============================================================================
FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG 9cca280a4d0ccf0c08f47a99aa71d1b0e52f8d03 # v3.11.3
)
FetchContent_MakeAvailable(nlohmann_json)
kirimaspice_build_only(${nlohmann_json_SOURCE_DIR})

#==============================================================================
# Dependency: Boost (Graph only, header-only subset)
#==============================================================================
FetchContent_Declare(
    Boost
    # Official release archive, pinned by its SHA-256 (also published next to it as
    # boost-1.86.0-cmake.tar.xz.txt). A git clone at a commit SHA cannot be shallow
    # and takes about 2.1 GB with submodules; the archive is 95 MB.
    URL https://github.com/boostorg/boost/releases/download/boost-1.86.0/boost-1.86.0-cmake.tar.xz
    URL_HASH SHA256=2c5ec5edcdff47ff55e27ed9560b0a0b94b07bd07ed9928b476150e16b0efc57
    DOWNLOAD_EXTRACT_TIMESTAMP ON
)
set(BOOST_INCLUDE_LIBRARIES graph CACHE STRING "" FORCE)
FetchContent_MakeAvailable(Boost)
kirimaspice_build_only(${boost_SOURCE_DIR})

#==============================================================================
# Dependency: NLopt (Nonlinear optimization library)
#==============================================================================
# NLopt: nonlinear optimization (COBYLA, BOBYQA, SLSQP and Nelder-Mead are used).
# NLOPT_LUKSAN=OFF leaves out the Luksan solvers, the only LGPL code in NLopt;
# what remains is MIT, except SLSQP, which is BSD-3-Clause (see NLopt's COPYING).
FetchContent_Declare(
    nlopt
    GIT_REPOSITORY https://github.com/stevengj/nlopt.git
    GIT_TAG 88c424d4f458412787df96fcc95218acbca224fd # v2.11.0
)
# NLopt build options
set(NLOPT_CXX ON CACHE BOOL "Build C++ interface" FORCE)
set(NLOPT_PYTHON OFF CACHE BOOL "Disable Python bindings" FORCE)
set(NLOPT_OCTAVE OFF CACHE BOOL "Disable Octave bindings" FORCE)
set(NLOPT_MATLAB OFF CACHE BOOL "Disable MATLAB bindings" FORCE)
set(NLOPT_GUILE OFF CACHE BOOL "Disable Guile bindings" FORCE)
set(NLOPT_SWIG OFF CACHE BOOL "Disable SWIG bindings" FORCE)
set(NLOPT_TESTS OFF CACHE BOOL "Disable NLopt tests" FORCE)
set(NLOPT_LUKSAN OFF CACHE BOOL "Build without the LGPL Luksan solvers" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build static library" FORCE)
FetchContent_MakeAvailable(nlopt)
kirimaspice_build_only(${nlopt_SOURCE_DIR})
message(STATUS "NLopt will be built (static library, NLOPT_LUKSAN=OFF)")

#==============================================================================
# Dependency: SuiteSparse KLU (system library, linked dynamically)
#==============================================================================
# KLU and BTF are LGPL-2.1-or-later; AMD, COLAMD and SuiteSparse_config are
# BSD-3-Clause. They are not included in this repository. CMake looks for the
# SuiteSparse installed on the system and links it dynamically. To use another
# installation, add its prefix to CMAKE_PREFIX_PATH.
set(KIRIMASPICE_KLU_MIN_VERSION 2.3.2)  # KLU in SuiteSparse 7.6.1 (Ubuntu 24.04)

find_path(KLU_INCLUDE_DIR klu.h PATH_SUFFIXES suitesparse)
find_library(KLU_LIBRARY NAMES klu)
find_library(BTF_LIBRARY NAMES btf)
find_library(AMD_LIBRARY NAMES amd)
find_library(COLAMD_LIBRARY NAMES colamd)
find_library(SUITESPARSECONFIG_LIBRARY NAMES suitesparseconfig)

set(_kirimaspice_klu_missing "")
foreach(_var KLU_INCLUDE_DIR KLU_LIBRARY BTF_LIBRARY AMD_LIBRARY COLAMD_LIBRARY SUITESPARSECONFIG_LIBRARY)
    if(NOT ${_var})
        list(APPEND _kirimaspice_klu_missing ${_var})
    endif()
endforeach()
if(_kirimaspice_klu_missing)
    message(FATAL_ERROR
        "SuiteSparse (KLU) was not found: ${_kirimaspice_klu_missing}\n"
        "Install the SuiteSparse development files first, for example:\n"
        "  Ubuntu/Debian:     sudo apt install libsuitesparse-dev\n"
        "  macOS (Homebrew):  brew install suite-sparse\n"
        "or add the prefix of a SuiteSparse installation to CMAKE_PREFIX_PATH.")
endif()

file(STRINGS "${KLU_INCLUDE_DIR}/klu.h" _kirimaspice_klu_version_lines
     REGEX "^#define KLU_(MAIN|SUB|SUBSUB)_VERSION[ \t]+[0-9]+")
foreach(_part MAIN SUB SUBSUB)
    string(REGEX REPLACE ".*#define KLU_${_part}_VERSION[ \t]+([0-9]+).*" "\\1"
           _kirimaspice_klu_${_part} "${_kirimaspice_klu_version_lines}")
endforeach()
set(KLU_VERSION "${_kirimaspice_klu_MAIN}.${_kirimaspice_klu_SUB}.${_kirimaspice_klu_SUBSUB}")
if(KLU_VERSION VERSION_LESS KIRIMASPICE_KLU_MIN_VERSION)
    message(FATAL_ERROR
        "KLU ${KLU_VERSION} found in ${KLU_INCLUDE_DIR}; ${KIRIMASPICE_KLU_MIN_VERSION} or newer is required.")
endif()
message(STATUS "Found KLU ${KLU_VERSION}: ${KLU_LIBRARY}")

foreach(_pair "KLU;KLU" "AMD;AMD" "COLAMD;COLAMD" "BTF;BTF" "Config;SUITESPARSECONFIG")
    list(GET _pair 0 _target)
    list(GET _pair 1 _var)
    add_library(SuiteSparse::${_target} UNKNOWN IMPORTED)
    set_target_properties(SuiteSparse::${_target} PROPERTIES
        IMPORTED_LOCATION "${${_var}_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${KLU_INCLUDE_DIR}"
    )
endforeach()


#==============================================================================
# Dependency: Google Test (if testing enabled)
#==============================================================================
if(BUILD_TESTS)
    FetchContent_Declare(
        googletest
        GIT_REPOSITORY https://github.com/google/googletest.git
        GIT_TAG f8d7d77c06936315286eb55f8de22cd23c188571 # v1.14.0
    )
    # Prevent overriding the parent project's compiler/linker settings
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(googletest)
    kirimaspice_build_only(${googletest_SOURCE_DIR})

    enable_testing()
    include(GoogleTest)
endif()

#==============================================================================
# Dependency: Google Benchmark (if benchmarks enabled)
#==============================================================================
if(BUILD_BENCHMARKS)
    FetchContent_Declare(
        benchmark
        GIT_REPOSITORY https://github.com/google/benchmark.git
        GIT_TAG 344117638c8ff7e239044fd0fa7085839fc03021 # v1.8.3
    )
    set(BENCHMARK_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
    # Keep the warnings of GCC 14 with libstdc++ from failing the build under -Werror
    set(BENCHMARK_ENABLE_WERROR OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(benchmark)
    kirimaspice_build_only(${benchmark_SOURCE_DIR})
    # -Werror can still remain in some environments, so it is turned off explicitly
    if(TARGET benchmark)
        target_compile_options(benchmark PRIVATE -Wno-error -Wno-error=maybe-uninitialized -Wno-maybe-uninitialized)
    endif()
    if(TARGET benchmark_main)
        target_compile_options(benchmark_main PRIVATE -Wno-error -Wno-error=maybe-uninitialized -Wno-maybe-uninitialized)
    endif()
endif()

#==============================================================================
# Main library target
#==============================================================================
if(KIRIMASPICE_WITH_OSDI)
    add_subdirectory(modules/osdi)
endif()

add_library(kirimaspice_lib STATIC
    # Core
    src/core/types.cpp
    src/core/matrix_types.cpp
    src/core/eigenvalues.cpp

    # Parser
    src/parser/netlist_parser.cpp
    src/parser/control_bindings.cpp
    src/parser/control_commands.cpp
    src/parser/control_output.cpp
    src/parser/control_syntax.cpp
    src/parser/control_functions.cpp  # define, sgauss() and the unit of angles
    src/parser/control_results.cpp  # The results of the analyses for the commands behind them
    src/parser/control_words.cpp  # The variables of set and foreach: $x, $v[2]
    src/parser/current_probes.cpp  # 0 V sources that read the currents of elements
    src/parser/definitions.cpp
    src/parser/directives.cpp
    src/parser/optimization_directives.cpp
    src/parser/option_directives.cpp
    src/parser/output_directives.cpp
    src/parser/element_words.cpp  # Which words of a line are its nodes and its model
    src/parser/elements.cpp
    src/parser/given_values.cpp  # Values in place of those of the netlist (--set)
    src/parser/inspect.cpp  # The circuit as JSON for another program (docs/INSPECT.md)
    src/parser/model_alterations.cpp  # The .MODEL cards after altermod
    src/parser/netlist_text.cpp
    src/parser/parse_state.cpp
    src/parser/semiconductors.cpp
    src/parser/transient_options.cpp  # METHOD, RELTOL and the other options of a transient
    src/parser/binned_models.cpp  # The card of a transistor by its size (nch.1, nch.2, ...)
    src/parser/control_alterations.cpp

    # Circuit
    src/circuit/circuit_graph.cpp
    src/circuit/add_elements.cpp
    src/circuit/add_semiconductors.cpp
    src/circuit/behavioral_lines.cpp
    src/circuit/floating_nodes.cpp
    src/circuit/rational_function.cpp
    src/circuit/signal_expression.cpp
    src/circuit/subcircuit.cpp  # Subcircuit support

    # Devices
    src/devices/resistor.cpp
    src/devices/bridge.cpp
    src/devices/capacitor.cpp
    src/devices/inductor.cpp
    src/devices/voltage_source.cpp
    src/devices/current_source.cpp
    src/devices/random_waveform.cpp
    src/devices/behavioral_source.cpp
    src/devices/diode.cpp
    src/devices/piecewise_diode.cpp
    src/devices/bjt.cpp         # BJT: one Gummel-Poon device for NPN and PNP
    src/devices/bjt_params.cpp  # BJT parameters from a card
    src/devices/epitaxial_layer.cpp  # Collector of a BJT in quasi-saturation
    src/devices/power_mosfet.cpp     # Cards of type VDMOS
    src/devices/self_heating.cpp     # THERMAL of a VDMOS and of a diode
    src/devices/mosfet_junctions.cpp # Bulk junctions shared by MOS levels 1 and 3
    src/devices/mosfet_level1.cpp    # Unified Level 1 template (MOSFET_N/P)
    src/devices/mosfet_level3.cpp    # Unified Level 3 template (MOSFET_Level3_N/P)
    src/devices/bsim3_core.cpp      # Equations of BSIM3v3.3
    src/devices/mosfet_bsim3_params.cpp
    src/devices/mosfet_bsim3.cpp    # Unified BSIM3 template (MOSFET_BSIM3_N/P)
    src/devices/mosfet_bsim4.cpp    # Unified BSIM4 template (MOSFET_BSIM4_N/P)
    src/devices/bsim4_access_resistance.cpp
    src/devices/bsim4_core.cpp      # Shared BSIM4 evaluator
    src/devices/mosfet_bsim4_params.cpp  # BSIM4 parameter initialization
    src/devices/mosfet_sic.cpp      # Unified SiC MOSFET template
    src/devices/finfet.cpp          # Unified FinFET template
    src/devices/jfet_level2.cpp     # JFET level 2 (Parker-Skellern)
    src/devices/thyristor.cpp
    src/devices/triac.cpp           # TRIAC (Triode for Alternating Current)
    # JFET, GaN HEMT, VDMOS, IGBT, SCR and MESFET are header-only templates
    # (jfet.hpp, gan_hemt.hpp, vdmos.hpp, igbt.hpp, scr.hpp, mesfet.hpp).

    # Controlled Sources
    src/devices/vcvs.cpp
    src/devices/cccs.cpp
    src/devices/frequency_response.cpp
    src/devices/ground_path.cpp
    src/devices/rational_response.cpp
    src/devices/switch.cpp
    src/devices/vccs.cpp
    src/devices/ccvs.cpp

    # Mutual Inductance
    src/devices/mutual_inductance.cpp

    # Transmission Line
    src/devices/tline_lossless.cpp
    src/devices/line_exponentials.cpp
    src/devices/tline_lossy.cpp

    # Solvers
    src/solvers/klu_solver.cpp
    src/solvers/factorization_failure.cpp
    src/solvers/solver_factory.cpp
    src/solvers/step_check.cpp  # Warns of fixed steps that are too long for a waveform
    src/solvers/dc_solver.cpp
    src/solvers/element_value.cpp  # The value of a source or resistor that .DC sweeps
    src/solvers/convergence_checker.cpp
    src/solvers/linear_stamps.cpp
    src/solvers/transient_session.cpp
    src/solvers/transient_solver.cpp
    src/solvers/transient_integration.cpp
    src/solvers/periodic_solver.cpp
    src/solvers/ac_solver.cpp
    src/solvers/noise_solver.cpp
    src/solvers/parameter_sweep.cpp
    src/solvers/operating_point_table.cpp
    src/solvers/output_signal.cpp
    src/solvers/requested_analysis.cpp  # One analysis of the order
    src/solvers/named_results.cpp  # The results of noise, tf, pz, sens and sp by their names
    src/solvers/spectrum.cpp  # Even times, windows and the Fourier transform of linearize and fft
    src/solvers/sensitivity_analyzer.cpp
    src/solvers/ac_sensitivity.cpp
    src/solvers/transfer_function_solver.cpp
    src/solvers/fourier_analyzer.cpp
    src/solvers/pole_zero_solver.cpp
    src/solvers/pencil_roots.cpp
    src/solvers/device_curvature.cpp
    src/solvers/distortion_solver.cpp
    src/solvers/sparam_solver.cpp
    src/solvers/temperature_utils.cpp

    # Analysis
    src/analysis/random_distribution.cpp  # Monte Carlo distributions
    src/analysis/monte_carlo_executor.cpp  # Monte Carlo executor
    src/analysis/run_control.cpp  # A run that another program follows and controls (docs/RUN_CONTROL.md)
    src/analysis/netlist_run.cpp  # One run of a netlist, and Monte Carlo of it
    src/analysis/wcase_analyzer.cpp  # Worst-case analyzer
    src/analysis/circuit_optimizer.cpp  # Circuit optimizer
    src/analysis/bsim4_parameter_extractor.cpp  # BSIM4 parameter extraction

    # Measure
    src/measure/measure.cpp
    src/measure/analysis_measures.cpp

    # Integrators
    # src/integrators/backward_euler.cpp

    # Output
    src/output/ac_csv_writer.cpp
    src/output/data_table_writer.cpp
    src/output/distortion_csv_writer.cpp
    src/output/monte_carlo_csv.cpp
    src/output/raw_plot_reader.cpp
    src/output/raw_plot_writer.cpp
    src/output/raw_writer.cpp     # (Nutmeg ASCII)
    src/output/run_result.cpp
    src/output/raw_binary_writer.cpp  # (Raw Binary)
    src/output/wav_writer.cpp     # (WAV)
    src/output/touchstone_writer.cpp
)

target_include_directories(kirimaspice_lib
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${exprtk_SOURCE_DIR}
)

target_link_libraries(kirimaspice_lib
    PUBLIC
        spdlog::spdlog
        fmt::fmt
        taocpp::pegtl
        Boost::graph
        SuiteSparse::KLU
        SuiteSparse::AMD
        SuiteSparse::COLAMD
        SuiteSparse::BTF
        SuiteSparse::Config
        nlopt
    PRIVATE
        nlohmann_json::nlohmann_json
)


if(KIRIMASPICE_WITH_OSDI)
    target_sources(kirimaspice_lib PRIVATE src/devices/osdi_device.cpp)
    target_link_libraries(kirimaspice_lib PRIVATE kirimaspice_osdi)
    target_compile_definitions(kirimaspice_lib PUBLIC KIRIMASPICE_WITH_OSDI=1)
endif()

# Backend compile definitions (visible to public headers)
target_compile_definitions(kirimaspice_lib
    PUBLIC
        KIRIMASPICE_VERSION="${PROJECT_VERSION}${KIRIMASPICE_VERSION_SUFFIX}"
        KIRIMASPICE_BUILD_DEFAULT_SOLVER="${KIRIMASPICE_SOLVER}"
        KIRIMASPICE_WITH_SUNDIALS=$<BOOL:${KIRIMASPICE_WITH_SUNDIALS}>
)

# Link OpenMP if found
if(OpenMP_FOUND)
    target_link_libraries(kirimaspice_lib PUBLIC OpenMP::OpenMP_CXX)
endif()

# Compiler warnings
target_compile_options(kirimaspice_lib PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra -Wpedantic>
    # A GCC 13 warning that clang does not have
    $<$<CXX_COMPILER_ID:GNU>:-Wno-dangling-reference>
    $<$<CXX_COMPILER_ID:MSVC>:/W4>
)

#==============================================================================
# Public C interface
#==============================================================================
add_library(kirimaspice_c SHARED src/solvers/transient_c.cpp)
target_link_libraries(kirimaspice_c PRIVATE kirimaspice_lib)
target_include_directories(kirimaspice_c PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)
# A simulator loading the C ABI may already use its own fmt, Boost or KLU.
# Keep the C++ implementation and the static archives out of its exports.
if(APPLE)
    target_link_options(kirimaspice_c PRIVATE "LINKER:-exported_symbol,_kirimaspice_*")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(kirimaspice_c PRIVATE "LINKER:--version-script,${CMAKE_CURRENT_SOURCE_DIR}/src/solvers/transient.map")
    set_property(TARGET kirimaspice_c APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/solvers/transient.map")
elseif(WIN32)
    set_target_properties(kirimaspice_c PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
endif()

# The commit that --version and the first line of the log name
find_package(Git QUIET)
set(build_commit "${CMAKE_CURRENT_BINARY_DIR}/build_commit.cpp")
add_custom_target(kirimaspice_build_commit
    COMMAND "${CMAKE_COMMAND}" "-DGIT=${GIT_EXECUTABLE}" "-DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}" "-DOUTPUT=${build_commit}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tools/write_build_commit.cmake"
    BYPRODUCTS "${build_commit}"
    COMMENT "Looking up the commit of the source tree"
    VERBATIM)
add_executable(kirimaspice src/main.cpp "${build_commit}")
add_dependencies(kirimaspice kirimaspice_build_commit)
target_link_libraries(kirimaspice PRIVATE kirimaspice_lib)
if(KIRIMASPICE_WITH_HDF5)
    find_package(HDF5 REQUIRED COMPONENTS C)
    target_sources(kirimaspice PRIVATE src/output/hdf5_writer.cpp)
    target_link_libraries(kirimaspice PRIVATE HDF5::HDF5)
    target_compile_definitions(kirimaspice PRIVATE KIRIMASPICE_WITH_HDF5=1)
endif()

#==============================================================================
# Tests
#==============================================================================
if(BUILD_TESTS)
    add_subdirectory(tests)
endif()

#==============================================================================
# Installation
#==============================================================================
# The default install contains the program. The C++ library's headers need fmt, spdlog, Boost, KLU and
# OpenMP, which are not installed with it, and no package configuration
# describes the library yet
install(TARGETS kirimaspice RUNTIME DESTINATION bin)

# Embedders can install the standalone C ABI with --component transient-api.
install(TARGETS kirimaspice_c COMPONENT transient-api EXCLUDE_FROM_ALL
    LIBRARY DESTINATION lib RUNTIME DESTINATION bin ARCHIVE DESTINATION lib)
install(FILES include/kirimaspice/transient.h DESTINATION include/kirimaspice
    COMPONENT transient-api EXCLUDE_FROM_ALL)

#==============================================================================
# Documentation (Doxygen)
#==============================================================================
find_package(Doxygen)
if(DOXYGEN_FOUND)
    set(DOXYGEN_OUTPUT_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/docs)
    set(DOXYGEN_GENERATE_HTML YES)
    set(DOXYGEN_GENERATE_LATEX NO)
    set(DOXYGEN_EXTRACT_ALL YES)
    set(DOXYGEN_EXTRACT_PRIVATE YES)
    set(DOXYGEN_RECURSIVE YES)

    doxygen_add_docs(docs
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        COMMENT "Generating API documentation with Doxygen"
    )
endif()

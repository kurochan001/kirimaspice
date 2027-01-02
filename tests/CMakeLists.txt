# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# Test configuration
# Timeout: 20 minutes (1200 seconds) for long-running tests
set(CTEST_TEST_TIMEOUT 1200)

find_package(Python3 3.12 COMPONENTS Interpreter REQUIRED)

# Tests write their files under the build tree, each in a directory of its
# own (support/test_output.hpp)
set(KIRIMASPICE_TEST_OUTPUT_DIR ${CMAKE_CURRENT_BINARY_DIR}/test_output)
add_compile_definitions(KIRIMASPICE_TEST_OUTPUT_DIR="${KIRIMASPICE_TEST_OUTPUT_DIR}")
# and read their data from the source tree (support/source_path.hpp)
add_compile_definitions(KIRIMASPICE_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/support)

add_executable(test_analysis_edge_cases unit/test_analysis_edge_cases.cpp)
target_link_libraries(test_analysis_edge_cases PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_analysis_edge_cases PROPERTIES TIMEOUT 1200)

add_test(NAME python_tools_edge_cases
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_tool_edge_cases.py
        --binary $<TARGET_FILE:kirimaspice>
)
set_tests_properties(python_tools_edge_cases PROPERTIES WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})

add_test(NAME install_program_only
    COMMAND ${CMAKE_COMMAND} -DBUILD_DIR=${CMAKE_BINARY_DIR}
        -DPREFIX=${KIRIMASPICE_TEST_OUTPUT_DIR}/install_program_only
        -P ${CMAKE_CURRENT_SOURCE_DIR}/scripts/check_install.cmake
)

add_test(NAME cli_options
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_cli_options.py
        --binary $<TARGET_FILE:kirimaspice>
)

add_test(NAME cli_raw_names
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_raw_names.py
        --binary $<TARGET_FILE:kirimaspice>
)

add_test(NAME cli_raw_plots
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_raw_plots.py
        --binary $<TARGET_FILE:kirimaspice>
)

add_executable(run_netlist_driver support/run_netlist_driver.cpp)
target_link_libraries(run_netlist_driver PRIVATE kirimaspice_lib)
add_test(NAME library_cli_paths
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_library_cli.py
        --binary $<TARGET_FILE:kirimaspice>
        --library-driver $<TARGET_FILE:run_netlist_driver>
)

add_test(NAME cli_linear_raw
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_linear_raw.py
        --binary $<TARGET_FILE:kirimaspice>
)

add_test(NAME cli_device_bias
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_device_bias.py
        --binary $<TARGET_FILE:kirimaspice>
)

set(OSDI_CLI_FIXTURES)
if(KIRIMASPICE_WITH_OSDI)
    list(APPEND OSDI_CLI_FIXTURES --library $<TARGET_FILE:osdi_ohmic>
        --callbacks $<TARGET_FILE:osdi_callbacks> --reactive $<TARGET_FILE:osdi_reactive>
        --noise $<TARGET_FILE:osdi_ohmic>)
endif()
add_test(NAME cli_osdi
    COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_SOURCE_DIR}/tests/scripts/test_cli_osdi.py
        --binary $<TARGET_FILE:kirimaspice> ${OSDI_CLI_FIXTURES}
)

add_test(NAME cli_hdf5
    COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_SOURCE_DIR}/tests/scripts/test_cli_hdf5.py
        --binary $<TARGET_FILE:kirimaspice> --enabled $<BOOL:${KIRIMASPICE_WITH_HDF5}>
)

add_test(NAME cli_pss
    COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_SOURCE_DIR}/tests/scripts/test_cli_pss.py
        --binary $<TARGET_FILE:kirimaspice>
)

add_test(NAME cli_analyses
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_cli_analyses.py
        --binary $<TARGET_FILE:kirimaspice>
)

add_test(NAME cli_element_parameters
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_element_parameters.py
        --binary $<TARGET_FILE:kirimaspice>
)

add_test(NAME cli_behavioral_elements
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_behavioral_elements.py
        --binary $<TARGET_FILE:kirimaspice>
)

add_test(NAME cli_time_functions
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_time_functions.py
        --binary $<TARGET_FILE:kirimaspice>
)

add_test(NAME cli_control_reset
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_control_reset.py
        --binary $<TARGET_FILE:kirimaspice>
)

add_test(NAME cli_control_results
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_control_results.py
        --binary $<TARGET_FILE:kirimaspice>
)

add_test(NAME cli_control_write
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_control_write.py
        --binary $<TARGET_FILE:kirimaspice>
)

add_test(NAME cli_control_files
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_control_files.py
        --binary $<TARGET_FILE:kirimaspice>
)

add_test(NAME cli_control_spectrum
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_control_spectrum.py
        --binary $<TARGET_FILE:kirimaspice>
)

add_test(NAME cli_control_load
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_control_load.py
        --binary $<TARGET_FILE:kirimaspice>
)

add_test(NAME cli_inspect
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_inspect.py
        --binary $<TARGET_FILE:kirimaspice>
)

add_test(NAME cli_run_control
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_run_control.py
        --binary $<TARGET_FILE:kirimaspice>
)

add_test(NAME cli_set_option
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_set_option.py
        --binary $<TARGET_FILE:kirimaspice>
)

add_test(NAME cli_run_result
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_run_result.py
        --binary $<TARGET_FILE:kirimaspice>
)

add_test(NAME cli_retry_step
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_retry_step.py
        $<TARGET_FILE:kirimaspice>
)
set_tests_properties(cli_retry_step PROPERTIES TIMEOUT 60)

add_test(NAME cli_nonconvergence
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_nonconvergence.py
        $<TARGET_FILE:kirimaspice>
)

add_test(NAME cli_control_option
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_control_option.py
        --binary $<TARGET_FILE:kirimaspice>
)

add_test(NAME cli_dc_parameter_sweep
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_dc_parameter_sweep.py
        --binary $<TARGET_FILE:kirimaspice>
)

# Python integration tests (REPL + PyAPI)
add_test(NAME python_tools_pyapi
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_pyapi.py
        --binary $<TARGET_FILE:kirimaspice>
        --netlist ${CMAKE_SOURCE_DIR}/tests/netlists/repl_rc.sp
)
set_tests_properties(python_tools_pyapi PROPERTIES
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    ENVIRONMENT "PYTHONPATH=${CMAKE_SOURCE_DIR}"
)

add_test(NAME python_tools_repl
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_repl.py
        --binary $<TARGET_FILE:kirimaspice>
        --netlist ${CMAKE_SOURCE_DIR}/tests/netlists/repl_rc.sp
)
set_tests_properties(python_tools_repl PROPERTIES
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    ENVIRONMENT "PYTHONPATH=${CMAKE_SOURCE_DIR}"
)

add_test(NAME python_tools_ngspice_shim
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_ngspice_shim.py
        --out-dir ${KIRIMASPICE_TEST_OUTPUT_DIR}/python_tools_ngspice_shim
        --binary $<TARGET_FILE:kirimaspice>
)
set_tests_properties(python_tools_ngspice_shim PROPERTIES
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
)

add_test(NAME bsim4_dc_smoke
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_bsim4_dc.py
        --binary $<TARGET_FILE:kirimaspice>
        --template ${CMAKE_SOURCE_DIR}/tests/netlists/bsim4_qa_dc.template.sp
        --json-out ${KIRIMASPICE_TEST_OUTPUT_DIR}/bsim4_dc_smoke/bsim4_dc_compare.json
)
set_tests_properties(bsim4_dc_smoke PROPERTIES
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    ENVIRONMENT "PYTHONPATH=${CMAKE_SOURCE_DIR}"
)

add_test(NAME cli_help_long
    COMMAND $<TARGET_FILE:kirimaspice> --help
)
set_tests_properties(cli_help_long PROPERTIES
    PASS_REGULAR_EXPRESSION "Usage: .*kirimaspice.*<netlist\\.cir>"
    FAIL_REGULAR_EXPRESSION "Loading netlist|Failed to parse|Error:"
)

add_test(NAME cli_help_short
    COMMAND $<TARGET_FILE:kirimaspice> -h
)
set_tests_properties(cli_help_short PROPERTIES
    PASS_REGULAR_EXPRESSION "Options:"
    FAIL_REGULAR_EXPRESSION "Loading netlist|Failed to parse|Error:"
)

# gnd in any case is ground (docs/spec/NETLIST_CONVENTIONS.md, rule 5): the
# printed operating point has no V(GND), and the divider puts mid at 0.75 V.
# V1 delivers 0.25 mA, a current of -0.25 mA (rule 3).
add_test(NAME cli_op_gnd_is_ground
    COMMAND $<TARGET_FILE:kirimaspice> ${CMAKE_SOURCE_DIR}/tests/netlists/gnd_is_ground_op.sp
)
set_tests_properties(cli_op_gnd_is_ground PROPERTIES
    PASS_REGULAR_EXPRESSION "V\\(a\\) = 1 V\nV\\(mid\\) = 0\\.75 V\nI\\(V1\\) = -0\\.00025 A"
)

# The netlists of examples/, run by the program and checked against the
# analytic solutions that examples/README.md and the manuals quote.
foreach(example_case divider params_subckt rc_step rc_discharge rc_lowpass_ac diode_iv
        rlc_step rc_step_param square_fourier rc_noise tline_reflection mos_amplifier cmos_inverter
        lowpass_sparam rc_monte_carlo divider_worst_case bandgap_reference bjt_distortion
        buck_converter gm_over_id)
    add_test(NAME example_${example_case}
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_examples.py
            --binary $<TARGET_FILE:kirimaspice>
            --examples ${CMAKE_SOURCE_DIR}/examples
            --case ${example_case}
    )
endforeach()

# .TEMP with one value and with several (tests/scripts/test_cli_temperature.py)
foreach(temperature_case single list)
    add_test(NAME cli_temperature_${temperature_case}
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_cli_temperature.py
            --binary $<TARGET_FILE:kirimaspice>
            --case ${temperature_case}
    )
endforeach()

#==============================================================================
# Unit Tests
#==============================================================================
add_executable(test_types
    unit/test_types.cpp
)

target_link_libraries(test_types
    PRIVATE
        kirimaspice_lib
        GTest::gtest_main
)

gtest_discover_tests(test_types
    PROPERTIES
        TIMEOUT 1200
)

# Additional unit tests
add_executable(test_parser
    unit/test_parser.cpp
    unit/test_parser_devices.cpp
    unit/test_parser_directives.cpp
    unit/test_parser_control.cpp
)
target_link_libraries(test_parser PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_parser PROPERTIES TIMEOUT 1200)

add_executable(test_param_sweep unit/test_param_sweep.cpp)
target_link_libraries(test_param_sweep PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_param_sweep PROPERTIES TIMEOUT 1200)

add_executable(test_transfer_function unit/test_transfer_function.cpp)
target_link_libraries(test_transfer_function PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_transfer_function PROPERTIES TIMEOUT 1200)

add_executable(test_fourier_analyzer unit/test_fourier_analyzer.cpp)
target_link_libraries(test_fourier_analyzer PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_fourier_analyzer PROPERTIES TIMEOUT 1200)

add_executable(test_spectrum unit/test_spectrum.cpp)
target_link_libraries(test_spectrum PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_spectrum PROPERTIES TIMEOUT 1200)

add_executable(test_pole_zero unit/test_pole_zero.cpp)
target_link_libraries(test_pole_zero PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_pole_zero PROPERTIES TIMEOUT 1200)

add_executable(test_distortion unit/test_distortion.cpp)
target_link_libraries(test_distortion PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_distortion PROPERTIES TIMEOUT 1200)

add_executable(test_monte_carlo_parser unit/test_monte_carlo_parser.cpp)
target_link_libraries(test_monte_carlo_parser PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_monte_carlo_parser PROPERTIES TIMEOUT 1200)

add_executable(test_monte_carlo_paths unit/test_monte_carlo_paths.cpp)
target_link_libraries(test_monte_carlo_paths PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_monte_carlo_paths PROPERTIES TIMEOUT 1200)

add_executable(test_monte_carlo_seeds unit/test_monte_carlo_seeds.cpp)
target_link_libraries(test_monte_carlo_seeds PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_monte_carlo_seeds PROPERTIES TIMEOUT 1200)

add_executable(test_subcircuit_parser unit/test_subcircuit_parser.cpp)
target_link_libraries(test_subcircuit_parser PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_subcircuit_parser PROPERTIES TIMEOUT 1200)

add_executable(test_subcircuit_expansion unit/test_subcircuit_expansion.cpp)
target_link_libraries(test_subcircuit_expansion PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_subcircuit_expansion PROPERTIES TIMEOUT 1200)

add_executable(test_global_directive unit/test_global_directive.cpp)
target_link_libraries(test_global_directive PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_global_directive PROPERTIES TIMEOUT 1200)

add_executable(test_circuit unit/test_circuit.cpp)
target_link_libraries(test_circuit PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_circuit PROPERTIES TIMEOUT 1200)

add_executable(test_dc_solver unit/test_dc_solver.cpp)
target_link_libraries(test_dc_solver PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_dc_solver PROPERTIES TIMEOUT 1200)

add_executable(test_dc_convergence_helpers unit/test_dc_convergence_helpers.cpp)
target_link_libraries(test_dc_convergence_helpers PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_dc_convergence_helpers PROPERTIES TIMEOUT 1200)

add_executable(test_source_stepping unit/test_source_stepping.cpp)
target_link_libraries(test_source_stepping PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_source_stepping PROPERTIES TIMEOUT 1200)

add_executable(test_gmin_stepping unit/test_gmin_stepping.cpp)
target_link_libraries(test_gmin_stepping PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_gmin_stepping PROPERTIES TIMEOUT 1200)

add_executable(test_dynamic_gmin unit/test_dynamic_gmin.cpp)
target_link_libraries(test_dynamic_gmin PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_dynamic_gmin PROPERTIES TIMEOUT 1200)

# Pattern difference tests
add_executable(test_pattern_difference unit/test_pattern_difference.cpp)
target_link_libraries(test_pattern_difference PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_pattern_difference PROPERTIES TIMEOUT 1200)

# Selective reanalysis tests
add_executable(test_selective_reanalysis unit/test_selective_reanalysis.cpp)
target_link_libraries(test_selective_reanalysis PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_selective_reanalysis PROPERTIES TIMEOUT 1200)

add_executable(test_voltage_limiting unit/test_voltage_limiting.cpp)
target_link_libraries(test_voltage_limiting PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_voltage_limiting PROPERTIES TIMEOUT 1200)

add_executable(test_dc_op_fallback unit/test_dc_op_fallback.cpp)
target_link_libraries(test_dc_op_fallback PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_dc_op_fallback PROPERTIES TIMEOUT 1200)

add_executable(test_junction_gmin unit/test_junction_gmin.cpp)
target_link_libraries(test_junction_gmin PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_junction_gmin PROPERTIES TIMEOUT 1200)

add_executable(test_transient_adaptive_option unit/test_transient_adaptive_option.cpp)
target_link_libraries(test_transient_adaptive_option PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_transient_adaptive_option PROPERTIES TIMEOUT 1200)

add_executable(test_switch unit/test_switch.cpp)
target_link_libraries(test_switch PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_switch PROPERTIES TIMEOUT 1200)

add_executable(test_transient_methods unit/test_transient_methods.cpp)
target_link_libraries(test_transient_methods PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_transient_methods PROPERTIES TIMEOUT 1200)

add_executable(test_dc_sweep unit/test_dc_sweep.cpp)
target_link_libraries(test_dc_sweep PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_dc_sweep PROPERTIES TIMEOUT 1200)

add_executable(test_transient_session unit/test_transient_session.cpp unit/test_mixed_signal.cpp)
target_link_libraries(test_transient_session PRIVATE kirimaspice_lib GTest::gtest_main)
if(KIRIMASPICE_WITH_OSDI)
    add_dependencies(test_transient_session osdi_reactive)
    target_compile_definitions(test_transient_session PRIVATE
        KIRIMASPICE_TEST_OSDI_REACTIVE="$<TARGET_FILE:osdi_reactive>")
endif()
gtest_discover_tests(test_transient_session PROPERTIES TIMEOUT 1200)

add_executable(test_transient_c unit/test_transient_c.c)
target_link_libraries(test_transient_c PRIVATE kirimaspice_c)
add_test(NAME transient_c_api COMMAND test_transient_c)

add_executable(test_transient_c_log unit/test_transient_c_log.c)
target_link_libraries(test_transient_c_log PRIVATE kirimaspice_c)
file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/transient_c_log)
add_test(NAME transient_c_log COMMAND test_transient_c_log
    WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/transient_c_log)

add_executable(test_transient_c_locale unit/test_transient_c_locale.c)
target_link_libraries(test_transient_c_locale PRIVATE kirimaspice_c)
add_executable(test_units_locale unit/test_units_locale.cpp)
target_link_libraries(test_units_locale PRIVATE kirimaspice_lib)
add_executable(test_netlist_locale unit/test_netlist_locale.cpp)
target_link_libraries(test_netlist_locale PRIVATE kirimaspice_lib)
foreach(name transient_c_locale units_locale netlist_locale)
    add_test(NAME ${name}
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_host_locale.py
            $<TARGET_FILE:test_${name}>
    )
    set_tests_properties(${name} PROPERTIES SKIP_RETURN_CODE 77)
endforeach()

# By itself, so that a system without this locale shows a skipped test
add_test(NAME netlist_locale_turkish
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_host_locale.py
        $<TARGET_FILE:test_netlist_locale> tr_TR)
set_tests_properties(netlist_locale_turkish PROPERTIES SKIP_RETURN_CODE 77)

add_test(NAME build_commit
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_build_commit.py ${CMAKE_COMMAND}
        ${CMAKE_SOURCE_DIR}/tools/write_build_commit.cmake
)

add_test(NAME ascii_characters
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_ascii_characters.py ${CMAKE_SOURCE_DIR}
)

add_executable(test_periodic_solver unit/test_periodic_solver.cpp)
target_link_libraries(test_periodic_solver PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_periodic_solver PROPERTIES TIMEOUT 1200)

add_executable(test_transient_solver unit/test_transient_solver.cpp)
target_link_libraries(test_transient_solver PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_transient_solver PROPERTIES TIMEOUT 1200)

add_executable(test_parameter_order unit/test_parameter_order.cpp)
target_link_libraries(test_parameter_order PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_parameter_order PROPERTIES TIMEOUT 1200)

add_executable(test_transient_corner_cost unit/test_transient_corner_cost.cpp)
target_link_libraries(test_transient_corner_cost PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_transient_corner_cost PROPERTIES TIMEOUT 1200)

add_executable(test_parallel_stamping_errors unit/test_parallel_stamping_errors.cpp)
target_link_libraries(test_parallel_stamping_errors PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_parallel_stamping_errors PROPERTIES TIMEOUT 1200)

add_executable(test_finfet unit/test_finfet.cpp)
target_link_libraries(test_finfet PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_finfet PROPERTIES TIMEOUT 1200)

add_executable(test_resistive_start unit/test_resistive_start.cpp)
target_link_libraries(test_resistive_start PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_resistive_start PROPERTIES TIMEOUT 1200)

add_executable(test_predictor_corrector_lte unit/test_predictor_corrector_lte.cpp)
target_link_libraries(test_predictor_corrector_lte PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_predictor_corrector_lte PROPERTIES TIMEOUT 1200)

add_executable(test_trapezoidal_variable_step unit/test_trapezoidal_variable_step.cpp)
target_link_libraries(test_trapezoidal_variable_step PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_trapezoidal_variable_step PROPERTIES TIMEOUT 1200)

add_executable(test_trap_fixed_uic unit/test_trap_fixed_uic.cpp)
target_link_libraries(test_trap_fixed_uic PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_trap_fixed_uic PROPERTIES TIMEOUT 1200)

add_executable(test_diode unit/test_diode.cpp)
target_link_libraries(test_diode PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_diode PROPERTIES TIMEOUT 1200)

add_executable(test_bjt unit/test_bjt.cpp)
target_link_libraries(test_bjt PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bjt PROPERTIES TIMEOUT 1200)

add_executable(test_bjt_pnp_dc unit/test_bjt_pnp_dc.cpp)
target_link_libraries(test_bjt_pnp_dc PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bjt_pnp_dc PROPERTIES TIMEOUT 1200)

add_executable(test_bjt_early_effect unit/test_bjt_early_effect.cpp)
target_link_libraries(test_bjt_early_effect PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bjt_early_effect PROPERTIES TIMEOUT 1200)

add_executable(test_bjt_high_current unit/test_bjt_high_current.cpp)
target_link_libraries(test_bjt_high_current PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bjt_high_current PROPERTIES TIMEOUT 1200)

add_executable(test_bjt_base_resistance unit/test_bjt_base_resistance.cpp)
target_link_libraries(test_bjt_base_resistance PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bjt_base_resistance PROPERTIES TIMEOUT 1200)

add_executable(test_bjt_small_signal unit/test_bjt_small_signal.cpp)
target_link_libraries(test_bjt_small_signal PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bjt_small_signal PROPERTIES TIMEOUT 1200)

add_executable(test_bjt_nonideal_current unit/test_bjt_nonideal_current.cpp)
target_link_libraries(test_bjt_nonideal_current PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bjt_nonideal_current PROPERTIES TIMEOUT 1200)

add_executable(test_mosfet unit/test_mosfet.cpp)
target_link_libraries(test_mosfet PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_mosfet PROPERTIES TIMEOUT 1200)

add_executable(test_mosfet_p unit/test_mosfet_p.cpp)
target_link_libraries(test_mosfet_p PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_mosfet_p PROPERTIES TIMEOUT 1200)

add_executable(test_mosfet_transient unit/test_mosfet_transient.cpp)
target_link_libraries(test_mosfet_transient PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_mosfet_transient PROPERTIES TIMEOUT 1200)

add_executable(test_mosfet_level3 unit/test_mosfet_level3.cpp)
target_link_libraries(test_mosfet_level3 PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_mosfet_level3 PROPERTIES TIMEOUT 1200)

add_executable(test_mosfet_level3_parser unit/test_mosfet_level3_parser.cpp)
target_link_libraries(test_mosfet_level3_parser PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_mosfet_level3_parser PROPERTIES TIMEOUT 1200)

add_executable(test_mosfet_level3_capacitance unit/test_mosfet_level3_capacitance.cpp)
target_link_libraries(test_mosfet_level3_capacitance PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_mosfet_level3_capacitance PROPERTIES TIMEOUT 1200)

add_executable(test_mosfet_level1_gate_capacitance unit/test_mosfet_level1_gate_capacitance.cpp)
target_link_libraries(test_mosfet_level1_gate_capacitance PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_mosfet_level1_gate_capacitance PROPERTIES TIMEOUT 1200)

add_executable(test_mosfet_level3_junctions unit/test_mosfet_level3_junctions.cpp)
target_link_libraries(test_mosfet_level3_junctions PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_mosfet_level3_junctions PROPERTIES TIMEOUT 1200)

add_executable(test_mosfet_level3_multiplier_noise unit/test_mosfet_level3_multiplier_noise.cpp)
target_link_libraries(test_mosfet_level3_multiplier_noise PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_mosfet_level3_multiplier_noise PROPERTIES TIMEOUT 1200)

add_executable(test_cmos_circuits unit/test_cmos_circuits.cpp)
target_link_libraries(test_cmos_circuits PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_cmos_circuits PROPERTIES TIMEOUT 1200)

# AC Validation Tests (requires ngspice reference data)
add_executable(test_rc_ac_validation unit/test_rc_ac_validation.cpp)
target_link_libraries(test_rc_ac_validation PRIVATE kirimaspice_lib GTest::gtest_main)
target_include_directories(test_rc_ac_validation PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/validation)
gtest_discover_tests(test_rc_ac_validation
    PROPERTIES
        TIMEOUT 1200
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
)

add_executable(test_device_ac_validation unit/test_device_ac_validation.cpp)
target_link_libraries(test_device_ac_validation PRIVATE kirimaspice_lib GTest::gtest_main)
target_include_directories(test_device_ac_validation PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/validation)
gtest_discover_tests(test_device_ac_validation
    PROPERTIES
        TIMEOUT 1200
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
)

add_executable(test_filter_ac_validation unit/test_filter_ac_validation.cpp)
target_link_libraries(test_filter_ac_validation PRIVATE kirimaspice_lib GTest::gtest_main)
target_include_directories(test_filter_ac_validation PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/validation)
gtest_discover_tests(test_filter_ac_validation
    PROPERTIES
        TIMEOUT 1200
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
)

add_executable(test_multistage_amplifier_ac_validation unit/test_multistage_amplifier_ac_validation.cpp)
target_link_libraries(test_multistage_amplifier_ac_validation PRIVATE kirimaspice_lib GTest::gtest_main)
target_include_directories(test_multistage_amplifier_ac_validation PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/validation)
gtest_discover_tests(test_multistage_amplifier_ac_validation
    PROPERTIES
        TIMEOUT 1200
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
)

add_executable(test_wav_writer unit/test_wav_writer.cpp)
target_link_libraries(test_wav_writer PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_wav_writer PROPERTIES TIMEOUT 1200)

add_executable(test_bdf_order_comparison unit/test_bdf_order_comparison.cpp)
target_link_libraries(test_bdf_order_comparison PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bdf_order_comparison PROPERTIES TIMEOUT 1200)

add_executable(test_rlc_damping unit/test_rlc_damping.cpp)
target_link_libraries(test_rlc_damping PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_rlc_damping PROPERTIES TIMEOUT 1200)

add_executable(test_lte_tolerance unit/test_lte_tolerance.cpp)
target_link_libraries(test_lte_tolerance PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_lte_tolerance PROPERTIES TIMEOUT 1200)

add_executable(test_multistage_rc unit/test_multistage_rc.cpp)
target_link_libraries(test_multistage_rc PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_multistage_rc PROPERTIES TIMEOUT 1200)

add_executable(test_initial_timestep_control unit/test_initial_timestep_control.cpp)
target_link_libraries(test_initial_timestep_control PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_initial_timestep_control PROPERTIES TIMEOUT 1200)

add_executable(test_tr_bdf2_accuracy unit/test_tr_bdf2_accuracy.cpp)
target_link_libraries(test_tr_bdf2_accuracy PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_tr_bdf2_accuracy PROPERTIES TIMEOUT 1200)

add_executable(test_adaptive_physical_lte unit/test_adaptive_physical_lte.cpp)
target_link_libraries(test_adaptive_physical_lte PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_adaptive_physical_lte PROPERTIES TIMEOUT 1200)

add_executable(test_rlc_high_q unit/test_rlc_high_q.cpp)
target_link_libraries(test_rlc_high_q PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_rlc_high_q PROPERTIES TIMEOUT 1200)

add_executable(test_rlc_high_q_final unit/test_rlc_high_q_final.cpp)
target_link_libraries(test_rlc_high_q_final PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_rlc_high_q_final PROPERTIES TIMEOUT 1200)

add_executable(test_rlc_high_q_bdf2_ngspice unit/test_rlc_high_q_bdf2_ngspice.cpp)
target_link_libraries(test_rlc_high_q_bdf2_ngspice PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_rlc_high_q_bdf2_ngspice PROPERTIES TIMEOUT 1200)

add_executable(test_rlc_high_q_bdf2_adaptive unit/test_rlc_high_q_bdf2_adaptive.cpp)
target_link_libraries(test_rlc_high_q_bdf2_adaptive PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_rlc_high_q_bdf2_adaptive PROPERTIES TIMEOUT 1200)

add_executable(test_rlc_bdf2_qsweep unit/test_rlc_bdf2_qsweep.cpp)
target_link_libraries(test_rlc_bdf2_qsweep PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_rlc_bdf2_qsweep PROPERTIES TIMEOUT 1200)

add_executable(test_rlc_high_q_bdf3_ngspice unit/test_rlc_high_q_bdf3_ngspice.cpp)
target_link_libraries(test_rlc_high_q_bdf3_ngspice PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_rlc_high_q_bdf3_ngspice PROPERTIES TIMEOUT 1200)

add_executable(test_rlc_high_q_bdf3_adaptive unit/test_rlc_high_q_bdf3_adaptive.cpp)
target_link_libraries(test_rlc_high_q_bdf3_adaptive PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_rlc_high_q_bdf3_adaptive PROPERTIES TIMEOUT 1200)

add_executable(test_rlc_bdf3_qsweep unit/test_rlc_bdf3_qsweep.cpp)
target_link_libraries(test_rlc_bdf3_qsweep PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_rlc_bdf3_qsweep PROPERTIES TIMEOUT 1200)

# Complex number matrix types
add_executable(test_complex_matrix_types unit/test_complex_matrix_types.cpp)
target_link_libraries(test_complex_matrix_types PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_complex_matrix_types PROPERTIES TIMEOUT 1200)

# AC analysis solver
add_executable(test_ac_solver unit/test_ac_solver.cpp)
target_link_libraries(test_ac_solver PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_ac_solver PROPERTIES TIMEOUT 1200)

# AC CSV writer
add_executable(test_ac_csv_writer unit/test_ac_csv_writer.cpp)
target_link_libraries(test_ac_csv_writer PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_ac_csv_writer PROPERTIES TIMEOUT 1200)

# Refactorize pattern change detection (asks for SuperLU_MT, which is not built, so it runs on KLU)
add_executable(test_solver_refactorize_pattern_change unit/test_solver_refactorize_pattern_change.cpp)
target_link_libraries(test_solver_refactorize_pattern_change PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_solver_refactorize_pattern_change PROPERTIES TIMEOUT 1200)

# Controlled sources (VCVS, CCCS, VCCS, CCVS)
add_executable(test_controlled_sources unit/test_controlled_sources.cpp)
target_link_libraries(test_controlled_sources PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_controlled_sources PROPERTIES TIMEOUT 1200)

add_executable(test_mutual_inductance unit/test_mutual_inductance.cpp)
target_link_libraries(test_mutual_inductance PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_mutual_inductance
    PROPERTIES TIMEOUT 1200
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
)

# Mutual inductance transient smoke (2025-11-29)
add_executable(test_mutual_inductance_transient unit/test_mutual_inductance_transient.cpp)
target_link_libraries(test_mutual_inductance_transient PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_mutual_inductance_transient
    PROPERTIES TIMEOUT 1200
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
)

# AC + Noise regression (RC lowpass)
add_executable(test_noise_ac_regression unit/test_noise_ac_regression.cpp)
target_link_libraries(test_noise_ac_regression PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_noise_ac_regression
    PROPERTIES TIMEOUT 1200
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
)

# Parameter sweep perf/no-step regression
add_executable(test_parameter_sweep_perf unit/test_parameter_sweep_perf.cpp)
target_link_libraries(test_parameter_sweep_perf PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_parameter_sweep_perf
    PROPERTIES TIMEOUT 1200
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
)

add_executable(gen_mutual_wave ../tools/gen_mutual_wave.cpp)
target_link_libraries(gen_mutual_wave PRIVATE kirimaspice_lib)

# The library runs behind the figures and tables of docs/SOLVER_ALGORITHMS.md
# (tools/solver_figures.py runs it)
add_executable(solver_guide_runs ../tools/solver_guide_runs.cpp)
target_link_libraries(solver_guide_runs PRIVATE kirimaspice_lib)
add_test(NAME solver_guide_numbers
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/scripts/test_solver_guide.py
            $<TARGET_FILE:kirimaspice> $<TARGET_FILE:solver_guide_runs>)
set_tests_properties(solver_guide_numbers PROPERTIES TIMEOUT 120)

add_executable(test_noise_analysis unit/test_noise_analysis.cpp)
target_link_libraries(test_noise_analysis PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_noise_analysis PROPERTIES TIMEOUT 1200)

# MOSFET transient analysis tests (already in test_mosfet_transient.cpp)

# .measure functionality
add_executable(test_measure unit/test_measure.cpp)
target_link_libraries(test_measure PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_measure PROPERTIES TIMEOUT 1200)

add_executable(test_measure_time_weighted unit/test_measure_time_weighted.cpp)
target_link_libraries(test_measure_time_weighted PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_measure_time_weighted PROPERTIES TIMEOUT 1200)

# .MEASURE TRAN, from the netlist to the values
add_executable(test_measure_transient unit/test_measure_transient.cpp)
target_link_libraries(test_measure_transient PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_measure_transient PROPERTIES TIMEOUT 1200)

# .MEASURE DC and .MEASURE AC
add_executable(test_measure_dc_ac unit/test_measure_dc_ac.cpp)
target_link_libraries(test_measure_dc_ac PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_measure_dc_ac PROPERTIES TIMEOUT 1200)

# JFET devices
add_executable(test_jfet unit/test_jfet.cpp)
target_link_libraries(test_jfet PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_jfet PROPERTIES TIMEOUT 1200)

add_executable(test_jfet_level2 unit/test_jfet_level2.cpp)
target_link_libraries(test_jfet_level2 PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_jfet_level2 PROPERTIES TIMEOUT 1200)

# VDMOS devices
add_executable(test_vdmos unit/test_vdmos.cpp)
target_link_libraries(test_vdmos PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_vdmos PROPERTIES TIMEOUT 1200)

# IGBT devices
add_executable(test_igbt unit/test_igbt.cpp)
target_link_libraries(test_igbt PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_igbt PROPERTIES TIMEOUT 1200)

# SCR (Silicon Controlled Rectifier / Thyristor) devices
add_executable(test_scr unit/test_scr.cpp unit/test_thyristor.cpp)
target_link_libraries(test_scr PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_scr PROPERTIES TIMEOUT 1200)

# BSIM3 devices
add_executable(test_bsim3 unit/test_bsim3.cpp)
target_link_libraries(test_bsim3 PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bsim3 PROPERTIES TIMEOUT 1200)

# BSIM3v3.3 against reference runs of ngspice-47
add_executable(test_bsim3_reference unit/test_bsim3_reference.cpp)
target_link_libraries(test_bsim3_reference PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bsim3_reference PROPERTIES TIMEOUT 1200)

# Sensitivity Analysis
add_executable(test_sensitivity_analyzer unit/test_sensitivity_analyzer.cpp)
target_link_libraries(test_sensitivity_analyzer PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_sensitivity_analyzer PROPERTIES TIMEOUT 1200)

# Lossless Transmission Line
add_executable(test_tline unit/test_tline.cpp)
target_link_libraries(test_tline PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_tline PROPERTIES TIMEOUT 1200)

# Lumped LC Ladder Transmission Line
add_executable(test_tline_lumped unit/test_tline_lumped.cpp)
target_link_libraries(test_tline_lumped PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_tline_lumped PROPERTIES TIMEOUT 1200)

# T-line ngspice validation
# Note: ShortTermination test enabled (passes)
# MatchedTermination/OpenTermination tests disabled (require MNA branch variables)
add_executable(test_tline_ngspice validation/test_tline_ngspice.cpp)
target_link_libraries(test_tline_ngspice PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_tline_ngspice PROPERTIES TIMEOUT 1200 WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})

# add_executable(test_devices unit/test_devices.cpp)
# target_link_libraries(test_devices PRIVATE kirimaspice_lib GTest::gtest_main)
# gtest_discover_tests(test_devices PROPERTIES TIMEOUT 1200)

#==============================================================================
# Integration Tests
#==============================================================================
# add_executable(test_dc_solver integration/test_dc_solver.cpp)
# target_link_libraries(test_dc_solver PRIVATE kirimaspice_lib GTest::gtest_main)
# gtest_discover_tests(test_dc_solver PROPERTIES TIMEOUT 1200)

# add_executable(test_transient_solver integration/test_transient_solver.cpp)
# target_link_libraries(test_transient_solver PRIVATE kirimaspice_lib GTest::gtest_main)
# gtest_discover_tests(test_transient_solver PROPERTIES TIMEOUT 1200)

#==============================================================================
# Validation Tests (against waveforms and operating points of ngspice)
#==============================================================================
add_executable(test_transient_ngspice validation/test_transient_ngspice.cpp)
target_link_libraries(test_transient_ngspice PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_transient_ngspice PROPERTIES TIMEOUT 1200)

add_executable(test_mutual_inductance_fix validation/test_mutual_inductance_fix.cpp)
target_link_libraries(test_mutual_inductance_fix PRIVATE kirimaspice_lib GTest::gtest_main)
add_test(NAME MutualInductanceFixTest COMMAND test_mutual_inductance_fix)

add_executable(test_bjt_dc_validation validation/test_bjt_dc_validation.cpp)
target_link_libraries(test_bjt_dc_validation PRIVATE kirimaspice_lib GTest::gtest_main)
target_include_directories(test_bjt_dc_validation PRIVATE
    ${CMAKE_SOURCE_DIR}/include
)
gtest_discover_tests(test_bjt_dc_validation)

# Phase Debugging: Minimal BJT phase investigation
add_executable(test_minimal_bjt_phase validation/test_minimal_bjt_phase.cpp)
target_link_libraries(test_minimal_bjt_phase PRIVATE kirimaspice_lib GTest::gtest_main)
target_include_directories(test_minimal_bjt_phase PRIVATE
    ${CMAKE_SOURCE_DIR}/include
)
gtest_discover_tests(test_minimal_bjt_phase PROPERTIES TIMEOUT 1200)

# Phase Debugging: BJT with base resistor
add_executable(test_bjt_with_rb_phase validation/test_bjt_with_rb_phase.cpp)
target_link_libraries(test_bjt_with_rb_phase PRIVATE kirimaspice_lib GTest::gtest_main)
target_include_directories(test_bjt_with_rb_phase PRIVATE
    ${CMAKE_SOURCE_DIR}/include
)
gtest_discover_tests(test_bjt_with_rb_phase PROPERTIES TIMEOUT 1200)

#==============================================================================
# Benchmarks (optional, not run by CTest)
#==============================================================================
if(BUILD_BENCHMARKS)
    # Large circuit benchmark
    add_executable(bench_large_circuit
        benchmarks/bench_large_circuit.cpp
    )

    target_link_libraries(bench_large_circuit
        PRIVATE
            kirimaspice_lib
            benchmark::benchmark
    )

    # Backend comparison benchmark (AC)
    add_executable(bench_solver_backends_ac
        benchmarks/bench_solver_backends_ac.cpp
    )
    target_link_libraries(bench_solver_backends_ac
        PRIVATE
            kirimaspice_lib
            benchmark::benchmark
            benchmark::benchmark_main
    )

    # optimization benchmark (memory alignment + prefetch)
    add_executable(bench_sparse_refactorize
        benchmarks/bench_sparse_refactorize.cpp
    )
    target_link_libraries(bench_sparse_refactorize
        PRIVATE
            kirimaspice_lib
            benchmark::benchmark
    )

    # Sparse matrix parallel zero() operations benchmark
    add_executable(bench_sparse_matrix_zero
        benchmarks/bench_sparse_matrix_zero.cpp
    )
    target_link_libraries(bench_sparse_matrix_zero
        PRIVATE
            kirimaspice_lib
            benchmark::benchmark
            benchmark::benchmark_main
    )

    # Parallel device stamping benchmark (DC and Transient)
    add_executable(bench_device_stamping
        benchmarks/bench_device_stamping.cpp
    )
    target_link_libraries(bench_device_stamping
        PRIVATE
            kirimaspice_lib
            benchmark::benchmark
            benchmark::benchmark_main
    )

    # Detailed profiling benchmark (identify parallelization bottleneck)
    add_executable(bench_dc_thread_profile
        benchmarks/bench_dc_thread_profile.cpp
    )
    target_link_libraries(bench_dc_thread_profile
        PRIVATE
            kirimaspice_lib
            benchmark::benchmark
            benchmark::benchmark_main
    )

    # Simple CLI bench (no Google Benchmark) for stability measurements
    add_executable(simple_backend_bench
        ../tools/simple_backend_bench.cpp
    )
    target_link_libraries(simple_backend_bench PRIVATE kirimaspice_lib)

    # DC profiling tool (measure parallel overhead with detailed logs)
    add_executable(profile_dc_1000
        ../tools/profile_dc_1000.cpp
    )
    target_link_libraries(profile_dc_1000 PRIVATE kirimaspice_lib)

    # Benchmarks are not added to CTest (manual execution only)
endif()

#==============================================================================
# Integration Tests - Manufacturer Models
#==============================================================================
add_executable(test_manufacturer_models
    integration/test_manufacturer_models.cpp
)

target_link_libraries(test_manufacturer_models
    PRIVATE
        kirimaspice_lib
        GTest::gtest_main
)

gtest_discover_tests(test_manufacturer_models
    PROPERTIES
        TIMEOUT 1200
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
)

#==============================================================================
# Integration Tests - BJT Simple Model Test
#==============================================================================
add_executable(test_bjt_simple_model
    integration/test_bjt_simple_model.cpp
)

target_link_libraries(test_bjt_simple_model
    PRIVATE
        kirimaspice_lib
        GTest::gtest_main
)

gtest_discover_tests(test_bjt_simple_model
    PROPERTIES
        TIMEOUT 1200
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
)

#==============================================================================
# Integration Tests - .print/.save Directives
#==============================================================================
add_executable(test_print_save
    integration/test_print_save.cpp
)

target_link_libraries(test_print_save
    PRIVATE
        kirimaspice_lib
        GTest::gtest_main
)

gtest_discover_tests(test_print_save
    PROPERTIES
        TIMEOUT 1200
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
)

#==============================================================================
# Integration Test - Parameter Sweep
#==============================================================================
add_executable(test_parameter_sweep_integration
    integration/test_parameter_sweep_integration.cpp
)

target_link_libraries(test_parameter_sweep_integration
    PRIVATE
        kirimaspice_lib
        GTest::gtest_main
)

gtest_discover_tests(test_parameter_sweep_integration
    PROPERTIES
        TIMEOUT 1200
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
)

#==============================================================================
# Integration Test - Monte Carlo Analysis
#==============================================================================
add_executable(test_monte_carlo_analysis
    integration/test_monte_carlo_analysis.cpp
)

target_link_libraries(test_monte_carlo_analysis
    PRIVATE
        kirimaspice_lib
        GTest::gtest_main
)

gtest_discover_tests(test_monte_carlo_analysis
    PROPERTIES
        TIMEOUT 1200
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
)

#==============================================================================
# Integration Test - Gummel-Poon Full Model
#==============================================================================
add_executable(test_gummel_poon_integration
    integration/test_gummel_poon_integration.cpp
)

target_link_libraries(test_gummel_poon_integration
    PRIVATE
        kirimaspice_lib
        GTest::gtest_main
)

gtest_discover_tests(test_gummel_poon_integration
    PROPERTIES
        TIMEOUT 1200
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
)

# CMOS Pixel Subcircuit Integration Test
add_executable(test_cmos_pixel_subcircuit
    integration/test_cmos_pixel_subcircuit.cpp
)

target_link_libraries(test_cmos_pixel_subcircuit
    PRIVATE
        kirimaspice_lib
        GTest::gtest_main
)

gtest_discover_tests(test_cmos_pixel_subcircuit
    PROPERTIES
        TIMEOUT 1200
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
)

#==============================================================================
# S-parameter Analysis Tests
#==============================================================================
add_executable(test_sparam unit/test_sparam.cpp)
target_link_libraries(test_sparam PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_sparam PROPERTIES TIMEOUT 1200)

add_executable(test_touchstone_layout unit/test_touchstone_layout.cpp)
target_link_libraries(test_touchstone_layout PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_touchstone_layout PROPERTIES TIMEOUT 1200)

#==============================================================================
# Worst-Case Analysis Tests
#==============================================================================
add_executable(test_wcase unit/test_wcase.cpp)
target_link_libraries(test_wcase PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_wcase PROPERTIES TIMEOUT 1200)

add_executable(test_wcase_nominal unit/test_wcase_nominal.cpp)
target_link_libraries(test_wcase_nominal PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_wcase_nominal PROPERTIES TIMEOUT 1200)

#==============================================================================
# Circuit Optimization Tests
#==============================================================================
add_executable(test_optimizer unit/test_optimizer.cpp)
target_link_libraries(test_optimizer PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_optimizer PROPERTIES TIMEOUT 1200)

add_executable(test_optimizer_tran_objective unit/test_optimizer_tran_objective.cpp)
target_link_libraries(test_optimizer_tran_objective PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_optimizer_tran_objective PROPERTIES TIMEOUT 1200)

add_executable(test_output_evaluator unit/test_output_evaluator.cpp)
target_link_libraries(test_output_evaluator PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_output_evaluator PROPERTIES TIMEOUT 1200)

# BSIM4 parameter extraction
add_executable(test_bsim4_parameter_extractor unit/test_bsim4_parameter_extractor.cpp)
target_link_libraries(test_bsim4_parameter_extractor PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bsim4_parameter_extractor PROPERTIES TIMEOUT 1200)

# BSIM4 comprehensive testing
add_executable(test_bsim4_comprehensive unit/test_bsim4_comprehensive.cpp)
target_link_libraries(test_bsim4_comprehensive PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bsim4_comprehensive PROPERTIES TIMEOUT 1200)

# BSIM4 temperature dependence validation
add_executable(test_bsim4_temperature_validation unit/test_bsim4_temperature_validation.cpp)
target_link_libraries(test_bsim4_temperature_validation PRIVATE kirimaspice_lib GTest::gtest_main nlohmann_json::nlohmann_json)
gtest_discover_tests(test_bsim4_temperature_validation
    PROPERTIES TIMEOUT 1200
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
)

# BSIM4 noise RC sanity test
add_executable(test_noise_rc unit/test_noise_rc.cpp)
target_link_libraries(test_noise_rc PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_noise_rc PROPERTIES TIMEOUT 1200)

# Units parser sanity tests (basic suffix parsing)
add_executable(test_units_parse unit/test_units_parse.cpp)
target_link_libraries(test_units_parse PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_units_parse PROPERTIES TIMEOUT 1200)

add_executable(test_option_flags unit/test_option_flags.cpp)
target_link_libraries(test_option_flags PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_option_flags PROPERTIES TIMEOUT 1200)

add_executable(test_decimal_point_letters unit/test_decimal_point_letters.cpp)
target_link_libraries(test_decimal_point_letters PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_decimal_point_letters PROPERTIES TIMEOUT 1200)

add_executable(test_stamps_keep_history unit/test_stamps_keep_history.cpp)
target_link_libraries(test_stamps_keep_history PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_stamps_keep_history PROPERTIES TIMEOUT 1200)

add_executable(test_dc_convergence_kcl unit/test_dc_convergence_kcl.cpp)
target_link_libraries(test_dc_convergence_kcl PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_dc_convergence_kcl PROPERTIES TIMEOUT 1200)

add_executable(test_transient_newton unit/test_transient_newton.cpp)
target_link_libraries(test_transient_newton PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_transient_newton PROPERTIES TIMEOUT 1200)

add_executable(test_netlist_lines unit/test_netlist_lines.cpp)
target_link_libraries(test_netlist_lines PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_netlist_lines PROPERTIES TIMEOUT 1200)

add_executable(test_subcircuit_instances unit/test_subcircuit_instances.cpp)
target_link_libraries(test_subcircuit_instances PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_subcircuit_instances PROPERTIES TIMEOUT 1200)

add_executable(test_bsim4_fingers unit/test_bsim4_fingers.cpp)
target_link_libraries(test_bsim4_fingers PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bsim4_fingers PROPERTIES TIMEOUT 1200)

add_executable(test_bsim4_junctions unit/test_bsim4_junctions.cpp)
target_link_libraries(test_bsim4_junctions PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bsim4_junctions PROPERTIES TIMEOUT 1200)

add_executable(test_bjt_card unit/test_bjt_card.cpp)
target_link_libraries(test_bjt_card PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bjt_card PROPERTIES TIMEOUT 1200)

add_executable(test_bjt_parameters unit/test_bjt_parameters.cpp)
target_link_libraries(test_bjt_parameters PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bjt_parameters PROPERTIES TIMEOUT 1200)

add_executable(test_bjt_quasi_saturation unit/test_bjt_quasi_saturation.cpp)
target_link_libraries(test_bjt_quasi_saturation PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bjt_quasi_saturation PROPERTIES TIMEOUT 1200)

add_executable(test_power_mosfet unit/test_power_mosfet.cpp)
target_link_libraries(test_power_mosfet PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_power_mosfet PROPERTIES TIMEOUT 1200)

add_executable(test_piecewise_diode unit/test_piecewise_diode.cpp)
target_link_libraries(test_piecewise_diode PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_piecewise_diode PROPERTIES TIMEOUT 1200)

add_executable(test_diode_recovery unit/test_diode_recovery.cpp)
target_link_libraries(test_diode_recovery PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_diode_recovery PROPERTIES TIMEOUT 1200)

add_executable(test_self_heating unit/test_self_heating.cpp)
target_link_libraries(test_self_heating PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_self_heating PROPERTIES TIMEOUT 1200)

add_executable(test_terminal_currents unit/test_terminal_currents.cpp)
target_link_libraries(test_terminal_currents PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_terminal_currents PROPERTIES TIMEOUT 1200)

add_executable(test_directive_expressions unit/test_directive_expressions.cpp)
target_link_libraries(test_directive_expressions PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_directive_expressions PROPERTIES TIMEOUT 1200)

add_executable(test_bjt_gummel_poon unit/test_bjt_gummel_poon.cpp)
target_link_libraries(test_bjt_gummel_poon PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bjt_gummel_poon PROPERTIES TIMEOUT 1200)

add_executable(test_analysis_requests unit/test_analysis_requests.cpp)
target_link_libraries(test_analysis_requests PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_analysis_requests PROPERTIES TIMEOUT 1200)

add_executable(test_dc_solver_logging unit/test_dc_solver_logging.cpp)
target_link_libraries(test_dc_solver_logging PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_dc_solver_logging PROPERTIES TIMEOUT 1200)

add_executable(test_dc_initial_guess unit/test_dc_initial_guess.cpp)
target_link_libraries(test_dc_initial_guess PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_dc_initial_guess PROPERTIES TIMEOUT 1200)

add_executable(test_singular_matrix_report unit/test_singular_matrix_report.cpp)
target_link_libraries(test_singular_matrix_report PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_singular_matrix_report PROPERTIES TIMEOUT 1200)

add_executable(test_element_initial_conditions unit/test_element_initial_conditions.cpp)
target_link_libraries(test_element_initial_conditions PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_element_initial_conditions PROPERTIES TIMEOUT 1200)

add_executable(test_parser_unknown_input unit/test_parser_unknown_input.cpp)
target_link_libraries(test_parser_unknown_input PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_parser_unknown_input PROPERTIES TIMEOUT 1200)

add_executable(test_diode_card unit/test_diode_card.cpp)
target_link_libraries(test_diode_card PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_diode_card PROPERTIES TIMEOUT 1200)

add_executable(test_diode_parameters unit/test_diode_parameters.cpp)
target_link_libraries(test_diode_parameters PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_diode_parameters PROPERTIES TIMEOUT 1200)

add_executable(test_sic_reverse unit/test_sic_reverse.cpp)
target_link_libraries(test_sic_reverse PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_sic_reverse PROPERTIES TIMEOUT 1200)

add_executable(test_sffm unit/test_sffm.cpp)
target_link_libraries(test_sffm PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_sffm PROPERTIES TIMEOUT 1200)

add_executable(test_global_params unit/test_global_params.cpp)
target_link_libraries(test_global_params PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_global_params PROPERTIES TIMEOUT 1200)

add_executable(test_expression_scale_factors unit/test_expression_scale_factors.cpp)
target_link_libraries(test_expression_scale_factors PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_expression_scale_factors PROPERTIES TIMEOUT 1200)

add_executable(test_coupled_inductor_groups unit/test_coupled_inductor_groups.cpp)
target_link_libraries(test_coupled_inductor_groups PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_coupled_inductor_groups PROPERTIES TIMEOUT 1200)

add_executable(test_device_capacitor_methods unit/test_device_capacitor_methods.cpp)
target_link_libraries(test_device_capacitor_methods PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_device_capacitor_methods PROPERTIES TIMEOUT 1200)

add_executable(test_linear_companions unit/test_linear_companions.cpp)
target_link_libraries(test_linear_companions PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_linear_companions PROPERTIES TIMEOUT 1200)

add_executable(test_device_state_restore unit/test_device_state_restore.cpp)
target_link_libraries(test_device_state_restore PRIVATE kirimaspice_lib GTest::gtest_main)
if(KIRIMASPICE_WITH_OSDI)
    add_dependencies(test_device_state_restore osdi_reactive)
    target_compile_definitions(test_device_state_restore PRIVATE
        KIRIMASPICE_TEST_OSDI_REACTIVE="$<TARGET_FILE:osdi_reactive>")
endif()
gtest_discover_tests(test_device_state_restore PROPERTIES TIMEOUT 1200)

add_executable(test_breakdown unit/test_breakdown.cpp)
target_link_libraries(test_breakdown PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_breakdown PROPERTIES TIMEOUT 1200)

add_executable(test_bsim4_mult_q unit/test_bsim4_mult_q.cpp)
target_link_libraries(test_bsim4_mult_q PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bsim4_mult_q PROPERTIES TIMEOUT 1200)

add_executable(test_bsim4_cap_temperature unit/test_bsim4_cap_temperature.cpp)
target_link_libraries(test_bsim4_cap_temperature PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bsim4_cap_temperature PROPERTIES TIMEOUT 1200)

add_executable(test_dual unit/test_dual.cpp)
target_link_libraries(test_dual PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_dual PROPERTIES TIMEOUT 1200)

add_executable(test_bsim4_derivatives unit/test_bsim4_derivatives.cpp)
target_link_libraries(test_bsim4_derivatives PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bsim4_derivatives PROPERTIES TIMEOUT 1200)

add_executable(test_bsim4_leakage unit/test_bsim4_leakage.cpp)
target_link_libraries(test_bsim4_leakage PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bsim4_leakage PROPERTIES TIMEOUT 1200)

add_executable(test_binned_models unit/test_binned_models.cpp)
target_link_libraries(test_binned_models PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_binned_models PROPERTIES TIMEOUT 1200)

add_executable(test_bsim4_ranges unit/test_bsim4_ranges.cpp)
target_link_libraries(test_bsim4_ranges PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bsim4_ranges PROPERTIES TIMEOUT 1200)

add_executable(test_bsim4_effects unit/test_bsim4_effects.cpp)
target_link_libraries(test_bsim4_effects PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bsim4_effects PROPERTIES TIMEOUT 1200)

# The substrate resistances of BSIM4
add_executable(test_bsim4_body unit/test_bsim4_body.cpp)
target_link_libraries(test_bsim4_body PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bsim4_body PROPERTIES TIMEOUT 1200)

add_executable(test_bsim4_channel_delay unit/test_bsim4_channel_delay.cpp)
target_link_libraries(test_bsim4_channel_delay PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bsim4_channel_delay PROPERTIES TIMEOUT 1200)

add_executable(test_bsim4_materials unit/test_bsim4_materials.cpp)
target_link_libraries(test_bsim4_materials PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bsim4_materials PROPERTIES TIMEOUT 1200)

add_executable(test_bsim4_binning unit/test_bsim4_binning.cpp)
target_link_libraries(test_bsim4_binning PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bsim4_binning PROPERTIES TIMEOUT 1200)

add_executable(test_bsim4_vth0_default unit/test_bsim4_vth0_default.cpp)
target_link_libraries(test_bsim4_vth0_default PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bsim4_vth0_default PROPERTIES TIMEOUT 1200)

add_executable(test_noise_coefficients unit/test_noise_coefficients.cpp)
target_link_libraries(test_noise_coefficients PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_noise_coefficients PROPERTIES TIMEOUT 1200)

add_executable(test_igbt_tail unit/test_igbt_tail.cpp)
target_link_libraries(test_igbt_tail PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_igbt_tail PROPERTIES TIMEOUT 1200)

add_executable(test_model_scope unit/test_model_scope.cpp)
target_link_libraries(test_model_scope PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_model_scope PROPERTIES TIMEOUT 1200)

add_executable(test_tline_lossy_transient unit/test_tline_lossy_transient.cpp)
target_link_libraries(test_tline_lossy_transient PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_tline_lossy_transient PROPERTIES TIMEOUT 1200)

add_executable(test_ac_node_conductance unit/test_ac_node_conductance.cpp)
target_link_libraries(test_ac_node_conductance PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_ac_node_conductance PROPERTIES TIMEOUT 1200)

add_executable(test_ac_frequency_grid unit/test_ac_frequency_grid.cpp)
target_link_libraries(test_ac_frequency_grid PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_ac_frequency_grid PROPERTIES TIMEOUT 1200)

add_executable(test_mosfet_default_size unit/test_mosfet_default_size.cpp)
target_link_libraries(test_mosfet_default_size PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_mosfet_default_size PROPERTIES TIMEOUT 1200)

add_executable(test_library_paths unit/test_library_paths.cpp)
target_link_libraries(test_library_paths PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_library_paths PROPERTIES TIMEOUT 1200)

# R, C and L of 0 and below, and M=0
add_executable(test_zero_and_negative_values unit/test_zero_and_negative_values.cpp)
target_link_libraries(test_zero_and_negative_values PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_zero_and_negative_values PROPERTIES TIMEOUT 1200)

# Nodes without a DC path to ground
add_executable(test_floating_nodes unit/test_floating_nodes.cpp)
target_link_libraries(test_floating_nodes PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_floating_nodes PROPERTIES TIMEOUT 1200)

# Where the iterations of a fixed step start, and steps that are too long
add_executable(test_fixed_steps unit/test_fixed_steps.cpp)
target_link_libraries(test_fixed_steps PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_fixed_steps PROPERTIES TIMEOUT 1200)

# The input forms of the model libraries of process design kits
add_executable(test_model_libraries unit/test_model_libraries.cpp)
target_link_libraries(test_model_libraries PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_model_libraries PROPERTIES TIMEOUT 1200)

add_executable(test_message_places unit/test_message_places.cpp)
target_link_libraries(test_message_places PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_message_places PROPERTIES TIMEOUT 1200)

add_executable(test_tline_arrivals unit/test_tline_arrivals.cpp)
target_link_libraries(test_tline_arrivals PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_tline_arrivals PROPERTIES TIMEOUT 1200)

add_executable(test_tline_step_limit unit/test_tline_step_limit.cpp)
target_link_libraries(test_tline_step_limit PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_tline_step_limit PROPERTIES TIMEOUT 1200)

add_executable(test_vdmos_avalanche unit/test_vdmos_avalanche.cpp)
target_link_libraries(test_vdmos_avalanche PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_vdmos_avalanche PROPERTIES TIMEOUT 1200)

add_executable(test_mesfet_reverse unit/test_mesfet_reverse.cpp)
target_link_libraries(test_mesfet_reverse PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_mesfet_reverse PROPERTIES TIMEOUT 1200)

add_executable(test_element_parameters unit/test_element_parameters.cpp)
target_link_libraries(test_element_parameters PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_element_parameters PROPERTIES TIMEOUT 1200)

add_executable(test_resistor_temperature unit/test_resistor_temperature.cpp)
target_link_libraries(test_resistor_temperature PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_resistor_temperature PROPERTIES TIMEOUT 1200)

add_executable(test_bsim4_multiplier_capacitance unit/test_bsim4_multiplier_capacitance.cpp)
target_link_libraries(test_bsim4_multiplier_capacitance PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bsim4_multiplier_capacitance PROPERTIES TIMEOUT 1200)

add_executable(test_gan_hemt_reverse unit/test_gan_hemt_reverse.cpp)
target_link_libraries(test_gan_hemt_reverse PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_gan_hemt_reverse PROPERTIES TIMEOUT 1200)

add_executable(test_igbt_capacitance_transient unit/test_igbt_capacitance_transient.cpp)
target_link_libraries(test_igbt_capacitance_transient PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_igbt_capacitance_transient PROPERTIES TIMEOUT 1200)

add_executable(test_noise_solver_failures unit/test_noise_solver_failures.cpp)
target_link_libraries(test_noise_solver_failures PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_noise_solver_failures PROPERTIES TIMEOUT 1200)

add_executable(test_gmin_aids unit/test_gmin_aids.cpp)
target_link_libraries(test_gmin_aids PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_gmin_aids PROPERTIES TIMEOUT 1200)

add_executable(test_diode_capacitance_transient unit/test_diode_capacitance_transient.cpp)
target_link_libraries(test_diode_capacitance_transient PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_diode_capacitance_transient PROPERTIES TIMEOUT 1200)

add_executable(test_mosfet_level1_spice unit/test_mosfet_level1_spice.cpp)
target_link_libraries(test_mosfet_level1_spice PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_mosfet_level1_spice PROPERTIES TIMEOUT 1200)

add_executable(test_node_names unit/test_node_names.cpp)
target_link_libraries(test_node_names PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_node_names PROPERTIES TIMEOUT 1200)

add_executable(test_transient_breakpoints unit/test_transient_breakpoints.cpp)
target_link_libraries(test_transient_breakpoints PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_transient_breakpoints PROPERTIES TIMEOUT 1200)

add_executable(test_fet_limiting unit/test_fet_limiting.cpp)
target_link_libraries(test_fet_limiting PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_fet_limiting PROPERTIES TIMEOUT 1200)

add_executable(test_cshunt unit/test_cshunt.cpp)
target_link_libraries(test_cshunt PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_cshunt PROPERTIES TIMEOUT 1200)

add_executable(test_source_waveforms unit/test_source_waveforms.cpp)
target_link_libraries(test_source_waveforms PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_source_waveforms PROPERTIES TIMEOUT 1200)

add_executable(test_small_signal_consistency unit/test_small_signal_consistency.cpp)
target_link_libraries(test_small_signal_consistency PRIVATE kirimaspice_lib GTest::gtest_main)
if(KIRIMASPICE_WITH_OSDI)
    add_dependencies(test_small_signal_consistency osdi_ohmic)
    target_compile_definitions(test_small_signal_consistency PRIVATE
        KIRIMASPICE_TEST_OSDI_OHMIC="$<TARGET_FILE:osdi_ohmic>")
endif()
gtest_discover_tests(test_small_signal_consistency PROPERTIES TIMEOUT 1200)

add_executable(test_behavioral_source unit/test_behavioral_source.cpp)
target_link_libraries(test_behavioral_source PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_behavioral_source PROPERTIES TIMEOUT 1200)

add_executable(test_operating_values unit/test_operating_values.cpp)
target_link_libraries(test_operating_values PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_operating_values PROPERTIES TIMEOUT 1200)

add_executable(test_device_value_signals unit/test_device_value_signals.cpp)
target_link_libraries(test_device_value_signals PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_device_value_signals PROPERTIES TIMEOUT 1200)

add_executable(test_random_waveforms unit/test_random_waveforms.cpp)
target_link_libraries(test_random_waveforms PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_random_waveforms PROPERTIES TIMEOUT 1200)

add_executable(test_behavioral_lines unit/test_behavioral_lines.cpp)
target_link_libraries(test_behavioral_lines PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_behavioral_lines PROPERTIES TIMEOUT 1200)

add_executable(test_line_exponentials unit/test_line_exponentials.cpp)
target_link_libraries(test_line_exponentials PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_line_exponentials PROPERTIES TIMEOUT 1200)

add_executable(test_frequency_response unit/test_frequency_response.cpp)
target_link_libraries(test_frequency_response PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_frequency_response PROPERTIES TIMEOUT 1200)

add_executable(test_rational_response unit/test_rational_response.cpp)
target_link_libraries(test_rational_response PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_rational_response PROPERTIES TIMEOUT 1200)

add_executable(test_rational_function unit/test_rational_function.cpp)
target_link_libraries(test_rational_function PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_rational_function PROPERTIES TIMEOUT 1200)

add_executable(test_temperature_values unit/test_temperature_values.cpp)
target_link_libraries(test_temperature_values PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_temperature_values PROPERTIES TIMEOUT 1200)

add_executable(test_dc_parameter_sweep unit/test_dc_parameter_sweep.cpp)
target_link_libraries(test_dc_parameter_sweep PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_dc_parameter_sweep PROPERTIES TIMEOUT 1200)

add_executable(test_control_results unit/test_control_results.cpp)
target_link_libraries(test_control_results PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_control_results PROPERTIES TIMEOUT 1200)

add_executable(test_control_named_results unit/test_control_named_results.cpp)
target_link_libraries(test_control_named_results PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_control_named_results PROPERTIES TIMEOUT 1200)

add_executable(test_control_language unit/test_control_language.cpp)
target_link_libraries(test_control_language PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_control_language PROPERTIES TIMEOUT 1200)

# BSIM4 ngspice comparison tests
add_executable(test_bsim4_ngspice_compare unit/test_bsim4_ngspice_compare.cpp)
target_link_libraries(test_bsim4_ngspice_compare PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bsim4_ngspice_compare PROPERTIES TIMEOUT 1200)

# BSIM4 drain current and conductances against reference runs of ngspice-47
add_executable(test_bsim4_reference unit/test_bsim4_reference.cpp)
target_link_libraries(test_bsim4_reference PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bsim4_reference)

# P-channel devices stamp the mirror of the N-channel ones
add_executable(test_p_channel_stamps unit/test_p_channel_stamps.cpp)
target_link_libraries(test_p_channel_stamps PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_p_channel_stamps)

# Gate capacitances of the three-terminal FETs in a transient
add_executable(test_gate_capacitances unit/test_gate_capacitances.cpp)
target_link_libraries(test_gate_capacitances PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_gate_capacitances)

# Temperatures of a netlist (TNOM) are in degrees Celsius
add_executable(test_netlist_temperatures unit/test_netlist_temperatures.cpp)
target_link_libraries(test_netlist_temperatures PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_netlist_temperatures)

# Parameters through set_parameter are at TNOM and survive set_temperature
add_executable(test_parameters_at_tnom unit/test_parameters_at_tnom.cpp)
target_link_libraries(test_parameters_at_tnom PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_parameters_at_tnom)

# Every analysis evaluates the devices at the circuit temperature, 27 C by default
add_executable(test_circuit_temperature unit/test_circuit_temperature.cpp)
target_link_libraries(test_circuit_temperature PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_circuit_temperature)

# The Gummel-Poon temperature laws against ngspice-47 and by hand
add_executable(test_bjt_temperature unit/test_bjt_temperature.cpp)
target_link_libraries(test_bjt_temperature PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bjt_temperature)

# The level-1 MOSFET's temperature laws against ngspice-47
add_executable(test_mosfet_level1_temperature unit/test_mosfet_level1_temperature.cpp)
target_link_libraries(test_mosfet_level1_temperature PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_mosfet_level1_temperature)

# The step limiting's last evaluation is reset, saved and restored with the state
add_executable(test_limiting_state unit/test_limiting_state.cpp)
target_link_libraries(test_limiting_state PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_limiting_state)

# The level-3 overlap capacitances in AC, also to a grounded terminal
add_executable(test_mosfet_level3_overlap_ac unit/test_mosfet_level3_overlap_ac.cpp)
target_link_libraries(test_mosfet_level3_overlap_ac PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_mosfet_level3_overlap_ac)

# The diode's VJ and CJO with temperature, by hand and against ngspice-47
add_executable(test_diode_capacitance_temperature unit/test_diode_capacitance_temperature.cpp)
target_link_libraries(test_diode_capacitance_temperature PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_diode_capacitance_temperature)

# The level 3 MOSFET against its published equations and ngspice-47
add_executable(test_mosfet_level3_reference unit/test_mosfet_level3_reference.cpp)
target_link_libraries(test_mosfet_level3_reference PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_mosfet_level3_reference)

# BSIM4 high VDS Vth tests
add_executable(test_bsim4_high_vds_vth unit/test_bsim4_high_vds_vth.cpp)
target_link_libraries(test_bsim4_high_vds_vth PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bsim4_high_vds_vth PROPERTIES TIMEOUT 1200)

add_executable(test_bsim3_tangent unit/test_bsim3_tangent.cpp)
target_link_libraries(test_bsim3_tangent PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bsim3_tangent PROPERTIES TIMEOUT 1200)

add_executable(test_bsim4_tangent unit/test_bsim4_tangent.cpp)
target_link_libraries(test_bsim4_tangent PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bsim4_tangent PROPERTIES TIMEOUT 1200)

# BSIM4 transient analysis tests (ngspice comparison)
add_executable(test_bsim4_transient unit/test_bsim4_transient.cpp)
target_link_libraries(test_bsim4_transient PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_bsim4_transient
    PROPERTIES
        TIMEOUT 1200
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
)

#==============================================================================
# MESFET Device Tests
#==============================================================================
add_executable(test_mesfet unit/test_mesfet.cpp)
target_link_libraries(test_mesfet PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_mesfet PROPERTIES TIMEOUT 1200)

#==============================================================================
# TRIAC Device Tests
#==============================================================================
add_executable(test_triac unit/test_triac.cpp)
target_link_libraries(test_triac PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_triac PROPERTIES TIMEOUT 1200)

#==============================================================================
# SPICE3 Raw File Writer Tests
#==============================================================================
add_executable(test_raw_writer unit/test_raw_writer.cpp)
target_link_libraries(test_raw_writer PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_raw_writer PROPERTIES TIMEOUT 1200)

#==============================================================================
# Large Scale Circuit Tests (100-3000 devices)
#==============================================================================
# 100 device tests
add_executable(test_large_scale_100 unit/test_large_scale_100.cpp)
target_link_libraries(test_large_scale_100 PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_large_scale_100 PROPERTIES TIMEOUT 300)  # 5 minutes

# 300 device tests
add_executable(test_large_scale_300 unit/test_large_scale_300.cpp)
target_link_libraries(test_large_scale_300 PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_large_scale_300 PROPERTIES TIMEOUT 600)  # 10 minutes

# 1000 device tests
add_executable(test_large_scale_1000 unit/test_large_scale_1000.cpp)
target_link_libraries(test_large_scale_1000 PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_large_scale_1000 PROPERTIES TIMEOUT 1200)  # 20 minutes

# 3000 device tests
add_executable(test_large_scale_3000 unit/test_large_scale_3000.cpp)
target_link_libraries(test_large_scale_3000 PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_large_scale_3000 PROPERTIES TIMEOUT 1800)  # 30 minutes

#==============================================================================
# ngspice Validation Tests for Large-Scale Circuits
#==============================================================================
add_executable(test_large_scale_validation unit/test_large_scale_validation.cpp)
target_link_libraries(test_large_scale_validation PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_large_scale_validation
    PROPERTIES
        TIMEOUT 1200
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
)

#==============================================================================
# Regression Tests (2025-11-29)
# Verifies BSIM4 temperature recalculation and noise adjoint transfer function
#==============================================================================
add_executable(test_regression_2025_11_29 unit/test_regression_2025_11_29.cpp)
target_link_libraries(test_regression_2025_11_29 PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_regression_2025_11_29 PROPERTIES TIMEOUT 120)

add_executable(test_sha256 unit/test_sha256.cpp)
target_link_libraries(test_sha256 PRIVATE kirimaspice_lib GTest::gtest_main)
gtest_discover_tests(test_sha256)

# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

function(osdi_fixture name source)
    add_library(osdi_${name} MODULE ${source})
    target_compile_features(osdi_${name} PRIVATE cxx_std_23)
    target_include_directories(osdi_${name} PRIVATE ../src)
    target_compile_definitions(osdi_${name} PRIVATE ${ARGN})
    set_target_properties(osdi_${name} PROPERTIES PREFIX "" SUFFIX ".osdi" CXX_VISIBILITY_PRESET default)
endfunction()

osdi_fixture(pair exports.cpp)
osdi_fixture(other exports.cpp OTHER_VERSION OMIT_DESCRIPTORS)
osdi_fixture(no_version exports.cpp OMIT_MINOR)
osdi_fixture(no_count exports.cpp OMIT_COUNT)
osdi_fixture(empty exports.cpp EMPTY_LIBRARY)
osdi_fixture(no_table exports.cpp OMIT_DESCRIPTORS)

add_executable(test_osdi_probe probe.cpp)
target_link_libraries(test_osdi_probe PRIVATE kirimaspice_osdi)
add_dependencies(test_osdi_probe osdi_pair osdi_other osdi_no_version osdi_no_count osdi_empty osdi_no_table)
add_test(NAME osdi_probe COMMAND test_osdi_probe
    $<TARGET_FILE:osdi_pair> $<TARGET_FILE:osdi_other> $<TARGET_FILE:osdi_no_version>
    $<TARGET_FILE:osdi_no_count> $<TARGET_FILE:osdi_empty> $<TARGET_FILE:osdi_no_table>
    "${CMAKE_CURRENT_SOURCE_DIR}/exports.cpp")

osdi_fixture(records records.cpp)
osdi_fixture(short records.cpp SHORT_RECORD OMIT_TABLE)
osdi_fixture(odd records.cpp ODD_STRIDE OMIT_TABLE)
osdi_fixture(missing records.cpp OMIT_TABLE)
osdi_fixture(duplicate records.cpp COLLISION)
osdi_fixture(bad_pins records.cpp BAD_PINS)

add_executable(test_osdi_catalog catalog.cpp)
target_link_libraries(test_osdi_catalog PRIVATE kirimaspice_osdi)
add_dependencies(test_osdi_catalog osdi_records osdi_pair osdi_other osdi_short osdi_odd
    osdi_missing osdi_duplicate osdi_bad_pins)
add_test(NAME osdi_catalog COMMAND test_osdi_catalog
    $<TARGET_FILE:osdi_records> $<TARGET_FILE:osdi_pair> $<TARGET_FILE:osdi_other>
    $<TARGET_FILE:osdi_short> $<TARGET_FILE:osdi_odd> $<TARGET_FILE:osdi_missing>
    $<TARGET_FILE:osdi_duplicate> $<TARGET_FILE:osdi_bad_pins>)

# Execute manually with the trusted result of compiling tests/devices.va.
add_executable(test_osdi_equations equations.cpp)
target_link_libraries(test_osdi_equations PRIVATE kirimaspice_osdi)

osdi_fixture(callbacks callbacks.cpp)
osdi_fixture(ohmic ohmic.cpp)
add_executable(test_osdi_instance instance.cpp)
target_link_libraries(test_osdi_instance PRIVATE kirimaspice_osdi)
add_dependencies(test_osdi_instance osdi_callbacks osdi_ohmic)
add_test(NAME osdi_instance COMMAND test_osdi_instance $<TARGET_FILE:osdi_callbacks> $<TARGET_FILE:osdi_ohmic>)

osdi_fixture(reactive reactive.cpp)

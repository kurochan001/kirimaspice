# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# These libraries exercise only the scalar exports and symbol lookup.
function(osdi_fixture name)
    add_library(osdi_${name} MODULE exports.cpp)
    target_compile_definitions(osdi_${name} PRIVATE ${ARGN})
    set_target_properties(osdi_${name} PROPERTIES PREFIX "" SUFFIX ".osdi" CXX_VISIBILITY_PRESET default)
endfunction()

osdi_fixture(pair)
osdi_fixture(other OTHER_VERSION OMIT_DESCRIPTORS)
osdi_fixture(no_version OMIT_MINOR)
osdi_fixture(no_count OMIT_COUNT)
osdi_fixture(empty EMPTY_LIBRARY)
osdi_fixture(no_table OMIT_DESCRIPTORS)

add_executable(test_osdi_probe probe.cpp)
target_link_libraries(test_osdi_probe PRIVATE kirimaspice_osdi)
add_dependencies(test_osdi_probe osdi_pair osdi_other osdi_no_version osdi_no_count osdi_empty osdi_no_table)
add_test(NAME osdi_probe COMMAND test_osdi_probe
    $<TARGET_FILE:osdi_pair> $<TARGET_FILE:osdi_other> $<TARGET_FILE:osdi_no_version>
    $<TARGET_FILE:osdi_no_count> $<TARGET_FILE:osdi_empty> $<TARGET_FILE:osdi_no_table>
    "${CMAKE_CURRENT_SOURCE_DIR}/exports.cpp")

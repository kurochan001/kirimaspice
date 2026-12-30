// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <cstdint>

// Scalar exports for testing the 0.3 draft, section 2.1. The opaque
// placeholder is deliberately too small to serve as a descriptor.
extern "C" {
std::uint32_t OSDI_VERSION_MAJOR = 0;
#if defined(OTHER_VERSION)
std::uint32_t OSDI_VERSION_MINOR = 5;
#elif !defined(OMIT_MINOR)
std::uint32_t OSDI_VERSION_MINOR = 3;
#endif
#if defined(EMPTY_LIBRARY)
std::uint32_t OSDI_NUM_DESCRIPTORS = 0;
#elif !defined(OMIT_COUNT)
std::uint32_t OSDI_NUM_DESCRIPTORS = 2;
#endif
#ifndef OMIT_DESCRIPTORS
unsigned char OSDI_DESCRIPTORS = 0;
#endif
}

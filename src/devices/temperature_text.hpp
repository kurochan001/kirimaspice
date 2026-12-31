// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <fmt/format.h>
#include <string>

namespace kirimaspice::devices {

// Keep the six decimal places used in diagnostics before C++26 changed
// std::to_string for floating-point arguments.
inline std::string temperature_text(double kelvin) {
    return fmt::format("{:.6f} K", kelvin);
}

}  // namespace kirimaspice::devices

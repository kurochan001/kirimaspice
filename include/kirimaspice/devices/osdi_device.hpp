// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/core/matrix_types.hpp"
#include <stdexcept>

namespace kirimaspice::devices {

/// An external model requested a graceful end at a converged point.
struct ModelRequestedStop : std::runtime_error {
    using std::runtime_error::runtime_error;
};

void check_osdi_requests(const circuit::CircuitGraph& circuit, const DenseVector& solution);

}  // namespace kirimaspice::devices

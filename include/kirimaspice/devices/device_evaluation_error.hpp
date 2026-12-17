// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once
#include <stdexcept>

namespace kirimaspice::devices {

/// A device equation cannot be evaluated at the analysis bias.
class DeviceEvaluationError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

}  // namespace kirimaspice::devices

// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/solvers/temperature_utils.cpp
#include "kirimaspice/solvers/temperature_utils.hpp"
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/devices/device.hpp"
#include <algorithm>

namespace kirimaspice::solvers {

void apply_temperature_to_devices(const circuit::CircuitGraph& circuit, Real temp_K) {
    apply_temperature_to_devices(circuit, temp_K, std::nullopt);
}

void apply_temperature_to_devices(const circuit::CircuitGraph& circuit, Real temp_K,
                                  std::optional<Real> junction_gmin) {
    for (const auto& device : circuit.get_devices()) {
        if (junction_gmin) device->set_junction_gmin(std::max(*junction_gmin, 0.0) * device->parallel_copies());
        device->set_temperature(device->temperature_in(temp_K));
    }
}

}  // namespace kirimaspice::solvers

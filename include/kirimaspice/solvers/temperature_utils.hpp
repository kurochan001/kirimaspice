// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/solvers/temperature_utils.hpp
/**
 * @file temperature_utils.hpp
 * @brief Temperature utility functions for device temperature propagation
 *
 * The implementation is in temperature_utils.cpp, so this header holds
 * only the declaration and needs no device headers.
 */
#pragma once

#include "kirimaspice/core/types.hpp"
#include <functional>
#include <optional>

namespace kirimaspice::circuit {
class CircuitGraph;  // Forward declaration
}

namespace kirimaspice::solvers {

/**
 * @brief Apply temperature to all temperature-aware devices in the circuit.
 * @param circuit The circuit containing devices
 * @param temp_K Temperature in Kelvin
 */
void apply_temperature_to_devices(const circuit::CircuitGraph& circuit, Real temp_K);
/// At analysis startup also set the shunt across each semiconductor junction
/// from .OPTIONS GMIN (Device::set_junction_gmin).
void apply_temperature_to_devices(const circuit::CircuitGraph& circuit, Real temp_K,
                                  std::optional<Real> junction_gmin);

/// Validate all points before the first evaluation and restore the circuit
/// temperature even when evaluation throws.
ConvergenceStatus run_temperature_sweep(const circuit::CircuitGraph& circuit, SimulationConfig& config,
                                        const std::function<ConvergenceStatus(Real)>& solve_point);

}  // namespace kirimaspice::solvers

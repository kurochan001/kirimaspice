// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/solvers/pole_zero_solver.hpp
#pragma once

#include "kirimaspice/core/types.hpp"
#include "kirimaspice/circuit/circuit_graph.hpp"

namespace kirimaspice {

/// Pole-Zero solver
/// Computes roots of the small-signal MNA transfer polynomials.
class PoleZeroSolver {
public:
    /// Perform pole-zero analysis
    /// @param circuit Circuit graph
    /// @param config Simulation configuration with .PZ settings
    /// @return Pole-zero analysis result
    static PoleZeroResult analyze(const circuit::CircuitGraph& circuit,
                                   const SimulationConfig& config);

    /// Analyze one of several requested transfers at the circuit temperature.
    static PoleZeroResult analyze(const circuit::CircuitGraph& circuit,
                                  const SimulationConfig::PZ& request, Real temperature);

    /// Use the circuit temperature and operating-point settings for this transfer.
    static PoleZeroResult analyze(const circuit::CircuitGraph& circuit,
                                  const SimulationConfig::PZ& request, const SimulationConfig& config);

    /// Print pole-zero analysis result to console
    /// @param result Pole-zero analysis result
    static void print_result(const PoleZeroResult& result);
};

} // namespace kirimaspice

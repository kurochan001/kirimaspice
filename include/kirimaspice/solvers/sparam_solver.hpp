// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/solvers/sparam_solver.hpp
#pragma once

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/core/matrix_types.hpp"
#include "kirimaspice/core/types.hpp"
#include <memory>
#include <vector>

namespace kirimaspice::devices { class VoltageSource; }

namespace kirimaspice::solvers {

class ACSolver;

/// The S-parameters of a circuit between its ports, from the small-signal
/// system of the AC analysis (ACSolver::solve_excited). A port is a voltage
/// source with its resistance Z0 inside (VoltageSource::set_port_resistance),
/// from a .PORT line or a V line with PORTNUM, so every port is terminated
/// with its Z0 at the operating point too, as in ngspice-47. One port after
/// the other is driven by 1 V. The waves are normalized to the power, with
/// a = V / (2 sqrt(Z0)) for the incident one, so that a reciprocal network
/// has S_ij = S_ji for any Z0.
class SParameterSolver {
public:
    /// The ports and the sweep are those of config.sparam
    SParameterSolver(const circuit::CircuitGraph& circuit, const SimulationConfig& config)
        : circuit_(circuit), config_(config) {}

    /// The S-parameters at each frequency, with the ports in the order of
    /// their numbers. success is false, and the reason logged, when there is
    /// no port, the port numbers are not 1 to N, or the operating point or a
    /// frequency has no solution.
    SParameterResult solve();

private:
    struct Port {
        std::shared_ptr<const devices::VoltageSource> source;
        Real z0;
    };

    /// S[i][j] at one angular frequency; empty if there is no solution
    static std::vector<std::vector<Complex>> s_matrix(ACSolver& small_signal, const std::vector<Port>& ports,
                                                      Real omega);

    const circuit::CircuitGraph& circuit_;
    const SimulationConfig& config_;
};

} // namespace kirimaspice::solvers

// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/solvers/distortion_solver.hpp
#pragma once

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/core/matrix_types.hpp"
#include "kirimaspice/core/types.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"

#include <string>
#include <vector>

namespace kirimaspice::solvers {

/// One product of the tones, at first * f1 + second * f2
struct DistortionProduct {
    std::string name;   ///< "2f1", "3f1", "f1+f2", "f1-f2" or "2f1-f2"
    std::string ratio;  ///< What its ratio to the fundamental is called: "HD2", "HD3", "IM2" or "IM3"
    int first = 0, second = 0;
    /// Its phasors at each frequency f1, the node voltages and then the branch
    /// currents, with their peak values
    std::vector<ComplexDenseVector> phasors;
};

struct DistortionResult {
    ConvergenceStatus status = ConvergenceStatus::NUMERICAL_ERROR;
    std::string error_message;
    std::vector<Real> frequencies;                ///< f1 [Hz]
    Real second_frequency = 0.0;                  ///< f2 [Hz], 0 without a second tone
    std::vector<ComplexDenseVector> fundamental;  ///< the response at each f1 to the inputs of DISTOF1
    std::vector<DistortionProduct> products;
};

/// The ratio of a product to the fundamental of the same signal [%]
inline Real distortion_percent(Complex product, Complex fundamental) {
    return 100.0 * std::abs(product) / std::abs(fundamental);
}

/// Distortion of small signals (.DISTO), by the Volterra series of the circuit
/// around its operating point up to the third order. The tone at f1 has the
/// amplitudes of DISTOF1, that at f2, if there is one, those of DISTOF2. The
/// first-order response is that of the AC analysis. The curvature of every
/// nonlinear device (DeviceCurvature) mixes it into currents at the sums and
/// differences of the frequencies, and the response of the linear circuit to
/// these at their frequency is the product: 2 f1 and 3 f1 for one tone;
/// f1 + f2, f1 - f2 and 2 f1 - f2 for two. The amplitudes of the second-order
/// products go with the square, and those of the third with the cube, of the
/// inputs, as those of a signal do when it is small.
class DistortionSolver {
public:
    DistortionSolver(const circuit::CircuitGraph& circuit, const SimulationConfig& config);

    DistortionResult solve(const SimulationConfig::Distortion& request);

private:
    const circuit::CircuitGraph& circuit_;
    const SimulationConfig& config_;
    ACSolver ac_;
};

}  // namespace kirimaspice::solvers

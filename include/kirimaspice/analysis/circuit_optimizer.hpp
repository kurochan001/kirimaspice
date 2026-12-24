// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/analysis/circuit_optimizer.hpp
#pragma once

#include "kirimaspice/analysis/netlist_run.hpp"
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/core/types.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace kirimaspice::analysis {

/// Optimization of a circuit (.OPTIMIZE): the values of its parameters,
/// within their bounds, that give the smallest or the largest objective
/// while the constraints hold. The search is one of four of NLopt, each of
/// which finds a local optimum near the initial values: COBYLA, SLSQP
/// (with constraints), BOBYQA and Nelder-Mead (without).
class CircuitOptimizer {
public:
    /// Of a circuit in memory, whose devices' parameters are searched
    /// (R1.resistance) and are left at the optimum. The analysis is that of
    /// config.optimizer, with its times and frequencies.
    CircuitOptimizer(circuit::CircuitGraph& circuit, const SimulationConfig& config);

    /// Of a netlist, which is read again for each evaluation: its .PARAM
    /// values may be searched as well, and its own analyses are run
    CircuitOptimizer(NetlistRunRequest request, const OptimizerConfig& config);

    CircuitOptimizer(const CircuitOptimizer&) = delete;

    /// @throws std::invalid_argument for a name that is no parameter, for
    ///         constraints with an algorithm that takes none, and for an
    ///         objective that the initial values do not give
    OptimizerResult optimize();

private:
    /// What NLopt sees: the parameters scaled to their bounds or not
    struct Function;

    /// The objective, turned to be minimized, then the excess over each
    /// bound of each constraint, relative to that bound (<= 0 where it
    /// holds). Of one point, the last, the values are kept, as NLopt asks
    /// for the objective and for each constraint in turn.
    const std::vector<Real>& values_at(const std::vector<Real>& x);

    /// The derivatives of those values by each parameter (row by row), by
    /// central differences: two more evaluations each, or one where the
    /// parameter lies on a bound. A gradient-based algorithm asks for them.
    const std::vector<std::vector<Real>>& gradients_at(const std::vector<Real>& x);

    /// Those values, evaluated; the objective is infinite where the circuit
    /// gives none
    std::vector<Real> evaluate(const std::vector<Real>& x);

    OutputEvaluator::Values named(const std::vector<Real>& x) const;

    /// The step of gradients_at, relative to the parameter. The objective
    /// comes from a solve that stops at RELTOL, so a step near the rounding
    /// of a double would difference the solver's noise. With 1e-3 the error
    /// of the central difference itself is of the order of the step's
    /// square, 1e-6 of the slope, for an objective that varies on the scale
    /// of the parameter.
    static constexpr Real kGradientStep = 1e-3;

    /// The excess of a constraint, relative to its bound, that still holds it
    static constexpr Real kConstraintTolerance = 1e-4;

    /// One side of a constraint: sign * (value - bound) / scale <= 0
    struct Limit {
        std::size_t output;
        Real sign, bound, scale;
    };

    std::optional<SimulationConfig> own_config_;  ///< Of the circuit in memory, with the optimizer's analysis
    OutputEvaluator evaluator_;
    OptimizerConfig config_;
    SimMode signals_ = SimMode::DC;
    std::vector<std::string> outputs_;  ///< The objective and the constraints' names
    std::vector<Limit> limits_;

    std::uint32_t num_evaluations_ = 0;
    Real highest_ = 0.0, lowest_ = 0.0;  ///< Of the finite objectives so far
    std::vector<Real> last_x_, last_values_, gradient_x_;
    std::vector<std::vector<Real>> last_gradients_;
    std::string last_error_;
};

}  // namespace kirimaspice::analysis

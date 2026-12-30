// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/solvers/transient_solver.hpp"

namespace kirimaspice::solvers {

struct PeriodicOptions {
    Real period;  ///< Known drive period, seconds
    Real step;    ///< Fixed backward Euler step, seconds
    Real relative = 1e-6;
    Real voltage_tolerance = 1e-7;
    Real current_tolerance = 1e-9;
    std::uint32_t max_corrections = 12;
};

enum class PeriodicStatus { success, invalid_input, unsupported, transient_failure, correction_limit };

struct PeriodicResult {
    PeriodicStatus status = PeriodicStatus::invalid_input;
    std::string diagnostic;
    std::uint32_t corrections = 0;
    std::uint64_t period_evaluations = 0;
    std::uint64_t accepted_steps = 0;
    std::uint64_t transient_iterations = 0;
    Real elapsed_seconds = 0;
    Real residual_ratio = 0;  ///< Maximum component error in units of its tolerance

    // Available on success only, including both endpoints of the verified
    // period. Each row of inductor_currents belongs to one time point.
    std::vector<TimePoint> timepoints;
    std::vector<std::string> inductor_names;
    std::vector<DenseVector> inductor_currents;
};

/// Driven shooting with a known period, as specified in docs/spec/PSS.md.
/// Reserve the expanded circuit for this analysis, as for a transient.
class PeriodicSolver {
public:
    explicit PeriodicSolver(const circuit::CircuitGraph& circuit, const SimulationConfig& config = {})
        : circuit_(circuit), config_(config) {}

    PeriodicResult solve(const PeriodicOptions& options) const;

private:
    const circuit::CircuitGraph& circuit_;
    SimulationConfig config_;
};

}  // namespace kirimaspice::solvers

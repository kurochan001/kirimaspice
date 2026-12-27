// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/solvers/requested_analysis.cpp
#include "kirimaspice/solvers/requested_analysis.hpp"

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

#include <spdlog/spdlog.h>

namespace kirimaspice::solvers {

static RequestedAnalysis run_operating_point(circuit::CircuitGraph& circuit, const SimulationConfig& config) {
    spdlog::info("Running DC analysis...");
    RequestedAnalysis::OperatingPoint op;
    const auto status = DCSolver(circuit, config).solve(op.solution, op.stats);
    if (status == ConvergenceStatus::SUCCESS) {
        spdlog::info("DC analysis converged in {} iterations", op.stats.total_iterations);
        const auto nodes = std::min<std::size_t>(circuit.num_nodes() - 1, op.solution.size());
        const auto branches = std::min(circuit.branch_names().size(), op.solution.size() - nodes);
        const auto split = op.solution.begin() + static_cast<std::ptrdiff_t>(nodes);
        op.point = {0.0, {}, DenseVector(op.solution.begin(), split),
                    DenseVector(split, split + static_cast<std::ptrdiff_t>(branches)), status, 0,
                    circuit.device_values(op.solution)};
    }
    return {status, std::move(op)};
}

static RequestedAnalysis run_transient(circuit::CircuitGraph& circuit, const SimulationConfig& config,
                                       const SimulationConfig::Transient& sweep) {
    // A new solver resets the device histories and computes the initial
    // operating point according to this request's UIC flag
    SimulationConfig own = config;
    own.transient = sweep;
    own.tran_requested = true;
    own.fourier.enabled = false;
    const Real step = std::min(sweep.initial_step, sweep.max_step);
    spdlog::info("Running transient analysis: {} to {} s (step: {} s)", sweep.start_time, sweep.end_time, step);
    auto result = TransientSolver(circuit, own).solve(sweep.start_time, sweep.end_time, step);
    const auto status = result.status;
    if (status == ConvergenceStatus::SUCCESS) {
        spdlog::info("Transient analysis completed: {} timepoints", result.timepoints.size());
        spdlog::info("Total iterations: {}", result.stats.total_iterations);
    }
    return {status, std::move(result)};
}

std::string plot_title(AnalysisRequest::Kind kind, bool derived) {
    using Kind = AnalysisRequest::Kind;
    switch (kind) {
        case Kind::DC: return "DC transfer characteristic";
        case Kind::OP: return "Operating Point";
        case Kind::PZ: return "Pole-Zero Analysis";
        case Kind::TF: return "Transfer Function";
        case Kind::SENS:
        case Kind::AC_SENS: return "Sensitivity Analysis";
        case Kind::TRAN: return derived ? "Transient Analysis (linearized)" : "Transient Analysis";
        case Kind::AC: return "AC Analysis";
        case Kind::SP: return "SP Analysis";
        case Kind::DISTO: return "Distortion Analysis";
        case Kind::NOISE: return "Noise Spectral Density Curves";
        case Kind::SPECTRUM: return "Spectrum";
    }
    return "";
}

RequestedAnalysis run_requested_analysis(circuit::CircuitGraph& circuit, const SimulationConfig& config,
                                         const SimulationConfig::ControlSweeps& sweeps, const AnalysisRequest& request) {
    using Kind = AnalysisRequest::Kind;
    switch (request.kind) {
        case Kind::OP:
            return run_operating_point(circuit, config);
        case Kind::DC: {
            spdlog::info("Running DC sweep analysis...");
            DCSweepResult result;
            const auto status = DCSolver(circuit, config).solve_sweep(sweeps.dc[request.index].sweep, result);
            return {status, std::move(result)};
        }
        case Kind::TRAN:
            return run_transient(circuit, config, sweeps.tran[request.index].sweep);
        case Kind::AC: {
            spdlog::info("Running AC analysis...");
            auto result = ACSolver(circuit, config).solve_sweep(sweeps.ac[request.index].sweep);
            const auto status = result.status;
            if (status == ConvergenceStatus::SUCCESS) {
                spdlog::info("AC analysis completed: {} frequency points", result.frequency_points.size());
            }
            return {status, std::move(result)};
        }
        default:
            throw std::invalid_argument("the result of this analysis is no waveform");
    }
}

}  // namespace kirimaspice::solvers

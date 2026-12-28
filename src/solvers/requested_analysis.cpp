// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/solvers/requested_analysis.cpp
#include "kirimaspice/solvers/requested_analysis.hpp"

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/pole_zero_solver.hpp"
#include "kirimaspice/solvers/sparam_solver.hpp"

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
                                       const SimulationConfig::Transient& sweep, TransientMonitor* monitor) {
    // A new solver resets the device histories and computes the initial
    // operating point according to this request's UIC flag
    SimulationConfig own = config;
    own.transient = sweep;
    own.tran_requested = true;
    own.fourier.enabled = false;
    const Real step = std::min(sweep.initial_step, sweep.max_step);
    spdlog::info("Running transient analysis: {} to {} s (step: {} s)", sweep.start_time, sweep.end_time, step);
    auto result = TransientSolver(circuit, own).solve(sweep.start_time, sweep.end_time, step, monitor);
    const auto status = result.status;
    if (status == ConvergenceStatus::SUCCESS) {
        spdlog::info("Transient analysis completed: {} timepoints", result.timepoints.size());
        spdlog::info("Total iterations: {}", result.stats.total_iterations);
    }
    return {status, std::move(result)};
}

static RequestedAnalysis run_noise(circuit::CircuitGraph& circuit, const SimulationConfig& config, const SimulationConfig::Noise& asked) {
    spdlog::info("Running noise analysis...");
    if (!circuit.has_node(asked.output_node) || !circuit.has_node(asked.reference_node)) {
        spdlog::error(".NOISE: V({},{}) names no node of the circuit", asked.output_node, asked.reference_node);
        return {ConvergenceStatus::NUMERICAL_ERROR, NoiseResult{}};
    }
    SimulationConfig own = config;
    own.ac = asked.sweep;
    auto result = NoiseSolver(circuit, own).solve(asked.input_source, circuit.get_node_id(asked.output_node),
                                                  circuit.get_node_id(asked.reference_node));
    return {result.status, std::move(result)};
}

/// Of a solver that says whether it has succeeded
template <class Result>
static RequestedAnalysis finished(Result&& result) {
    const auto status = result.success ? ConvergenceStatus::SUCCESS : ConvergenceStatus::NUMERICAL_ERROR;
    return {status, std::forward<Result>(result)};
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
        case Kind::LOADED: return "Raw File";
    }
    return "";
}

std::vector<std::string> plot_titles(const SimulationConfig& asked, const SimulationConfig::ControlSweeps& sweeps,
                                     const AnalysisRequest& request) {
    using Kind = AnalysisRequest::Kind;
    const auto title = plot_title(request.kind, request.derived);
    switch (request.kind) {
        case Kind::NOISE: return {title, "Integrated Noise"};
        case Kind::DISTO:
            if (sweeps.disto.at(request.index).sweep.f2_over_f1) {
                return {"DISTORTION - IM: f1+f2", "DISTORTION - IM: f1-f2", "DISTORTION - IM: 2f1-f2"};
            }
            return {"DISTORTION - 2nd harmonic", "DISTORTION - 3rd harmonic"};
        case Kind::SENS: return std::vector(request.count, title);
        case Kind::AC_SENS: return std::vector(asked.ac_sensitivity.at(request.index).outputs.size(), title);
        default: return {title};
    }
}

RequestedAnalysis run_requested_analysis(circuit::CircuitGraph& circuit, const SimulationConfig& config, const SimulationConfig& asked,
                                         const SimulationConfig::ControlSweeps& sweeps, const AnalysisRequest& request,
                                         TransientMonitor* monitor) {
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
            return run_transient(circuit, config, sweeps.tran[request.index].sweep, monitor);
        case Kind::AC: {
            spdlog::info("Running AC analysis...");
            auto result = ACSolver(circuit, config).solve_sweep(sweeps.ac[request.index].sweep);
            const auto status = result.status;
            if (status == ConvergenceStatus::SUCCESS) {
                spdlog::info("AC analysis completed: {} frequency points", result.frequency_points.size());
            }
            return {status, std::move(result)};
        }
        case Kind::NOISE:
            return run_noise(circuit, config, one_of(asked.earlier_noise, asked.noise, request.index));
        case Kind::TF: {
            spdlog::info("Running transfer function analysis...");
            SimulationConfig own = config;
            own.tf = one_of(asked.earlier_tf, asked.tf, request.index);
            return finished(TransferFunctionSolver(circuit, own).analyze());
        }
        case Kind::PZ:
            return finished(PoleZeroSolver::analyze(circuit, one_of(asked.earlier_pz, asked.pz, request.index), config));
        case Kind::SENS: {
            spdlog::info("Running sensitivity analysis...");
            // The outputs of one request share its operating point
            const auto first = asked.sensitivity.outputs.begin() + static_cast<std::ptrdiff_t>(request.index);
            SimulationConfig own = config;
            own.sensitivity = asked.sensitivity;
            own.sensitivity.outputs.assign(first, first + static_cast<std::ptrdiff_t>(request.count));
            return finished(SensitivityAnalyzer(circuit, own).analyze());
        }
        case Kind::AC_SENS: {
            const auto& sens = asked.ac_sensitivity.at(request.index);
            return finished(SensitivityAnalyzer(circuit, config).analyze_ac(sens.sweep, sens.outputs));
        }
        case Kind::SP: {
            spdlog::info("Running S-parameter analysis...");
            SimulationConfig own = config;
            own.sparam = sweeps.sp.at(request.index);
            own.sparam.ports = config.sparam.ports;
            return finished(SParameterSolver(circuit, own).solve());
        }
        case Kind::DISTO: {
            spdlog::info("Running distortion analysis...");
            auto result = DistortionSolver(circuit, config).solve(sweeps.disto.at(request.index).sweep);
            const auto status = result.status;
            return {status, std::move(result)};
        }
        case Kind::SPECTRUM:
        case Kind::LOADED:
            break;
    }
    throw std::invalid_argument("the result of a command is not computed again");
}

}  // namespace kirimaspice::solvers

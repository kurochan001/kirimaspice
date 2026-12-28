// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/solvers/requested_analysis.hpp
#pragma once

#include "kirimaspice/core/matrix_types.hpp"
#include "kirimaspice/core/types.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/distortion_solver.hpp"
#include "kirimaspice/solvers/named_results.hpp"
#include "kirimaspice/solvers/noise_solver.hpp"
#include "kirimaspice/solvers/sensitivity_analyzer.hpp"
#include "kirimaspice/solvers/transfer_function_solver.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

#include <cstddef>
#include <string>
#include <variant>
#include <vector>

namespace kirimaspice::circuit {
class CircuitGraph;
}

namespace kirimaspice::solvers {

/// What an analysis has given, or the command fft (NamedResults).
/// The values count when the status is SUCCESS.
struct RequestedAnalysis {
    struct OperatingPoint {
        DenseVector solution;  ///< the voltages of the nodes other than ground, then the branch currents
        SolverStats stats;
        DCSweepPoint point;    ///< the same as a point of a DC sweep has it
    };
    ConvergenceStatus status = ConvergenceStatus::MAX_ITERATIONS;
    std::variant<OperatingPoint, DCSweepResult, TransientResult, ACResult, NamedResults, NoiseResult, TransferFunctionResult,
                 PoleZeroResult, SensitivityAnalysisResult, ACSensitivityResult, SParameterResult, DistortionResult> values;
};

/// The request at `index` of those before the last one and that
template <class T>
const T& one_of(const std::vector<T>& earlier, const T& last, std::size_t index) {
    return index < earlier.size() ? earlier[index] : last;
}

/// Runs an AnalysisRequest: the program does so for its output, and a command of a
/// .CONTROL block that needs the result before that (AnalysisRequest::result). The
/// devices of the circuit have the settings of the request already. It prints
/// nothing: .FOUR is run_fourier_analyses.
/// @param asked,sweeps whose lists hold the request, by AnalysisRequest::Kind
/// @param monitor follows the points of a transient
/// @throws std::invalid_argument for the kinds SPECTRUM and LOADED, which only a command gives
RequestedAnalysis run_requested_analysis(circuit::CircuitGraph& circuit, const SimulationConfig& config, const SimulationConfig& asked,
                                         const SimulationConfig::ControlSweeps& sweeps, const AnalysisRequest& request,
                                         TransientMonitor* monitor = nullptr);

/// What an analysis is called in a raw file and by $curplotname, as in
/// ngspice-47 (run 2026-12-27). `derived`: that of linearize
std::string plot_title(AnalysisRequest::Kind kind, bool derived = false);

/// Those of all plots of a request: a noise has one of its densities and one of its
/// totals, a distortion one for each product, and a sensitivity one for each output
std::vector<std::string> plot_titles(const SimulationConfig& asked, const SimulationConfig::ControlSweeps& sweeps,
                                     const AnalysisRequest& request);

/// Of `all`, the first `common` ones and those of [first, end)
template <class T>
std::vector<T> plot_commands(const std::vector<T>& all, std::size_t common, std::size_t first, std::size_t end) {
    std::vector<T> selected;
    selected.reserve(common + end - first);
    selected.insert(selected.end(), all.begin(), all.begin() + static_cast<std::ptrdiff_t>(common));
    selected.insert(selected.end(), all.begin() + static_cast<std::ptrdiff_t>(first),
                    all.begin() + static_cast<std::ptrdiff_t>(end));
    return selected;
}

/// The signals or measures of one request of DC, transient or AC: those before
/// the first request, which every one has but a derived one (AnalysisRequest::derived),
/// and those up to the next
template <class Sweep, class T>
std::vector<T> commands_of(const std::vector<ControlWaveformSweep<Sweep>>& requests, std::size_t index,
                           std::size_t ControlWaveformSweep<Sweep>::*first, const std::vector<T>& all, bool derived = false) {
    const auto end = index + 1 < requests.size() ? requests[index + 1].*first : all.size();
    return plot_commands(all, derived ? 0 : requests.front().*first, requests[index].*first, end);
}

}  // namespace kirimaspice::solvers

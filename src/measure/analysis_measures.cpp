// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/measure/analysis_measures.cpp
#include "kirimaspice/measure/analysis_measures.hpp"

#include <optional>
#include <string>

#include "kirimaspice/measure/measure.hpp"
#include "kirimaspice/solvers/output_signal.hpp"

namespace kirimaspice::measure {

namespace {

/// The measures of one analysis on its waveforms; with `reason`, each fails
/// with it
std::vector<MeasureResult> evaluate_all(const std::vector<MeasureConfig>& measures,
                                        SimMode analysis, const Waveforms& waveforms,
                                        const std::string& reason = "") {
    std::vector<MeasureResult> results;
    for (const auto& measure : measures) {
        if (measure.analysis_type != analysis) {
            continue;
        }
        results.push_back(reason.empty() ? MeasureEngine::evaluate(measure, waveforms)
                                         : MeasureResult::failure_result(measure.name, reason));
    }
    return results;
}

}  // namespace

std::vector<MeasureResult> transient_measures(const std::vector<MeasureConfig>& measures,
                                              const circuit::CircuitGraph& circuit,
                                              const solvers::TransientResult& result) {
    Waveforms waveforms;
    waveforms.x.reserve(result.timepoints.size());
    for (const auto& point : result.timepoints) {
        waveforms.x.push_back(point.time);
    }
    waveforms.y = [&](const std::string& signal) -> std::optional<std::vector<Real>> {
        const auto output = solvers::output_signal(circuit, signal);
        if (!output) {
            return std::nullopt;
        }
        std::vector<Real> y;
        y.reserve(result.timepoints.size());
        for (const auto& point : result.timepoints) {
            y.push_back(output->value_of(point.node_voltages, point.branch_currents));
        }
        return y;
    };
    return evaluate_all(measures, SimMode::TRANSIENT, waveforms);
}

std::vector<MeasureResult> dc_sweep_measures(const std::vector<MeasureConfig>& measures,
                                             const circuit::CircuitGraph& circuit,
                                             const DCSweepResult& result) {
    Waveforms waveforms;
    std::string reason;
    waveforms.x.reserve(result.points.size());
    for (const auto& point : result.points) {
        if (point.nested_sweep_value) {
            reason = "a nested sweep is not measured";
        } else if (!waveforms.x.empty() && !(point.sweep_value > waveforms.x.back())) {
            reason = "the values of the sweep do not rise";
        }
        waveforms.x.push_back(point.sweep_value);
    }
    waveforms.y = [&](const std::string& signal) -> std::optional<std::vector<Real>> {
        const auto output = solvers::output_signal(circuit, signal);
        if (!output) {
            return std::nullopt;
        }
        std::vector<Real> y;
        y.reserve(result.points.size());
        for (const auto& point : result.points) {
            y.push_back(output->value_of(point.node_voltages, point.branch_currents));
        }
        return y;
    };
    return evaluate_all(measures, SimMode::DC, waveforms, reason);
}

std::vector<MeasureResult> ac_measures(const std::vector<MeasureConfig>& measures,
                                       const circuit::CircuitGraph& circuit,
                                       const solvers::ACResult& result) {
    const std::size_t nodes = circuit.num_nodes() - 1;
    Waveforms waveforms;
    waveforms.x.reserve(result.frequency_points.size());
    for (const auto& point : result.frequency_points) {
        waveforms.x.push_back(point.frequency);
    }
    waveforms.y = [&](const std::string& signal) -> std::optional<std::vector<Real>> {
        // vdb(out) is the part "db" of v(out)
        const auto open = signal.find('(');
        if (open == std::string::npos || open == 0) {
            return std::nullopt;
        }
        const auto part = solvers::ac_part_of(signal.substr(0, open));
        const auto output =
            part ? solvers::output_signal(circuit, signal.substr(0, 1) + signal.substr(open))
                 : std::nullopt;
        if (!output) {
            return std::nullopt;
        }
        std::vector<Real> y;
        y.reserve(result.frequency_points.size());
        for (const auto& point : result.frequency_points) {
            y.push_back(solvers::ac_part(output->value_in(point.solution, nodes), *part));
        }
        return y;
    };
    return evaluate_all(measures, SimMode::AC, waveforms);
}

}  // namespace kirimaspice::measure

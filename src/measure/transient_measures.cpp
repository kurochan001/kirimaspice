// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/measure/transient_measures.cpp
#include "kirimaspice/measure/transient_measures.hpp"

#include "kirimaspice/measure/measure.hpp"
#include "kirimaspice/solvers/output_signal.hpp"

#include <optional>
#include <string>

namespace kirimaspice::measure {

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

    std::vector<MeasureResult> results;
    for (const auto& measure : measures) {
        if (measure.analysis_type == SimMode::TRANSIENT) {
            results.push_back(MeasureEngine::evaluate(measure, waveforms));
        }
    }
    return results;
}

}  // namespace kirimaspice::measure

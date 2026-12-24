// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/analysis/wcase_analyzer.cpp
#include "kirimaspice/analysis/wcase_analyzer.hpp"

#include <fmt/format.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace kirimaspice::analysis {

std::vector<WorstCaseCaseResult> WCaseAnalyzer::cases() const {
    if (config_.variations.size() > kMaxParameters) {
        throw std::invalid_argument(fmt::format("a worst-case analysis takes at most {} parameters, not {}",
                                                kMaxParameters, config_.variations.size()));
    }
    std::vector<std::string> names;
    for (const auto& variation : config_.variations) {
        names.push_back(variation.parameter_name);
    }
    const auto nominal = evaluate_.values_of(names);

    // One parameter after another multiplies the cases by its three values,
    // the nominal one first: so the first case has every parameter nominal
    std::vector<WorstCaseCaseResult> cases(1);
    for (const auto& variation : config_.variations) {
        const Real value = nominal.at(variation.parameter_name);
        const Real deviation = variation.deviation_percent / 100.0;
        const Real low = variation.use_absolute_limits ? variation.min_value : value * (1.0 - deviation);
        const Real high = variation.use_absolute_limits ? variation.max_value : value * (1.0 + deviation);
        std::vector<WorstCaseCaseResult> multiplied;
        for (const Real v : {value, low, high}) {
            for (auto c : cases) {
                c.parameter_values[variation.parameter_name] = v;
                multiplied.push_back(std::move(c));
            }
        }
        cases = std::move(multiplied);
    }
    for (auto& c : cases) {
        for (const auto& [name, value] : c.parameter_values) {
            c.case_name += fmt::format("{}{}={:.6g}", c.case_name.empty() ? "" : ",", name, value);
        }
    }
    return cases;
}

WorstCaseResult WCaseAnalyzer::analyze() {
    const auto signals = config_.analysis_type == WorstCaseConfig::AnalysisType::DC     ? SimMode::DC
                         : config_.analysis_type == WorstCaseConfig::AnalysisType::TRAN ? SimMode::TRANSIENT
                                                                                        : SimMode::AC;
    WorstCaseResult result;
    result.all_cases = cases();
    auto& all = result.all_cases;
    spdlog::info("Worst-case analysis of {}: {} cases", config_.output_variable, all.size());

    auto run = [&](WorstCaseCaseResult& c) {
        try {
            c.output_value = evaluate_(c.parameter_values, signals, {config_.output_variable}).front();
            c.success = true;
        } catch (const std::runtime_error& e) {
            c.output_value = std::numeric_limits<Real>::quiet_NaN();
            c.error = e.what();
        }
    };
    run(all.front());  // alone: a wrong name throws std::invalid_argument here
    // The cases of a netlist each read their own copy of it; those of a
    // circuit in memory take turns on it
    #pragma omp parallel for schedule(dynamic) if (evaluate_.reads_netlist())
    for (std::size_t k = 1; k < all.size(); ++k) {
        try {
            run(all[k]);
        } catch (const std::exception& e) {
            all[k].error = e.what();
        }
    }
    evaluate_.set(all.front().parameter_values);  // as the circuit was found
    result.nominal_value = all.front().output_value;

    const WorstCaseCaseResult* highest = nullptr;
    const WorstCaseCaseResult* lowest = nullptr;
    for (const auto& c : all) {
        if (!c.success) continue;
        if (!highest || c.output_value > highest->output_value) highest = &c;
        if (!lowest || c.output_value < lowest->output_value) lowest = &c;
    }
    if (!highest) return result;
    if (config_.objective == WorstCaseConfig::Objective::MINIMIZE) std::swap(highest, lowest);
    result.worst_case_name = highest->case_name;
    result.worst_value = highest->output_value;
    result.worst_parameter_values = highest->parameter_values;
    result.best_case_name = lowest->case_name;
    result.best_value = lowest->output_value;
    result.best_parameter_values = lowest->parameter_values;
    result.success = true;
    return result;
}

}  // namespace kirimaspice::analysis

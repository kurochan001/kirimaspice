// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/analysis/bsim4_parameter_extractor.cpp
#include "kirimaspice/analysis/bsim4_parameter_extractor.hpp"
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/util/string_utils.hpp"
#include <fmt/format.h>
#include <spdlog/spdlog.h>
#include <nlopt.hpp>
#include <algorithm>
#include <cmath>
#include <functional>
#include <numeric>
#include <stdexcept>

namespace kirimaspice::analysis {

const BSIM4ParameterExtractor::Parameter BSIM4ParameterExtractor::kParameters[] = {
    {"VTH0", &devices::BSIM4Params::vth0, -2.0, 2.0},  // [V]
    {"U0", &devices::BSIM4Params::u0, 0.001, 0.1},     // [m^2/(V s)]
    {"K1", &devices::BSIM4Params::k1, 0.0, 5.0},       // [V^0.5]
    {"VSAT", &devices::BSIM4Params::vsat, 1e4, 2e5},   // [m/s]
    {"PCLM", &devices::BSIM4Params::pclm, 0.0, 5.0},
};

BSIM4ParameterExtractor::BSIM4ParameterExtractor(const BSIM4MeasurementData& measurement_data,
                                                 const devices::BSIM4Params& initial_params)
    : measurement_data_(measurement_data), params_(initial_params) {}

BSIM4ParameterExtractionResult BSIM4ParameterExtractor::extract(
    const std::vector<std::string>& params_to_extract) {
    BSIM4ParameterExtractionResult result;
    auto failure = [&result](std::string message) {
        result.success = false;
        result.message = std::move(message);
        spdlog::error("BSIM4ParameterExtractor: {}", result.message);
        return result;
    };

    parameters_.clear();
    std::vector<double> position;
    for (const auto& name : params_to_extract) {
        const auto known = std::ranges::find(kParameters, util::to_upper_copy(name),
                                             [](const Parameter& p) { return std::string(p.name); });
        if (known == std::ranges::end(kParameters)) {
            return failure(fmt::format("{} cannot be extracted; VTH0, U0, K1, VSAT and PCLM can", name));
        }
        if (std::ranges::contains(parameters_, known->member, &Parameter::member)) {
            return failure(fmt::format("{} is given twice", name));
        }
        const Real start = params_.*known->member;
        if (!(start >= known->lower && start <= known->upper)) {
            return failure(fmt::format("the start value {} of {} is outside {} to {}", start, name,
                                       known->lower, known->upper));
        }
        parameters_.push_back(*known);
        position.push_back((start - known->lower) / known->range());
    }
    if (parameters_.empty()) return failure("no parameter to extract");
    if (measurement_data_.iv_data.empty()) return failure("no measurements");

    // The sum of the squared errors over that of the measured currents. Its
    // square root, the RMS error, has no slope where the fit is exact.
    const auto square = [](Real v) { return v * v; };
    Real measured = 0.0;
    for (const auto& point : measurement_data_.iv_data) measured += square(point.ids_measured);
    if (!(std::isfinite(measured) && measured > 0.0)) {
        return failure("the measured currents are all zero, or not all finite");
    }
    using Value = std::function<Real(const std::vector<double>&)>;
    Value value = [&](const std::vector<double>& at) {
        ++result.num_evaluations;
        apply(at);
        Real sum = 0.0;
        for (const Real error : errors()) sum += square(error);
        return sum / measured;
    };
    const nlopt::vfunc objective = [](const std::vector<double>& at, std::vector<double>& slope, void* data) {
        const auto& f = *static_cast<const Value*>(data);
        for (std::size_t i = 0; i < slope.size(); ++i) {
            constexpr double kStep = 1e-5;  // of the range of the parameter
            auto above = at, below = at;
            above[i] = std::min(1.0, at[i] + kStep);
            below[i] = std::max(0.0, at[i] - kStep);
            slope[i] = (f(above) - f(below)) / (above[i] - below[i]);
        }
        return f(at);
    };

    nlopt::result status = nlopt::FAILURE;
    try {
        nlopt::opt search(nlopt::LD_SLSQP, static_cast<unsigned>(position.size()));
        search.set_lower_bounds(0.0);
        search.set_upper_bounds(1.0);
        search.set_min_objective(objective, &value);
        search.set_xtol_abs(1e-8);
        search.set_ftol_abs(1e-14);
        search.set_maxeval(1000);
        double minimum = 0.0;
        status = search.optimize(position, minimum);

        apply(position);
        for (std::size_t i = 0; i < position.size(); ++i) {
            result.extracted_params[params_to_extract[i]] = params_.*parameters_[i].member;
        }
        const auto remaining = errors();
        Real sum = 0.0;
        for (const Real error : remaining) {
            sum += square(error);
            result.max_error = std::max(result.max_error, std::abs(error));
        }
        result.rms_error = std::sqrt(sum / static_cast<Real>(remaining.size()));
    } catch (const std::exception& e) {
        return failure(std::string("the search failed: ") + e.what());
    }
    if (status == nlopt::MAXEVAL_REACHED) return failure("the search did not converge in 1000 steps");

    result.success = true;
    result.message = "converged";
    for (std::size_t i = 0; i < position.size(); ++i) {
        constexpr double kAtLimit = 1e-6;
        const bool low = position[i] < kAtLimit;
        if (!low && position[i] <= 1.0 - kAtLimit) continue;
        const auto& p = parameters_[i];
        result.message += fmt::format("; {} is at its {} limit {}", p.name, low ? "lower" : "upper",
                                      low ? p.lower : p.upper);
    }
    spdlog::info("BSIM4ParameterExtractor: {} (RMS error {:.3e} A, largest {:.3e} A, {} evaluations)",
                 result.message, result.rms_error, result.max_error, result.num_evaluations);
    return result;
}

void BSIM4ParameterExtractor::apply(const std::vector<double>& position) {
    for (std::size_t i = 0; i < parameters_.size(); ++i) {
        const auto& p = parameters_[i];
        params_.*p.member = p.lower + position[i] * p.range();
    }
}

std::vector<Real> BSIM4ParameterExtractor::errors() const {
    const auto& points = measurement_data_.iv_data;
    circuit::CircuitGraph circuit;
    auto drain_source = [](std::size_t i) { return fmt::format("VD{}", i); };
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto g = fmt::format("g{}", i), d = fmt::format("d{}", i), b = fmt::format("b{}", i);
        circuit.add_voltage_source(fmt::format("VG{}", i), g, "0", points[i].vgs);
        circuit.add_voltage_source(drain_source(i), d, "0", points[i].vds);
        circuit.add_voltage_source(fmt::format("VB{}", i), b, "0", points[i].vbs);
        if (measurement_data_.is_nmos) {
            circuit.add_mosfet_bsim4_n(fmt::format("M{}", i), d, g, "0", b, params_);
        } else {
            circuit.add_mosfet_bsim4_p(fmt::format("M{}", i), d, g, "0", b, params_);
        }
    }
    solvers::DCSolver solver(circuit);
    DenseVector solution;
    SolverStats stats;
    if (solver.solve(solution, stats) != ConvergenceStatus::SUCCESS) {
        std::string at;
        for (const auto& p : parameters_) at += fmt::format(" {}={}", p.name, params_.*p.member);
        throw std::runtime_error("no operating point with" + at);
    }
    // The current of a source flows into its positive terminal
    const Real into_source = measurement_data_.is_nmos ? -1.0 : 1.0;
    std::vector<Real> result;
    result.reserve(points.size());
    for (std::size_t i = 0; i < points.size(); ++i) {
        result.push_back(into_source * solver.get_branch_current(drain_source(i)).value() -
                         points[i].ids_measured);
    }
    return result;
}

} // namespace kirimaspice::analysis

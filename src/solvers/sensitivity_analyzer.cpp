// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/solvers/sensitivity_analyzer.cpp
#include "kirimaspice/solvers/sensitivity_analyzer.hpp"

#include <fmt/format.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>

#include "kirimaspice/devices/current_source.hpp"
#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/voltage_source.hpp"

namespace kirimaspice::solvers {

namespace {

/// dF/dP for the value of an independent source. The source's part of F is
/// linear in its value, so the difference over a step of 1 on each side is
/// the derivative itself, also for a source whose value is 0.
template <class Source>
DenseVector source_derivative(const DCSolver& dc, Source& source, const DenseVector& x) {
    const auto setting = source.dc_setting();
    const Real value = source.present_value();
    source.set_dc_value(value + 1.0);
    DenseVector derivative = dc.device_residual(source, x);
    source.set_dc_value(value - 1.0);
    const DenseVector minus = dc.device_residual(source, x);
    source.restore_dc_setting(setting);
    for (std::size_t i = 0; i < derivative.size(); ++i) {
        derivative[i] = 0.5 * (derivative[i] - minus[i]);
    }
    return derivative;
}

}  // namespace

SensitivityAnalyzer::SensitivityAnalyzer(const circuit::CircuitGraph& circuit,
                                         const SimulationConfig& config)
    : circuit_(circuit),
      config_(config),
      dc_solver_(circuit, config),
      small_signal_(circuit, config) {
    delta_relative_ = config.sensitivity.delta_relative;
}

SensitivityAnalysisResult SensitivityAnalyzer::analyze() {
    DenseVector solution;
    SolverStats stats;
    if (dc_solver_.solve(solution, stats) != ConvergenceStatus::SUCCESS) {
        SensitivityAnalysisResult result;
        result.error_message = "the operating point did not converge";
        return result;
    }
    return analyze(solution);
}

SensitivityAnalysisResult SensitivityAnalyzer::analyze(const DenseVector& nominal_solution) {
    SensitivityAnalysisResult result;
    result.nominal_solution = nominal_solution;
    result.success = false;

    // The outputs, each read in a solution as .TF reads its output
    struct Output {
        std::string name;
        OutputSignal signal;
    };
    const std::size_t nodes = circuit_.num_nodes() - 1;
    std::vector<Output> outputs;
    for (const auto& name : config_.sensitivity.outputs) {
        const auto signal = output_signal(circuit_, name);
        if (!signal) {
            result.error_message = fmt::format(
                "the output must be v(<node>), v(<node>,<node>) or "
                "i(<voltage source>) of the circuit, not {}",
                name);
            return result;
        }
        outputs.push_back({name, *signal});
    }

    auto add = [&](const std::string& device, const std::string& parameter, Real value,
                   const DenseVector& residual_derivative) {
        const DenseVector dx = solve_derivative(residual_derivative);
        if (dx.empty()) {
            result.error_message =
                fmt::format("the small-signal solution for {}:{} failed", device, parameter);
            return false;
        }
        for (const auto& output : outputs) {
            SensitivityResult s;
            s.device_name = device;
            s.parameter_name = parameter;
            s.output = output.name;
            s.nominal_value = value;
            s.nominal_output = output.signal.value_in(nominal_solution, nodes);
            s.sensitivity = output.signal.value_in(dx, nodes);
            if (!std::isfinite(s.sensitivity)) {
                result.error_message =
                    fmt::format("the sensitivity of {} to {}:{} is not finite ({})", output.name,
                                device, parameter, s.sensitivity);
                return false;
            }
            // (d(output) / output) / (dP / P); 0 where the output or the value is 0
            s.normalized_sensitivity =
                (std::abs(s.nominal_output) > 1e-15 && std::abs(value) > 1e-15)
                    ? s.sensitivity * (value / s.nominal_output)
                    : 0.0;
            s.relative_importance = std::abs(s.normalized_sensitivity);
            result.sensitivities.push_back(s);
        }
        return true;
    };

    for (const auto& device : circuit_.get_devices()) {
        if (auto v = std::dynamic_pointer_cast<devices::VoltageSource>(device)) {
            if (!add(v->name(), kSourceValue, v->present_value(),
                     source_derivative(dc_solver_, *v, nominal_solution))) {
                return result;
            }
            continue;
        }
        if (auto i = std::dynamic_pointer_cast<devices::CurrentSource>(device)) {
            if (!add(i->name(), kSourceValue, i->present_value(),
                     source_derivative(dc_solver_, *i, nominal_solution))) {
                return result;
            }
            continue;
        }
        for (const auto& parameter : device->get_perturbable_parameters()) {
            const auto value = device->get_parameter(parameter);
            if (!value) {
                continue;
            }
            if (*value == 0.0) {
                result.not_computed.push_back(fmt::format("{}:{}", device->name(), parameter));
                continue;
            }
            std::string error;
            const auto derivative =
                parameter_derivative(*device, parameter, *value, nominal_solution, error);
            if (!derivative) {
                result.error_message = error;
                return result;
            }
            if (!add(device->name(), parameter, *value, *derivative)) {
                return result;
            }
        }
    }

    if (result.sensitivities.empty()) {
        result.error_message = "No valid sensitivity results computed";
        return result;
    }

    // The largest normalized sensitivity first; equal ones in the order of
    // the devices
    std::stable_sort(result.sensitivities.begin(), result.sensitivities.end(),
                     [](const SensitivityResult& a, const SensitivityResult& b) {
                         return a.relative_importance > b.relative_importance;
                     });

    result.success = true;
    return result;
}

std::optional<DenseVector> SensitivityAnalyzer::parameter_derivative(devices::Device& device,
                                                                     const std::string& parameter,
                                                                     Real value,
                                                                     const DenseVector& x,
                                                                     std::string& error) const {
    const Real delta = std::abs(value) * delta_relative_;
    auto residual_at = [&](Real stepped) -> std::optional<DenseVector> {
        if (!device.set_parameter(parameter, stepped)) {
            return std::nullopt;
        }
        return dc_solver_.device_residual(device, x);
    };
    auto plus = residual_at(value + delta);
    auto other = plus ? residual_at(use_central_difference_ ? value - delta : value) : std::nullopt;
    const bool restored = device.set_parameter(parameter, value);
    if (!plus || !other || !restored) {
        error = fmt::format(
            "{} does not take {} = {} for the step of its sensitivity", device.name(), parameter,
            plus ? (use_central_difference_ ? value - delta : value) : value + delta);
        return std::nullopt;
    }
    const Real width = use_central_difference_ ? 2.0 * delta : delta;
    for (std::size_t i = 0; i < plus->size(); ++i) {
        (*plus)[i] = ((*plus)[i] - (*other)[i]) / width;
    }
    return plus;
}

DenseVector SensitivityAnalyzer::solve_derivative(const DenseVector& residual_derivative) {
    const ComplexDenseVector dx = small_signal_.solve_excited(0.0, [&](ComplexMNASystem& sys) {
        for (std::size_t i = 0; i < residual_derivative.size() && i < sys.I.size(); ++i) {
            sys.I[i] -= Complex(residual_derivative[i], 0.0);
        }
    });
    DenseVector real(dx.size());
    for (std::size_t i = 0; i < dx.size(); ++i) {
        real[i] = dx[i].real();
    }
    return real;
}

std::optional<Real> SensitivityAnalyzer::get_parameter_value(
    const std::string& device_name, const std::string& parameter_name) const {
    try {
        auto device = circuit_.get_device(device_name);
        return device->get_parameter(parameter_name);
    } catch (const std::runtime_error&) {
        // Device not found
        spdlog::warn("Device '{}' not found in circuit", device_name);
        return std::nullopt;
    }
}

bool SensitivityAnalyzer::set_parameter_value(const std::string& device_name,
                                              const std::string& parameter_name, Real value) {
    try {
        auto device = circuit_.get_device(device_name);
        return device->set_parameter(parameter_name, value);
    } catch (const std::runtime_error&) {
        // Device not found
        spdlog::warn("Device '{}' not found in circuit", device_name);
        return false;
    }
}

std::vector<std::pair<std::string, std::string>>
SensitivityAnalyzer::get_perturbable_parameters() const {
    std::vector<std::pair<std::string, std::string>> parameters;
    for (const auto& device : circuit_.get_devices()) {
        for (const auto& param_name : device->get_perturbable_parameters()) {
            parameters.push_back({device->name(), param_name});
        }
    }
    return parameters;
}

} // namespace kirimaspice::solvers

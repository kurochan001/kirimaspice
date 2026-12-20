// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "kirimaspice/solvers/sensitivity_analyzer.hpp"

#include <cmath>
#include <limits>
#include <numbers>

#include <fmt/format.h>

#include "kirimaspice/devices/current_source.hpp"
#include "kirimaspice/devices/voltage_source.hpp"
#include "kirimaspice/solvers/temperature_utils.hpp"

namespace kirimaspice::solvers {
namespace {

// Restore on every exit, including a stepped solve that fails.
template<class F>
struct Restore {
    F restore;
    ~Restore() { restore(); }
};

bool finite(Complex value) {
    return std::isfinite(value.real()) && std::isfinite(value.imag());
}

} // namespace

ACSensitivityResult SensitivityAnalyzer::analyze_ac(const SimulationConfig::AC& sweep,
                                                   const std::vector<std::string>& outputs) const {
    ACSensitivityResult result;
    std::vector<OutputSignal> signals;
    for (const auto& name : outputs) {
        const auto signal = output_signal(circuit_, name);
        if (!signal) {
            result.error_message = fmt::format("unknown AC sensitivity output {}", name);
            return result;
        }
        signals.push_back(*signal);
    }
    if (signals.empty() || !std::isfinite(delta_relative_) || delta_relative_ <= 0.0) {
        result.error_message = "AC sensitivity needs an output and a finite positive parameter step";
        return result;
    }

    SimulationConfig config = config_;
    config.ac = sweep;
    ACSolver nominal_solver(circuit_, config);
    const auto nominal = nominal_solver.solve();
    if (nominal.status != ConvergenceStatus::SUCCESS) {
        result.error_message = "the nominal AC analysis failed";
        return result;
    }
    const auto& devices = circuit_.get_devices();
    Restore restore_bias{[&] {
        apply_temperature_to_devices(circuit_, config.temperature, config.gmin);
        for (const auto& device : devices) {
            device->linearize_at(nominal_solver.operating_point());
        }
    }};

    const auto nodes = circuit_.num_nodes() - 1;
    auto record = [&](const std::string& name, const std::string& parameter, Real value,
                      std::size_t f, std::size_t output, Complex derivative) {
        const auto& point = nominal.frequency_points[f];
        const Complex y = signals[output].value_in(point.solution, nodes);
        if (!finite(y) || !finite(derivative)) {
            result.error_message = fmt::format("non-finite AC sensitivity of {} to {}:{} at {} Hz",
                                               outputs[output], name, parameter, point.frequency);
            return false;
        }
        result.rows.push_back({outputs[output], name, parameter, point.frequency, value, y, derivative});
        return true;
    };

    // The small-signal equations are linear in the source phasor a*exp(j*phi).
    // Excite one source at a time, even when its nominal magnitude is zero.
    auto source_ac = [&](const auto& source) {
        constexpr Real radians = std::numbers::pi_v<Real> / 180;
        const Complex unit = std::polar(1.0, source.ac_phase() * radians);
        for (std::size_t f = 0; f < nominal.frequency_points.size(); ++f) {
            const auto x = nominal_solver.solve_excited(nominal.frequency_points[f].omega,
                [&](ComplexMNASystem& sys) { source.stamp_ac_excitation(sys, unit); });
            if (x.empty()) {
                result.error_message = fmt::format("AC excitation of {} failed", source.name());
                return false;
            }
            for (std::size_t i = 0; i < signals.size(); ++i) {
                const Complex gain = signals[i].value_in(x, nodes);
                if (!record(source.name(), "ACMAG", source.ac_magnitude(), f, i, gain) ||
                    !record(source.name(), "ACPHASE", source.ac_phase(), f, i,
                            gain * Complex(0, radians * source.ac_magnitude()))) {
                    return false;
                }
            }
        }
        return true;
    };
    for (const auto& device : devices) {
        if (const auto* v = dynamic_cast<const devices::VoltageSource*>(device.get())) {
            if (!source_ac(*v)) return result;
        } else if (const auto* i = dynamic_cast<const devices::CurrentSource*>(device.get())) {
            if (!source_ac(*i)) return result;
        }
    }

    // Each trial uses the ordinary AC solver, which recomputes the bias and
    // linearizes every device there. A parameter can change both the circuit
    // equations and the bias at which their small-signal stamps are evaluated.
    ACSolver stepped_solver(circuit_, config);
    auto differentiate = [&](const std::string& name, const std::string& parameter, Real value,
                             Real step, auto set_value, auto restore) {
        const Real plus = value + step;
        const Real minus = use_central_difference_ ? value - step : value;
        if (!std::isfinite(plus) || !std::isfinite(minus) || plus == minus) {
            result.error_message = fmt::format("invalid AC sensitivity step for {}:{}", name, parameter);
            return false;
        }
        Restore reset{restore};
        if (!set_value(plus)) {
            result.not_stepped.push_back(fmt::format("{}:{}", name, parameter));
            return true;
        }
        const auto high = stepped_solver.solve();
        if (high.status != ConvergenceStatus::SUCCESS) {
            result.error_message = fmt::format("AC solve failed for {}:{} at {}", name, parameter, plus);
            return false;
        }
        ACResult low;
        if (use_central_difference_) {
            if (!set_value(minus)) {
                result.not_stepped.push_back(fmt::format("{}:{}", name, parameter));
                return true;
            }
            low = stepped_solver.solve();
            if (low.status != ConvergenceStatus::SUCCESS) {
                result.error_message = fmt::format("AC solve failed for {}:{} at {}", name, parameter, minus);
                return false;
            }
        }
        const auto& other = use_central_difference_ ? low : nominal;
        for (std::size_t f = 0; f < nominal.frequency_points.size(); ++f) {
            for (std::size_t i = 0; i < signals.size(); ++i) {
                const Complex hi = signals[i].value_in(high.frequency_points[f].solution, nodes);
                const Complex lo = signals[i].value_in(other.frequency_points[f].solution, nodes);
                if (!record(name, parameter, value, f, i, (hi - lo) / (plus - minus))) return false;
            }
        }
        return true;
    };
    auto source_dc = [&](auto& source, Real zero_step) {
        const auto setting = source.dc_setting();
        const Real value = source.present_value();
        return differentiate(source.name(), kSourceValue, value,
            value == 0.0 ? zero_step : std::abs(value) * delta_relative_,
            [&](Real stepped) { source.set_dc_value(stepped); return true; },
            [&] { source.restore_dc_setting(setting); });
    };
    for (const auto& device : devices) {
        if (auto* v = dynamic_cast<devices::VoltageSource*>(device.get())) {
            if (!source_dc(*v, config.dc.vntol)) return result;
        } else if (auto* i = dynamic_cast<devices::CurrentSource*>(device.get())) {
            if (!source_dc(*i, config.dc.abstol)) return result;
        } else {
            for (const auto& parameter : device->get_perturbable_parameters()) {
                const auto value = device->get_parameter(parameter);
                if (!value) continue;
                if (*value == 0.0) {
                    result.not_computed.push_back(fmt::format("{}:{}", device->name(), parameter));
                    continue;
                }
                if (!differentiate(device->name(), parameter, *value, std::abs(*value) * delta_relative_,
                    [&](Real stepped) {
                        if (!device->set_parameter(parameter, stepped)) return false;
                        // An integer parameter can accept the write yet truncate the value.
                        const auto actual = device->get_parameter(parameter);
                        return actual && std::abs(*actual - stepped) <=
                               8 * std::numeric_limits<Real>::epsilon() * std::abs(stepped);
                    },
                    [&] { device->set_parameter(parameter, *value); })) return result;
            }
        }
    }
    if (result.rows.empty()) {
        result.error_message = "no AC sensitivity parameters";
        return result;
    }
    result.success = true;
    return result;
}

} // namespace kirimaspice::solvers

// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/solvers/temperature_utils.cpp
#include "kirimaspice/solvers/temperature_utils.hpp"
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/core/constants.hpp"
#include <spdlog/spdlog.h>
#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/device_evaluation_error.hpp"
#include <algorithm>
#include <stdexcept>

namespace kirimaspice::solvers {

void apply_temperature_to_devices(const circuit::CircuitGraph& circuit, Real temp_K) {
    apply_temperature_to_devices(circuit, temp_K, std::nullopt);
}

void apply_temperature_to_devices(const circuit::CircuitGraph& circuit, Real temp_K,
                                  std::optional<Real> junction_gmin) {
    for (const auto& device : circuit.get_devices()) {
        if (junction_gmin) device->set_junction_gmin(std::max(*junction_gmin, 0.0) * device->parallel_copies());
        try {
            device->set_circuit_temperature(temp_K);
        } catch (const std::domain_error& e) {  // the device's parameters have no value at this temperature
            throw devices::DeviceEvaluationError(device->name() + ": " + e.what());
        }
    }
}

ConvergenceStatus run_temperature_sweep(const circuit::CircuitGraph& circuit, SimulationConfig& config,
                                        const std::function<ConvergenceStatus(Real)>& solve_point) {
    const auto& values = config.temp_sweep.temperatures;
    if (values.empty()) return ConvergenceStatus::SUCCESS;
    if (!std::ranges::all_of(values, core::valid_kelvin)) {
        spdlog::error("Temperature sweep needs finite temperatures above absolute zero");
        return ConvergenceStatus::NUMERICAL_ERROR;
    }
    const Real original = config.temperature;
    const auto restore = [&] {
        config.temperature = original;
        apply_temperature_to_devices(circuit, original, config.gmin);
    };
    auto status = ConvergenceStatus::SUCCESS;
    try {
        for (const auto kelvin : values) {
            config.temperature = kelvin;
            const auto point = solve_point(kelvin);
            if (point != ConvergenceStatus::SUCCESS) status = point;
        }
    } catch (...) {
        restore();
        throw;
    }
    restore();
    return status;
}

}  // namespace kirimaspice::solvers

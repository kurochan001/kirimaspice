// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/solvers/sparam_solver.cpp
#include "kirimaspice/solvers/sparam_solver.hpp"
#include "kirimaspice/devices/voltage_source.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/util/string_utils.hpp"
#include <spdlog/spdlog.h>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <utility>

namespace kirimaspice::solvers {

namespace {

// The sweep of config.sparam as one of the AC analysis, which has its grid
std::optional<SimulationConfig::AC> ac_sweep(const SParameterConfig& sparam) {
    using Type = SimulationConfig::AC::SweepType;
    SimulationConfig::AC ac;
    if (util::equals_icase(sparam.sweep_type, "LIN")) ac.sweep_type = Type::LIN;
    else if (util::equals_icase(sparam.sweep_type, "DEC")) ac.sweep_type = Type::DEC;
    else if (util::equals_icase(sparam.sweep_type, "OCT")) ac.sweep_type = Type::OCT;
    else return std::nullopt;
    ac.start_freq = sparam.start_freq;
    ac.stop_freq = sparam.stop_freq;
    ac.num_points = sparam.num_points;
    return ac;
}

} // namespace

SParameterResult SParameterSolver::solve() {
    SParameterResult result;
    result.ports = config_.sparam.ports;
    if (result.ports.empty()) {
        spdlog::error("S-parameters: the netlist has no port (.PORT, or a voltage source with PORTNUM)");
        return result;
    }
    std::stable_sort(result.ports.begin(), result.ports.end(),
                     [](const auto& a, const auto& b) { return a.port_number < b.port_number; });
    std::vector<Port> ports;
    for (const auto& port : result.ports) {
        if (port.port_number != ports.size() + 1) {
            spdlog::error("S-parameters: the {} ports must have the numbers 1 to {}, each once",
                          result.ports.size(), result.ports.size());
            return result;
        }
        ports.push_back({std::dynamic_pointer_cast<const devices::VoltageSource>(circuit_.get_device(port.source)),
                         port.impedance});
    }

    const auto sweep = ac_sweep(config_.sparam);
    if (!sweep) {
        spdlog::error("S-parameters: unknown sweep type {} (expected LIN, DEC or OCT)", config_.sparam.sweep_type);
        return result;
    }
    ACSolver small_signal(circuit_, config_);
    for (const Real frequency : ac_frequency_points(*sweep, config_.dc.reltol)) {
        auto matrix = s_matrix(small_signal, ports, 2.0 * std::numbers::pi * frequency);
        if (matrix.empty()) {
            spdlog::error("S-parameters: no solution at {} Hz", frequency);
            return result;
        }
        result.frequency_points.push_back({frequency, std::move(matrix)});
    }
    result.success = !result.frequency_points.empty();
    spdlog::info("S-parameter analysis complete: {} ports, {} frequency points", ports.size(),
                 result.frequency_points.size());
    return result;
}

std::vector<std::vector<Complex>> SParameterSolver::s_matrix(ACSolver& small_signal, const std::vector<Port>& ports,
                                                             Real omega) {
    std::vector<std::vector<Complex>> s(ports.size(), std::vector<Complex>(ports.size()));
    for (std::size_t j = 0; j < ports.size(); ++j) {
        // The other sources stay at 0, whatever AC value they have
        const auto x = small_signal.solve_excited(
            omega, [&](ComplexMNASystem& sys) { ports[j].source->stamp_ac_excitation(sys, 1.0); });
        if (x.empty()) return {};
        const auto at = [&](NodeId node) { return node == NODE_GND ? Complex{} : x[node - 1]; };
        for (std::size_t i = 0; i < ports.size(); ++i) {
            // V_i = sqrt(Z0_i) (a_i + b_i), where only a_j = 1 V / (2 sqrt(Z0_j)) is not 0
            const Complex v = at(ports[i].source->nodes()[0]) - at(ports[i].source->nodes()[1]);
            s[i][j] = 2.0 * v * std::sqrt(ports[j].z0 / ports[i].z0) - (i == j ? 1.0 : 0.0);
            if (!std::isfinite(s[i][j].real()) || !std::isfinite(s[i][j].imag())) return {};
        }
    }
    return s;
}

} // namespace kirimaspice::solvers

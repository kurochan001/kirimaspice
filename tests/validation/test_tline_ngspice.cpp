// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/validation/test_tline_ngspice.cpp
// Transmission Line validation tests comparing with ngspice reference data

#include <gtest/gtest.h>
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"
#include <algorithm>
#include <fstream>
#include <sstream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>
#include <cmath>

using namespace kirimaspice;

// Helper function to load ngspice reference data
std::map<Real, std::vector<Real>> load_ngspice_data(const std::string& filepath) {
    std::map<Real, std::vector<Real>> data;
    std::ifstream file(filepath);

    if (!file.is_open()) {
        throw std::runtime_error("Failed to open file: " + filepath);
    }

    std::string line;
    bool data_started = false;

    while (std::getline(file, line)) {
        // Skip header lines
        if (line.find("Index") != std::string::npos) {
            data_started = true;
            std::getline(file, line); // Skip separator line
            continue;
        }

        if (!data_started || line.empty()) continue;

        std::istringstream iss(line);
        int index;
        Real time, v1, v2, v3;

        if (iss >> index >> time >> v1 >> v2 >> v3) {
            data[time] = {v1, v2, v3};
        }
    }

    return data;
}

// A step of 1 V at 0.5 ns with a rise of 1 ns, through 50 ohm, into a line of
// 50 ohm and 5 ns. The references are the output of ngspice-47 for
// tests/validation/ngspice/tline_*.cir, every 0.1 ns.
constexpr Real kDelay = 5e-9;
constexpr Real kStep = 2e-11;
enum Column : std::size_t { kInput = 1, kLoad = 2 };  // v(2) and v(3) of a reference row

solvers::TransientResult run_step(circuit::CircuitGraph& circuit, Real stop) {
    circuit.add_pulse_voltage_source("Vin", "1", "0", 0.0, 1.0, 0.5e-9, 1e-9, 1e-9, 1e-6, 2e-6);
    circuit.add_resistor("Rs", "1", "2", 50.0);
    SimulationConfig config;
    config.transient.use_adaptive_timestep = false;
    solvers::TransientSolver solver(circuit, config);
    return solver.solve(0.0, stop, kStep);
}

Real voltage_at(const circuit::CircuitGraph& circuit, const solvers::TransientResult& result,
                const std::string& node, Real time) {
    const NodeId id = circuit.get_node_id(node);
    const auto closest = std::ranges::min_element(
        result.timepoints, {}, [time](const auto& tp) { return std::abs(tp.time - time); });
    EXPECT_NEAR(closest->time, time, 1e-3 * kStep);
    return closest->node_voltages[id - 1];
}

/// Largest difference between a node's voltage and the reference, over all its rows
Real largest_difference(const std::map<Real, std::vector<Real>>& reference,
                        const circuit::CircuitGraph& circuit, const solvers::TransientResult& result,
                        const std::string& node, Column column) {
    Real largest = 0.0;
    for (const auto& [time, row] : reference) {
        largest = std::max(largest, std::abs(voltage_at(circuit, result, node, time) - row[column]));
    }
    return largest;
}

//==============================================================================
// Test 1: Matched load, the line as a ladder of 20 LC sections
//==============================================================================

TEST(TLineNgspiceValidation, MatchedTermination_LCLadder) {
    const auto reference = load_ngspice_data("tests/validation/results/tline_matched_ngspice.txt");
    ASSERT_EQ(reference.size(), 201u);

    circuit::CircuitGraph circuit;
    circuit.add_tline_lumped("T1", "2", "0", "3", "0", 50.0, kDelay, 20);
    circuit.add_resistor("Rload", "3", "0", 50.0);
    const auto result = run_step(circuit, 20e-9);
    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);

    EXPECT_LT(largest_difference(reference, circuit, result, "2", kInput), 2e-3);
    EXPECT_LT(largest_difference(reference, circuit, result, "3", kLoad), 2e-3);

    // The line itself: half the step reaches the load one delay later
    // (the middle of the source's rise is at 1 ns), and nothing comes back
    EXPECT_NEAR(voltage_at(circuit, result, "3", 3e-9), 0.0, 1e-3);
    EXPECT_NEAR(voltage_at(circuit, result, "3", 1e-9 + kDelay), 0.25, 0.05);
    EXPECT_NEAR(voltage_at(circuit, result, "3", 19e-9), 0.5, 0.01);
    EXPECT_NEAR(voltage_at(circuit, result, "2", 19e-9), 0.5, 0.01);
}

//==============================================================================
// Test 2: Open end, the line as a ladder of 20 LC sections
//==============================================================================

TEST(TLineNgspiceValidation, OpenTermination_LCLadder) {
    const auto reference = load_ngspice_data("tests/validation/results/tline_open_ngspice.txt");
    ASSERT_EQ(reference.size(), 301u);

    circuit::CircuitGraph circuit;
    circuit.add_tline_lumped("T1", "2", "0", "3", "0", 50.0, kDelay, 20);
    const auto result = run_step(circuit, 30e-9);
    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);

    EXPECT_LT(largest_difference(reference, circuit, result, "2", kInput), 2e-3);
    EXPECT_LT(largest_difference(reference, circuit, result, "3", kLoad), 2e-3);

    // The line itself: the open end doubles the wave after one delay, and
    // the input sees the reflection after two
    EXPECT_NEAR(voltage_at(circuit, result, "3", 3e-9), 0.0, 1e-3);
    EXPECT_NEAR(voltage_at(circuit, result, "2", 9e-9), 0.5, 0.02);
    EXPECT_NEAR(voltage_at(circuit, result, "3", 29e-9), 1.0, 0.02);
    EXPECT_NEAR(voltage_at(circuit, result, "2", 29e-9), 1.0, 0.02);
}

//==============================================================================
// Test 3: Shorted end, the lossless line T
//==============================================================================

TEST(TLineNgspiceValidation, ShortTermination) {
    const auto reference = load_ngspice_data("tests/validation/results/tline_short_ngspice.txt");
    ASSERT_EQ(reference.size(), 301u);

    parser::NetlistParser parser;
    const auto parsed = parser.parse_string("line\nT1 2 0 3 0 Z0=50 TD=5n\nRload 3 0 0.01\n.end\n");
    auto& circuit = *parsed.circuit;
    const auto result = run_step(circuit, 30e-9);
    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);

    // ngspice's interpolation of the delayed wave rounds the two corners of
    // the reflected edge by 0.62 mV; elsewhere the programs agree to 1e-11 V
    EXPECT_LT(largest_difference(reference, circuit, result, "2", kInput), 1e-3);
    EXPECT_LT(largest_difference(reference, circuit, result, "3", kLoad), 1e-6);

    // The exact waves: the shorted end returns the step with the reflection
    // coefficient (Rload - Z0) / (Rload + Z0), two delays later at the input
    const auto step = [](Real t) { return 0.5 * std::clamp((t - 0.5e-9) / 1e-9, 0.0, 1.0); };
    constexpr Real kReflection = (0.01 - 50.0) / (0.01 + 50.0);
    const NodeId input = circuit.get_node_id("2"), load = circuit.get_node_id("3");
    for (const auto& tp : result.timepoints) {
        ASSERT_NEAR(tp.node_voltages[input - 1],
                    step(tp.time) + kReflection * step(tp.time - 2.0 * kDelay), 1e-9) << tp.time;
        ASSERT_NEAR(tp.node_voltages[load - 1], (1.0 + kReflection) * step(tp.time - kDelay), 1e-12)
            << tp.time;
    }
}

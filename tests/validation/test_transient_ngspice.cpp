// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Transients of a diode and of a bipolar transistor without capacitances,
// against ngspice's waveforms in validation/. ngspice-47 gives the same
// waveforms: at most 0.05 uV apart for the rectifier and 18 uV for the
// collector of the amplifier (run 2026-12-24).

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"
#include "source_path.hpp"

using namespace kirimaspice;

namespace {

/// The rows of numbers of a file of ngspice's wrdata
std::vector<std::vector<Real>> read_columns(const std::string& path) {
    std::ifstream file(test::source_path(path));
    std::vector<std::vector<Real>> rows;
    for (std::string line; std::getline(file, line);) {
        std::istringstream numbers(line);
        std::vector<Real> row;
        for (Real x; numbers >> x;) row.push_back(x);
        if (!row.empty()) rows.push_back(row);
    }
    return rows;
}

/// The largest distance of a node's voltage from a column of the reference,
/// on straight lines between the points of the run
Real largest_difference(const circuit::CircuitGraph& circuit, const solvers::TransientResult& result,
                        const std::string& node, const std::vector<std::vector<Real>>& reference,
                        std::size_t time, std::size_t column) {
    const auto& points = result.timepoints;
    const NodeId id = circuit.get_node_id(node) - 1;
    Real worst = 0.0;
    std::size_t i = 1;
    for (const auto& row : reference) {
        while (i + 1 < points.size() && points[i].time < row[time]) ++i;
        const auto& a = points[i - 1];
        const auto& b = points[i];
        const Real u = (row[time] - a.time) / (b.time - a.time);
        const Real v = a.node_voltages[id] + u * (b.node_voltages[id] - a.node_voltages[id]);
        worst = std::max(worst, std::abs(v - row[column]));
    }
    return worst;
}

/// The output of the rectifier at an input voltage: the current i of the
/// load solves vin = 1 kohm i + VT ln(1 + i / IS). Its left side grows with
/// i, so bisection finds it.
Real rectified(Real vin) {
    const Real vt = 1.380649e-23 * 300.15 / 1.602176634e-19;
    if (vin <= 0.0) return 1e3 * 1e-14 * std::expm1(vin / vt);
    Real low = 0.0, high = vin / 1e3;
    for (int i = 0; i < 100; ++i) {
        const Real middle = 0.5 * (low + high);
        (1e3 * middle + vt * std::log1p(middle / 1e-14) < vin ? low : high) = middle;
    }
    return 1e3 * low;
}

}  // namespace

TEST(TransientNgspice, HalfWaveRectifier) {
    parser::NetlistParser parser;
    const auto parsed = parser.parse_string(
        "rectifier\nV1 in 0 SIN(0 10 60)\nD1 in out dd\nR1 out 0 1k\n.model dd D(IS=1e-14 N=1)\n.end\n");
    solvers::TransientSolver solver(*parsed.circuit, parsed.config);
    const auto result = solver.solve(0.0, 50e-3, 1e-6);
    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);

    const auto reference = read_columns("validation/diode_rectifier_ngspice.txt");  // time in out i(v1)
    ASSERT_EQ(reference.size(), 5008u);
    const auto peak = std::max_element(reference.begin(), reference.end(),
                                       [](const auto& a, const auto& b) { return a[2] < b[2]; });
    EXPECT_NEAR((*peak)[2], 9.28724, 1e-5);
    EXPECT_LT(largest_difference(*parsed.circuit, result, "in", reference, 0, 1), 1e-6);
    // ngspice itself is 85 uV from the exact solution, by its RELTOL
    EXPECT_LT(largest_difference(*parsed.circuit, result, "out", reference, 0, 2), 1e-4);

    const NodeId in = parsed.circuit->get_node_id("in") - 1, out = parsed.circuit->get_node_id("out") - 1;
    Real worst = 0.0;
    for (const auto& p : result.timepoints)
        worst = std::max(worst, std::abs(p.node_voltages[out] - rectified(p.node_voltages[in])));
    EXPECT_LT(worst, 1e-6);
}

TEST(TransientNgspice, CommonEmitterAmplifier) {
    // The circuit of validation/bjt_amplifier.cir, near saturation
    parser::NetlistParser parser;
    const auto parsed = parser.parse_string(
        "amplifier\nVcc vcc 0 5\nVbase base 0 SIN(0.75 0.005 1000)\nRb base b 1k\nRc vcc coll 1k\n"
        "Q1 coll b 0 Q_NPN\n.model Q_NPN NPN(IS=1e-14 BF=100 NF=1.0)\n.end\n");
    solvers::TransientSolver solver(*parsed.circuit, parsed.config);
    const auto result = solver.solve(0.0, 10e-3, 1e-6);
    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);

    const auto reference = read_columns("validation/bjt_amplifier_ngspice.txt");  // time time base b coll i(vcc)
    ASSERT_EQ(reference.size(), 10008u);
    EXPECT_LT(largest_difference(*parsed.circuit, result, "b", reference, 1, 3), 1e-6);
    EXPECT_LT(largest_difference(*parsed.circuit, result, "coll", reference, 1, 4), 1e-5);
}

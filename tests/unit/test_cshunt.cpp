// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// .OPTIONS CSHUNT connects a capacitor from every node of the netlist to
// ground (CircuitGraph::set_node_shunt_capacitance), as in ngspice, and a
// transient that fails names the nodes that no capacitance holds.

#include <gtest/gtest.h>

#include <cmath>
#include <complex>
#include <map>
#include <memory>
#include <numbers>
#include <sstream>
#include <string>

#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/devices/capacitor.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

using namespace kirimaspice;

namespace {

/// The shunt capacitors of a circuit: node name to capacitance
std::map<std::string, Real> shunts(const circuit::CircuitGraph& circuit) {
    std::map<std::string, Real> found;
    for (const auto& device : circuit.get_devices()) {
        const auto* capacitor = dynamic_cast<const devices::Capacitor*>(device.get());
        if (!capacitor || !device->name().starts_with("cshunt#")) continue;
        const std::string node = device->name().substr(7);
        EXPECT_EQ(device->nodes().at(0), circuit.get_node_id(node));
        EXPECT_EQ(device->nodes().at(1), NODE_GND);
        found[node] = capacitor->capacitance();
    }
    return found;
}

/// What an action writes to the log at the level of errors and warnings
template <typename Action>
std::string logged(Action action) {
    std::ostringstream captured;
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(captured);
    sink->set_pattern("%v");
    auto logger = std::make_shared<spdlog::logger>("cshunt", sink);
    logger->set_level(spdlog::level::warn);
    const auto previous = spdlog::default_logger();
    spdlog::set_default_logger(logger);
    action();
    spdlog::set_default_logger(previous);
    return captured.str();
}

solvers::TransientResult run_transient(const parser::NetlistParseResult& parsed) {
    const auto& tran = parsed.config.transient;
    return solvers::TransientSolver(*parsed.circuit, parsed.config).solve(tran.start_time, tran.end_time, tran.max_step);
}

}  // namespace

// ngspice-47 adds five capacitors to this circuit ("Option cshunt: 5
// capacitors added", run 2026-12-23): the internal nodes of Q1 (RB, RC, RE)
// and D1 (RS) are not nodes of the netlist, and that of the subcircuit is.
TEST(Cshunt, EveryNodeOfTheNetlistGetsACapacitor) {
    const std::string netlist =
        "t\nV1 c 0 5\nI1 0 b 10u\nRb b gnd 100k\nQ1 c b e q\nRe e 0 1k\nX1 b e s\nD1 b dd dm\nRd dd 0 10k\n"
        ".subckt s a z\nR1 a m 50k\nR2 m z 50k\n.ends\n"
        ".model q npn bf=100 rb=100 rc=10 re=1\n.model dm d is=1e-14 rs=100\n";
    auto parsed = parser::NetlistParser().parse_string(netlist + ".options cshunt=1p\n.end\n");
    parsed.circuit->expand_all_subcircuits();
    const std::map<std::string, Real> expected = {{"b", 1e-12}, {"c", 1e-12}, {"e", 1e-12}, {"dd", 1e-12}, {"x1.m", 1e-12}};
    EXPECT_EQ(shunts(*parsed.circuit), expected);

    for (const std::string option : {"", ".options cshunt=0\n"}) {
        auto none = parser::NetlistParser().parse_string(netlist + option + ".end\n");
        none.circuit->expand_all_subcircuits();
        EXPECT_TRUE(shunts(*none.circuit).empty()) << option;
    }
}

// A circuit without subcircuits has its capacitors as soon as it is read
// A probe of a current adds a node to the circuit, which is no node of the netlist: the
// capacitors, and so the time constant, are those without the probe. That of a terminal
// of an instance had one more at out. 1 V over R1 into R2 || 1 nF is
// 0.5 (1 - exp(-t/0.5 us)) V.
TEST(Cshunt, AProbeAddsNoCapacitor) {
    const std::string netlist = "t\nV1 in 0 DC 0 AC 1 PWL(0 0 1n 1)\nR1 in out 1k\nX1 out 0 load\nB1 b 0 I=I(R1)\nR3 b 0 1k\n"
                                ".subckt load p n\nX2 p n inner\n.ends\n.subckt inner p n\nR2 p n 1k\n.ends\n"
                                ".options cshunt=1n reltol=1e-6\n.tran 1n 1u\n";
    const auto plain = parser::NetlistParser().parse_string(netlist + ".end\n");
    plain.circuit->expand_all_subcircuits();
    ASSERT_EQ(shunts(*plain.circuit).size(), 3u);
    for (const std::string probe : {"i(X1:p)", "i(X1:p) i(X1:n)", "i(X1.X2:p) i(X1:p)", "i(X1.X2.R2) i(R1)", "i(V1) p(R1)"}) {
        const auto probed = parser::NetlistParser().parse_string(netlist + ".probe " + probe + "\n.end\n");
        probed.circuit->expand_all_subcircuits();
        EXPECT_EQ(shunts(*probed.circuit), shunts(*plain.circuit)) << probe;
        const auto result = run_transient(probed);
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS) << probe;
        const auto out = probed.circuit->get_node_id("out") - 1;
        EXPECT_NEAR(result.timepoints.back().node_voltages[out], 0.5 * (1.0 - std::exp(-2.0)), 1e-3) << probe;
    }
}

TEST(Cshunt, NeedsNoExpansion) {
    const auto parsed = parser::NetlistParser().parse_string("t\nI1 0 a 1\nR1 a 0 1k\n.options cshunt=2f\n.end\n");
    EXPECT_EQ(shunts(*parsed.circuit), (std::map<std::string, Real>{{"a", 2e-15}}));
}

TEST(Cshunt, ANegativeValueIsIgnoredWithAWarning) {
    const std::string log = logged([] {
        const auto parsed = parser::NetlistParser().parse_string("t\nI1 0 a 1\nR1 a 0 1k\n.options cshunt=-1p\n.end\n");
        EXPECT_TRUE(shunts(*parsed.circuit).empty());
    });
    EXPECT_NE(log.find("CSHUNT=-1p is negative and ignored"), std::string::npos) << log;
}

// V(a) = I R / (1 + j w R C)
TEST(Cshunt, ActsInAcAnalysis) {
    auto parsed = parser::NetlistParser().parse_string(
        "t\nI1 0 a 0 AC 1\nR1 a 0 100k\n.options cshunt=1p\n.ac lin 1 1meg 1meg\n.end\n");
    const auto result = solvers::ACSolver(*parsed.circuit, parsed.config).solve();
    ASSERT_EQ(result.frequency_points.size(), 1u);
    const std::complex<Real> expected = 1e5 / std::complex<Real>(1.0, 2.0 * std::numbers::pi * 1e6 * 1e5 * 1e-12);
    const auto got = result.frequency_points[0].solution[0];
    EXPECT_NEAR(got.real(), expected.real(), 1e-9 * std::abs(expected));
    EXPECT_NEAR(got.imag(), expected.imag(), 1e-9 * std::abs(expected));
}

// Two nodes that jump whatever the time step: a current switched at 1 ns into
// a nonlinear resistance (a), and into one beside 1e-18 F (h). With one iteration
// per step neither settles, and only a is without capacitance.
TEST(Cshunt, AFailedTransientNamesTheNodesWithoutCapacitance) {
    const auto run = [](const std::string& options) {
        return logged([&] {
            auto parsed = parser::NetlistParser().parse_string(
                "t\nB1 0 a I=time>1n?1m:0\nR1 a 0 100k\nB3 a 0 I=1u*v(a)^3\n"
                "B2 0 h I=time>1n?1m:0\nR2 h 0 1g\nC2 h 0 1e-18\nB4 h 0 I=10u*v(h)^3\n"
                ".options itl4=1 " + options + "\n.tran 0.3n 3n\n.end\n");
            const auto result = run_transient(parsed);
            EXPECT_EQ(result.status, ConvergenceStatus::MAX_ITERATIONS);
        });
    };
    for (const std::string step : {"", "adaptive_step=1"}) {
        const std::string log = run(step);
        EXPECT_NE(log.find("V(a) changed most in the last iteration; no capacitance holds V(a) (.OPTIONS CSHUNT"),
                  std::string::npos) << step << log;
    }
    const std::string shunted = run("cshunt=1e-19");
    EXPECT_NE(shunted.find("changed most in the last iteration"), std::string::npos) << shunted;
    EXPECT_EQ(shunted.find("no capacitance holds"), std::string::npos) << shunted;
}

// The last output of a chain of inverters without a load has no capacitance
// while both of its transistors are saturated. With 1e-18 F it settles at the
// supply after both edges of the input, for steps with which the chain alone
// stopped here and in ngspice-47 (run 2026-12-23).
TEST(Cshunt, InverterChainWithoutALoad) {
    for (const std::string step : {"5p", "1p"}) {
        SCOPED_TRACE(step);
        std::string netlist = "t\nVdd vdd 0 1.2\nVin s0 0 pulse(0 1.2 .1n 50p 50p .3n 3n)\n";
        for (int i = 0; i < 6; ++i) {
            const std::string in = "s" + std::to_string(i), out = "s" + std::to_string(i + 1), k = std::to_string(i);
            netlist += "Mp" + k + " " + out + " " + in + " vdd vdd p W=2u L=.2u\nMn" + k + " " + out + " " + in + " 0 0 n W=1u L=.2u\n";
        }
        const std::string card = " level=3 uo=400 tox=5n gamma=.4 phi=.8 theta=.1 nsub=1e17 vto=";
        auto parsed = parser::NetlistParser().parse_string(
            netlist + ".model n nmos" + card + ".45\n.model p pmos" + card + "-.45\n.options cshunt=1e-18\n.tran " +
            step + " .8n\n.end\n");
        const auto result = run_transient(parsed);
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
        const auto last = parsed.circuit->get_node_id("s6") - 1;
        const auto at = [&](Real time) {
            for (const auto& point : result.timepoints) if (point.time >= time) return point.node_voltages[last];
            return result.timepoints.back().node_voltages[last];
        };
        EXPECT_NEAR(at(0.05e-9), 0.0, 1e-3);
        EXPECT_NEAR(at(0.4e-9), 1.2, 1e-3);
        EXPECT_NEAR(at(0.79e-9), 0.0, 1e-3);
    }
}

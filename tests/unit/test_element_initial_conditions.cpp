// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// IC= on a capacitor or inductor line is the element's voltage or current
// at the start of a transient under UIC, and is not used without UIC
// (SPICE; Capacitor/Inductor::apply_initial_condition, called by
// TransientSolver::initialize_uic_mode). A capacitor of 1 uF charged to
// 2 V and discharged through 1 kohm gives 2 exp(-t/1 ms); an inductor of
// 1 mH carrying 0.5 A into 10 ohm gives 0.5 exp(-t/0.1 ms) and a node
// voltage of -5 exp(-t/0.1 ms). ngspice-47 gives 1.80968 V at 0.1 ms and
// 0.183939 A at 0.1 ms for these two (run on 2026-11-21).

#include <gtest/gtest.h>

#include <cmath>
#include <memory>
#include <sstream>
#include <string>

#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

using namespace kirimaspice;

namespace {

// The largest |v(node) - expected(t)| over the points after t = 0
double worst_error(const std::string& netlist, const std::string& node, double t_stop, double h,
                   double (*expected)(double)) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(netlist);
    parsed.circuit->expand_all_subcircuits();
    solvers::TransientSolver solver(*parsed.circuit, parsed.config);
    const auto result = solver.solve(0.0, t_stop, h);
    EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS);
    const NodeId id = parsed.circuit->get_node_id(node);
    double worst = 0.0;
    for (const auto& tp : result.timepoints) {
        if (tp.time > 0.0) {
            worst = std::max(worst, std::abs(tp.node_voltages[id - 1] - expected(tp.time)));
        }
    }
    return worst;
}

/// The points of a transient, by the names of nodes and voltage sources
class Waveforms {
public:
    Waveforms(const std::string& netlist, double stop, double step) {
        parsed_ = parser_.parse_string("t\n" + netlist + "\n.end\n");
        solvers::TransientSolver solver(*parsed_.circuit, parsed_.config);
        result_ = solver.solve(0.0, stop, step);
        EXPECT_EQ(result_.status, ConvergenceStatus::SUCCESS) << netlist;
    }
    std::size_t points() const { return result_.timepoints.size(); }
    double v(const std::string& node, std::size_t point = 0) const {
        return result_.timepoints.at(point).node_voltages.at(parsed_.circuit->get_node_id(node) - 1);
    }
    double i(const std::string& source, std::size_t point = 0) const {
        const auto sources = parsed_.circuit->get_voltage_sources();
        for (std::size_t k = 0; k < sources.size(); ++k) {
            if (sources[k]->name() == source) return result_.timepoints.at(point).branch_currents.at(k);
        }
        ADD_FAILURE() << "no source " << source;
        return 0.0;
    }

private:
    parser::NetlistParser parser_;
    parser::NetlistParseResult parsed_;
    solvers::TransientResult result_;
};

double rc_discharge(double t) { return 2.0 * std::exp(-t / 1e-3); }
double rl_decay(double t) { return -5.0 * std::exp(-t / 1e-4); }
double zero(double) { return 0.0; }

}  // namespace

// The trapezoidal rule starts with one backward-Euler step, whose local
// error, (h/tau)^2 / 2 of the voltage, the later steps carry; (h/tau)^2 V0
// bounds it with the trapezoidal steps' own error
TEST(ElementInitialConditions, CapacitorUnderUic) {
    const double bound = (10e-6 / 1e-3) * (10e-6 / 1e-3) * 2.0;
    EXPECT_LE(worst_error("t\nR1 out 0 1k\nC1 out 0 1u IC=2\n.tran 10u 1m UIC\n.end\n", "out", 1e-3,
                          10e-6, rc_discharge),
              bound);
}

TEST(ElementInitialConditions, InductorUnderUic) {
    const double bound = (1e-6 / 1e-4) * (1e-6 / 1e-4) * 5.0;
    EXPECT_LE(worst_error("t\nR1 a 0 10\nL1 a 0 1m IC=0.5\n.tran 1u 0.5m UIC\n.end\n", "a", 0.5e-3,
                          1e-6, rl_decay),
              bound);
}

// .IC sets node voltages, not inductor currents: under UIC an inductor
// without IC= starts with no current. With L1 and R1 both across node a and
// no source, the current of L1 stays 0 and so does v(a) after t = 0, the
// .IC value of 1 V at t = 0 notwithstanding; ngspice-47 gives 0 V at every
// point of this netlist (run 2026-11-21).
TEST(ElementInitialConditions, NodeIcGivesAnInductorNoCurrent) {
    EXPECT_LE(worst_error("t\nL1 a 0 1n\nR1 a 0 1\n.IC V(a)=1\n.tran 0.1n 3n UIC\n.end\n", "a",
                          3e-9, 0.1e-9, zero),
              1e-12);
}

TEST(ElementInitialConditions, NotUsedWithoutUic) {
    // The operating point of a lone RC is 0 V, and stays so
    EXPECT_LE(worst_error("t\nR1 out 0 1k\nC1 out 0 1u IC=2\n.tran 10u 1m\n.end\n", "out", 1e-3,
                          10e-6, zero),
              1e-12);
}

// The point at time 0 is the circuit with its capacitors at their initial
// voltages and its inductors at their initial currents: sources, resistors
// and the branch currents follow from them.
TEST(ElementInitialConditions, FirstPointIsTheCircuitThatHoldsThem) {
    const Waveforms capacitor("V1 a 0 2\nR1 a d 100k\nC1 d 0 10f IC=0.5\n.tran 20p 60p UIC", 60e-12, 20e-12);
    EXPECT_NEAR(capacitor.v("a"), 2.0, 1e-12);
    EXPECT_NEAR(capacitor.v("d"), 0.5, 1e-10);
    EXPECT_NEAR(capacitor.i("V1"), -1.5 / 1e5, 1e-12);

    const Waveforms floating("V1 a 0 1\nC1 a d 10f IC=0.3\nR1 d 0 100k\n.tran 20p 60p UIC", 60e-12, 20e-12);
    EXPECT_NEAR(floating.v("d"), 0.7, 1e-10);
    EXPECT_NEAR(floating.i("V1"), -0.7 / 1e5, 1e-12);

    const Waveforms inductor("V1 a 0 1\nR1 a d 1k\nL1 d 0 1u IC=2m\n.tran 20p 60p UIC", 60e-12, 20e-12);
    EXPECT_NEAR(inductor.v("d"), -1.0, 1e-9);
    EXPECT_NEAR(inductor.i("V1"), -2e-3, 1e-12);

    const Waveforms node("V1 a 0 2\nR1 a d 1k\nR2 d 0 1k\nC1 d 0 1p\n.ic V(d)=0.4\n.tran 0.1n 1n UIC", 1e-9, 0.1e-9);
    EXPECT_NEAR(node.v("d"), 0.4, 1e-9);
    EXPECT_NEAR(node.i("V1"), -1.6e-3, 1e-11);
}

// Initial conditions that contradict a source or each other: the charge or
// the flux of the loop or the cut jumps at time 0 and is conserved, and the
// transient starts after the jump. The trapezoidal rule would carry the
// current of a jump inside its first step through all later ones, with
// alternating sign.
TEST(ElementInitialConditions, ContradictionsAreSettledAtTimeZero) {
    for (const std::string method : {"trap", "gear2", "gear3", "ndf2", "tr_bdf2", "be"}) {
        SCOPED_TRACE(method);
        const std::string options = "\n.options METHOD=" + method;
        const Waveforms source("V1 a 0 1.8\nC1 a 0 1p\nR1 a 0 1k\n.tran 1p 10p UIC" + options, 10e-12, 1e-12);
        ASSERT_EQ(source.points(), 11u);
        for (std::size_t k = 0; k < source.points(); ++k) {
            EXPECT_NEAR(source.i("V1", k), -1.8e-3, 1e-9) << k;
        }

        // 1 pF at 1 V and 3 pF at 0 V, connected: 0.25 V
        const Waveforms pair("C1 a 0 1p IC=1\nC2 a 0 3p\nR1 a 0 1k\n.tran 10p 100p UIC" + options, 100e-12, 10e-12);
        EXPECT_NEAR(pair.v("a"), 0.25, 1e-9);
        EXPECT_NEAR(pair.v("a", pair.points() - 1), 0.25 * std::exp(-100.0 / 4000.0), 1e-5);

        // 1 uH with 20 mA and 3 uH with none, in series: 5 mA, and the
        // voltage across them divided as 1 to 3. Backward Euler, the least
        // accurate of the methods, is off by h t / (2 tau^2) of the change,
        // tau = 0.4 us: 3e-6 A at 10 ns
        const Waveforms coils("V1 a 0 1\nR1 a b 10\nL1 b c 1u IC=20m\nL2 c 0 3u\n"
                              ".tran 1n 10n UIC" + options, 10e-9, 1e-9);
        for (std::size_t k = 0; k < coils.points(); ++k) {
            const double t = static_cast<double>(k) * 1e-9;
            const double current = 0.1 - 0.095 * std::exp(-t * 10.0 / 4e-6);
            EXPECT_NEAR(coils.i("V1", k), -current, 3e-6) << k;
            EXPECT_NEAR(coils.v("c", k), 0.75 * (1.0 - 10.0 * current), 2.3e-5) << k;
        }
    }
}

// A MOSFET inverter whose supply and input charge its capacitances at time
// 0. ngspice-47, run 2026-12-23 with a step of 1 fs, just after its first
// point (2e-18 s), which has the current of the jump: v(o) = 0.56810845 V,
// i(Vdd) = -1.1123e-05 A, i(Vi) = -2.9069e-05 A.
TEST(ElementInitialConditions, FirstPointOfAMosfetInverter) {
    const Waveforms inverter(
        "Vdd vdd 0 1.2\nVi i 0 0.7\nMn o i 0 0 n W=1u L=0.1u\nMp o i vdd vdd p W=2u L=0.1u\n"
        "Cl o 0 5f IC=0.3\n.model n nmos level=14 toxe=2n vth0=0.4 u0=.05 vsat=8e4\n"
        ".model p pmos level=14 toxe=2n vth0=-0.4 u0=.015 vsat=8e4\n.tran 1p 10p UIC", 10e-12, 1e-12);
    EXPECT_NEAR(inverter.v("o"), 0.56810845, 1e-6);
    EXPECT_NEAR(inverter.i("Vdd"), -1.1123e-5, 1e-8);
    EXPECT_NEAR(inverter.i("Vi"), -2.9069e-5, 1e-8);
    for (std::size_t k = 1; k < inverter.points(); ++k) {
        EXPECT_NEAR(inverter.i("Vdd", k), inverter.i("Vdd", k - 1), 1e-7) << k;
    }
}

TEST(ElementInitialConditions, InsideASubcircuit) {
    const double bound = (10e-6 / 1e-3) * (10e-6 / 1e-3) * 2.0;
    EXPECT_LE(worst_error("t\n.subckt cell n\nC1 n 0 1u IC=2\n.ends\nR1 out 0 1k\nX1 out cell\n"
                          ".tran 10u 1m UIC\n.end\n",
                          "out", 1e-3, 10e-6, rc_discharge),
              bound);
}

TEST(ElementInitialConditions, OtherTokensAreNamedInAWarning) {
    std::ostringstream captured;
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(captured);
    sink->set_pattern("%v");
    auto logger = std::make_shared<spdlog::logger>("ic", sink);
    logger->set_level(spdlog::level::warn);
    const auto previous = spdlog::default_logger();
    spdlog::set_default_logger(logger);
    parser::NetlistParser parser;
    parser.parse_string("t\nR1 out 0 1k\nC1 out 0 1u TC1=0.01\n.end\n");
    spdlog::set_default_logger(previous);
    EXPECT_NE(captured.str().find("C1: 'TC1=0.01' is not used"), std::string::npos) << captured.str();
}

// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The current into any terminal of any element as an output: i(R1), i(M1,s),
// i(M1:s), is(M1), ix(X1:pin) and ngspice's @m1[is], read through a 0 V source
// in series with the terminal, as ngspice's .probe does (its manual, section
// 11.6.5). The expected values are those of Kirchhoff's and Ohm's laws; those
// named so are of ngspice-47 with .probe alli (run 2026-12-25).

#include <gtest/gtest.h>

#include <cmath>
#include <complex>
#include <numbers>
#include <string>
#include <vector>

#include "kirimaspice/output/saved_signals.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/output_signal.hpp"
#include "kirimaspice/solvers/sensitivity_analyzer.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

using namespace kirimaspice;

namespace {

/// A netlist with a .PRINT DC line, whose signals are the outputs, and its operating point
class Outputs {
public:
    explicit Outputs(const std::string& body, const std::string& signals = "") {
        parser::NetlistParser parser;
        parsed = parser.parse_string("t\n" + body + (signals.empty() ? "" : "\n.print dc " + signals) +
                                     "\n.options reltol=1e-8 abstol=1e-15 vntol=1e-10\n.end\n");
        parsed.config.temperature = 300.15;
        parsed.circuit->expand_all_subcircuits();
        solvers::DCSolver solver(*parsed.circuit, parsed.config);
        SolverStats stats;
        EXPECT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
    }
    const std::vector<std::string>& names() const { return parsed.config.output.print_dc_signals; }
    double value(const std::string& signal) const {
        const auto output = solvers::output_signal(*parsed.circuit, signal);
        EXPECT_TRUE(output) << signal;
        return output ? output->value_in(x, parsed.circuit->num_nodes() - 1) : NAN;
    }
    std::vector<double> values() const {
        std::vector<double> found;
        for (const auto& name : names()) found.push_back(value(name));
        return found;
    }

    parser::NetlistParseResult parsed;
    DenseVector x;
};

const std::string kTransistors =
    "V1 vdd 0 10\nV2 in 0 2\nR1 vdd c 1k\nQ1 c b e QN\nR2 in b 10k\nRE e 0 100\n"
    "M1 vdd in s 0 NM L=1u W=100u\nRS s 0 100\nD1 0 k DZ\nR3 k vdd 5k\nJ1 vdd in js JN\nRJ js 0 1k\n"
    ".model QN NPN(BF=100)\n.model NM NMOS(VTO=1 KP=50u)\n.model DZ D(BV=5)\n.model JN NJF";

}  // namespace

// The current goes into the terminal; the one of an element is that of its first
TEST(TerminalCurrents, TwoTerminalElements) {
    const Outputs o("V1 a 0 10\nR1 a b 1k\nR2 b 0 4k\nD1 a c DM\nI1 c 0 2m\nL1 b l 1m\nR3 l 0 4k\nG1 0 g b 0 1m\nR4 g 0 1k\n"
                    "S1 a s a 0 SM\nR5 s 0 999\n.model SM SW(VT=1 RON=1)\n.model DM D",
                    "i(R1) I(r2) i(R1,1) i(R1,2) i(R1:2) i(D1) i(I1) i(L1) i(G1) i(S1) i(V1) i(V1,2) @r1[i] @d1[id] @v1[i]");
    const double middle = 10.0 * 2.0 / 3.0, r1 = (10.0 - middle) / 1e3;
    const std::vector<double> expected = {r1, middle / 4e3, r1, -r1, -r1, 2e-3, 2e-3, middle / 4e3, middle * 1e-3,
                                          10e-3, -(r1 + 2e-3 + 10e-3), r1 + 2e-3 + 10e-3, r1, 2e-3, -(r1 + 2e-3 + 10e-3)};
    const auto found = o.values();
    ASSERT_EQ(found.size(), expected.size());
    for (std::size_t k = 0; k < found.size(); ++k) {
        EXPECT_NEAR(found[k], expected[k], 1e-9) << o.names()[k];
    }
    // As the line has it, or by the terminal
    EXPECT_EQ(o.names()[0], "i(R1)");
    EXPECT_EQ(o.names()[1], "I(r2)");
    EXPECT_EQ(o.names()[3], "i(R1:2)");
    EXPECT_EQ(o.names()[13], "i(d1)");
}

TEST(TerminalCurrents, TransistorsOfNgspice) {
    const Outputs o(kTransistors, "ic(Q1) ib(Q1) ie(Q1) id(M1) ig(M1) is(M1) ib(M1) id(J1) ig(J1) is(J1) i(D1) i(R1)");
    const std::vector<double> ngspice = {0.005870597045, 5.870596849e-05, -0.00592930301, 0.001715728763, 0.0, -0.001715728752,
                                         -1.0191573e-11, 0.00069919825, 0.000656566051, -0.001355764302, -0.0009999535, 0.005870597045};
    const auto found = o.values();
    ASSERT_EQ(found.size(), ngspice.size());
    for (std::size_t k = 0; k < found.size(); ++k) {
        EXPECT_NEAR(found[k], ngspice[k], 5e-5 * std::abs(ngspice[k]) + 5e-12) << o.names()[k];
    }
    // The other ways to write them, and their sum
    for (const std::string same : {"ic(Q1)", "i(Q1)", "i(q1,c)", "i(Q1,1)", "i(Q1:c)", "@q1[ic]"}) {
        EXPECT_EQ(Outputs(kTransistors, same).names().at(0).substr(1), "(Q1:c)") << same;
    }
    // GMIN lies between the collector and the substrate, which is ground here
    EXPECT_NEAR(found[0] + found[1] + found[2], 1e-12 * o.value("v(c)"), 1e-15);
    EXPECT_NEAR(found[3] + found[4] + found[5] + found[6], 0.0, 1e-15);
}

// The sources in series change no voltage
TEST(TerminalCurrents, TheCircuitStaysTheSame) {
    const Outputs plain(kTransistors), probed(kTransistors + "\n.probe alli");
    EXPECT_GT(probed.parsed.circuit->num_nodes(), plain.parsed.circuit->num_nodes() + 10);
    for (const std::string node : {"c", "b", "e", "s", "k", "js"}) {
        EXPECT_NEAR(probed.value("v(" + node + ")"), plain.value("v(" + node + ")"), 1e-8) << node;
    }
    EXPECT_NEAR(probed.value("i(V1)"), plain.value("i(V1)"), 1e-10);
}

TEST(TerminalCurrents, InsideSubcircuits) {
    const std::string circuit = "V1 a 0 12\nX1 a 0 outer\nX2 a 0 outer M=3\n"
                                ".subckt outer p n\nX5 p n inner\nR5 p n 4k\n.ends\n"
                                ".subckt inner in out\nR1 in m 1k\nR2 m out 2k\nM1 m m out out NM W=1u L=1u\n.ends\n"
                                ".model NM NMOS(VTO=20)";
    const Outputs o(circuit, "i(X1.R5) i(x1.x5.r1) i(r.x1.x5.r1) ix(X1:n) i(X1,p) i(X1.X5:out) i(X2.R5) i(X2) id(x1.x5.m1) @m.x1.x5.m1[is]");
    const std::vector<double> expected = {3e-3, 4e-3, 4e-3, -7e-3, 7e-3, -4e-3, 9e-3, 21e-3, 0.0, 0.0};
    const auto found = o.values();
    ASSERT_EQ(found.size(), expected.size());
    for (std::size_t k = 0; k < found.size(); ++k) EXPECT_NEAR(found[k], expected[k], 1e-10) << o.names()[k];
    EXPECT_EQ(o.names()[2], "i(X1.X5.R1)");
    EXPECT_EQ(o.names()[3], "i(X1:n)");
    EXPECT_EQ(o.names()[7], "i(X2:p)");
}

// Beside the probe of a B expression, and with cards behind the elements: a
// VDMOS with its source written twice, and with THERMAL
TEST(TerminalCurrents, WithOtherReadersOfTheLine) {
    const Outputs b("V1 a 0 10\nR1 a b 1k\nR2 b 0 1k\nB1 o 0 V=I(R1)*1k\nR3 o 0 1k", "i(R1) i(R1,2) i(v_R1)");
    for (const double current : {b.value("i(R1)"), -b.value("i(R1:2)"), b.value("i(v_R1)")}) {
        EXPECT_NEAR(current, 5e-3, 1e-12);
    }
    EXPECT_NEAR(b.value("v(o)"), 5.0, 1e-9);
    const std::string card = "\n.model QM VDMOS(VTO=3 KP=0.1 KSUBTHRES=0 CJO=0 RTHJC=1 RTHCA=1 MU=0)";
    for (const std::string line : {"M1 d g s QM", "M1 d g s s QM", "M1 d g s tj tc QM THERMAL"}) {
        const Outputs o("VD d 0 10\nVG g 0 5\nRS s 0 1m\n" + line + card, "id(M1) is(M1) ig(M1)");
        EXPECT_NEAR(o.value("i(M1:d)"), 0.2, 1e-4) << line;
        EXPECT_NEAR(o.value("i(M1:s)"), -o.value("i(M1:d)"), 1e-12) << line;
        EXPECT_NEAR(o.value("i(M1:g)"), 0.0, 1e-12) << line;
    }
}

TEST(TerminalCurrents, CapacitorInTheTransientAndInAc) {
    const std::string circuit = "V1 a 0 PWL(0 0 1m 5) AC 1\nR1 a b 1k\nC1 b 0 1u\n";
    Outputs o(circuit + ".tran 1u 1m", "i(C1) i(C1,2)");
    solvers::TransientSolver transient(*o.parsed.circuit, o.parsed.config);
    const auto result = transient.solve(0.0, 1e-3, 1e-6);
    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
    const auto into = solvers::output_signal(*o.parsed.circuit, "i(C1)"), out = solvers::output_signal(*o.parsed.circuit, "i(C1:2)");
    ASSERT_TRUE(into && out);
    for (const auto& point : result.timepoints) {
        // C dV/dt of a ramp through R and C
        EXPECT_NEAR(into->value_of(point.node_voltages, point.branch_currents), 5e-3 * (1.0 - std::exp(-point.time / 1e-3)), 2e-8);
        EXPECT_NEAR(out->value_of(point.node_voltages, point.branch_currents),
                    -into->value_of(point.node_voltages, point.branch_currents), 1e-15);
    }
    solvers::ACSolver ac(*o.parsed.circuit, o.parsed.config);
    const auto points = ac.solve_sweep({.start_freq = 1e3, .stop_freq = 1e3, .num_points = 1});
    const std::complex<double> jwc(0.0, 2.0 * std::numbers::pi * 1e3 * 1e-6);
    const auto found = into->value_in(points.frequency_points.at(0).solution, o.parsed.circuit->num_nodes() - 1);
    EXPECT_LT(std::abs(found - jwc / (1.0 + 1e3 * jwc)), 1e-12);
}

// The start under UIC takes the voltages of .IC, also behind the probes, and
// of a probe in an instance whose own terminal has one
TEST(TerminalCurrents, StartUnderUicWithInitialConditions) {
    for (const std::string elements : {"R1 out 0 1k\nC1 out 0 1u\n.print tran i(C1) i(R1)",
                                       "X1 out 0 rc\n.subckt rc p n\nR1 p n 1k\nC1 p n 1u\n.ends\n.print tran i(X1.C1) i(X1)"}) {
        Outputs o(elements + "\n.ic v(out)=1\n.tran 1u 1m uic\nV2 z 0 0");
        solvers::TransientSolver transient(*o.parsed.circuit, o.parsed.config);
        const auto result = transient.solve(0.0, 1e-3, 1e-6);
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
        const auto out = solvers::output_signal(*o.parsed.circuit, "v(out)");
        const auto current = solvers::output_signal(*o.parsed.circuit, o.parsed.config.output.print_tran_signals.at(0));
        ASSERT_TRUE(out && current);
        for (const auto& point : result.timepoints) {
            const double decay = std::exp(-point.time / 1e-3);
            EXPECT_NEAR(out->value_of(point.node_voltages, point.branch_currents), decay, 1e-3) << point.time;
            EXPECT_NEAR(current->value_of(point.node_voltages, point.branch_currents), -1e-3 * decay, 2e-6) << point.time;
        }
    }
}

// The same behind the probe of a B expression
TEST(TerminalCurrents, StartUnderUicWithACurrentInAnExpression) {
    for (const std::string elements : {"R1 out 0 1k\nC1 out 0 1u\nB1 b 0 V=I(C1)*1k\nR2 b 0 1k",
                                       "X1 out 0 b rc\n.subckt rc p n q\nR1 p n 1k\nC1 p n 1u\nB1 q n V=I(C1)*1k\nR2 q n 1k\n.ends"}) {
        Outputs o(elements + "\n.ic v(out)=1\n.tran 1u 1m uic");
        solvers::TransientSolver transient(*o.parsed.circuit, o.parsed.config);
        const auto result = transient.solve(0.0, 1e-3, 1e-6);
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
        const auto out = solvers::output_signal(*o.parsed.circuit, "v(out)"), read = solvers::output_signal(*o.parsed.circuit, "v(b)");
        ASSERT_TRUE(out && read);
        for (const auto& point : result.timepoints) {
            const double decay = std::exp(-point.time / 1e-3);
            EXPECT_NEAR(out->value_of(point.node_voltages, point.branch_currents), decay, 1e-3) << point.time;
            EXPECT_NEAR(read->value_of(point.node_voltages, point.branch_currents), -decay, 2e-3) << point.time;
        }
    }
}

// The part of an AC signal stays, and each directive with outputs is read
TEST(TerminalCurrents, Directives) {
    const Outputs o("V1 in 0 1\nR1 in c 1k\nQ1 c in 0 QN\n.model QN NPN\n.ac dec 1 1 10\n.print ac idb(R1) IM(q1,b) ip(Q1)\n"
                    ".print tran Ic(Q1)\n.save v(c) ie(Q1)\n.four 1k i(R1)\n"
                    ".meas tran y find ib(q1) at=1u\n.tran 1u 2u\n.tf ie(Q1) V1\n.sens i(R1)");
    const auto& output = o.parsed.config.output;
    EXPECT_EQ(output.print_ac_signals, (std::vector<std::string>{"idb(R1)", "IM(Q1:b)", "ip(Q1:c)"}));
    EXPECT_EQ(output.print_tran_signals, std::vector<std::string>{"I(Q1:c)"});
    EXPECT_EQ(output.saved_signals, (std::vector<std::string>{"v(c)", "i(Q1:e)"}));
    EXPECT_EQ(o.parsed.config.tf.output_signal, "i(Q1:e)");
    EXPECT_EQ(o.parsed.circuit->branch_names(), (std::vector<std::string>{"V1", "R1", "Q1:c", "Q1:b", "Q1:e"}));
    // What names no terminal stays as it is and is no signal
    const Outputs none("V1 a 0 1\nR1 a 0 1k\nX1 a 0 s\n.subckt s p n\nR2 p n 1k\n.ends",
                       "i(R9) ic(R1) i(R1,3) i(X1:q) i(X1.R3) id(V1) i(K1) @r1[p] v(a)");
    EXPECT_EQ(none.names(), (std::vector<std::string>{"i(R9)", "ic(R1)", "i(R1,3)", "i(X1:q)", "i(X1.R3)", "id(V1)", "i(K1)",
                                                      "@r1[p]", "v(a)"}));
    EXPECT_EQ(none.parsed.circuit->branch_names(), std::vector<std::string>{"V1"});
}

// The sources of the probes are no part of the netlist, so .SENS leaves them out
TEST(TerminalCurrents, SensitivityHasNoRowOfAProbe) {
    const Outputs o("V1 a 0 2\nR1 a b 1k\nR2 b 0 3k\n.sens i(R2)");
    solvers::SensitivityAnalyzer analyzer(*o.parsed.circuit, o.parsed.config);
    const auto result = analyzer.analyze();
    ASSERT_TRUE(result.success) << result.error_message;
    ASSERT_EQ(result.sensitivities.size(), 3u);
    // i = V/(R1 + R2)
    EXPECT_NEAR(result.sensitivities[0].sensitivity, 1.0 / 4e3, 1e-10);
    EXPECT_NEAR(result.sensitivities[1].sensitivity, -2.0 / 16e6, 1e-12);
    EXPECT_NEAR(result.sensitivities[2].sensitivity, -2.0 / 16e6, 1e-12);
}

TEST(TerminalCurrents, Probe) {
    const auto saved = [](const std::string& lines) {
        return Outputs("V1 a 0 1\nR1 a b 1k\nQ1 b a 0 QN\nQ2 b a 0 0 QN 2\n.model QN NPN\n" + lines).parsed.config.output.saved_signals;
    };
    // Without .SAVE the files keep every signal
    EXPECT_TRUE(saved(".probe i(R1) i(Q1)").empty());
    EXPECT_EQ(saved(".save v(b)\n.probe i(R1) i(Q1) v(a)"),
              (std::vector<std::string>{"v(b)", "i(R1)", "i(Q1:c)", "i(Q1:b)", "i(Q1:e)", "v(a)"}));
    EXPECT_EQ(saved(".save v(b)\n.probe i(Q2) i(Q1,2)"),
              (std::vector<std::string>{"v(b)", "i(Q2:c)", "i(Q2:b)", "i(Q2:e)", "i(Q2:s)", "i(Q1:b)"}));
    EXPECT_EQ(saved(".save v(b)\n.probe i(R7) p(Q1)"), std::vector<std::string>{"v(b)"});
    const Outputs all("V1 a 0 1\nR1 a b 1k\nR2 b 0 1k\nK1 L1 L2 0.5\nL1 a l 1m\nL2 l 0 1m\n.save v(b)\n.probe ALLI");
    EXPECT_EQ(all.parsed.config.output.saved_signals,
              (std::vector<std::string>{"v(b)", "i(L1)", "i(L2)", "i(R1)", "i(R2)", "i(V1)"}));
}

// .OPTIONS SAVECURRENTS: the current into every terminal of every element, in
// instances of instances too, but not into the pins of the X lines. The values
// are those of ngspice-47's vectors @r.x1.r1[i] and so on (run 2026-12-26), but
// for the sign of the substrate current: its @q1[is] is positive out of the
// terminal, as the current of a source there shows.
TEST(TerminalCurrents, SaveCurrentsOfNgspice) {
    const Outputs o("V1 vdd 0 10\nV2 in 0 2\nX1 vdd in stage\nR9 in 0 1k\n"
                    ".subckt stage p i\nR1 p c 1k\nQ1 c b e 0 QN\nR2 i b 10k\nRE e 0 100\nX2 p i follower\n.ends\n"
                    ".subckt follower p i\nM1 p i s 0 NM L=1u W=100u\nRS s 0 100\nD1 0 k DZ\nR3 k p 5k\nJ1 p i js JN\n"
                    "RJ js 0 1k\nB1 q 0 I=1m*V(i)\nRQ q 0 1k\n.ends\n"
                    ".model QN NPN(BF=100)\n.model NM NMOS(VTO=1 KP=50u)\n.model DZ D(BV=5)\n.model JN NJF\n"
                    ".options savecurrents");
    const std::vector<std::pair<std::string, double>> ngspice = {
        {"i(V1)", -0.009285524059},         {"i(V2)", -0.002715272019},        {"i(R9)", 0.002},
        {"i(X1.R1)", 0.005870597045},       {"i(X1.Q1:c)", 0.005870597041},    {"i(X1.Q1:b)", 5.870596849e-05},
        {"i(X1.Q1:e)", -0.005929303014},    {"i(X1.Q1:s)", -4.129402955e-12},  {"i(X1.R2)", 5.870596849e-05},
        {"i(X1.RE)", 0.00592930301},        {"i(X1.X2.M1:d)", 0.001715728763}, {"i(X1.X2.M1:g)", 0.0},
        {"i(X1.X2.M1:s)", -0.001715728752}, {"i(X1.X2.M1:b)", -1.019157288e-11}, {"i(X1.X2.RS)", 0.001715728752},
        {"i(X1.X2.D1)", -0.001},            {"i(X1.X2.R3)", -0.001},           {"i(X1.X2.J1:d)", 0.0006991982508},
        {"i(X1.X2.J1:g)", 0.000656566051},  {"i(X1.X2.J1:s)", -0.001355764302}, {"i(X1.X2.RJ)", 0.001355764302},
        {"i(X1.X2.B1)", 0.002},             {"i(X1.X2.RQ)", -0.002}};
    for (const auto& [signal, value] : ngspice) {
        EXPECT_NEAR(o.value(signal), value, 5e-5 * std::abs(value) + 5e-12) << signal;
    }
    EXPECT_EQ(o.parsed.circuit->branch_names().size(), ngspice.size());  // no others, of X1 or X1.X2
}

// They are all in the output files, beside the signals of .SAVE
TEST(TerminalCurrents, SaveCurrentsAddsToSave) {
    const auto saved = [](const std::string& lines) {
        const Outputs o("V1 a 0 1\nR1 a b 1k\nX1 b 0 s\n.subckt s p n\nR2 p c 1k\nR3 c n 1k\n.ends\n" + lines);
        const output::SavedSignals signals(o.parsed.config.output, o.parsed.circuit->get_node_names(),
                                           o.parsed.circuit->branch_names(), o.parsed.circuit->probe_nodes());
        auto names = signals.node_names();
        names.erase(names.begin());  // ground
        const auto branches = signals.branch_names();
        names.insert(names.end(), branches.begin(), branches.end());
        return names;
    };
    using Names = std::vector<std::string>;
    const Names currents = {"V1", "R1", "X1.R2", "X1.R3"};
    const auto with = [&](Names nodes) {
        nodes.insert(nodes.end(), currents.begin(), currents.end());
        return nodes;
    };
    EXPECT_EQ(saved(".options savecurrents"), with({"a", "b", "x1.c"}));
    EXPECT_EQ(saved(".save v(b)\n.options SaveCurrents"), with({"b"}));
    EXPECT_EQ(saved(".option savecurrents=1 reltol=1e-4\n.save v(b)"), with({"b"}));
    EXPECT_EQ(saved(".options savecurrents_bsim4\n.save v(b)"), with({"b"}));
    // Off, and off again: the last word counts
    EXPECT_EQ(saved(".save v(b)\n.options savecurrents=0"), Names{"b"});
    EXPECT_EQ(saved(".save v(b)\n.options savecurrents\n.options savecurrents=0"), Names{"b"});
    // With .PROBE, which adds the pins of the instance
    EXPECT_EQ(saved(".save v(b)\n.options savecurrents\n.probe i(X1)").size(), 1 + currents.size() + 2);
}

// A subcircuit that holds itself is the error it was, and not a search without an end
TEST(TerminalCurrents, SaveCurrentsInASubcircuitThatHoldsItself) {
    parser::NetlistParser parser;
    EXPECT_THROW(
        {
            auto parsed = parser.parse_string(
                "t\nV1 a 0 1\nX1 a 0 s\n.subckt s p n\nR1 p n 1k\nX2 p n s\n.ends\n.options savecurrents\n.end\n");
            parsed.circuit->expand_all_subcircuits();
        },
        std::runtime_error);
}

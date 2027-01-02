// Copyright (c) 2027 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Elements of 0 ohms, 0 F and 0 H, negative ones, negative couplings, and M=0.
// The expected values are those of the circuit's own equations. ngspice-47
// accepts all of these netlists (run 2027-01-02); with a resistance of 0,
// which it writes as a conductance of 1e12 S, its voltages are off by about
// 1 % between resistors of 1 kohm.

#include <gtest/gtest.h>

#include <cmath>
#include <complex>
#include <sstream>
#include <string>
#include <vector>

#include "control_commands.hpp"
#include "kirimaspice/devices/resistor.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/periodic_solver.hpp"
#include "kirimaspice/solvers/transient_session.hpp"

using namespace kirimaspice;

namespace {

/// The voltages of a netlist's operating point
class Solved {
public:
    explicit Solved(const std::string& lines) {
        parsed = parser::NetlistParser().parse_string("t\n" + lines + "\n.end\n");
        parsed.circuit->set_simulation_config(&parsed.config);
        parsed.circuit->expand_all_subcircuits();
        solvers::DCSolver solver(*parsed.circuit, parsed.config);
        SolverStats stats;
        EXPECT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS) << lines;
    }
    Real operator()(const std::string& node) const { return x.at(parsed.circuit->get_node_id(node) - 1); }

    parser::NetlistParseResult parsed;
    DenseVector x;
};

std::string error_of(const std::string& lines) {
    try {
        (void)Solved(lines);
    } catch (const std::exception& e) {
        return e.what();
    }
    return {};
}

/// Every point of the expressions after the analysis that the commands run
std::vector<Real> values_of(const std::vector<std::string>& expressions, const std::string& commands, const std::string& circuit) {
    std::string all = commands + "\n";
    for (const auto& expression : expressions) {
        all += "let q = " + expression + "\nlet k = 0\nwhile k < length(q)\nlet w = q[k]\necho $&w\nlet k = k + 1\nend\n";
    }
    const test::Commands run(all, "t\n" + circuit);
    EXPECT_EQ(run.messages, "") << circuit;
    std::vector<Real> values;
    std::istringstream text(run.text);
    for (Real value; text >> value;) {
        values.push_back(value);
        if (text.peek() == ',') text.get();  // a complex one: 1,2
    }
    EXPECT_TRUE(text.eof()) << run.text;
    return values;
}

void expect_same(const std::vector<Real>& values, const std::vector<Real>& expected, const std::string& what) {
    ASSERT_EQ(values.size(), expected.size()) << what;
    ASSERT_FALSE(expected.empty()) << what;
    for (std::size_t k = 0; k < values.size(); ++k) {
        EXPECT_NEAR(values[k], expected[k], 1e-5 * std::abs(expected[k]) + 1e-15) << what << ", value " << k;
    }
}

const std::string kModels = ".model dm d(is=1e-14 cjo=1p tt=1n)\n";
/// A divider from a over `link`, which connects b and c, to a diode and storage
std::string network(const std::string& link, const std::string& b = "b") {
    return kModels + "V1 a 0 DC 1 AC 1 DISTOF1 0.1 SIN(1 0.5 1meg)\nR1 a " + b + " 1k\n" + link +
           "R2 c 0 1k\nC2 c 0 100p\nL2 c e 1u\nR3 e 0 2k\nD1 c 0 dm\n";
}

}  // namespace

// A conductance of 1e12 S has no digit left for one of 1e-4 S at its node
TEST(ZeroAndNegativeValues, SmallResistanceTakesNoDigitsOfItsNeighbours) {
    for (const char* r : {"0", "1e-15", "-1e-15", "1e-13", "1e-12", "1e-9", "-1e-9", "1e-6", "0.5m", "1m"}) {
        for (const Real neighbour : {1.0, 1e3, 1e5, 1e9}) {
            const auto value = std::to_string(neighbour);
            const Solved circuit("V1 a 0 1\nR1 a b " + value + "\nR0 b c " + r + "\nR2 c 0 " + value);
            const Real own = std::stod(r) * (std::string(r).back() == 'm' ? 1e-3 : 1.0);
            // From 1 mohm on it is a conductance, whose last digit weighs more the larger the neighbour
            EXPECT_NEAR(circuit("c"), neighbour / (2 * neighbour + own), own < 1e-3 ? 1e-10 : 1e-10 + 1e-13 * neighbour)
                << r << " " << value;
        }
    }
}

TEST(ZeroAndNegativeValues, ZeroResistancesInLoops) {
    // In series, in parallel, with both ends at one node, and to ground
    const Solved circuit("V1 a 0 1\nR1 a b 1k\nRa b x 0\nRb x c 0\nRc b c 0\nRd b c 0\nRe c c 0\nRf 0 0 0\nR2 c 0 3k\n"
                         "Rg s 0 0\nR3 a s 1k\n"
                         "B1 i1 0 V=I(Ra)+I(Rc)+I(Rd)\nB2 i2 0 V=I(Ra)-I(Rb)\nB3 i3 0 V=I(Rg)");
    EXPECT_NEAR(circuit("c"), 0.75, 1e-12);
    EXPECT_NEAR(circuit("s"), 0.0, 1e-12);
    // How the current divides is a matter of rounding, its sum is not
    EXPECT_NEAR(circuit("i1"), 0.25e-3, 1e-12);
    EXPECT_NEAR(circuit("i2"), 0.0, 1e-12);
    EXPECT_NEAR(circuit("i3"), 1e-3, 1e-12);
}

// The current of such a resistor is an unknown, but no output has it
TEST(ZeroAndNegativeValues, OutputsHaveNoOtherCurrents) {
    const Solved circuit("V1 a 0 1\nR1 a b 1k\nR0 b 0 0\nE1 e 0 a 0 2\nR2 e 0 1k");
    EXPECT_EQ(circuit.parsed.circuit->branch_names(), (std::vector<std::string>{"V1", "E1"}));
    const auto last = circuit.parsed.circuit->num_unknowns() - 1;
    ASSERT_EQ(circuit.x.size(), last + 1);
    EXPECT_EQ(circuit.parsed.circuit->unknown_name(last - 1), "I(E1)");
    EXPECT_EQ(circuit.parsed.circuit->unknown_name(last), "I(R0)");
    EXPECT_NEAR(circuit.x[last], 1e-3, 1e-12);

    solvers::TransientSession session(parser::NetlistParser().parse_string(
        "t\nV1 a 0 SIN(0 1 1k)\nR1 a b 1k\nR0 b c 0\nC1 c 0 1u\n.tran 10u 1m\n.end\n"));
    EXPECT_EQ(session.point().branch_currents.size(), 1u);
    while (session.point().time < 1e-4) {
        ASSERT_EQ(session.advance(1e-4), ConvergenceStatus::SUCCESS);
        session.commit();
    }
    const auto& point = session.point();
    EXPECT_EQ(point.branch_currents.size(), session.branch_names().size());
    EXPECT_NEAR(point.node_voltages[1], point.node_voltages[2], 1e-12);
    EXPECT_GT(point.node_voltages[2], 1e-3);
}

TEST(ZeroAndNegativeValues, ZeroInSeriesOrParallelChangesNoAnalysis) {
    const std::vector<std::pair<std::string, std::vector<std::string>>> analyses = {
        {"ac dec 1 1k 1g", {"vm(c)", "vp(c)"}},
        {"tf v(c) v1", {"transfer_function", "output_impedance_at_v(c)"}},
        {"noise v(c) v1 dec 1 1k 1g\nsetplot noise1", {"onoise_spectrum"}},
        {"pz a 0 c 0 vol pz", {"pole(1)", "pole(2)", "zero(1)"}},
        {"disto dec 1 1meg 10meg\nsetplot disto1", {"mag(v(c))"}},
        {"tran 10n 1u", {"v(c)"}},
        {"option method=trap\ntran 10n 1u", {"v(c)"}},
        {"option method=gear\ntran 10n 1u", {"v(c)"}},
        {"option adaptive_step=1\ntran 10n 1u", {"v(c)[length(v(c))-1]"}},
        {"dc v1 0 2 0.5", {"v(c)"}}};
    const std::vector<std::string> links = {"R0 b c 0\n", "L0 b c 0\n", "R0 b x 0\nL0 x c 0\n", "R0 b c 0\nR9 b c 0\nL9 b c 0\n",
                                            "R0 b c -1p\nC9 c 0 0\n", "L8 b x 1u\nL9 x c -1u\n", "R0 b c 0\nC8 c 0 1n\nC9 c 0 -1n\n"};
    for (const auto& [analysis, outputs] : analyses) {
        const auto expected = values_of(outputs, analysis, network("", "c"));
        for (const auto& link : links) expect_same(values_of(outputs, analysis, network(link)), expected, analysis + "\n" + link);
    }
}

// The current around a loop of such resistors is the rounding of their voltages
// over the resistance. It must not keep Newton's method from its end, which
// would halve steps and so change the waveform by millivolts. UIC leaves out
// the operating point: there the rounding at h, which only the diode reaches,
// is above these tolerances.
TEST(ZeroAndNegativeValues, CurrentAroundALoopDoesNotHoldTheIterations) {
    const auto circuit = [](const std::string& link, const std::string& end) {
        return ".options reltol=1e-6 vntol=1e-9 abstol=1e-13\n.model dm d(is=1e-14 cjo=1p rs=1)\nV1 a 0 DC 2 SIN(2 1 1meg)\n"
               "R1 a b 50\nR2 b c 90\nL1 c 0 7u\nR3 c d 20k\nR4 d e 4k\nR5 e f 40k\nR6 f b 40\nR7 b g 6k\nD1 h e dm\n"
               "C1 h e 4p\n" + link + "R8 g " + end + " 40k\n";
    };
    const auto expected = values_of({"v(c)", "v(e)", "v(f)"}, "tran 10n 3u 1u uic", circuit("", "f"));
    for (const std::string link : {"R90 f i 1e-10\nR91 f i 0\n", "R90 f i -1e-10\nR91 f i 0\n", "R90 f i 0\nR91 f i 0\n",
                                   "R90 f i 0\nL91 f i 0\nR92 f i 1e-11\n"}) {
        expect_same(values_of({"v(c)", "v(e)", "v(f)"}, "tran 10n 3u 1u uic", circuit(link, "i")), expected, link);
    }
}

TEST(ZeroAndNegativeValues, PeriodicSteadyState) {
    const auto steady = [](const std::string& netlist) {
        auto input = parser::NetlistParser().parse_string("t\n" + netlist + ".end\n");
        const auto result = solvers::PeriodicSolver(*input.circuit, input.config).solve({1e-6, 1e-8});
        EXPECT_EQ(result.status, solvers::PeriodicStatus::success) << result.diagnostic;
        return std::pair(result.timepoints, input.circuit->get_node_id("c") - 1);
    };
    const auto [points, c] = steady(network("R0 b x 0\nL0 x c 0\n"));
    const auto [expected, same] = steady(network("", "c"));
    ASSERT_EQ(points.size(), expected.size());
    for (std::size_t k = 0; k < points.size(); ++k) {
        EXPECT_NEAR(points[k].node_voltages[c], expected[k].node_voltages[same], 1e-6) << k;
    }
}

TEST(ZeroAndNegativeValues, NegativeResistance) {
    EXPECT_NEAR(Solved("V1 a 0 1\nR1 a b 1k\nR2 b 0 -3k")("b"), 1.5, 1e-12);
    EXPECT_NEAR(Solved("I1 0 a 1m\nR1 a 0 -1k TC1=1m M=2\n.options temp=127")("a"), -0.55, 1e-12);
    // Its noise is that of 3 kohm: 4kT (1/1k + 1/3k) through 1.5 kohm. ngspice-47
    // takes its power from that of the other, 4.986 nV/sqrt(Hz)
    const auto noise = values_of({"onoise_spectrum"}, "noise v(b) v1 lin 1 1k 1k\nsetplot noise1",
                                 "V1 a 0 DC 0 AC 1\nR1 a b 1k\nR2 b 0 -3k\n");
    const Real exact = std::sqrt(4.0 * 1.380649e-23 * 300.15 * (1e-3 + 1e-3 / 3.0)) * 1.5e3;
    ASSERT_EQ(noise.size(), 1u);
    EXPECT_NEAR(noise[0] / exact, 1.0, 1e-5);
}

// 1 ohm, 1 mH and 1 mF at 1000 rad/s
TEST(ZeroAndNegativeValues, CapacitorsAndInductorsOfAnyValue) {
    using Complex = std::complex<Real>;
    const Complex j(0.0, 1.0);
    for (const Real l : {1e-3, 0.0, -1e-3}) {
        for (const Real c : {1e-3, 0.0, -1e-3}) {
            std::ostringstream lines;
            lines << "V1 a 0 DC 0 AC 1\nR1 a b 1\nL1 b c " << l << "\nC1 c 0 " << c << "\nR2 c 0 2\n";
            const auto v = values_of({"vr(c)", "vi(c)"}, "ac lin 1 159.15494309 159.15494309", lines.str());
            const Complex exact = 1.0 / (1.0 + (1.0 + j * 1e3 * l) * (0.5 + j * 1e3 * c));
            ASSERT_EQ(v.size(), 2u);
            EXPECT_NEAR(v[0], exact.real(), 1e-5) << lines.str();
            EXPECT_NEAR(v[1], exact.imag(), 1e-5) << lines.str();
        }
    }
}

TEST(ZeroAndNegativeValues, NegativeCoupling) {
    // Ip = 1 A AC through L1: V2 = j w M I, all of it over an open secondary
    const auto secondary = [](const std::string& k) {
        return values_of({"vr(s)", "vi(s)"}, "ac lin 1 159.15494309 159.15494309",
                         "I1 0 p DC 0 AC 1\nL1 p 0 1m\nL2 s 0 4m\nR2 s 0 1g\nK1 L1 L2 " + k + "\n");
    };
    EXPECT_NEAR(secondary("0.5").at(1), 1.0, 1e-5);
    EXPECT_NEAR(secondary("-0.5").at(1), -1.0, 1e-5);
    EXPECT_NEAR(secondary("-1").at(1), -secondary("1").at(1), 1e-5);
    // The sign of K turns that of the secondary, also in a group of three
    const auto wave = [](const std::string& k12, const std::string& k13, const std::string& k23) {
        return values_of({"v(s)", "v(t)"}, "tran 10n 1u",
                         "V1 a 0 SIN(0 1 1meg)\nR1 a p 50\nL1 p 0 10u\nL2 s 0 10u\nR2 s 0 50\nL3 t 0 20u\nR3 t 0 50\n"
                         "K1 L1 L2 " + k12 + "\nK2 L1 L3 " + k13 + "\nK3 L2 L3 " + k23 + "\n");
    };
    const auto plus = wave("0.5", "0.4", "0.3"), minus = wave("-0.5", "0.4", "-0.3");
    ASSERT_EQ(plus.size(), minus.size());
    for (std::size_t n = 0; n < plus.size(); ++n) {
        const bool second = n < plus.size() / 2;
        EXPECT_NEAR(minus[n], second ? -plus[n] : plus[n], 1e-5) << n;
    }
}

// M = K sqrt(L1 L2) is 0 when one of the inductances is
TEST(ZeroAndNegativeValues, InductorOfZeroCouplesWithNone) {
    const std::string coils = "V1 a 0 DC 0 AC 1 SIN(0 1 1meg)\nR1 a p 50\nL1 p 0 10u\nL2 s 0 10u\nR2 s 0 50\n"
                              "L3 a t 0\nR3 t 0 50\nK1 L1 L2 0.5\n";
    const std::string alone = "V1 a 0 DC 0 AC 1 SIN(0 1 1meg)\nR1 a p 50\nL1 p 0 10u\nL2 s 0 0\nR2 a s 50\nR3 a t 1\nR4 t 0 1\n";
    for (const std::string analysis : {"ac lin 2 1meg 2meg", "tran 10n 1u", "option method=trap\ntran 10n 1u"}) {
        const std::vector<std::string> outputs = analysis.starts_with("ac") ? std::vector<std::string>{"vm(p)", "vm(s)", "vm(t)"}
                                                                            : std::vector<std::string>{"v(p)", "v(s)", "v(t)"};
        expect_same(values_of(outputs, analysis, coils + "K2 L1 L3 0.9\nK3 L3 L2 -0.9\n"), values_of(outputs, analysis, coils), analysis);
        expect_same(values_of(outputs, analysis, alone + "K1 L1 L2 0.9\n"), values_of(outputs, analysis, alone), analysis);
    }
    EXPECT_NE(error_of("V1 a 0 1\nR1 a b 1\nL1 b 0 1m\nL2 s 0 -1m\nR2 s 0 1\nK1 L1 L2 0.5").find("L2 has a negative inductance"),
              std::string::npos);
    EXPECT_NE(error_of("V1 a 0 1\nR1 a b 1\nL1 b 0 1m\nL2 s 0 1m\nR2 s 0 1\nK1 L1 L2 -1.01").find("out of range [-1, 1]"),
              std::string::npos);
}

// The sweep comes to 0 and past it, in either loop
TEST(ZeroAndNegativeValues, SweepOfAResistorThroughZero) {
    const std::string circuit = "t\n.param q=1k\nV1 a 0 1\nR1 a b 1k\nR0 b c 1k\nR2 c 0 {q}\n";
    const auto sweep = [&](const std::string& line) {
        const auto parsed = parser::NetlistParser().parse_string(circuit + line + "\n.end\n");
        DCSweepResult result;
        EXPECT_EQ(solvers::DCSolver(*parsed.circuit, parsed.config).solve_sweep(parsed.config.dc_sweep, result),
                  ConvergenceStatus::SUCCESS) << line;
        EXPECT_EQ(parsed.circuit->get_device("R0")->get_parameter("resistance"), 1e3) << line;
        std::vector<std::array<Real, 3>> rows;
        for (const auto& point : result.points) {
            EXPECT_EQ(point.branch_currents.size(), 1u) << line;
            rows.push_back({point.sweep_value, point.nested_sweep_value.value_or(0.0),
                            point.node_voltages.at(parsed.circuit->get_node_id("c") - 1)});
        }
        return rows;
    };
    for (const auto& [r0, none, v] : sweep(".dc r0 -500 500 250")) EXPECT_NEAR(v, 1e3 / (2e3 + r0), 1e-12) << r0;
    const auto nested = sweep(".dc r0 -500 500 500 param q list 1k 0 2k");
    ASSERT_EQ(nested.size(), 9u);
    for (const auto& [r0, q, v] : nested) EXPECT_NEAR(v, q / (1e3 + r0 + q), 1e-12) << r0 << " " << q;
    const auto parameter = sweep(".dc param q -500 500 500 r0 list 0 1k");
    ASSERT_EQ(parameter.size(), 6u);
    for (const auto& [q, r0, v] : parameter) EXPECT_NEAR(v, q / (1e3 + r0 + q), 1e-12) << r0 << " " << q;
}

// As in ngspice-47: so many copies of the element, and so none
TEST(ZeroAndNegativeValues, MultiplierOfZeroLeavesTheElementOut) {
    const std::string circuit = "t\n.model dm d\n.model qn npn\n.model mn nmos\n.model m3 nmos(level=3)\n.model jn njf\n.model zn nmf\n"
                                ".model qm vdmos(vto=-1)\n.subckt s p n\nR1 p n 1k\n.ends\n"
                                ".subckt own p n m=1\nR1 p n {1k+m}\n.ends\nV1 a 0 1\nR1 a b 1k\nR2 b 0 1k\n";
    for (const std::string line : {"R3 b 0 1k M=0", "C3 b 0 1u M={1-1}", "L3 b 0 1u M=0", "D3 b 0 dm M=0", "Q3 b b 0 qn M=0",
                                   "M3 b b 0 0 mn W=1u L=1u M=0", "M3 b b 0 0 m3 M=0", "M3 b b 0 qm M=0", "J3 b 0 0 jn M=0",
                                   "Z3 b 0 0 zn M=0", "I3 b 0 1m M=0", "G3 b 0 b 0 1m M=0", "F3 b 0 V1 1 M=0", "B3 b 0 I=1m M=0",
                                   "R3 b 0 R='1k*(1+V(b))' M=0", "X3 b 0 s M=0"}) {
        const test::Commands run("op\nlet w = v(b)\necho $&w", circuit + line + "\n");
        EXPECT_NEAR(std::stod(run.text), 0.5, 1e-6) << line;
        const auto name = line.substr(0, 2);
        EXPECT_NE(run.messages.find(name + ": M=0, so the circuit does not have this element"), std::string::npos) << run.messages;
        EXPECT_EQ(run.parsed.circuit->num_devices(), 3u) << line;
    }
    // A parameter M that the subcircuit declares is its own
    EXPECT_NEAR(std::stod(test::printed("op\nlet w = v(b)\necho $&w", circuit + "X3 b 0 own M=0\n")), 1.0 / 3.0, 1e-5);
    EXPECT_NE(error_of("V1 a 0 1\nR1 a 0 1k M=-1").find("R1: M must be positive"), std::string::npos);
}

TEST(ZeroAndNegativeValues, AlterBringsAnElementToZeroAndBack) {
    const std::string divider = "V1 a 0 DC 1 AC 1\nR1 a b 1k\nR0 b c 1k\nR2 c 0 1k\n";
    const std::string op = "op\nlet w = v(c)\necho $&w\n";
    EXPECT_EQ(test::printed(op + "alter r0=0\n" + op + "ac lin 1 1k 1k\nlet w = vm(c)\necho $&w\nalter r0=-500\n" + op + "reset\n" + op,
                            "t\n" + divider),
              "0.333333\n0.5\n0.5\n0.666667\n0.333333\n");
    // L1 and C1 as in CapacitorsAndInductorsOfAnyValue, with R2 of 2 ohms
    const auto at = [](const std::string& changes) {
        return values_of({"vm(c)"}, changes + "ac lin 1 159.15494309 159.15494309",
                         "V1 a 0 DC 0 AC 1\nR1 a b 1\nL1 b c 1m\nC1 c 0 1m\nR2 c 0 2\n").back();
    };
    const auto exact = [](Real l, Real c) {
        const std::complex<Real> j(0.0, 1.0);
        return std::abs(1.0 / (1.0 + (1.0 + j * 1e3 * l) * (0.5 + j * 1e3 * c)));
    };
    EXPECT_NEAR(at("alter l1=0\n"), exact(0.0, 1e-3), 1e-5);
    EXPECT_NEAR(at("alter c1=0\n"), exact(1e-3, 0.0), 1e-5);
    EXPECT_NEAR(at("alter l1=0\nop\nalter l1=-1m\nalter c1=-1m\n"), exact(-1e-3, -1e-3), 1e-5);
    EXPECT_NEAR(at("alter l1=0\nop\nalter l1=1m\n"), exact(1e-3, 1e-3), 1e-5);
}

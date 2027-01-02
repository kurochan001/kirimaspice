// Copyright (c) 2027 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Nodes without a DC path to ground (docs/spec/FLOATING_NODES.md). The expected
// values are those of the circuits' own equations.

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <complex>
#include <map>
#include <memory>
#include <numbers>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#include "control_commands.hpp"
#include "kirimaspice/devices/ground_path.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/periodic_solver.hpp"
#include "kirimaspice/solvers/pole_zero_solver.hpp"
#include "kirimaspice/solvers/temperature_utils.hpp"
#include "kirimaspice/solvers/transient_session.hpp"

using namespace kirimaspice;
using Flow = devices::Device::Flow;

namespace {

parser::NetlistParseResult read(const std::string& lines) {
    auto parsed = parser::NetlistParser().parse_string("t\n" + lines + "\n.end\n");
    parsed.circuit->set_simulation_config(&parsed.config);
    parsed.circuit->expand_all_subcircuits();
    return parsed;
}

/// The warnings and errors while it lives
class Messages {
public:
    Messages() : previous_(spdlog::default_logger()) {
        auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(text_);
        sink->set_pattern("%v");
        auto logger = std::make_shared<spdlog::logger>("floating", sink);
        logger->set_level(spdlog::level::warn);
        spdlog::set_default_logger(logger);
    }
    ~Messages() { spdlog::set_default_logger(previous_); }
    std::string text() const { return text_.str(); }

private:
    std::ostringstream text_;
    std::shared_ptr<spdlog::logger> previous_;
};

/// An operating point and what was said about it
class Solved {
public:
    explicit Solved(const std::string& lines) : parsed(read(lines)) {
        const Messages messages;
        solvers::DCSolver solver(*parsed.circuit, parsed.config);
        SolverStats stats;
        EXPECT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS) << lines;
        said = messages.text();
    }
    Real operator()(const std::string& node) const { return x.at(parsed.circuit->get_node_id(node) - 1); }

    parser::NetlistParseResult parsed;
    DenseVector x;
    std::string said;
};

/// What is said about a circuit without an operating point
std::string error_of(const std::string& lines) {
    const auto parsed = read(lines);
    const Messages messages;
    DenseVector x;
    SolverStats stats;
    EXPECT_EQ(solvers::DCSolver(*parsed.circuit, parsed.config).solve(x, stats), ConvergenceStatus::SINGULAR_MATRIX) << lines;
    return messages.text();
}

std::string warning_of(const std::string& nodes) {
    return "no DC path to ground from " + nodes + ": 1 Tohm to ground added\n";
}

/// The values of expressions after the analyses that commands run, with six digits
std::vector<Real> values_of(const std::vector<std::string>& expressions, const std::string& commands,
                            const std::string& circuit) {
    std::string all = commands + "\n";
    for (const auto& expression : expressions) all += "let q = " + expression + "\necho $&q\n";
    const test::Commands run(all, "t\n" + circuit + "\n");
    std::vector<Real> values;
    std::istringstream text(run.text);
    for (Real value; text >> value;) values.push_back(value);
    EXPECT_EQ(values.size(), expressions.size()) << run.text << run.messages;
    values.resize(expressions.size());
    return values;
}

/// The sets of nodes that paths join, without those of one node
std::set<std::set<NodeId>> joined(const std::vector<devices::Device::CurrentPath>& paths) {
    std::set<std::set<NodeId>> sets;
    for (const auto& path : paths) {
        std::set<NodeId> all{path.from, path.to};
        for (auto it = sets.begin(); it != sets.end();) {
            if (it->contains(path.from) || it->contains(path.to)) {
                all.insert(it->begin(), it->end());
                it = sets.erase(it);
            } else {
                ++it;
            }
        }
        if (all.size() > 1) sets.insert(std::move(all));
    }
    return sets;
}

/// Columns of the stamps of a circuit's devices at some voltages: in each, the
/// currents into the nodes that one voltage, or the constant part, adds
std::vector<std::map<NodeId, Real>> currents_of(const circuit::CircuitGraph& circuit, std::uint32_t branches, Flow flow) {
    const std::uint32_t nodes = circuit.num_nodes() - 1;
    std::mt19937 random(7);
    std::vector<std::map<NodeId, Real>> columns;
    for (int trial = 0; trial < 12; ++trial) {
        DenseVector x(nodes + branches);
        for (auto& value : x) value = std::uniform_real_distribution<Real>(-3.0, 3.0)(random);
        MNASystem system;
        system.resize(nodes, branches);
        system.zero();
        for (const auto& device : circuit.get_devices()) {
            if (flow == Flow::CHANGING) {
                device->stamp_transient(system, x, 1e-9, IntegrationMethod::BACKWARD_EULER);
            } else if (device->is_linear()) {
                device->stamp_dc_linear(system, x);
            } else {
                device->stamp_gmin(system, x);
                device->stamp_dc_nonlinear(system, x);
            }
        }
        std::map<std::uint32_t, std::map<NodeId, Real>> by_column;
        for (std::size_t k = 0; k < system.G.nnz(); ++k) {
            if (system.G.rows[k] < nodes) by_column[system.G.cols[k]][system.G.rows[k] + 1] += system.G.values[k];
        }
        for (auto& [column, currents] : by_column) columns.push_back(std::move(currents));
        std::map<NodeId, Real> constant;
        for (std::uint32_t row = 0; row < nodes; ++row) constant[row + 1] = system.b[row];
        columns.push_back(std::move(constant));
    }
    for (auto& column : columns) std::erase_if(column, [](const auto& entry) { return entry.second == 0.0; });
    return columns;
}

/// Whether the currents into these nodes always add up to 0
bool closed(const std::vector<std::map<NodeId, Real>>& columns, const std::set<NodeId>& nodes) {
    return std::ranges::all_of(columns, [&](const auto& column) {
        Real sum = 0.0, largest = 0.0;
        for (const auto& [node, current] : column) {
            largest = std::max(largest, std::abs(current));
            if (nodes.contains(node)) sum += current;
        }
        return std::abs(sum) <= 1e-7 * largest;
    });
}

const std::string kSine = "V1 a 0 DC 1 AC 1 SIN(1 1 1k)\n";
const std::string kSeries = kSine + "C1 a m 1u\nC2 m o 1u\nR1 o 0 1k\n";
const std::string kWinding = kSine + "R0 a p 1\nL1 p 0 1m\nL2 s t 1m\nK1 L1 L2 0.99\n";

}  // namespace

// Every device says where its currents can flow. Its stamps show it: the
// currents into the nodes of a set that its paths join add up to 0, and those
// into a part of them do not; and no other node gets a current.
TEST(FloatingNodes, PathsOfEachDeviceAreThoseOfItsEquations) {
    const std::vector<std::string> circuits = {
        "R1 a b 1k", "R1 a b 0", "C1 a b 1p", "C1 a b 0", "L1 a b 1n", "L1 a b 1n\nL2 c d 1n\nK1 L1 L2 0.5", "V1 a b 1",
        "D1 a b m\n.model m d(cjo=1p)", "D1 a b m\n.model m d(tt=1n vp=0.5)", "D1 a b m\n.model m d(ron=1 roff=1meg vfwd=0.7)",
        "Q1 c b e s m\n.model m npn(cje=1p cjc=1p cjs=1p rb=10)", "Q1 c b e s m\n.model m pnp(subs=-1)", "Q1 c b e m\n.model m npn()",
        "Q1 c b e s m\n.model m npn(rco=10 vo=5 gamma=1e-9 qco=1p)", "J1 d g s m\n.model m njf(cgs=1p)", "J1 d g s m\n.model m njf(level=2)",
        "J1 d g s m\n.model m njf(level=2 taug=1n lfgam=0.1 taud=1n delta=0.1)", "Z1 d g s m\n.model m nmf()",
        "M1 d g s b m\n.model m nmos(level=1)", "M1 d g s b m\n.model m nmos(level=1 tox=10n)", "M1 d g s b m\n.model m pmos(level=1 cgbo=1n)",
        "M1 d g s b m\n.model m nmos(level=3)", "M1 d g s b m w=1u l=1u\n.model m nmos(level=8 version=3.3)",
        "M1 d g s b m w=1u l=1u\n.model m nmos(level=14)", "M1 d g s b m w=1u l=1u\n.model m nmos(level=14 igcmod=1)",
        "M1 d g s b m w=1u l=1u\n.model m nmos(level=14 igbmod=1)", "M1 d g s b m w=1u l=1u\n.model m nmos(level=14 rgatemod=3 rshg=1)",
        "M1 d g s b m w=1u l=1u\n.model m nmos(level=14 rbodymod=1)", "M1 d g s b m w=1u l=1u\n.model m nmos(level=14 rdsmod=1 rdsw=100)",
        "M1 d g s m\n.model m nmos(level=10 vto=0.1 cgso=1n)", "M1 d g s m\n.model m nmos(level=11)", "M1 d g s m\n.model m nmos(level=11 cgs=0 cgd=0)",
        "M1 d g s m\n.model m nmos(level=12)", "M1 d g s m\n.model m nmos(level=20)", "M1 d g s m\n.model m nmos(level=20 cgs=0 cgdmax=0 cgdmin=0)",
        "M1 d g s m\n.model m nmos(level=21)", "M1 d g s m\n.model m nmos(level=21 cgs=1f)",
        "M1 d g s m\n.model m vdmos(cgs=1n rg=1 rds=1meg)", "M1 d g s m\n.model m vdmos(rq=0.1 vq=5)",
        "S1 a b c d m\n.model m sw()", "V1 x 0 1\nW1 a b V1 m\n.model m csw()", "E1 a b c d 2", "G1 a b c d 2", "V1 x 0 1\nF1 a b V1 2",
        "V1 x 0 1\nH1 a b V1 2", "B1 a b i=v(c,d)*v(a)", "B1 a b v=v(c,d)", "C1 a b c={1p*(1+v(c))}", "C1 a b q={1p*v(a,b)}", "L1 a b l={1u*(1+i(L1))}",
        "R1 a b r={1k+v(c)^2}", "E1 a b FREQ {V(c,d)} = (1,0,0)(1k,-20,-45)", "O1 a b c d m\n.model m ltra(r=1 l=1u c=1p len=1)", "T1 a b c d z0=50 td=1n",
    };
    for (const auto& lines : circuits) {
        const auto parsed = read(lines);
        const auto& circuit = *parsed.circuit;
        solvers::apply_temperature_to_devices(circuit, parsed.config.temperature, parsed.config.gmin);
        const auto branches = circuit.number_branches();
        for (const Flow flow : {Flow::STEADY, Flow::CHANGING}) {
            const auto what = lines + (flow == Flow::STEADY ? " at DC" : " in a transient");
            std::vector<devices::Device::CurrentPath> paths;
            for (const auto& device : circuit.get_devices()) std::ranges::copy(device->current_paths(flow), std::back_inserter(paths));
            if (std::ranges::any_of(paths, [](const auto& path) { return path.back.has_value(); })) continue;  // LinesAtDc
            const auto columns = currents_of(circuit, branches, flow);
            std::set<NodeId> with_path;
            for (const auto& nodes : joined(paths)) {
                with_path.insert(nodes.begin(), nodes.end());
                const std::vector<NodeId> list(nodes.begin(), nodes.end());
                if (!nodes.contains(NODE_GND)) EXPECT_TRUE(closed(columns, nodes)) << what;
                for (unsigned part = 1; part + 1 < (1u << list.size()); ++part) {
                    std::set<NodeId> some;
                    for (std::size_t k = 0; k < list.size(); ++k) {
                        if ((part >> k & 1) != 0 && list[k] != NODE_GND) some.insert(list[k]);
                    }
                    if (!some.empty()) EXPECT_FALSE(closed(columns, some)) << what << ", a part of " << some.size();
                }
            }
            for (const auto& column : columns) {
                for (const auto& [node, current] : column) EXPECT_TRUE(with_path.contains(node)) << what << ", node " << node;
            }
        }
    }
}

TEST(FloatingNodes, OperatingPoints) {
    const Solved divider(kSine + "R1 a o 1k\nR2 o 0 1k\nC1 o x 1n");
    EXPECT_NEAR(divider("o"), 0.5, 1e-12);
    EXPECT_EQ(divider("x"), 0.0);
    EXPECT_EQ(divider.said, warning_of("x"));

    EXPECT_EQ(Solved(kSeries)("m"), 0.0);

    const Solved gate("C1 a g 1n\nV1 a 0 1\nV2 v 0 5\nR1 v d 1k\nM1 d g 0 0 m\n.model m nmos(vto=1)");
    EXPECT_EQ(gate("g"), 0.0);
    EXPECT_NEAR(gate("d"), 5.0, 1e-7);

    const Solved resistor("V1 a 0 1\nR1 a 0 1k\nR2 x y 1k");
    EXPECT_EQ(resistor("x"), 0.0);
    EXPECT_NEAR(resistor("y"), 0.0, 1e-15);
    EXPECT_EQ(resistor.said, warning_of("x, y"));

    // The first node in the order of the netlist has 0 V
    const Solved source("V1 p n 5\nR1 p n 1k\nV2 a 0 1\nR2 a 0 1");
    EXPECT_NEAR(source("p"), 0.0, 1e-15);
    EXPECT_NEAR(source("n"), -5.0, 1e-12);

    const Solved control("V1 a 0 1\nR1 a 0 1k\nE1 o 0 c 0 2\nR2 o 0 1k");
    EXPECT_NEAR(control("o"), 0.0, 1e-15);
    EXPECT_EQ(control.said, warning_of("c"));
}

// Beside large conductances 1 pS has no digit left: the sums of the currents
// of a group round to more than the path carries
TEST(FloatingNodes, LargeConductancesInAGroup) {
    for (const char* small : {"1k", "1", "1m", "1u", "0"}) {
        const Solved circuit(std::string("V1 p n 5\nR1 p q ") + small + "\nR2 q r 10\nR3 r n " + small +
                             "\nR4 q d 1k\nD1 d r dm\n.model dm d(is=1e-14)");
        const Solved grounded(std::string("V1 0 n 5\nR1 0 q ") + small + "\nR2 q r 10\nR3 r n " + small +
                              "\nR4 q d 1k\nD1 d r dm\n.model dm d(is=1e-14)");
        EXPECT_NEAR(circuit("p"), 0.0, 1e-12) << small;
        for (const char* node : {"n", "q", "r"}) EXPECT_NEAR(circuit(node), grounded(node), 1e-9) << small << " " << node;
    }
}

TEST(FloatingNodes, WarningNamesTheNodesOnce) {
    const std::string chain = "V1 a 0 1\nC1 a n1 1n\nC2 n1 n2 1n\nC3 n2 n3 1n\n";
    EXPECT_EQ(Solved(chain).said, warning_of("n1, n2, n3"));
    EXPECT_EQ(Solved(chain + "C4 n3 n4 1n\nC5 n4 n5 1n").said, warning_of("n1, n2 and 3 others"));
    EXPECT_EQ(Solved("V1 a 0 1\n.subckt s i\nC1 i m 1n\n.ends\nX1 a s\nX2 a s").said, warning_of("x1.m, x2.m"));
    // A node inside a device is none of the netlist
    EXPECT_EQ(Solved("V1 a 0 1\nC1 g 0 1n\nM1 a g 0 m\n.model m vdmos(rg=1)").said, warning_of("g"));
    EXPECT_EQ(Solved("V1 a 0 1\nR1 a b 1k\nC1 b 0 1n").said, "");

    const auto parsed = read(chain);
    const Messages messages;
    for (int run = 0; run < 2; ++run) {
        solvers::DCSolver solver(*parsed.circuit, parsed.config);
        DenseVector x;
        SolverStats stats;
        EXPECT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
    }
    EXPECT_EQ(messages.text(), warning_of("n1, n2, n3"));

    const auto swept = read("V1 a 0 1\nC1 a n1 {c}\nC2 n1 0 1n\n.param c=1n\n.dc param c 1n 5n 1n");
    const Messages of_sweep;
    DCSweepResult result;
    EXPECT_EQ(solvers::DCSolver(*swept.circuit, swept.config).solve_sweep(swept.config.dc_sweep, result), ConvergenceStatus::SUCCESS);
    EXPECT_EQ(result.points.size(), 5u);
    EXPECT_EQ(of_sweep.text(), warning_of("n1"));
}

// Without such nodes the circuit is the one of the netlist
TEST(FloatingNodes, NothingIsAddedToOtherCircuits) {
    const Solved circuit("V1 a 0 1\nR1 a b 1k\nC1 b 0 1n\nL1 b c 1n\nT1 c 0 d 0 z0=50 td=1n");
    EXPECT_EQ(circuit.parsed.circuit->ground_path(), nullptr);
    EXPECT_EQ(circuit.parsed.circuit->num_devices(), 5u);
}

// At DC the current of a line goes along one conductor and back on the other
TEST(FloatingNodes, LinesAtDc) {
    for (const std::string line : {"T1 b 0 c 0 z0=50 td=1n", "O1 b 0 c 0 m\n.model m ltra(r=1 l=1u c=1n len=1)"}) {
        const Solved between("V1 a 0 1\nC1 a b 1n\nC2 c 0 1n\n" + line);
        EXPECT_EQ(between.said, warning_of("b, c")) << line;
        EXPECT_NEAR(between("b"), 0.0, 1e-12) << line;
        EXPECT_NEAR(between("c"), 0.0, 1e-12) << line;
        EXPECT_EQ(Solved("V1 b 0 1\n" + line).said, "") << line;
        EXPECT_NEAR(Solved("V1 b 0 1\n" + line)("c"), 1.0, 1e-9) << line;
    }
    // A load between the conductors: its voltage is known, not that to ground
    const Solved balanced("V1 a 0 1\nT1 a 0 b c z0=50 td=1n\nR1 b c 50");
    EXPECT_EQ(balanced.said, warning_of("b, c"));
    EXPECT_NEAR(balanced("b"), 0.0, 1e-12);
    EXPECT_NEAR(balanced("b") - balanced("c"), 1.0, 1e-7);
    // Two ends without any: two voltages are open
    const Solved open("V1 a 0 1\nC1 a b 1n\nT1 b 0 c d z0=50 td=1n\nC2 c 0 1n\nC3 d 0 1n");
    EXPECT_EQ(open.said, warning_of("b, c, d"));
    EXPECT_NEAR(open("b"), 0.0, 1e-12);
    EXPECT_NEAR(open("c") - open("d"), 0.0, 1e-12);
}

TEST(FloatingNodes, CurrentIntoAGroup) {
    const std::string rest = " A flows into x, from where no DC path leads to ground: there is no operating point "
                             "(UIC starts a transient without one, and .IC gives a voltage)\n";
    EXPECT_EQ(error_of("I1 0 x 1u\nC1 x 0 1n"), "1e-06" + rest);
    EXPECT_EQ(error_of("I1 x 0 2n\nC1 x 0 1n"), "-2e-09" + rest);
    // Up to 1 nA, which makes 1 kV
    EXPECT_NEAR(Solved("I1 0 x 0.5n\nC1 x 0 1n")("x"), 500.0, 1e-6);
    // In a sweep the other points have their values
    const auto swept = read("I1 0 x 0\nC1 x 0 1n\n.dc I1 0 1n 0.5n");
    DCSweepResult result;
    solvers::DCSolver(*swept.circuit, swept.config).solve_sweep(swept.config.dc_sweep, result);
    ASSERT_EQ(result.points.size(), 3u);
    EXPECT_NEAR(result.points[1].node_voltages[0], 500.0, 1e-6);
    // What enters leaves again
    const Solved inside("I1 a b 1m\nR1 a b 1k");
    EXPECT_NEAR(inside("b") - inside("a"), 1.0, 1e-9);
    EXPECT_NEAR(Solved("I1 0 a 1m\nI2 b 0 1m\nR1 a b 1k")("b"), -1.0, 1e-9);
    // Half of the current of a balanced line's end goes nowhere else
    EXPECT_NE(error_of("V1 a 0 1\nT1 a 0 x y z0=50 td=1n\nR1 x y 50\nI1 0 y 1m"), "");

    // With a voltage given, or without an operating point, it charges the capacitor
    const std::string charged = "I1 0 x 1u\nC1 x 0 1n\n";
    EXPECT_NEAR(values_of({"v(x)[length(v(x))-1]"}, "tran 0.1u 10u", charged + ".ic v(x)=2")[0], 2.01, 1e-5);
    EXPECT_NEAR(values_of({"v(x)[length(v(x))-1]"}, "tran 0.1u 10u uic", charged)[0], 0.01, 1e-7);
}

// A capacitor holds its node in a transient and in AC
TEST(FloatingNodes, CapacitorsConnectAboveDc) {
    const std::complex<Real> c(0.0, -1.0 / (2.0 * std::numbers::pi * 1e3 * 1e-6));
    EXPECT_NEAR(values_of({"vm(m)"}, "ac lin 1 1k 1k", kSeries)[0], std::abs((c + 1e3) / (2.0 * c + 1e3)), 1e-6);

    // 1 fF with 1 Tohm would lose its charge in 1 ms. The gate keeps it for 1 s.
    const std::string step = "V1 a 0 PWL(0 0 1m 0 2m 1)\nC1 a g 1f\nC2 g 0 1f\n";
    EXPECT_NEAR(values_of({"v(g)[length(v(g))-1]"}, "tran 1m 1", step)[0], 0.5, 1e-6);
    EXPECT_NEAR(values_of({"vm(g)"}, "ac lin 1 1m 1m", "V1 a 0 DC 0 AC 1\nC1 a g 1f\nC2 g 0 1f\n")[0], 0.5, 1e-6);
    const std::string transistor = "V2 d 0 1\nM1 d g 0 0 m w=10u l=1u\n.model m nmos(level=14)\n";
    const auto gate = values_of({"v(g)[length(v(g))-1]/v(g)[3]"}, "tran 1m 1", "V1 a 0 PWL(0 0 1m 1)\nC1 a g 10f\n" + transistor);
    EXPECT_NEAR(gate[0], 1.0, 1e-6);
}

// The side of a transformer without ground: the voltages between its nodes are
// those with one of them grounded
TEST(FloatingNodes, IsolatedWinding) {
    for (const std::string load : {"R1 s t 1k", "R1 s t 1m", "D1 s q dm\nC1 q t 1u\nR1 q t 1k\n.model dm d()"}) {
        const std::string isolated = kWinding + load;
        std::string grounded = isolated + "\nV9 s 0 0";
        for (const std::string& commands : {std::string("op"), std::string("ac lin 1 1k 1k"), std::string("tran 1u 2m")}) {
            const std::string last = commands == "op" ? "" : commands.starts_with("ac") ? "[0]" : "[1500]";
            const std::string part = commands.starts_with("ac") ? "mag" : "";
            const std::vector<std::string> between = {part + "(v(t)-v(s))" + last, part + "(v(p))" + last};
            const auto a = values_of(between, commands, isolated), b = values_of(between, commands, grounded);
            for (std::size_t k = 0; k < a.size(); ++k) EXPECT_NEAR(a[k], b[k], 1e-5 * std::abs(b[k]) + 1e-12) << load << " " << commands;
            EXPECT_NEAR(values_of({part + "(v(s))" + last}, commands, isolated)[0], 0.0, 1e-9) << load << " " << commands;
        }
    }
}

// The session of a host program and the periodic steady state
TEST(FloatingNodes, SessionAndPeriodicSteadyState) {
    const std::string isolated = "t\n" + kWinding + "R1 s t 1k\n", grounded = isolated + "V9 s 0 0\n";
    const auto secondary = [](const std::vector<Real>& voltages) { return voltages[3] - voltages[2]; };
    const auto session_of = [&](const std::string& netlist) {
        solvers::TransientSession session(parser::NetlistParser().parse_string(netlist + ".tran 1u 1m\n.end\n"));
        while (session.point().time < 2e-4) {
            EXPECT_EQ(session.advance(2e-4), ConvergenceStatus::SUCCESS);
            session.commit();
        }
        return secondary(session.point().node_voltages);
    };
    EXPECT_GT(std::abs(session_of(isolated)), 0.1);
    EXPECT_NEAR(session_of(isolated), session_of(grounded), 1e-9);

    const auto steady = [](const std::string& netlist) {
        auto input = parser::NetlistParser().parse_string(netlist + ".end\n");
        return solvers::PeriodicSolver(*input.circuit, input.config).solve({1e-3, 1e-5});
    };
    // Nothing but a resistor of its own floats: one steady state
    const std::string filter = "t\nV1 a 0 SIN(0 1 1k)\nR1 a b 1k\nC1 b 0 1u\n";
    const auto with = steady(filter + "R2 x y 1k\n"), without = steady(filter);
    ASSERT_EQ(with.status, solvers::PeriodicStatus::success) << with.diagnostic;
    ASSERT_EQ(with.timepoints.size(), without.timepoints.size());
    for (std::size_t k = 0; k < with.timepoints.size(); ++k) {
        EXPECT_NEAR(with.timepoints[k].node_voltages[1], without.timepoints[k].node_voltages[1], 1e-9) << k;
    }
    // Any charge between the capacitors stays for ever
    const std::string series = "t\nV1 a 0 SIN(0 1 1k)\nC1 a m 1u\nC2 m o 1u\nR1 o 0 1k\n";
    const auto refused = steady(series);
    EXPECT_EQ(refused.status, solvers::PeriodicStatus::unsupported);
    EXPECT_EQ(refused.diagnostic, "The steady state depends on the charge of m, from where no DC path leads to ground; "
                                  "a resistor gives one");
    EXPECT_EQ(steady(series + "R2 m 0 1g\n").status, solvers::PeriodicStatus::success);
}

// Poles and zeros have the capacitances beside the conductances: a node that
// only they reach has its pole at 0, and no conductance moves it
TEST(FloatingNodes, PolesAndZeros) {
    const auto poles_of = [](const std::string& lines, const std::string& said) {
        const auto parsed = read(lines);
        const Messages messages;
        const auto result = PoleZeroSolver::analyze(*parsed.circuit, parsed.config);
        EXPECT_TRUE(result.success) << result.error_message;
        EXPECT_EQ(messages.text(), said);
        std::vector<Real> poles;
        for (const auto& pole : result.poles) poles.push_back(pole.value.real());
        std::ranges::sort(poles);
        return poles;
    };
    const auto series = poles_of(kSeries + ".pz a 0 m 0 vol pz", "");
    ASSERT_EQ(series.size(), 2u);
    EXPECT_NEAR(series[0], -2e3, 1e-6);  // 2 / (R C)
    EXPECT_NEAR(series[1], 0.0, 1e-9);

    const std::string path = "no path to ground from s, t: 1 Tohm to ground added\n";
    for (const std::string load : {"R1 s t 1k\n", "R1 s t 1m\n"}) {
        const std::string request = ".pz a 0 s t vol pz";
        const auto isolated = poles_of(kWinding + load + request, path);
        const auto grounded = poles_of(kWinding + load + "R9 s 0 1\n" + request, "");
        ASSERT_EQ(isolated.size(), 2u) << load;
        ASSERT_EQ(grounded.size(), 2u) << load;
        for (std::size_t k = 0; k < 2; ++k) EXPECT_NEAR(isolated[k] / grounded[k], 1.0, 1e-9) << load;
    }
}

// The small signal of a linear circuit needs no operating point
TEST(FloatingNodes, AcOfACurrentIntoACapacitor) {
    EXPECT_NEAR(values_of({"vm(x)"}, "ac lin 1 1k 1k", "I1 0 x DC 1u AC 1u\nC1 x 0 1n\n")[0],
                1e-6 / (2.0 * std::numbers::pi * 1e3 * 1e-9), 1e-6);
}

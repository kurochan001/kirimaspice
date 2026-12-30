// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Newton's iteration has converged only where Kirchhoff's current law holds
// with the devices' own currents, not merely where the step has become small
// (kirchhoff_current_law_holds, DCSolver::check_convergence). A device whose
// conductance is not the derivative of its current makes the steps small far
// from the solution: the IGBT below, whose output conductance below VCE = 0
// was KP Vov^2 / VCE_SAT = 100 S while its current there is 0, once
// "converged" at V(c) = -1404.7 V, where RL carries 15 A into the collector
// and the IGBT none (its solution is V(c) = 100/10001 V, IGBTNetlist tests).

#include <gtest/gtest.h>
#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/devices/capacitor.hpp"
#include "kirimaspice/devices/current_source.hpp"
#include "kirimaspice/devices/gan_hemt.hpp"
#include "kirimaspice/devices/igbt.hpp"
#include "kirimaspice/devices/mosfet_sic.hpp"
#include "kirimaspice/devices/scr.hpp"
#include "kirimaspice/devices/triac.hpp"
#include "kirimaspice/devices/vdmos.hpp"
#include "kirimaspice/devices/voltage_source.hpp"
#include "../../src/solvers/kcl_residual.hpp"
#include "kirimaspice/devices/inductor.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/convergence_checker.hpp"

using namespace kirimaspice;
using namespace kirimaspice::solvers;

namespace {

struct OperatingPoint {
    ConvergenceStatus status;
    DenseVector solution;
    parser::NetlistParseResult parsed;
};

OperatingPoint solve(const std::string& netlist) {
    parser::NetlistParser parser;
    OperatingPoint op{ConvergenceStatus::MAX_ITERATIONS, {}, parser.parse_string(netlist)};
    DCSolver solver(*op.parsed.circuit, op.parsed.config);
    SolverStats stats;
    op.status = solver.solve(op.solution, stats);
    return op;
}

Real voltage(const OperatingPoint& op, const std::string& node) {
    return op.solution[op.parsed.circuit->get_node_id(node) - 1];
}

}  // namespace

// The open end draws no DC current. A direct solve can leave the supply
// carrying the rounding error of the much larger G * V terms.
TEST(DcConvergenceStep, ResolvesZeroCurrentThroughAnOpenResistorChain) {
    const auto op = solve("open end\nV1 a 0 1.2\nR1 a b 10\nR2 b c 1\n"
                          ".options reltol=1e-9 abstol=1e-18 vntol=1e-12\n.op\n.end\n");
    ASSERT_EQ(op.status, ConvergenceStatus::SUCCESS);
    ASSERT_EQ(op.solution.size(), 4u);
    EXPECT_NEAR(voltage(op, "c"), 1.2, 1e-12);
    EXPECT_NEAR(op.solution.back(), 0.0, 1e-18);
}

// KCL fixes the supply current at -I1, even when the two node voltages
// across a resistor cannot represent its voltage drop to the same precision.
TEST(DcConvergenceStep, ResolvesSeriesCurrentDespiteRoundedVoltageDrops) {
    for (const int r : {10, 1}) {
        for (const Real current : {1e-12, -2e-12}) {
            SCOPED_TRACE(fmt::format("R1={} ohm, I1={} A", r, current));
            const auto op = solve(fmt::format(
                "series current\nV1 a 0 1.2\nR1 a b {}\nR2 b c {}\nI1 c 0 {}\n"
                ".options reltol=1e-9 abstol=1e-18 vntol=1e-12\n.op\n.end\n", r, 11 - r, current));
            ASSERT_EQ(op.status, ConvergenceStatus::SUCCESS);
            ASSERT_EQ(op.solution.size(), 4u);
            EXPECT_NEAR(op.solution.back(), -current, 1e-18);
            EXPECT_NEAR(voltage(op, "b"), 1.2 - r * current, 1e-15);
            EXPECT_NEAR(voltage(op, "c"), 1.2 - 11 * current, 1e-15);
        }
    }
}

// Each node can have less than 1 aA of imbalance while the errors add
// to more than that in the supply current.
TEST(DcConvergenceStep, ResolvesCurrentWhenNodeErrorsAdd) {
    const auto op = solve("series current\nV1 a 0 0.1\nR1 a b 100\nR2 b c 10\nI1 c 0 1e-10\n"
                          ".options reltol=1e-9 abstol=1e-18 vntol=1e-12\n.op\n.end\n");
    ASSERT_EQ(op.status, ConvergenceStatus::SUCCESS);
    ASSERT_EQ(op.solution.size(), 4u);
    EXPECT_NEAR(op.solution.back(), -1e-10, 1e-18);
}

// Two paths draw 1 pA and return 2 pA. Their net current is as small as
// the default ABSTOL, but the supply current can still be resolved.
TEST(DcConvergenceStep, ResolvesNetSupplyCurrentAtDefaultTolerances) {
    const auto op = solve("split load\nVbias s 0 1.2\nR1 s a 10\nR2 a b 1\nI1 b 0 1e-12\n"
                          "R3 s c 1\nR4 c d 10\nI2 0 d 2e-12\n.op\n.end\n");
    ASSERT_EQ(op.status, ConvergenceStatus::SUCCESS);
    ASSERT_EQ(op.solution.size(), 6u);
    EXPECT_NEAR(op.solution.back(), 1e-12, 1e-18);
}

// At 500 pA the relative allowance is about 0.5 pA. Neither that nor
// ABSTOL (1 pA) covers a change from zero, whatever VNTOL is in volts.
TEST(DcConvergenceStep, BranchCurrentIsIndependentOfVoltageTolerance) {
    const ConvergenceChecker checker(1);
    ConvergenceConfig config;
    for (const Real vntol : {1e-9, 1e-6, 1e-3}) {
        config.vntol = vntol;
        EXPECT_FALSE(checker.check_step_dc({0.0, -500e-12}, {0.0, 0.0}, config));
        EXPECT_TRUE(checker.check_step_dc({0.0, config.abstol}, {0.0, 0.0}, config));
        // The same 500 pA step is within RELTOL at 1 uA.
        EXPECT_TRUE(checker.check_step_dc({0.0, 1e-6}, {0.0, 1e-6 - 500e-12}, config));
    }
    // A 4 pA change across zero is controlled by ABSTOL.
    config.vntol = 1e-6;
    EXPECT_FALSE(checker.check_step_dc({0.0, 2e-12}, {0.0, -2e-12}, config));
    config.abstol = 5e-12;
    EXPECT_TRUE(checker.check_step_dc({0.0, 2e-12}, {0.0, -2e-12}, config));
}

// In nA, x = -I(V1) obeys x = 0.375 + x^2/2. Newton from zero approaches
// the smaller root, 0.5. At its first iterate, 0.375, the residual already
// passes against the 1 uA sources, so the step test must keep it going.
TEST(DcConvergenceStep, ResolvesSmallCurrentBetweenLargerSources) {
    const auto op = solve("current probe\nV1 a 0 0\nI1 0 a 1u\nB1 a 0 I=1u+375p+I(V1)*I(V1)/2n\n.op\n.end\n");
    ASSERT_EQ(op.status, ConvergenceStatus::SUCCESS);
    ASSERT_EQ(op.solution.size(), 2u);
    EXPECT_NEAR(op.solution[1], -500e-12, 1e-12);
}

// The collector current of the IGBT is never negative, so a solution has
// V(c) <= VCC; one below 0 V has 15 A in RL and nothing in the IGBT. The
// solver may fail to find the operating point, but it must not report one
// where KCL does not hold.
TEST(DcConvergenceKcl, NoOperatingPointWhereKclFails) {
    const auto op = solve(
        "igbt\nVCC vcc 0 DC 100\nRL vcc c 100\nVG g 0 DC 15\nM1 c g 0 m\n"
        ".model m nmos level=21\n.end\n");
    ASSERT_NE(op.parsed.circuit, nullptr);
    if (op.status == ConvergenceStatus::SUCCESS) {
        EXPECT_GE(voltage(op, "c"), 0.0);
        EXPECT_LE(voltage(op, "c"), 100.0);
    }
}

// Where the iteration converges, KCL holds to RELTOL: a diode fed from 5 V
// through 1 kOhm carries IS (exp(V/Vt) - 1) = (5 - V) / 1k.
TEST(DcConvergenceKcl, ConvergedDiodeMeetsKcl) {
    const auto op = solve("diode\nV1 a 0 DC 5\nR1 a d 1k\nD1 d 0 dm\n.model dm D IS=1e-14\n.end\n");
    ASSERT_EQ(op.status, ConvergenceStatus::SUCCESS);
    const Real vd = voltage(op, "d");
    const Real vt = 1.380649e-23 * 300.15 / 1.602176634e-19;
    const Real i_diode = 1e-14 * (std::exp(vd / vt) - 1.0);
    const Real i_resistor = (5.0 - vd) / 1e3;
    EXPECT_NEAR(i_diode, i_resistor, 1e-3 * i_resistor);
}

// A current source can contribute only to b, including at the end of the
// branch rows. Matrix-touched rows and RHS-only rows may also occur together.
TEST(KirchhoffCurrentLaw, ChecksRightHandSideOnlyRows) {
    constexpr std::uint32_t nodes = 130;
    const DenseVector x(nodes + 1, 1.0);
    std::vector<std::function<void(MNASystem&)>> stamps{
        [](MNASystem& mna) {
            mna.G.add_entry(0, 0, 1.0);
            mna.b[0] = 1.0;
            mna.b[63] = -0.0;
            mna.b[64] = 2.0;
            mna.b.back() = 0.5;
        },
        [](MNASystem& mna) {
            mna.b[64] = -2.0;
            mna.b.back() = -0.5;
        }
    };
    auto balanced = [&] {
        return kirchhoff_current_law_holds(x, nodes, 1, stamps, 0.0, 1e-12, 1e-6);
    };
    EXPECT_TRUE(balanced());
    stamps.emplace_back([](MNASystem& mna) { mna.b.back() = 0.125; });
    EXPECT_FALSE(balanced());
    stamps.back() = [](MNASystem& mna) { mna.b.back() = std::numeric_limits<Real>::quiet_NaN(); };
    EXPECT_FALSE(balanced());
}

// The independent current source writes two RHS-only rows between the two
// resistor stamps. Its 2 mA flows out of a and into b.
TEST(DcConvergenceKcl, BalancesCurrentSourceBetweenResistors) {
    const auto op = solve("source and loads\nR1 a 0 1k\nI1 a b 2m\nR2 b 0 2k\n.end\n");
    ASSERT_EQ(op.status, ConvergenceStatus::SUCCESS);
    EXPECT_NEAR(voltage(op, "a"), -2.0, 1e-9);
    EXPECT_NEAR(voltage(op, "b"), 4.0, 1e-9);
}

// A charged capacitor or energized inductor stamps a history current beside
// its conductance. Every nonzero RHS row must occur in G for the sparse KCL
// check, whether the return terminal is grounded or another node.
TEST(KirchhoffCurrentLaw, PassiveHistoryCurrentsHaveMatrixRows) {
    constexpr NodeId high = 65;
    const DenseVector x(high, 0.0);
    for (NodeId low : {NODE_GND, NodeId{1}}) {
        devices::Capacitor capacitor(0, "C1", high, low, 1e-6);
        devices::Inductor inductor(1, "L1", high, low, 1e-3);
        capacitor.set_initial_condition(2.0);
        inductor.set_initial_condition(0.5);
        auto check = [&](devices::Device& device) {
            ASSERT_TRUE(device.rhs_rows_covered_by_matrix());
            device.apply_initial_condition();
            MNASystem mna;
            mna.resize(high, 0);
            device.stamp_transient(mna, x, 1e-6, IntegrationMethod::BACKWARD_EULER);
            ASSERT_NE(mna.b[high - 1], 0.0);
            if (low != NODE_GND) EXPECT_EQ(mna.b[low - 1], -mna.b[high - 1]);
            for (std::size_t i = 0; i < mna.b.size(); ++i) {
                if (mna.b[i] != 0.0) {
                    EXPECT_NE(std::find(mna.G.rows.begin(), mna.G.rows.end(), i), mna.G.rows.end());
                }
            }
        };
        check(capacitor);
        check(inductor);
    }
}

// KCL can skip the full RHS only when every channel, junction and history
// current lands on a row already visited by the same device's matrix stamp.
TEST(KirchhoffCurrentLaw, SemiconductorTerminalCurrentsHaveMatrixRows) {
    const int terminals[][4] = {
        {1, 2, 3, 4}, {0, 2, 3, 4}, {1, 0, 3, 4}, {1, 2, 0, 0}, {0, 2, 0, 0},
        {1, 0, 0, 0}, {0, 0, 3, 0}, {0, 0, 0, 4}, {1, 2, 1, 0}, {1, 1, 3, 3},
        {1, 3, 3, 1}, {0, 0, 0, 0}
    };
    for (const auto& [d, g, s, b] : terminals) {
        const auto netlist = fmt::format(
            "terminal rows\nD1 {0} {2} dm\nQ1 {0} {1} {2} qn\nQ2 {0} {1} {2} qp\n"
            "J1 {0} {1} {2} jn\nJ2 {0} {1} {2} jp\nZ1 {0} {1} {2} zn\nZ2 {0} {1} {2} zp\n"
            "M1 {0} {1} {2} {3} mn\nM2 {0} {1} {2} {3} mp\n"
            "M3 {0} {1} {2} {3} m3n\nM4 {0} {1} {2} {3} m3p\n"
            ".model dm D(cjo=2p)\n.model qn NPN(cje=2p cjc=3p)\n.model qp PNP(cje=2p cjc=3p)\n"
            ".model jn NJF(cgs=2p cgd=3p)\n.model jp PJF(cgs=2p cgd=3p)\n"
            ".model zn NMF(cgs=2p cgd=3p cds=4p)\n.model zp PMF(cgs=2p cgd=3p cds=4p)\n"
            ".model mn NMOS(cgso=200n cgdo=300n cgbo=1u)\n.model mp PMOS(cgso=200n cgdo=300n cgbo=1u)\n"
            ".model m3n NMOS(level=3 cgso=200n cgdo=300n cgbo=1u)\n"
            ".model m3p PMOS(level=3 cgso=200n cgdo=300n cgbo=1u)\n.end\n", d, g, s, b);
        auto parsed = parser::NetlistParser().parse_string(netlist);
        const auto count = parsed.circuit->num_nodes() - 1;
        DenseVector accepted(count + 1), bias(count);
        for (std::size_t i = 0; i < count; ++i) {
            accepted[i + 1] = .03 * (i + 1);
            bias[i] = -.02 * (i + 1);
        }
        for (const auto& device : parsed.circuit->get_devices()) {
            SCOPED_TRACE(fmt::format("{}: {} {} {} {}", device->name(), d, g, s, b));
            ASSERT_TRUE(device->rhs_rows_covered_by_matrix());
            device->accept_solution(accepted);
            MNASystem dc, transient;
            dc.resize(count, 0);
            transient.resize(count, 0);
            device->stamp_gmin(dc, bias);
            device->stamp_dc_nonlinear(dc, bias);
            device->stamp_transient(transient, bias, 1e-9, IntegrationMethod::TRAPEZOIDAL);
            if (d == 1 && g == 2 && s == 3 && b == 4) EXPECT_NE(dc.b, transient.b);
            for (const auto* stamp : {&dc, &transient}) {
                for (std::size_t row = 0; row < count; ++row) {
                    if (stamp->b[row] != 0) {
                        EXPECT_NE(std::find(stamp->G.rows.begin(), stamp->G.rows.end(), row), stamp->G.rows.end());
                    }
                }
            }
        }
    }
}

// KCL reads only the rows that a device names. Every row a stamp writes on the
// right-hand side must therefore be one of them.
TEST(KirchhoffCurrentLaw, DevicesNameEveryRowTheyWrite) {
    auto parsed = parser::NetlistParser().parse_string(
        "named rows\nR0 9 0 1k\n"
        "M1 1 2 3 4 b3n w=2u l=0.2u\nM2 1 2 3 4 b3p w=2u l=0.2u\n"
        "M3 1 2 3 4 b4n w=2u l=0.2u\nM4 1 2 3 4 b4p w=2u l=0.2u\nM5 1 2 3 4 b4r w=2u l=0.2u\n"
        ".model b3n NMOS(level=8 cgso=2e-10 cgdo=2e-10)\n.model b3p PMOS(level=8 cgso=2e-10 cgdo=2e-10)\n"
        ".model b4n NMOS(level=14 cgso=2e-10 cgdo=2e-10)\n.model b4p PMOS(level=14 cgso=2e-10 cgdo=2e-10)\n"
        ".model b4r NMOS(level=14 rgatemod=1 rshg=10 igcmod=1 igbmod=1)\n.end\n");
    ASSERT_EQ(parsed.circuit->num_nodes(), 7u);  // ground, the five nodes above and the gate electrode of M5
    std::vector<const devices::Device*> tested;
    for (const auto& device : parsed.circuit->get_devices()) tested.push_back(device.get());
    const devices::VDMOS_N vdmos(99, "VDMOS", 1, 2, 3);
    const devices::GaN_HEMT_N gan(100, "GAN", 1, 2, 3);
    const devices::MOSFET_SiC_N sic(101, "SIC", 1, 2, 3);
    const devices::IGBT_N igbt(102, "IGBT", 1, 2, 3);
    const devices::SCR_N scr(103, "SCR", 1, 2, 3, 10.0);  // breaks over at 10 V, and so conducts below
    const devices::TRIAC triac(104, "TRIAC", 1, 2, 3);
    tested.insert(tested.end(), {&vdmos, &gan, &sic, &igbt, &scr, &triac});

    std::size_t named = 0;
    for (const auto* device : tested) {
        SCOPED_TRACE(device->name());
        const auto nodes = device->rhs_only_nodes();
        if (nodes.empty()) continue;
        ++named;
        bool dc_written = false, transient_written = false;
        for (const DenseVector& bias : {DenseVector{1.2, 0.9, 0.1, -0.1, 1.0, 0.8}, {12.0, 0.9, 0.1, -0.1, 1.0, 0.8},
                                        {12.0, 9.0, 0.1, -0.1, 1.0, 0.8}, {-1.2, -0.9, -0.1, 0.1, 1.0, 0.8},
                                        {-12.0, 9.0, -0.1, 0.1, 1.0, 0.8}}) {
            MNASystem dc, transient;
            dc.resize(bias.size(), 0);
            transient.resize(bias.size(), 0);
            device->stamp_gmin(dc, bias);
            device->stamp_dc_nonlinear(dc, bias);
            device->stamp_transient(transient, bias, 1e-9, IntegrationMethod::BACKWARD_EULER);
            for (const auto& [stamp, written] : {std::pair{&dc, &dc_written}, {&transient, &transient_written}}) {
                for (std::size_t row = 0; row < bias.size(); ++row) {
                    if (stamp->b[row] == 0.0) continue;
                    *written = true;
                    EXPECT_NE(std::ranges::find(nodes, row + 1), nodes.end()) << "row " << row;
                }
            }
        }
        EXPECT_TRUE(dc_written);
        EXPECT_TRUE(transient_written);
    }
    EXPECT_EQ(named, 11u);
}

// A branch residual and current sources on either side of an empty block
// of node equations must all contribute to the same convergence check.
TEST(KirchhoffCurrentLaw, ChecksIndependentCurrentSourcesAtTheirTerminals) {
    constexpr NodeId high = 131;
    const DenseVector x(high + 1, 0.0);
    for (NodeId low : {NODE_GND, NodeId{2}, high}) {
        devices::CurrentSource source(0, "I1", low, high, 2e-3);
        ASSERT_EQ(source.rhs_only_nodes().size(), 2u);
        KclResidual check(x, high, 1);
        check.add_device(source, [&](MNASystem& mna) { source.stamp_dc_linear(mna, x); });
        EXPECT_EQ(check.holds(0, 1e-12, 1e-6), low == high);
        source.set_dc_value(-2e-3);
        check.add_device(source, [&](MNASystem& mna) {
            source.stamp_transient(mna, x, 1e-6, IntegrationMethod::BACKWARD_EULER);
        });
        EXPECT_TRUE(check.holds(0, 1e-12, 1e-6));
        check.add([](MNASystem& mna) { mna.b.back() = 1e-3; });
        EXPECT_FALSE(check.holds(0, 1e-12, 1e-6));
    }
}

TEST(KirchhoffCurrentLaw, VoltageSourceBranchIsCheckedWithBothPinsGrounded) {
    const DenseVector x(2, 0.0);
    for (NodeId n : {NODE_GND, NodeId{1}}) {
        devices::VoltageSource source(0, "V1", n, NODE_GND, 1.0);
        source.set_branch_id(0);
        EXPECT_EQ(source.rhs_rows_covered_by_matrix(), n != NODE_GND);
        KclResidual check(x, 1, 1);
        check.add_device(source, [&](MNASystem& mna) { source.stamp_dc_linear(mna, x); });
        EXPECT_FALSE(check.holds(0, 1e-12, 1e-6));
    }
}

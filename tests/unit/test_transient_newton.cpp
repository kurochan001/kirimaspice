// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The Newton iterations of a transient step (TransientSolver::solve_timestep):
// where they start, when they end, and the system that the check of
// Kirchhoff's current law leaves for the next one (KclResidual::take_system).

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "../../src/solvers/kcl_residual.hpp"
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

using namespace kirimaspice;

namespace {

/// @param scale Of the tolerances of the transient alone
solvers::TransientResult run(const std::string& netlist, Real scale = 1.0) {
    auto parsed = parser::NetlistParser().parse_string("t\n" + netlist + ".end\n");
    auto& tran = parsed.config.transient;
    tran.reltol *= scale;
    tran.vntol *= scale;
    tran.abstol *= scale;
    return solvers::TransientSolver(*parsed.circuit, parsed.config).solve(tran.start_time, tran.end_time, tran.max_step);
}

const char* const kTight = ".options reltol=1e-10 vntol=1e-13 abstol=1e-16\n";

// Nonlinear circuits with smooth waveforms. The level is the largest voltage
// at a node that moves, which its tolerance is relative to.
struct Circuit {
    const char* name;
    const char* netlist;
    Real level;
};
const Circuit kCircuits[] = {
    {"clipper", "V1 in 0 SIN(0 2 1meg)\nR1 in out 1k\nD1 out 0 d\nC1 out 0 20p\n.model d d(is=1e-14 cjo=2p tt=1n)\n"
                ".tran 1n 3u\n", 1.0},
    {"amplifier", "VCC cc 0 5\nV1 in 0 SIN(0.7 5m 1meg)\nR1 in b 1k\nRC cc c 2k\nQ1 c b 0 q\n"
                  ".model q npn(is=1e-15 bf=100 cje=1p cjc=1p tf=0.1n)\n.tran 1n 3u\n", 5.0},
    {"inverter", "VDD dd 0 1.8\nV1 in 0 SIN(0.9 0.9 100meg)\nM1 out in dd dd p W=2u L=0.18u\nM2 out in 0 0 n W=1u L=0.18u\n"
                 "C1 out 0 10f\n.model n nmos level=14 vth0=0.4\n.model p pmos level=14 vth0=-0.4\n.tran 10p 30n\n", 1.8},
};
// The gate charge of a MESFET splits into two branches whose slopes leave out
// how each depends on the other's voltage, so its iterations gain only a
// digit or two each, and what is left adds up in the charge
const Circuit kGate = {
    "gate", "V1 in 0 PULSE(0 1 0.2n 0.1n 0.1n 1 2)\nR1 in g 1k\nZ1 0 g 0 m\n"
            ".model m nmf(is=0 beta=0.1 lambda=0.05 vto=-1000 pb=1e9 cgs=1p cgd=0.5p cds=0.1p)\n"
            ".options method=trap\n.tran 0.1n 10n\n", 1.0};

}  // namespace

// One iteration solves a linear circuit, and the check at its solution shows
// that: ITL4=1 is enough. Backward Euler's points follow from each other.
TEST(TransientNewton, ALinearCircuitTakesOneIteration) {
    for (const std::string method : {"be", "trap", "gear2", "tr-bdf2"}) {
        for (const std::string step : {"", "adaptive_step=1"}) {
            const auto result = run("V1 in 0 PULSE(0 1 1u 0.1u 0.1u 5u 20u)\nR1 in a 1k\nL1 a out 10u\nC1 out 0 1n\n"
                                    ".options itl4=1 method=" + method + " " + step + "\n.tran 0.1u 20u\n");
            EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS) << method << step;
        }
    }
    const auto result = run("V1 in 0 1\nR1 in out 1k\nC1 out 0 1n\n.options itl4=1 method=be\n.tran 0.1u 5u uic\n");
    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
    ASSERT_GE(result.timepoints.size(), 50u);
    for (std::size_t i = 1; i < result.timepoints.size(); ++i) {
        const auto& before = result.timepoints[i - 1];
        const auto& now = result.timepoints[i];
        const Real ratio = (now.time - before.time) / 1e-6;
        EXPECT_NEAR(now.node_voltages[1], (before.node_voltages[1] + ratio) / (1.0 + ratio), 1e-12);
    }
}

// The parabola through the last three points is so near the next point of a
// smooth waveform that most steps need one iteration. From the last point
// each needs two at least: one to come near, one to show it.
TEST(TransientNewton, SmoothWaveformsTakeLittleMoreThanOneIteration) {
    for (const auto& circuit : kCircuits) {
        const auto result = run(circuit.netlist);
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS) << circuit.name;
        const Real steps = static_cast<Real>(result.timepoints.size() - 1);
        EXPECT_LT(result.stats.total_iterations / steps, 1.5) << circuit.name;
    }
}

// Each stage of TR-BDF2 starts on the parabola at its own time, so the two of
// a step need little more than two iterations
TEST(TransientNewton, SoDoTheStagesOfTrBdf2) {
    for (const auto& circuit : kCircuits) {
        const auto result = run(std::string(circuit.netlist) + ".options method=tr-bdf2\n");
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS) << circuit.name;
        const Real steps = static_cast<Real>(result.timepoints.size() - 1);
        EXPECT_LT(result.stats.total_iterations / steps, 2.6) << circuit.name;
    }
}

// Most gates of a logic circuit are at rest. The current of their supply is
// then no more than leakage, but it has the rounding of what flows in all
// transistors that are on. No iteration makes that smaller, and none is
// spent on it. Here one chain of eight switches.
TEST(TransientNewton, ACircuitAtRestTakesOneIteration) {
    std::string netlist = "VDD dd 0 1.8\nV1 a0 0 PULSE(0 1.8 0.1n 0.1n 0.1n 1 2)\nV2 b0 0 0\nV3 c0 0 0\nV4 d0 0 0\n"
                          "V5 e0 0 0\nV6 f0 0 0\nV7 g0 0 0\nV8 h0 0 0\n"
                          ".model n nmos level=1 vto=0.5 kp=300u gamma=0.4 tox=4n cgso=2e-10 cgdo=2e-10\n"
                          ".model p pmos level=1 vto=-0.5 kp=80u gamma=0.4 tox=4n cgso=2e-10 cgdo=2e-10\n";
    for (const char chain : std::string("abcdefgh")) {
        for (int k = 0; k < 5; ++k) {
            const std::string in = chain + std::to_string(k), out = chain + std::to_string(k + 1);
            netlist += "MP" + in + " " + out + " " + in + " dd dd p W=4u L=0.18u\nMN" + in + " " + out + " " + in +
                       " 0 0 n W=2u L=0.18u\nC" + in + " " + out + " 0 5f\n";
        }
    }
    for (const std::string method : {"trap", "gear2", "be"}) {
        const auto result = run(netlist + ".options method=" + method + "\n.tran 1p 3n\n");
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS) << method;
        const Real steps = static_cast<Real>(result.timepoints.size() - 1);
        EXPECT_LT(result.stats.total_iterations / steps, 1.4) << method;
    }
}

// The iterations end where the next one would move the solution by 1e-4 of
// the tolerance, so what all steps leave together stays below 1e-3 of it
TEST(TransientNewton, TheErrorOfTheIterationsStaysFarBelowTheTolerance) {
    for (const auto& circuit : {kCircuits[0], kCircuits[1], kCircuits[2], kGate}) {
        const auto result = run(circuit.netlist);
        const auto exact = run(std::string(circuit.netlist) + kTight);
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS) << circuit.name;
        ASSERT_EQ(exact.status, ConvergenceStatus::SUCCESS) << circuit.name;
        ASSERT_EQ(result.timepoints.size(), exact.timepoints.size()) << circuit.name;
        Real worst = 0.0;
        for (std::size_t i = 0; i < exact.timepoints.size(); ++i) {
            for (std::size_t k = 0; k < exact.timepoints[i].node_voltages.size(); ++k) {
                worst = std::max(worst, std::abs(result.timepoints[i].node_voltages[k] -
                                                 exact.timepoints[i].node_voltages[k]));
            }
        }
        EXPECT_LT(worst, 1e-3 * 1e-3 * circuit.level) << circuit.name;  // RELTOL = 1e-3
    }
}

// Tolerances below the rounding of the currents, about 1e-17 A in 10 mA here,
// cannot be met. The iterations end at the rounding instead of going on from
// one last digit to the other and halving the step. The operating point keeps
// tolerances that it can meet: its iterations have no such end.
TEST(TransientNewton, TolerancesBelowRoundingEndAtTheRounding) {
    for (const auto& circuit : kCircuits) {
        const auto result = run(std::string(circuit.netlist) + kTight, 1e-6);
        const auto exact = run(std::string(circuit.netlist) + kTight);
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS) << circuit.name;
        ASSERT_EQ(result.timepoints.size(), exact.timepoints.size()) << circuit.name;
        for (std::size_t i = 0; i < exact.timepoints.size(); ++i) {
            for (std::size_t k = 0; k < exact.timepoints[i].node_voltages.size(); ++k) {
                ASSERT_NEAR(result.timepoints[i].node_voltages[k], exact.timepoints[i].node_voltages[k], 1e-9)
                    << circuit.name << i;
            }
        }
    }
}

// A sum counts as rounding by the conductances of its row and the highest
// voltage: node 2 is at 0 V, but what its device adds up is not that small
TEST(TransientNewton, SumsNoLargerThanRoundingAreDropped) {
    const DenseVector x{1.0, 0.0};
    const auto residual_with = [&](Real current) {
        solvers::KclResidual residual;
        MNASystem system;
        system.resize(2, 0);
        residual.start(x, std::move(system));
        residual.add([&](MNASystem& mna) {
            mna.G.add_entry(1, 1, 1e-3);
            mna.b[1] = -current;
        });
        return residual;
    };
    auto rounding = residual_with(1e-18);  // 1 mS at 1 V: up to 3.6e-18 A
    EXPECT_NE(rounding.sums()[1], 0.0);
    EXPECT_TRUE(rounding.drop_rounding());
    EXPECT_EQ(rounding.sums()[1], 0.0);
    auto more = residual_with(1e-17);
    EXPECT_FALSE(more.drop_rounding());
    EXPECT_EQ(more.sums()[1], 1e-17);
}

// The entries that a sum keeps are those of one stamp of the whole circuit,
// and what the rows are off by is G x - b of them. The memory of one sum
// serves the next.
TEST(TransientNewton, TheCheckLeavesTheLinearizedCircuit) {
    auto parsed = parser::NetlistParser().parse_string(
        "t\nV1 in 0 1\nI1 0 out 1m\nR1 in out 1k\nC1 out 0 1n\nD1 out x d\nL1 x 0 1u\nB1 0 x I=1m*v(out)^2\n"
        ".model d d(is=1e-14)\n.end\n");
    const auto& circuit = *parsed.circuit;
    const std::uint32_t nodes = circuit.num_nodes() - 1;
    const auto branches = static_cast<std::uint32_t>(circuit.branch_names().size());
    solvers::KclResidual residual;
    MNASystem system;
    system.resize(nodes, branches);
    for (const Real level : {0.1, 0.4}) {
        DenseVector x(nodes + branches);
        for (std::size_t i = 0; i < x.size(); ++i) x[i] = level / static_cast<Real>(i + 1);
        MNASystem whole;
        whole.resize(nodes, branches);
        // The second evaluation of a junction is free of limiting
        for (int time = 0; time < 2; ++time) {
            whole.G.clear();
            whole.b.assign(whole.size(), 0.0);
            for (const auto& device : circuit.get_devices()) {
                device->reset_state();
                device->stamp_transient(whole, x, 1e-9, IntegrationMethod::BACKWARD_EULER);
            }
        }
        residual.start(x, std::move(system));
        for (const auto& device : circuit.get_devices()) {
            device->reset_state();
            residual.add_device(*device, [&](MNASystem& mna) {
                device->stamp_transient(mna, x, 1e-9, IntegrationMethod::BACKWARD_EULER);
            });
        }
        system = residual.take_system();
        EXPECT_EQ(system.G.rows, whole.G.rows);
        EXPECT_EQ(system.G.cols, whole.G.cols);
        EXPECT_EQ(system.G.values, whole.G.values);
        ASSERT_EQ(system.b.size(), whole.b.size());
        DenseVector off(x.size(), 0.0);
        for (std::size_t k = 0; k < whole.G.values.size(); ++k) {
            off[whole.G.rows[k]] += whole.G.values[k] * x[whole.G.cols[k]];
        }
        for (std::size_t i = 0; i < x.size(); ++i) {
            EXPECT_DOUBLE_EQ(system.b[i], whole.b[i]) << i;
            EXPECT_NEAR(residual.sums()[i], off[i] - whole.b[i], 1e-12) << i;
        }
        EXPECT_FALSE(residual.holds(1e-3, 1e-12, 1e-6));
    }
}

// The linear devices together (LinearStamps) are what they are one by one, in
// the system of a step, whatever the steps before it were, and in the check of
// Kirchhoff's current law
TEST(TransientNewton, TheLinearDevicesTogetherAreTheSameAsOneByOne) {
    auto parsed = parser::NetlistParser().parse_string(
        "t\nV1 in 0 SIN(0 1 100meg)\nI1 0 out SIN(0 1m 200meg)\nR1 in out 1k\nC1 out 0 1p\nC2 in out 2p\nD1 out x d\n"
        "L1 x 0 1u\nL2 y 0 2u\nK1 L1 L2 0.4\nR2 y 0 50\nE1 z 0 out 0 2\nR3 z 0 1k\nG1 0 y in 0 1m\nB1 0 x I=1m*v(out)^2\n"
        ".model d d(is=1e-14)\n.end\n");
    const auto& devices = parsed.circuit->get_devices();
    const std::uint32_t nodes = parsed.circuit->num_nodes() - 1;
    const auto branches = static_cast<std::uint32_t>(parsed.circuit->branch_names().size());

    constexpr Real h = 1e-9, gamma = 0.6;
    const TR_BDF2_Coefficients first{1, gamma, gamma * h, h, 0.0, 0.0, 0.0, 0.0};
    const TR_BDF2_Coefficients second{2, gamma, (1.0 - gamma) * h, h, 1.0, -1.2, 0.2, 0.3};
    const IntegrationStep trapezoidal{h, IntegrationMethod::TRAPEZOIDAL, {}, {}};
    const IntegrationStep longer{2.0 * h, IntegrationMethod::TRAPEZOIDAL, {}, {}};
    const IntegrationStep euler{h, IntegrationMethod::BACKWARD_EULER, {}, {}};
    const IntegrationStep stage_1{gamma * h, IntegrationMethod::TR_BDF2, {}, first};
    const IntegrationStep stage_2{h, IntegrationMethod::TR_BDF2, {}, second};
    // Each step, and whether its matrix is that of the step before
    const std::vector<std::pair<IntegrationStep, bool>> steps{
        {trapezoidal, false}, {trapezoidal, true}, {longer, false}, {longer, true}, {euler, false},
        {stage_1, false}, {stage_2, false}, {stage_1, false}, {stage_2, false}, {stage_2, true}, {trapezoidal, false}};

    solvers::LinearStamps linear(devices);
    solvers::KclResidual together, one_by_one;
    MNASystem system, other;
    system.resize(nodes, branches);
    other.resize(nodes, branches);
    Real time = 0.0;
    for (const auto& [step, same] : steps) {
        SCOPED_TRACE(time);
        time += h;
        DenseVector x(nodes + branches), accepted(x.size() + 1);
        for (std::size_t i = 0; i < x.size(); ++i) x[i] = accepted[i + 1] = 0.3 * std::cos(1e9 * time + static_cast<Real>(i));
        for (const auto& device : devices) device->set_time(time);

        EXPECT_EQ(linear.stamp(system, x, step), same);
        MNASystem fresh;
        fresh.resize(nodes, branches);
        solvers::KclResidual linear_devices(x, nodes, branches);
        for (const auto& device : devices) {
            if (!device->is_linear()) continue;
            solvers::stamp_step(*device, fresh, x, step);
            linear_devices.add_device(*device, [&](MNASystem& mna) { solvers::stamp_step(*device, mna, x, step); });
        }
        EXPECT_EQ(system.G.rows, fresh.G.rows);
        EXPECT_EQ(system.G.cols, fresh.G.cols);
        EXPECT_EQ(system.G.values, fresh.G.values);
        EXPECT_EQ(system.b, fresh.b);

        together.start(x, std::move(system), linear);
        one_by_one.start(x, std::move(other));
        const auto add = [&](solvers::KclResidual& residual, bool is_linear) {
            for (const auto& device : devices) {
                if (device->is_linear() != is_linear) continue;
                if (!is_linear) device->reset_state();
                residual.add_device(*device, [&](MNASystem& mna) { solvers::stamp_step(*device, mna, x, step); });
            }
        };
        add(together, false);
        add(one_by_one, true);
        add(one_by_one, false);
        EXPECT_NE(together.largest_terms(), one_by_one.largest_terms());
        together.count_terms(linear_devices);
        EXPECT_EQ(together.largest_terms(), one_by_one.largest_terms());
        for (std::size_t i = 0; i < x.size(); ++i) {
            EXPECT_NEAR(together.sums()[i], one_by_one.sums()[i], 1e-14 * one_by_one.largest_terms()[i]) << i;
        }
        // The next stamp finds the entries of the other devices behind
        system = together.take_system();
        other = one_by_one.take_system();
        EXPECT_EQ(system.G.rows, other.G.rows);
        EXPECT_EQ(system.G.cols, other.G.cols);
        EXPECT_EQ(system.G.values, other.G.values);
        for (const auto& device : devices) device->accept_solution(accepted);
    }
}

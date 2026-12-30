// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "kirimaspice/devices/thyristor.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"
#include <fmt/format.h>
#include <gtest/gtest.h>

namespace {
using namespace kirimaspice;
using namespace kirimaspice::solvers;

struct Path {
    const char* name;
    int sign;
};
constexpr Path paths[] = {{"S1", 1}, {"Y1", 1}, {"Y1", -1}};

std::string circuit_text(Path path, Real r, const std::string& gate, Real breakover = 3) {
    return fmt::format("holding point\nVS s 0 {}\nR1 s a {}\n{}\n{} a 0 g {}={} IH=10m RON=0.1 VTM=1.5\n",
                       5 * path.sign, r, gate, path.name, path.name[0] == 'S' ? "VBF" : "VBO", breakover);
}

// docs/spec/THYRISTOR.md. H = 1.501 V. The line joining (3 V, 0)
// to (H, 10 mA) has slope -1/149.9 S. The two load lines meet at
// R = (5 - H) / IH = 349.9 ohm.
TEST(Thyristor, HoldingPointAndSmallSignalSlope) {
    for (const auto path : paths) {
        for (Real r : {340.0, 349.899, 349.9, 349.901, 360.0}) {
            SCOPED_TRACE(fmt::format("{} direction {} R={}", path.name, path.sign, r));
            auto deck = parser::NetlistParser().parse_string(circuit_text(path, r, "VG g 0 0") + ".op\n.end\n");
            deck.config.dc.op_fallback = false;
            DCSolver solver(*deck.circuit, deck.config);
            SolverStats stats;
            DenseVector x;
            ASSERT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
            const bool held = r <= 349.9;
            const Real j = held ? 3.5 / (r + 0.1) : 2.0 / (r - 149.9);
            const auto row = deck.circuit->get_node_id("a") - 1;
            EXPECT_NEAR(x[row], path.sign * (5 - r * j), 1e-11);
            ASSERT_TRUE(solver.get_branch_current("VS"));
            EXPECT_NEAR(*solver.get_branch_current("VS"), -path.sign * j, 1e-13);

            const auto* device = dynamic_cast<const devices::Thyristor*>(deck.circuit->get_device(path.name).get());
            ASSERT_NE(device, nullptr);
            EXPECT_EQ(device->is_latched(), held);
            ComplexMNASystem ac;
            ac.resize(3, 2);
            device->stamp_ac(ac, 1.0, x);
            Complex slope{};
            for (std::size_t k = 0; k < ac.Y.nnz(); ++k) {
                if (ac.Y.rows[k] == row && ac.Y.cols[k] == row) slope += ac.Y.values[k];
            }
            EXPECT_NEAR(slope.real(), held ? 10.0 : -1.0 / 149.9, 1e-13);
            EXPECT_EQ(slope.imag(), 0.0);
            EXPECT_EQ(device->get_noise_sources(x, 1.0).size(), held ? 1u : 0u);
        }
    }
}

// Sweep across both endpoints of the transition, then back through
// zero to exercise turn-off and the opposite direction of a TRIAC.
TEST(Thyristor, SweepThroughBreakoverAndReversal) {
    for (const auto path : paths) {
        auto deck = parser::NetlistParser().parse_string(circuit_text(path, 360, "VG g 0 0") + ".end\n");
        DCSolver solver(*deck.circuit, deck.config);
        DCSweepConfig sweep;
        sweep.source_name = "VS";
        sweep.sweep_type = StepType::LIST;
        for (const Real v : {2.9, 3., 3.1, 5.101, 6., 5., 0., -5., -6., 6.}) {
            sweep.list_values.push_back(path.sign * v);
        }
        DCSweepResult result;
        ASSERT_EQ(solver.solve_sweep(sweep, result), ConvergenceStatus::SUCCESS);
        ASSERT_EQ(result.points.size(), sweep.list_values.size());
        for (const auto& point : result.points) {
            SCOPED_TRACE(fmt::format("{} at {} V", path.name, point.sweep_value));
            ASSERT_EQ(point.status, ConvergenceStatus::SUCCESS);
            const Real v = point.sweep_value;
            const Real u = std::abs(v);
            Real current = 0;
            if (u >= 3 && (v > 0 || path.name[0] == 'Y')) {
                current = std::copysign(u >= 5.101 ? (u - 1.5) / 360.1 : (u - 3) / 210.1, v);
            }
            EXPECT_NEAR(point.branch_currents.at(0), -current, 1e-12);
        }
    }
}

TEST(Thyristor, GateThresholdIncludesEquality) {
    for (const auto path : paths) {
        for (const int gate_sign : {1, -1}) {
            const bool scr = path.name[0] == 'S';
            const Real gate = gate_sign * (scr ? 1.0 : 3.0);
            auto deck = parser::NetlistParser().parse_string(
                circuit_text(path, 100, fmt::format("VG g 0 {}", gate), 400) + ".op\n.end\n");
            DCSolver solver(*deck.circuit, deck.config);
            SolverStats stats;
            DenseVector x;
            ASSERT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
            const Real expected = scr && gate_sign < 0 ? 0.0 : -path.sign * 3.5 / 100.1;
            EXPECT_NEAR(solver.get_branch_current("VS").value(), expected, 1e-12);
        }
    }
}

// At Newton's initial guess the gate source has a 4 V intercept and
// zero derivative. At the solution V(c) = 1 V, so the gate is at 0 V.
TEST(Thyristor, IntermediateGatePulseCannotSetLatch) {
    for (const auto path : paths) {
        const auto text = circuit_text(path, 100, "VC c 0 1\nBG g 0 V={4*(1-V(c)*V(c))}", 400);
        auto deck = parser::NetlistParser().parse_string(text + ".op\n.end\n");
        DCSolver solver(*deck.circuit, deck.config);
        SolverStats stats;
        DenseVector x;
        ASSERT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
        EXPECT_NEAR(x[deck.circuit->get_node_id("g") - 1], 0, 1e-12);
        EXPECT_NEAR(x[deck.circuit->get_node_id("a") - 1], path.sign * 5, 1e-12);
    }
}

class Retry : public TransientMonitor {
public:
    explicit Retry(const devices::Thyristor& device) : device_(device) {}
    void accepted(const TimePoint&, bool, TransientSolver&) override {}
    bool retry(Real, const std::vector<std::string>&, TransientSolver& solver) override {
        if (retried) return false;
        EXPECT_FALSE(device_.is_latched());
        retried = true;
        auto settings = solver.settings();
        settings.max_iterations = 20;
        solver.change({settings});
        return true;
    }
    bool retried = false;
private:
    const devices::Thyristor& device_;
};

// ITL4=1 prevents a second solve after the gate fires. Repeat the failed
// step with the usual limit and compare at the same times with smaller
// steps. Above IH the device stays on when the gate pulse ends.
TEST(Thyristor, RejectedStepRestoresLatchBeforeRetry) {
    for (const auto path : paths) {
        for (Real r : {100., 360.}) {
            SCOPED_TRACE(fmt::format("{} direction {} R={}", path.name, path.sign, r));
            const auto text = circuit_text(path, r, "VG g 0 PWL(0 0 1u 4 2u 4 3u 0 4u 0)", 400)
                            + ".tran 1u 4u\n.end\n";
            auto deck = parser::NetlistParser().parse_string(text);
            auto* device = dynamic_cast<devices::Thyristor*>(deck.circuit->get_device(path.name).get());
            ASSERT_NE(device, nullptr);
            deck.config.transient.max_iterations = 1;
            deck.config.transient.min_step = 1e-6;
            TransientSolver solver(*deck.circuit, deck.config);
            Retry retry(*device);
            const auto result = solver.solve(0, 4e-6, 1e-6, &retry);
            ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
            ASSERT_TRUE(retry.retried);
            EXPECT_EQ(device->is_latched(), r == 100);
            auto other = parser::NetlistParser().parse_string(text);
            TransientSolver fine(*other.circuit, other.config);
            const auto reference = fine.solve(0, 4e-6, 0.25e-6);
            ASSERT_EQ(reference.status, ConvergenceStatus::SUCCESS);
            const auto row = deck.circuit->get_node_id("a") - 1;
            ASSERT_EQ(result.timepoints.size(), 5u);
            ASSERT_EQ(reference.timepoints.size(), 17u);
            for (std::size_t i = 0; i < result.timepoints.size(); ++i) {
                const auto& point = result.timepoints[i];
                const auto& ref = reference.timepoints[4 * i];
                EXPECT_NEAR(point.time, ref.time, 1e-18);
                EXPECT_NEAR(point.node_voltages[row], ref.node_voltages[row], 1e-10);
                const bool on = i != 0 && (i <= 2 || r == 100);
                const Real v = on ? 1.5 + 0.1 * 3.5 / (r + 0.1) : 5.0;
                EXPECT_NEAR(point.node_voltages[row], path.sign * v, 1e-10);
            }
        }
    }
}
}  // namespace

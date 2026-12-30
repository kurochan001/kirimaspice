// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "kirimaspice/devices/inductor.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/periodic_solver.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace {
using namespace kirimaspice;
using namespace kirimaspice::solvers;

constexpr auto rc = R"(Square wave
V1 in 0 PULSE(0 1 0 0 0 50u 100u)
R1 in out 1k
C1 out 0 1u
.end
)";

// docs/spec/PSS.md. The step response multiplies distance to the
// equilibrium by 1/(1+h/tau) at each step. Both time constants are 1 ms.
TEST(DrivenPeriodic, SquareWaveCapacitorVoltage) {
    auto input = parser::NetlistParser().parse_string(rc);
    PeriodicSolver solver(*input.circuit, input.config);
    const auto row = input.circuit->get_node_id("out") - 1;
    Real previous = 1;
    for (const auto count : {50u, 100u}) {
        const Real h = 50e-6 / count;
        const auto result = solver.solve({100e-6, h});
        ASSERT_EQ(result.status, PeriodicStatus::success) << result.diagnostic;
        EXPECT_LE(result.residual_ratio, 1);
        EXPECT_GT(result.corrections, 0u);
        EXPECT_GE(result.period_evaluations, 3u);
        EXPECT_GT(result.accepted_steps, count * 2);
        EXPECT_GT(result.transient_iterations, 0u);
        ASSERT_EQ(result.timepoints.size(), count * 2 + 1);
        const Real b = std::pow(1 + h / 1e-3, -static_cast<Real>(count));
        const Real low = b / (1 + b);
        const Real high = 1 / (1 + b);
        const auto& points = result.timepoints;
        EXPECT_DOUBLE_EQ(points.front().time, 0);
        EXPECT_NEAR(points[count].time, 50e-6, 1e-17);
        EXPECT_DOUBLE_EQ(points.back().time, 100e-6);
        EXPECT_NEAR(points.front().node_voltages[row], low, 1e-8);
        EXPECT_NEAR(points[count].node_voltages[row], high, 1e-8);
        EXPECT_NEAR(points.back().node_voltages[row], low, 1e-8);
        const Real exact = 1 / (1 + std::exp(-50e-6 / 1e-3));
        const auto error = std::abs(points[count].node_voltages[row] - exact);
        EXPECT_LT(error, previous);
        previous = error;
    }
}

TEST(DrivenPeriodic, SquareWaveInductorCurrent) {
    auto input = parser::NetlistParser().parse_string(R"(Series RL
V1 in 0 PULSE(0 1 0 0 0 50u 100u)
R1 in out 1k
L1 out 0 1
.end
)");
    auto result = PeriodicSolver(*input.circuit, input.config).solve({100e-6, 1e-6});
    ASSERT_EQ(result.status, PeriodicStatus::success) << result.diagnostic;
    ASSERT_EQ(result.inductor_names.size(), 1u);
    ASSERT_EQ(result.inductor_currents.size(), 101u);
    ASSERT_EQ(result.inductor_currents.size(), result.timepoints.size());
    const Real b = std::pow(1.001, -50.0);
    EXPECT_NEAR(result.inductor_currents.front().at(0), 1e-3 * b / (1 + b), 1e-11);
    EXPECT_NEAR(result.inductor_currents[50].at(0), 1e-3 / (1 + b), 1e-11);
    EXPECT_NEAR(result.inductor_currents.back().at(0), 1e-3 * b / (1 + b), 1e-11);
}

TEST(DrivenPeriodic, NoWaveformOnFailureAndRepeatableAfterFailure) {
    auto input = parser::NetlistParser().parse_string(rc);
    PeriodicSolver solver(*input.circuit, input.config);
    for (const Real period : {0.0, -1e-3, std::numeric_limits<Real>::infinity()}) {
        const auto result = solver.solve({period, 1e-6});
        EXPECT_EQ(result.status, PeriodicStatus::invalid_input);
        EXPECT_TRUE(result.timepoints.empty());
    }
    EXPECT_EQ(solver.solve({100e-6, 0}).status, PeriodicStatus::invalid_input);
    EXPECT_EQ(solver.solve({100e-6, 1e-6, -1}).status, PeriodicStatus::invalid_input);
    EXPECT_EQ(solver.solve({150e-6, 1e-6}).status, PeriodicStatus::unsupported);
    PeriodicOptions options{100e-6, 1e-6};
    options.max_corrections = 0;
    const auto failed = solver.solve(options);
    EXPECT_EQ(failed.status, PeriodicStatus::correction_limit);
    EXPECT_TRUE(failed.timepoints.empty());
    EXPECT_TRUE(failed.inductor_currents.empty());
    EXPECT_FALSE(failed.diagnostic.empty());
    EXPECT_EQ(solver.solve({100e-6, 1e-6}).status, PeriodicStatus::success);
}

TEST(DrivenPeriodic, RefusesNonperiodicSourcesAndUnsupportedDevices) {
    for (const std::string source : {"1", "PWL(0 0 10u 1)", "SIN(0 1 10k 0 1)", "PULSE(0 1 0 0 0 50u 100u 2)"}) {
        const auto input = parser::NetlistParser().parse_string("Drive\nV1 n 0 " + source + "\nR1 n 0 1k\n.end\n");
        const auto result = PeriodicSolver(*input.circuit, input.config).solve({100e-6, 1e-6});
        EXPECT_EQ(result.status, PeriodicStatus::unsupported) << source;
        EXPECT_TRUE(result.timepoints.empty());
    }
    auto input = parser::NetlistParser().parse_string(
        "Latch\nV1 n 0 SIN(0 1 10k)\nR1 n out 1k\nS1 out 0 0 VBF=3\n.end\n");
    const auto result = PeriodicSolver(*input.circuit, input.config).solve({100e-6, 1e-6});
    EXPECT_EQ(result.status, PeriodicStatus::unsupported);
    EXPECT_TRUE(result.timepoints.empty());
    EXPECT_EQ(result.period_evaluations, 0u);
}
TEST(DrivenPeriodic, InductorHistorySurvivesFailureAndSuccess) {
    auto input = parser::NetlistParser().parse_string(
        "History\nV1 in 0 SIN(0 1 10k)\nR1 in out 1k\nL1 out 0 1\n.end\n");
    auto* coil = dynamic_cast<devices::Inductor*>(input.circuit->get_device("L1").get());
    ASSERT_NE(coil, nullptr);
    coil->add_current_delta(0.25);
    const Real flux = coil->get_flux();
    PeriodicOptions request{100e-6, 1e-6};
    input.config.transient.max_timesteps = 1;
    const auto failed = PeriodicSolver(*input.circuit, input.config).solve(request);
    EXPECT_EQ(failed.status, PeriodicStatus::transient_failure);
    EXPECT_TRUE(failed.timepoints.empty());
    EXPECT_DOUBLE_EQ(coil->current_prev(), 0.25);
    EXPECT_DOUBLE_EQ(coil->get_flux(), flux);
    input.config.transient.max_timesteps.reset();
    const auto solved = PeriodicSolver(*input.circuit, input.config).solve(request);
    EXPECT_EQ(solved.status, PeriodicStatus::success) << solved.diagnostic;
    EXPECT_DOUBLE_EQ(coil->current_prev(), 0.25);
    EXPECT_DOUBLE_EQ(coil->get_flux(), flux);
}

class MeasureBuck final : public TransientMonitor {
public:
    MeasureBuck(const devices::Inductor& coil, std::size_t output, Real start)
        : coil_(coil), output_(output), start_(start) {}
    void accepted(const TimePoint& point, bool, TransientSolver&) override {
        record(point, coil_.current_prev());
    }

    void record(const TimePoint& point, Real current) {
        const Real time = point.time;
        const Real voltage = point.node_voltages.at(output_);
        if (time > start_ && time > last_) {
            // Clip the first interval of the reference run at the phase
            // boundary, even if an adaptive step straddles it.
            const Real begin = std::max(last_, start_);
            const Real fraction = (begin - last_) / (time - last_);
            area += 0.5 * (time - begin) * (std::lerp(voltage_, voltage, fraction) + voltage);
            const Real first = std::lerp(current_, current, fraction);
            low = std::min({low, first, current});
            high = std::max({high, first, current});
        }
        last_ = time;
        voltage_ = voltage;
        current_ = current;
    }

    Real area = 0;
    Real low = std::numeric_limits<Real>::infinity();
    Real high = -std::numeric_limits<Real>::infinity();

private:
    const devices::Inductor& coil_;
    std::size_t output_;
    Real start_, last_ = 0, voltage_ = 0, current_ = 0;
};

// The last of 200 adaptive periods and the verified shooting period
// have the same phase. Compare means by time, independent of sample count.
TEST(DrivenPeriodic, BuckAgainstLongTransient) {
    auto input = parser::NetlistParser().parse_file(std::string(KIRIMASPICE_SOURCE_DIR) + "/examples/buck_converter.sp");
    auto& circuit = *input.circuit;
    circuit.expand_all_subcircuits();
    constexpr Real period = 10e-6;
    constexpr Real stop = 200 * period;
    const auto out = circuit.get_node_id("out") - 1;
    const auto* coil = dynamic_cast<const devices::Inductor*>(circuit.get_device("L1").get());
    ASSERT_NE(coil, nullptr);
    MeasureBuck reference(*coil, out, stop - period);
    const auto run = TransientSolver(circuit, input.config).solve(0, stop, 20e-9, &reference);
    ASSERT_EQ(run.status, ConvergenceStatus::SUCCESS);
    const auto result = PeriodicSolver(circuit, input.config).solve({period, 10e-9});
    ASSERT_EQ(result.status, PeriodicStatus::success) << result.diagnostic;
    ASSERT_EQ(result.inductor_currents.size(), result.timepoints.size());
    ASSERT_EQ(result.inductor_names.size(), 1u);
    MeasureBuck verified(*coil, out, 0);
    for (std::size_t i = 0; i < result.timepoints.size(); ++i)
        verified.record(result.timepoints[i], result.inductor_currents[i].at(0));
    const Real mean = reference.area / period;
    const Real ripple = reference.high - reference.low;
    ASSERT_GT(mean, 0);
    ASSERT_GT(ripple, 0);
    EXPECT_NEAR(verified.area / period, mean, 0.001 * mean);
    EXPECT_NEAR(verified.high - verified.low, ripple, 0.005 * ripple);
}
}  // namespace

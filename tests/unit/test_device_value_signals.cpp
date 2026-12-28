// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Operating values of devices as outputs, @M1[gm] (CircuitGraph::device_values),
// against the equations of the models

#include <gtest/gtest.h>

#include <cmath>
#include <string>

#include "kirimaspice/measure/analysis_measures.hpp"
#include "kirimaspice/output/saved_signals.hpp"
#include "kirimaspice/output/signal_names.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/output_signal.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

namespace kirimaspice {
namespace {

parser::NetlistParseResult read(const std::string& lines) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string("title\n" + lines + ".end\n");
    parsed.circuit->expand_all_subcircuits();
    return parsed;
}

DCSweepResult sweep(const parser::NetlistParseResult& parsed) {
    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    DCSweepResult result;
    EXPECT_EQ(solver.solve_sweep(parsed.config.dc_sweep, result), ConvergenceStatus::SUCCESS);
    return result;
}

constexpr const char* kMosfet = ".model n1 nmos(level=1 vto=0.5 kp=100u)\n";

// In saturation gm = KP W/L (VGS - VTO), and gm/id = 2/(VGS - VTO)
TEST(DeviceValueSignals, TransconductanceInASweep) {
    const auto parsed = read(std::string("VD d 0 3\nVG g 0 1\nM1 d g 0 0 n1 W=10u L=1u\n") + kMosfet +
                             ".dc VG 0.75 2 0.25\n.print dc @m1[gm] par('@m1[gm]/@m1[id]')\n");
    const auto result = sweep(parsed);
    const auto gm = solvers::waveform_signal(*parsed.circuit, "@M1[GM]");
    ASSERT_TRUE(gm);
    ASSERT_EQ(parsed.config.output.print_dc_signals.size(), 2u);
    solvers::WaveformExpression ratio("@m1[gm]/i(M1:d)", *parsed.circuit, {}, {});
    ASSERT_EQ(result.points.size(), 6u);
    for (const auto& point : result.points) {
        const Real overdrive = point.sweep_value - 0.5;
        EXPECT_NEAR(gm->value_at(point), 1e-3 * overdrive, 1e-12);
        EXPECT_NEAR(ratio.value_at(point), 2.0 / overdrive, 1e-5 / overdrive);
    }
}

// In a function the bracket behind the value is that of the function, however v() stands
TEST(DeviceValueSignals, InsideAFunction) {
    const auto parsed = read("V1 a 0 1\nR1 a b 1k\nD1 b 0 dd\n.model dd d(is=1f)\n.dc V1 1 2 1\n.print dc @d1[gd]\n");
    const auto result = sweep(parsed);
    const auto gd = solvers::waveform_signal(*parsed.circuit, "@d1[gd]");
    ASSERT_TRUE(gd);
    for (const std::string text : {"abs(@d1[gd])", "abs( @d1[gd] )", "abs(v(@d1[gd]))", "max(@d1[gd],v( @d1[gd] ))",
                                   "(@d1[gd])", "sqrt(@d1[gd]*@d1[gd])", "abs(-@d1[gd])"}) {
        solvers::WaveformExpression expression(text, *parsed.circuit, {}, {});
        for (const auto& point : result.points) {
            EXPECT_DOUBLE_EQ(expression.value_at(point), gd->value_at(point)) << text;
        }
    }
}

// Each point of a sweep of the temperature has the values of its own
// temperature, though the devices go back to that of the netlist after it: a
// diode with a current I has gd = I/(n Vt)
TEST(DeviceValueSignals, TemperatureOfEachPoint) {
    const auto parsed = read("I1 0 a 1m\nD1 a 0 dd\n.model dd d(is=1f)\n.options reltol=1n\n"
                             ".dc temp -40 120 40\n.print dc @d1[gd]\n");
    const auto result = sweep(parsed);
    const auto gd = solvers::waveform_signal(*parsed.circuit, "@d1[gd]");
    ASSERT_TRUE(gd);
    ASSERT_EQ(result.points.size(), 5u);
    for (const auto& point : result.points) {
        const Real thermal = 1.380649e-23 * (point.sweep_value + 273.15) / 1.602176634e-19;
        EXPECT_NEAR(gd->value_at(point) * thermal / 1e-3, 1.0, 1e-6) << point.sweep_value;
    }
}

TEST(DeviceValueSignals, TransientFollowsTheGate) {
    auto parsed = read(std::string("VD d 0 3\nVG g 0 SIN(1.5 0.5 1meg)\nM1 d g 0 0 n1 W=10u L=1u\n") + kMosfet +
                       ".tran 10n 1u\n.print tran @m1[gm]\n.meas tran most max @m1[gm]\n"
                       ".meas tran when when @m1[gm]=1.25m fall=1\n"
                       ".meas tran mean avg par('@m1[gm]*1k')\n");
    solvers::TransientSolver solver(*parsed.circuit, parsed.config);
    const auto result = solver.solve(0.0, 1e-6, 10e-9);
    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
    const auto gm = solvers::waveform_signal(*parsed.circuit, "@M1[gm]");
    const auto gate = solvers::waveform_signal(*parsed.circuit, "v(g)");
    ASSERT_TRUE(gm && gate);
    for (const auto& point : result.timepoints) {
        EXPECT_NEAR(gm->value_at(point), 1e-3 * (gate->value_at(point) - 0.5), 1e-11) << point.time;
    }
    const auto measured = measure::transient_measures(parsed.config.measures, *parsed.circuit, result, {});
    ASSERT_EQ(measured.size(), 3u);
    EXPECT_NEAR(measured[0].value, 1.5e-3, 1e-8);
    // sin = 0.5 falls at 5/12 of the period
    EXPECT_NEAR(measured[1].value, 5e-6 / 12.0, 1e-9);
    EXPECT_NEAR(measured[2].value, 1.0, 1e-3);
}

TEST(DeviceValueSignals, InsideInstances) {
    const auto parsed = read(std::string(".subckt cell d g\nMa d g 0 0 n1 W=10u L=1u\n.ends\n") + kMosfet +
                             "VD d 0 3\nVG g 0 1\nX1 d g cell\nX2 d g cell\n.dc VG 1 1.5 0.5\n"
                             ".print dc @m.x1.ma[gm] @x2.ma[vth]\n.save @x1.ma[gm] v(d)\n");
    const auto result = sweep(parsed);
    const auto gm = solvers::waveform_signal(*parsed.circuit, "@X1.Ma[gm]");
    const auto vth = solvers::waveform_signal(*parsed.circuit, "@X2.Ma[vth]");
    ASSERT_TRUE(gm && vth);
    EXPECT_NEAR(gm->value_at(result.points.back()), 1e-3, 1e-12);
    EXPECT_NEAR(vth->value_at(result.points.back()), 0.5, 1e-12);

    // The files keep only the one that .SAVE names, behind the currents
    const output::SavedSignals saved(parsed.config.output, parsed.circuit->get_node_names(),
                                     parsed.circuit->branch_names(), {}, parsed.circuit->device_value_names());
    ASSERT_EQ(saved.branch_names(), std::vector<std::string>{"@X1.Ma[gm]"});
    const auto kept = saved.apply(result);
    EXPECT_NEAR(kept.points.back().branch_currents.at(0), 1e-3, 1e-12);
    const auto signal = output::branch_signal(saved.branch_names()[0]);
    EXPECT_EQ(signal.name, "@x1.ma[gm]");
    EXPECT_EQ(signal.quantity, "admittance");
    EXPECT_EQ(output::branch_signal("@M1[vth]").name, "v(@m1[vth])");
}

TEST(DeviceValueSignals, NamesNoValue) {
    const auto parsed = read("V1 a 0 1\nR1 a 0 1k\nD1 a 0 dd\n.model dd d(is=1f)\n.op\n"
                             ".print dc @r1[gm] @d1[vth] @d2[gd] @d1[gd]\n");
    for (const char* signal : {"@r1[gm]", "@d1[vth]", "@d2[gd]", "@d1", "@"}) {
        EXPECT_FALSE(solvers::waveform_signal(*parsed.circuit, signal)) << signal;
    }
    EXPECT_TRUE(solvers::waveform_signal(*parsed.circuit, "@d1[gd]"));
    // No input of a small-signal analysis
    EXPECT_FALSE(solvers::output_signal(*parsed.circuit, "@d1[gd]"));
    EXPECT_THROW(solvers::WaveformExpression("@d1[vth]", *parsed.circuit, {}, {}), std::runtime_error);
}

}  // namespace
}  // namespace kirimaspice

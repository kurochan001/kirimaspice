// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The switches S (controlled by a voltage) and W (by a current). The states in
// the DC sweeps are those of ngspice-47 (run 2026-12-24); the voltages follow
// from the divider of the switch's two resistances, and the times of the
// oscillator from the charging and discharging of its capacitor.

#include <gtest/gtest.h>
#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "kirimaspice/devices/switch.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/noise_solver.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

using namespace kirimaspice;
using namespace kirimaspice::solvers;

namespace {

parser::NetlistParseResult parse(const std::string& body) {
    parser::NetlistParser parser;
    auto deck = parser.parse_string("switch\n" + body + ".end\n");
    deck.circuit->expand_all_subcircuits();
    return deck;
}

DCSweepConfig sweep_of(const std::string& source, Real start, Real stop, Real step) {
    DCSweepConfig sweep;
    sweep.source_name = source;
    sweep.start_value = start;
    sweep.stop_value = stop;
    sweep.step_value = step;
    return sweep;
}

// One character for each point: 1 where the switch pulls V(node) below 1 V
std::string states(const parser::NetlistParseResult& deck, const DCSweepConfig& sweep, const std::string& node) {
    DCSolver solver(*deck.circuit, deck.config);
    DCSweepResult result;
    EXPECT_EQ(solver.solve_sweep(sweep, result), ConvergenceStatus::SUCCESS);
    const auto row = deck.circuit->get_node_id(node) - 1;
    std::string on;
    for (const auto& point : result.points) on += point.node_voltages.at(row) < 1.0 ? '1' : '0';
    return on;
}

Real operating_point(const parser::NetlistParseResult& deck, const std::string& node) {
    DCSolver solver(*deck.circuit, deck.config);
    DenseVector solution;
    SolverStats stats;
    EXPECT_EQ(solver.solve(solution, stats), ConvergenceStatus::SUCCESS);
    return solution.at(deck.circuit->get_node_id(node) - 1);
}

const std::string load = "V1 in 0 10\nR1 in out 1k\n";

TEST(Switch, HysteresisInASweepUpAndDown) {
    const auto deck = parse(load +
                            "Vc c 0 0\n"
                            "S1 out 0 c 0 sm\n"
                            ".model sm sw(vt=1 vh=0.25 ron=10 roff=1meg)\n");
    // 0 to 2 V in steps of 0.25 V: on above 1.25 V, off below 0.75 V
    EXPECT_EQ(states(deck, sweep_of("Vc", 0, 2, 0.25), "out"), "000000111");
    EXPECT_EQ(states(deck, sweep_of("Vc", 2, 0, 0.25), "out"), "111111000");
    // The operating point does not begin where the last sweep ended
    deck.circuit->get_device("Vc")->set_parameter("DC", 1.0);
    EXPECT_NEAR(operating_point(deck, "out"), 10.0 * 1e6 / 1.001e6, 1e-6);
}

TEST(Switch, NegativeHysteresisChangesWhereTheControlEntersTheBand) {
    const auto deck = parse(load +
                            "Vc c 0 0\n"
                            "S1 out 0 c 0 sm\n"
                            ".model sm sw(vt=1 vh=-0.25 ron=10 roff=1meg)\n");
    EXPECT_EQ(states(deck, sweep_of("Vc", 0, 2, 0.25), "out"), "000111111");
    EXPECT_EQ(states(deck, sweep_of("Vc", 2, 0, 0.25), "out"), "111000000");
}

TEST(Switch, DefaultsAndTheStateOfTheLine) {
    // RON is 1 ohm, ROFF 1 / GMIN; at the threshold itself the first solution
    // takes the state of the line
    const auto deck = parse("V1 in 0 1\nVc c 0 2\nVd d 0 0\nVe e 0 1\n"
                            "R1 in a 1\nR2 in b 1g\nR3 in on 1\nR4 in off 1\nR5 in plain 1\n"
                            "S1 a 0 c 0 sm\nS2 b 0 d 0 sm\n"
                            "S3 on 0 e 0 sm ON\nS4 off 0 e 0 sm OFF\nS5 plain 0 e 0 sm\n"
                            ".model sm sw(vt=1)\n.options gmin=1e-9\n");
    EXPECT_NEAR(operating_point(deck, "a"), 0.5, 1e-9);
    EXPECT_NEAR(operating_point(deck, "b"), 0.5, 1e-9);
    EXPECT_NEAR(operating_point(deck, "on"), 0.5, 1e-9);
    EXPECT_NEAR(operating_point(deck, "off"), 1.0, 1e-6);
    EXPECT_NEAR(operating_point(deck, "plain"), 1.0, 1e-6);
}

TEST(Switch, ControlledByACurrentInASubcircuit) {
    const auto deck = parse(load +
                            "Ic 0 c 0\n"
                            "X1 out c relay\n"
                            ".subckt relay a coil\n"
                            "Vm coil 0 0\n"
                            "W1 a 0 Vm wm\n"
                            ".ends\n"
                            ".model wm csw(it=1m ih=0.25m ron=10 roff=1meg)\n");
    EXPECT_EQ(states(deck, sweep_of("Ic", 0, 2e-3, 0.25e-3), "out"), "000000111");
    EXPECT_EQ(states(deck, sweep_of("Ic", 2e-3, 0, 0.25e-3), "out"), "111111000");
}

TEST(Switch, RelaxationOscillator) {
    // The capacitor charges to 7 V with the switch open and discharges to 3 V
    // through it
    const std::string body = "V1 in 0 10\nR1 in c 1k\nC1 c 0 1u\nS1 c 0 c 0 sm\n"
                             ".model sm sw(vt=5 vh=2 ron=10 roff=1meg)\n";
    const Real up = 10.0 * 1e6 / 1.001e6, tau_up = 1e-6 * 1e9 / 1.001e6;
    const Real down = 10.0 * 10.0 / 1010.0, tau_down = 1e-6 * 1e4 / 1010.0;
    const Real rise = tau_up * std::log((up - 3.0) / (up - 7.0));
    const Real period = rise + tau_down * std::log((7.0 - down) / (3.0 - down));
    const Real first = tau_up * std::log(up / (up - 5.0));
    struct Run {
        std::string options;
        Real tolerance;
    };
    // The steps end where the switch turns. Fixed steps of 0.5 us follow the
    // discharge, of 9.9 us, less closely than the adaptive ones.
    for (const auto& [options, tolerance] : {Run{"adaptive_step=1", 1e-4}, Run{"adaptive_step=1 method=trap", 1e-4},
                                             Run{"adaptive_step=1 method=tr_bdf2", 1e-4}, Run{"method=gear", 1e-3},
                                             Run{"method=trap", 1e-3}}) {
        SCOPED_TRACE(options);
        const auto deck = parse(body + ".options " + options + "\n.tran 0.5u 10m 0 10u uic\n");
        const auto& t = deck.config.transient;
        TransientSolver solver(*deck.circuit, deck.config);
        const auto result = solver.solve(t.start_time, t.end_time, std::min(t.initial_step, t.max_step));
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
        const auto row = deck.circuit->get_node_id("c") - 1;
        std::vector<Real> rising;
        for (std::size_t i = 1; i < result.timepoints.size(); ++i) {
            const auto& a = result.timepoints[i - 1];
            const auto& b = result.timepoints[i];
            const Real va = a.node_voltages.at(row), vb = b.node_voltages.at(row);
            if (va < 5.0 && vb >= 5.0) rising.push_back(a.time + (b.time - a.time) * (5.0 - va) / (vb - va));
        }
        ASSERT_EQ(rising.size(), 1 + static_cast<std::size_t>((10e-3 - first) / period));
        EXPECT_NEAR(rising.front(), first, 1e-3 * first);
        EXPECT_NEAR((rising.back() - rising.front()) / (rising.size() - 1), period, tolerance * period);
    }
}

TEST(Switch, WithoutHysteresisOnItsOwnControlIsNamed) {
    // On, the switch takes its control below the threshold, and off, above it
    for (const std::string options : {"adaptive_step=1", "method=gear"}) {
        SCOPED_TRACE(options);
        const auto deck = parse("V1 in 0 10\nR1 in c 1k\nC1 c 0 1u\nS1 c 0 c 0 sm\n.model sm sw(vt=5 ron=10)\n"
                                ".tran 1u 2m 0 10u uic\n.options " + options + "\n");
        std::ostringstream log;
        const auto previous = spdlog::default_logger();
        spdlog::set_default_logger(std::make_shared<spdlog::logger>(
            "switch", std::make_shared<spdlog::sinks::ostream_sink_mt>(log)));
        const auto& t = deck.config.transient;
        const auto result = TransientSolver(*deck.circuit, deck.config)
                                .solve(t.start_time, t.end_time, std::min(t.initial_step, t.max_step));
        spdlog::set_default_logger(previous);
        EXPECT_NE(result.status, ConvergenceStatus::SUCCESS);
        EXPECT_NEAR(result.timepoints.back().time, 1e-3 * std::log(2.0), 1e-6);
        EXPECT_NE(log.str().find("S1 turns on and off at its threshold"), std::string::npos) << log.str();
    }
}

TEST(Switch, TurnsInsideTheEdgesOfItsControl) {
    // The control passes 3 V after 0.6 us of the rising edge and 1 V after
    // 0.8 us of the falling one: the switch is on for 4.2 us of 10 us
    const std::string body = "V1 in 0 10\nVc c 0 pulse(0 5 0 1u 1u 3u 10u)\nS1 in out c 0 sm\nR1 out 0 1k\n"
                             ".model sm sw(vt=2 vh=1)\n.tran 0.9u 100u 0 0.9u\n";
    for (const std::string options : {"adaptive_step=1", "method=gear", "method=trap", "method=tr_bdf2"}) {
        SCOPED_TRACE(options);
        const auto deck = parse(body + ".options " + options + "\n");
        const auto& t = deck.config.transient;
        TransientSolver solver(*deck.circuit, deck.config);
        const auto result = solver.solve(t.start_time, t.end_time, std::min(t.initial_step, t.max_step));
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
        const auto row = deck.circuit->get_node_id("out") - 1;
        Real integral = 0.0;
        for (std::size_t i = 1; i < result.timepoints.size(); ++i) {
            const auto& a = result.timepoints[i - 1];
            const auto& b = result.timepoints[i];
            // A point has the position of the step that ends in it
            integral += (b.time - a.time) * b.node_voltages.at(row);
        }
        EXPECT_NEAR(integral / 100e-6, 0.42 * 10.0 * 1000.0 / 1001.0, 2e-3);
    }
}

// VT and VH are 0 by default, so a pulse from 0 V rests on the threshold and
// turns the switch off where it arrives there. The estimate of that instant is
// the end of every step across it, and the step was solved again 69 000 times
// for each pulse, shorter by 1e-4 each time.
TEST(Switch, ControlThatStopsAtTheThreshold) {
    for (const std::string options : {"", ".options adaptive_step=1\n"}) {
        SCOPED_TRACE(options);
        auto deck = parse("V1 in 0 5\nR1 in x 1k\nS1 x 0 g 0 sw\nC1 x 0 1p\n"
                          "Vg g 0 pulse(0 1 0 10n 10n 1u 2u)\n.model sw sw ron=1 roff=1meg\n"
                          ".tran 2n 6u 0 20n\n" + options);
        solvers::TransientSolver solver(*deck.circuit, deck.config);
        const auto result = solver.solve(0.0, 6e-6, 2e-9);
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
        EXPECT_LT(result.stats.total_iterations, 10 * result.timepoints.size());
        const auto x = deck.circuit->get_node_id("x") - 1;
        const Real on = 5.0 / 1001.0, off = 5.0 / 1.001;
        for (const auto& point : result.timepoints) {
            const Real phase = std::fmod(point.time, 2e-6);
            if (phase > 0.1e-6 && phase < 1.01e-6) EXPECT_NEAR(point.node_voltages[x], on, 1e-4) << point.time;
            if (phase > 1.05e-6 && phase < 1.99e-6) EXPECT_NEAR(point.node_voltages[x], off, 1e-3) << point.time;
        }
    }
}

TEST(Switch, AcAndNoiseOfTheTwoStates) {
    for (const bool on : {true, false}) {
        SCOPED_TRACE(on);
        const auto deck = parse(std::string("V1 in 0 dc 1 ac 1\nR1 in out 1k\nS1 out 0 c 0 sm\n") +
                                "Vc c 0 " + (on ? "2" : "0") +
                                "\n.model sm sw(vt=1 ron=100 roff=10k)\n.ac lin 1 1k 1k\n");
        const Real r = on ? 100.0 : 10e3;
        const auto row = deck.circuit->get_node_id("out") - 1;
        const auto ac = ACSolver(*deck.circuit, deck.config).solve();
        ASSERT_EQ(ac.status, ConvergenceStatus::SUCCESS);
        EXPECT_NEAR(std::abs(ac.frequency_points.at(0).solution.at(row)), r / (r + 1e3), 1e-9);
        // 4kT of both resistances in parallel; with 100 ohm ngspice-47 has
        // 4.069337e-9 V / sqrt(Hz)
        const auto noise = NoiseSolver(*deck.circuit, deck.config).solve("V1", row + 1);
        ASSERT_EQ(noise.status, ConvergenceStatus::SUCCESS);
        const Real expected = std::sqrt(4.0 * 1.380649e-23 * 300.15 * r * 1e3 / (r + 1e3));
        EXPECT_NEAR(noise.output_noise.at(0), expected, 1e-6 * expected);
    }
}

TEST(Switch, TheGuessOfASolveDoesNotDecide) {
    devices::Switch s(0, "S1", 1, 0, 2, 0, {.threshold = 1.0, .hysteresis = 0.25, .off_resistance = 1e6});
    const auto on_at = [&](Real control) {
        MNASystem mna;
        mna.resize(2, 0);
        s.stamp_dc_nonlinear(mna, {0.0, control});
        return s.is_on();
    };
    EXPECT_FALSE(on_at(3.0));  // the guess, above the threshold,
    EXPECT_FALSE(on_at(1.0));  // and the first iterate, in the band
    EXPECT_FALSE(s.limited_in_last_stamp());
    EXPECT_TRUE(on_at(3.0));  // an iterate above the threshold
    EXPECT_TRUE(s.limited_in_last_stamp());
    EXPECT_TRUE(on_at(1.0));  // is latched: the switch itself may pull its control back
    EXPECT_FALSE(s.limited_in_last_stamp());
    s.accept_solution({});
    s.save_state();  // a step that is given up
    EXPECT_TRUE(on_at(0.0));
    EXPECT_FALSE(on_at(0.0));
    s.accept_solution({});
    s.restore_state();
    EXPECT_TRUE(on_at(0.0));
    EXPECT_TRUE(on_at(1.0));
    s.reset_state();
    EXPECT_FALSE(on_at(0.0));
    EXPECT_FALSE(on_at(1.0));
}

TEST(Switch, ParametersOfAnAlter) {
    devices::Switch s(0, "W1", 1, 0, "Vm", {.threshold = 1e-3});
    s.set_junction_gmin(1e-9);
    EXPECT_DOUBLE_EQ(*s.get_parameter("ROFF"), 1e9);
    const auto restore = s.parameter_checkpoint("roff");
    EXPECT_TRUE(s.set_parameter("roff", 1e6));
    EXPECT_FALSE(s.set_parameter("ron", 0.0));
    EXPECT_DOUBLE_EQ(*s.get_parameter("roff"), 1e6);
    restore();
    s.set_junction_gmin(1e-10);
    EXPECT_DOUBLE_EQ(*s.get_parameter("roff"), 1e10);
    EXPECT_TRUE(s.set_parameter("it", 2e-3));
    EXPECT_DOUBLE_EQ(*s.get_parameter("it"), 2e-3);
    EXPECT_FALSE(s.get_parameter("vt").has_value());
}

TEST(Switch, LinesThatAreErrors) {
    const auto message = [](const std::string& body) -> std::string {
        try {
            parse(body);
        } catch (const std::exception& e) {
            return e.what();
        }
        return "";
    };
    const std::string base = load + "Vc c 0 0\n.model sm sw(vt=1)\n.model wm csw(it=1)\n";
    EXPECT_EQ(message(base + "S1 out 0 c 0 sm\nW1 out 0 Vc wm\n"), "");
    EXPECT_NE(message(base + "S1 out 0 c 0 other\n").find("Undefined switch model"), std::string::npos);
    EXPECT_NE(message(base + "S1 out 0 c 0 wm\n").find("not of the type SW"), std::string::npos);
    EXPECT_NE(message(base + "W1 out 0 Vc sm\n").find("not of the type CSW"), std::string::npos);
    EXPECT_NE(message(base + "W1 out 0 R1 wm\n").find("not a voltage source"), std::string::npos);
    EXPECT_NE(message(base + "W1 out 0 Vc\n").find("Invalid switch syntax"), std::string::npos);
    EXPECT_NE(message(base + "S1 out 0 c 0 bad\n.model bad sw(ron=0)\n").find("RON must be positive"),
              std::string::npos);
    // Three nodes and parameters are still an SCR
    const auto deck = parse(base + "S1 out 0 c VTM=1.2 IH=5m\n");
    EXPECT_EQ(deck.circuit->get_device("S1")->type(), DeviceType::SCR_N);
}

} // namespace

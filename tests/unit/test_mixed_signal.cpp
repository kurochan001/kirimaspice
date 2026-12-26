// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#include "kirimaspice/solvers/transient_session.hpp"
#include <gtest/gtest.h>

#include <array>
#include <cmath>

using namespace kirimaspice;
using namespace kirimaspice::solvers;
using devices::Logic;

namespace {
void reach(TransientSession& session, Real limit) {
    while (session.point().time < limit) {
        const auto before = session.point().time;
        ASSERT_EQ(session.advance(limit), ConvergenceStatus::SUCCESS);
        ASSERT_GT(session.point().time, before);
    }
}

Real voltage(const TransientSession& session, const std::string& name) {
    const auto& nodes = session.node_names();
    const auto it = std::find(nodes.begin(), nodes.end(), name);
    return session.point().node_voltages.at(it - nodes.begin());
}
constexpr DigitalDrive initially_low{"D", Logic::zero};

TEST(MixedSignal, RampDrivesTheAnalyticRCResponseAndEndsOnItsBreakpoint) {
    constexpr Real tau = 1e-6, rise = 0.75e-6;
    parser::NetlistParser parser;
    auto parsed = parser.parse_string("ramp and RC\nA1 [D] [src] ramp\nR1 src out 1k\nC1 out 0 1n\n"
                                      ".model ramp dac_bridge(t_rise=.75u t_fall=.5u)\n.tran 7n 2u\n.end\n");
    TransientSession s(std::move(parsed), std::span(&initially_low, 1));
    s.drive("d", Logic::one);
    bool hit_end = false;
    while (s.point().time < s.stop_time()) {
        ASSERT_EQ(s.advance(s.stop_time()), ConvergenceStatus::SUCCESS);
        const Real t = s.point().time;
        const Real v_end = 1.0 + tau / rise * std::expm1(-rise / tau);
        const Real expected = t < rise ? (t + tau * std::expm1(-t / tau)) / rise
                                       : 1 + (v_end - 1) * std::exp(-(t - rise) / tau);
        EXPECT_NEAR(voltage(s, "out"), expected, 5e-5);
        EXPECT_NEAR(voltage(s, "src"), std::min(t / rise, 1.0), 1e-12);
        hit_end |= (t == rise);
        s.commit();
    }
    EXPECT_TRUE(hit_end);
}

TEST(MixedSignal, RoundedRampEndpointConsumesOneHostStepAndCanBeReplayed) {
    parser::NetlistParser parser;
    constexpr Real rise = 1e-9;
    const auto deck = "ramp endpoint\nA1 [D] [src] dac\nR1 src out 1k\nC1 out 0 1p\n"
                      ".model dac dac_bridge(t_rise=1n)\n.options itl5=2 method=tr_bdf2\n"
                      ".tran 1n 4n\n.end\n";
    TransientSession exact(parser.parse_string(deck), std::span(&initially_low, 1));
    exact.drive("D", Logic::one);
    ASSERT_EQ(exact.advance(rise), ConvergenceStatus::SUCCESS);
    ASSERT_EQ(exact.advance(2 * rise), ConvergenceStatus::SUCCESS);
    const Real after_restart = voltage(exact, "out");

    for (Real tick : {std::nextafter(rise, 0.0), std::nextafter(rise, 2 * rise)}) {
        TransientSession session(parser.parse_string(deck), std::span(&initially_low, 1));
        session.drive("D", Logic::one);
        for (int trial = 0; trial < 2; ++trial) {
            ASSERT_EQ(session.advance(tick), ConvergenceStatus::SUCCESS);
            ASSERT_EQ(session.point().time, tick);
            EXPECT_NEAR(voltage(session, "src"), 1.0, 1e-14);
            ASSERT_EQ(session.advance(2 * rise), ConvergenceStatus::SUCCESS);
            EXPECT_EQ(session.point().time, 2 * rise);
            EXPECT_NEAR(voltage(session, "out"), after_restart, 1e-12);
            if (trial == 0) session.rollback();
        }
    }
}

TEST(MixedSignal, ThresholdTimeRollbackAndTransportDelay) {
    parser::NetlistParser parser;
    auto p = parser.parse_string("threshold\nA1 [d] [src] dac\nA2 [out] [edge] adc\n"
        "R1 src out 1k\nC1 out 0 1n\n.model dac dac_bridge(t_rise=0)\n"
        ".model adc adc_bridge(in_low=.5 in_high=.2 cross_tol=100p rise_delay=3n)\n"
        ".tran 2n 1u\n.end\n");
    TransientSession s(std::move(p), std::span(&initially_low, 1));
    ASSERT_EQ(s.sample(0).value, Logic::zero);
    s.drive("d", Logic::one);
    const Real final_time = 680e-9;
    ASSERT_NO_FATAL_FAILURE(reach(s, final_time));
    s.commit();
    auto first_crossing = [&] {
        while (s.sample(0).value == Logic::zero && s.point().time < s.stop_time())
            if (s.advance(s.stop_time()) != ConvergenceStatus::SUCCESS) break;
        return s.sample(0);
    };
    auto first = first_crossing();
    EXPECT_EQ(first.value, Logic::one);
    EXPECT_NEAR(first.time, 1e-6 * std::log(2.0), 100e-12);
    EXPECT_DOUBLE_EQ(first.delay, 3e-9);
    EXPECT_THROW(s.drive("d", Logic::zero), std::logic_error);
    s.rollback();
    EXPECT_EQ(s.point().time, final_time);
    ASSERT_EQ(s.sample(0).value, Logic::zero);
    auto second = first_crossing();
    EXPECT_EQ(second.time, first.time);
    EXPECT_EQ(second.value, first.value);
}

TEST(MixedSignal, VoltageThresholdsUnknownAndFanoutInASubcircuit) {
    parser::NetlistParser parser;
    const auto p = "vector bridges\n.subckt levels a b c\n"
        "Aread [a b c] [lo mid hi] adc\n.model adc adc_bridge(in_low=.5 in_high=1)\n.ends\n"
        "V1 a 0 .5\nV2 b 0 .75\nV3 c 0 1\nXcell a b c levels\n"
        "Aout [drive drive] [p q] dac\n.model dac dac_bridge(out_low=.2 out_high=1.2)\n"
        "Rp p 0 1k\nRq q 0 1k\n.tran .1n 2n\n.end\n";
    TransientSession s(parser.parse_string(p));
    ASSERT_EQ(s.input_names().size(), 1u);
    ASSERT_EQ(s.output_names().size(), 3u);
    EXPECT_EQ(s.sample(0).value, Logic::zero);
    EXPECT_EQ(s.sample(1).value, Logic::x);
    EXPECT_EQ(s.sample(2).value, Logic::one);
    EXPECT_DOUBLE_EQ(voltage(s, "p"), 0.7);
    EXPECT_DOUBLE_EQ(voltage(s, "q"), 0.7);
    s.drive("DRIVE", Logic::one);
    ASSERT_NO_FATAL_FAILURE(reach(s, 1e-9));
    EXPECT_DOUBLE_EQ(voltage(s, "p"), 1.2);
    EXPECT_DOUBLE_EQ(voltage(s, "q"), 1.2);
}

TEST(MixedSignal, AReversedRampAndHighImpedanceUseThePresentVoltage) {
    parser::NetlistParser parser;
    auto p = parser.parse_string("reversal\nVref ref 0 1\nRpull ref out 1k\nA1 [D] [out] dac\n"
        ".model dac dac_bridge(t_rise=4n t_fall=2n r_z=9k)\n.tran .1n 10n\n.end\n");
    TransientSession s(std::move(p), std::span(&initially_low, 1));
    s.drive("D", Logic::one);
    ASSERT_NO_FATAL_FAILURE(reach(s, 1e-9));
    EXPECT_NEAR(voltage(s, "out"), .25, 1e-12);
    s.commit();
    s.drive("D", Logic::zero);
    ASSERT_NO_FATAL_FAILURE(reach(s, 1.25e-9));
    EXPECT_NEAR(voltage(s, "out"), .125, 1e-12);
    s.commit();
    s.drive("D", Logic::z);
    ASSERT_NO_FATAL_FAILURE(reach(s, 2e-9));
    EXPECT_NEAR(voltage(s, "out"), .9, 1e-12);
    s.commit();
    s.drive("D", Logic::one);
    ASSERT_NO_FATAL_FAILURE(reach(s, 2.2e-9));
    EXPECT_NEAR(voltage(s, "out"), .95, 1e-12);
}

// At Z the bridge has the entry of its resistance in the matrix, which the
// transient keeps while the steps and their method are the same. Backward Euler
// also takes the first step after a drive, so nothing but the drive tells it.
TEST(MixedSignal, HighImpedanceChangesTheMatrixBetweenEqualSteps) {
    parser::NetlistParser parser;
    auto p = parser.parse_string("equal steps\nVref ref 0 1\nRpull ref out 1k\nA1 [D] [out] dac\n"
        ".model dac dac_bridge(t_rise=0 t_fall=0 r_z=9k)\n.options method=be\n.tran 1n 10n\n.end\n");
    TransientSession s(std::move(p), std::span(&initially_low, 1));
    Real time = 0.0;
    const auto next_point = [&](Logic value, Real expected) {
        s.drive("D", value);
        time += 2e-9;
        ASSERT_NO_FATAL_FAILURE(reach(s, time));
        EXPECT_NEAR(voltage(s, "out"), expected, 1e-12) << "at " << time;
        s.commit();
    };
    next_point(Logic::zero, 0.0);
    next_point(Logic::z, 0.9);
    next_point(Logic::one, 1.0);
    next_point(Logic::z, 0.9);
}

TEST(MixedSignal, FailedFanoutDriveLeavesEveryChannelAtItsOriginalLevel) {
    parser::NetlistParser parser;
    const char* deck = "fanout\nA1 [d] [p] first\nA2 [d] [q] second\nRp p 0 1k\nRq q 0 1k\n"
        ".model first dac_bridge(t_rise=0)\n.model second dac_bridge(out_undef=1e290 t_rise=1e30)\n"
        ".tran .1n 2n\n.end\n";
    TransientSession s(parser.parse_string(deck), std::span(&initially_low, 1));
    EXPECT_THROW(s.drive("d", Logic::x), std::invalid_argument);
    ASSERT_NO_FATAL_FAILURE(reach(s, 1e-9));
    EXPECT_EQ(voltage(s, "p"), 0.0);
    EXPECT_EQ(voltage(s, "q"), 0.0);
}

TEST(MixedSignal, HostVoltageStartsInTheOperatingPointAndSurvivesRollback) {
    parser::NetlistParser parser;
    auto p = parser.parse_string("host voltage\nVbias vin 0 4\nR1 vin cap 1k\nC1 cap 0 1n\n"
                                 "Vpulse bp 0 PULSE(0 1 1u 1n 1n 1u 4u)\nRp bp 0 1k\n.tran 1n 2u\n.end\n");
    const auto writable = std::dynamic_pointer_cast<devices::VoltageSource>(p.circuit->get_device("Vbias"));
    ASSERT_TRUE(writable);
    const SourceVoltage initial{"vbias", 1.0};
    {
        TransientSession s(*p.circuit, p.config, 0, 2e-6, 1e-9, {}, std::span(&initial, 1));
        EXPECT_DOUBLE_EQ(voltage(s, "cap"), 1.0);
        s.drive_voltage("VBIAS", 2.0);
        ASSERT_NO_FATAL_FAILURE(reach(s, 100e-9));
        EXPECT_NEAR(voltage(s, "cap"), 2.0 - std::exp(-.1), 1e-6);
        const Real first = voltage(s, "cap");
        EXPECT_THROW(s.drive_voltage("Vbias", -1.0), std::logic_error);
        s.rollback();
        EXPECT_EQ(s.point().time, 0);
        ASSERT_NO_FATAL_FAILURE(reach(s, 100e-9));
        EXPECT_EQ(voltage(s, "cap"), first);
        s.commit();
        EXPECT_THROW(s.drive_voltage("Vpulse", 0), std::invalid_argument);
        EXPECT_THROW(s.drive_voltage("R1", 1), std::invalid_argument);
        EXPECT_THROW(s.drive_voltage("Vbias", std::numeric_limits<Real>::infinity()), std::invalid_argument);
    }
    EXPECT_EQ(writable->dc_value(), 4.0);
    const std::array<SourceVoltage, 2> invalid{{initial, {"R1", 0.0}}};
    EXPECT_THROW(TransientSession(*p.circuit, p.config, 0, 2e-6, 1e-9, {}, invalid), std::invalid_argument);
    EXPECT_EQ(writable->dc_value(), 4.0);
}

TEST(MixedSignal, Ngspice47DefaultsAndSchmittThresholds) {
    const DeviceType type = DeviceType::ADC_BRIDGE;
    devices::AdcBridge defaults(0, "a", 1, "q", ModelDefinition{"m", type, {}, {}});
    EXPECT_EQ(defaults.read(.1, Logic::x), Logic::zero);
    EXPECT_EQ(defaults.read(.100001, Logic::zero), Logic::x);
    EXPECT_EQ(defaults.read(.899999, Logic::one), Logic::x);
    EXPECT_EQ(defaults.read(.9, Logic::x), Logic::one);
    devices::AdcBridge schmitt(0, "b", 1, "q", ModelDefinition{"m", type, {{"in_low",.8},{"in_high",.2}}, {}});
    EXPECT_EQ(schmitt.read(.5, Logic::x), Logic::zero);
    EXPECT_EQ(schmitt.read(.8, Logic::zero), Logic::one);
    EXPECT_EQ(schmitt.read(.5, Logic::one), Logic::one);
    EXPECT_EQ(schmitt.read(.2, Logic::one), Logic::zero);
}

TEST(MixedSignal, RejectsMismatchedPortsAndMultipleDrivers) {
    parser::NetlistParser parser;
    EXPECT_THROW(parser.parse_string("invalid\nA1 [a b] [d] model\n.model model adc_bridge\n.end\n"),
                 parser::ParseError);
    auto duplicate = parser.parse_string("duplicate\nV1 a 0 1\nA1 [a a] [d D] mod\n"
                                         ".model mod adc_bridge\n.tran 1n 2n\n.end\n");
    EXPECT_THROW((TransientSession{std::move(duplicate)}), std::invalid_argument);
}
} // namespace

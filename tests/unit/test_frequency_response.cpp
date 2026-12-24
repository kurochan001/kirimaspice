// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/unit/test_frequency_response.cpp
// Transfer functions given at some frequencies
#include <gtest/gtest.h>

#include "kirimaspice/devices/frequency_response.hpp"

#include <cmath>
#include <complex>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <vector>

using namespace kirimaspice;
using devices::FrequencyTable;

namespace {

constexpr Real kPi = std::numbers::pi;

void expect_near(Complex found, Complex wanted) { EXPECT_LE(std::abs(found - wanted), 1e-15) << found << " " << wanted; }

}  // namespace

// The magnitude is a power between the entries, and the phase a straight line
// that may pass more than one turn
TEST(FrequencyTable, MagnitudeAndPhaseBetweenTheEntries) {
    const FrequencyTable table({{100.0, 1.0, 0.0}, {300.0, 0.01, -5.0 * kPi}, {400.0, 0.01, 0.0}});
    expect_near(table.at(100.0), 1.0);
    expect_near(table.at(200.0), std::polar(0.1, -2.5 * kPi));
    expect_near(table.at(150.0), std::polar(std::pow(10.0, -0.5), -1.25 * kPi));
    expect_near(table.at(300.0), -0.01);
    expect_near(table.at(375.0), std::polar(0.01, -1.25 * kPi));
}

TEST(FrequencyTable, TheEndsHoldOutside) {
    const FrequencyTable table({{100.0, 0.5, 1.0}, {300.0, 0.25, 2.0}});
    for (const Real f : {0.0, 99.0}) expect_near(table.at(f), std::polar(0.5, 1.0));
    for (const Real f : {301.0, 1e12}) expect_near(table.at(f), std::polar(0.25, 2.0));
    expect_near(FrequencyTable({{1.0, 3.0, 0.5}}).at(7.0), std::polar(3.0, 0.5));
}

// A delay T is the phase -2 pi f T: a straight line, whatever the entries
TEST(FrequencyTable, TwoEntriesGiveADelay) {
    const Real delay = 1e-6;
    const FrequencyTable table({{0.0, 1.0, 0.0}, {5e6, 1.0, -2.0 * kPi * 5e6 * delay}});
    for (const Real f : {1e3, 3.3e5, 2.7e6}) {
        EXPECT_LE(std::abs(table.at(f) - std::polar(1.0, -2.0 * kPi * f * delay)), 1e-13) << f;
    }
}

TEST(FrequencyTable, AGivenDelayTurnsThePhases) {
    const Real delay = 0.47e-9;
    const FrequencyTable table({{0.0, 1.0, 0.0}, {1e9, 0.5, -1.0}}, delay);
    EXPECT_EQ(table.delay(), delay);
    EXPECT_EQ(FrequencyTable({{0.0, 1.0, 0.0}}).delay(), 0.0);
    for (const Real t : {0.0, 0.25, 1.0}) {
        expect_near(table.at(t * 1e9), std::polar(std::pow(0.5, t), -t - 2.0 * kPi * t * 1e9 * delay));
    }
}

// From a zero the magnitude rises in proportion, with the phase of the entry
// beside it: j f / 100 Hz, and a gain that changes its sign
TEST(FrequencyTable, BesideAZero) {
    const FrequencyTable rising({{0.0, 0.0, 0.0}, {100.0, 1.0, kPi / 2.0}});
    expect_near(rising.at(0.0), 0.0);
    expect_near(rising.at(25.0), Complex(0.0, 0.25));

    const FrequencyTable through(FrequencyTable::from_complex({{0.0, 1.0}, {10.0, 0.0}, {20.0, -1.0}}));
    expect_near(through.at(5.0), 0.5);
    expect_near(through.at(10.0), 0.0);
    expect_near(through.at(15.0), -0.5);
}

// Eight values around the circle, twice: the phase goes on and does not
// return over a whole turn
TEST(FrequencyTable, PartsTakeTheShorterWayOfThePhase) {
    std::vector<std::pair<Real, Complex>> values;
    for (int k = 0; k <= 16; ++k) values.emplace_back(k, std::polar(2.0, -k * kPi / 4.0));
    const FrequencyTable table(FrequencyTable::from_complex(values));
    for (Real f = 0.0; f <= 16.0; f += 0.25) {
        EXPECT_LE(std::abs(table.at(f) - std::polar(2.0, -f * kPi / 4.0)), 1e-14) << f;
    }
}

TEST(FrequencyTable, WhatIsNoTable) {
    const Real nan = std::numeric_limits<Real>::quiet_NaN();
    using Entries = std::vector<FrequencyTable::Entry>;
    for (const auto& entries : {Entries{}, Entries{{-1.0, 1.0, 0.0}}, Entries{{1.0, 1.0, 0.0}, {1.0, 2.0, 0.0}},
                                Entries{{2.0, 1.0, 0.0}, {1.0, 2.0, 0.0}}, Entries{{1.0, -1.0, 0.0}},
                                Entries{{1.0, nan, 0.0}}, Entries{{1.0, 1.0, nan}}, Entries{{nan, 1.0, 0.0}}}) {
        EXPECT_THROW(FrequencyTable{entries}, std::invalid_argument);
    }
}

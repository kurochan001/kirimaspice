// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/unit/test_rational_response.cpp
// The response in time that belongs to a table of the frequency: tables made
// from known transfer functions, whose poles must come back
#include <gtest/gtest.h>

#include "kirimaspice/devices/frequency_response.hpp"
#include "kirimaspice/devices/rational_response.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>
#include <vector>

using namespace kirimaspice;
using devices::FittedResponse;
using devices::FrequencyTable;
using devices::RationalResponse;

namespace {

constexpr Real kTurn = 2.0 * std::numbers::pi;
constexpr Real kRate = kTurn * 1e3;  // of 1 kHz

using Function = std::function<Complex(Complex)>;

/// The values of h(s) at `per_decade` frequencies a decade, and at 0 Hz
std::vector<FrequencyTable::Entry> entries_of(const Function& h, Real first, Real last, int per_decade,
                                              bool from_zero = true) {
    std::vector<std::pair<Real, Complex>> values;
    if (from_zero) values.emplace_back(0.0, h(0.0));
    const auto count = std::lround(per_decade * std::log10(last / first));
    for (long k = 0; k <= count; ++k) {
        const Real f = first * std::pow(10.0, static_cast<Real>(k) / per_decade);
        values.emplace_back(f, h(Complex(0.0, kTurn * f)));
    }
    return FrequencyTable::from_complex(values);
}

Complex butterworth(Complex s) {
    const Complex x = s / kRate;
    return 1.0 / ((1.0 + x) * (1.0 + 0.6180339887498949 * x + x * x) * (1.0 + 1.618033988749895 * x + x * x));
}

/// The rates, a pair by both, from the slowest on
std::vector<Complex> rates(const RationalResponse& response) {
    std::vector<Complex> out;
    for (const auto& term : response.terms) {
        EXPECT_GT(term.rate.real(), 0.0);
        out.push_back(term.rate);
        if (term.rate.imag() != 0.0) out.push_back(std::conj(term.rate));
    }
    std::ranges::sort(out, {}, [](Complex rate) { return std::pair(std::abs(rate), rate.imag()); });
    return out;
}

}  // namespace

TEST(RationalResponse, FindsThePolesOfFilters) {
    const Real q = 100.0;
    const struct {
        Function h;
        std::vector<Complex> rates;
    } cases[] = {
        {[](Complex s) { return 1.0 / (1.0 + s / kRate); }, {kRate}},
        {[](Complex s) { return -s / (s + kRate); }, {kRate}},
        {[](Complex s) { return (kRate - s) / (kRate + s); }, {kRate}},
        // An amplifier of 100 dB, whose further poles lie where it has little gain left
        {[](Complex s) { return 1e5 / ((1.0 + s / (0.01 * kRate)) * (1.0 + s / (2e3 * kRate)) * (1.0 + s / (5e3 * kRate))); },
         {0.01 * kRate, 2e3 * kRate, 5e3 * kRate}},
        // A resonance far sharper than the table
        {[&](Complex s) { return 1.0 / (1.0 + s / kRate / q + s * s / kRate / kRate); },
         {std::polar(kRate, -std::acos(0.5 / q)), std::polar(kRate, std::acos(0.5 / q))}},
    };
    for (const auto& expected : cases) {
        SCOPED_TRACE(&expected - cases);
        const FrequencyTable table(entries_of(expected.h, 1.0, 1e8, 10));
        const FittedResponse fit = devices::fit_response(table);
        EXPECT_LE(fit.error, 1e-5);
        EXPECT_EQ(fit.response.delay, 0.0);
        EXPECT_EQ(fit.response.steady, expected.h(0.0).real());
        const auto found = rates(fit.response);
        ASSERT_EQ(found.size(), expected.rates.size());
        for (std::size_t k = 0; k < found.size(); ++k) {
            EXPECT_LE(std::abs(found[k] / expected.rates[k] - 1.0), 1e-4) << found[k] << " " << expected.rates[k];
        }
        // It is the transfer function between the entries too
        for (const Real f : {17.3, 1234.0, 4.44e5}) {
            const Complex exact = expected.h(Complex(0.0, kTurn * f));
            EXPECT_LE(std::abs(fit.response.at(f) - exact), 1e-3 * std::abs(exact)) << f;
        }
    }
}

TEST(RationalResponse, ThreeEntriesOfAFilterAreEnough) {
    // Between them the straight lines of the table are far away
    const FittedResponse fit = devices::fit_response(FrequencyTable(
        {{0.0, 1.0, 0.0}, {1e3, std::sqrt(0.5), -0.125 * kTurn}, {1e6, 1e-3, -0.25 * kTurn}}));
    ASSERT_EQ(fit.response.terms.size(), 1u);
    EXPECT_NEAR(fit.response.terms[0].rate.real() / kRate, 1.0, 1e-3);
    EXPECT_LE(fit.error, 1e-4);
    EXPECT_GT(fit.between, 0.4);
}

TEST(RationalResponse, TakesADelayOutWhereItMustBe) {
    const Real delay = 1.2345e-3;
    const auto delayed = [&](Complex s) { return butterworth(s) * std::exp(-s * delay); };
    auto entries = entries_of(delayed, 10.0, 1e4, 100);
    for (const bool within_a_turn : {false, true}) {
        // Instruments bring the phase back into one turn
        if (within_a_turn) {
            for (auto& entry : entries) entry.phase = std::remainder(entry.phase, kTurn);
        }
        const FittedResponse fit = devices::fit_response(FrequencyTable(entries));
        EXPECT_NEAR(fit.response.delay / delay, 1.0, 1e-3);
        EXPECT_EQ(rates(fit.response).size(), 5u);
        EXPECT_LE(fit.error, 1e-5);
        EXPECT_EQ(fit.between > 0.1, within_a_turn);
    }
    // A delay alone, by two entries, a whole turn apart
    const FittedResponse line = devices::fit_response(FrequencyTable({{0.0, 1.0, 0.0}, {1e6, 1.0, -kTurn}}));
    EXPECT_NEAR(line.response.delay, 1e-6, 1e-18);
    EXPECT_TRUE(line.response.terms.empty());
    // A short one needs none: a pole or two follow the phase, and no step is limited
    const auto shortly = [](Complex s) { return std::exp(-s * 1e-9) / (1.0 + s / kRate); };
    EXPECT_EQ(devices::fit_response(FrequencyTable(entries_of(shortly, 10.0, 1e6, 10))).response.delay, 0.0);
}

TEST(RationalResponse, AGivenDelayIsTheDelay) {
    // Two entries show no difference between a delay of up to half a turn and
    // an all-pass filter, and three none between a pole with a delay and more poles
    const Real pole = kTurn * 1e8;
    const std::vector<FrequencyTable::Entry> alone{{0.0, 1.0, 0.0}, {1e9, 1.0, 0.0}};
    const auto one_pole = FrequencyTable::from_complex(
        {{0.0, 1.0}, {1e8, 1.0 / Complex(1.0, 1.0)}, {1e9, 1.0 / Complex(1.0, 10.0)}});
    for (const Real delay : {1e-12, 2e-11, 1e-10, 4e-10, 4.7e-10, 5e-10, 5.1e-10, 2.03e-9}) {
        SCOPED_TRACE(delay);
        const FittedResponse line = devices::fit_response(FrequencyTable(alone, delay));
        EXPECT_EQ(line.response.delay, delay);
        EXPECT_TRUE(line.response.terms.empty());
        EXPECT_LE(line.between, 1e-14);
        const FittedResponse fit = devices::fit_response(FrequencyTable(one_pole, delay));
        EXPECT_EQ(fit.response.delay, delay);
        ASSERT_EQ(fit.response.terms.size(), 1u);
        EXPECT_LE(std::abs(fit.response.terms[0].rate / pole - 1.0), 1e-5);
        EXPECT_LE(fit.error, 1e-5);
    }
    // One that changes no value by 0.1 % would only limit the step
    EXPECT_EQ(devices::fit_response(FrequencyTable(one_pole, 1e-13)).response.delay, 0.0);
}

TEST(RationalResponse, AGivenDelayWithPhasesWithinATurn) {
    // From one entry to the next the delay takes more than half a turn off, and
    // hides where the phase was brought back
    const Real delay = 1e-2;
    auto entries = entries_of(butterworth, 10.0, 1e5, 20);
    for (auto& entry : entries) entry.phase = std::remainder(entry.phase, kTurn);
    const FittedResponse fit = devices::fit_response(FrequencyTable(entries, delay));
    EXPECT_EQ(fit.response.delay, delay);
    EXPECT_EQ(rates(fit.response).size(), 5u);
    EXPECT_LE(fit.error, 1e-5);
}

TEST(RationalResponse, ATableMayHaveMoreDelayThanTheGivenOne) {
    // The rest of it would need many poles
    const auto delayed = [](Complex s) { return std::exp(-s * 5e-4) / (1.0 + s / kRate); };
    const FittedResponse fit = devices::fit_response(FrequencyTable(entries_of(delayed, 1.0, 1e4, 60), 3e-4));
    EXPECT_NEAR(fit.response.delay / 8e-4, 1.0, 1e-3);
    ASSERT_EQ(fit.response.terms.size(), 1u);
    EXPECT_LE(std::abs(fit.response.terms[0].rate / kRate - 1.0), 1e-4);
}

TEST(RationalResponse, ATableMayNeedAPartOfTheGivenDelay) {
    // A low-pass so steep that it begins before its input: with all of the
    // delay taken out nothing comes near
    const FittedResponse fit = devices::fit_response(FrequencyTable({{0.0, 1.0, 0.0}, {5e3, 1.0, 0.0}, {6e3, 1e-3, 0.0}}, 3.2e-3));
    EXPECT_LT(fit.response.delay, 3.2e-3);
    EXPECT_LT(fit.error, 0.1);
}

TEST(RationalResponse, ATableFromAbove0HzKeepsTheOperatingPoint) {
    // The gain at 0 Hz is the real part of the first value, as in the operating point
    for (const bool integrator : {false, true}) {
        const Function h = integrator ? Function([](Complex s) { return kRate / s; })
                                      : Function([](Complex s) { return 2.0 * s / (s + kRate); });
        const FrequencyTable table(entries_of(h, 20.0, 1e5, 10, false));
        const FittedResponse fit = devices::fit_response(table);
        EXPECT_EQ(fit.response.steady, table.at(0.0).real());
        EXPECT_LE(fit.error, 1e-3);
        for (const auto& entry : table.entries()) {
            EXPECT_LE(std::abs(fit.response.at(entry.frequency) - table.at(entry.frequency)), 2e-3 * entry.magnitude);
        }
    }
}

TEST(RationalResponse, TheNoiseOfAMeasurementAddsNoPoles) {
    auto entries = entries_of(butterworth, 10.0, 1e5, 40);
    unsigned state = 1;
    const auto noise = [&] {  // even, within 1 %
        state = state * 1103515245u + 12345u;
        return 0.01 * (static_cast<Real>((state >> 16) % 2001) / 1000.0 - 1.0);
    };
    for (auto& entry : entries) {
        entry.magnitude *= 1.0 + noise();
        entry.phase += noise();
    }
    const FittedResponse fit = devices::fit_response(FrequencyTable(entries));
    EXPECT_EQ(rates(fit.response).size(), 5u);
    EXPECT_LE(fit.error, 0.02);
    for (const Real f : {100.0, 900.0, 3e3, 1e4}) {
        const Complex exact = butterworth(Complex(0.0, kTurn * f));
        EXPECT_LE(std::abs(fit.response.at(f) - exact), 0.02 * std::abs(exact)) << f;
    }
}

TEST(RationalResponse, SaysHowFarATableIsFromAnyResponse) {
    // A steep low-pass without a delay, and a phase that is the same at all
    // frequencies, have an output before their input
    const FrequencyTable steep({{0.0, 1.0, 0.0}, {5e3, 1.0, 0.0}, {6e3, 1e-3, 0.0}});
    EXPECT_GT(devices::fit_response(steep).error, 0.3);
    const FrequencyTable turned({{0.0, 1.0, 0.125 * kTurn}, {1e6, 1.0, 0.125 * kTurn}});
    EXPECT_GT(devices::fit_response(turned).error, 0.3);
    // With enough delay the first one comes near
    const Real delay = 3.2e-3;
    const FrequencyTable later({{0.0, 1.0, 0.0}, {5e3, 1.0, -kTurn * 5e3 * delay}, {6e3, 1e-3, -kTurn * 6e3 * delay}});
    const FittedResponse fit = devices::fit_response(later);
    EXPECT_LT(fit.error, 0.1);
    EXPECT_GT(fit.error, 0.01);
}

TEST(RationalResponse, ConstantTables) {
    for (const Real value : {1.0, -0.5, 0.0}) {
        const Real phase = value < 0.0 ? 0.5 * kTurn : 0.0;
        const FittedResponse fit = devices::fit_response(FrequencyTable({{0.0, std::abs(value), phase}, {1e6, std::abs(value), phase}}));
        EXPECT_TRUE(fit.response.terms.empty());
        EXPECT_NEAR(fit.response.steady, value, 1e-15);
        EXPECT_LE(fit.error, 1e-15);
    }
}

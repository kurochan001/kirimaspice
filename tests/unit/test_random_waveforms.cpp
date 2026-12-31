// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// TRNOISE and TRRANDOM against the statistics of their distributions. The
// seeds are fixed, so the numbers are the same in every run; the tolerances are
// some standard deviations of each estimate.

#include <fmt/format.h>
#include <gtest/gtest.h>

#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "kirimaspice/devices/random_waveform.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/output_signal.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

namespace kirimaspice {
namespace {

using devices::NoiseWaveform;
using devices::RandomLevelsWaveform;

struct Statistics {
    Real mean = 0.0, deviation = 0.0, correlation = 0.0;  // that of neighbours
};

Statistics statistics(const std::vector<Real>& x) {
    Statistics s;
    for (const Real v : x) s.mean += v / static_cast<Real>(x.size());
    Real square = 0.0, product = 0.0;
    for (std::size_t k = 0; k < x.size(); ++k) {
        square += (x[k] - s.mean) * (x[k] - s.mean);
        if (k > 0) product += (x[k] - s.mean) * (x[k - 1] - s.mean);
    }
    s.deviation = std::sqrt(square / static_cast<Real>(x.size()));
    s.correlation = product / square;
    return s;
}

std::vector<Real> samples(const devices::Waveform& shape, Real first, Real interval, std::size_t count) {
    std::vector<Real> x;
    for (std::size_t k = 0; k < count; ++k) x.push_back(shape.evaluate(first + static_cast<Real>(k) * interval));
    return x;
}

TEST(RandomWaveforms, WhiteNoise) {
    const NoiseWaveform noise({.white = 2e-3, .step = 1e-9});
    const auto drawn = noise.for_transient(1e-9, 1e-4, 5);  // 1e5 samples
    EXPECT_EQ(drawn->evaluate(0.0), 0.0);
    const auto s = statistics(samples(*drawn, 1e-9, 1e-9, 100000));
    EXPECT_NEAR(s.mean, 0.0, 4 * 2e-3 / std::sqrt(1e5));
    EXPECT_NEAR(s.deviation, 2e-3, 2e-3 * 4 / std::sqrt(2e5));
    EXPECT_NEAR(s.correlation, 0.0, 4 / std::sqrt(1e5));
    // Straight lines between the samples
    EXPECT_NEAR(drawn->evaluate(7.25e-9), 0.75 * drawn->evaluate(7e-9) + 0.25 * drawn->evaluate(8e-9), 1e-15);
    std::vector<Real> corners;
    drawn->breakpoints(4.5e-9, 100, corners);
    ASSERT_EQ(corners.size(), 4u);
    EXPECT_NEAR(corners[3], 4e-9, 1e-20);
    // An interval much too short for the transient is an error, not a lack of memory
    EXPECT_THROW(noise.for_transient(1e-9, 1.0, 5), std::runtime_error);
}

// The inverse of the filter of 1/f^a noise, g_k = g_(k-1) (k - 1 - a/2)/k, gives back
// the white numbers that went into it, with the standard deviation NAMP
TEST(RandomWaveforms, FlickerNoiseIsFilteredWhiteNoise) {
    for (const Real exponent : {0.5, 1.0, 1.6}) {
        const std::size_t count = 5000;
        const NoiseWaveform noise({.step = 1e-6, .exponent = exponent, .flicker = 3.0});
        const auto drawn = noise.for_transient(1e-6, 1e-6 * static_cast<Real>(count), 11);
        const auto x = samples(*drawn, 0.0, 1e-6, count);
        std::vector<Real> inverse(count), white;
        inverse[0] = 1.0;
        for (std::size_t k = 1; k < count; ++k) {
            inverse[k] = inverse[k - 1] * (static_cast<Real>(k) - 1.0 - 0.5 * exponent) / static_cast<Real>(k);
        }
        for (std::size_t n = 100; n < count; ++n) {  // the first sample has been set to 0
            Real sum = 0.0;
            for (std::size_t k = 0; k <= n; ++k) sum += inverse[k] * x[n - k];
            white.push_back(sum);
        }
        const auto s = statistics(white);
        EXPECT_NEAR(s.deviation, 3.0, 3.0 * 4 / std::sqrt(2.0 * count)) << exponent;
        EXPECT_NEAR(s.correlation, 0.0, 4 / std::sqrt(static_cast<Real>(count))) << exponent;
        // and the noise itself is no white one: h_1 = a/2
        EXPECT_GT(statistics(x).correlation, 0.3 * exponent) << exponent;
    }
}

TEST(RandomWaveforms, TelegraphSignal) {
    const NoiseWaveform noise({.telegraph = 0.5, .capture = 30e-9, .emission = 10e-9});
    const auto drawn = noise.for_transient(1e-9, 1e-3, 3);
    std::vector<Real> changes;
    drawn->breakpoints(1e-3, 1000000, changes);
    // 25000 pairs of times
    EXPECT_NEAR(static_cast<Real>(changes.size()), 5e4, 1.5e3);
    Real low = changes[0], high = 0.0;
    for (std::size_t k = 1; k < changes.size(); ++k) (k % 2 ? high : low) += changes[k] - changes[k - 1];
    const Real pairs = static_cast<Real>(changes.size()) / 2;
    EXPECT_NEAR(low / pairs, 30e-9, 30e-9 * 4 / std::sqrt(pairs));
    EXPECT_NEAR(high / pairs, 10e-9, 10e-9 * 4 / std::sqrt(pairs));
    // On a change the value is still the old one
    EXPECT_EQ(drawn->evaluate(changes[0]), 0.0);
    EXPECT_EQ(drawn->evaluate(0.5 * (changes[0] + changes[1])), 0.5);
    EXPECT_EQ(drawn->evaluate(0.5 * (changes[1] + changes[2])), 0.0);
}

TEST(RandomWaveforms, DistributionsOfRandomLevels) {
    using Type = RandomLevelsWaveform::Type;
    struct Case {
        Type type;
        Real mean, deviation;
    };
    // PARAM1 = 0.7 and PARAM2 = 2
    for (const auto& [type, mean, deviation] :
         {Case{Type::UNIFORM, 2.0, 0.7 / std::sqrt(3.0)}, Case{Type::NORMAL, 2.0, 0.7}, Case{Type::EXPONENTIAL, 2.7, 0.7},
          Case{Type::POISSON, 2.7, std::sqrt(0.7)}}) {
        const RandomLevelsWaveform levels(type, 1e-9, 3e-9, 0.7, 2.0);
        const auto drawn = levels.for_transient(1e-9, 1e-4, 2);
        EXPECT_EQ(drawn->evaluate(2.5e-9), 2.0);
        // Each level holds up to its end, which belongs to it
        EXPECT_NE(drawn->evaluate(3.5e-9), drawn->evaluate(5.5e-9));
        EXPECT_EQ(drawn->evaluate(8.1e-9), drawn->evaluate(9e-9));
        const auto x = samples(*drawn, 3.5e-9, 1e-9, 90000);
        const auto s = statistics(x);
        EXPECT_NEAR(s.mean, mean, 4 * deviation / 300);
        EXPECT_NEAR(s.deviation, deviation, 0.02 * deviation);
        EXPECT_NEAR(s.correlation, 0.0, 4.0 / 300);
        if (type == Type::UNIFORM) {
            EXPECT_GE(*std::ranges::min_element(x), 1.3);
            EXPECT_LE(*std::ranges::max_element(x), 2.7);
        }
    }
}

solvers::TransientResult transient(const std::string& lines, Real step, Real stop,
                                   std::unique_ptr<circuit::CircuitGraph>& circuit) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string("title\n" + lines + ".end\n");
    parsed.circuit->expand_all_subcircuits();
    solvers::TransientSolver solver(*parsed.circuit, parsed.config);
    auto result = solver.solve(0.0, stop, step);
    EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS);
    circuit = std::move(parsed.circuit);
    return result;
}

std::vector<Real> voltage(const std::string& lines, const std::string& node, Real step, Real stop) {
    std::unique_ptr<circuit::CircuitGraph> circuit;
    const auto result = transient(lines, step, stop, circuit);
    const auto signal = solvers::waveform_signal(*circuit, "v(" + node + ")");
    std::vector<Real> x;
    for (const auto& point : result.timepoints) x.push_back(signal->value_at(point));
    return x;
}

// White noise with the density 4kTR of a resistor, 2 NA^2 NT, gives the voltage
// sqrt(kT/C) on a capacitor behind it: 2.035 uV for 1 nF at 27 C
TEST(RandomWaveforms, NoiseOfAResistorOnACapacitor) {
    const Real temperature_energy = 1.380649e-23 * 300.15;
    const Real rms = std::sqrt(4 * temperature_energy * 1e3 / (2 * 50e-9));
    const auto x = voltage("V1 a 0 DC 0 TRNOISE(" + fmt::format("{:.6f}", rms * 1e6) + "u 50n)\nR1 a b 1k\nC1 b 0 1n\n.tran 50n 4m\n",
                           "b", 50e-9, 4e-3);
    ASSERT_GT(x.size(), 79000u);
    // 4000 time constants: the variance has a standard deviation of sqrt(1/2000) of itself
    EXPECT_NEAR(statistics({x.begin() + 100, x.end()}).deviation, std::sqrt(temperature_energy / 1e-9),
                0.04 * std::sqrt(temperature_energy / 1e-9));
}

TEST(RandomWaveforms, SourcesAndSeeds) {
    const std::string deck = "V1 a 0 DC 1 TRNOISE(1m 1n)\nR1 a 0 1k\nI2 0 b DC 2m TRRANDOM(2 1n 0 1m)\nR2 b 0 1k\n"
                             "V3 c 0 TRNOISE(1m 1n)\nR3 c 0 1k\n.tran 1n 1u\n";
    const auto a = voltage(deck, "a", 1e-9, 1e-6), c = voltage(deck, "c", 1e-9, 1e-6);
    // The noise lies on the DC value, and starts from it
    EXPECT_EQ(a[0], 1.0);
    EXPECT_NEAR(statistics(a).mean, 1.0, 1.5e-4);
    EXPECT_NEAR(statistics(voltage(deck, "b", 1e-9, 1e-6)).mean, 2.0, 0.15);
    // Each source has numbers of its own, the same in every run
    EXPECT_NE(a[5] - 1.0, c[5]);
    EXPECT_EQ(a, voltage(deck, "a", 1e-9, 1e-6));
    const auto other = voltage(deck + ".options seed=2\n", "a", 1e-9, 1e-6);
    EXPECT_NE(a[5], other[5]);
    EXPECT_EQ(other[0], 1.0);
}

TEST(RandomWaveforms, WrongArguments) {
    for (const char* source : {"TRNOISE(1m)", "TRNOISE(-1m 1n)", "TRNOISE(0 1n 2 1m)", "TRNOISE(0 1n 0 1m)",
                               "TRNOISE(0 0 0 0 1m 1u)", "TRRANDOM(5 1n)", "TRRANDOM(1 0)", "TRRANDOM(1.5 1n)",
                               "TRRANDOM(3 1n 0 -1)"}) {
        parser::NetlistParser parser;
        EXPECT_THROW(parser.parse_string(std::string("t\nV1 a 0 ") + source + "\nR1 a 0 1\n.tran 1n 1u\n.end\n"),
                     std::exception)
            << source;
    }
}

}  // namespace
}  // namespace kirimaspice

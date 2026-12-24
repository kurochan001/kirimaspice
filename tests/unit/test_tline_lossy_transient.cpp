// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The transient of the lossy line O (TLineLossy). A 1 V step through 50 ohm into a line of L = 250 nH/m,
// C = 100 pF/m (Z0 = 50 ohm) and TD = 10 ns (2 m) loaded by 50 ohm. The
// expected values: without loss, the lossless line T's; with loss,
// ngspice-47's LTRA (.model ltra, LEN = 2, `.tran 0.1n 60n`, run
// 2026-11-21), whose final values are the analytic divider of R length; and
// the exact response, by a numerical inverse Laplace transform of the
// solution of the telegrapher's equations (Exact).

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>
#include <string>
#include <vector>

#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

using namespace kirimaspice;

namespace {

struct Wave {
    std::vector<double> t, a, b;
    double at(const std::vector<double>& v, double time) const {
        for (std::size_t i = 1; i < t.size(); ++i) {
            if (t[i] >= time) {
                const double w = (time - t[i - 1]) / (t[i] - t[i - 1]);
                return v[i - 1] + w * (v[i] - v[i - 1]);
            }
        }
        return v.back();
    }
};

Wave run_circuit(const std::string& circuit, double stop, double step) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string("t\n" + circuit + "\n.end\n");
    solvers::TransientSolver solver(*parsed.circuit, parsed.config);
    const auto result = solver.solve(0.0, stop, step);
    EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS) << circuit;
    const NodeId a = parsed.circuit->get_node_id("a");
    const NodeId b = parsed.circuit->get_node_id("b");
    Wave w;
    for (const auto& tp : result.timepoints) {
        w.t.push_back(tp.time);
        w.a.push_back(tp.node_voltages[a - 1]);
        w.b.push_back(tp.node_voltages[b - 1]);
    }
    return w;
}

Wave run(const std::string& line, const std::string& source = "PULSE(0 1 0 0.1n 0.1n 1 2)") {
    return run_circuit("V1 in 0 " + source + "\nR1 in a 50\n" + line + "\nR2 b 0 50", 60e-9, 0.1e-9);
}

// The line of 250 nH/m and 100 pF/m between two resistances, driven by
// a ramp from 0 to 1 V. The response is a sum over the waves that have passed
// the line n times, each with the delay n TD; what is left of each transform
// has its singularities on the negative axis only, and Talbot's contour
// inverts it.
struct Exact {
    double r, g, source, load, rise;
    double delay = 10e-9;
    static constexpr double l = 250e-9, c = 100e-12;

    // Of the wave that has passed n times: even at the near end, odd at the far
    std::complex<double> transform(std::complex<double> s, int n) const {
        const std::complex<double> series = std::sqrt(s + r / l), shunt = std::sqrt(s + g / c);
        const std::complex<double> z = std::sqrt(l / c) * series / shunt;
        const std::complex<double> near = (source - z) / (source + z), far = (load - z) / (load + z);
        std::complex<double> wave = z / (z + source) / (s * s) * std::exp(-delay * n * (series * shunt - s));
        for (int k = 1; k <= n / 2; ++k) wave *= far * (k == 1 && n % 2 == 0 ? 1.0 : near);
        if (n % 2 == 1) return wave * (1.0 + far);
        return n == 0 ? wave : wave * (1.0 + near);
    }
    // The answer to a source that rises by 1 V/s from t = 0
    double slope(double t, bool far) const {
        constexpr int kPoints = 26;
        double total = 0.0;
        for (int n = far ? 1 : 0; t - n * delay > 1e-9 * delay; n += 2) {
            const double left = t - n * delay;
            const double radius = 2.0 * kPoints / (5.0 * left);
            std::complex<double> sum = 0.5 * std::exp(radius * left) * transform(radius, n);
            for (int k = 1; k < kPoints; ++k) {
                const double angle = k * std::numbers::pi / kPoints;
                const double cotangent = 1.0 / std::tan(angle);
                const std::complex<double> s = radius * angle * std::complex<double>(cotangent, 1.0);
                sum += std::exp(left * s) * transform(s, n) *
                       std::complex<double>(1.0, angle + (angle * cotangent - 1.0) * cotangent);
            }
            total += radius / kPoints * sum.real();
        }
        return total;
    }
    double at(double t, bool far) const {
        return (slope(t, far) - (t > rise ? slope(t - rise, far) : 0.0)) / rise;
    }
    std::string circuit() const {
        return "V1 in 0 PWL(0 0 " + std::to_string(rise * 1e9) + "n 1)\nR1 in a " + std::to_string(source) +
               "\nR2 b 0 " + std::to_string(load) + "\nO1 a 0 b 0 R=" + std::to_string(r) +
               " L=250n C=100p G=" + std::to_string(g) + " TD=" + std::to_string(delay * 1e9) + "n\n";
    }
    double largest_error(const Wave& found) const {
        double worst = 0.0;
        const std::size_t stride = std::max<std::size_t>(1, found.t.size() / 100);
        for (std::size_t i = 1; i < found.t.size(); i += stride) {
            if (found.t[i] < 0.01 * rise) continue;
            worst = std::max({worst, std::abs(found.a[i] - at(found.t[i], false)),
                              std::abs(found.b[i] - at(found.t[i], true))});
        }
        return worst;
    }
};

}  // namespace

TEST(TLineLossyTransient, WithoutLossItIsTheLosslessLine) {
    // Before, the arriving wave lacked Z0 I(t - TD): the step settled at
    // v(a) = 2/3 V and v(b) = 1/3 V, where the operating point gives 0.5 V
    const Wave o = run("O1 a 0 b 0 R=0 L=250n C=100p G=0 TD=10n");
    const Wave t = run("T1 a 0 b 0 Z0=50 TD=10n");
    for (double time = 1e-9; time < 60e-9; time += 1e-9) {
        EXPECT_NEAR(o.at(o.a, time), t.at(t.a, time), 1e-9) << time;
        EXPECT_NEAR(o.at(o.b, time), t.at(t.b, time), 1e-9) << time;
    }
    EXPECT_NEAR(o.at(o.b, 40e-9), 0.5, 1e-9);
}

TEST(TLineLossyTransient, SmallLossFollowsLtra) {
    // R length = 1 ohm: before, v(b) was 0.0144 V at 40 ns
    const Wave o = run("O1 a 0 b 0 R=0.5 L=250n C=100p G=0 TD=10n");
    EXPECT_NEAR(o.at(o.a, 5e-9), 0.501233, 1.5e-3);
    EXPECT_NEAR(o.at(o.b, 15e-9), 0.495036, 2e-5);
    EXPECT_NEAR(o.at(o.b, 25e-9), 0.495048, 2e-5);
    EXPECT_NEAR(o.at(o.a, 40e-9), 0.504950, 2e-6);
    EXPECT_NEAR(o.at(o.b, 40e-9), 0.495050, 2e-6);
}

TEST(TLineLossyTransient, LargerLossFollowsLtra) {
    // R length = 10 ohm, a fifth of Z0: the input rises as the loss is met
    const Wave o = run("O1 a 0 b 0 R=5 L=250n C=100p G=0 TD=10n");
    EXPECT_NEAR(o.at(o.a, 5e-9), 0.512065, 5e-4);
    EXPECT_NEAR(o.at(o.a, 9.5e-9), 0.522542, 5e-4);
    EXPECT_NEAR(o.at(o.b, 15e-9), 0.453377, 1e-4);
    EXPECT_NEAR(o.at(o.b, 25e-9), 0.454430, 1e-4);
    EXPECT_NEAR(o.at(o.b, 60e-9), 0.454545, 2e-5);  // 50 / 110, analytic
}

TEST(TLineLossyTransient, StartsFromTheOperatingPoint) {
    // A constant source: the line stays in its operating point. Before, its
    // delayed waves were those of 0 V for the first TD.
    const Wave o = run("O1 a 0 b 0 R=0.5 L=250n C=100p G=0 TD=10n", "DC 1");
    for (double time = 0.5e-9; time < 60e-9; time += 0.5e-9) {
        EXPECT_NEAR(o.at(o.b, time), 50.0 / 101.0, 1e-6) << time;
    }
}

TEST(TLineLossyTransient, FollowsTheTelegraphersEquations) {
    // From a small loss to an RC line, with G, with G alone and with G/C
    // above R/L, matched and reflecting, at every point: on the edges too.
    // The rest is the curvature of the voltages within a step; in the last
    // case, whose delay is no number of steps, also that of the wave on its
    // edge, R / L 0.1 ns / 8 of it.
    struct Case {
        Exact exact;
        double tolerance;
    };
    for (const auto& [exact, tolerance] :
         {Case{{0.5, 0.0, 50.0, 50.0, 0.1e-9}, 1e-9}, Case{{5.0, 0.0, 10.0, 1000.0, 0.1e-9}, 2e-8},
          Case{{50.0, 0.0, 50.0, 50.0, 0.1e-9}, 2e-6}, Case{{500.0, 0.0, 50.0, 1000.0, 0.1e-9}, 2e-4},
          Case{{5.0, 1e-3, 50.0, 50.0, 0.1e-9}, 1e-8}, Case{{0.0, 1e-3, 50.0, 1000.0, 0.1e-9}, 1e-8},
          Case{{1.0, 1e-2, 50.0, 50.0, 0.1e-9}, 1e-6}, Case{{5.0, 0.0, 10.0, 1000.0, 0.1e-9, 10.03e-9}, 2e-4}}) {
        EXPECT_LE(exact.largest_error(run_circuit(exact.circuit(), 60e-9, 0.1e-9)), tolerance) << exact.circuit();
    }
}

TEST(TLineLossyTransient, NeitherTheMethodNorTheStepsMatter) {
    // The line's step does not depend on the integration method; steps that
    // are refused and steps of other lengths, here up to the 0.1 ns of .TRAN,
    // go through save_state and restore_state; and steps may be as long as TD.
    const Exact exact{50.0, 0.0, 50.0, 1000.0, 1e-9};
    for (const char* options : {"method=gear", "method=tr_bdf2", "method=be", "adaptive_step=1",
                                "adaptive_step=1 method=tr_bdf2"}) {
        const Wave found =
            run_circuit(exact.circuit() + "C1 b 0 1e-20\n.tran 0.1n 60n\n.options " + options, 60e-9, 0.1e-9);
        EXPECT_LE(exact.largest_error(found), 2e-5) << options;
    }
    const Exact slow{5.0, 0.0, 10.0, 1000.0, 10e-9};
    const Wave found = run_circuit(slow.circuit(), 200e-9, 10e-9);
    EXPECT_EQ(found.t.size(), 21u);
    EXPECT_LE(slow.largest_error(found), 1e-4);
}

TEST(TLineLossyTransient, AfterManyDelays) {
    // Another edge after 40 delays, when the waves before it have been dropped
    const Exact exact{5.0, 0.0, 50.0, 1000.0, 0.1e-9};
    std::string circuit = exact.circuit();
    circuit.replace(circuit.find(" 1)"), 3, " 1 400n 1 400.1n 0)");
    const Wave found = run_circuit(circuit, 460e-9, 0.1e-9);
    for (const double t : {405e-9, 411e-9, 425e-9, 445e-9}) {
        EXPECT_NEAR(found.at(found.a, t), exact.at(t, false) - exact.at(t - 400e-9, false), 2e-8) << t;
        EXPECT_NEAR(found.at(found.b, t), exact.at(t, true) - exact.at(t - 400e-9, true), 2e-8) << t;
    }
}

TEST(TLineLossyTransient, StaysInItsOperatingPoint) {
    // The filters of the line start from the steady state of the DC two-port
    for (const char* values : {"R=500 L=250n C=100p G=0", "R=50 L=250n C=100p G=10m", "R=1 L=250n C=100p G=10m",
                               "R=0 L=250n C=100p G=1m"}) {
        const Wave o = run(std::string("O1 a 0 b 0 ") + values + " TD=10n", "DC 1");
        EXPECT_NEAR(*std::max_element(o.a.begin(), o.a.end()), *std::min_element(o.a.begin(), o.a.end()), 1e-8);
        EXPECT_NEAR(*std::max_element(o.b.begin(), o.b.end()), *std::min_element(o.b.begin(), o.b.end()), 1e-8);
    }
}

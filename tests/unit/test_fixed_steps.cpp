// Copyright (c) 2027 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Fixed steps of a transient that are too long (docs/spec/FIXED_STEPS.md). The
// expected values are those of the circuits' own equations.

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include <fmt/format.h>

#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/transient_session.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

using namespace kirimaspice;

namespace {

/// A netlist and its transient
struct Transient {
    explicit Transient(const std::string& lines) : parsed(parser::NetlistParser().parse_string("t\n" + lines + "\n.end\n")) {
        parsed.circuit->set_simulation_config(&parsed.config);
        parsed.circuit->expand_all_subcircuits();
        const auto& tran = parsed.config.transient;
        result = solvers::TransientSolver(*parsed.circuit, parsed.config)
                     .solve(tran.start_time, tran.end_time, std::min(tran.initial_step, tran.max_step));
        EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS) << lines;
    }
    std::vector<Real> wave(const std::string& node) const {
        std::vector<Real> values;
        for (const auto& point : result.timepoints) values.push_back(point.node_voltages.at(parsed.circuit->get_node_id(node) - 1));
        return values;
    }

    parser::NetlistParseResult parsed;
    solvers::TransientResult result;
};

/// A comparator whose output, 0 or 5 V, charges 10 nF through 10 kohm up to a
/// threshold that the output sets through R5 and R1
std::string comparator(const std::string& rest) {
    return "B1 o1 0 V=2.5+2.5*tanh(200*(V(p)-V(n)))\nR5 o1 out 100\nC2 out 0 100p\n"
           "R1 out p 10k\nR2 p 0 20k\nR3 p vr 20k\nV1 vr 0 5\nR4 o1 n 10k\nC1 n 0 10n\n.ic V(n)=0\n" + rest;
}

/// The median of the times between two rises through `level`. A single one may
/// be off: GEAR3 and NDF2 overshoot where the whole step follows a much shorter one
Real period(const Transient& run, const std::string& node, Real level) {
    const auto values = run.wave(node);
    std::vector<Real> rises, periods;
    for (std::size_t k = 1; k < values.size(); ++k) {
        if (values[k - 1] >= level || values[k] < level) continue;
        const Real from = run.result.timepoints[k - 1].time, to = run.result.timepoints[k].time;
        rises.push_back(from + (to - from) * (level - values[k - 1]) / (values[k] - values[k - 1]));
        if (rises.size() > 1) periods.push_back(rises.back() - rises[rises.size() - 2]);
    }
    std::ranges::sort(periods);
    return periods.empty() ? 0.0 : periods[periods.size() / 2];
}

} // namespace

TEST(FixedSteps, ComparatorKeepsItsStateForEveryMethod) {
    // V(p) is 5/20k of the whole conductance at the node, and `share` of the
    // output. The output leaves 5 V where the gain around the loop is 1:
    // 200 * 2.5 * share / cosh(x)^2 = 1 with x = 200 (V(p) - V(n))
    const Real share = (1.0 / 10.1e3) / (1.0 / 10.1e3 + 2.0 / 20e3);
    const Real x = std::acosh(std::sqrt(200.0 * 2.5 * share));
    const Real high = (1.0 - share) * 2.5 + share * (2.5 + 2.5 * std::tanh(x)) - x / 200.0;
    const Real expected = 2.0 * 100e-6 * std::log(high / (5.0 - high));
    for (const std::string method : {"trap", "be", "gear2", "gear3", "ndf2", "tr_bdf2"}) {
        for (const Real step : {1e-6, 2e-7}) {
            const Transient run(comparator(fmt::format(".options method={}\n.tran {} 2m", method, step)));
            // Each of the two changes comes up to a step late
            EXPECT_NEAR(period(run, "n", 2.5), expected, 2.0 * step + 2e-3 * expected) << method << " " << step;
        }
    }
}

TEST(FixedSteps, RetakenStepsOfAComparatorAreTheSame) {
    const std::string netlist = "t\n" + comparator(".tran 1u 300u") + "\n.end\n";
    const auto read = [&] { return parser::NetlistParser().parse_string(netlist); };
    solvers::TransientSession once(read()), twice(read());
    while (once.point().time < once.stop_time()) {
        ASSERT_EQ(once.advance(once.stop_time()), ConvergenceStatus::SUCCESS);
        for (int take = 0; take < 2; ++take) {
            for (int step = 0; step < 3 && twice.point().time < twice.stop_time(); ++step) {
                ASSERT_EQ(twice.advance(twice.stop_time()), ConvergenceStatus::SUCCESS);
            }
            twice.rollback();
        }
        ASSERT_EQ(twice.advance(twice.stop_time()), ConvergenceStatus::SUCCESS);
        twice.commit();
        once.commit();
        ASSERT_EQ(once.point().time, twice.point().time);
        ASSERT_EQ(once.point().node_voltages, twice.point().node_voltages) << once.point().time;
    }
}

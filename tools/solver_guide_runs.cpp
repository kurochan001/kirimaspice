// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tools/solver_guide_runs.cpp
// The library runs that docs/SOLVER_ALGORITHMS.md quotes in "Measure cost and
// accuracy on the same RC circuit": the RC charging example to 10 ms through
// TransientSolver. Compare the six named methods at two fixed steps and with
// adaptive stepping. Keep automatic order selection as a separate reference.
// The "time" lines give each adaptive run's accepted times for solver_figures.py.
// Pass --timing for medians of solve() alone, with a fresh circuit per run.
// --csv reports the same measurements for the cost plot, without the time grids.

#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <string_view>
#include <utility>

#include "kirimaspice/core/types.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

using namespace kirimaspice;

namespace {

constexpr const char* kNetlist =
    "RC charging from an initial voltage\n"
    "V1 in 0 1\n"
    "R1 in out 1k\n"
    "C1 out 0 1u\n"
    ".IC V(in)=1 V(out)=0\n"
    ".TRAN 1u 10m 0 100u UIC\n"
    ".END\n";

constexpr Real kStop = 10e-3;
constexpr Real kTau = 1e-3;

struct Run {
    solvers::TransientResult result;
    NodeId out = NODE_GND;
    double solve_ms = 0;
};

struct Case {
    const char* name;
    IntegrationMethod method;
    Real step;
    bool adaptive;
    bool auto_order = false;
};

constexpr Case kCases[] = {
    {"be_1u", IntegrationMethod::BACKWARD_EULER, 1e-6, false},
    {"trap_1u", IntegrationMethod::TRAPEZOIDAL, 1e-6, false},
    {"fixed_1u", IntegrationMethod::GEAR2, 1e-6, false},
    {"gear3_1u", IntegrationMethod::GEAR3, 1e-6, false},
    {"ndf2_1u", IntegrationMethod::NDF2, 1e-6, false},
    {"tr_bdf2_1u", IntegrationMethod::TR_BDF2, 1e-6, false},
    {"be_15u", IntegrationMethod::BACKWARD_EULER, 15e-6, false},
    {"trap_15u", IntegrationMethod::TRAPEZOIDAL, 15e-6, false},
    {"fixed_15u", IntegrationMethod::GEAR2, 15e-6, false},
    {"gear3_15u", IntegrationMethod::GEAR3, 15e-6, false},
    {"ndf2_15u", IntegrationMethod::NDF2, 15e-6, false},
    {"tr_bdf2_15u", IntegrationMethod::TR_BDF2, 15e-6, false},
    {"be", IntegrationMethod::BACKWARD_EULER, 1e-6, true},
    {"trap", IntegrationMethod::TRAPEZOIDAL, 1e-6, true},
    {"gear2", IntegrationMethod::GEAR2, 1e-6, true},
    {"gear3", IntegrationMethod::GEAR3, 1e-6, true},
    {"ndf2", IntegrationMethod::NDF2, 1e-6, true},
    {"tr_bdf2", IntegrationMethod::TR_BDF2, 1e-6, true},
    {"adaptive", IntegrationMethod::GEAR2, 1e-6, true, true},
};

Run run(const Case& c) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(kNetlist);
    parsed.circuit->expand_all_subcircuits();
    auto config = parsed.config;
    config.transient.method = c.method;
    config.transient.use_adaptive_timestep = c.adaptive;
    config.transient.adaptive_order = c.auto_order;
    if (c.adaptive) {
        config.transient.max_order = 2;
        config.transient.initial_step = 1e-6;
        config.transient.max_step = 1e-4;
    } else {
        config.transient.max_step = c.step;
    }
    solvers::TransientSolver solver(*parsed.circuit, config);
    const auto start = std::chrono::steady_clock::now();
    auto result = solver.solve(0.0, kStop, c.step);
    const std::chrono::duration<double, std::milli> elapsed = std::chrono::steady_clock::now() - start;
    return {std::move(result), parsed.circuit->get_node_id("out"), elapsed.count()};
}

/// The largest |v(out) - (1 - exp(-t / tau))| on a 1 us grid, with v(out)
/// interpolated linearly between the accepted points
Real max_error(const Run& r) {
    const auto& points = r.result.timepoints;
    Real worst = 0.0;
    std::size_t k = 0;
    for (int i = 0; i <= 10000; ++i) {
        const Real t = i * 1e-6;
        while (k + 1 < points.size() && points[k + 1].time < t) {
            ++k;
        }
        const std::size_t j = std::min(k + 1, points.size() - 1);
        const Real t0 = points[k].time;
        const Real t1 = points[j].time;
        const Real v0 = points[k].node_voltages.at(r.out - 1);
        const Real v1 = points[j].node_voltages.at(r.out - 1);
        const Real v = (t1 > t0) ? v0 + (v1 - v0) * (t - t0) / (t1 - t0) : v0;
        worst = std::max(worst, std::abs(v - (1.0 - std::exp(-t / kTau))));
    }
    return worst;
}

}  // namespace

int main(int argc, char** argv) {
    const std::string_view option = argc > 1 ? argv[1] : "";
    const bool csv = option == "--csv";
    if (argc > 2 || (argc == 2 && option != "--timing" && !csv)) {
        std::cerr << "Usage: solver_guide_runs [--timing | --csv]\n";
        return 1;
    }
    spdlog::set_level(spdlog::level::off);
    struct Summary {
        std::size_t accepted;
        std::uint64_t newton;
        std::uint32_t rejects;
        Real error_mv;
    };
    std::array<Summary, std::size(kCases)> stats{};
    for (std::size_t i = 0; i < stats.size(); ++i) {
        const auto& c = kCases[i];
        const Run r = run(c);
        if (r.result.status != ConvergenceStatus::SUCCESS || r.result.timepoints.empty()) {
            std::cerr << "solver_guide_runs: the run " << c.name << " failed\n";
            return 1;
        }
        const auto& result = r.result;
        stats[i] = {result.timepoints.size() - 1, result.stats.total_iterations,
                    result.stats.timestep_rejects, max_error(r) * 1e3};
        if (csv) continue;
        std::cout << "run " << c.name << " accepted=" << stats[i].accepted
                  << " newton=" << stats[i].newton << " rejects=" << stats[i].rejects
                  << " max_error_mV=" << std::setprecision(6) << stats[i].error_mv << "\n";
        if (c.adaptive) {
            for (const auto& point : r.result.timepoints) {
                std::cout << "time " << c.name << " " << std::setprecision(12) << point.time << "\n";
            }
        }
    }
    if (argc == 2) {
        // The runs above warm up each case. Rotate the first case on every pass.
        constexpr std::size_t kRepeats = 21;
        std::array<std::array<double, kRepeats>, std::size(kCases)> times{};
        for (std::size_t pass = 0; pass < kRepeats; ++pass) {
            for (std::size_t j = 0; j < times.size(); ++j) {
                const auto i = (pass + j) % times.size();
                const Run r = run(kCases[i]);
                if (r.result.status != ConvergenceStatus::SUCCESS || r.result.timepoints.empty()) {
                    std::cerr << "Timing failed for " << kCases[i].name << "\n";
                    return 1;
                }
                times[i][pass] = r.solve_ms;
            }
        }
        if (csv) {
            std::cout << "case,accepted,newton,rejects,max_error_mV,median_ms\n";
        }
        for (std::size_t i = 0; i < times.size(); ++i) {
            std::sort(times[i].begin(), times[i].end());
            const auto median = times[i][kRepeats / 2];
            if (csv) {
                const auto& row = stats[i];
                std::cout << kCases[i].name << ',' << row.accepted << ',' << row.newton << ','
                          << row.rejects << ',' << row.error_mv << ',' << median << '\n';
            } else {
                std::cout << "median_ms " << kCases[i].name << " " << median << "\n";
            }
        }
    }
    return 0;
}

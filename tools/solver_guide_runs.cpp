// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tools/solver_guide_runs.cpp
// The library runs that docs/SOLVER_ALGORITHMS.md quotes in "Measure cost and
// accuracy on the same RC circuit": the RC charging example to 10 ms through
// TransientSolver. Compare explicit GEAR2 and NDF2 at two fixed steps and with
// adaptive stepping. Keep automatic order selection as a separate reference.
// The "time" lines give each adaptive run's accepted times for solver_figures.py.
// Pass --timing for medians of solve() alone, with a fresh circuit per run.

#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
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
    {"fixed_1u", IntegrationMethod::GEAR2, 1e-6, false},
    {"ndf2_1u", IntegrationMethod::NDF2, 1e-6, false},
    {"fixed_15u", IntegrationMethod::GEAR2, 15e-6, false},
    {"ndf2_15u", IntegrationMethod::NDF2, 15e-6, false},
    {"gear2", IntegrationMethod::GEAR2, 1e-6, true},
    {"ndf2", IntegrationMethod::NDF2, 1e-6, true},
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
    if (argc > 2 || (argc == 2 && std::string_view(argv[1]) != "--timing")) {
        std::cerr << "Usage: solver_guide_runs [--timing]\n";
        return 1;
    }
    spdlog::set_level(spdlog::level::off);
    for (const auto& c : kCases) {
        const Run r = run(c);
        if (r.result.status != ConvergenceStatus::SUCCESS || r.result.timepoints.empty()) {
            std::cerr << "solver_guide_runs: the run " << c.name << " failed\n";
            return 1;
        }
        std::cout << "run " << c.name << " accepted=" << r.result.timepoints.size() - 1
                  << " newton=" << r.result.stats.total_iterations
                  << " rejects=" << r.result.stats.timestep_rejects
                  << " max_error_mV=" << std::setprecision(6) << max_error(r) * 1e3 << "\n";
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
        for (std::size_t i = 0; i < times.size(); ++i) {
            std::sort(times[i].begin(), times[i].end());
            std::cout << "median_ms " << kCases[i].name << " " << times[i][kRepeats / 2] << "\n";
        }
    }
    return 0;
}

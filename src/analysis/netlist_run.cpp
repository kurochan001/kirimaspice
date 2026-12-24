// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/analysis/netlist_run.cpp
#include "kirimaspice/analysis/netlist_run.hpp"

#include "kirimaspice/analysis/monte_carlo_executor.hpp"
#include "kirimaspice/analysis/random_distribution.hpp"
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/measure/analysis_measures.hpp"
#include "kirimaspice/output/saved_signals.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <memory>

namespace kirimaspice::analysis {

namespace {

constexpr Real kNone = std::numeric_limits<Real>::quiet_NaN();

void add_operating_point(NetlistRunResult& run, const circuit::CircuitGraph& circuit,
                         const SimulationConfig& config, const DenseVector& solution) {
    const auto nodes = circuit.get_node_names();
    std::vector<std::string> branches;
    for (const auto& source : circuit.get_voltage_sources()) {
        branches.push_back(source->name());
    }
    const output::SavedSignals saved(config.output, nodes, branches);
    const auto split = solution.begin() + static_cast<std::ptrdiff_t>(std::min(nodes.size() - 1, solution.size()));
    auto add = [&](const char* format, const std::vector<std::string>& names, const DenseVector& values) {
        for (std::size_t k = 0; k < names.size() && k < values.size(); ++k) {
            run.names.push_back(fmt::format(fmt::runtime(format), names[k]));
            run.values.push_back(values[k]);
        }
    };
    auto node_names = saved.node_names();
    node_names.erase(node_names.begin());  // the ground
    add("v({})", node_names, saved.nodes(DenseVector(solution.begin(), split)));
    add("i({})", saved.branch_names(), saved.branches(DenseVector(split, solution.end())));
}

void add_measures(NetlistRunResult& run, const std::vector<MeasureResult>& measures,
                  const std::string& outer_source = "") {
    for (const auto& m : measures) {
        run.names.push_back(m.outer_sweep_value
                                ? fmt::format("{} ({} = {:.6g})", m.name, outer_source, *m.outer_sweep_value)
                                : m.name);
        run.values.push_back(m.success ? m.value : kNone);
    }
}

}  // namespace

NetlistRunResult run_netlist(const NetlistRunRequest& request) {
    parser::NetlistParser parser;
    auto netlist = parser.parse_file(request.file, request.parameters, request.random);
    auto& circuit = *netlist.circuit;
    auto& config = netlist.config;
    if (request.temperature) {
        config.temperature = *request.temperature;
        config.temperature_explicitly_set = true;
    }
    config.temp_sweep.enabled = false;
    circuit.set_simulation_config(&config);
    circuit.expand_all_subcircuits();

    NetlistRunResult run;
    const measure::MeasureNames names{config.global_params, config.global_funcs};
    auto failed = [&](const char* analysis) {
        if (run.error.empty()) run.error = fmt::format("{} failed", analysis);
    };

    if (request.analyses.contains(SimMode::DC)) {
        if (config.op_requested || config.asks_for_no_analysis()) {
            DenseVector solution;
            SolverStats stats;
            if (solvers::DCSolver(circuit, config).solve(solution, stats) == ConvergenceStatus::SUCCESS) {
                add_operating_point(run, circuit, config, solution);
            } else {
                failed("the operating point");
            }
        }
        if (config.dc_sweep_enabled) {
            DCSweepResult result;
            const auto& sweep = config.dc_sweep;
            if (solvers::DCSolver(circuit, config).solve_sweep(sweep, result) == ConvergenceStatus::SUCCESS) {
                add_measures(run, measure::dc_sweep_measures(config.measures, circuit, result, names),
                             sweep.nested_sweep ? sweep.nested_sweep->source_name : "");
            } else {
                failed("the DC sweep");
            }
        }
    }
    if (request.analyses.contains(SimMode::TRANSIENT) && config.tran_requested) {
        const auto& tran = config.transient;
        const auto result = solvers::TransientSolver(circuit, config)
                                .solve(tran.start_time, tran.end_time, std::min(tran.initial_step, tran.max_step));
        if (result.status == ConvergenceStatus::SUCCESS) {
            add_measures(run, measure::transient_measures(config.measures, circuit, result, names));
        } else {
            failed("the transient analysis");
        }
    }
    if (request.analyses.contains(SimMode::AC) && config.ac_requested) {
        const auto result = solvers::ACSolver(circuit, config).solve_sweep(config.ac);
        if (result.status == ConvergenceStatus::SUCCESS) {
            add_measures(run, measure::ac_measures(config.measures, circuit, result, names));
        } else {
            failed("the AC analysis");
        }
    }
    return run;
}

MonteCarloTable run_monte_carlo(const NetlistRunRequest& request, const MonteCarloConfig& config) {
    MonteCarloTable table;
    table.seed = RandomNumberGenerator(config.seed).get_seed();
    table.errors.resize(config.num_runs);
    std::vector<NetlistRunResult> runs(config.num_runs);
    std::vector<unsigned char> drew(config.num_runs, 0);

    #pragma omp parallel for schedule(dynamic)
    for (std::uint32_t run = 0; run < config.num_runs; ++run) {
        NetlistRunRequest own = request;
        own.analyses = config.analyses;
        const auto numbers = std::make_shared<RandomNumberGenerator>(MonteCarloExecutor::run_seed(table.seed, run));
        own.random.uniform = [numbers, &drawn = drew[run]] { drawn = 1; return numbers->uniform_01(); };
        own.random.normal = [numbers, &drawn = drew[run]] { drawn = 1; return numbers->gaussian(0.0, 1.0); };
        try {
            runs[run] = run_netlist(own);
        } catch (const std::exception& e) {
            runs[run].error = e.what();
        }
    }

    // The columns in the order in which the runs give them: a run that failed
    // lacks some, and an .IF of a random value may choose other elements
    std::map<std::string, std::size_t> columns;
    for (const auto& run : runs) {
        for (const auto& name : run.names) {
            if (columns.emplace(name, table.names.size()).second) table.names.push_back(name);
        }
    }
    for (std::uint32_t k = 0; k < config.num_runs; ++k) {
        auto& row = table.values.emplace_back(table.names.size(), kNone);
        for (std::size_t i = 0; i < runs[k].names.size(); ++i) {
            row[columns.at(runs[k].names[i])] = runs[k].values[i];
        }
        table.errors[k] = std::move(runs[k].error);
    }
    table.drew_random_numbers = std::any_of(drew.begin(), drew.end(), [](unsigned char d) { return d != 0; });
    for (std::size_t column = 0; column < table.names.size(); ++column) {
        std::vector<Real> values;
        for (const auto& row : table.values) {
            if (std::isfinite(row[column])) values.push_back(row[column]);
        }
        table.counts.push_back(static_cast<std::uint32_t>(values.size()));
        table.stats.push_back(StatisticalAnalyzer::compute_stats(values));
    }
    return table;
}

}  // namespace kirimaspice::analysis

// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/analysis/netlist_run.cpp
#include "kirimaspice/analysis/netlist_run.hpp"

#include "kirimaspice/analysis/monte_carlo_executor.hpp"
#include "kirimaspice/analysis/random_distribution.hpp"
#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/measure/analysis_measures.hpp"
#include "kirimaspice/output/saved_signals.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/output_signal.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"
#include "kirimaspice/util/string_utils.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <stdexcept>
#include <unordered_map>

namespace kirimaspice::analysis {

namespace {

constexpr Real kNone = std::numeric_limits<Real>::quiet_NaN();

// R1.resistance or X1.R1.resistance: a parameter of a device, not of .PARAM
bool names_device(const std::string& parameter) { return parameter.find('.') != std::string::npos; }

std::shared_ptr<devices::Device> device_of(const circuit::CircuitGraph& circuit, const std::string& parameter) {
    try {
        return circuit.get_device(parameter.substr(0, parameter.rfind('.')));
    } catch (const std::runtime_error&) {
        throw std::invalid_argument(fmt::format("{}: the netlist has no such device", parameter));
    }
}

void set_device_parameter(const circuit::CircuitGraph& circuit, const std::string& parameter, Real value) {
    if (!device_of(circuit, parameter)->set_parameter(parameter.substr(parameter.rfind('.') + 1), value)) {
        throw std::invalid_argument(fmt::format("{} cannot be set to {:g}", parameter, value));
    }
}

// A netlist read as `request` says, with its subcircuits expanded
struct Netlist {
    explicit Netlist(const NetlistRunRequest& request) {
        std::unordered_map<std::string, Real> parameters;
        for (const auto& [name, value] : request.parameters) {
            if (!names_device(name)) parameters.emplace(name, value);
        }
        parsed = parser::NetlistParser().parse_file(request.file, parameters, request.random);
        auto& config = parsed.config;
        if (request.temperature) {
            config.temperature = *request.temperature;
            config.temperature_explicitly_set = true;
        }
        config.temp_sweep.enabled = false;
        parsed.circuit->set_simulation_config(&config);
        parsed.circuit->expand_all_subcircuits();
        for (const auto& [name, value] : request.parameters) {
            if (names_device(name)) set_device_parameter(*parsed.circuit, name, value);
        }
    }
    Netlist(const Netlist&) = delete;  // the circuit points to the configuration

    parser::NetlistParseResult parsed;
};

// The analyses of a circuit as its configuration asks for them, each run
// when its result is first needed; an analysis that fails throws
class Analyses {
public:
    Analyses(circuit::CircuitGraph& circuit, const SimulationConfig& config) : circuit_(circuit), config_(config) {}

    const DenseVector& operating_point() {
        if (!operating_point_) {
            DenseVector solution;
            SolverStats stats;
            require(solvers::DCSolver(circuit_, config_).solve(solution, stats), "the operating point");
            operating_point_ = std::move(solution);
        }
        return *operating_point_;
    }
    const DCSweepResult& dc_sweep() {
        if (!dc_sweep_) {
            DCSweepResult result;
            require(solvers::DCSolver(circuit_, config_).solve_sweep(config_.dc_sweep, result), "the DC sweep");
            dc_sweep_ = std::move(result);
        }
        return *dc_sweep_;
    }
    const solvers::TransientResult& transient() {
        if (!transient_) {
            const auto& tran = config_.transient;
            auto result = solvers::TransientSolver(circuit_, config_)
                              .solve(tran.start_time, tran.end_time, std::min(tran.initial_step, tran.max_step));
            require(result.status, "the transient analysis");
            transient_ = std::move(result);
        }
        return *transient_;
    }
    const solvers::ACResult& ac() {
        if (!ac_) {
            auto result = solvers::ACSolver(circuit_, config_).solve_sweep(config_.ac);
            require(result.status, "the AC analysis");
            ac_ = std::move(result);
        }
        return *ac_;
    }

    /// Whether the netlist asks for the analysis that measures of `mode` read
    bool has_measured(SimMode mode) const {
        return mode == SimMode::DC ? config_.dc_sweep_enabled
               : mode == SimMode::TRANSIENT ? config_.tran_requested : config_.ac_requested;
    }

    std::vector<MeasureResult> measures(SimMode mode) {
        const measure::MeasureNames names{config_.global_params, config_.global_funcs};
        if (mode == SimMode::DC) return measure::dc_sweep_measures(config_.measures, circuit_, dc_sweep(), names);
        if (mode == SimMode::AC) return measure::ac_measures(config_.measures, circuit_, ac(), names);
        return measure::transient_measures(config_.measures, circuit_, transient(), names);
    }

    /// v() or i() at the operating point, at the end of the transient or as
    /// the magnitude at the last frequency (or the part that its letters name)
    Real signal(SimMode mode, const std::string& name) {
        if (mode != SimMode::DC && !has_measured(mode)) {
            throw std::invalid_argument(fmt::format("the netlist has no {} for {}",
                                                    mode == SimMode::AC ? ".AC" : ".TRAN", name));
        }
        const auto open = name.find('(');
        const auto part = mode == SimMode::AC ? solvers::ac_part_of(name.substr(0, open)) : std::nullopt;
        const auto signal = solvers::output_signal(circuit_, part ? name.substr(0, 1) + name.substr(open) : name);
        if (!signal) {
            throw std::invalid_argument(fmt::format("{} names no node or voltage source of the circuit", name));
        }
        if (mode == SimMode::TRANSIENT) {
            const auto& last = transient().timepoints.back();
            return signal->value_of(last.node_voltages, last.branch_currents);
        }
        const std::size_t nodes = circuit_.num_nodes() - 1;
        if (mode == SimMode::AC) {
            const auto value = signal->value_in(ac().frequency_points.back().solution, nodes);
            return part && !part->empty() ? solvers::ac_part(value, *part) : std::abs(value);
        }
        return signal->value_in(operating_point(), nodes);
    }

private:
    static void require(ConvergenceStatus status, const char* analysis) {
        if (status != ConvergenceStatus::SUCCESS) throw std::runtime_error(fmt::format("{} failed", analysis));
    }

    circuit::CircuitGraph& circuit_;
    const SimulationConfig& config_;
    std::optional<DenseVector> operating_point_;
    std::optional<DCSweepResult> dc_sweep_;
    std::optional<solvers::TransientResult> transient_;
    std::optional<solvers::ACResult> ac_;
};

void add_operating_point(NetlistRunResult& run, const circuit::CircuitGraph& circuit,
                         const SimulationConfig& config, const DenseVector& solution) {
    const auto nodes = circuit.get_node_names();
    std::vector<std::string> branches;
    for (const auto& source : circuit.get_voltage_sources()) {
        branches.push_back(source->name());
    }
    const output::SavedSignals saved(config.output, nodes, branches);
    const auto split = solution.begin() + static_cast<std::ptrdiff_t>(std::min(nodes.size() - 1, solution.size()));
    auto add = [&](char kind, const std::vector<std::string>& names, const DenseVector& values) {
        for (std::size_t k = 0; k < names.size() && k < values.size(); ++k) {
            run.names.push_back(fmt::format("{}({})", kind, names[k]));
            run.values.push_back(values[k]);
        }
    };
    auto node_names = saved.node_names();
    node_names.erase(node_names.begin());  // the ground
    add('v', node_names, saved.nodes(DenseVector(solution.begin(), split)));
    add('i', saved.branch_names(), saved.branches(DenseVector(split, solution.end())));
}

std::vector<Real> outputs_of(circuit::CircuitGraph& circuit, const SimulationConfig& config, SimMode signals,
                             const std::vector<std::string>& outputs) {
    Analyses analyses(circuit, config);
    std::map<SimMode, std::vector<MeasureResult>> measured;
    std::vector<Real> values;
    for (const auto& output : outputs) {
        const auto line = std::find_if(config.measures.begin(), config.measures.end(),
                                       [&](const auto& m) { return util::equals_icase(m.name, output); });
        if (line == config.measures.end()) {
            if (output.find('(') == std::string::npos) {
                throw std::invalid_argument(fmt::format("{} is neither a .MEASURE nor v(<node>) or i(<source>)", output));
            }
            values.push_back(analyses.signal(signals, output));
        } else {
            const auto mode = line->analysis_type;
            if (!analyses.has_measured(mode)) {
                throw std::invalid_argument(fmt::format("the netlist has no analysis for .MEASURE {}", output));
            }
            if (!measured.contains(mode)) measured[mode] = analyses.measures(mode);
            const MeasureResult* found = nullptr;
            for (const auto& m : measured[mode]) {
                if (!util::equals_icase(m.name, output)) continue;
                if (found) {
                    throw std::invalid_argument(fmt::format(".MEASURE {} of a nested sweep has several values", output));
                }
                found = &m;
            }
            if (!found || !found->success) {
                throw std::runtime_error(fmt::format(".MEASURE {} failed: {}", output, found ? found->error_message : ""));
            }
            values.push_back(found->value);
        }
        if (!std::isfinite(values.back())) {
            throw std::runtime_error(fmt::format("{} is not finite", output));
        }
    }
    return values;
}

}  // namespace

NetlistRunResult run_netlist(const NetlistRunRequest& request) {
    Netlist netlist(request);
    auto& circuit = *netlist.parsed.circuit;
    const auto& config = netlist.parsed.config;
    Analyses analyses(circuit, config);
    NetlistRunResult run;
    auto attempt = [&](auto&& add) {
        try {
            add();
        } catch (const std::exception& e) {
            if (run.error.empty()) run.error = e.what();
        }
    };

    if (request.analyses.contains(SimMode::DC) && (config.op_requested || config.asks_for_no_analysis())) {
        attempt([&] { add_operating_point(run, circuit, config, analyses.operating_point()); });
    }
    for (const auto mode : {SimMode::DC, SimMode::TRANSIENT, SimMode::AC}) {
        if (!request.analyses.contains(mode) || !analyses.has_measured(mode)) continue;
        attempt([&] {
            for (const auto& m : analyses.measures(mode)) {
                run.names.push_back(m.outer_sweep_value
                                        ? fmt::format("{} ({} = {:.6g})", m.name,
                                                      config.dc_sweep.nested_sweep->source_name, *m.outer_sweep_value)
                                        : m.name);
                run.values.push_back(m.success ? m.value : kNone);
            }
        });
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

OutputEvaluator::Values OutputEvaluator::values_of(const std::vector<std::string>& names) const {
    std::unique_ptr<Netlist> netlist;
    if (reads_netlist()) netlist = std::make_unique<Netlist>(request_);
    const auto& circuit = netlist ? *netlist->parsed.circuit : *circuit_;
    const auto& config = netlist ? netlist->parsed.config : *config_;
    Values values;
    for (const auto& name : names) {
        if (names_device(name)) {
            const auto value = device_of(circuit, name)->get_parameter(name.substr(name.rfind('.') + 1));
            if (!value) throw std::invalid_argument(fmt::format("{}: the device has no such parameter", name));
            values[name] = *value;
            continue;
        }
        const auto& parameters = config.global_params;
        const auto found = std::find_if(parameters.begin(), parameters.end(),
                                        [&](const auto& p) { return util::equals_icase(p.first, name); });
        if (found == parameters.end() || !netlist) {
            throw std::invalid_argument(
                fmt::format("{} is neither a .PARAM of the netlist nor <device>.<parameter>", name));
        }
        values[name] = found->second;
    }
    return values;
}

void OutputEvaluator::set(const Values& values) const {
    if (reads_netlist()) return;
    for (const auto& [name, value] : values) {
        set_device_parameter(*circuit_, name, value);
    }
}

std::vector<Real> OutputEvaluator::operator()(const Values& values, SimMode signals,
                                              const std::vector<std::string>& outputs) const {
    if (!reads_netlist()) {
        set(values);
        return outputs_of(*circuit_, *config_, signals, outputs);
    }
    auto request = request_;
    for (const auto& [name, value] : values) {
        std::erase_if(request.parameters, [&](const auto& p) { return util::equals_icase(p.first, name); });
        request.parameters[name] = value;
    }
    const Netlist netlist(request);
    return outputs_of(*netlist.parsed.circuit, netlist.parsed.config, signals, outputs);
}

}  // namespace kirimaspice::analysis

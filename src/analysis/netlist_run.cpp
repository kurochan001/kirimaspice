// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/analysis/netlist_run.cpp
#include "kirimaspice/analysis/netlist_run.hpp"

#include "kirimaspice/analysis/monte_carlo_executor.hpp"
#include "kirimaspice/analysis/random_distribution.hpp"
#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/devices/current_source.hpp"
#include "kirimaspice/devices/random_waveform.hpp"
#include "kirimaspice/devices/voltage_source.hpp"
#include "kirimaspice/measure/analysis_measures.hpp"
#include "kirimaspice/output/saved_signals.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/output_signal.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"
#include "kirimaspice/util/string_utils.hpp"
#include "kirimaspice/util/units.hpp"

#include <fmt/format.h>
#include <fmt/ranges.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <set>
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

// A value `given` in place of the netlist's `own`, where a sweep makes that one
// `there`: it moves with it, so that a value given as it is changes nothing
Real moved_with(Real given, Real own, Real there) {
    return there == own || own == 0.0 ? given : given * (there / own);
}

// Set the parameters of devices among `values`, also in the circuits that a
// configuration reads for another temperature or another value of a parameter
void set_device_parameters(const circuit::CircuitGraph& circuit, SimulationConfig& config,
                           const std::map<std::string, Real>& values) {
    const auto set = [values](const circuit::CircuitGraph& in) {
        for (const auto& [name, value] : values) {
            if (names_device(name)) set_device_parameter(in, name, value);
        }
    };
    set(circuit);
    if (config.read_with_parameters) {
        config.read_with_parameters = [read = config.read_with_parameters, values](
                                          const std::map<std::string, Real>& parameters, Real kelvin) {
            auto netlist = read(parameters, kelvin);
            NetlistReading own;
            for (const auto& [name, value] : values) {
                if (!names_device(name)) continue;
                if (!own.circuit) own = read({}, kelvin);
                const std::string parameter = name.substr(name.rfind('.') + 1);
                const auto before = device_of(*own.circuit, name)->get_parameter(parameter);
                const auto there = device_of(*netlist.circuit, name)->get_parameter(parameter);
                set_device_parameter(*netlist.circuit, name,
                                     before && there ? moved_with(value, *before, *there) : value);
            }
            return netlist;
        };
    }
    if (!config.read_at_temperature) return;
    config.read_at_temperature = [read = config.read_at_temperature, set](Real kelvin) {
        auto netlist = read(kelvin);
        set(*netlist.circuit);
        return netlist;
    };
}

// A netlist read as `request` says, with its subcircuits expanded
struct Netlist {
    explicit Netlist(const NetlistRunRequest& request) {
        std::unordered_map<std::string, Real> parameters;
        for (const auto& [name, value] : request.parameters) {
            if (!names_device(name)) parameters.emplace(name, value);
        }
        // Values may read the temperature
        if (request.temperature) parameters["TEMPER"] = *request.temperature - core::ZERO_CELSIUS_IN_KELVIN;
        parser::NetlistParser parser;
        parser.set_given_values(request.given);
        parsed = parser.parse_file(request.file, parameters, request.random);
        auto& config = parsed.config;
        if (request.temperature) {
            config.temperature = *request.temperature;
            config.temperature_explicitly_set = true;
        }
        config.temp_sweep.enabled = false;
        parsed.circuit->set_simulation_config(&config);
        parsed.circuit->expand_all_subcircuits();
        // The noise of the sources differs from run to run as the values do
        const auto is_random = [](const auto& device) {
            const auto* voltage = dynamic_cast<const devices::VoltageSource*>(device.get());
            const auto* current = dynamic_cast<const devices::CurrentSource*>(device.get());
            const auto* shape = voltage ? voltage->waveform() : current ? current->waveform() : nullptr;
            return dynamic_cast<const devices::RandomWaveform*>(shape) != nullptr;
        };
        if (request.random.uniform && std::ranges::any_of(parsed.circuit->get_devices(), is_random)) {
            config.seed = static_cast<std::uint64_t>(request.random.uniform() * 0x1p53);
        }
        set_device_parameters(*parsed.circuit, config, request.parameters);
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

    const std::vector<MeasureResult>& measures(SimMode mode) {
        const auto found = measured_.find(mode);
        if (found != measured_.end()) return found->second;
        const auto& all = config_.measures;
        if (mode == SimMode::DC) {
            return measured_[mode] = measure::dc_sweep_measures(all, circuit_, dc_sweep(), names());
        }
        if (mode == SimMode::AC) return measured_[mode] = measure::ac_measures(all, circuit_, ac(), names());
        return measured_[mode] = measure::transient_measures(all, circuit_, transient(), names());
    }

    /// The PARAM measures of several analyses, from the measures so far
    std::vector<MeasureResult> combined_measures() const {
        return measure::combined_measures(config_.measures, measured_, names());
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
        const auto value = mode == SimMode::AC ? std::nullopt : solvers::device_value_signal(circuit_, name);
        const auto signal =
            value ? value : solvers::output_signal(circuit_, part ? name.substr(0, 1) + name.substr(open) : name);
        if (!signal) {
            throw std::invalid_argument(fmt::format("{} names no node or voltage source of the circuit", name));
        }
        if (mode == SimMode::TRANSIENT) {
            const auto& last = transient().timepoints.back();
            return signal->value_at(last);
        }
        if (signal->device_value) return circuit_.device_values(operating_point())[*signal->device_value];
        const std::size_t nodes = circuit_.num_nodes() - 1;
        if (mode == SimMode::AC) {
            const auto value = signal->value_in(ac().frequency_points.back().solution, nodes);
            return part && !part->empty() ? solvers::ac_part(value, *part) : std::abs(value);
        }
        return signal->value_in(operating_point(), nodes);
    }

private:
    measure::MeasureNames names() const { return {config_.global_params, config_.global_funcs}; }

    static void require(ConvergenceStatus status, const char* analysis) {
        if (status != ConvergenceStatus::SUCCESS) throw std::runtime_error(fmt::format("{} failed", analysis));
    }

    circuit::CircuitGraph& circuit_;
    const SimulationConfig& config_;
    std::optional<DenseVector> operating_point_;
    std::optional<DCSweepResult> dc_sweep_;
    std::optional<solvers::TransientResult> transient_;
    std::optional<solvers::ACResult> ac_;
    std::map<SimMode, std::vector<MeasureResult>> measured_;
};

void add_operating_point(NetlistRunResult& run, const circuit::CircuitGraph& circuit,
                         const SimulationConfig& config, const DenseVector& solution) {
    const auto nodes = circuit.get_node_names();
    const auto branches = circuit.branch_names();
    const output::SavedSignals saved(config.output, nodes, branches, circuit.probe_nodes(), circuit.device_value_names());
    const auto split = solution.begin() + static_cast<std::ptrdiff_t>(std::min(nodes.size() - 1, solution.size()));
    auto add = [&](char kind, const std::vector<std::string>& names, const DenseVector& values) {
        for (std::size_t k = 0; k < names.size() && k < values.size(); ++k) {
            run.names.push_back(names[k].starts_with('@') ? names[k] : fmt::format("{}({})", kind, names[k]));
            run.values.push_back(values[k]);
        }
    };
    auto node_names = saved.node_names();
    node_names.erase(node_names.begin());  // the ground
    add('v', node_names, saved.nodes(DenseVector(solution.begin(), split)));
    add('i', saved.branch_names(), saved.branches(DenseVector(split, solution.end()), circuit.device_values(solution)));
}

const char* name_of(SimMode analysis) {
    return analysis == SimMode::TRANSIENT ? "TRAN" : analysis == SimMode::AC ? "AC" : "DC";
}

/// The .MEASURE line that an output names. Of several with the name it is the one of
/// the analysis asked for; nothing when no line has the name.
/// @throws std::invalid_argument when that does not tell them apart
const MeasureConfig* measure_named(const std::string& output, const std::vector<MeasureConfig>& measures, SimMode analysis) {
    std::vector<const MeasureConfig*> all, own;
    for (const auto& m : measures) {
        if (!util::equals_icase(m.name, output)) continue;
        all.push_back(&m);
        if (!m.combined && m.analysis_type == analysis) own.push_back(&m);
    }
    if (all.empty()) return nullptr;
    if (all.size() == 1) return all.front();
    if (own.size() == 1) return own.front();
    throw std::invalid_argument(fmt::format("{} .MEASURE lines have the name {}, and {} of them {} of {}: give them different names",
                                            all.size(), output, own.empty() ? "none" : std::to_string(own.size()),
                                            own.size() > 1 ? "are" : "is", name_of(analysis)));
}

std::vector<Real> outputs_of(circuit::CircuitGraph& circuit, const SimulationConfig& config, SimMode signals,
                             const std::vector<std::string>& outputs) {
    Analyses analyses(circuit, config);
    std::vector<Real> values;
    for (const auto& output : outputs) {
        const auto* line = measure_named(output, config.measures, signals);
        if (!line) {
            if (output.find('(') == std::string::npos && !output.starts_with('@')) {
                throw std::invalid_argument(fmt::format("{} is neither a .MEASURE nor v(<node>) or i(<source>)", output));
            }
            values.push_back(analyses.signal(signals, output));
        } else {
            for (const auto mode : line->combined ? measure::analyses_needed(config.measures, *line)
                                                  : std::set{line->analysis_type}) {
                if (!analyses.has_measured(mode)) {
                    throw std::invalid_argument(fmt::format("the netlist has no analysis for .MEASURE {}", output));
                }
                analyses.measures(mode);
            }
            const auto results = line->combined ? analyses.combined_measures() : analyses.measures(line->analysis_type);
            const MeasureResult* found = nullptr;
            for (const auto& m : results) {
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
    // The measures by names that differ: with the analysis where several of those asked for
    // have one of the name, and with a number where even that leaves two
    const auto asked_for = [&](const MeasureConfig& line) {
        const auto needed = line.combined ? measure::analyses_needed(config.measures, line) : std::set{line.analysis_type};
        return std::ranges::all_of(needed, [&](SimMode mode) { return request.analyses.contains(mode); });
    };
    std::map<std::string, std::set<std::string>> kinds;
    for (const auto& line : config.measures) {
        if (asked_for(line)) kinds[util::to_upper_copy(line.name)].insert(line.combined ? "PARAM" : name_of(line.analysis_type));
    }
    const auto add_measure = [&](const MeasureResult& m, const std::string& kind, const std::string& outer) {
        std::vector<std::string> marks;
        if (kinds[util::to_upper_copy(m.name)].size() > 1) marks.push_back(kind);
        if (!outer.empty()) marks.push_back(outer);
        const auto name = marks.empty() ? m.name : fmt::format("{} ({})", m.name, fmt::join(marks, "; "));
        auto own = name;
        for (int k = 2; std::ranges::contains(run.names, own); ++k) own = fmt::format("{} #{}", name, k);
        run.names.push_back(std::move(own));
        run.values.push_back(m.success ? m.value : kNone);
    };
    for (const auto mode : {SimMode::DC, SimMode::TRANSIENT, SimMode::AC}) {
        if (!request.analyses.contains(mode) || !analyses.has_measured(mode)) continue;
        attempt([&] {
            const auto& measures = analyses.measures(mode);
            std::vector<Real> outer;
            for (const auto& m : measures) {
                if (m.outer_sweep_value) outer.push_back(*m.outer_sweep_value);
            }
            const auto labels = util::distinct_labels(outer);
            for (const auto& m : measures) {
                add_measure(m, name_of(mode), m.outer_sweep_value ? fmt::format("{} = {}", config.dc_sweep.nested_sweep->source_name,
                                                                                labels.at(*m.outer_sweep_value)) : "");
            }
        });
    }
    // The measures of several analyses, if all that they need were asked for
    attempt([&] {
        for (const auto& m : analyses.combined_measures()) {
            const auto line = std::ranges::find_if(config.measures, [&](const auto& c) {
                return c.combined && c.name == m.name;
            });
            if (asked_for(*line)) add_measure(m, "PARAM", "");
        }
    });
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
        auto config = *config_;
        set_device_parameters(*circuit_, config, values);
        return outputs_of(*circuit_, config, signals, outputs);
    }
    const auto with = [](NetlistRunRequest request, const Values& given) {
        for (const auto& [name, value] : given) {
            std::erase_if(request.parameters, [&](const auto& p) { return util::equals_icase(p.first, name); });
            request.parameters[name] = value;
        }
        return request;
    };
    Netlist netlist(with(request_, values));
    auto& config = netlist.parsed.config;
    // The values are those of the netlist as it stands. A sweep of the
    // temperature or of a parameter moves each as it moves the value that the
    // netlist gives; a parameter that it sweeps has the values of the sweep.
    const auto netlist_at = [&](const Values& swept, Real kelvin) {
        auto there = with(request_, swept);
        there.temperature = kelvin;
        std::vector<std::string> names;
        for (const auto& value : values) names.push_back(value.first);
        const auto own = values_of(names);
        auto moved = OutputEvaluator(there).values_of(names);
        for (auto& [name, value] : moved) {
            if (std::ranges::any_of(swept, [&](const auto& p) { return util::equals_icase(p.first, name); })) continue;
            value = moved_with(values.at(name), own.at(name), value);
        }
        const auto again = std::make_shared<Netlist>(with(there, moved));
        return NetlistReading{{again, again->parsed.circuit.get()}, {again, &again->parsed.config}};
    };
    config.read_with_parameters = netlist_at;
    if (config.read_at_temperature) config.read_at_temperature = [&](Real kelvin) { return netlist_at({}, kelvin); };
    return outputs_of(*netlist.parsed.circuit, config, signals, outputs);
}

}  // namespace kirimaspice::analysis

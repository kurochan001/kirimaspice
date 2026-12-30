// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Resolve expressions against scalars, waveforms and the results of prior analyses.
#include "control_bindings.hpp"
#include "control_syntax.hpp"
#include "current_probes.hpp"
#include "directives.hpp"
#include "parse_state.hpp"
#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/voltage_source.hpp"
#include "kirimaspice/solvers/output_signal.hpp"
#include "kirimaspice/util/expression_constants.hpp"
#include "kirimaspice/util/expression_functions.hpp"
#include "kirimaspice/util/expression_names.hpp"
#include "kirimaspice/util/expression_operators.hpp"
#include "kirimaspice/util/quiet_log.hpp"
#include "kirimaspice/util/source_syntax.hpp"
#include "kirimaspice/util/units.hpp"

#include <fmt/ranges.h>
#include <spdlog/spdlog.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <numbers>
#include <ranges>
#include <type_traits>

namespace kirimaspice::parser {

void assign_control_value(std::map<std::string, Real>& variables,
                          parser::ExpressionEvaluator& evaluator,
                          const std::string& name, Real value) {
    const auto prior = find_control_name(variables, name);
    if (prior == variables.end()) variables.emplace(name, value);
    else prior->second = value;
    evaluator.set_variable(name, value);
}

// A number as print and echo write it, by the format of one: 0.5 or 0.5,-0.2
std::string printed(const CommandValue& number, fmt::string_view format) {
    const auto one = [&](Real value) { return fmt::vformat(format, fmt::make_format_args(value)); };
    return number.complex ? one(number.value.real()) + "," + one(number.value.imag()) : one(number.value.real());
}

bool ControlBindings::has_lines_with_phase(const SimulationConfig& config) {
    return std::ranges::any_of(config.output.print_ac_signals, names_phase) || std::ranges::any_of(config.measures, [](const auto& m) {
        return m.analysis_type == SimMode::AC && (names_phase(m.signal) || names_phase(m.trig_signal) || names_phase(m.targ_signal) ||
                                                  names_phase(m.when_signal) || names_phase(m.when_against));
    });
}

void ControlBindings::assign_scalar(const std::string& name, const CommandValue& value) {
    const auto key = util::to_upper_copy(name);
    if (current) plot_variables[current->name].waveforms.erase(key);
    const bool constant = is_for_constants(key);
    if (constant) {
        constants[key] = value;
        constant_waveforms.erase(key);
    }
    // A measure of the plot that has not given the constant its value stands before it
    if (current && (!constant || (has_measure(key) && !is_measured_constant(*current, key)))) {
        plot_variables[current->name].scalars[key] = value;
    }
}

bool ControlBindings::is_measured_constant(const Plot& plot, const std::string& key) const {
    const auto known = plot_variables.find(plot.name);
    return known != plot_variables.end() && known->second.measured_constants.contains(key);
}

void ControlBindings::take_name_of_variable(const Plot& plot, const std::string& name) {
    const auto key = util::to_upper_copy(name);
    auto& own = plot_variables[plot.name];
    own.scalars.erase(key);
    own.waveforms.erase(key);
    own.measured_constants.erase(key);
    const bool constant = is_constant(key);
    if (!constant && !complex_numbers.contains(key) && find_control_name(variables, name) == variables.end()) return;
    Real value = 0.0;
    try {
        value = result_of(plot).measure(every_measure(plot), key, request_of(plot).waveforms);
    } catch (const std::runtime_error& e) {
        spdlog::debug("{}: {}", name, e.what());  // the output of the analysis has the message
        return;
    }
    complex_numbers.erase(key);
    if (constant) {
        constants[key] = {value};
        constant_waveforms.erase(key);
        own.measured_constants.insert(key);
        assign_control_value(variables, evaluator(), name, value);
    } else {
        forget_number(name);
    }
}

void ControlBindings::assign_waveform(const std::string& name, const CommandResult& value) {
    const auto key = util::to_upper_copy(name);
    const bool constant = is_for_constants(key);
    const bool own_scale = !constant && !current->kind;
    auto named = std::make_shared<ComputedWaveform>(own_scale ? with_scale(value, current->name) : *value.waveform);
    named->title = name;
    if (!named->scale && constant) {
        named->scale = std::make_shared<WaveformScale>(result_named(value.plot).scale());
    } else if (!named->scale && named->values.size() != result().points()) {
        throw std::runtime_error(fmt::format("the waveform has {} points, and {} has {}", named->values.size(),
                                             result().plot(), result().points()));
    }
    keep_waveform(key, std::move(named), constant);
    if (elsewhere) return;
    complex_numbers.erase(key);
    forget_number(name);
}

ComputedWaveform ControlBindings::with_scale(const CommandResult& value, const std::string& plot) const {
    auto waveform = *value.waveform;
    if (waveform.scale && waveform.scale->plot.empty()) return waveform;  // numbers
    auto scale = waveform.scale ? *waveform.scale : result_named(value.plot).scale();
    scale.plot = plot;
    scale.whole = false;
    waveform.scale = std::make_shared<WaveformScale>(std::move(scale));
    return waveform;
}

void ControlBindings::keep_waveform(const std::string& key, std::shared_ptr<const ComputedWaveform> waveform, bool constant) {
    if (constant) {
        constants.erase(key);
        for (auto& [plot, there] : plot_variables) there.measured_constants.erase(key);
        constant_waveforms[key] = waveform;
    }
    if (!current) return;
    auto& own = plot_variables[current->name];
    own.scalars.erase(key);
    own.waveforms.erase(key);
    // A measure of the plot stands before what outlasts the plot
    if (!constant || has_measure(key)) own.waveforms[key] = std::move(waveform);
}

void ControlBindings::assign_points(const std::string& name, const std::string& index, const CommandResult& value) {
    const auto key = util::to_upper_copy(name);
    const auto waveform = waveform_named(key);
    const bool number = !waveform && (scalar_value(key) || find_control_name(variables, name) != variables.end() ||
                                      complex_numbers.contains(key));
    if (!waveform && !number) {
        if (name.contains('(') || (current && names_scale({.names = {name}}))) {
            throw std::runtime_error(fmt::format("{0} is a result of the analysis, which stays as it is: let p={0} makes a variable", name));
        }
        throw std::runtime_error(fmt::format("there is no variable {0}: let {0}=vector(5) or unitvec(5) makes one with 5 points", name));
    }
    const auto [first, last] = points_named(name, index, waveform ? waveform->values.size() : 1);
    const auto count = last - first + 1, given = value.number ? 1 : value.waveform->values.size();
    if (given != count) {
        throw std::runtime_error(fmt::format("the value has {} point{}, and {}[{}] takes {}", given, given == 1 ? "" : "s", name, index, count));
    }
    const bool complex = value.number ? value.number->complex : value.waveform->complex;
    const auto before = waveform ? std::nullopt : variable(name);
    if (complex && !(waveform ? waveform->complex : before->number->complex)) {
        throw std::runtime_error(fmt::format("{0} has real numbers, and the value is complex: let {0}=(1,0)*{0} makes it complex", name));
    }
    if (!waveform) {
        assign_number(name, {value.number->value, before->number->complex});
        return;
    }
    // In place, unless more than the variable holds it: a loop may assign each point
    const auto changed = waveform.use_count() == 2 ? std::const_pointer_cast<ComputedWaveform>(waveform)
                                                   : std::make_shared<ComputedWaveform>(*waveform);
    for (std::size_t k = 0; k < count; ++k) changed->values[first + k] = value.number ? value.number->value : value.waveform->values[k];
    const bool own = current && waveform_variable(key, current->name) == waveform;
    const bool constant = constant_waveforms.contains(key) && constant_waveforms.at(key) == waveform;
    if (constant) constant_waveforms[key] = changed;
    if (own) plot_variables[current->name].waveforms[key] = changed;
}

std::pair<std::size_t, std::size_t> ControlBindings::points_named(const std::string& name, const std::string& index, std::size_t points) const {
    std::size_t colon = std::string::npos;
    int depth = 0;
    for (std::size_t k = 0; k < index.size(); ++k) {
        depth += (index[k] == '(' || index[k] == '[') - (index[k] == ')' || index[k] == ']');
        if (depth == 0 && index[k] == ',') {
            throw std::runtime_error(fmt::format("{0}[1] names one point, and {0}[1:2] several", name));
        }
        if (depth == 0 && index[k] == ':') colon = k;
    }
    const auto place = [&](const std::string& text) {
        const Real k = std::floor(evaluate(text) + 0.5);  // the nearest one, as when it is read
        if (!(k >= 0.0 && k < static_cast<Real>(points))) {
            throw std::runtime_error(fmt::format("there is no point {}, {} has {}", k, name,
                                                 points == 1 ? "only 0" : fmt::format("0 to {}", points - 1)));
        }
        return static_cast<std::size_t>(k);
    };
    const auto first = place(index.substr(0, colon));
    const auto last = colon == std::string::npos ? first : place(index.substr(colon + 1));
    if (last < first) throw std::runtime_error(fmt::format("{}[{}:{}] ends before it begins", name, first, last));
    return {first, last};
}

std::shared_ptr<const ComputedWaveform> ControlBindings::waveform_variable(const std::string& key, const std::string& plot) const {
    const auto variables_there = plot_variables.find(plot);
    if (variables_there == plot_variables.end()) return nullptr;
    const auto found = variables_there->second.waveforms.find(key);
    if (found == variables_there->second.waveforms.end()) return nullptr;
    // Those of setplot new have scales of their own, but for that of setscale
    const auto chosen = scales.find(plot);
    const auto* there = chosen == scales.end() ? nullptr : plot_named(plot);
    if (!there || there->kind || found->second->values.size() != chosen->second->x.size()) return found->second;
    auto waveform = std::make_shared<ComputedWaveform>(*found->second);
    waveform->scale = chosen->second;
    return waveform;
}

void ControlBindings::choose_scale(const Plot& plot, std::shared_ptr<const WaveformScale> scale) {
    if (scale) scales[plot.name] = scale;
    else scales.erase(plot.name);
    if (const auto known = results.find(plot.name); known != results.end()) known->second.choose_scale(std::move(scale));
}

std::optional<std::string> ControlBindings::chosen_quantity(const std::string& plot, const std::string& signal) const {
    const auto there = quantities.find(plot);
    if (there == quantities.end()) return std::nullopt;
    const auto found = there->second.find(util::to_upper_copy(signal));
    return found == there->second.end() ? std::nullopt : std::optional(found->second);
}

std::shared_ptr<const ComputedWaveform> ControlBindings::waveform_named(const std::string& key) const {
    if (current) {
        if (auto waveform = waveform_variable(key, current->name)) return waveform;
    }
    const auto constant = constant_waveforms.find(key);
    if (constant == constant_waveforms.end() || (current && scalar_of(*current, key))) return nullptr;
    return constant->second;
}

void ControlBindings::assign_number(const std::string& name, const CommandValue& value) {
    assign_scalar(name, value);
    if (elsewhere) return;
    const auto key = util::to_upper_copy(name);
    if (std::ranges::contains(kGridVariables, key)) return;  // for linearize only: no name of an expression
    if (value.complex) {
        forget_number(name);
        complex_numbers[key] = value.value;
    } else {
        complex_numbers.erase(key);
        assign_control_value(variables, evaluator(), name, value.value.real());
    }
}

void ControlBindings::forget_number(const std::string& name) {
    const auto prior = find_control_name(variables, name);
    if (prior == variables.end()) return;
    variables.erase(prior);
    const auto& parameters = now().config.global_params;
    const auto parameter = find_control_name(parameters, name);
    if (parameter == parameters.end()) evaluator().remove_variable(name);
    else evaluator().set_variable(name, parameter->second);
}

std::optional<CommandValue> ControlBindings::scalar_value(const std::string& key) const {
    if (current) {
        if (waveform_variable(key, current->name)) return std::nullopt;  // that has taken the name
        if (const auto value = scalar_of(*current, key)) return value;
    }
    if (const auto it = constants.find(key); it != constants.end()) return it->second;
    return std::nullopt;
}

std::optional<CommandValue> ControlBindings::scalar_of(const Plot& plot, const std::string& key) const {
    if (is_measured_constant(plot, key)) return constants.at(key);
    if (const auto known = plot_variables.find(plot.name); known != plot_variables.end()) {
        if (const auto it = known->second.scalars.find(key); it != known->second.scalars.end()) return it->second;
    }
    if (has_measure(key, plot)) return CommandValue{result_of(plot).measure(every_measure(plot), key, request_of(plot).waveforms)};
    return std::nullopt;
}

AnalysisRequest& ControlBindings::request_of(const Plot& plot) const {
    auto before = plot.nth;
    return *std::ranges::find_if(requests_of(plot), [&](const auto& request) {
        return request.kind == plot.kind && before-- == 0;
    });
}

std::vector<MeasureConfig> ControlBindings::measures(const Plot& plot) const {
    using Kind = AnalysisRequest::Kind;
    const auto& config = readings[plot.reading]->config;
    const auto& sweeps = config.control_sweeps;
    const auto of = [&](const auto& requests, SimMode mode) {
        using Request = std::decay_t<decltype(requests.front())>;
        const auto& request = request_of(plot);
        auto all = solvers::commands_of(requests, request.index, &Request::first_measure, config.measures, request.derived);
        std::erase_if(all, [&](const auto& measure) { return measure.analysis_type != mode; });
        return all;
    };
    if (!plot.kind) return {};
    switch (*plot.kind) {
        case Kind::DC: return of(sweeps.dc, SimMode::DC);
        case Kind::TRAN: return of(sweeps.tran, SimMode::TRANSIENT);
        case Kind::AC: return of(sweeps.ac, SimMode::AC);
        default: return request_of(plot).measures;
    }
}

void ControlBindings::write_values_of_measures(const Plot& plot, std::vector<std::string>& args, bool own_x) const {
    const auto& own = request_of(plot).measures;
    if (own.empty() && !own_x) return;
    const auto all = measures(plot);
    for (std::size_t k = 2; k < args.size(); ++k) {
        args[k] = util::substitute_names(args[k], [&](const std::string& name) -> std::optional<std::string> {
            const auto named = [&](const auto& measure) { return util::equals_icase(measure.name, name); };
            if (std::ranges::any_of(own_x ? own : all, named) || std::ranges::none_of(own_x ? all : own, named)) return std::nullopt;
            return fmt::format("{:.17g}", result_of(plot).measure(every_measure(plot), name, request_of(plot).waveforms));
        });
    }
}

std::vector<MeasureConfig> ControlBindings::every_measure(const Plot& plot) const {
    auto all = measures(plot);
    if (!plot.kind) return all;
    for (const auto& own : request_of(plot).measures) {
        if (std::ranges::none_of(all, [&](const auto& known) { return known.over && util::equals_icase(known.name, own.name); })) all.push_back(own);
    }
    return all;
}

bool ControlBindings::has_measure(const std::string& name, const Plot& plot) const {
    return std::ranges::any_of(every_measure(plot), [&](const auto& measure) { return util::equals_icase(measure.name, name); });
}

bool ControlBindings::has_names(const Plot& plot) {
    using Kind = AnalysisRequest::Kind;
    static const std::set<Kind> kOfSignals = {Kind::OP, Kind::DC, Kind::TRAN, Kind::AC, Kind::DISTO};
    return plot.kind && !kOfSignals.contains(*plot.kind);
}

const PlotResult& ControlBindings::result_of(const Plot& plot) const {
    if (const auto known = results.find(plot.name); known != results.end()) return known->second;
    using Kind = AnalysisRequest::Kind;
    if (!plot.kind) throw std::runtime_error(fmt::format("{} has variables only, and no signals of the circuit", plot.name));
    auto& netlist = *readings[plot.reading];
    if (!netlist.read_for_analysis) throw CommandsEnd{};
    auto& request = request_of(plot);
    try {
        netlist.alterations.select(request);
        const auto reading = netlist.read_for_analysis();
        if (!request.result) {
            request.result = std::make_shared<solvers::RequestedAnalysis>(solvers::run_requested_analysis(
                *reading.circuit, *reading.config, netlist.config, netlist.config.control_sweeps, request));
        }
        netlist.alterations.restore_final();
        if (request.result->status == ConvergenceStatus::SUCCESS) {
            const auto* sweep = plot.kind == Kind::DC ? &netlist.config.control_sweeps.dc[request.index].sweep : nullptr;
            std::optional<solvers::NamedResults> named;
            if (has_names(plot)) named = solvers::named_results(*reading.circuit, netlist.config, request, *request.result).at(plot.part);
            auto& result = results.emplace(plot.name, PlotResult(plot.name, reading, request.result, sweep, std::move(named), plot.part)).first->second;
            if (const auto chosen = scales.find(plot.name); chosen != scales.end()) result.choose_scale(chosen->second);
            return result;
        }
    } catch (const std::exception& e) {
        spdlog::debug("{}: {}", plot.name, e.what());
        netlist.alterations.restore_final();
    }
    throw CommandsEnd{};
}

const ControlBindings::Plot* ControlBindings::plot_with_result(const Plot& plot, const std::string& name) const {
    if (!has_names(plot)) return nullptr;
    if (result_of(plot).named()->find(name)) return plot_named(plot.name);
    if (plot.kind != AnalysisRequest::Kind::NOISE) return nullptr;
    const auto other = std::ranges::find_if(plots, [&](const auto& one) {
        return one.kind == plot.kind && one.nth == plot.nth && one.reading == plot.reading && one.part != plot.part;
    });
    return other != plots.end() && result_of(*other).named()->find(name) ? &*other : nullptr;
}

const ControlBindings::Plot* ControlBindings::plot_with_names_of(const Plot& plot, const std::string& signal) const {
    if (!has_names(plot)) return nullptr;
    if (const auto* with = plot_with_result(plot, signal)) return with;
    for (const auto& name : names_of_expression(signal).names) {
        if (const auto* with = plot_with_result(plot, name)) return with;
    }
    return nullptr;
}

std::optional<CommandResult> ControlBindings::named_result(const std::string& name) const {
    const Plot* plot = current ? plot_with_result(*current, name) : nullptr;
    std::string own = name;
    if (const auto dot = name.find('.'); !plot && dot != std::string::npos) {
        if (const auto* named = plot_named(name.substr(0, dot))) {
            own = name.substr(dot + 1);
            plot = plot_with_result(*named, own);
        }
    }
    if (!plot) return std::nullopt;
    const auto& result = result_of(*plot);
    auto known = result.named()->find(own);
    if (result.points() == 1) return CommandResult{CommandValue{known->values.front(), known->complex}, nullptr, ""};
    return CommandResult{{}, std::move(known), plot->name};
}

std::optional<CommandResult> ControlBindings::result_with_brackets(const std::string& call) const {
    auto known = named_result(call);
    if (!known && current && current->kind == AnalysisRequest::Kind::PZ && (call.starts_with("pole(") || call.starts_with("zero("))) {
        throw std::runtime_error(fmt::format("{} is not in {}, which has {}", call, current->name, result().known_names()));
    }
    return known;
}

CommandResult ControlBindings::value_of_signal(const std::string& signal) const {
    if (current && has_names(*current) && !has_value(*current, signal, true)) {
        if (auto known = named_result(signal)) return *known;
    }
    return evaluate_signal(with_node_names(functions.written_out(signal), true));
}

CommandResult ControlBindings::evaluate_signal(const std::string& signal) const {
    const auto names = names_of_expression(signal).names;
    const bool alone = current && has_names(*current) && names.size() == 1 && names.front() == signal && !is_scale(*current, signal);
    const auto& parameters = now().config.global_params;
    if (alone && !variable(signal) && find_control_name(parameters, signal) == parameters.end()) {
        throw std::runtime_error(fmt::format("{} is not in {}, which has {}", signal, current->name, result().known_names()));
    }
    return evaluate_command(signal, sources());
}

std::string ControlBindings::several_points(const std::string& name, const ComputedWaveform& waveform) {
    return fmt::format("is a waveform of {} points: take one of them, let x={}[0], or its vecmax()", waveform.values.size(), name);
}

const PlotResult& ControlBindings::result() const {
    if (!current) throw std::runtime_error("there is no analysis before the command");
    return result_of(*current);
}

const ControlBindings::Plot* ControlBindings::plot_to_measure(const std::string& analysis) const {
    using Kind = AnalysisRequest::Kind;
    // The plot of fft is one of sp too, as in ngspice-47
    static const std::map<std::string, std::set<Kind>> kKinds = {
        {"DC", {Kind::DC}}, {"TRAN", {Kind::TRAN}}, {"AC", {Kind::AC}}, {"SP", {Kind::SP, Kind::SPECTRUM}}};
    const auto kinds = kKinds.find(util::to_upper_copy(analysis));
    if (kinds == kKinds.end() || !on_analysis_plot) return nullptr;
    const auto fits = [&](const Plot& plot) {
        return plot.kind && plot.reading == measured &&
               (kinds->second.contains(*plot.kind) || (plot.kind == Kind::LOADED && is_loaded(plot, kinds->first)));
    };
    if (current && fits(*current)) return plot_named(current->name);
    const auto found = std::ranges::find_if(plots.rbegin(), plots.rend(), fits);
    return found == plots.rend() ? nullptr : &*found;
}

bool ControlBindings::is_loaded(const Plot& plot, const std::string& analysis) const {
    const auto& result = result_of(plot);
    if (result.named()->frequencies.empty()) return false;
    if (analysis == "TRAN") return result.is_scale("time");
    const bool frequencies = result.is_scale("frequency");
    return analysis == "DC" ? !frequencies && !result.is_scale("time") : frequencies;
}

const ControlBindings::Plot* ControlBindings::plot_named(const std::string& name) const {
    const auto found = std::ranges::find_if(plots, [&](const auto& plot) { return util::equals_icase(plot.name, name); });
    return found == plots.end() ? nullptr : &*found;
}

const PlotResult& ControlBindings::result_named(const std::string& name) const {
    if (const auto* plot = plot_named(name)) return result_of(*plot);
    throw std::runtime_error(no_plot(name));
}

std::string ControlBindings::no_plot(const std::string& name) const {
    return fmt::format("no analysis before the command has the plot {} ({})", name,
                       fmt::join(plots | std::views::transform(&Plot::name), ", "));
}

ExpressionSources ControlBindings::sources() const {
    return {[this]() -> const PlotResult& { return result(); },
            [this](const std::string& name) -> const PlotResult& { return result_named(name); },
            [this](const std::string& name) { return variable(name); },
            [this](const std::string& call) { return result_with_brackets(call); },
            [this](const std::string& name) {
                const auto& functions = now().config.global_funcs;
                return std::ranges::any_of(functions, [&](const auto& own) { return util::equals_icase(own.first, name); });
            },
            [this](const std::string& expression) { return evaluator().evaluate(control_comparisons(expression)); },
            [this]() { return std::pair<const circuit::CircuitGraph&, const SimulationConfig&>(*now().circuit, now().config); },
            &functions};
}

std::optional<CommandResult> ControlBindings::variable(const std::string& name) const {
    const auto number = [](const CommandValue& value) { return CommandResult{value, nullptr, ""}; };
    if (const auto dot = name.find('.'); dot != std::string::npos) {
        const auto* plot = plot_named(name.substr(0, dot));
        const std::string own = name.substr(dot + 1), key = util::to_upper_copy(own);
        if (!plot && names_constant(name)) {
            if (const auto it = constant_waveforms.find(key); it != constant_waveforms.end()) return CommandResult{{}, it->second, ""};
            if (const auto it = constants.find(key); it != constants.end()) return number(it->second);
            if (const auto it = kConstantValues.find(key); it != kConstantValues.end()) return number({it->second});
            throw std::runtime_error(fmt::format("{} has no variable {}", kConstants, own));
        }
        if (!plot) return named_result(name);  // onoise_x1.r1
        if (auto waveform = waveform_variable(key, plot->name)) return CommandResult{{}, std::move(waveform), plot->kind ? plot->name : ""};
        if (const auto value = scalar_of(*plot, key)) return number(*value);
        if (auto known = named_result(name)) return known;
        const auto* there = plot->kind ? &result_of(*plot) : nullptr;
        if (!there || !there->is_scale(own)) throw std::runtime_error(fmt::format("{} has no variable {}", plot->name, own));
        return CommandResult{{}, std::make_shared<ComputedWaveform>(there->values(own, 0, there->points())), plot->name};
    }
    const auto key = util::to_upper_copy(name);
    if (auto waveform = waveform_named(key)) return CommandResult{{}, std::move(waveform), current && current->kind ? current->name : ""};
    if (const auto value = scalar_value(key)) return number(*value);
    const auto known = find_control_name(variables, name);
    if (known != variables.end()) return number({known->second});
    if (const auto complex = complex_numbers.find(key); complex != complex_numbers.end()) return number({complex->second, true});
    const auto& parameters = now().config.global_params;
    const bool parameter = find_control_name(parameters, name) != parameters.end();
    if (auto known = parameter ? std::nullopt : named_result(name)) return known;
    if (const auto* plot = plot_with_waveform(key); plot && !parameter) {
        throw std::runtime_error(fmt::format("{0} is a waveform of {1}: read it as {1}.{0}, or behind setplot {1}", name, plot->name));
    }
    if (is_imaginary_unit(name)) return number({Complex(0.0, 1.0), true});
    if (const auto value = constant_named(name)) return number({*value});
    return std::nullopt;
}

std::optional<Real> ControlBindings::constant_named(const std::string& name) const {
    const auto& parameters = now().config.global_params;
    const auto known = kConstantValues.find(util::to_upper_copy(name));
    const bool other = find_control_name(variables, name) != variables.end() || find_control_name(parameters, name) != parameters.end();
    return known == kConstantValues.end() || other ? std::nullopt : std::optional(known->second);
}

bool ControlBindings::names_constant(const std::string& name) {
    const auto dot = name.find('.');
    return dot != std::string::npos && util::equals_icase(name.substr(0, dot), kConstants);
}

bool ControlBindings::is_imaginary_unit(const std::string& name) const {
    const auto& parameters = now().config.global_params;
    return util::equals_icase(name, "i") && find_control_name(variables, name) == variables.end() &&
           find_control_name(parameters, name) == parameters.end();
}

const ControlBindings::Plot* ControlBindings::plot_with_waveform(const std::string& key) const {
    const auto found = std::ranges::find_if(plots.rbegin(), plots.rend(),
                                            [&](const auto& plot) { return waveform_variable(key, plot.name) != nullptr; });
    return found == plots.rend() ? nullptr : &*found;
}

bool ControlBindings::reads_results(const ExpressionNames& names) const {
    return (current && has_names(*current)) || names.signals || names.points || names.of_waveforms || names_scale(names) || names_waveform(names) ||
           names_scalar_of_plot(names) || names_complex(names) || (functions.degrees && names.functions) ||
           std::ranges::any_of(names.names, [&](const auto& name) { return constant_named(name).has_value(); });
}

bool ControlBindings::names_complex(const ExpressionNames& names) const {
    return std::ranges::any_of(names.names, [&](const auto& name) {
        return complex_numbers.contains(util::to_upper_copy(name)) || is_imaginary_unit(name);
    });
}

bool ControlBindings::names_scalar_of_plot(const ExpressionNames& names) const {
    const auto known = current ? plot_variables.find(current->name) : plot_variables.end();
    return known != plot_variables.end() && std::ranges::any_of(names.names, [&](const auto& name) {
        return known->second.scalars.contains(util::to_upper_copy(name));
    });
}

bool ControlBindings::is_scale(const Plot& plot, const std::string& name) const {
    using Kind = AnalysisRequest::Kind;
    static const std::set<Kind> kOfFrequency = {Kind::AC, Kind::SPECTRUM, Kind::DISTO, Kind::SP, Kind::AC_SENS, Kind::NOISE};
    if (plot.kind == Kind::TRAN) return util::equals_icase(name, "time");
    if (plot.kind == Kind::LOADED) return result_of(plot).is_scale(name);
    const bool totals = plot.kind == Kind::NOISE && plot.part > 0;
    return plot.kind && kOfFrequency.contains(*plot.kind) && !totals && util::equals_icase(name, "frequency");
}

bool ControlBindings::names_scale(const ExpressionNames& names) const {
    return current && std::ranges::any_of(names.names, [&](const auto& name) { return is_scale(*current, name); });
}

std::string ControlBindings::with_node_names(const std::string& expression, bool signal) const {
    if (!current) return expression;
    return replace_names_of_expression(expression, [&](const std::string& name, bool alone) {
        const Plot* plot = &*current;
        std::string own = name;
        if (const auto dot = name.find('.'); dot != std::string::npos) {
            if (const auto* named = plot_named(name.substr(0, dot))) {
                plot = named;
                own = name.substr(dot + 1);
            }
        }
        const std::string prefix = name.substr(0, name.size() - own.size());
        if (has_value(*plot, own, prefix.empty())) return name;
        const bool result = plot_with_result(*plot, own) != nullptr;
        if (!result && !has_node(*plot, own)) return name;
        const auto& parameters = now().config.global_params;
        if (prefix.empty() && !(signal && alone) && find_control_name(parameters, own) != parameters.end()) {
            if (ambiguous.insert(util::to_upper_copy(own)).second) {
                spdlog::warn("{0} is a parameter and a {1}: {2} takes the parameter; write {3} for the {4}", own,
                             result ? "result of " + plot->name : "node of the netlist", util::trim_copy(expression),
                             result ? plot->name + "." + own : "v(" + own + ")", result ? "result" : "node");
            }
            return name;
        }
        return result ? name : prefix + "v(" + own + ")";
    }, [&](const std::string& call) { return named_result(call).has_value(); });
}

bool ControlBindings::has_value(const Plot& plot, const std::string& name, bool bare) const {
    const auto key = util::to_upper_copy(name);
    const auto known = plot_variables.find(plot.name);
    if (known != plot_variables.end() && (known->second.scalars.contains(key) || known->second.waveforms.contains(key))) return true;
    if (is_scale(plot, name) || has_measure(name, plot)) return true;
    return bare && (is_constant(key) || complex_numbers.contains(key) || find_control_name(variables, name) != variables.end());
}

bool ControlBindings::has_node(const Plot& plot, const std::string& name) const {
    if (!plot.kind) return false;
    const auto& circuit = std::as_const(*readings[plot.reading]->circuit);
    if (circuit.has_node(name)) return true;
    return !circuit.subcircuits().get_instances().empty() && result_of(plot).netlist().circuit->has_node(name);
}

bool ControlBindings::names_waveform(const ExpressionNames& names) const {
    return std::ranges::any_of(names.names, [&](const auto& name) {
        const auto key = util::to_upper_copy(name);
        return has_measure(name) || constant_waveforms.contains(key) || plot_with_waveform(key) ||
               plot_named(name.substr(0, name.find('.'))) || names_constant(name);
    });
}

CommandResult ControlBindings::evaluate_any(const std::string& given) const {
    const auto expression = with_node_names(functions.written_out(given), false);
    if (reads_results(names_of_expression(expression))) return evaluate_command(expression, sources());
    return {CommandValue{number_of(expression)}, nullptr, ""};
}

Real ControlBindings::evaluate(const std::string& given) const {
    const auto expression = with_node_names(functions.written_out(given), false);
    if (reads_results(names_of_expression(expression))) return evaluate_number(expression, sources());
    return number_of(expression);
}

Real ControlBindings::number_of(const std::string& expression) const {
    return evaluator().evaluate(control_comparisons(util::PowersFromTheRight::bracketed(expression)));
}

ControlBindings::Column ControlBindings::column(const std::string& given, std::optional<AnalysisRequest::Kind> kind) const {
    using Kind = AnalysisRequest::Kind;
    const bool variables_only = current && !current->kind;
    const bool named = current && has_names(*current);
    if (named && !has_value(*current, given, true)) {
        // Also an expression whose spectrum fft has given, v(a)*2
        if (const auto known = named_result(given); known && (known->number || known->plot == current->name)) {
            return {"", known->number, known->waveform ? with_chosen_scale(known->waveform) : nullptr};
        }
    }
    const std::string text = functions.written_out(given);
    const bool written_out = text != given;  // f(v(b)) of define, which keeps its name
    std::string signal = with_node_names(text, true);
    const auto names = names_of_expression(signal);
    const bool small_signal = kind == Kind::AC || kind == Kind::DISTO;
    const bool own = written_out || names.points || names.of_waveforms || names_waveform(names) || names_complex(names) || names_scalar_of_plot(names) ||
        std::ranges::any_of(names.names, [&](const auto& name) { return find_control_name(variables, name) != variables.end(); }) ||
        (functions.degrees && (names.functions || names_phase(signal))) || is_constant_expression(names);
    const bool rescaled = current && current->kind && scales.contains(current->name);
    const bool expression = !named &&
        (names_scale(names) || names.functions || (small_signal && names.signals && !names.one_signal) ||
         (names.signals && signal.find_first_of("<>=&|") != std::string::npos));
    if (!own && !(current && expression) && !named && !variables_only && !rescaled) return {signal, {}};
    CommandResult value;
    try {
        value = evaluate_signal(signal);
    } catch (const std::runtime_error&) {
        // Behind run, a signal is that of any of its analyses
        if (named && last_analysis.empty() && names.one_signal) return {signal, {}};
        throw;
    }
    if (value.number) return {"", value.number};
    if (written_out) signal = given;
    auto titled = variables_only ? std::make_shared<ComputedWaveform>(with_scale(value, current->name)) : value.waveform;
    if (named && !titled->scale && value.plot != current->name) {
        auto scaled = std::make_shared<ComputedWaveform>(*titled);
        scaled->scale = std::make_shared<WaveformScale>(result_named(value.plot).scale());
        titled = std::move(scaled);
    }
    if (!titled->scale && titled->values.size() != result().points()) {
        throw std::runtime_error(fmt::format("it has {} points, and {} has {}: write it behind setplot {}", titled->values.size(),
                                             result().plot(), result().points(), value.plot));
    }
    if (titled->title != signal) {
        auto copy = std::make_shared<ComputedWaveform>(*titled);
        copy->title = signal;
        titled = std::move(copy);
    }
    if (rescaled && !titled->scale) return {"", {}, with_chosen_scale(std::move(titled))};
    // The table of a distortion has the products of every plot
    const bool apart = named || kind == Kind::DISTO;
    if (apart || (titled->scale && !(current && titled->scale->is_that_of(current->name)))) return {"", {}, std::move(titled)};
    return {reference(std::move(titled)), {}, {}, true};
}

std::shared_ptr<const ComputedWaveform> ControlBindings::with_chosen_scale(std::shared_ptr<const ComputedWaveform> waveform) const {
    const auto chosen = current && current->kind ? scales.find(current->name) : scales.end();
    if (chosen == scales.end() || waveform->scale) return waveform;
    auto scaled = std::make_shared<ComputedWaveform>(*waveform);
    scaled->scale = chosen->second;
    return scaled;
}

bool ControlBindings::names_phase(const std::string& expression) {
    const auto text = util::to_lower_copy(expression);
    for (std::size_t at = 0; (at = text.find("p(", at)) != std::string::npos; ++at) {
        const bool letter = at > 0 && (text[at - 1] == 'v' || text[at - 1] == 'i');
        if (letter && (at == 1 || !std::isalnum(static_cast<unsigned char>(text[at - 2])))) return true;
    }
    return false;
}

bool ControlBindings::is_constant_expression(const ExpressionNames& names) const {
    const auto& parameters = now().config.global_params;
    const auto constant = [&](const std::string& name) { return constant_named(name).has_value(); };
    return !names.signals && !names.points && (!current || std::ranges::any_of(names.names, constant)) &&
           std::ranges::all_of(names.names, [&](const auto& name) {
               return constant(name) || find_control_name(parameters, name) != parameters.end();
           });
}

void ControlBindings::write_out_all(std::vector<std::string>& signals) const {
    for (std::size_t k = signals.size(); k-- > 0;) {
        const auto dot = signals[k].find('.');
        const std::string prefix = dot == std::string::npos ? "" : signals[k].substr(0, dot + 1);
        if (!util::equals_icase(signals[k].substr(prefix.size()), "all")) continue;
        const auto* plot = prefix.empty() ? (current ? &*current : nullptr) : plot_named(prefix.substr(0, dot));
        std::vector<std::string> every;
        if (plot && !plot->kind) every = variables_of(plot->name);
        else if (names_constant(signals[k])) every = variables_of(kConstants);
        else if (plot && prefix.empty() && !plot->signals.empty()) every = plot->signals;
        else if (plot && prefix.empty() && has_names(*plot)) every = result_of(*plot).named()->names();
        else if (plot && prefix.empty() && scales.contains(plot->name)) {
            const auto& result = result_of(*plot);
            every = solvers::every_signal(*result.netlist().circuit);
            if (const auto own = result.own_scale().name; result.is_scale(own)) every.insert(every.begin(), own);
        }
        else continue;
        for (auto& name : every) name.insert(0, prefix);
        signals.erase(signals.begin() + static_cast<std::ptrdiff_t>(k));
        signals.insert(signals.begin() + static_cast<std::ptrdiff_t>(k), every.begin(), every.end());
    }
}

std::vector<std::string> ControlBindings::variables_of(const std::string& plot) const {
    static const PlotVariables kNone;
    const auto known = plot_variables.find(plot);
    const auto& own = known == plot_variables.end() ? kNone : known->second;
    const bool constant = plot == kConstants;
    std::map<std::string, std::string> names;
    for (const auto& [key, value] : constant ? constants : own.scalars) names[key] = util::to_lower_copy(key);
    for (const auto& [key, waveform] : constant ? constant_waveforms : own.waveforms) names[key] = waveform->title;
    std::vector<std::string> list;
    for (const auto& [key, name] : names) list.push_back(name);
    return list;
}

std::string ControlBindings::reference(std::shared_ptr<const ComputedWaveform> waveform) const {
    auto& waveforms = request_for_files(*current).waveforms;
    const auto known = std::ranges::find(waveforms, waveform);
    const auto place = static_cast<std::size_t>(known - waveforms.begin());
    if (known == waveforms.end()) waveforms.push_back(std::move(waveform));
    return solvers::computed_waveform_name(place);
}

void ControlBindings::give_signals(std::vector<std::string>& signals, std::size_t before) const {
    using Kind = AnalysisRequest::Kind;
    auto& sweeps = readings[current->reading]->config.control_sweeps;
    std::vector<std::size_t*> begins;  // of the requests of the kind, in the list
    const auto of = [&](auto& requests) {
        for (auto& request : requests) begins.push_back(&request.first_print);
    };
    switch (*current->kind) {
        case Kind::DC: of(sweeps.dc); break;
        case Kind::TRAN: of(sweeps.tran); break;
        case Kind::AC: of(sweeps.ac); break;
        case Kind::DISTO: of(sweeps.disto); break;
        case Kind::OP:
            for (auto& request : sweeps.order) {
                if (request.kind == Kind::OP) begins.push_back(&request.index);
            }
            break;
        default: return;
    }
    if (current->nth + 1 >= begins.size()) return;
    const auto added = signals.size() - before;
    move_to(signals, before, *begins[current->nth + 1]);
    for (auto k = current->nth + 1; k < begins.size(); ++k) *begins[k] += added;
}

void ControlBindings::give_measures(const Plot& plot, std::size_t before) const {
    using Kind = AnalysisRequest::Kind;
    auto& config = readings[plot.reading]->config;
    auto& sweeps = config.control_sweeps;
    const auto of = [&](auto& requests) {
        const auto index = request_of(plot).index;
        if (index + 1 >= requests.size()) return;
        const auto place = requests[index + 1].first_measure, added = config.measures.size() - before;
        move_to(config.measures, before, place);
        // A later request of the kind may begin at the place itself: it moves
        // too. One of another kind passes over the measures of this one.
        const auto pass = [&](auto& others, std::size_t from) {
            for (auto k = from; k < others.size(); ++k) others[k].first_measure += others[k].first_measure > place ? added : 0;
        };
        pass(sweeps.dc, plot.kind == Kind::DC ? sweeps.dc.size() : 0);
        pass(sweeps.tran, plot.kind == Kind::TRAN ? sweeps.tran.size() : 0);
        pass(sweeps.ac, plot.kind == Kind::AC ? sweeps.ac.size() : 0);
        for (auto k = index + 1; k < requests.size(); ++k) requests[k].first_measure += added;
    };
    if (plot.kind == Kind::DC) of(sweeps.dc);
    if (plot.kind == Kind::TRAN) of(sweeps.tran);
    if (plot.kind == Kind::AC) of(sweeps.ac);
}

void ControlBindings::write(const std::string& text, const ControlCommand* command) {
    const auto asks = [](const auto& netlist) { return !netlist->config.control_sweeps.order.empty(); };
    const auto last = std::find_if(readings.rbegin(), readings.rend(), asks);
    auto* const request = last == readings.rend() ? nullptr : &(*last)->config.control_sweeps.order.back();
    if (!command || !command->output_file) {
        (request ? request->text : first_text) += text;
        return;
    }
    DataFileRequest file{.form = DataFileRequest::Form::TEXT, .path = *command->output_file, .signals = {},
                         .append = command->append_output, .text = text};
    if (!expand_file_name(file.path)) return;
    file.file = file_number(file.path, file.append);
    (request ? request->data_files : first_files).push_back(std::move(file));
}

AnalysisRequest& ControlBindings::request_for_files(const Plot& plot) const {
    if (plot.kind) return request_of(plot);
    for (auto& netlist : readings | std::views::reverse) {
        if (auto& order = netlist->config.control_sweeps.order; !order.empty()) return order.back();
    }
    throw std::runtime_error("there is no op, dc, tran, ac or noise before it, with which the program writes files");
}

std::size_t ControlBindings::file_number(const std::string& path, bool append) {
    const auto place = std::filesystem::path(path).lexically_normal();
    if (!append) return files[place] = ++files_begun;
    const auto known = files.find(place);
    return known == files.end() ? 0 : known->second;
}

std::vector<AnalysisRequest>& ControlBindings::requests_of(const Plot& plot) const {
    return readings[plot.reading]->config.control_sweeps.order;
}

std::size_t ControlBindings::count(const std::vector<AnalysisRequest>& order, AnalysisRequest::Kind kind) {
    return static_cast<std::size_t>(std::ranges::count(order, kind, &AnalysisRequest::kind));
}

void ControlBindings::begin_plot() {
    auto& order = now().config.control_sweeps.order;
    for (auto& request : order) {
        if (request.saved == AnalysisRequest::kAllSaved) request.saved = now().config.output.saved_signals.size();
    }
    on_analysis_plot = true;
    measured = readings.size() - 1;
    results.clear();
    for (const auto& [kind, word] : kPlotNames) {
        const auto requests = count(order, kind);
        for (std::size_t& nth = named[kind]; nth < requests; ++nth) {
            const auto parts = titles_of(Plot{"", kind, nth, measured}).size();
            for (std::size_t part = 0; part < parts; ++part) {
                plots.push_back({.name = new_plot_name(word), .kind = kind, .nth = nth, .reading = measured, .part = part});
            }
            current = plots.back();
        }
    }
}

void ControlBindings::take_plot(const std::optional<Plot>& plot) {
    current = plot;
    if (!plot || !plot->kind) return;
    measured = plot->reading;
    const auto known = std::ranges::find(kPlotNames, *plot->kind, [](const auto& one) { return one.first; });
    last_analysis = known == std::end(kPlotNames) ? "loaded" : known->second;
}

void ControlBindings::add_plot_of_variables() {
    plots.push_back({new_plot_name("unknown"), std::nullopt, 0, readings.size() - 1});
    current = plots.back();
}

std::string ControlBindings::type_of(const Plot& plot) const {
    if (plot.type) return *plot.type;
    return plot.kind ? titles_of(plot).at(plot.part) : "unknown";
}

std::vector<std::string> ControlBindings::titles_of(const Plot& plot) const {
    const auto& config = readings[plot.reading]->config;
    return solvers::plot_titles(config, config.control_sweeps, request_of(plot));
}

std::string ControlBindings::title_of(const Plot& plot) const {
    if (plot.title) return *plot.title;
    return plot.kind ? readings[plot.reading]->circuit->title() : "Anonymous";
}

void ControlBindings::destroy(const std::string& name) {
    const auto place = std::ranges::find(plots, name, &Plot::name);
    const bool taken = current && current->name == name;
    if (taken) take_plot(place == plots.begin() ? std::nullopt : std::optional(*(place - 1)));
    plots.erase(place);
    // A number that no other plot has under its name is no longer read by the bare name
    // either: a node or a parameter may have that name
    const auto gone = plot_variables.extract(name);
    for (const auto& [key, value] : gone ? gone.mapped().scalars : std::map<std::string, CommandValue>{}) {
        const bool stays = is_constant(key) || std::ranges::any_of(plot_variables, [&](const auto& there) {
            return there.second.scalars.contains(key);
        });
        if (stays) continue;
        // let op1.a=7 from another plot is not what the bare name reads
        if (const auto number = find_control_name(variables, key); number != variables.end() && Complex(number->second) == value.value) forget_number(key);
        if (const auto number = complex_numbers.find(key); number != complex_numbers.end() && number->second == value.value) complex_numbers.erase(number);
    }
    results.erase(name);
    scales.erase(name);
    quantities.erase(name);
    // Waveforms from there have their points as their own
    const auto detach = [&](auto& waveforms) {
        for (auto& [key, waveform] : waveforms) {
            if (waveform->scale && waveform->scale->is_that_of(name)) {
                waveform = std::make_shared<ComputedWaveform>(with_scale({{}, waveform, name}, name));
            }
        }
    };
    detach(constant_waveforms);
    for (auto& [plot, there] : plot_variables) detach(there.waveforms);
}

bool ControlBindings::forget_variable(const std::string& name) {
    const auto key = util::to_upper_copy(name);
    auto& own = plot_variables[current ? current->name : kConstants];
    const auto erased = current ? own.scalars.erase(key) + own.waveforms.erase(key) : constants.erase(key) + constant_waveforms.erase(key);
    if (erased == 0) return false;
    if (elsewhere) return true;
    complex_numbers.erase(key);
    forget_number(name);
    // One from before the first analysis has its name again
    if (const auto known = constants.find(key); known != constants.end()) assign_number(name, CommandValue(known->second));
    return true;
}

std::string ControlBindings::new_plot_name(const std::string& word) {
    std::string name = word + std::to_string(plot_number);
    while (std::ranges::contains(plots, name, &Plot::name)) name = word + std::to_string(++plot_number);
    return name;
}

void ControlBindings::add_derived_plot(const Plot source, AnalysisRequest::Kind kind, const char* word, std::size_t index,
                                       solvers::RequestedAnalysis&& values, std::vector<std::string> signals) {
    const auto& from = request_of(source);
    add_plot_with_result({.kind = kind, .index = index, .alterations = from.alterations, .derived = true, .saved = from.saved},
                         result_of(source).netlist(), source.reading, word, std::move(values), std::move(signals));
}

void ControlBindings::add_loaded_plot(const std::string& word, solvers::NamedResults&& results_there, const std::string& type, const std::string& title) {
    if (!now().read_for_analysis) throw CommandsEnd{};
    on_analysis_plot = true;
    measured = readings.size() - 1;
    add_plot_with_result({.kind = AnalysisRequest::Kind::LOADED, .alterations = now().alterations.size(), .derived = true,
                          .saved = now().config.output.saved_signals.size()},
                         now().read_for_analysis(), measured, word, {ConvergenceStatus::SUCCESS, std::move(results_there)}, {});
    plots.back().type = type;
    plots.back().title = title;
    current = plots.back();
    last_analysis = "loaded";
}

void ControlBindings::add_plot_with_result(AnalysisRequest request, const NetlistReading& netlist, std::size_t reading, const std::string& word,
                                           solvers::RequestedAnalysis&& values, std::vector<std::string> signals) {
    const auto kind = request.kind;
    auto& order = readings[reading]->config.control_sweeps.order;
    request.result = std::make_shared<solvers::RequestedAnalysis>(std::move(values));
    const Plot plot{new_plot_name(word), kind, count(order, kind), reading, std::move(signals)};
    std::optional<solvers::NamedResults> named_there;
    if (const auto* spectrum = std::get_if<solvers::NamedResults>(&request.result->values)) named_there = *spectrum;
    results.emplace(plot.name, PlotResult(plot.name, netlist, request.result, nullptr, std::move(named_there)));
    order.push_back(std::move(request));
    if (plot.reading == readings.size() - 1) ++named[kind];
    plots.push_back(plot);
    current = plot;
}

void ControlBindings::reset(std::size_t line) {
    changes = {.parameters = altered, .models = {}, .options = {}, .temperature = {}};
    saved.clear();
    try {
        readings.push_back(read(changes, nullptr));
    } catch (const ParseError&) {
        throw;
    } catch (const std::exception& e) {
        throw ParseError(fmt::format("reset: {}", e.what()), line);
    }
    begin_reading();
}

void ControlBindings::change_options(const std::string& more, std::optional<Real> temperature, const ControlCommand& cmd) {
    changes.options += more;
    if (temperature) changes.temperature = temperature;
    read_with_changes(cmd);
}

void ControlBindings::change_models(const std::vector<AlteredModel>& models, const ControlCommand& cmd) {
    for (const auto& model : models) {
        std::erase_if(changes.models, [&](const auto& earlier) {
            return util::equals_icase(earlier.name(), model.name()) && earlier.parameter == model.parameter;
        });
        changes.models.push_back(model);
    }
    const auto known = now().warned_card_names;
    read_with_changes(cmd);
    // That a device does not use one, among the messages of the reading (warn_unused_card_names)
    for (const auto& name : now().warned_card_names) {
        const bool altered_one = std::ranges::any_of(models, [&](const auto& model) { return name.ends_with(": " + model.parameter); });
        if (altered_one && !known.contains(name)) spdlog::warn("{}: {} is not used", cmd.raw_command, name);
    }
}

void ControlBindings::read_with_changes(const ControlCommand& cmd) {
    std::unique_ptr<ControlledNetlist> next;
    try {
        const util::QuietLog quiet(spdlog::level::err);  // the first reading gave its messages
        next = read(changes, &now());
        next->alterations.take_over(now().alterations, *next->circuit);
    } catch (const std::exception& e) {
        throw ParseError(fmt::format("{}: {}", cmd.raw_command, e.what()), cmd.line_number);
    }
    // Only the first reading has the commands, and nothing else a reading without an analysis
    if (readings.size() > 1 && now().config.control_sweeps.order.empty()) readings.pop_back();
    readings.push_back(std::move(next));
    begin_reading();
}

void ControlBindings::begin_reading() {
    named.clear();
    for (const auto& [name, value] : variables) evaluator().set_variable(name, value);
    save({});
}

void ControlBindings::save(const std::vector<std::string>& more) {
    saved.insert(saved.end(), more.begin(), more.end());
    const auto& added = more.empty() ? saved : more;  // a new reading has none of them
    if (added.empty()) return;
    auto& config = now().config;
    const bool first = config.output.saved_signals.empty();
    config.output.saved_signals.insert(config.output.saved_signals.end(), added.begin(), added.end());
    if (first) {
        const util::QuietLog quiet(spdlog::level::err);  // the reading gave its messages
        add_probe_signals(*now().circuit, config);
    }
}

bool ControlBindings::expand_file_name(std::string& name) const {
    for (std::size_t open; (open = name.find('{')) != std::string::npos;) {
        const auto close = name.find('}', open);
        if (close == std::string::npos) break;
        std::string inside = name.substr(open + 1, close - open - 1);
        if (!expand(inside)) return false;
        name.replace(open, close - open + 1, inside);
    }
    return expand(name);
}

size_t ControlBindings::capture_repeat_counts(const std::vector<ControlCommand>& commands,
                                              size_t opener, size_t limit) {
    const auto end = find_matching_block_end(commands, opener, limit, false);
    const size_t next = end < 0 ? limit : static_cast<size_t>(end) + 1;
    repeat_counts.clear();
    for (size_t i = opener; i < next; ++i) {
        const auto& cmd = commands[i];
        if (cmd.type != ControlCommandType::REPEAT || cmd.args.empty() ||
            cmd.args.front().find('$') == std::string::npos) continue;
        auto token = cmd.args.front();
        if (expand(token)) {
            repeat_counts[i] = safe_stoi(token, "REPEAT").value_or(0);
        } else {
            spdlog::warn("Undefined REPEAT count '{}', using one", token);
            repeat_counts[i] = 1;
        }
    }
    return next;
}

bool ControlBindings::expand_arguments(std::vector<std::string>& arguments) const {
    std::vector<std::string> expanded;
    for (auto& argument : arguments) {
        bool list = false;
        if (!expand(argument, false, &list)) return false;
        if (list) std::ranges::move(util::split_netlist_tokens(argument), std::back_inserter(expanded));
        else expanded.push_back(std::move(argument));
    }
    arguments = std::move(expanded);
    return true;
}

std::optional<ControlWords> ControlBindings::words_named(const std::string& key) const {
    if (const auto known = words.find(key); known != words.end()) return known->second;
    if (key == "CURPLOT") return ControlWords(current ? current->name : kConstants);
    if (key == "CURPLOTNAME") return ControlWords(current ? type_of(*current) : "constants");
    if (key == "CURPLOTTITLE") return ControlWords(current ? title_of(*current) : "Constant values");
    if (key == "PLOTS") {
        std::vector<std::string> names{kConstants};
        std::ranges::transform(plots, std::back_inserter(names), &Plot::name);
        return ControlWords(names);
    }
    if (key == "BATCHMODE") return ControlWords("TRUE");  // no command waits for a person
    return std::nullopt;
}

std::string ControlBindings::number_text(const std::string& name, const CommandValue& number, bool message) {
    if (message) return printed(number, "{:g}");
    if (!number.complex) return printed(number, "{}");
    throw std::runtime_error(fmt::format("a complex number stands in echo only; write {0} without $&, or a part of it, mag({0})", name));
}

bool ControlBindings::expand(std::string& argument, bool message, bool* list) const {
    size_t pos = 0;
    while ((pos = argument.find('$', pos)) != std::string::npos) {
        const auto reference = WordReference::at(argument, pos);
        if (!reference) {
            ++pos;
            continue;
        }
        using Kind = WordReference::Kind;
        const auto& name = reference->name;
        const auto key = util::to_upper_copy(name);
        bool with_index = false;
        std::optional<std::string> value;
        std::shared_ptr<const ComputedWaveform> waveform;  // in place of a number
        try {
            if (reference->kind == Kind::NUMBER) {
                waveform = waveform_named(key);
                const auto number = scalar_value(key);
                const auto result = waveform || number ? std::nullopt : named_result(name);
                if (result) waveform = result->waveform;
                if (number || (result && result->number)) value = number_text(name, number ? *number : *result->number, message);
            } else if (const auto known = words_named(key); reference->kind == Kind::KNOWN) {
                value = known ? "1" : "0";
            } else if (known && reference->kind == Kind::COUNT) {
                value = fmt::format("{}", known->size());
            } else if (known) {
                // Behind one word, v(b) of foreach, the brackets name a point
                with_index = known->is_list() && reference->index;
                std::string index = reference->index.value_or("");
                if (with_index && !expand(index)) return false;
                const auto some = with_index ? known->at(index) : *known;
                value = some.text(message);
                if (list && some.is_list()) *list = true;
            }
        } catch (const std::runtime_error& e) {
            spdlog::error("{}: {}", argument.substr(pos, (with_index ? reference->index_end : reference->end) - pos), e.what());
            if (!message) return false;
            value = "";
        }
        if (!value) {
            const auto written = argument.substr(pos, reference->end - pos);
            if (waveform) {
                spdlog::error("{} {}", written, several_points(waveform->title, *waveform));
            } else {
                spdlog::error("No such control variable: {}", written);
            }
            if (!message) return false;
            value = "";
        }
        const auto [begin, end] = reference->place(argument, with_index);
        argument.replace(begin, end - begin, *value);
        pos = begin + value->size();
    }
    return true;
}

} // namespace kirimaspice::parser

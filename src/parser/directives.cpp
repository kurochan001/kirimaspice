// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Analyses, sweeps and their shared netlist definitions.
#include "directives.hpp"
#include "control_commands.hpp"
#include "kirimaspice/circuit/behavioral_lines.hpp"
#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/voltage_source.hpp"
#include "kirimaspice/util/expression_constants.hpp"
#include "kirimaspice/util/expression_functions.hpp"
#include "kirimaspice/util/expression_names.hpp"
#include "kirimaspice/util/source_syntax.hpp"
#include "kirimaspice/util/string_utils.hpp"
#include "kirimaspice/util/units.hpp"

#include <fmt/ranges.h>
#include <spdlog/spdlog.h>
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <set>
#include <stdexcept>
#include <utility>

namespace kirimaspice::parser {

using util::parse_value_with_unit;

// The times of a transient analysis, TSTEP TSTOP [TSTART [TMAX]] (the values
// of a .TRAN line without UIC, or the arguments of the tran command of a
// .CONTROL block), into transient. As in ngspice-47: TSTART must be less
// than TSTOP ("TSTART is invalid, must be less than TSTOP"), and a TMAX of 0
// is not given (.tran 10n 100n 0 0 runs as .tran 10n 100n), so that no step
// is limited to 0; a TMAX that is not given is TSTEP. A negative TMAX is an
// error (ngspice-47 stops that run with "Timestep too small"). A TSTART that
// is not given stays as an earlier line set it (0 at first). Nothing is
// written into transient when a value is wrong. A TSTEP of 0, which LTspice
// writes for a step of its own choice, is a thousandth of TSTOP. The times of
// `given_times` stand in place of those of the line.
static void read_transient_times(const std::vector<std::string>& values, const SimulationConfig::TransientTimes& given_times,
                                 SimulationConfig::Transient& transient) {
    using Settings = SimulationConfig::Transient;
    const auto time = [&](Real Settings::*field, std::size_t place) {
        const auto given = std::ranges::find(given_times, field, &SimulationConfig::TransientTimes::value_type::first);
        return given != given_times.end() ? given->second : place < values.size() ? parse_value_with_unit(values[place]) : 0.0;
    };
    const Real tstop = time(&Settings::end_time, 1);
    const Real given_step = time(&Settings::initial_step, 0);
    if (given_step < 0.0) {
        throw std::runtime_error(
            fmt::format("TSTEP of a transient analysis must not be negative, not '{}'", values[0]));
    }
    const Real tstep = given_step > 0.0 ? given_step : tstop / 1000.0;
    const Real tstart = values.size() >= 3 ? parse_value_with_unit(values[2]) : 0.0;
    const Real given_max = time(&Settings::max_step, 3);
    if (given_max < 0.0) {
        throw std::runtime_error(
            fmt::format("TMAX of a transient analysis must not be negative, not '{}'", values[3]));
    }
    if (!(tstart < tstop)) {
        throw std::runtime_error(fmt::format(
            "TSTART ({}) of a transient analysis must be less than TSTOP ({})", tstart, tstop));
    }
    if (!(tstop > 0.0)) {
        throw std::runtime_error(fmt::format("TSTOP ({}) of a transient analysis must be above 0", tstop));
    }
    transient.initial_step = tstep;
    transient.max_step = given_max > 0.0 ? given_max : tstep;
    transient.end_time = tstop;
    transient.start_time = tstart;
}

// The frequency sweep <DEC|LIN|OCT> <points> <fstart> <fstop> at
// tokens[first] onwards, as .AC, .NOISE and .DISTO give it
static SimulationConfig::AC read_ac_sweep(const std::vector<std::string>& tokens, std::size_t first,
                                          SimulationConfig::AC sweep, ParseState& state) {
    std::string sweep_type_str = tokens[first];
    std::transform(sweep_type_str.begin(), sweep_type_str.end(), sweep_type_str.begin(), ::toupper);

    if (sweep_type_str == "DEC") {
        sweep.sweep_type = SimulationConfig::AC::SweepType::DEC;
    } else if (sweep_type_str == "LIN") {
        sweep.sweep_type = SimulationConfig::AC::SweepType::LIN;
    } else if (sweep_type_str == "OCT") {
        sweep.sweep_type = SimulationConfig::AC::SweepType::OCT;
    } else {
        throw ParseError(fmt::format("Unknown AC sweep type: {}", sweep_type_str), state.line_number);
    }

    try {
        sweep.num_points = read_ac_point_count(tokens[first + 1]);
        sweep.start_freq = parse_value_with_unit(tokens[first + 2]);
        sweep.stop_freq = parse_value_with_unit(tokens[first + 3]);
    } catch (const std::runtime_error& e) {
        throw ParseError(e.what(), state.line_number);
    }
    return sweep;
}

void parse_ac_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // Parse .AC directive
    // Syntax: .AC DEC|LIN|OCT num_points start_freq stop_freq
    if (tokens.size() < 5) {
        throw ParseError("Invalid .AC syntax: .AC <DEC|LIN|OCT> <num_points> <start_freq> <stop_freq>",
                        state.line_number);
    }
    state.config->ac = read_ac_sweep(tokens, 1, state.config->ac, state);
    state.config->ac_requested = true;

    spdlog::debug("Parsed .AC: num_points={}, start={} Hz, stop={} Hz", state.config->ac.num_points,
                  state.config->ac.start_freq, state.config->ac.stop_freq);
}

// .SP <DEC|LIN|OCT> <points> <fstart> <fstop> [<donoise>], as ngspice's: the
// S-parameters between the ports, which .PORT lines and voltage sources with
// PORTNUM define (SParameterSolver). The noise parameters that donoise 1 asks
// for are not computed.
static void read_sp_sweep(const std::vector<std::string>& tokens, ParseState& state) {
    if (tokens.size() < 5) {
        throw ParseError("Invalid .SP syntax: .SP <DEC|LIN|OCT> <num_points> <start_freq> <stop_freq>",
                         state.line_number);
    }
    const auto sweep = read_ac_sweep(tokens, 1, {}, state);
    auto& sparam = state.config->sparam;
    sparam.sweep_type = util::to_upper_copy(tokens[1]);
    sparam.num_points = sweep.num_points;
    sparam.start_freq = sweep.start_freq;
    sparam.stop_freq = sweep.stop_freq;
    sparam.enabled = true;
    if (tokens.size() > 5 && parse_value_with_unit(tokens[5]) != 0.0) {
        spdlog::warn("Line {}: .SP does not compute the noise parameters", state.line_number);
    }
}

void parse_sp_directive(const std::vector<std::string>& tokens, ParseState& state) {
    if (state.config->sparam.enabled) spdlog::warn("Line {}: only the last .SP is run", state.line_number);
    read_sp_sweep(tokens, state);
}

// .NOISE V(<out>[,<ref>]) <source> <DEC|LIN|OCT> <points> <fstart> <fstop>
// [<points per summary>], as ngspice's: the output noise at V(out, ref) and
// the input-referred noise at the source over the sweep (NoiseSolver).
// With points per summary above 0 the results named `all` have the parts of
// each element, as in ngspice-47.
void parse_noise_directive(const std::vector<std::string>& tokens, ParseState& state) {
    if (tokens.size() < 7) {
        throw ParseError("Invalid .NOISE syntax: .NOISE V(<out>[,<ref>]) <source> <DEC|LIN|OCT> <points> "
                         "<fstart> <fstop>",
                         state.line_number);
    }
    std::size_t input = 2;
    std::string output = tokens[1];
    if (util::equals_icase(output, "V") && tokens[input].starts_with('('))
        output += tokens[input++];
    while (output.find('(') != std::string::npos && output.back() != ')' && input < tokens.size())
        output += " " + tokens[input++];
    const auto open = output.find('(');
    if (open == std::string::npos || output.back() != ')' || !util::equals_icase(output.substr(0, open), "V")) {
        throw ParseError(fmt::format("Invalid .NOISE output: {} (expected V(<node>) or V(<node>,<node>))", output),
                         state.line_number);
    }
    std::string inside = output.substr(open + 1, output.size() - open - 2);
    const auto comma = inside.find(',');
    SimulationConfig::Noise noise;
    noise.output_node = inside.substr(0, comma);
    noise.reference_node = comma == std::string::npos ? "0" : inside.substr(comma + 1);
    util::trim_inplace(noise.output_node);
    util::trim_inplace(noise.reference_node);
    if (noise.output_node.empty() || noise.reference_node.empty() || noise.reference_node.contains(',')) {
        throw ParseError(fmt::format("Invalid .NOISE voltage terminals: {}", output), state.line_number);
    }
    if (tokens.size() - input < 5) {
        throw ParseError(".NOISE requires an input source and a frequency sweep", state.line_number);
    }
    noise.input_source = tokens[input];
    noise.sweep = read_ac_sweep(tokens, input + 1, noise.sweep, state);
    noise.with_parts = tokens.size() > input + 5 && safe_stod(tokens[input + 5], "points per summary").value_or(0.0) > 0.0;
    noise.enabled = true;
    if (state.config->noise.enabled)
        state.config->earlier_noise.push_back(std::move(state.config->noise));
    state.config->noise = std::move(noise);
}

/// A sweep of more values than a 32-bit number counts, as .AC and .MC limit
/// theirs, is a slip of the pen that would fill the memory
static void check_sweep_intervals(const char* line, Real intervals, std::size_t line_number) {
    constexpr auto most = std::numeric_limits<std::uint32_t>::max();
    if (!(std::abs(intervals) < static_cast<Real>(most))) {
        throw ParseError(fmt::format("Invalid {}: the sweep has {:.3g} values, more than {}",
                                     line, std::abs(intervals), most), line_number);
    }
}

// Decades and octaves have positive ends, and points between them
static void check_logarithmic_sweep(const char* line, const StepConfig& sweep, std::size_t line_number) {
    if (!(sweep.start_value > 0 && sweep.stop_value > 0)) {
        throw ParseError(fmt::format("Invalid {}: start and stop values must be positive for DEC/OCT sweep", line),
                         line_number);
    }
    if (!(sweep.step_value >= 1)) {
        throw ParseError(fmt::format("Invalid {}: points per decade/octave must be >= 1", line), line_number);
    }
    const Real ratio = sweep.stop_value / sweep.start_value;
    check_sweep_intervals(line, sweep.step_value * (sweep.sweep_type == StepType::DEC ? std::log10(ratio) : std::log2(ratio)),
                          line_number);
}

// One sweep of a .DC line, from tokens[at] on, which is then behind it:
//   [LIN] <variable> <start> <stop> <step>
//   DEC|OCT <variable> <start> <stop> <points per decade or octave>
//   <variable> LIST <value> <value> ...
// with a source, a resistor, TEMP or PARAM <name> as the variable. The values
// of a LIST end where a word is no number: the nested sweep begins with a name.
static DCSweepConfig read_dc_sweep(const std::vector<std::string>& tokens, std::size_t& at, const ParseState& state) {
    const auto next = [&]() -> const std::string& {
        if (at < tokens.size()) return tokens[at++];
        throw ParseError(fmt::format("Invalid .DC: {} values; a sweep is [LIN|DEC|OCT] <source> <start> <stop> <step> or "
                                     "<source> LIST <value> ..., with PARAM <name> as the <source> for a parameter, "
                                     "and a nested sweep follows it likewise",
                                     tokens.size() - 1),
                         state.line_number);
    };
    const auto keyword = [&](const char* word) {
        const bool here = at < tokens.size() && util::equals_icase(tokens[at], word);
        at += here;
        return here;
    };
    DCSweepConfig sweep;
    if (keyword("DEC")) sweep.sweep_type = StepType::DEC;
    else if (keyword("OCT")) sweep.sweep_type = StepType::OCT;
    else (void)keyword("LIN");
    sweep.parameter = keyword("PARAM");
    sweep.source_name = next();
    if (sweep.parameter) {
        const auto& known = state.config->global_params;
        if (util::equals_icase(sweep.source_name, kTemperatureName)) {
            throw ParseError(fmt::format("Invalid .DC: {} is the temperature of the circuit, which .DC TEMP sweeps",
                                         sweep.source_name), state.line_number);
        }
        if (std::ranges::none_of(known, [&](const auto& p) { return util::equals_icase(p.first, sweep.source_name); })) {
            throw ParseError(fmt::format("Invalid .DC: the netlist has no .PARAM {}", sweep.source_name),
                             state.line_number);
        }
    }

    if (sweep.sweep_type == StepType::LIN && keyword("LIST")) {
        sweep.sweep_type = StepType::LIST;
        const auto is_number = [](const std::string& word) {
            return std::isdigit(static_cast<unsigned char>(word.front())) || std::strchr("+-.", word.front());
        };
        do {
            sweep.list_values.push_back(parse_value_with_unit(next()));
        } while (at < tokens.size() && is_number(tokens[at]));
        sweep.start_value = sweep.list_values.front();
        sweep.stop_value = sweep.list_values.back();
        return sweep;
    }
    sweep.start_value = parse_value_with_unit(next());
    sweep.stop_value = parse_value_with_unit(next());
    sweep.step_value = parse_value_with_unit(next());
    if (sweep.sweep_type == StepType::LIN) {
        if (sweep.step_value == 0.0) throw ParseError("Invalid .DC: step value cannot be zero", state.line_number);
        check_sweep_intervals(".DC", (sweep.stop_value - sweep.start_value) / sweep.step_value, state.line_number);
    } else {
        check_logarithmic_sweep(".DC", {sweep.source_name, sweep.sweep_type, sweep.start_value, sweep.stop_value,
                                        sweep.step_value, {}}, state.line_number);
    }
    return sweep;
}

bool parse_dc_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // .DC <sweep> [<nested sweep>], as PSpice writes them (read_dc_sweep)
    // Example 1D: .DC V1 0 10 1
    // Example 2D: .DC V1 0 5 0.5 V2 0 3 1
    // Example with a parameter: .DC V1 0 5 0.5 PARAM rload LIST 1k 2k 5k

    // Skip if incomplete (for backward compatibility with existing tests)
    static const std::set<std::string> kWords = {"PARAM", "LIST", "LIN", "DEC", "OCT"};
    if (tokens.size() < 5 && std::ranges::none_of(tokens, [](const auto& token) {
            return kWords.contains(util::to_upper_copy(token)); })) {
        spdlog::warn("Skipping incomplete .DC directive at line {} (expected: .DC source start stop step)",
                    state.line_number);
        return false;
    }

    std::size_t at = 1;
    DCSweepConfig sweep = read_dc_sweep(tokens, at, state);
    if (at < tokens.size()) sweep.nested_sweep = std::make_shared<DCSweepConfig>(read_dc_sweep(tokens, at, state));
    // Any other count of values is an error, as in ngspice-47 ("Bad syntax" for
    // .dc V1 0 1 0.5 V2 0 1), not a sweep with the rest of the line dropped.
    if (at < tokens.size()) {
        throw ParseError(fmt::format("Invalid .DC: '{}' follows the nested sweep, which is the last", tokens[at]),
                         state.line_number);
    }
    for (const DCSweepConfig* read : {&std::as_const(sweep), static_cast<const DCSweepConfig*>(sweep.nested_sweep.get())}) {
        if (!read) continue;
        spdlog::info("Parsed .DC: {}{} [{}, {}], {} points", read->parameter ? "parameter " : "", read->source_name,
                     read->start_value, read->stop_value, read->num_points());
    }

    // Store DC sweep configuration
    state.config->dc_sweep = std::move(sweep);
    state.config->dc_sweep_enabled = true;

    return true;
}

static std::uint32_t read_count(std::string_view text, const char* what, LineNumber line) {
    std::uint32_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) {
        throw ParseError(fmt::format("Invalid {} '{}': not an integer from 0 to {}", what, text,
                                     std::numeric_limits<std::uint32_t>::max()), line);
    }
    return value;
}

void parse_pss_directive(const std::vector<std::string>& tokens, ParseState& state) {
    if (state.inside_subcircuit || state.pss)
        throw ParseError("Only one top-level .PSS is allowed", state.line_number);
    if (tokens.size() < 3 || tokens.size() > 4 ||
        (tokens.size() == 4 && !util::to_upper_copy(tokens[3]).starts_with("MAXITER="))) {
        throw ParseError("Expected .PSS <period> <step> [MAXITER=n]", state.line_number);
    }
    solvers::PeriodicOptions options{parse_value_with_unit(tokens[1]), parse_value_with_unit(tokens[2])};
    if (tokens.size() == 4)
        options.max_corrections = read_count(std::string_view(tokens[3]).substr(8), ".PSS MAXITER", state.line_number);
    state.pss.emplace(state.line_number, options);
}

bool parse_tran_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // Parse .TRAN directive (Transient analysis)
    // Syntax: .TRAN TSTEP TSTOP [TSTART [TMAX]] [UIC], or .TRAN TSTOP as in
    // LTspice, which is .TRAN 0 TSTOP
    // Example: .tran 0.1m 5m
    // Example: .tran 1u 100u 0 0.5u
    // Example: .tran 0.5m 50m UIC

    // Helper to check if a token is the UIC flag
    auto is_uic = [](const std::string& s) {
        std::string upper = s;
        std::transform(upper.begin(), upper.end(), upper.begin(), ::toupper);
        return upper == "UIC";
    };

    // Collect numeric tokens (skip UIC flag and the words that LTspice has)
    static const std::set<std::string> kModifiers = {"STARTUP", "STEADY", "NODISCARD", "STEP"};
    std::vector<std::string> numeric_tokens;
    bool has_uic = false;
    for (size_t i = 1; i < tokens.size(); ++i) {
        if (is_uic(tokens[i])) {
            has_uic = true;
        } else if (numeric_tokens.size() < 4 && !kModifiers.contains(util::to_upper_copy(tokens[i]))) {
            numeric_tokens.push_back(tokens[i]);
        } else {
            spdlog::warn("Line {}: .TRAN: '{}' is not used", state.line_number, tokens[i]);
        }
    }

    if (numeric_tokens.size() == 1) numeric_tokens.insert(numeric_tokens.begin(), "0");
    if (numeric_tokens.empty()) {
        spdlog::warn("Skipping incomplete .TRAN directive at line {} (expected: .TRAN tstep tstop [tstart] [tmax] [UIC])",
                    state.line_number);
        return false;
    }

    // TSTEP, TSTOP, TSTART and TMAX (read_transient_times)
    try {
        read_transient_times(numeric_tokens, state.config->given_times, state.config->transient);
    } catch (const std::runtime_error& e) {
        throw ParseError(fmt::format("Invalid .TRAN: {}", e.what()), state.line_number);
    }

    // Set UIC flag
    state.config->transient.use_initial_conditions = has_uic;
    state.config->tran_requested = true;

    spdlog::info("Parsed .TRAN: tstep={}, tstop={}, tstart={}, tmax={}, UIC={}",
                state.config->transient.initial_step,
                state.config->transient.end_time,
                state.config->transient.start_time,
                state.config->transient.max_step,
                has_uic);

    return true;
}

bool run_control_analysis(const std::string& directive, const std::vector<std::string>& args,
                          LineNumber line, parser::ExpressionEvaluator& evaluator, SimulationConfig& config,
                          circuit::CircuitGraph& circuit, ControlAlterations& edits) {
    std::vector<std::string> tokens{directive};
    tokens.insert(tokens.end(), args.begin(), args.end());
    ParseState state;
    state.circuit = &circuit;
    state.evaluator = &evaluator;
    state.config = &config;
    state.line_number = std::move(line);
    using Kind = AnalysisRequest::Kind;
    const auto record = [&](Kind kind, std::size_t index, std::size_t count = 1) {
        config.control_sweeps.order.push_back({kind, index, count, edits.size()});
    };
    if (directive == ".MEAS") {
        parse_measure_directive(tokens, state, true);
    } else if (directive == ".SENS") {
        const auto first = config.sensitivity.outputs.size();
        parse_sens_directive(tokens, state);
        const auto outputs = config.sensitivity.outputs.size() - first;
        if (outputs == 0) record(Kind::AC_SENS, config.ac_sensitivity.size() - 1);
        else record(Kind::SENS, first, outputs);
    } else if (directive == ".TF") {
        parse_tf_directive(tokens, state);
        record(Kind::TF, config.earlier_tf.size());
    } else if (directive == ".NOISE") {
        parse_noise_directive(tokens, state);
        record(Kind::NOISE, config.earlier_noise.size());
    } else if (directive == ".PZ") {
        parse_pz_directive(tokens, state);
        record(Kind::PZ, config.earlier_pz.size());
    } else if (directive == ".SP") {
        read_sp_sweep(tokens, state);
        record(Kind::SP, config.control_sweeps.sp.size());
        config.control_sweeps.sp.push_back(config.sparam);
    } else if (directive == ".DC") {
        if (!parse_dc_directive(tokens, state)) return false;
        record(Kind::DC, config.control_sweeps.dc.size());
        config.control_sweeps.dc.push_back({config.dc_sweep, config.output.print_dc_signals.size(),
                                            config.measures.size()});
    } else if (directive == ".AC") {
        parse_ac_directive(tokens, state);
        record(Kind::AC, config.control_sweeps.ac.size());
        config.control_sweeps.ac.push_back({config.ac, config.output.print_ac_signals.size(),
                                            config.measures.size()});
    } else if (directive == ".DISTO") {
        parse_disto_directive(tokens, state);
        record(Kind::DISTO, config.control_sweeps.disto.size());
        config.control_sweeps.disto.push_back({config.distortion, config.output.print_disto_signals.size(),
                                               config.measures.size()});
    } else {
        if (!parse_tran_directive(tokens, state)) return false;
        record(Kind::TRAN, config.control_sweeps.tran.size());
        config.control_sweeps.tran.push_back({config.transient, config.output.print_tran_signals.size(),
                                              config.measures.size()});
    }
    return true;
}

void parse_global_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // Parse .GLOBAL directive
    // Syntax: .GLOBAL node1 [node2 node3 ...]
    // Example: .GLOBAL VDD GND CLK
    // Global nodes are accessible across subcircuit boundaries without being in pin lists
    if (tokens.size() < 2) {
        throw ParseError("Invalid .GLOBAL syntax: .GLOBAL node1 [node2 ...]",
                        state.line_number);
    }

    // Add each node to the global nodes set
    for (size_t i = 1; i < tokens.size(); ++i) {
        std::string node_name = tokens[i];

        // Trim whitespace
        node_name.erase(0, node_name.find_first_not_of(" \t"));
        node_name.erase(node_name.find_last_not_of(" \t") + 1);

        if (!node_name.empty()) {
            state.config->global_nodes.insert(node_name);
            spdlog::debug("Added global node: {}", node_name);
        }
    }

    // Also set global nodes in CircuitGraph's SubcircuitRegistry
    // This allows subcircuit expansion to access global nodes
    if (state.circuit) {
        state.circuit->subcircuits().set_global_nodes(state.config->global_nodes);
    }

}

StepConfig read_step_config(const std::vector<std::string>& tokens, std::size_t line_number) {
    // Parse .STEP directive (Parameter sweep)
    // Syntax: .STEP [dec|oct] param <param_name> <start> <stop> <step>
    // Examples:
    //   .STEP param R 1k 10k 1k          (LIN sweep)
    //   .STEP dec param C 1p 1u 10       (DEC sweep: 10 points per decade)
    //   .STEP oct param L 1n 1m 5        (OCT sweep: 5 points per octave)
    //   .STEP param R list 1k 2k 5k 10k  (LIST sweep)

    if (tokens.size() < 5) {
        throw ParseError("Invalid .STEP syntax: .STEP [dec|oct] param <name> <start> <stop> <step>",
                        line_number);
    }

    StepConfig step_config;
    size_t param_idx = 1;

    // Check for sweep type (dec/oct)
    std::string first_arg = tokens[1];
    std::transform(first_arg.begin(), first_arg.end(), first_arg.begin(), ::tolower);

    if (first_arg == "dec") {
        step_config.sweep_type = StepType::DEC;
        param_idx = 2;
    } else if (first_arg == "oct") {
        step_config.sweep_type = StepType::OCT;
        param_idx = 2;
    } else {
        step_config.sweep_type = StepType::LIN;
        param_idx = 1;
    }

    // Next token should be "param"
    if (param_idx >= tokens.size()) {
        throw ParseError("Invalid .STEP syntax: missing 'param' keyword",
                        line_number);
    }

    std::string keyword = tokens[param_idx];
    std::transform(keyword.begin(), keyword.end(), keyword.begin(), ::tolower);
    if (keyword != "param") {
        throw ParseError(fmt::format("Invalid .STEP syntax: expected 'param', got '{}'", keyword),
                        line_number);
    }
    ++param_idx;

    // Parameter name
    if (param_idx >= tokens.size()) {
        throw ParseError("Invalid .STEP syntax: missing parameter name",
                        line_number);
    }
    step_config.param_name = tokens[param_idx++];

    // Check for LIST sweep
    bool is_list_sweep = false;
    if (param_idx < tokens.size()) {
        std::string next_token = tokens[param_idx];
        std::transform(next_token.begin(), next_token.end(), next_token.begin(), ::tolower);
        if (next_token == "list") {
            is_list_sweep = true;
            step_config.sweep_type = StepType::LIST;
            ++param_idx;  // Skip "list" keyword
        }
    }

    if (is_list_sweep) {
        // Parse LIST values: all remaining tokens
        if (param_idx >= tokens.size()) {
            throw ParseError("Invalid .STEP LIST: no values provided",
                            line_number);
        }

        step_config.list_values.clear();
        while (param_idx < tokens.size()) {
            Real value = parse_value_with_unit(tokens[param_idx++]);
            step_config.list_values.push_back(value);
        }

        // Set dummy start/stop/step (not used for LIST)
        step_config.start_value = 0.0;
        step_config.stop_value = 0.0;
        step_config.step_value = 0.0;

    } else {
        // Parse start, stop, step values for LIN/DEC/OCT
        if (param_idx + 2 >= tokens.size()) {
            throw ParseError("Invalid .STEP syntax: missing start/stop/step values",
                            line_number);
        }

        step_config.start_value = parse_value_with_unit(tokens[param_idx++]);
        step_config.stop_value = parse_value_with_unit(tokens[param_idx++]);
        step_config.step_value = parse_value_with_unit(tokens[param_idx++]);
    }

    // Validate sweep parameters
    if (step_config.sweep_type == StepType::LIN) {
        if (step_config.step_value == 0.0) {
            throw ParseError("Invalid .STEP: step size cannot be zero for LIN sweep",
                            line_number);
        }
        if ((step_config.stop_value > step_config.start_value && step_config.step_value < 0) ||
            (step_config.stop_value < step_config.start_value && step_config.step_value > 0)) {
            throw ParseError("Invalid .STEP: step direction doesn't match start/stop range",
                            line_number);
        }
        check_sweep_intervals(".STEP", (step_config.stop_value - step_config.start_value) / step_config.step_value,
                              line_number);
    }

    if (step_config.sweep_type == StepType::DEC || step_config.sweep_type == StepType::OCT) {
        check_logarithmic_sweep(".STEP", step_config, line_number);
    }

    return step_config;
}

Real first_step_value(const StepConfig& step) {
    return step.sweep_type == StepType::LIST ? step.list_values.front() : step.start_value;
}

void parse_step_directive(const std::vector<std::string>& tokens, ParseState& state) {
    const StepConfig step_config = read_step_config(tokens, state.line_number);
    // Store step configuration
    state.config->step_configs.push_back(step_config);

    // Log parsed .STEP directive
    std::string type_str;
    switch (step_config.sweep_type) {
        case StepType::LIN: type_str = "LIN"; break;
        case StepType::DEC: type_str = "DEC"; break;
        case StepType::OCT: type_str = "OCT"; break;
        case StepType::LIST: type_str = "LIST"; break;
    }

    if (step_config.sweep_type == StepType::LIST) {
        auto joined_values = fmt::format("{}", fmt::join(step_config.list_values, ", "));
        spdlog::info("Parsed .STEP: param={}, type={}, values=[{}], num_points={}",
                    step_config.param_name,
                    type_str,
                    joined_values,
                    step_config.num_points());
    } else {
        spdlog::info("Parsed .STEP: param={}, type={}, start={}, stop={}, step={}, num_points={}",
                    step_config.param_name,
                    type_str,
                    step_config.start_value,
                    step_config.stop_value,
                    step_config.step_value,
                    step_config.num_points());
    }

}

void parse_sens_directive(const std::vector<std::string>& tokens, ParseState& state) {
    const auto ac = std::find_if(tokens.begin() + 1, tokens.end(), [](const auto& word) {
        return util::equals_icase(word, "AC");
    });
    const bool explicit_dc = ac == tokens.end() && util::equals_icase(tokens.back(), "DC");
    const auto end = explicit_dc ? tokens.end() - 1 : ac;
    if (end <= tokens.begin() + 1) {
        throw ParseError("Invalid .SENS syntax: expected at least one output", state.line_number);
    }
    for (auto it = tokens.begin() + 1; it != end; ++it) {
        const auto& signal = *it;
        const auto kind = signal.empty() ? 0 : std::tolower(static_cast<unsigned char>(signal.front()));
        if (signal.size() < 4 || (kind != 'v' && kind != 'i') || signal[1] != '(' ||
            signal.back() != ')') {
            throw ParseError(fmt::format("Invalid .SENS output: {} (expected v(node), v(node,node) or i(element))",
                                         signal), state.line_number);
        }
    }
    if (ac != tokens.end()) {
        if (tokens.end() - ac != 5) {
            throw ParseError("Expected AC <DEC|LIN|OCT> <points> <start> <stop> after .SENS outputs",
                             state.line_number);
        }
        const auto sweep = read_ac_sweep(tokens, static_cast<std::size_t>(ac - tokens.begin()) + 1,
                                         SimulationConfig::AC{}, state);
        state.config->ac_sensitivity.push_back({{tokens.begin() + 1, end}, sweep});
    } else {
        auto& outputs = state.config->sensitivity.outputs;
        outputs.insert(outputs.end(), tokens.begin() + 1, end);
    }
}

void parse_temp_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // Parse .TEMP directive (Temperature sweep)
    // Syntax: .TEMP temp1 temp2 temp3 ... (temperatures in Celsius)
    // Example: .TEMP -40 0 27 85 125

    if (tokens.size() < 2) {
        throw ParseError("Invalid .TEMP syntax: .TEMP temp1 temp2 temp3 ... (at least one temperature required)",
                        state.line_number);
    }

    state.config->temp_sweep.temperatures.clear();
    state.config->temp_sweep.enabled = true;

    // Parse all temperature values (in Celsius) and convert to Kelvin
    for (size_t i = 1; i < tokens.size(); ++i) {
        Real temp_celsius = parse_value_with_unit(tokens[i]);
        Real temp_kelvin = core::celsius_to_kelvin(temp_celsius);

        // Validate temperature (must be above absolute zero)
        if (!core::valid_kelvin(temp_kelvin)) {
            throw ParseError(fmt::format("Invalid .TEMP: temperature {}°C must be finite and above absolute zero", temp_celsius),
                            state.line_number);
        }

        state.config->temp_sweep.temperatures.push_back(temp_kelvin);
    }

    // Log parsed .TEMP directive
    std::vector<Real> temps_celsius;
    for (Real temp_k : state.config->temp_sweep.temperatures) {
        temps_celsius.push_back(temp_k - 273.15);
    }

    spdlog::info("Parsed .TEMP: num_points={}, temperatures=[{}]°C",
                state.config->temp_sweep.temperatures.size(),
                fmt::join(temps_celsius, ", "));

}

void parse_mc_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // .MC <runs> <DC|AC|TRAN> ... [SEED=<n>]: the Monte Carlo analysis of
    // the analyses named. What varies is what the netlist writes with gauss,
    // agauss, unif, aunif and limit (util::RandomFunction)
    constexpr const char* kSyntax = ".MC <runs> <DC|AC|TRAN> ... [SEED=<n>]";
    if (tokens.size() < 3) {
        throw ParseError(fmt::format("Invalid .MC syntax: {}", kSyntax), state.line_number);
    }
    if (std::exchange(state.has_mc_line, true)) {
        spdlog::warn("Line {}: only the last .MC line is run", state.line_number);
    }
    auto& config = state.config->monte_carlo;
    config.num_runs = read_count(tokens[1], ".MC number of runs", state.line_number);
    if (config.num_runs == 0) {
        throw ParseError("Invalid .MC number of runs 0: at least one is needed", state.line_number);
    }
    config.analyses.clear();
    for (std::size_t i = 2; i < tokens.size(); ++i) {
        const auto word = util::to_upper_copy(tokens[i]);
        if (word.starts_with("SEED=")) {
            config.seed = read_count(word.substr(5), ".MC seed", state.line_number);
        } else if (word == "DC" || word == "AC" || word == "TRAN") {
            config.analyses.insert(word == "DC" ? SimMode::DC : word == "AC" ? SimMode::AC : SimMode::TRANSIENT);
        } else {
            throw ParseError(fmt::format("Invalid .MC argument '{}': {}", tokens[i], kSyntax), state.line_number);
        }
    }
    if (config.analyses.empty()) {
        throw ParseError(fmt::format("Invalid .MC syntax: {}", kSyntax), state.line_number);
    }
    spdlog::info("Parsed .MC: num_runs={}, seed={}", config.num_runs, config.seed);
}

void parse_tf_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // Parse .TF directive (Transfer function analysis)
    // Syntax: .TF output_signal input_source
    // Example: .TF v(out) Vin
    // Example: .TF i(Vload) Vin
    const auto args = waveform_arguments(tokens, 1);
    if (args.size() != 2) {
        throw ParseError("Invalid .TF syntax: .TF output_signal input_source",
                        state.line_number);
    }

    const auto& output_signal = args[0];
    const auto& input_source = args[1];

    // Validate output signal format (should be v(node) or i(source)), the
    // letter in either case, as TransferFunctionSolver reads it and as
    // .NOISE takes its V(
    bool valid_output = false;
    if (output_signal.size() >= 4) {
        const char kind =
            static_cast<char>(std::tolower(static_cast<unsigned char>(output_signal[0])));
        if ((kind == 'v' || kind == 'i') && output_signal[1] == '(' &&
            output_signal.back() == ')') {
            valid_output = true;
        }
    }

    if (!valid_output) {
        throw ParseError(fmt::format("Invalid .TF output signal format: {} (expected v(node) or i(source))", output_signal),
                        state.line_number);
    }

    if (state.config->tf.enabled)
        state.config->earlier_tf.push_back(std::move(state.config->tf));
    state.config->tf.output_signal = output_signal;
    state.config->tf.input_source = input_source;
    state.config->tf.enabled = true;

    spdlog::info("Parsed .TF: output={}, input={}", output_signal, input_source);

}

void parse_four_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // Parse .FOUR directive (Fourier analysis)
    // Syntax: .FOUR fundamental_freq signal
    // Example: .FOUR 1kHz v(out)
    // Example: .FOUR 60 i(Vload)
    if (tokens.size() < 3) {
        throw ParseError("Invalid .FOUR syntax: .FOUR fundamental_freq signal",
                        state.line_number);
    }

    // Parse fundamental frequency (with unit suffix support)
    std::string freq_str = tokens[1];

    // Strip "Hz" or "hz" suffix if present (e.g., "1kHz" -> "1k")
    if (freq_str.size() >= 2) {
        std::string last_two = freq_str.substr(freq_str.size() - 2);
        if (last_two == "Hz" || last_two == "hz" || last_two == "HZ") {
            freq_str = freq_str.substr(0, freq_str.size() - 2);
        }
    }

    Real fundamental_freq = parse_value_with_unit(freq_str);
    if (fundamental_freq <= 0.0) {
        throw ParseError(fmt::format("Invalid .FOUR fundamental frequency: {} (must be positive)", freq_str),
                        state.line_number);
    }

    // The signals: v(node), v(positive, negative) or i(branch), in any case
    const auto signals = waveform_arguments(tokens, 2);
    for (const auto& signal : signals) {
        bool valid_signal = util::par_expression(signal).has_value() || (signal[0] == '@' && signal.back() == ']');
        if (signal.size() >= 4) {
            const char kind = static_cast<char>(std::tolower(static_cast<unsigned char>(signal[0])));
            if ((kind == 'v' || kind == 'i') && signal[1] == '(' && signal.back() == ')') {
                valid_signal = true;
            }
        }
        if (!valid_signal) {
            throw ParseError(fmt::format("Invalid .FOUR signal format: {} (expected v(node), v(node,node), i(element) or par('...'))", signal),
                            state.line_number);
        }
    }

    // Store configuration
    state.config->fourier.fundamental_freq = fundamental_freq;
    state.config->fourier.signal = signals.front();
    state.config->fourier.signals = signals;
    state.config->fourier.enabled = true;

    spdlog::info("Parsed .FOUR: freq={} Hz, signals={}", fundamental_freq, fmt::join(signals, " "));

}

void parse_pz_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // Two-terminal-pair SPICE form, or the named input source form.
    SimulationConfig::PZ pz;
    if (tokens.size() == 7) {
        pz.input_positive = tokens[1];
        pz.input_negative = tokens[2];
        pz.node1 = tokens[3];
        pz.node2 = tokens[4];
        if (util::equals_icase(tokens[5], "vol"))
            pz.drive = SimulationConfig::PZ::Drive::VOLTAGE_PORT;
        else if (util::equals_icase(tokens[5], "cur"))
            pz.drive = SimulationConfig::PZ::Drive::CURRENT_PORT;
        else
            throw ParseError(".PZ input port requires VOL or CUR", state.line_number);
    } else if (tokens.size() == 5) {
        pz.node1 = tokens[1];
        pz.node2 = tokens[2];
        pz.input_source = tokens[3];
    } else {
        throw ParseError(".PZ requires in+ in- out+ out- VOL|CUR POL|ZER|PZ, "
                         "or out+ out- source POL|ZER|PZ", state.line_number);
    }
    const auto type = util::to_upper_copy(tokens.back());
    if (type == "POL" || type == "POLES")
        pz.type = SimulationConfig::PZ::AnalysisType::POLES_ONLY;
    else if (type == "ZER" || type == "ZEROS")
        pz.type = SimulationConfig::PZ::AnalysisType::ZEROS_ONLY;
    else if (type != "PZ")
        throw ParseError("invalid .PZ analysis type: " + tokens.back(), state.line_number);

    pz.enabled = true;
    if (state.config->pz.enabled)
        state.config->earlier_pz.push_back(std::move(state.config->pz));
    state.config->pz = std::move(pz);
}

// .DISTO <DEC|OCT|LIN> <points> <fstart> <fstop> [<f2overf1>], as ngspice's:
// the products of small signals that the sources apply with DISTOF1 at f1, on
// the points of the sweep, and with DISTOF2 at f2 = f2overf1 * fstart
// (DistortionSolver)
void parse_disto_directive(const std::vector<std::string>& tokens, ParseState& state) {
    const std::string syntax = ".DISTO <DEC|OCT|LIN> <points> <fstart> <fstop> [<f2overf1>]";
    const auto starts_with = [&](const char* sweep) { return tokens.size() > 1 && util::equals_icase(tokens[1], sweep); };
    if (!starts_with("DEC") && !starts_with("OCT") && !starts_with("LIN")) {
        // Also the line .DISTO RLOAD INTER [SKEW], which SPICE2 had
        throw ParseError(fmt::format("Invalid .DISTO: a frequency sweep is expected, {}", syntax), state.line_number);
    }
    if (tokens.size() < 5 || tokens.size() > 6) {
        throw ParseError(fmt::format("Invalid .DISTO syntax: {}", syntax), state.line_number);
    }
    SimulationConfig::Distortion request;
    request.sweep = read_ac_sweep(tokens, 1, {}, state);
    if (tokens.size() == 6) {
        request.f2_over_f1 = read_element_value(tokens[5], state);
        if (!(*request.f2_over_f1 > 0.0 && *request.f2_over_f1 < 1.0)) {
            throw ParseError(fmt::format("Invalid .DISTO: F2OVERF1 is {}, and must lie between 0 and 1", tokens[5]),
                             state.line_number);
        }
    }
    request.enabled = true;
    state.config->distortion = request;
}

// Makes a voltage source of the circuit a port of the S-parameter analysis
// (SParameterSolver): its resistance z0 lies in series with it in every
// analysis, as for ngspice-47's sources with portnum (run 2026-12-24).
void make_port(const std::string& source, Real number, const std::string& np, const std::string& nn,
               Real z0, ParseState& state) {
    if (!(number >= 1.0 && number <= 1e6) || number != std::floor(number)) {
        throw ParseError("The number of a port must be a whole number from 1", state.line_number);
    }
    if (!(z0 > 0.0) || !std::isfinite(z0)) {
        throw ParseError("The impedance of a port must be positive", state.line_number);
    }
    std::static_pointer_cast<devices::VoltageSource>(state.circuit->get_device(source))->set_port_resistance(z0);
    state.config->sparam.ports.push_back({static_cast<std::uint32_t>(number), np, nn, z0, source});
}

void parse_port_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // Parse .PORT directive (S-parameter port definition): the port is the
    // source vport<n> of 0 V, as from Vport<n> <node+> <node-> 0 PORTNUM <n> Z0 <z>
    // Syntax: .PORT <port_number> <node_positive> <node_negative> [Z=<impedance>]
    // Example: .PORT 1 in 0 Z=50
    // Example: .PORT 2 out 0 Z=75
    if (tokens.size() < 4) {
        throw ParseError("Invalid .PORT syntax: .PORT <port_number> <node_positive> <node_negative> [Z=<impedance>]",
                        state.line_number);
    }
    if (state.inside_subcircuit) {
        throw ParseError(".PORT belongs outside of a .SUBCKT", state.line_number);
    }
    Real impedance = 50.0;
    if (tokens.size() >= 5) {
        if (tokens[4].size() <= 2 || !util::equals_icase(tokens[4].substr(0, 2), "Z=")) {
            throw ParseError(fmt::format("Invalid .PORT impedance format: {} (expected Z=<value>)", tokens[4]),
                             state.line_number);
        }
        impedance = read_element_value(tokens[4].substr(2), state);
    }
    const std::string source = "vport" + tokens[1];
    state.circuit->add_voltage_source(source, tokens[2], tokens[3], 0.0);
    make_port(source, read_element_value(tokens[1], state), tokens[2], tokens[3], impedance, state);
}

// A .FUNC line. The last definition of a name, in either case, holds.
void parse_func_directive(const std::string& line, ParseState& state) {
    const auto definition = util::read_function_definition(line);
    if (!definition) {
        throw ParseError("Invalid .FUNC syntax: .FUNC <name>(<argument>, ...) {<expression>}", state.line_number);
    }
    const auto& [name, arguments, body] = *definition;
    if (arguments.size() > util::ExpressionFunction::kMost) {
        throw ParseError(fmt::format(".FUNC {} has {} arguments, more than {}", name, arguments.size(),
                                     util::ExpressionFunction::kMost), state.line_number);
    }
    auto& functions = state.config->global_funcs;
    std::erase_if(functions, [&](const auto& earlier) { return util::equals_icase(earlier.first, name); });
    functions[name] = fmt::format("{}|{}", fmt::join(arguments, ", "), body);
}

} // namespace kirimaspice::parser

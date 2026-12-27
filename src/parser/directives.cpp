// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/directives.cpp
#include "directives.hpp"

#include "control_commands.hpp"

#include "kirimaspice/circuit/behavioral_lines.hpp"
#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/voltage_source.hpp"
#include "kirimaspice/measure/analysis_measures.hpp"
#include "kirimaspice/util/expression_constants.hpp"
#include "kirimaspice/util/expression_functions.hpp"
#include "kirimaspice/util/expression_names.hpp"
#include "kirimaspice/util/source_syntax.hpp"
#include "kirimaspice/util/string_utils.hpp"
#include "kirimaspice/util/units.hpp"

#include <fmt/ranges.h>  // fmt::join
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <sstream>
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
// writes for a step of its own choice, is a thousandth of TSTOP.
static void read_transient_times(const std::vector<std::string>& values,
                                 SimulationConfig::Transient& transient) {
    const Real tstop = parse_value_with_unit(values.at(1));
    const Real given_step = parse_value_with_unit(values.at(0));
    if (given_step < 0.0) {
        throw std::runtime_error(
            fmt::format("TSTEP of a transient analysis must not be negative, not '{}'", values[0]));
    }
    const Real tstep = given_step > 0.0 ? given_step : tstop / 1000.0;
    const Real tstart = values.size() >= 3 ? parse_value_with_unit(values[2]) : 0.0;
    Real tmax = tstep;
    if (values.size() >= 4) {
        const Real given = parse_value_with_unit(values[3]);
        if (given < 0.0) {
            throw std::runtime_error(
                fmt::format("TMAX of a transient analysis must not be negative, not '{}'", values[3]));
        }
        if (given > 0.0) {
            tmax = given;
        }
    }
    if (!(tstart < tstop)) {
        throw std::runtime_error(fmt::format(
            "TSTART ({}) of a transient analysis must be less than TSTOP ({})", tstart, tstop));
    }
    transient.initial_step = tstep;
    transient.max_step = tmax;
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
        read_transient_times(numeric_tokens, state.config->transient);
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
                          std::size_t line_number, parser::ExpressionEvaluator& evaluator, SimulationConfig& config,
                          circuit::CircuitGraph& circuit, ControlAlterations& edits) {
    std::vector<std::string> tokens{directive};
    tokens.insert(tokens.end(), args.begin(), args.end());
    ParseState state;
    state.circuit = &circuit;
    state.evaluator = &evaluator;
    state.config = &config;
    state.line_number = line_number;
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

// The options of other simulators that are a word without a value, NOACCT or
// AUTOSTOP. The switches of kirimaspice itself are in value_of_lone_option.
enum class ForeignFlag {
    NO_EFFECT,    // on the results: it chooses what is printed, logged or kept,
                  // or asks for what kirimaspice does in any case
    UNSUPPORTED,  // it changes the computation, the points that are kept, or
                  // which netlists are read
};

static std::optional<ForeignFlag> foreign_flag(const std::string& name) {
    using enum ForeignFlag;
    static const std::map<std::string, ForeignFlag> flags = {
        // ngspice-47, manual chapter 11.1. KLU is the solver here, and gives
        // what SPARSE gives; the level 3 MOSFET follows the published
        // equations, which ngspice computes with BADMOS3.
        {"acct", NO_EFFECT}, {"noacct", NO_EFFECT}, {"noinit", NO_EFFECT}, {"list", NO_EFFECT},
        {"nomod", NO_EFFECT}, {"nopage", NO_EFFECT}, {"node", NO_EFFECT}, {"norefvalue", NO_EFFECT},
        {"opts", NO_EFFECT}, {"seedinfo", NO_EFFECT}, {"keepopinfo", NO_EFFECT}, {"klu", NO_EFFECT},
        {"sparse", NO_EFFECT}, {"badmos3", NO_EFFECT},
        {"autostop", UNSUPPORTED}, {"interp", UNSUPPORTED}, {"noopiter", UNSUPPORTED},
        {"noopac", UNSUPPORTED}, {"trytocompact", UNSUPPORTED},
        // PSpice, reference guide, .OPTIONS. STEPGMIN tries Gmin stepping and
        // then supply stepping where Newton's method fails, as OP_FALLBACK does.
        {"expand", NO_EFFECT}, {"library", NO_EFFECT}, {"nobias", NO_EFFECT}, {"noecho", NO_EFFECT},
        {"nooutmsg", NO_EFFECT}, {"noprbmsg", NO_EFFECT}, {"noreuse", NO_EFFECT}, {"stepgmin", NO_EFFECT},
        {"noictranslate", UNSUPPORTED},
        // LTspice, help page of .OPTIONS
        {"debugtran", NO_EFFECT}, {"fastaccess", NO_EFFECT}, {"logopinfo", NO_EFFECT},
        {"logparams", NO_EFFECT}, {"nomarch", NO_EFFECT}, {"no_caret_warning", NO_EFFECT},
        {"allow_ambiguous_models", UNSUPPORTED}, {"flagloads", UNSUPPORTED}, {"reject_number_tails", UNSUPPORTED},
    };
    const auto it = flags.find(name);
    return it == flags.end() ? std::nullopt : std::optional(it->second);
}

// The value of an option written as a word alone: 1 for the switches of
// kirimaspice, and nothing for the options that need a value
static std::string value_of_lone_option(const std::string& name) {
    static const std::set<std::string> switches = {
        "adaptive_step", "op_fallback", "source_stepping", "gmin_stepping", "dyn_gmin", "continuation",
        "pseudo_transient", "voltage_limiting", "wnflag"};
    return switches.contains(name) ? "1" : "";
}

OptionText split_option(const std::string& token) {
    const auto eq = token.find('=');
    const std::string name = util::to_lower_copy(token.substr(0, eq));
    return {name, eq == std::string::npos ? value_of_lone_option(name) : token.substr(eq + 1)};
}

bool is_off(const OptionText& option) { return option.value == "0" || util::equals_icase(option.value, "false"); }

bool saves_currents(const std::string& name) {
    return name == "savecurrents" || name == "savecurrents_mos1" || name == "savecurrents_bsim3" ||
           name == "savecurrents_bsim4";
}

std::vector<std::string> parse_options_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // Parse .OPTION directive (ngspice-compatible)
    // Syntax: .OPTION optname=value switch optname=value ...
    // Supported options:
    //   Integration methods: method=trap|gear|euler|bdf2|bdf3|gear2|gear3|tr_bdf2|ndf2|auto
    //   Error estimation: error_est=physical|predictor_corrector|combined
    //   Tolerances: trtol, chgtol, abstol, reltol, vntol, lte_abstol, lte_reltol
    //   Iteration limits: itl1, itl2, itl4
    //   Numerical stability and temperatures: gmin, cshunt, temp, tnom
    //   Random waveforms of sources: seed
    //   Models: wnflag (the width that chooses among binned BSIM4 cards)
    //   Integration parameters: maxord (1-6)
    //   Source Stepping: source_stepping, source_steps, source_start
    //   Gmin Stepping: gmin_stepping, gmin_steps, gmin_start, gmin_end
    //   Voltage Limiting: voltage_limiting

    std::vector<std::string> unknown;
    for (size_t i = 1; i < tokens.size(); ++i) {
        const OptionText option = split_option(tokens[i]);
        const std::string& opt_name = option.name;
        const std::string opt_value = util::to_lower_copy(option.value);

        if (const auto flag = foreign_flag(opt_name)) {
            if (*flag == ForeignFlag::UNSUPPORTED && !is_off(option)) {
                spdlog::warn("Line {}: .OPTIONS {} is not supported and is ignored", state.line_number,
                             util::to_upper_copy(opt_name));
            }
        }
        // read_output_probes has put the probes of the currents into the circuit
        else if (saves_currents(opt_name)) {
            if (opt_name != "savecurrents" && !is_off(option)) {
                spdlog::warn("Line {}: .OPTIONS {} saves the currents into the terminals, as SAVECURRENTS does, "
                             "but not the inner ones, such as @m1[ibd]",
                             state.line_number, util::to_upper_copy(opt_name));
            }
        }
        // Parse integration method
        else if (opt_name == "method") {
            auto& tran = state.config->transient;
            if (opt_value == "trap" || opt_value == "trapezoidal" || opt_value == "auto") {
                tran.method = IntegrationMethod::TRAPEZOIDAL;
            } else if (opt_value == "euler" || opt_value == "be" || opt_value == "bdf1") {
                tran.method = IntegrationMethod::BACKWARD_EULER;
            } else if (opt_value == "gear" || opt_value == "gear2" || opt_value == "bdf2") {
                tran.method = IntegrationMethod::GEAR2;
            } else if (opt_value == "gear3" || opt_value == "bdf3") {
                tran.method = IntegrationMethod::GEAR3;
            } else if (opt_value == "tr_bdf2" || opt_value == "trbdf2" || opt_value == "tr-bdf2") {
                tran.method = IntegrationMethod::TR_BDF2;
            } else if (opt_value == "ndf2") {
                tran.method = IntegrationMethod::NDF2;
            } else if (opt_value.empty()) {
                warn_option_without_value(opt_name);
                continue;
            } else {
                spdlog::warn("Ignoring unknown integration method: {}", opt_value);
                continue;
            }
            // ADAPTIVE_STEP controls the step size independently of METHOD.
            // A named formula opts out of automatic order even when it is
            // the fixed-step default (trap). Last valid METHOD wins.
            tran.adaptive_order = opt_value == "auto";
            spdlog::debug("Set method={}", opt_value);
        }
        // Parse error estimation method (KirimaSpice extension)
        else if (opt_name == "error_est" || opt_name == "errmethod") {
            if (opt_value == "physical" || opt_value == "charge" || opt_value == "embedded") {
                state.config->transient.error_est = ErrorEstimation::PHYSICAL;
                spdlog::debug("Set error_est=PHYSICAL");
            } else if (opt_value == "predictor_corrector" || opt_value == "pc" || opt_value == "dvdt") {
                state.config->transient.error_est = ErrorEstimation::PREDICTOR_CORRECTOR;
                spdlog::debug("Set error_est=PREDICTOR_CORRECTOR");
            } else if (opt_value == "combined" || opt_value == "both") {
                state.config->transient.error_est = ErrorEstimation::COMBINED;
                spdlog::debug("Set error_est=COMBINED");
            } else if (opt_value.empty()) {
                warn_option_without_value(opt_name);
            } else {
                spdlog::warn("Unknown error estimation method: {}, using default", opt_value);
            }
        }
        // The transient's step: fixed by default, chosen by the local
        // truncation error with ADAPTIVE_STEP=1, as a person decided on
        // 2026-12-06 (TransientSolver::run_adaptive_timestepping)
        else if (opt_name == "adaptive_step") {
            if (auto v = safe_stoi(opt_value, "adaptive_step")) {
                state.config->transient.use_adaptive_timestep = (*v != 0);
                spdlog::debug("Set adaptive_step={}", state.config->transient.use_adaptive_timestep);
            }
        }
        // Parse tolerance parameters (safe parsing)
        else if (opt_name == "trtol") {
            if (auto v = safe_stod(opt_value, "trtol")) {
                state.config->transient.trtol = *v;
                spdlog::debug("Set trtol={}", *v);
            }
        } else if (opt_name == "chgtol") {
            if (auto v = safe_stod(opt_value, "chgtol")) {
                state.config->transient.chgtol = *v;
                spdlog::debug("Set chgtol={}", *v);
            }
        } else if (opt_name == "abstol") {
            if (auto v = safe_stod(opt_value, "abstol")) {
                state.config->transient.abstol = *v;
                state.config->dc.abstol = *v;
                spdlog::debug("Set abstol={}", *v);
            }
        } else if (opt_name == "reltol") {
            if (auto v = safe_stod(opt_value, "reltol")) {
                state.config->transient.reltol = *v;
                state.config->dc.reltol = *v;
                spdlog::debug("Set reltol={}", *v);
            }
        } else if (opt_name == "vntol") {
            if (auto v = safe_stod(opt_value, "vntol")) {
                state.config->transient.vntol = *v;
                state.config->dc.vntol = *v;
                spdlog::debug("Set vntol={}", *v);
            }
        } else if (opt_name == "lte_abstol") {
            if (auto v = safe_stod(opt_value, "lte_abstol")) {
                state.config->transient.lte_abstol = *v;
                spdlog::debug("Set lte_abstol={}", *v);
            }
        } else if (opt_name == "lte_reltol") {
            if (auto v = safe_stod(opt_value, "lte_reltol")) {
                state.config->transient.lte_reltol = *v;
                spdlog::debug("Set lte_reltol={}", *v);
            }
        }
        // Parse iteration limits (SPICE standard)
        else if (opt_name == "itl1") {
            if (auto v = safe_stoi(opt_value, "itl1")) {
                state.config->dc.max_iterations = *v;
                spdlog::debug("Set ITL1 (DC max iterations)={}", *v);
            }
        } else if (opt_name == "itl2") {
            if (auto v = safe_stoi(opt_value, "itl2")) {
                state.config->dc.dc_sweep_max_iterations = *v;
                spdlog::debug("Set ITL2 (DC sweep max iterations)={}", *v);
            }
        } else if (opt_name == "itl4") {
            if (auto v = safe_stoi(opt_value, "itl4")) {
                state.config->transient.max_iterations = *v;
                spdlog::debug("Set ITL4 (Transient max iterations)={}", *v);
            }
        } else if (opt_name == "itl5") {
            if (auto v = safe_stoi(opt_value, "itl5")) {
                state.config->transient.max_timesteps = *v;
                spdlog::debug("Set ITL5 (Transient max timesteps)={}", *v);
            }
        } else if (opt_name == "itl6") {
            if (auto v = safe_stoi(opt_value, "itl6")) {
                state.config->dc.source_stepping_max_iterations = *v;
                spdlog::debug("Set ITL6 (Source stepping iterations)={}", *v);
            }
        }
        // Parse numerical stability parameters
        else if (opt_name == "gmin") {
            if (auto v = safe_stod(opt_value, "gmin")) {
                state.config->gmin = *v;
                spdlog::debug("Set GMIN (minimum conductance)={}", *v);
            }
        } else if (opt_name == "cshunt") {
            if (auto v = safe_stod(opt_value, "cshunt")) {
                if (*v < 0.0) {
                    spdlog::warn("Line {}: .OPTIONS CSHUNT={} is negative and ignored", state.line_number, opt_value);
                } else {
                    state.config->cshunt = *v;
                    spdlog::debug("Set CSHUNT (capacitance from each node to ground)={}", *v);
                }
            }
        } else if (opt_name == "seed") {
            if (auto v = safe_stod(opt_value, "seed")) {
                if (*v < 1.0 || *v != std::floor(*v) || *v > 0x1p53) {
                    spdlog::warn("Line {}: .OPTIONS SEED={} is no positive integer and ignored", state.line_number, opt_value);
                } else {
                    state.config->seed = static_cast<std::uint64_t>(*v);
                }
            }
        } else if (opt_name == "tnom" || opt_name == "wnflag") {
            // read_model_context reads the top-level option before creating any device.
            if (state.inside_subcircuit) {
                spdlog::warn("Line {}: .OPTIONS {} inside a .SUBCKT is ignored", state.line_number,
                             util::to_upper_copy(opt_name));
            }
        } else if (opt_name == "temp") {
            // Temperature in Celsius, convert to Kelvin
            if (auto v = safe_stod(opt_value, "temp")) {
                state.config->temperature = core::celsius_to_kelvin(*v);
                state.config->temperature_explicitly_set = true;
                spdlog::debug("Set TEMP={}°C ({}K)", *v, state.config->temperature);
            }
        }
        // Parse integration method parameters
        else if (opt_name == "maxord" || opt_name == "maxorder") {
            if (auto v = safe_stoi(opt_value, "maxord")) {
                if (*v >= 1 && *v <= 6) {
                    state.config->transient.max_order = static_cast<std::uint32_t>(*v);
                    spdlog::debug("Set MAXORD (max BDF order)={}", *v);
                } else {
                    spdlog::warn("MAXORD={} out of range [1,6], using default", *v);
                }
            }
        }
        // Parse Source Stepping parameters
        else if (opt_name == "source_stepping") {
            if (auto v = safe_stoi(opt_value, "source_stepping")) {
                state.config->dc.enable_source_stepping = (*v != 0);
                spdlog::debug("Set source_stepping={}", state.config->dc.enable_source_stepping);
            }
        } else if (opt_name == "source_steps") {
            if (auto v = safe_stoi(opt_value, "source_steps")) {
                state.config->dc.source_stepping_steps = *v;
                spdlog::debug("Set source_steps={}", *v);
            }
        } else if (opt_name == "source_start") {
            if (auto v = safe_stod(opt_value, "source_start")) {
                state.config->dc.source_stepping_start = *v;
                spdlog::debug("Set source_start={}", *v);
            }
        }
        else if (opt_name == "op_fallback") {
            if (auto v = safe_stoi(opt_value, "op_fallback")) {
                state.config->dc.op_fallback = (*v != 0);
                spdlog::debug("Set op_fallback={}", state.config->dc.op_fallback);
            }
        }
        // Parse Gmin Stepping parameters
        else if (opt_name == "gmin_stepping") {
            if (auto v = safe_stoi(opt_value, "gmin_stepping")) {
                state.config->dc.enable_gmin_stepping = (*v != 0);
                spdlog::debug("Set gmin_stepping={}", state.config->dc.enable_gmin_stepping);
            }
        } else if (opt_name == "gmin_steps") {
            if (auto v = safe_stoi(opt_value, "gmin_steps")) {
                state.config->dc.gmin_stepping_steps = *v;
                spdlog::debug("Set gmin_steps={}", *v);
            }
        } else if (opt_name == "gmin_start") {
            if (auto v = safe_stod(opt_value, "gmin_start")) {
                state.config->dc.gmin_start = *v;
                spdlog::debug("Set gmin_start={}", *v);
            }
        } else if (opt_name == "gmin_end") {
            if (auto v = safe_stod(opt_value, "gmin_end")) {
                state.config->dc.gmin_end = *v;
                spdlog::debug("Set gmin_end={}", *v);
            }
        }
        // Parse Dynamic Gmin parameters
        else if (opt_name == "dyn_gmin") {
            if (auto v = safe_stoi(opt_value, "dyn_gmin")) {
                state.config->dc.enable_dynamic_gmin = (*v != 0);
                spdlog::debug("Set dyn_gmin={}", state.config->dc.enable_dynamic_gmin);
            }
        } else if (opt_name == "dyn_gmin_start") {
            if (auto v = safe_stod(opt_value, "dyn_gmin_start")) {
                state.config->dc.dynamic_gmin_start = *v;
                spdlog::debug("Set dyn_gmin_start={}", *v);
            }
        } else if (opt_name == "dyn_gmin_min") {
            if (auto v = safe_stod(opt_value, "dyn_gmin_min")) {
                state.config->dc.dynamic_gmin_min = *v;
                spdlog::debug("Set dyn_gmin_min={}", *v);
            }
        } else if (opt_name == "dyn_gmin_max") {
            if (auto v = safe_stod(opt_value, "dyn_gmin_max")) {
                state.config->dc.dynamic_gmin_max = *v;
                spdlog::debug("Set dyn_gmin_max={}", *v);
            }
        } else if (opt_name == "dyn_gmin_inc") {
            if (auto v = safe_stod(opt_value, "dyn_gmin_inc")) {
                state.config->dc.dynamic_gmin_increase_factor = *v;
                spdlog::debug("Set dyn_gmin_inc={}", *v);
            }
        } else if (opt_name == "dyn_gmin_dec") {
            if (auto v = safe_stod(opt_value, "dyn_gmin_dec")) {
                state.config->dc.dynamic_gmin_decrease_factor = *v;
                spdlog::debug("Set dyn_gmin_dec={}", *v);
            }
        } else if (opt_name == "dyn_gmin_stall") {
            if (auto v = safe_stoi(opt_value, "dyn_gmin_stall")) {
                state.config->dc.dynamic_gmin_stall_iterations = *v;
                spdlog::debug("Set dyn_gmin_stall={}", *v);
            }
        } else if (opt_name == "dyn_gmin_improve") {
            if (auto v = safe_stod(opt_value, "dyn_gmin_improve")) {
                state.config->dc.dynamic_gmin_improvement_threshold = *v;
                spdlog::debug("Set dyn_gmin_improve={}", *v);
            }
        } else if (opt_name == "dyn_gmin_target") {
            if (auto v = safe_stod(opt_value, "dyn_gmin_target")) {
                state.config->dc.dynamic_gmin_residual_target = *v;
                spdlog::debug("Set dyn_gmin_target={}", *v);
            }
        }
        // Continuation method
        else if (opt_name == "continuation") {
            if (auto v = safe_stoi(opt_value, "continuation")) {
                state.config->dc.enable_continuation_method = (*v != 0);
                spdlog::debug("Set continuation={}", state.config->dc.enable_continuation_method);
            }
        } else if (opt_name == "continuation_steps") {
            if (auto v = safe_stoi(opt_value, "continuation_steps")) {
                state.config->dc.continuation_steps = *v;
                spdlog::debug("Set continuation_steps={}", *v);
            }
        } else if (opt_name == "continuation_start") {
            if (auto v = safe_stod(opt_value, "continuation_start")) {
                state.config->dc.continuation_start = *v;
                spdlog::debug("Set continuation_start={}", *v);
            }
        }
        // Pseudo transient
        else if (opt_name == "pseudo_transient") {
            if (auto v = safe_stoi(opt_value, "pseudo_transient")) {
                state.config->dc.enable_pseudo_transient = (*v != 0);
                spdlog::debug("Set pseudo_transient={}", state.config->dc.enable_pseudo_transient);
            }
        } else if (opt_name == "pseudo_dt") {
            if (auto v = safe_stod(opt_value, "pseudo_dt")) {
                state.config->dc.pseudo_transient_dt = *v;
                spdlog::debug("Set pseudo_dt={}", *v);
            }
        } else if (opt_name == "pseudo_steps") {
            if (auto v = safe_stoi(opt_value, "pseudo_steps")) {
                state.config->dc.pseudo_transient_steps = *v;
                spdlog::debug("Set pseudo_steps={}", *v);
            }
        } else if (opt_name == "pseudo_cap") {
            if (auto v = safe_stod(opt_value, "pseudo_cap")) {
                state.config->dc.pseudo_transient_capacitance = *v;
                spdlog::debug("Set pseudo_cap={}", *v);
            }
        }
        // Parse Voltage Limiting parameter
        else if (opt_name == "voltage_limiting") {
            if (auto v = safe_stoi(opt_value, "voltage_limiting")) {
                state.config->dc.enable_voltage_limiting = (*v != 0);
                spdlog::debug("Set voltage_limiting={}", state.config->dc.enable_voltage_limiting);
            }
        }
        // How LTspice stores and prints its waveforms
        else if (opt_name == "plotwinsize" || opt_name == "numdgt") {
        }
        else {
            unknown.push_back(opt_name);
        }
    }

    spdlog::debug("Parsed .OPTION directive with {} parameters", tokens.size() - 1);
    return unknown;
}

void parse_ic_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // Parse .IC directive (Initial Conditions for transient analysis)
    // Syntax: .IC V(node1)=value V(node2)=value ...
    // Example: .IC V(out)=2.5 V(n1)=1.2
    for (size_t i = 1; i < tokens.size(); ++i) {
        std::string ic_spec = tokens[i];

        // Parse V(node)=value
        size_t eq_pos = ic_spec.find('=');
        if (eq_pos == std::string::npos) {
            spdlog::warn("Skipping malformed .IC specification (no '='): {}", ic_spec);
            continue;
        }

        std::string node_spec = ic_spec.substr(0, eq_pos);  // "V(node)"
        std::string value_str = ic_spec.substr(eq_pos + 1);  // "value"

        // Extract node name from V(node)
        if (node_spec.size() < 3 || std::toupper(static_cast<unsigned char>(node_spec[0])) != 'V' || node_spec[1] != '(') {
            spdlog::warn("Invalid .IC node specification (expected V(node)): {}", node_spec);
            continue;
        }

        size_t close_paren = node_spec.find(')');
        if (close_paren == std::string::npos) {
            spdlog::warn("Invalid .IC node specification (missing ')'): {}", node_spec);
            continue;
        }

        std::string node_name = node_spec.substr(2, close_paren - 2);
        Real value = parse_value_with_unit(value_str);

        // Store in config
        state.config->ic[node_name] = value;
        spdlog::debug("Set .IC V({})={}", node_name, value);
    }

    spdlog::debug("Parsed .IC directive with {} initial conditions", tokens.size() - 1);
}

void parse_nodeset_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // Parse .NODESET directive (Initial guess for DC analysis convergence)
    // Syntax: .NODESET V(node1)=value V(node2)=value ...
    // Example: .NODESET V(out)=2.5 V(n1)=1.2
    for (size_t i = 1; i < tokens.size(); ++i) {
        std::string nodeset_spec = tokens[i];

        // Parse V(node)=value
        size_t eq_pos = nodeset_spec.find('=');
        if (eq_pos == std::string::npos) {
            spdlog::warn("Skipping malformed .NODESET specification (no '='): {}", nodeset_spec);
            continue;
        }

        std::string node_spec = nodeset_spec.substr(0, eq_pos);  // "V(node)"
        std::string value_str = nodeset_spec.substr(eq_pos + 1);  // "value"

        // Extract node name from V(node)
        if (node_spec.size() < 3 || std::toupper(static_cast<unsigned char>(node_spec[0])) != 'V' || node_spec[1] != '(') {
            spdlog::warn("Invalid .NODESET node specification (expected V(node)): {}", node_spec);
            continue;
        }

        size_t close_paren = node_spec.find(')');
        if (close_paren == std::string::npos) {
            spdlog::warn("Invalid .NODESET node specification (missing ')'): {}", node_spec);
            continue;
        }

        std::string node_name = node_spec.substr(2, close_paren - 2);
        Real value = parse_value_with_unit(value_str);

        // Store in config
        state.config->nodeset[node_name] = value;
        spdlog::debug("Set .NODESET V({})={}", node_name, value);
    }

    spdlog::debug("Parsed .NODESET directive with {} node hints", tokens.size() - 1);
}

void parse_print_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // Parse .PRINT directive (Selective signal output)
    // Syntax: .PRINT op|dc|tran|ac|disto|noise signal1 signal2 ...
    // Examples:
    //   .PRINT dc v(out) i(v1)
    //   .PRINT tran v(in) v(out) i(r1)
    //   .PRINT ac vdb(out) vp(out) vm(out)
    // Supported signal types:
    //   v(node)    - Node voltage
    //   i(source)  - Branch current
    //   vdb(node)  - Voltage in dB (20*log10|V|)
    //   vp(node)   - Voltage phase (degrees)
    //   vm(node)   - Voltage magnitude

    if (tokens.size() < 3) {
        spdlog::warn("Invalid .PRINT syntax (expected: .PRINT op|dc|tran|ac|disto|noise signal1 signal2 ...)");
        return;
    }

    std::string analysis_type = tokens[1];
    std::transform(analysis_type.begin(), analysis_type.end(), analysis_type.begin(), ::tolower);

    // Validate analysis type
    if (analysis_type != "op" && analysis_type != "dc" && analysis_type != "tran" && analysis_type != "ac" &&
        analysis_type != "disto" && analysis_type != "noise") {
        spdlog::warn("Invalid .PRINT analysis type: {} (expected op|dc|tran|ac|disto|noise)", analysis_type);
        return;
    }

    // .PRINT OP, DC, TRAN, AC, DISTO and NOISE are recorded as directives of
    // their own (SimulationConfig::directives_read), since a program may
    // print one kind and not another
    std::string kind = analysis_type;
    util::to_upper_inplace(kind);
    state.config->directives_read.insert(".PRINT " + kind);

    const auto signals = waveform_arguments(tokens, 2);
    if (analysis_type == "noise") {
        // The table of .NOISE has both spectra and their totals, with or
        // without this line: onoise_spectrum, V(ONOISE), inoise and all
        for (const auto& signal : signals) {
            const std::string name = util::to_upper_copy(signal);
            if (name != "ALL" && name.find("NOISE") == std::string::npos) {
                spdlog::warn("Line {}: .PRINT NOISE {}: .NOISE gives onoise and inoise; left out", state.line_number, signal);
            }
        }
        return;
    }
    for (const auto& signal : signals) {

        // Store signal in config (analysis type is implicit, can be extracted later)
        state.config->output.print_signals.push_back(signal);
        if (analysis_type == "tran") {
            state.config->output.print_tran_signals.push_back(signal);
        } else if (analysis_type == "op") {
            state.config->output.print_op_signals.push_back(signal);
        } else if (analysis_type == "dc") {
            state.config->output.print_dc_signals.push_back(signal);
        } else if (analysis_type == "disto") {
            state.config->output.print_disto_signals.push_back(signal);
        } else {
            state.config->output.print_ac_signals.push_back(signal);
        }
        spdlog::debug("Added .PRINT signal: {}", signal);
    }

    spdlog::debug("Parsed .PRINT {} directive with {} signals", analysis_type, signals.size());
}

void parse_save_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // Parse .SAVE directive (Selective signal saving to SSF)
    // Syntax: .SAVE signal1 signal2 ...
    // Examples:
    //   .SAVE v(out) v(in)
    //   .SAVE v(out) i(v1) i(r1)
    // Note: .SAVE signals are also added to .PRINT automatically

    if (tokens.size() < 2) {
        spdlog::warn("Invalid .SAVE syntax (expected: .SAVE signal1 signal2 ...)");
        return;
    }

    // Parse signal specifications
    for (size_t i = 1; i < tokens.size(); ++i) {
        std::string signal = tokens[i];

        // Store signal in config
        state.config->output.save_signals.push_back(signal);
        // Also add to print_signals (save implies print)
        state.config->output.print_signals.push_back(signal);
        // and among the signals the output files keep (output::SavedSignals)
        state.config->output.saved_signals.push_back(signal);
        spdlog::debug("Added .SAVE signal: {}", signal);
    }

    // Set save_all to false (selective save mode)
    state.config->output.save_all = false;

    spdlog::debug("Parsed .SAVE directive with {} signals (selective save mode enabled)", tokens.size() - 1);
}

// .PROBE [<signal> ...]: read_output_probes has put the sources of its currents
// into the circuit and written each as i(<label>)
void parse_probe_directive(const std::vector<std::string>& tokens, ParseState& state) {
    for (const auto& signal : waveform_arguments(tokens, 1)) {
        const std::string kind = util::to_upper_copy(signal.substr(0, signal.find('(')));
        if (kind == "V" || kind == "I") {
            state.config->output.probe_signals.push_back(signal);
        } else {
            spdlog::warn("Line {}: .PROBE {}: only v() and i() are probed; left out", state.line_number, signal);
        }
    }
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

// .MEAS[URE] TRAN|DC|AC <name> <measure>: the forms of ngspice that the
// program evaluates after that analysis (measure::MeasureEngine); <t> is a
// time, a value of the swept source or a frequency:
//   TRIG <signal> VAL=<v> [TD=<t>] [RISE|FALL|CROSS=<n>|LAST]   (or TRIG AT=<t>)
//     TARG <signal> VAL=<v> [TD=<t>] [RISE|FALL|CROSS=<n>|LAST] (or TARG AT=<t>)
//   FIND <signal> AT=<t>
//   FIND <signal> WHEN <condition> [RISE|FALL|CROSS=<n>|LAST] [TD=<t>] [FROM=<t>] [TO=<t>]
//   WHEN <condition> [RISE|FALL|CROSS=<n>|LAST] [TD=<t>] [FROM=<t>] [TO=<t>]
//     with <condition> one of <signal>=<v> and <signal>=<signal>
//   MAX|MIN|PP|AVG|RMS|INTEG <signal> [FROM=<t>] [TO=<t>]
//   PARAM=<expression> of measures, parameters and functions
// Keywords are read in either case, with or without blanks around "=". A
// line of another analysis (SP, NOISE) or of a form not in this list (DERIV)
// is named in a warning and not evaluated: it is no error, as such a line
// was ignored before. GOAL, MINVAL and WEIGHT, by which other simulators'
// optimizers weigh a measure, are named in a warning and left out.
void parse_measure_directive(const std::vector<std::string>& tokens, ParseState& state, bool command) {
    auto not_read = [&](const std::string& why) {
        std::string line;
        for (const auto& token : tokens) {
            line += (line.empty() ? "" : " ") + token;
        }
        spdlog::warn("Line {}: {} is not evaluated ({})", state.line_number, line, why);
    };
    if (tokens.size() < 4) {
        not_read("expected .MEASURE <analysis> <name> <measure>");
        return;
    }
    // The analysis: the transient, the DC sweep or AC
    static const std::map<std::string, SimMode> kAnalyses = {
        {"TRAN", SimMode::TRANSIENT}, {"DC", SimMode::DC}, {"AC", SimMode::AC}};
    const auto given = util::to_upper_copy(tokens[1]);
    const auto analysis = kAnalyses.find(command && given == "SP" ? "AC" : given);
    if (analysis == kAnalyses.end()) {
        not_read("only .MEASURE TRAN, DC and AC are evaluated");
        return;
    }

    // The words of the measure: blanks around "=" and inside parentheses,
    // braces and quotes are no separators
    std::string text;
    for (std::size_t i = 3; i < tokens.size(); ++i) {
        text += (i > 3 ? " " : "") + tokens[i];
    }
    std::string packed;
    int depth = 0;
    bool quoted = false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char ch = text[i];
        if (ch == '(' || ch == '{') {
            ++depth;
        }
        if (ch == ')' || ch == '}') {
            --depth;
        }
        if (ch == '\'') {
            quoted = !quoted;
        }
        if (std::isspace(static_cast<unsigned char>(ch))) {
            std::size_t next = i;
            while (next < text.size() && std::isspace(static_cast<unsigned char>(text[next])))
                ++next;
            const bool by_equals = (!packed.empty() && packed.back() == '=') ||
                                   (next < text.size() && text[next] == '=');
            if (depth > 0 || quoted || by_equals) {
                continue;
            }
        }
        packed += ch;
    }
    std::vector<std::string> words;
    {
        // FROM 0 TO 1m, as LTspice allows, for FROM=0 TO=1m
        static const std::set<std::string> kKeys = {"FROM", "TO", "AT", "VAL", "TD", "RISE", "FALL", "CROSS"};
        std::istringstream stream(packed);
        std::string word;
        std::string goals;
        while (stream >> word) {
            if (std::string value; kKeys.contains(util::to_upper_copy(word)) && stream >> value) word += "=" + value;
            const std::string key = util::to_upper_copy(word.substr(0, word.find('=')));
            if (word.size() > key.size() && (key == "GOAL" || key == "MINVAL" || key == "WEIGHT")) {
                goals += (goals.empty() ? "" : ", ") + key;
            } else {
                words.push_back(word);
            }
        }
        if (!goals.empty()) {
            spdlog::warn("Line {}: .MEASURE {} is evaluated without {}; .OPTIMIZE takes its goal from TARGET",
                         state.line_number, tokens[2], goals);
            packed = fmt::format("{}", fmt::join(words, " "));
        }
    }

    MeasureConfig measure;
    measure.name = tokens[2];
    measure.analysis_type = analysis->second;

    // v(...) or i(...); in AC with the letters of a part after the v or i
    // (vdb, vm, vp, vr, vi), which the analysis reads (measure::ac_measures)
    const bool with_parts = analysis->second == SimMode::AC;
    // or par('...'), or outside AC an operating value of a device, @M1[gm]
    auto is_signal = [with_parts](const std::string& word) {
        if (util::par_expression(word)) return true;
        if (word.starts_with('@') && word.back() == ']') return !with_parts;
        const auto open = word.find('(');
        if (open == std::string::npos || open == 0 || word.back() != ')') {
            return false;
        }
        const std::string kind = util::to_upper_copy(word.substr(0, open));
        if (kind[0] != 'V' && kind[0] != 'I') {
            return false;
        }
        return kind.size() == 1 ||
               (with_parts && std::all_of(kind.begin() + 1, kind.end(),
                                          [](unsigned char ch) { return std::isalpha(ch) != 0; }));
    };
    // A value: a number with an optional scale factor, or a parameter or an
    // expression of parameters, bare, in braces or in quotes, as ngspice-45.2
    // takes them (val={half}, at='tmid', at=tmid)
    auto number = [&](std::string word) -> std::optional<Real> {
        if (word.size() >= 2 && word.front() == '\'' && word.back() == '\'') {
            word = "{" + word.substr(1, word.size() - 2) + "}";
        }
        try {
            return util::read_parameter_value(word, [&](const std::string& expression) {
                return state.evaluator->evaluate(expression);
            });
        } catch (const std::exception&) {
            return std::nullopt;
        }
    };
    // A value that is an expression with measures of this analysis before this
    // one, top/sqrt(2): it is computed when they are known, and set then
    auto computed = [&](std::string word, std::function<void(MeasureConfig&, Real)> set) {
        if (word.size() >= 2 && ((word.front() == '\'' && word.back() == '\'') ||
                                 (word.front() == '{' && word.back() == '}'))) {
            word = word.substr(1, word.size() - 2);
        }
        bool names_measure = false;
        util::substitute_names(word, [&](const std::string& name) -> std::optional<std::string> {
            names_measure = names_measure || std::ranges::any_of(state.config->measures, [&](const auto& before) {
                return before.analysis_type == measure.analysis_type && util::equals_icase(before.name, name);
            });
            return std::nullopt;
        });
        if (names_measure) measure.computed.push_back({word, std::move(set)});
        return names_measure;
    };
    // The place where a <signal>=<value> is divided, behind the signal, or npos
    auto end_of_signal = [&](const std::string& word) {
        auto close = word.find(word.starts_with('@') ? "]=" : ")=");
        // An expression may hold these characters too: par('v(a)==1')=0.5
        while (close != std::string::npos && util::equals_icase(word.substr(0, 4), "par(") &&
               !util::par_expression(word.substr(0, close + 1))) {
            close = word.find(")=", close + 1);
        }
        return close == std::string::npos || !is_signal(word.substr(0, close + 1)) ? std::string::npos : close + 1;
    };
    // <key>=<value> at words[i], the key in upper case
    auto assignment = [&](std::size_t i) -> std::optional<std::pair<std::string, std::string>> {
        if (i >= words.size()) {
            return std::nullopt;
        }
        const auto eq = words[i].find('=');
        if (eq == std::string::npos || eq == 0 || eq + 1 >= words[i].size()) {
            return std::nullopt;
        }
        return std::pair<std::string, std::string>{util::to_upper_copy(words[i].substr(0, eq)),
                                                   words[i].substr(eq + 1)};
    };
    // RISE, FALL or CROSS = <n> or LAST
    auto edge = [&](const std::string& key, const std::string& value, MeasureEdge& kind,
                    int& occurrence) {
        if (key != "RISE" && key != "FALL" && key != "CROSS") {
            return false;
        }
        if (util::to_upper_copy(value) == "LAST") {
            occurrence = MeasureConfig::kLastOccurrence;
        } else {
            const auto n = number(value);
            if (!n || *n < 1.0 || *n != std::floor(*n)) {
                return false;
            }
            occurrence = static_cast<int>(*n);
        }
        kind = key == "RISE"   ? MeasureEdge::RISE
               : key == "FALL" ? MeasureEdge::FALL
                               : MeasureEdge::CROSS;
        return true;
    };

    const std::string kind = words.empty() ? "" : util::to_upper_copy(words[0]);
    std::size_t i = 1;

    // TRIG or TARG from words[i] on: AT=<t>, or a signal with VAL, TD and an
    // edge; VAL may stand behind the signal, v(a)=0.5, as LTspice has it
    auto trig_or_targ = [&](std::string& signal, Real MeasureConfig::* level, MeasureEdge& edge_kind,
                            int& occurrence, std::optional<Real>& td, std::optional<Real>& at) {
        Real& value = measure.*level;
        const auto set_level = [level](MeasureConfig& config, Real given) { config.*level = given; };
        bool has_value = false;
        const auto end = i < words.size() ? end_of_signal(words[i]) : std::string::npos;
        if (end != std::string::npos) {
            const std::string given = words[i].substr(end + 1);
            const auto n = number(given);
            if (!n && !computed(given, set_level)) return false;
            signal = words[i++].substr(0, end);
            value = n.value_or(0.0);
            has_value = true;
        } else if (i < words.size() && is_signal(words[i])) {
            signal = words[i++];
        }
        for (; i < words.size(); ++i) {
            const auto a = assignment(i);
            if (!a) {
                break;  // the next keyword
            }
            const auto n = number(a->second);
            if (a->first == "AT" && n && signal.empty()) {
                at = *n;
            } else if (a->first == "VAL" && n && !signal.empty()) {
                value = *n;
                has_value = true;
            } else if (a->first == "VAL" && !signal.empty() && computed(a->second, set_level)) {
                has_value = true;
            } else if (a->first == "TD" && n) {
                td = *n;
            } else if (!edge(a->first, a->second, edge_kind, occurrence)) {
                return false;
            }
        }
        return at.has_value() || has_value;
    };
    // <signal>=<value> or <signal>=<signal> at words[i], then edges, TD,
    // FROM and TO to the end. par('...') and par({...}) are waveform
    // expressions; a bare signal on the right is read as a single signal.
    auto when = [&]() {
        if (i >= words.size()) {
            return false;
        }
        const auto end = end_of_signal(words[i]);
        if (end == std::string::npos) {
            return false;
        }
        const std::string right = words[i].substr(end + 1);
        measure.when_signal = words[i].substr(0, end);
        // One pair of parentheses that closes at the end, as v(a) or v(a,b)
        const bool right_is_one_signal =
            is_signal(right) && (right.starts_with('@') || (std::count(right.begin(), right.end(), '(') == 1 &&
                                                            right.find(')') == right.size() - 1));
        // A value first: what evaluates is a value, also a call that has
        // the form of a signal, as if(...) or a .FUNC named vlim(...) in AC
        if (const auto value = number(right)) {
            measure.when_value = *value;
        } else if (right_is_one_signal) {
            // The two signals cross where their difference crosses 0
            measure.when_against = right;
            measure.when_value = 0.0;
        } else if (const auto expression = util::par_expression(right)) {
            measure.expression = *expression;
        } else if (!computed(right, [](MeasureConfig& config, Real given) { config.when_value = given; })) {
            return false;
        }
        for (++i; i < words.size(); ++i) {
            const auto a = assignment(i);
            if (!a) {
                return false;
            }
            const auto n = number(a->second);
            if (a->first == "TD" && n) {
                measure.when_td = *n;
            } else if (a->first == "FROM" && n) {
                measure.from = *n;
            } else if (a->first == "TO" && n) {
                measure.to = *n;
            } else if (!edge(a->first, a->second, measure.when_edge, measure.when_occurrence)) {
                return false;
            }
        }
        return true;
    };

    bool read = false;
    if (kind.rfind("PARAM=", 0) == 0) {
        // PARAM=<expression>, in quotes, in braces or bare: the rest of the line
        std::string expression = packed.substr(packed.find('=') + 1);
        util::trim_inplace(expression);
        if (expression.size() >= 2 && ((expression.front() == '\'' && expression.back() == '\'') ||
                                       (expression.front() == '{' && expression.back() == '}'))) {
            expression = expression.substr(1, expression.size() - 2);
        }
        measure.type = MeasureType::PARAM;
        measure.expression = expression;
        read = !expression.empty();
    } else if (kind == "TRIG") {
        measure.type = MeasureType::TRIG_TARG;
        read = trig_or_targ(measure.trig_signal, &MeasureConfig::trig_value, measure.trig_edge,
                            measure.trig_occurrence, measure.trig_td, measure.trig_at) &&
               i < words.size() && util::to_upper_copy(words[i]) == "TARG";
        if (read) {
            ++i;
            read = trig_or_targ(measure.targ_signal, &MeasureConfig::targ_value, measure.targ_edge,
                                measure.targ_occurrence, measure.targ_td, measure.targ_at) &&
                   i == words.size();
        }
    } else if (kind == "WHEN") {
        measure.type = MeasureType::WHEN;
        read = when();
        measure.signal = measure.when_signal;
    } else if (kind == "FIND" && i < words.size() && is_signal(words[i])) {
        measure.type = MeasureType::FIND;
        measure.signal = words[i++];
        const auto a = assignment(i);
        if (a && a->first == "AT" && i + 1 == words.size()) {
            const auto n = number(a->second);
            measure.at = n.value_or(0.0);
            read = n || computed(a->second, [](MeasureConfig& config, Real given) { config.at = given; });
        } else if (i < words.size() && util::to_upper_copy(words[i]) == "WHEN") {
            ++i;
            read = when();
        }
    } else {
        static const std::map<std::string, MeasureType> kOverARange = {
            {"MAX", MeasureType::MAX},       {"MIN", MeasureType::MIN},
            {"MAX_AT", MeasureType::MAX_AT}, {"MIN_AT", MeasureType::MIN_AT},
            {"PP", MeasureType::PP},         {"AVG", MeasureType::AVG},
            {"RMS", MeasureType::RMS},       {"INTEG", MeasureType::INTEG},
            {"INTEGRAL", MeasureType::INTEG}};
        const auto found = kOverARange.find(kind);
        if (found != kOverARange.end() && i < words.size() && is_signal(words[i])) {
            measure.type = found->second;
            measure.signal = words[i++];
            read = true;
            for (; i < words.size() && read; ++i) {
                const auto a = assignment(i);
                const auto n = a ? number(a->second) : std::nullopt;
                if (a && a->first == "FROM" && n) {
                    measure.from = *n;
                } else if (a && a->first == "TO" && n) {
                    measure.to = *n;
                } else {
                    read = false;
                }
            }
        }
    }
    if (!read) {
        not_read("this form of .MEASURE is not read");
        return;
    }
    state.config->measures.push_back(measure);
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
        if (temp_kelvin < 0.0) {
            throw ParseError(fmt::format("Invalid .TEMP: temperature {}°C is below absolute zero", temp_celsius),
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
    auto count = [&](const std::string& text, const char* what) {
        std::uint32_t value = 0;
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
        if (error != std::errc{} || end != text.data() + text.size()) {
            throw ParseError(fmt::format("Invalid .MC {} '{}': not an integer from 0 to {}", what, text,
                                         std::numeric_limits<std::uint32_t>::max()),
                             state.line_number);
        }
        return value;
    };
    auto& config = state.config->monte_carlo;
    config.num_runs = count(tokens[1], "number of runs");
    if (config.num_runs == 0) {
        throw ParseError("Invalid .MC number of runs 0: at least one is needed", state.line_number);
    }
    config.analyses.clear();
    for (std::size_t i = 2; i < tokens.size(); ++i) {
        const auto word = util::to_upper_copy(tokens[i]);
        if (word.starts_with("SEED=")) {
            config.seed = count(word.substr(5), "seed");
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

// MAX or MIN of .WCASE and .OPTIMIZE, in either case: whether it is MAX
static bool parse_maximize(const std::string& word, std::string_view directive, std::string_view expected,
                           const ParseState& state) {
    if (util::equals_icase(word, "MAX") || util::equals_icase(word, "MAXIMIZE")) return true;
    if (util::equals_icase(word, "MIN") || util::equals_icase(word, "MINIMIZE")) return false;
    throw ParseError(fmt::format("Invalid {} objective: {} (expected {})", directive, word, expected),
                     state.line_number);
}

// The text after `key` (as "VAR=") at the start of a word, in either case
static std::optional<std::string> value_after(const std::string& word, std::string_view key) {
    if (word.size() < key.size() || !util::equals_icase(word.substr(0, key.size()), key)) return std::nullopt;
    return word.substr(key.size());
}

static std::vector<std::string> split_at(const std::string& text, char separator) {
    std::vector<std::string> parts(1);
    for (const char c : text) {
        if (c == separator) {
            parts.emplace_back();
        } else {
            parts.back() += c;
        }
    }
    return parts;
}

void parse_wcase_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // Parse .WCASE directive (Worst-case analysis)
    // Syntax: .WCASE <DC|TRAN|AC> <output> <MAX|MIN> [VAR=<parameter>:<deviation>%[,...]] ...
    // Example: .WCASE DC v(out) MAX
    // Example: .WCASE AC bandwidth MIN VAR=r1:10%,X1.C1.capacitance:20%
    if (tokens.size() < 4) {
        throw ParseError("Invalid .WCASE syntax: .WCASE <DC|TRAN|AC> <output> <MAX|MIN> [VAR=<parameter>:<deviation>%,...]",
                         state.line_number);
    }

    WorstCaseConfig wcase;
    wcase.enabled = true;
    if (util::equals_icase(tokens[1], "DC")) {
        wcase.analysis_type = WorstCaseConfig::AnalysisType::DC;
    } else if (util::equals_icase(tokens[1], "TRAN") || util::equals_icase(tokens[1], "TRANSIENT")) {
        wcase.analysis_type = WorstCaseConfig::AnalysisType::TRAN;
    } else if (util::equals_icase(tokens[1], "AC")) {
        wcase.analysis_type = WorstCaseConfig::AnalysisType::AC;
    } else {
        throw ParseError(fmt::format("Invalid .WCASE analysis type: {} (expected DC, TRAN, or AC)", tokens[1]),
                         state.line_number);
    }
    wcase.output_variable = tokens[2];
    wcase.objective = parse_maximize(tokens[3], ".WCASE", "MAX or MIN", state) ? WorstCaseConfig::Objective::MAXIMIZE
                                                                              : WorstCaseConfig::Objective::MINIMIZE;

    for (std::size_t i = 4; i < tokens.size(); ++i) {
        const auto list = value_after(tokens[i], "VAR=");
        if (!list) {
            throw ParseError(fmt::format("Invalid .WCASE word: {} (expected VAR=<parameter>:<deviation>%)", tokens[i]),
                             state.line_number);
        }
        for (const auto& entry : split_at(*list, ',')) {
            const auto parts = split_at(entry, ':');
            if (parts.size() != 2 || parts[0].empty() || parts[1].size() < 2 || !parts[1].ends_with('%')) {
                throw ParseError(fmt::format("Invalid .WCASE VAR format: {} (expected <parameter>:<deviation>%)", entry),
                                 state.line_number);
            }
            WorstCaseConfig::ParameterVariation variation;
            variation.parameter_name = parts[0];
            variation.deviation_percent = parse_value_with_unit(parts[1].substr(0, parts[1].size() - 1));
            if (!(variation.deviation_percent >= 0.0 && variation.deviation_percent <= 100.0)) {
                throw ParseError(fmt::format("Invalid .WCASE deviation: {}% (must be 0-100%)",
                                             variation.deviation_percent), state.line_number);
            }
            wcase.variations.push_back(std::move(variation));
        }
    }
    if (state.config->wcase.enabled) state.config->earlier_wcase.push_back(std::move(state.config->wcase));
    state.config->wcase = std::move(wcase);
}

void parse_optimize_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // Parse .OPTIMIZE directive (Circuit optimization)
    // Syntax: .OPTIMIZE <algorithm> OBJECTIVE=<output> <MIN|MAX|TARGET=<value>> PARAM=<name>:<init>:<lb>:<ub> ...
    //         [CONSTRAINT=<output>:<lb>:<ub>] ... [TOL=<relative tolerance>]
    // Example: .OPTIMIZE COBYLA OBJECTIVE=v(out) MAX PARAM=R1.resistance:1k:100:10k
    if (tokens.size() < 4) {
        throw ParseError("Invalid .OPTIMIZE syntax: .OPTIMIZE <algorithm> OBJECTIVE=<output> <MIN|MAX|TARGET=<value>> "
                         "PARAM=<name>:<init>:<lb>:<ub> ...", state.line_number);
    }

    OptimizerConfig optimizer;
    optimizer.enabled = true;
    if (util::equals_icase(tokens[1], "COBYLA")) {
        optimizer.algorithm = OptimizerConfig::Algorithm::COBYLA;
    } else if (util::equals_icase(tokens[1], "BOBYQA")) {
        optimizer.algorithm = OptimizerConfig::Algorithm::BOBYQA;
    } else if (util::equals_icase(tokens[1], "SLSQP")) {
        optimizer.algorithm = OptimizerConfig::Algorithm::SLSQP;
    } else if (util::equals_icase(tokens[1], "NELDERMEAD") || util::equals_icase(tokens[1], "NELDER-MEAD")) {
        optimizer.algorithm = OptimizerConfig::Algorithm::NELDERMEAD;
    } else {
        throw ParseError(fmt::format("Invalid .OPTIMIZE algorithm: {} (expected COBYLA, BOBYQA, SLSQP, or NELDERMEAD)",
                                     tokens[1]), state.line_number);
    }

    const auto objective = value_after(tokens[2], "OBJECTIVE=");
    if (!objective || objective->empty()) {
        throw ParseError("Invalid .OPTIMIZE syntax: missing OBJECTIVE=<output>", state.line_number);
    }
    optimizer.objective_measure = *objective;
    if (const auto target = value_after(tokens[3], "TARGET=")) {
        optimizer.objective = OptimizerConfig::Objective::TARGET;
        optimizer.target = parse_value_with_unit(*target);
    } else {
        const bool maximize = parse_maximize(tokens[3], ".OPTIMIZE", "MAX, MIN or TARGET=<value>", state);
        optimizer.objective = maximize ? OptimizerConfig::Objective::MAXIMIZE : OptimizerConfig::Objective::MINIMIZE;
    }

    for (std::size_t i = 4; i < tokens.size(); ++i) {
        if (const auto definition = value_after(tokens[i], "PARAM=")) {
            // "R1.resistance:1k:100:10k"
            const auto parts = split_at(*definition, ':');
            if (parts.size() != 4 || parts[0].empty()) {
                throw ParseError(fmt::format("Invalid .OPTIMIZE PARAM format: {} (expected name:init:lb:ub)", *definition),
                                 state.line_number);
            }
            OptimizerConfig::OptimizationParameter parameter;
            parameter.parameter_name = parts[0];
            parameter.initial_value = parse_value_with_unit(parts[1]);
            parameter.lower_bound = parse_value_with_unit(parts[2]);
            parameter.upper_bound = parse_value_with_unit(parts[3]);
            if (parameter.lower_bound >= parameter.upper_bound) {
                throw ParseError(fmt::format("Invalid .OPTIMIZE PARAM bounds: lb={} >= ub={}",
                                             parameter.lower_bound, parameter.upper_bound), state.line_number);
            }
            optimizer.parameters.push_back(std::move(parameter));
        } else if (const auto limits = value_after(tokens[i], "CONSTRAINT=")) {
            // "power:0:1"; an empty bound is none, "gain:10:"
            const auto parts = split_at(*limits, ':');
            if (parts.size() != 3 || parts[0].empty() || (parts[1].empty() && parts[2].empty())) {
                throw ParseError(fmt::format("Invalid .OPTIMIZE CONSTRAINT format: {} (expected name:lb:ub)", *limits),
                                 state.line_number);
            }
            OptimizerConfig::Constraint constraint;
            constraint.measure_name = parts[0];
            if (!parts[1].empty()) constraint.lower_bound = parse_value_with_unit(parts[1]);
            if (!parts[2].empty()) constraint.upper_bound = parse_value_with_unit(parts[2]);
            if (constraint.lower_bound > constraint.upper_bound) {
                throw ParseError(fmt::format("Invalid .OPTIMIZE CONSTRAINT bounds: lb={} > ub={}",
                                             constraint.lower_bound, constraint.upper_bound), state.line_number);
            }
            optimizer.constraints.push_back(std::move(constraint));
        } else if (const auto tolerance = value_after(tokens[i], "TOL=")) {
            const Real value = parse_value_with_unit(*tolerance);
            if (!(value > 0.0 && value < 1.0)) {
                throw ParseError(fmt::format("Invalid .OPTIMIZE TOL: {} (expected between 0 and 1)", *tolerance),
                                 state.line_number);
            }
            optimizer.tolerances.xtol_rel = optimizer.tolerances.ftol_rel = value;
        } else {
            throw ParseError(fmt::format("Invalid .OPTIMIZE word: {} (expected PARAM=, CONSTRAINT= or TOL=)", tokens[i]),
                             state.line_number);
        }
    }
    if (optimizer.parameters.empty()) {
        throw ParseError(".OPTIMIZE requires at least one PARAM=...", state.line_number);
    }
    if (state.config->optimizer.enabled) state.config->earlier_optimizer.push_back(std::move(state.config->optimizer));
    state.config->optimizer = std::move(optimizer);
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

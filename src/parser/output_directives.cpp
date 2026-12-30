// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Signal selection and measurements for the requested analyses.
#include "directives.hpp"
#include "control_commands.hpp"
#include "kirimaspice/measure/analysis_measures.hpp"
#include "kirimaspice/util/expression_names.hpp"
#include "kirimaspice/util/string_utils.hpp"
#include "kirimaspice/util/units.hpp"

#include <fmt/ranges.h>
#include <spdlog/spdlog.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <utility>

namespace kirimaspice::parser {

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
    // Parse .SAVE directive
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
// into the circuit and written each as i(<label>), and has noted its operating
// values @<element>[<value>]
void parse_probe_directive(const std::vector<std::string>& tokens, ParseState& state) {
    for (const auto& signal : waveform_arguments(tokens, 1)) {
        const std::string kind = util::to_upper_copy(signal.substr(0, signal.find('(')));
        if (kind == "V" || kind == "I" || signal[0] == '@') {
            state.config->output.probe_signals.push_back(signal);
        } else {
            spdlog::warn("Line {}: .PROBE {}: only v(), i() and @<element>[<value>] are probed; left out", state.line_number, signal);
        }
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

} // namespace kirimaspice::parser

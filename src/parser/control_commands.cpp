// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/control_commands.cpp
#include "control_commands.hpp"

#include "control_functions.hpp"
#include "control_results.hpp"
#include "control_words.hpp"
#include "current_probes.hpp"
#include "directives.hpp"
#include "parse_state.hpp"

#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/voltage_source.hpp"
#include "kirimaspice/output/raw_plot_reader.hpp"
#include "kirimaspice/solvers/fourier_analyzer.hpp"
#include "kirimaspice/solvers/output_signal.hpp"
#include "kirimaspice/solvers/spectrum.hpp"
#include "kirimaspice/util/expression_constants.hpp"
#include "kirimaspice/util/expression_functions.hpp"
#include "kirimaspice/util/expression_names.hpp"
#include "kirimaspice/util/expression_operators.hpp"
#include "kirimaspice/util/quiet_log.hpp"
#include "kirimaspice/util/source_syntax.hpp"
#include "kirimaspice/util/string_utils.hpp"
#include "kirimaspice/util/units.hpp"

#include <fmt/ranges.h>  // fmt::join
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <ranges>
#include <regex>
#include <sstream>
#include <type_traits>

namespace kirimaspice::parser {

using util::parse_value_with_unit;

// Keep the two operands of a waveform probe together when the deck has
// blanks inside its parentheses, for example V(positive, negative).
std::vector<std::string> waveform_arguments(const std::vector<std::string>& tokens, std::size_t first) {
    std::vector<std::string> signals;
    for (std::size_t i = first; i < tokens.size(); ++i) {
        const auto& token = tokens[i];
        const auto open = [](const std::string& signal) {
            return std::ranges::count(signal, '(') > std::ranges::count(signal, ')');
        };
        const auto open_par = [](const std::string& signal) {
            return util::equals_icase(signal.substr(0, 4), "par(") && !util::par_expression(signal);
        };
        if (!signals.empty() && open_par(signals.back())) {
            // The blanks inside par('...') belong to it
            const bool brace = signals.back().back() == '(' || token == ")";
            signals.back() += (brace ? "" : " ") + token;
        } else if (!signals.empty() && open(signals.back()) && token.find('(') == std::string::npos) {
            signals.back() += " " + token;
        } else {
            signals.push_back(token);
        }
    }
    return signals;
}

// The expressions of print, wrdata and write. A word that begins with an operator or
// a bracket, or stands behind an operator, belongs to the expression before it,
// as in ngspice-47: v(b) - v(a) is one column.
static std::vector<std::string> expression_arguments(const std::vector<std::string>& tokens, std::size_t first) {
    constexpr std::string_view kOperators = "+-*/^<>=&|";
    std::vector<std::string> expressions;
    for (const auto& word : waveform_arguments(tokens, first)) {
        const bool joins = !expressions.empty() &&
            (kOperators.contains(word.front()) || word.front() == '[' || kOperators.contains(expressions.back().back()) ||
             std::ranges::count(expressions.back(), '[') > std::ranges::count(expressions.back(), ']'));
        if (joins) expressions.back() += word;
        else expressions.push_back(word);
    }
    return expressions;
}

// The arguments of wrdata and write: the name of the file, which is one word also with
// {$x} in it and may stand in quotes, and the signals
static std::vector<std::string> data_file_arguments(const std::string& line) {
    std::size_t begin = line.find_first_of(" \t");
    begin = begin == std::string::npos ? begin : line.find_first_not_of(" \t", begin);
    if (begin == std::string::npos) return {};
    std::size_t end = begin;
    std::vector<std::string> arguments;
    if (const char quote = line[begin]; quote == '"' || quote == '\'') {
        end = std::min(line.find(quote, begin + 1), line.size());
        arguments.push_back(line.substr(begin + 1, end - begin - 1));
        end = std::min(end + 1, line.size());
    } else {
        for (int depth = 0; end < line.size() && (depth > 0 || !std::isspace(static_cast<unsigned char>(line[end]))); ++end) {
            depth += line[end] == '{' ? 1 : line[end] == '}' ? -1 : 0;
        }
        arguments.push_back(line.substr(begin, end - begin));
    }
    std::ranges::move(expression_arguments(command_words(line.substr(end)), 0), std::back_inserter(arguments));
    return arguments;
}

/// Parse a single control command line
/// Recognizes command type and extracts arguments
// Takes > <file> or >> <file> out of the line of a print, echo or display, and gives the file
// and whether it was >>. As in ngspice-47 (run 2026-12-27) the words behind the file
// belong to the command, quotes keep a >, and >= is a comparison. Here brackets keep it too,
// print (v(b) > y), and so does a number behind it, also one with a scale factor and a unit,
// print v(b)>1 and print v(b)>500mV, for which ngspice writes files of these names, and the
// end of the line.
static std::optional<std::pair<std::string, bool>> take_output_file(std::string& line) {
    char quote = '\0';
    int depth = 0;
    for (std::size_t k = 0; k < line.size(); ++k) {
        const char c = line[k];
        if (quote || c == '"' || c == '\'') {
            quote = quote == c ? '\0' : quote ? quote : c;
            continue;
        }
        depth += (c == '(' || c == '[' || c == '{') - (c == ')' || c == ']' || c == '}');
        if (c != '>' || depth > 0) continue;
        if (line.substr(k + 1).starts_with('=')) {
            ++k;
            continue;
        }
        const bool append = line.substr(k + 1).starts_with('>');
        const auto name = line.find_first_not_of(" \t", k + (append ? 2 : 1));
        if (name == std::string::npos || line[name] == '>') return std::nullopt;
        auto words = data_file_arguments("file " + line.substr(name));
        if (util::is_number_with_unit(words.front())) continue;
        const auto length = words.front().size() + (line[name] == '"' || line[name] == '\'' ? 2 : 0);
        line = line.substr(0, k) + " " + line.substr(std::min(name + length, line.size()));
        return std::pair{words.front(), append};
    }
    return std::nullopt;
}

static ControlCommand parse_control_command(const std::string& line) {
    ControlCommand cmd;
    cmd.raw_command = line;
    cmd.type = ControlCommandType::UNKNOWN;

    // Tokenize the line
    std::vector<std::string> tokens = command_words(line);
    if (!tokens.empty() && (util::equals_icase(tokens[0], "print") || util::equals_icase(tokens[0], "echo") ||
                            util::equals_icase(tokens[0], "display"))) {
        std::string text = line;
        if (auto file = take_output_file(text)) {
            std::tie(cmd.output_file, cmd.append_output) = std::move(*file);
            tokens = command_words(text);
        }
    }
    if (tokens.empty()) {
        return cmd;
    }

    // Get command keyword (case-insensitive)
    std::string keyword = tokens[0];
    std::transform(keyword.begin(), keyword.end(), keyword.begin(), ::toupper);

    // Recognize command type
    if (keyword == "DC") {
        cmd.type = ControlCommandType::DC;
        // dc <source> <start> <stop> <step>
        cmd.args = std::vector<std::string>(tokens.begin() + 1, tokens.end());
    } else if (keyword == "AC") {
        cmd.type = ControlCommandType::AC;
        // ac <type> <npoints> <fstart> <fstop>
        cmd.args = std::vector<std::string>(tokens.begin() + 1, tokens.end());
    } else if (keyword == "OP") {
        cmd.type = ControlCommandType::OP;
    } else if (keyword == "TRAN") {
        cmd.type = ControlCommandType::TRAN;
        // tran <tstep> <tstop> [<tstart>] [<tmax>]
        cmd.args = std::vector<std::string>(tokens.begin() + 1, tokens.end());
    } else if (keyword == "PRINT") {
        cmd.type = ControlCommandType::PRINT;
        // print <signal> [<signal> ...]
        cmd.args = std::vector<std::string>(tokens.begin() + 1, tokens.end());
    } else if (keyword == "ECHO") {
        cmd.type = ControlCommandType::ECHO;
        // echo <message> - join remaining tokens as single message
        if (tokens.size() > 1) {
            std::string message = tokens[1];
            for (size_t i = 2; i < tokens.size(); ++i) {
                message += " " + tokens[i];
            }
            cmd.args.push_back(message);
        }
    } else if (keyword == "LET") {
        cmd.type = ControlCommandType::LET;
        // The assignment delimiter may touch either operand. Split once so
        // comparison operators on the right remain part of the expression.
        const auto equal = line.find('=');
        if (equal != std::string::npos) {
            auto left = command_words(line.substr(0, equal));
            // Blanks may stand in p[i + 1]
            if (left.size() > 2 && (left[1].contains('[') || left[2].starts_with('['))) {
                left = {left[0], fmt::format("{}", fmt::join(left.begin() + 1, left.end(), " "))};
            }
            if (left.size() == 2) {
                cmd.args = {left[1], "="};
                const auto expression = command_words(line.substr(equal + 1));
                cmd.args.insert(cmd.args.end(), expression.begin(), expression.end());
            }
        }
    } else if (keyword == "TF") {
        cmd.type = ControlCommandType::TF;
        cmd.args.assign(tokens.begin() + 1, tokens.end());
    } else if (keyword == "NOISE") {
        cmd.type = ControlCommandType::NOISE;
        cmd.args.assign(tokens.begin() + 1, tokens.end());
    } else if (keyword == "DISTO") {
        cmd.type = ControlCommandType::DISTO;
        cmd.args.assign(tokens.begin() + 1, tokens.end());
    } else if (keyword == "PZ") {
        cmd.type = ControlCommandType::PZ;
        cmd.args.assign(tokens.begin() + 1, tokens.end());
    } else if (keyword == "SP") {
        cmd.type = ControlCommandType::SP;
        cmd.args.assign(tokens.begin() + 1, tokens.end());
    } else if (keyword == "SENS") {
        cmd.type = ControlCommandType::SENS;
        cmd.args.assign(tokens.begin() + 1, tokens.end());
    } else if (keyword == "MEAS" || keyword == "MEASURE") {
        cmd.type = ControlCommandType::MEAS;
        // meas <analysis> <name> <type> <signal> ...
        cmd.args = std::vector<std::string>(tokens.begin() + 1, tokens.end());
    } else if (keyword == "ALTER") {
        cmd.type = ControlCommandType::ALTER;
        // alter <device> <param>=<value>
        cmd.args = std::vector<std::string>(tokens.begin() + 1, tokens.end());
    } else if (keyword == "ALTERMOD") {
        cmd.type = ControlCommandType::ALTERMOD;
        cmd.args.assign(tokens.begin() + 1, tokens.end());
    } else if (keyword == "ALTERPARAM") {
        cmd.type = ControlCommandType::ALTERPARAM;
        const auto text = line.find_first_of(" \t");
        if (text != std::string::npos) cmd.args = {util::trim_copy(line.substr(text))};
    } else if (keyword == "RESET") {
        cmd.type = ControlCommandType::RESET;
    } else if (keyword == "RUN") {
        cmd.type = ControlCommandType::RUN;
        cmd.args = std::vector<std::string>(tokens.begin() + 1, tokens.end());
    } else if (keyword == "PLOT") {
        cmd.type = ControlCommandType::PLOT;
        cmd.args = std::vector<std::string>(tokens.begin() + 1, tokens.end());
    } else if (keyword == "SET") {
        cmd.type = ControlCommandType::SET;
        cmd.args = std::vector<std::string>(tokens.begin() + 1, tokens.end());
    } else if (keyword == "OPTION" || keyword == "OPTIONS") {
        cmd.type = ControlCommandType::OPTION;
        cmd.args = std::vector<std::string>(tokens.begin() + 1, tokens.end());
    } else if (keyword == "LOAD" || keyword == "WRS2P") {
        cmd.type = keyword == "LOAD" ? ControlCommandType::LOAD : ControlCommandType::WRS2P;
        cmd.args.assign(tokens.begin() + 1, tokens.end());
    } else if (keyword == "PSD" || keyword == "SPEC" || keyword == "SETSCALE" || keyword == "SETTYPE") {
        cmd.type = keyword == "PSD" ? ControlCommandType::PSD : keyword == "SPEC" ? ControlCommandType::SPEC
                 : keyword == "SETSCALE" ? ControlCommandType::SETSCALE : ControlCommandType::SETTYPE;
        cmd.args.assign(tokens.begin() + 1, tokens.end());
    } else if (keyword == "SAVE" || keyword == "LINEARIZE" || keyword == "FFT" || keyword == "FOURIER") {
        cmd.type = keyword == "SAVE" ? ControlCommandType::SAVE : keyword == "LINEARIZE" ? ControlCommandType::LINEARIZE
                 : keyword == "FFT" ? ControlCommandType::FFT : ControlCommandType::FOURIER;
        cmd.args = std::vector<std::string>(tokens.begin() + 1, tokens.end());
    } else if (keyword == "DEFINE" || keyword == "UNDEFINE" || keyword == "SETSEED") {
        cmd.type = keyword == "DEFINE" ? ControlCommandType::DEFINE : keyword == "UNDEFINE" ? ControlCommandType::UNDEFINE
                 : ControlCommandType::SETSEED;
        cmd.args.assign(tokens.begin() + 1, tokens.end());
    } else if (keyword == "COMPOSE" || keyword == "STRCMP" || keyword == "DISPLAY") {
        cmd.type = keyword == "COMPOSE" ? ControlCommandType::COMPOSE : keyword == "STRCMP" ? ControlCommandType::STRCMP
                 : ControlCommandType::DISPLAY;
        cmd.args.assign(tokens.begin() + 1, tokens.end());
    } else if (keyword == "DESTROY" || keyword == "UNLET") {
        cmd.type = keyword == "DESTROY" ? ControlCommandType::DESTROY : ControlCommandType::UNLET;
        cmd.args.assign(tokens.begin() + 1, tokens.end());
    } else if (keyword == "UNSET") {
        cmd.type = ControlCommandType::UNSET;
        cmd.args = std::vector<std::string>(tokens.begin() + 1, tokens.end());
    } else if (keyword == "WRDATA") {
        cmd.type = ControlCommandType::WRDATA;
        cmd.args = data_file_arguments(line);
    } else if (keyword == "WRITE") {
        cmd.type = ControlCommandType::WRITE;
        cmd.args = data_file_arguments(line);
    } else if (keyword == "SETPLOT") {
        cmd.type = ControlCommandType::SETPLOT;
        cmd.args = std::vector<std::string>(tokens.begin() + 1, tokens.end());
    } else if (keyword == "IF") {
        cmd.type = ControlCommandType::IF;
        // if <condition>
        cmd.args = std::vector<std::string>(tokens.begin() + 1, tokens.end());
    } else if (keyword == "ELSE") {
        cmd.type = ControlCommandType::ELSE;
        // else (no arguments)
    } else if (keyword == "END") {
        cmd.type = ControlCommandType::END;
        // end (no arguments)
    } else if (keyword == "FOREACH") {
        cmd.type = ControlCommandType::FOREACH;
        // foreach <var> <list...>
        cmd.args = std::vector<std::string>(tokens.begin() + 1, tokens.end());
    } else if (keyword == "WHILE" || keyword == "DOWHILE") {
        cmd.type = keyword == "WHILE" ? ControlCommandType::WHILE : ControlCommandType::DOWHILE;
        cmd.args = std::vector<std::string>(tokens.begin() + 1, tokens.end());
    } else if (keyword == "REPEAT") {
        cmd.type = ControlCommandType::REPEAT;
        // repeat <count>
        cmd.args = std::vector<std::string>(tokens.begin() + 1, tokens.end());
    } else if (keyword == "BREAK" || keyword == "CONTINUE" || keyword == "GOTO" || keyword == "LABEL") {
        cmd.type = keyword == "BREAK" ? ControlCommandType::BREAK : keyword == "CONTINUE" ? ControlCommandType::CONTINUE
                 : keyword == "GOTO" ? ControlCommandType::GOTO : ControlCommandType::LABEL;
        cmd.args.assign(tokens.begin() + 1, tokens.end());
    } else if (keyword == "QUIT" || keyword == "EXIT") {
        cmd.type = ControlCommandType::QUIT;
    } else {
        // Unknown command - keep as UNKNOWN
        cmd.args = std::vector<std::string>(tokens.begin() + 1, tokens.end());
        spdlog::warn("Unknown .CONTROL command: {}", keyword);
    }

    spdlog::debug("Parsed control command: type={}, args={}",
                  static_cast<int>(cmd.type), cmd.args.size());
    return cmd;
}

/// Preprocess .CONTROL/.ENDC blocks
/// Extracts control block commands and returns netlist with blocks removed
/// @param content: netlist content (may contain .CONTROL/.ENDC blocks)
/// @param control_block: output ControlBlock structure (will be populated if block found)
/// @return: preprocessed netlist with the lines of control blocks left empty,
///          so that every line keeps its number
std::string preprocess_control_blocks(
    const std::string& content,
    ControlBlock& control_block)
{
    std::istringstream input(content);
    std::ostringstream output;
    std::string line;
    std::size_t line_number = 0;
    bool inside_control = false;
    bool found_control = false;

    while (std::getline(input, line)) {
        ++line_number;

        std::string trimmed = line;
        trimmed.erase(0, trimmed.find_first_not_of(" \t"));
        trimmed.erase(trimmed.find_last_not_of(" \t") + 1);

        // A comment outside the block goes on with the netlist
        if (trimmed.empty() || (inside_control && trimmed.front() == '*')) {
            output << '\n';
            continue;
        }

        // Check for .CONTROL/.ENDC directives
        std::string directive_upper = trimmed;
        std::transform(directive_upper.begin(), directive_upper.end(), directive_upper.begin(), ::toupper);

        if (directive_upper == ".CONTROL") {
            // .CONTROL directive
            if (inside_control) {
                throw ParseError("Nested .CONTROL blocks are not allowed", line_number);
            }
            if (found_control) {
                throw ParseError("Multiple .CONTROL blocks are not supported", line_number);
            }
            inside_control = true;
            found_control = true;
            control_block.enabled = true;
            output << '\n';  // in its place, as for each line of the block
            continue;

        } else if (directive_upper == ".ENDC") {
            // .ENDC directive
            if (!inside_control) {
                throw ParseError(".ENDC without matching .CONTROL", line_number);
            }
            inside_control = false;
            output << '\n';
            continue;

        } else if (inside_control) {
            // Command line inside control block - parse it
            ControlCommand cmd = parse_control_command(trimmed);
            cmd.line_number = line_number;
            control_block.commands.push_back(cmd);
            output << '\n';

        } else {
            // Regular line - output if not in control block
            output << line << '\n';
        }
    }

    // Check for unclosed control block
    if (inside_control) {
        throw ParseError("Unclosed .CONTROL directive", line_number);
    }

    return output.str();
}

static bool opens_control_block(ControlCommandType type) {
    return type == ControlCommandType::IF || type == ControlCommandType::FOREACH ||
           type == ControlCommandType::WHILE || type == ControlCommandType::DOWHILE ||
           type == ControlCommandType::REPEAT;
}

// Stop at the end of the current loop body when looking for a matching terminator.
static int find_matching_block_end(
    const std::vector<ControlCommand>& commands,
    size_t opener,
    size_t limit,
    bool find_else)
{
    int nesting_level = 0;
    for (size_t i = opener + 1; i < limit; ++i) {
        const auto& cmd = commands[i];

        if (opens_control_block(cmd.type)) {
            nesting_level++;
        } else if (cmd.type == ControlCommandType::END) {
            if (nesting_level == 0) {
                return static_cast<int>(i);
            }
            nesting_level--;
        } else if (cmd.type == ControlCommandType::ELSE && find_else) {
            if (nesting_level == 0) {
                return static_cast<int>(i);
            }
        }
    }
    return -1;  // Not found
}

// Preserve the first spelling in the public variable map. ExprTk and
// the control language treat different cases as the same numeric name.
static auto find_control_name(auto& values, const std::string& name) {
    const auto exact = values.find(name);
    if (exact != values.end()) return exact;
    return std::find_if(values.begin(), values.end(), [&](const auto& entry) {
        return util::equals_icase(entry.first, name);
    });
}

static void assign_control_value(std::map<std::string, Real>& variables,
                                 parser::ExpressionEvaluator& evaluator,
                                 const std::string& name, Real value) {
    const auto prior = find_control_name(variables, name);
    if (prior == variables.end()) variables.emplace(name, value);
    else prior->second = value;
    evaluator.set_variable(name, value);
}

// A number as print and echo write it, by the format of one: 0.5 or 0.5,-0.2
static std::string printed(const CommandValue& number, fmt::string_view format) {
    const auto one = [&](Real value) { return fmt::vformat(format, fmt::make_format_args(value)); };
    return number.complex ? one(number.value.real()) + "," + one(number.value.imag()) : one(number.value.real());
}

// ngspice-47 keeps the words of set and foreach ($name) separate from let scalars ($&name).
// Scalars first assigned before an analysis belong to the constant plot. A
// scalar first assigned on an analysis plot lasts until the next analysis.
// All of them, the set variables and the plots outlast a reset (run 2026-12-26).
// A measure of an analysis is a scalar of its plot.
struct ControlBindings {
    // The netlist as read at first and by each reset and option: the commands work on the last
    std::vector<std::unique_ptr<ControlledNetlist>>& readings;
    const NetlistReader& read;
    std::vector<AlteredParameter> altered;  // for the next reset
    ReadingChanges changes;                 // of the last reading
    ControlledNetlist& now() const { return *readings.back(); }
    ExpressionEvaluator& evaluator() const { return now().evaluator; }

    // The reading with the results that print and meas take: that of the last analysis
    std::size_t measured = 0;
    bool on_analysis_plot = false;
    ControlledNetlist& with_results() const { return on_analysis_plot ? *readings[measured] : now(); }

    std::map<std::string, Real>& variables;  // of let and foreach, as they are written: the real ones
    std::map<std::string, ControlWords> words;  // of set and foreach, by their names in upper case
    std::map<std::string, CommandValue> constants;  // from before the first analysis: they outlast every one
    std::map<std::string, std::shared_ptr<const ComputedWaveform>> constant_waveforms;  // a name is in one of the two
    // The last complex numbers of let, by their names in upper case: a name is
    // in here or in `variables`
    std::map<std::string, Complex> complex_numbers;
    // What let has assigned on each plot, by its name and theirs in upper case
    struct PlotVariables {
        std::map<std::string, CommandValue> scalars;
        std::map<std::string, std::shared_ptr<const ComputedWaveform>> waveforms;
        std::set<std::string> measured_constants;  // measures whose values `constants` holds
    };
    std::map<std::string, PlotVariables> plot_variables;
    std::map<size_t, int> repeat_counts;
    std::string last_analysis;  // Target of an unqualified print command

    // The results of the analyses so far under the names that ngspice-47 gives
    // its plots: one number for all kinds, which goes on when a name is taken
    // (run 2026-12-25: tran1, then op, ac, noise twice: op1, ac1, noise1, noise2)
    struct Plot {
        std::string name;
        std::optional<AnalysisRequest::Kind> kind;  // none: that of setplot new, which has variables only
        std::size_t nth;      // among the requests of its kind
        std::size_t reading;  // in this one of the readings
        std::vector<std::string> signals = {};  // its `all`, when that is not every signal of the circuit
        std::optional<std::string> type = {}, title = {};  // of set curplotname= and curplottitle=
        std::size_t part = 0;  // of an analysis with several: 0 the densities of a noise and 1 its totals
    };
    static constexpr const char* kConstants = "const";  // the plot before the first analysis
    std::vector<Plot> plots;
    std::map<AnalysisRequest::Kind, std::size_t> named;  // the requests of the last reading that have a name
    int plot_number = 1;
    std::optional<Plot> current;  // that wrdata and write write from: the last, or that of setplot
    // By the set commands so far
    DataFileRequest file_format;
    solvers::SpectrumWindow window;
    mutable CommandFunctions functions;  // of define, and of the random numbers, which each call draws
    static constexpr std::string_view kGridVariables[] = {"LIN-TSTART", "LIN-TSTOP", "LIN-TSTEP"};
    static constexpr int kFourierLines = 10;
    int fourier_lines = kFourierLines;  // of a table of fourier, with the mean: 9 harmonics
    std::map<std::filesystem::path, std::size_t> files;  // DataFileRequest::file by the names of the files
    std::size_t files_begun = 0;
    std::map<std::filesystem::path, std::vector<std::string>> plots_of_files;  // which wrdata and write write to them

    bool lines_with_phase = has_lines_with_phase(now().config);  // vp(b) in .PRINT or .MEASURE, without a message so far
    static bool has_lines_with_phase(const SimulationConfig& config) {
        return std::ranges::any_of(config.output.print_ac_signals, names_phase) || std::ranges::any_of(config.measures, [](const auto& m) {
            return m.analysis_type == SimMode::AC && (names_phase(m.signal) || names_phase(m.trig_signal) || names_phase(m.targ_signal) ||
                                                      names_phase(m.when_signal) || names_phase(m.when_against));
        });
    }

    // Gives the commands their current plot again, after one that has taken others
    struct CurrentPlot {
        std::optional<Plot>& current;
        std::optional<Plot> before = current;
        ~CurrentPlot() { current = std::move(before); }
    };

    // let tran1.p=... and unlet tran1.p: the plot of the name is the current one meanwhile, and
    // const for const.p. The name loses the plot.
    struct PlotOfName {
        ControlBindings& bindings;
        CurrentPlot restore{bindings.current};
        PlotOfName(ControlBindings& all, std::string& name) : bindings(all) {
            const auto dot = std::string_view(name).substr(0, name.find('[')).find('.');
            if (dot == std::string::npos) return;
            const auto plot = name.substr(0, dot);
            const auto* named = bindings.plot_named(plot);
            if (!named && !util::equals_icase(plot, kConstants)) throw std::runtime_error(bindings.no_plot(plot));
            bindings.elsewhere = named && !(bindings.current && bindings.current->name == named->name);
            bindings.current = named ? std::optional(*named) : std::nullopt;
            name.erase(0, dot + 1);
        }
        ~PlotOfName() { bindings.elsewhere = false; }
    };
    bool elsewhere = false;  // the variable is for another plot: its bare name keeps what it means here

    std::vector<std::string> saved;          // by the command save since the last reset
    mutable std::set<std::string> ambiguous;  // names of a parameter and of a node, with a warning

    // By the names of their plots, those that the commands since the last analysis have read
    mutable std::map<std::string, PlotResult> results;
    std::string first_text;  // of print and echo before the first analysis
    std::vector<DataFileRequest> first_files;

    void assign_scalar(const std::string& name, const CommandValue& value) {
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

    // Whether let assigns the name in the constant plot: before the first analysis, and one from there
    bool is_for_constants(const std::string& key) const { return !current || (!elsewhere && is_constant(key)); }

    bool is_constant(const std::string& key) const { return constants.contains(key) || constant_waveforms.contains(key); }

    bool is_measured_constant(const Plot& plot, const std::string& key) const {
        const auto known = plot_variables.find(plot.name);
        return known != plot_variables.end() && known->second.measured_constants.contains(key);
    }

    // The new measure of a plot takes the place of the variable with its name,
    // as in ngspice-47 (run 2026-12-26). One from before the first analysis gets
    // the value and keeps it behind the next analysis; any other ends with the
    // plot. After a measure that fails, the variable has its old value again
    // behind the next analysis.
    void take_name_of_variable(const Plot& plot, const std::string& name) {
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

    // let p=v(a)*i(V1), let w=v(b)[2,4], let r=vector(5). A number of that name
    // from before ends. As in ngspice-47 (run 2026-12-26), a name from before the
    // first analysis outlasts every one, whatever it gets: let p=0, then let p=v(a).
    // Its waveform keeps the scale of its plot.
    void assign_waveform(const std::string& name, const CommandResult& value) {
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

    // A waveform with the points of its plot as its own, for a plot that has none
    ComputedWaveform with_scale(const CommandResult& value, const std::string& plot) const {
        auto waveform = *value.waveform;
        if (waveform.scale && waveform.scale->plot.empty()) return waveform;  // numbers
        auto scale = waveform.scale ? *waveform.scale : result_named(value.plot).scale();
        scale.plot = plot;
        scale.whole = false;
        waveform.scale = std::make_shared<WaveformScale>(std::move(scale));
        return waveform;
    }

    void keep_waveform(const std::string& key, std::shared_ptr<const ComputedWaveform> waveform, bool constant) {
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

    // let p[1]=7 and let p[1:2]=v(b)[3,4], as in ngspice-47 (run 2026-12-26): the
    // points are there, and as many as the values. The results of an analysis
    // stay as they are, which ngspice overwrites. What print and wrdata have
    // taken before keeps its values.
    void assign_points(const std::string& name, const std::string& index, const CommandResult& value) {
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

    // The points of p[1] and p[1:2], of `points`
    std::pair<std::size_t, std::size_t> points_named(const std::string& name, const std::string& index, std::size_t points) const {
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

    std::shared_ptr<const ComputedWaveform> waveform_variable(const std::string& key, const std::string& plot) const {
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

    // By the names of their plots: what setscale has put in place of their scales, and the
    // quantities of settype by the names of the signals in upper case
    std::map<std::string, std::shared_ptr<const WaveformScale>> scales;
    std::map<std::string, std::map<std::string, std::string>> quantities;
    void choose_scale(const Plot& plot, std::shared_ptr<const WaveformScale> scale) {
        if (scale) scales[plot.name] = scale;
        else scales.erase(plot.name);
        if (const auto known = results.find(plot.name); known != results.end()) known->second.choose_scale(std::move(scale));
    }
    std::optional<std::string> chosen_quantity(const std::string& plot, const std::string& signal) const {
        const auto there = quantities.find(plot);
        if (there == quantities.end()) return std::nullopt;
        const auto found = there->second.find(util::to_upper_copy(signal));
        return found == there->second.end() ? std::nullopt : std::optional(found->second);
    }

    // That of the current plot, or else from before the first analysis
    std::shared_ptr<const ComputedWaveform> waveform_named(const std::string& key) const {
        if (current) {
            if (auto waveform = waveform_variable(key, current->name)) return waveform;
        }
        const auto constant = constant_waveforms.find(key);
        if (constant == constant_waveforms.end() || (current && scalar_of(*current, key))) return nullptr;
        return constant->second;
    }

    // let x=h[3]
    void assign_number(const std::string& name, const CommandValue& value) {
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

    // The variable of let or foreach is no real number any more: its name is
    // that of the parameter of the netlist again, if there is one
    void forget_number(const std::string& name) {
        const auto prior = find_control_name(variables, name);
        if (prior == variables.end()) return;
        variables.erase(prior);
        const auto& parameters = now().config.global_params;
        const auto parameter = find_control_name(parameters, name);
        if (parameter == parameters.end()) evaluator().remove_variable(name);
        else evaluator().set_variable(name, parameter->second);
    }

    // A scalar of let or a measure, as $&name reads it
    std::optional<CommandValue> scalar_value(const std::string& key) const {
        if (current) {
            if (waveform_variable(key, current->name)) return std::nullopt;  // that has taken the name
            if (const auto value = scalar_of(*current, key)) return value;
        }
        if (const auto it = constants.find(key); it != constants.end()) return it->second;
        return std::nullopt;
    }

    // One of a plot
    std::optional<CommandValue> scalar_of(const Plot& plot, const std::string& key) const {
        if (is_measured_constant(plot, key)) return constants.at(key);
        if (const auto known = plot_variables.find(plot.name); known != plot_variables.end()) {
            if (const auto it = known->second.scalars.find(key); it != known->second.scalars.end()) return it->second;
        }
        if (has_measure(key, plot)) return CommandValue{result_of(plot).measure(every_measure(plot), key, request_of(plot).waveforms)};
        return std::nullopt;
    }

    // The request of a plot
    AnalysisRequest& request_of(const Plot& plot) const {
        auto before = plot.nth;
        return *std::ranges::find_if(requests_of(plot), [&](const auto& request) {
            return request.kind == plot.kind && before-- == 0;
        });
    }

    // The measures of a plot, those of the .MEASURE lines among them
    std::vector<MeasureConfig> measures(const Plot& plot) const {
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
    // A measure names others among those with an x of their own (MeasureConfig::over), or
    // among those without. The names of the others give way to their values here.
    void write_values_of_measures(const Plot& plot, std::vector<std::string>& args, bool own_x) const {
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

    // With those that have an x of their own
    std::vector<MeasureConfig> every_measure(const Plot& plot) const {
        auto all = measures(plot);
        if (!plot.kind) return all;
        for (const auto& own : request_of(plot).measures) {
            if (std::ranges::none_of(all, [&](const auto& known) { return known.over && util::equals_icase(known.name, own.name); })) all.push_back(own);
        }
        return all;
    }

    bool has_measure(const std::string& name, const Plot& plot) const {
        return std::ranges::any_of(every_measure(plot), [&](const auto& measure) { return util::equals_icase(measure.name, name); });
    }
    bool has_measure(const std::string& name) const { return current && has_measure(name, *current); }

    // Thrown where the commands end because an analysis that they need has
    // failed, which the program reports when it comes to it, or because they
    // are run again for each value of a .STEP. It is no std::exception, which
    // ends one command only.
    struct CommandsEnd {};

    // Whether the results of the plot have names of their own (solvers::named_results),
    // and are no signals of the circuit
    static bool has_names(const Plot& plot) {
        using Kind = AnalysisRequest::Kind;
        static const std::set<Kind> kOfSignals = {Kind::OP, Kind::DC, Kind::TRAN, Kind::AC, Kind::DISTO};
        return plot.kind && !kOfSignals.contains(*plot.kind);
    }

    // The result of a plot. The first command that needs it runs the analysis;
    // the program writes the output of it later, with the same result.
    const PlotResult& result_of(const Plot& plot) const {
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

    // The plot with a result of this name: the given one, or behind noise also the other of
    // its two, for which ngspice-47 needs setplot noise1. Null when they have none.
    const Plot* plot_with_result(const Plot& plot, const std::string& name) const {
        if (!has_names(plot)) return nullptr;
        if (result_of(plot).named()->find(name)) return plot_named(plot.name);
        if (plot.kind != AnalysisRequest::Kind::NOISE) return nullptr;
        const auto other = std::ranges::find_if(plots, [&](const auto& one) {
            return one.kind == plot.kind && one.nth == plot.nth && one.reading == plot.reading && one.part != plot.part;
        });
        return other != plots.end() && result_of(*other).named()->find(name) ? &*other : nullptr;
    }

    // The same for a signal, or for the names in an expression: db(onoise_spectrum)
    const Plot* plot_with_names_of(const Plot& plot, const std::string& signal) const {
        if (!has_names(plot)) return nullptr;
        if (const auto* with = plot_with_result(plot, signal)) return with;
        for (const auto& name : names_of_expression(signal).names) {
            if (const auto* with = plot_with_result(plot, name)) return with;
        }
        return nullptr;
    }

    // onoise_total, r1 of sens or pole(1), also behind the name of a plot: a result that has a name of its own
    std::optional<CommandResult> named_result(const std::string& name) const {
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

    // The same for what looks like the call of a function
    std::optional<CommandResult> result_with_brackets(const std::string& call) const {
        auto known = named_result(call);
        if (!known && current && current->kind == AnalysisRequest::Kind::PZ && (call.starts_with("pole(") || call.starts_with("zero("))) {
            throw std::runtime_error(fmt::format("{} is not in {}, which has {}", call, current->name, result().known_names()));
        }
        return known;
    }

    // One of print line, display and such: a result that has this name, or a signal, variable or expression
    CommandResult value_of_signal(const std::string& signal) const {
        if (current && has_names(*current) && !has_value(*current, signal, true)) {
            if (auto known = named_result(signal)) return *known;
        }
        return evaluate_signal(with_node_names(functions.written_out(signal), true));
    }

    // An expression with the nodes written as voltages, or a name that nothing has
    CommandResult evaluate_signal(const std::string& signal) const {
        const auto names = names_of_expression(signal).names;
        const bool alone = current && has_names(*current) && names.size() == 1 && names.front() == signal && !is_scale(*current, signal);
        const auto& parameters = now().config.global_params;
        if (alone && !variable(signal) && find_control_name(parameters, signal) == parameters.end()) {
            throw std::runtime_error(fmt::format("{} is not in {}, which has {}", signal, current->name, result().known_names()));
        }
        return evaluate_command(signal, sources());
    }

    static std::string several_points(const std::string& name, const ComputedWaveform& waveform) {
        return fmt::format("is a waveform of {} points: take one of them, let x={}[0], or its vecmax()", waveform.values.size(), name);
    }

    const PlotResult& result() const {
        if (!current) throw std::runtime_error("there is no analysis before the command");
        return result_of(*current);
    }

    // That of a meas command: the current one, or the last of its analysis among
    // those of the same reading
    const Plot* plot_to_measure(const std::string& analysis) const {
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

    // Whether the points of a plot of load are those of the analysis
    bool is_loaded(const Plot& plot, const std::string& analysis) const {
        const auto& result = result_of(plot);
        if (result.named()->frequencies.empty()) return false;
        if (analysis == "TRAN") return result.is_scale("time");
        const bool frequencies = result.is_scale("frequency");
        return analysis == "DC" ? !frequencies && !result.is_scale("time") : frequencies;
    }

    const Plot* plot_named(const std::string& name) const {
        const auto found = std::ranges::find_if(plots, [&](const auto& plot) { return util::equals_icase(plot.name, name); });
        return found == plots.end() ? nullptr : &*found;
    }
    const PlotResult& result_named(const std::string& name) const {
        if (const auto* plot = plot_named(name)) return result_of(*plot);
        throw std::runtime_error(no_plot(name));
    }
    std::string no_plot(const std::string& name) const {
        return fmt::format("no analysis before the command has the plot {} ({})", name,
                           fmt::join(plots | std::views::transform(&Plot::name), ", "));
    }

    ExpressionSources sources() const {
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

    // What let or meas gave the name: on the current plot, before the first
    // analysis, or as p of dc1.p on that plot. A bare name also reads the
    // scalars of the plots before.
    std::optional<CommandResult> variable(const std::string& name) const {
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

    // The constants of ngspice in these commands alone, when nothing else has the name
    inline static const std::map<std::string, Real> kConstantValues = {
        {"C", 299792458.0}, {"KELVIN", -273.15}, {"ECHARGE", 1.602176634e-19}, {"BOLTZ", 1.380649e-23}, {"PLANCK", 6.62607015e-34},
        {"YES", 1.0}, {"TRUE", 1.0}, {"NO", 0.0}, {"FALSE", 0.0}, {"PI", std::numbers::pi}, {"E", std::numbers::e}};
    std::optional<Real> constant_named(const std::string& name) const {
        const auto& parameters = now().config.global_params;
        const auto known = kConstantValues.find(util::to_upper_copy(name));
        const bool other = find_control_name(variables, name) != variables.end() || find_control_name(parameters, name) != parameters.end();
        return known == kConstantValues.end() || other ? std::nullopt : std::optional(known->second);
    }

    // const.pi, const.p of let before the first analysis
    static bool names_constant(const std::string& name) {
        const auto dot = name.find('.');
        return dot != std::string::npos && util::equals_icase(name.substr(0, dot), kConstants);
    }

    // i, when no variable and no parameter has this name
    bool is_imaginary_unit(const std::string& name) const {
        const auto& parameters = now().config.global_params;
        return util::equals_icase(name, "i") && find_control_name(variables, name) == variables.end() &&
               find_control_name(parameters, name) == parameters.end();
    }

    // The last plot that has a waveform of this name
    const Plot* plot_with_waveform(const std::string& key) const {
        const auto found = std::ranges::find_if(plots.rbegin(), plots.rend(),
                                                [&](const auto& plot) { return waveform_variable(key, plot.name) != nullptr; });
        return found == plots.rend() ? nullptr : &*found;
    }

    // Whether the expression needs more than the last numbers of let and the netlist
    bool reads_results(const ExpressionNames& names) const {
        return (current && has_names(*current)) || names.signals || names.points || names.of_waveforms || names_scale(names) || names_waveform(names) ||
               names_scalar_of_plot(names) || names_complex(names) || (functions.degrees && names.functions) ||
               std::ranges::any_of(names.names, [&](const auto& name) { return constant_named(name).has_value(); });
    }

    // A complex number, by the name of its variable or as i
    bool names_complex(const ExpressionNames& names) const {
        return std::ranges::any_of(names.names, [&](const auto& name) {
            return complex_numbers.contains(util::to_upper_copy(name)) || is_imaginary_unit(name);
        });
    }

    // Behind setplot a number of that plot is not the last one of its name
    bool names_scalar_of_plot(const ExpressionNames& names) const {
        const auto known = current ? plot_variables.find(current->name) : plot_variables.end();
        return known != plot_variables.end() && std::ranges::any_of(names.names, [&](const auto& name) {
            return known->second.scalars.contains(util::to_upper_copy(name));
        });
    }

    // time of a transient, and frequency of the analyses and spectra over it
    bool is_scale(const Plot& plot, const std::string& name) const {
        using Kind = AnalysisRequest::Kind;
        static const std::set<Kind> kOfFrequency = {Kind::AC, Kind::SPECTRUM, Kind::DISTO, Kind::SP, Kind::AC_SENS, Kind::NOISE};
        if (plot.kind == Kind::TRAN) return util::equals_icase(name, "time");
        if (plot.kind == Kind::LOADED) return result_of(plot).is_scale(name);
        const bool totals = plot.kind == Kind::NOISE && plot.part > 0;
        return plot.kind && kOfFrequency.contains(*plot.kind) && !totals && util::equals_icase(name, "frequency");
    }
    bool names_scale(const ExpressionNames& names) const {
        return current && std::ranges::any_of(names.names, [&](const auto& name) { return is_scale(*current, name); });
    }

    // The expression with b as v(b) for each node of the circuit, as ngspice-47
    // names the voltages of its plots (run 2026-12-27); tran1.b too. A
    // variable, a measure and the scale stand before a node or a named result of the
    // same name, and in an expression a parameter does, with a warning: ngspice does not read
    // parameters. `signal`: where one name alone, b or b[3], can be a signal only.
    std::string with_node_names(const std::string& expression, bool signal) const {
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

    // Whether the name is one of let, meas, foreach or the scale of the plot.
    // `bare`: without the name of the plot, so that those from before it count
    bool has_value(const Plot& plot, const std::string& name, bool bare) const {
        const auto key = util::to_upper_copy(name);
        const auto known = plot_variables.find(plot.name);
        if (known != plot_variables.end() && (known->second.scalars.contains(key) || known->second.waveforms.contains(key))) return true;
        if (is_scale(plot, name) || has_measure(name, plot)) return true;
        return bare && (is_constant(key) || complex_numbers.contains(key) || find_control_name(variables, name) != variables.end());
    }

    // A node of the circuit with its subcircuits, which are expanded for the analysis only
    bool has_node(const Plot& plot, const std::string& name) const {
        if (!plot.kind) return false;
        const auto& circuit = std::as_const(*readings[plot.reading]->circuit);
        if (circuit.has_node(name)) return true;
        return !circuit.subcircuits().get_instances().empty() && result_of(plot).netlist().circuit->has_node(name);
    }

    // A waveform or a measure, by its name or with that of its plot
    bool names_waveform(const ExpressionNames& names) const {
        return std::ranges::any_of(names.names, [&](const auto& name) {
            const auto key = util::to_upper_copy(name);
            return has_measure(name) || constant_waveforms.contains(key) || plot_with_waveform(key) ||
                   plot_named(name.substr(0, name.find('.'))) || names_constant(name);
        });
    }

    // An expression of let
    CommandResult evaluate_any(const std::string& given) const {
        const auto expression = with_node_names(functions.written_out(given), false);
        if (reads_results(names_of_expression(expression))) return evaluate_command(expression, sources());
        return {CommandValue{number_of(expression)}, nullptr, ""};
    }

    // One of if, while, dowhile and alter
    Real evaluate(const std::string& given) const {
        const auto expression = with_node_names(functions.written_out(given), false);
        if (reads_results(names_of_expression(expression))) return evaluate_number(expression, sources());
        return number_of(expression);
    }

    // An expression of the numbers of let and the netlist
    Real number_of(const std::string& expression) const {
        return evaluator().evaluate(control_comparisons(util::PowersFromTheRight::bracketed(expression)));
    }

    // What a signal of print, wrdata or write is for the output of the current plot:
    // its text, when the program reads it there, or else what it gives here
    struct Column {
        std::string signal;                   // empty for one number, and for points with a scale of their own
        std::optional<CommandValue> number;
        std::shared_ptr<const ComputedWaveform> own{};  // v(b)[2,4], vector(5), and those of a plot with names
        bool reference = false;               // the signal is one that reference() gives
    };
    Column column(const std::string& given, std::optional<AnalysisRequest::Kind> kind) const {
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

    // A waveform with all points of the current plot, over the scale of setscale
    std::shared_ptr<const ComputedWaveform> with_chosen_scale(std::shared_ptr<const ComputedWaveform> waveform) const {
        const auto chosen = current && current->kind ? scales.find(current->name) : scales.end();
        if (chosen == scales.end() || waveform->scale) return waveform;
        auto scaled = std::make_shared<ComputedWaveform>(*waveform);
        scaled->scale = chosen->second;
        return scaled;
    }

    // vp(b) and ip(v1), also in an expression
    static bool names_phase(const std::string& expression) {
        const auto text = util::to_lower_copy(expression);
        for (std::size_t at = 0; (at = text.find("p(", at)) != std::string::npos; ++at) {
            const bool letter = at > 0 && (text[at - 1] == 'v' || text[at - 1] == 'i');
            if (letter && (at == 1 || !std::isalnum(static_cast<unsigned char>(text[at - 2])))) return true;
        }
        return false;
    }

    // 2*pi, and before the first analysis every expression of numbers and parameters.
    // Behind one, those without a constant of these commands are for its output.
    bool is_constant_expression(const ExpressionNames& names) const {
        const auto& parameters = now().config.global_params;
        const auto constant = [&](const std::string& name) { return constant_named(name).has_value(); };
        return !names.signals && !names.points && (!current || std::ranges::any_of(names.names, constant)) &&
               std::ranges::all_of(names.names, [&](const auto& name) {
                   return constant(name) || find_control_name(parameters, name) != parameters.end();
               });
    }

    // The signals with the `all` of a plot that has its own written out
    // or none but variables: all, unknown1.all and const.all
    void write_out_all(std::vector<std::string>& signals) const {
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

    // What let has assigned on a plot, in alphabetical order
    std::vector<std::string> variables_of(const std::string& plot) const {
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

    // The name for the lines of the current analysis, which gets the waveform
    std::string reference(std::shared_ptr<const ComputedWaveform> waveform) const {
        auto& waveforms = request_for_files(*current).waveforms;
        const auto known = std::ranges::find(waveforms, waveform);
        const auto place = static_cast<std::size_t>(known - waveforms.begin());
        if (known == waveforms.end()) waveforms.push_back(std::move(waveform));
        return solvers::computed_waveform_name(place);
    }

    // The signals that print has added at the end of a list, from `before` on, go
    // to those of the current plot: behind setplot, analyses of its kind may follow it
    void give_signals(std::vector<std::string>& signals, std::size_t before) const {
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

    // The same for the measures, which the analyses of all kinds have in one list
    void give_measures(const Plot& plot, std::size_t before) const {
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

    template <class T>
    static void move_to(std::vector<T>& list, std::size_t from, std::size_t place) {
        const auto at = [&](std::size_t k) { return list.begin() + static_cast<std::ptrdiff_t>(k); };
        std::rotate(at(place), at(from), list.end());
    }

    // What print and echo write, behind the output of the analysis before them, or
    // in the file of `command`
    void write(const std::string& text, const ControlCommand* command = nullptr) {
        const auto asks = [](const auto& netlist) { return !netlist->config.control_sweeps.order.empty(); };
        const auto last = std::find_if(readings.rbegin(), readings.rend(), asks);
        auto* const request = last == readings.rend() ? nullptr : &(*last)->config.control_sweeps.order.back();
        if (!command || !command->output_file) {
            (request ? request->text : first_text) += text;
            return;
        }
        DataFileRequest file{.form = DataFileRequest::Form::TEXT, .path = *command->output_file, .append = command->append_output, .text = text};
        if (!expand_file_name(file.path)) return;
        file.file = file_number(file.path, file.append);
        (request ? request->data_files : first_files).push_back(std::move(file));
    }

    // The request whose files are written with those of the plot: its own, and for a plot of
    // setplot new that of the last analysis so far
    AnalysisRequest& request_for_files(const Plot& plot) const {
        if (plot.kind) return request_of(plot);
        for (auto& netlist : readings | std::views::reverse) {
            if (auto& order = netlist->config.control_sweeps.order; !order.empty()) return order.back();
        }
        throw std::runtime_error("there is no op, dc, tran, ac or noise before it, with which the program writes files");
    }

    // DataFileRequest::file for one more command. One without appendwrite begins the file anew.
    std::size_t file_number(const std::string& path, bool append) {
        const auto place = std::filesystem::path(path).lexically_normal();
        if (!append) return files[place] = ++files_begun;
        const auto known = files.find(place);
        return known == files.end() ? 0 : known->second;
    }

    // The reading of a plot, and the analyses that it has
    std::vector<AnalysisRequest>& requests_of(const Plot& plot) const {
        return readings[plot.reading]->config.control_sweeps.order;
    }
    static std::size_t count(const std::vector<AnalysisRequest>& order, AnalysisRequest::Kind kind) {
        return static_cast<std::size_t>(std::ranges::count(order, kind, &AnalysisRequest::kind));
    }

    // The names of the plots, in the order in which one run has them
    static constexpr std::pair<AnalysisRequest::Kind, const char*> kPlotNames[] = {
        {AnalysisRequest::Kind::AC, "ac"}, {AnalysisRequest::Kind::DC, "dc"}, {AnalysisRequest::Kind::OP, "op"},
        {AnalysisRequest::Kind::TRAN, "tran"}, {AnalysisRequest::Kind::PZ, "pz"}, {AnalysisRequest::Kind::TF, "tf"},
        {AnalysisRequest::Kind::DISTO, "disto"}, {AnalysisRequest::Kind::NOISE, "noise"}, {AnalysisRequest::Kind::SENS, "sens"},
        {AnalysisRequest::Kind::AC_SENS, "sens"}, {AnalysisRequest::Kind::SP, "sp"}, {AnalysisRequest::Kind::SPECTRUM, "sp"}};

    // After an analysis command or run has added its requests. The analyses
    // of one run are named, and the last of them taken, in ngspice's order.
    void begin_plot() {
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

    // setplot and destroy: the plot that the commands read from here on, or none for the constants
    void take_plot(const std::optional<Plot>& plot) {
        current = plot;
        if (!plot || !plot->kind) return;
        measured = plot->reading;
        const auto known = std::ranges::find(kPlotNames, *plot->kind, [](const auto& one) { return one.first; });
        last_analysis = known == std::end(kPlotNames) ? "loaded" : known->second;
    }

    // setplot new
    void add_plot_of_variables() {
        plots.push_back({new_plot_name("unknown"), std::nullopt, 0, readings.size() - 1});
        current = plots.back();
    }

    // As ngspice-47 calls them (run 2026-12-27): Operating Point, and the title of the netlist
    std::string type_of(const Plot& plot) const {
        if (plot.type) return *plot.type;
        return plot.kind ? titles_of(plot).at(plot.part) : "unknown";
    }
    // Those of all plots of its request
    std::vector<std::string> titles_of(const Plot& plot) const {
        const auto& config = readings[plot.reading]->config;
        return solvers::plot_titles(config, config.control_sweeps, request_of(plot));
    }
    std::string title_of(const Plot& plot) const {
        if (plot.title) return *plot.title;
        return plot.kind ? readings[plot.reading]->circuit->title() : "Anonymous";
    }

    // destroy: the plot and its variables are gone, and its name is free. The output of its
    // analysis stays. Behind the current plot the one before it takes its place, as in ngspice-47.
    void destroy(const std::string& name) {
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

    // unlet: whether the current plot, or before the first analysis the block, had the variable
    bool forget_variable(const std::string& name) {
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

    std::string new_plot_name(const std::string& word) {
        std::string name = word + std::to_string(plot_number);
        while (std::ranges::contains(plots, name, &Plot::name)) name = word + std::to_string(++plot_number);
        return name;
    }

    // linearize and fft: the plot of a result that is computed from that of
    // `source`, and becomes the current one. Its request stands behind those of
    // the same reading. signals: its `all`, or none for every signal.
    void add_derived_plot(const Plot source, AnalysisRequest::Kind kind, const char* word, std::size_t index,
                          solvers::RequestedAnalysis&& values, std::vector<std::string> signals) {
        const auto& from = request_of(source);
        add_plot_with_result({.kind = kind, .index = index, .alterations = from.alterations, .derived = true, .saved = from.saved},
                             result_of(source).netlist(), source.reading, word, std::move(values), std::move(signals));
    }

    // load: the plot of results that are of no analysis of the netlist
    void add_loaded_plot(const std::string& word, solvers::NamedResults&& results_there, const std::string& type, const std::string& title) {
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

    void add_plot_with_result(AnalysisRequest request, const NetlistReading& netlist, std::size_t reading, const std::string& word,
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

    // reset: the netlist is read again with the values of alterparam. What
    // alter changed has its value of the netlist again.
    void reset(std::size_t line) {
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

    // option: the netlist is read again with `more` .OPTIONS lines or another
    // temperature
    void change_options(const std::string& more, std::optional<Real> temperature, const ControlCommand& cmd) {
        changes.options += more;
        if (temperature) changes.temperature = temperature;
        read_with_changes(cmd);
    }

    // altermod: the netlist is read again with other values in a .MODEL card
    void change_models(const std::vector<AlteredModel>& models, const ControlCommand& cmd) {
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

    // The netlist as `changes` has it, which keeps what alter changed
    void read_with_changes(const ControlCommand& cmd) {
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

    void begin_reading() {
        named.clear();
        for (const auto& [name, value] : variables) evaluator().set_variable(name, value);
        save({});
    }

    // save: `more` signals for the files of the analyses from here on
    void save(const std::vector<std::string>& more) {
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

    // The name of a file with its {$x} and $x written out
    bool expand_file_name(std::string& name) const {
        for (std::size_t open; (open = name.find('{')) != std::string::npos;) {
            const auto close = name.find('}', open);
            if (close == std::string::npos) break;
            std::string inside = name.substr(open + 1, close - open - 1);
            if (!expand(inside)) return false;
            name.replace(open, close - open + 1, inside);
        }
        return expand(name);
    }

    // ngspice-47 reads repeat counts when it reads the outermost compound
    // command, before any assignment or foreach iteration in that block.
    size_t capture_repeat_counts(const std::vector<ControlCommand>& commands,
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

    // Each word of a list, $v, is an argument
    bool expand_arguments(std::vector<std::string>& arguments) const {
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

    // $x of set, foreach or what the program itself sets, as ngspice-47 does
    std::optional<ControlWords> words_named(const std::string& key) const {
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

    // The text of $&x: in a message as print has it, and in another command,
    // where a comma would begin the next word, only a real number
    static std::string number_text(const std::string& name, const CommandValue& number, bool message) {
        if (message) return printed(number, "{:g}");
        if (!number.complex) return printed(number, "{}");
        throw std::runtime_error(fmt::format("a complex number stands in echo only; write {0} without $&, or a part of it, mag({0})", name));
    }

    // Expand each selected request at the point where the loop reaches it.
    // Keep the original foreach spelling, including SPICE scale suffixes.
    // `message`: that of echo, with 6 digits, and nothing for an unknown name,
    // as in ngspice-47 (run 2026-12-26). `list`: set where a list has been written out.
    bool expand(std::string& argument, bool message = false, bool* list = nullptr) const {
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
};

// Numeric foreach words are also available to bare expressions in existing
// decks. When a word becomes text, restore the earlier scalar or parameter.
static void bind_foreach_word(ControlBindings& bindings, const std::string& name, const std::string& word) {
    auto& variables = bindings.variables;
    auto& evaluator = bindings.evaluator();
    const auto& config = bindings.now().config;
    const auto key = util::to_upper_copy(name);
    bindings.words.insert_or_assign(key, ControlWords(word));
    std::optional<Real> numeric;
    try {
        numeric = parse_value_with_unit(word);
    } catch (const std::runtime_error&) {
        const auto number = bindings.scalar_value(key);
        if (number && !number->complex) numeric = number->value.real();
    }
    if (numeric) {
        bindings.complex_numbers.erase(key);
        assign_control_value(variables, evaluator, name, *numeric);
        return;
    }
    bindings.forget_number(name);
}

// ngspice-47 accepts [ magnitude ] and [ magnitude phase ] on the AC
// parameter. Check both numbers before changing either phasor component.
static void alter_ac_input(ControlAlterations& edits, const std::shared_ptr<devices::Device>& device,
                           std::string expression) {
    std::replace(expression.begin(), expression.end(), ',', ' ');
    const auto fields = util::split_netlist_tokens(expression);
    if ((fields.size() != 3 && fields.size() != 4) || fields.front() != "[" || fields.back() != "]") {
        spdlog::warn("ALTER AC expects [ magnitude ] or [ magnitude phase ]: {}", expression);
        return;
    }
    const auto magnitude = safe_stod(fields[1], "AC magnitude");
    const auto phase = fields.size() == 4 ? safe_stod(fields[2], "AC phase") : std::nullopt;
    if (!magnitude || (fields.size() == 4 && !phase)) return;
    if (!edits.assign(device, "ac", *magnitude)) {
        spdlog::warn("ALTER AC requires an independent source: {}", device->name());
        return;
    }
    if (phase) edits.assign(device, "acphase", *phase);
}

// ALTER accepts a primary value, an explicit parameter, or @device[param].
static void alter_control_device(std::vector<std::string> args, const ControlBindings& bindings) {
    auto& netlist = bindings.now();
    if (!bindings.expand_arguments(args) || args.empty()) return;
    const auto assignment = fmt::format("{}", fmt::join(args, " "));
    const auto equal = assignment.find('=');
    auto target = args.front();
    std::string parameter;
    std::string expression;
    if (equal == std::string::npos) {
        expression = fmt::format("{}", fmt::join(args.begin() + 1, args.end(), " "));
    } else {
        const auto lhs = util::split_netlist_tokens(assignment.substr(0, equal));
        if (lhs.empty() || lhs.size() > 2) {
            spdlog::error("Invalid ALTER assignment: {}", assignment);
            return;
        }
        target = lhs.front();
        if (lhs.size() == 2) parameter = lhs.back();
        expression = util::trim_copy(assignment.substr(equal + 1));
    }
    if (!target.empty() && target.front() == '@') {
        target.erase(0, 1);
        const auto bracket = target.find('[');
        if (bracket != std::string::npos) {
            if (!parameter.empty() || target.back() != ']' || bracket + 2 >= target.size()) {
                spdlog::error("Invalid ALTER target: {}", assignment);
                return;
            }
            parameter = target.substr(bracket + 1, target.size() - bracket - 2);
            target.resize(bracket);
        }
    }
    if (expression.size() >= 2 && expression.front() == '{' && expression.back() == '}') {
        expression = expression.substr(1, expression.size() - 2);
    }
    try {
        const auto device = netlist.circuit->get_device(target);
        if (util::equals_icase(parameter, "ac") && expression.starts_with('[')) {
            alter_ac_input(netlist.alterations, device, expression);
            return;
        }
        const Real value = bindings.evaluate(expression);
        if (std::isfinite(value) && netlist.alterations.assign(device, parameter, value)) {
            spdlog::info("ALTER: device '{}', parameter '{}' = {}", target, parameter, value);
        } else {
            spdlog::warn("ALTER: failed to set parameter '{}' on device '{}'", parameter, target);
        }
    } catch (const std::exception& e) {
        spdlog::error("ALTER command failed: {}", e.what());
    }
}

// altermod <model> <parameter>=<value> ...: up to the next reset. As in ngspice-47
// (run 2026-12-27) the card of a subcircuit is that of one instance, x1:nm; but
// there a second value on the line is dropped without a message.
static void alter_model(ControlBindings& bindings, const ControlCommand& cmd) {
    auto args = cmd.args;
    if (!bindings.expand_arguments(args)) return;
    try {
        const auto assigned = read_model_assignments(fmt::format("{}", fmt::join(args, " ")));
        const AlteredModel card{assigned.instance, assigned.model, "", 0.0};
        const auto& netlist = bindings.now();
        if (!has_model_card(card.instance, card.model, netlist.config, std::as_const(*netlist.circuit).subcircuits())) {
            throw std::runtime_error(fmt::format("the netlist has no .MODEL {}{}", card.name(), card.instance.empty()
                                                     ? "; that of a subcircuit is named with its instance, x1:" + card.model : ""));
        }
        std::vector<AlteredModel> cards;
        for (const auto& [parameter, expression] : assigned.values) {
            if (parameter == "level" || parameter == "version") throw std::runtime_error(parameter + " cannot be altered: it selects the equations");
            const Real value = bindings.evaluate(expression);
            if (!std::isfinite(value)) throw std::runtime_error(fmt::format("{} is {}", parameter, value));
            cards.push_back({card.instance, card.model, parameter, value});
            spdlog::info("ALTERMOD: model {}, {} = {}", card.name(), parameter, value);
        }
        bindings.change_models(cards, cmd);
    } catch (const ParseError&) {
        throw;
    } catch (const std::exception& e) {
        spdlog::error("{}: {}", cmd.raw_command, e.what());
    }
}

// alterparam [<subcircuit>] <name>=<value>: from the next reset on. As in
// ngspice-47 (run 2026-12-26), the value is one word, or an expression in
// braces or quotes, and is evaluated by the reset, where the others that it
// names have their new values.
static void alter_parameter(ControlBindings& bindings, const ControlCommand& cmd) {
    std::string text = cmd.args.empty() ? std::string() : cmd.args.front();
    if (!bindings.expand(text)) return;
    const auto equal = text.find('=');
    const auto names = util::split_netlist_tokens(text.substr(0, equal));
    std::string value = equal == std::string::npos ? std::string() : util::trim_copy(text.substr(equal + 1));
    if (names.empty() || names.size() > 2 || value.empty()) {
        spdlog::warn("{}: expected alterparam [<subcircuit>] <name>=<value>; skipped", cmd.raw_command);
        return;
    }
    const char close = value.front() == '{' ? '}' : value.front() == '\'' ? '\'' : '\0';
    const auto last = close ? value.find(close, 1) : value.find_first_of(" \t") - 1;
    if (close && last == std::string::npos) {
        spdlog::warn("{}: the value has no closing {}; skipped", cmd.raw_command, close);
        return;
    }
    if (last < value.size() - 1) {
        spdlog::warn("{}: takes one value; not read: {}", cmd.raw_command, util::trim_copy(value.substr(last + 1)));
        value.resize(last + 1);
    }
    if (close == '\'') value = "{" + value.substr(1, value.size() - 2) + "}";

    auto& netlist = bindings.now();
    AlteredParameter altered{names.size() == 2 ? names.front() : std::string(), names.back(), value, cmd.line_number};
    if (altered.subcircuit.empty()) {
        const auto known = find_control_name(netlist.config.global_params, altered.name);
        if (known == netlist.config.global_params.end() || util::equals_icase(altered.name, kTemperatureName)) {
            spdlog::warn("{}: the netlist has no .PARAM {}; skipped", cmd.raw_command, altered.name);
            return;
        }
        altered.name = known->first;
    } else if (const auto& subcircuits = std::as_const(*netlist.circuit).subcircuits();
               !subcircuits.has_subcircuit(altered.subcircuit)) {
        spdlog::warn("{}: the netlist has no .SUBCKT {}; skipped", cmd.raw_command, altered.subcircuit);
        return;
    } else if (!subcircuits.get_subcircuit(altered.subcircuit).defines_parameter(altered.name)) {
        spdlog::warn("{}: the subcircuit {} has no parameter {}; skipped", cmd.raw_command, altered.subcircuit, altered.name);
        return;
    }
    std::erase_if(bindings.altered, [&](const auto& earlier) {
        return util::equals_icase(earlier.subcircuit, altered.subcircuit) && util::equals_icase(earlier.name, altered.name);
    });
    spdlog::info("ALTERPARAM: {} from the next reset on", text);
    bindings.altered.push_back(std::move(altered));
}

// One of the words of set, unset and option
struct Setting {
    std::string name;
    std::optional<std::string> value;  // behind an =
    std::string text() const { return value ? name + "=" + *value : name; }
};

// name, name=value or name = value; a value in brackets may have blanks
static std::vector<Setting> read_settings(const std::string& text) {
    std::vector<Setting> settings;
    const auto word_at = [&](std::size_t begin, bool value) {
        const auto closing = value ? std::string_view("{}()\"\"''").find(text[begin]) : std::string_view::npos;
        if (closing != std::string_view::npos && closing % 2 == 0) {
            const char open = text[begin], close = "{}()\"\"''"[closing + 1];
            int depth = 1;
            for (auto k = begin + 1; k < text.size(); ++k) {
                depth += text[k] == close ? -1 : text[k] == open ? 1 : 0;
                if (depth == 0) return k + 1;
            }
        }
        return std::min(text.find_first_of(value ? " \t" : " \t=", begin), text.size());
    };
    for (std::size_t at = 0; (at = text.find_first_not_of(" \t", at)) != std::string::npos;) {
        auto end = word_at(at, false);
        settings.push_back({text.substr(at, end - at), std::nullopt});
        at = end;
        const auto equal = text.find_first_not_of(" \t", at);
        if (equal == std::string::npos || text[equal] != '=') continue;
        at = std::min(text.find_first_not_of(" \t", equal + 1), text.size());
        end = at == text.size() ? at : word_at(at, true);
        settings.back().value = text.substr(at, end - at);
        at = end;
    }
    return settings;
}

// define, undefine and setseed
static void change_functions(ControlBindings& bindings, const ControlCommand& cmd) {
    auto text = fmt::format("{}", fmt::join(cmd.args, " "));
    if (!bindings.expand(text)) return;
    std::erase(text, '"');  // around the name and the expression
    auto& functions = bindings.functions;
    try {
        if (cmd.type == ControlCommandType::DEFINE && text.contains('(')) {
            functions.define(text);
        } else if (cmd.type == ControlCommandType::DEFINE) {
            bindings.write(functions.list(util::trim_copy(text)));
        } else if (cmd.type == ControlCommandType::UNDEFINE) {
            for (const auto& name : util::split_netlist_tokens(text)) {
                if (!functions.undefine(name) && name != "*") spdlog::warn("undefine {}: there is no such function of define", name);
            }
        } else {
            // Without a number that of set rndseed
            if (text.empty()) {
                if (const auto seed = bindings.words_named("RNDSEED")) text = seed->text(false);
            }
            std::uint64_t seed = 0;
            const auto read = std::from_chars(text.data(), text.data() + text.size(), seed);
            if (!text.empty() && (read.ec != std::errc() || read.ptr != text.data() + text.size() || seed == 0)) {
                throw std::runtime_error("the seed is a whole number from 1 on");
            }
            functions.set_seed(text.empty() ? std::nullopt : std::optional(seed));
        }
    } catch (const std::runtime_error& e) {
        spdlog::warn("{}: {}; left out", cmd.raw_command, e.what());
    }
}

// The variables that other commands read: the form of the files of wrdata and write, the
// window of fft, the lines of fourier and the unit of angles. Returns whether it is one of them
static bool set_command_variable(ControlBindings& bindings, const Setting& setting, bool on) {
    const auto name = util::to_upper_copy(setting.name);
    auto& format = bindings.file_format;
    // A whole number from `least` on, or without one the value of `unset`
    const auto number = [&](int& target, int unset, int least) {
        const auto value = on ? safe_stoi(setting.value.value_or(""), setting.name) : std::optional(unset);
        if (value && *value < least) spdlog::warn("set {}: it takes a number from {} on", setting.text(), least);
        else if (value) target = *value;
    };
    if (name == "WR_SINGLESCALE") {
        format.one_scale = on;
    } else if (name == "WR_VECNAMES") {
        format.with_names = on;
    } else if (name == "APPENDWRITE") {
        format.append = on;
    } else if (name == "FILETYPE") {
        const auto type = on && setting.value ? util::to_upper_copy(*setting.value) : "BINARY";
        if (type != "ASCII" && type != "BINARY") {
            spdlog::warn("set {}: the type of a raw file is ascii or binary", setting.text());
            return true;
        }
        format.ascii = type == "ASCII";
    } else if (name == "NUMDGT") {
        const auto digits = on && setting.value ? safe_stoi(*setting.value, "numdgt") : std::optional(DataFileRequest{}.digits);
        if (digits) format.digits = std::clamp(*digits, 1, std::numeric_limits<Real>::max_digits10 - 1);
    } else if (name == "UNITS") {
        // Any word but one that begins as degrees is radians, as in ngspice-47
        if (!on || setting.value) bindings.functions.degrees = on && util::starts_with_icase(*setting.value, "d");
        if (bindings.functions.degrees && std::exchange(bindings.lines_with_phase, false)) {
            spdlog::warn("set {}: it is for the commands; the lines .PRINT and .MEASURE of the netlist have vp() and ip() in radians", setting.text());
        }
    } else if (name == "NFREQS") {
        number(bindings.fourier_lines, ControlBindings::kFourierLines, 2);
    } else if (name == "SPECWINDOWORDER") {
        number(bindings.window.order, solvers::SpectrumWindow{}.order, 2);
    } else if (name == "SPECWINDOW") {
        const auto window = on ? setting.value.value_or("") : solvers::SpectrumWindow{}.name;
        if (solvers::SpectrumWindow::known(window)) bindings.window.name = window;
        else spdlog::warn("set {}: there is no such window of fft, but {}; {} stays", setting.text(),
                          solvers::SpectrumWindow::names(), bindings.window.name);
    } else {
        return false;
    }
    return true;
}

// setplot <plot>: that wrdata, write and print take from here on, until the next analysis;
// new makes one for variables, and previous and next go by the order of the analyses,
// before which there is const. Alone it lists them.
static void choose_plot(ControlBindings& bindings, std::vector<std::string> args) {
    if (!bindings.expand_arguments(args)) return;
    const auto& plots = bindings.plots;
    const auto& current = bindings.current;
    if (args.empty()) {
        std::string lines = "List of plots available:\n";
        const auto line = [&](bool taken, const std::string& name, const std::string& title, const std::string& type) {
            lines += fmt::format("{}\t{}\t{} ({})\n", taken ? "Current" : "", name, title, type);
        };
        for (const auto& plot : plots | std::views::reverse) {
            line(current && current->name == plot.name, plot.name, bindings.title_of(plot), bindings.type_of(plot));
        }
        line(!current, ControlBindings::kConstants, "Constant values", "constants");
        bindings.write(lines);
        return;
    }
    if (util::equals_icase(args.front(), "new")) {
        bindings.add_plot_of_variables();
        return;
    }
    if (util::equals_icase(args.front(), ControlBindings::kConstants)) {
        bindings.take_plot(std::nullopt);
        return;
    }
    if (const bool next = util::equals_icase(args.front(), "next"); next || util::equals_icase(args.front(), "previous")) {
        // 0 is const
        const auto place = current ? std::ranges::find(plots, current->name, &ControlBindings::Plot::name) - plots.begin() + 1 : 0;
        const auto other = place + (next ? 1 : -1);
        if (other < 0 || other > std::ssize(plots)) {
            spdlog::warn("setplot {}: there is none, and {} stays", args.front(), current ? current->name : ControlBindings::kConstants);
            return;
        }
        bindings.take_plot(other == 0 ? std::nullopt : std::optional(plots[static_cast<std::size_t>(other - 1)]));
        return;
    }
    const auto found = std::ranges::find_if(plots, [&](const auto& plot) {
        return util::equals_icase(plot.name, args.front());
    });
    if (found == plots.end()) {
        bindings.current.reset();
        spdlog::warn("setplot {}: no analysis before it has that plot ({})", args.front(),
                     fmt::join(bindings.plots | std::views::transform(&ControlBindings::Plot::name), ", "));
        return;
    }
    bindings.take_plot(*found);
}

// destroy [<plot> ... | all]: without a name the current one. Behind all of them the
// numbers in the names begin at 1 again, as in ngspice-47 (run 2026-12-27).
static void destroy_plots(ControlBindings& bindings, const ControlCommand& cmd) {
    auto args = cmd.args;
    if (!bindings.expand_arguments(args)) return;
    if (args.empty()) args.push_back(bindings.current ? bindings.current->name : ControlBindings::kConstants);
    for (const auto& name : args) {
        if (util::equals_icase(name, "all")) {
            while (!bindings.plots.empty()) bindings.destroy(std::string(bindings.plots.back().name));
            bindings.take_plot(std::nullopt);
            bindings.plot_number = 1;
        } else if (util::equals_icase(name, ControlBindings::kConstants)) {
            spdlog::warn("{}: the plot of the constants stays", cmd.raw_command);
        } else if (const auto* plot = bindings.plot_named(name)) {
            bindings.destroy(std::string(plot->name));
        } else {
            spdlog::warn("{}: {}", cmd.raw_command, bindings.no_plot(name));
        }
    }
}

// unlet <variable> ...: those of the current plot, or tran1.p of that one. ngspice-47
// also takes away the results of an analysis, which stay here.
static void forget_variables(ControlBindings& bindings, const ControlCommand& cmd) {
    auto args = cmd.args;
    if (!bindings.expand_arguments(args)) return;
    if (args.empty()) spdlog::warn("unlet takes the names of variables, as in unlet x");
    for (const auto& arg : args) {
        try {
            auto name = arg;
            const ControlBindings::PlotOfName plot(bindings, name);
            if (!bindings.forget_variable(name)) {
                throw std::runtime_error(fmt::format("{} has no variable {} of let", bindings.current ? bindings.current->name
                                                                                                 : ControlBindings::kConstants, name));
            }
        } catch (const std::runtime_error& e) {
            spdlog::warn("unlet {}: {}", arg, e.what());
        }
    }
}

// set curplotname=... and curplottitle=...: in setplot and in the files of write
static void name_plot(ControlBindings& bindings, const ControlCommand& cmd, const std::string& key, const std::string& text) {
    if (!bindings.current) {
        spdlog::warn("{}: the constants keep their name; left out", cmd.raw_command);
        return;
    }
    auto& plot = *std::ranges::find(bindings.plots, bindings.current->name, &ControlBindings::Plot::name);
    (key == "CURPLOTNAME" ? plot.type : plot.title) = text;
    bindings.current = plot;
}

// The variables that name the plots, which the program itself sets
static const std::set<std::string> kPlotWords = {"CURPLOT", "CURPLOTNAME", "CURPLOTTITLE", "PLOTS"};

// set, unset and option. As in ngspice-47 (run 2026-12-27), set and option are
// one for an option of .OPTIONS, which they change from the next analysis on.
// Every one of them can be read by its name, $x.
static void change_settings(ControlBindings& bindings, const ControlCommand& cmd) {
    auto args = cmd.args;
    if (!bindings.expand_arguments(args)) return;
    const bool on = cmd.type != ControlCommandType::UNSET, option = cmd.type == ControlCommandType::OPTION;
    if (option && args.empty()) {
        spdlog::warn("{}: it lists no options here; it changes them, option reltol=1e-4", cmd.raw_command);
        return;
    }
    std::string lines;
    SimulationConfig config;
    for (auto& setting : read_settings(fmt::format("{}", fmt::join(args, " ")))) {
        const auto key = util::to_upper_copy(setting.name);
        if (!on) {
            bindings.words.erase(key);
            set_command_variable(bindings, setting, on);
            continue;
        }
        if (kPlotWords.contains(key)) {
            if (key == "CURPLOT") choose_plot(bindings, {setting.value.value_or("")});
            else if (key != "PLOTS") name_plot(bindings, cmd, key, ControlWords::read(setting.value).text(false));
            else spdlog::warn("{}: {} can only be read; left out", cmd.raw_command, setting.name);
            continue;
        }
        if (setting.value && setting.value->size() > 1 && setting.value->front() == '{' && setting.value->back() == '}') {
            try {
                setting.value = fmt::format("{}", bindings.evaluate(setting.value->substr(1, setting.value->size() - 2)));
            } catch (const std::exception& e) {
                spdlog::error("{}: {}", cmd.raw_command, e.what());
                continue;
            }
        }
        bindings.words.insert_or_assign(key, ControlWords::read(setting.value));
        if (set_command_variable(bindings, setting, on)) continue;
        // Read here for the messages, and for the temperature, which is that of the whole reading
        ParseState state;
        state.config = &config;
        state.line_number = {cmd.line_number, bindings.now().source};
        const std::vector<std::string> line = {".OPTIONS", setting.text()};
        if (const auto unknown = parse_options_directive(line, state); !unknown.empty()) {
            if (option) {
                spdlog::warn("{}: unknown option {}", cmd.raw_command, setting.name);
            } else {
                spdlog::info("SET: {}", setting.text());
            }
            continue;
        }
        const auto name = util::to_lower_copy(setting.name);
        if (name == "temp") continue;
        // The reader takes these two before the elements
        if ((name == "tnom" || name == "wnflag") && !safe_stod(setting.value.value_or(""), name)) continue;
        lines += fmt::format("{} {}\n", line[0], line[1]);
    }
    const auto temperature = config.temperature_explicitly_set ? std::optional(config.temperature) : std::nullopt;
    if (!lines.empty() || temperature) bindings.change_options(lines, temperature, cmd);
}

// The signal without its plot, when it is one signal, one variable or all
// signals of a plot by its name: tran1.v(b), tran1.p, tran1.all
static std::optional<std::pair<ControlBindings::Plot, std::string>> signal_of_plot(const ControlBindings& bindings,
                                                                                    const std::string& signal) {
    const auto dot = signal.find('.');
    if (dot == std::string::npos) return std::nullopt;
    const auto* plot = bindings.plot_named(signal.substr(0, dot));
    if (!plot) return std::nullopt;
    const auto own = signal.substr(dot + 1);
    const bool word = std::ranges::all_of(own, [](unsigned char c) { return std::isalnum(c) || c == '_'; });
    if (own.empty() || (!word && !names_of_expression(own).one_signal)) return std::nullopt;
    return std::pair{*plot, own};
}

// A signal of wrdata or write for the output of the current plot
static std::string signal_for_file(const ControlBindings& bindings, const std::string& signal) {
    const auto& plot = *bindings.current;
    const bool variables_only = !plot.kind;
    if (const auto quantity = bindings.chosen_quantity(plot.name, bindings.with_node_names(signal, true))) {
        const auto value = bindings.value_of_signal(signal);
        if (value.waveform) {
            auto typed = variables_only ? bindings.with_scale(value, plot.name) : *value.waveform;
            typed.title = bindings.with_node_names(signal, true);
            typed.quantity = *quantity;
            return bindings.reference(bindings.with_chosen_scale(std::make_shared<ComputedWaveform>(std::move(typed))));
        }
    }
    // A result with a name of its own is there for the program too
    if (!bindings.scales.contains(plot.name) && ControlBindings::has_names(plot) && !bindings.has_value(plot, signal, true) && bindings.result().named()->find(signal)) return signal;
    const auto column = bindings.column(signal, plot.kind);
    if (column.number && !variables_only && bindings.result().points() > 1) throw std::runtime_error("it is one number, which print writes");
    if (column.number) {
        ComputedWaveform point{signal, {column.number->value}, column.number->complex};
        if (variables_only) point.scale = std::make_shared<WaveformScale>(WaveformScale{"", "index", "Index", {0.0}});
        return bindings.reference(std::make_shared<ComputedWaveform>(std::move(point)));
    }
    return column.own ? bindings.reference(column.own) : column.signal;
}

// wrdata <file> <signal> ... and write [<file>] [<signal> ...]: signals of the
// analysis before it, or of that of setplot, in a file that the program writes
// after that analysis. write also takes those of other plots, tran1.v(b), each
// plot after its analysis, and without signals all of the current one.
static void request_data_file(ControlBindings& bindings, const ControlCommand& cmd) {
    using Form = DataFileRequest::Form;
    const bool raw = cmd.type == ControlCommandType::WRITE;
    const char* command = raw ? "write" : "wrdata";
    if (!raw && cmd.args.size() < 2) {
        spdlog::warn("wrdata takes the name of a file and signals: {}", cmd.raw_command);
        return;
    }
    if (!bindings.current) {
        spdlog::warn("{}: there is no analysis to write from; not written", cmd.raw_command);
        return;
    }
    DataFileRequest file = bindings.file_format;
    file.form = raw ? Form::RAW : Form::TABLE;
    file.path = cmd.args.empty() ? "rawspice.raw" : cmd.args.front();
    if (cmd.args.size() > 1) file.signals.assign(cmd.args.begin() + 1, cmd.args.end());
    else file.signals = {"all"};
    if (!bindings.expand_file_name(file.path) || !bindings.expand_arguments(file.signals)) return;

    // The signals by their plots, as the command names them first
    std::vector<std::pair<ControlBindings::Plot, std::vector<std::string>>> parts;
    for (const auto& signal : file.signals) {
        const auto of_plot = raw ? signal_of_plot(bindings, signal) : std::nullopt;
        auto [plot, own] = of_plot ? *of_plot : std::pair{*bindings.current, signal};
        if (const auto* with = bindings.plot_with_names_of(plot, own)) plot = *with;
        auto part = std::ranges::find(parts, plot.name, [](const auto& known) { return known.first.name; });
        if (part == parts.end()) part = parts.insert(parts.end(), {plot, {}});
        part->second.push_back(own);
    }
    if (!raw && parts.size() > 1) {
        spdlog::warn("wrdata {} is not written: {} is of {} and {} of {}: write them in files of their own", file.path,
                     parts[0].second.front(), parts[0].first.name, parts[1].second.front(), parts[1].first.name);
        return;
    }

    const ControlBindings::CurrentPlot restore{bindings.current};
    for (auto& [plot, signals] : parts) {
        bindings.current = plot;
        bindings.write_out_all(signals);
        for (auto& signal : signals) {
            try {
                signal = signal_for_file(bindings, signal);
            } catch (const std::runtime_error& e) {
                spdlog::warn("{} {} is not written: {}: {}", command, file.path, signal, e.what());
                return;
            }
        }
    }

    file.file = bindings.file_number(file.path, file.append);
    for (auto& [plot, signals] : parts) {
        auto& written = bindings.plots_of_files[std::filesystem::path(file.path).lexically_normal()];
        if (!std::ranges::contains(written, plot.name)) written.push_back(plot.name);
        auto& request = bindings.request_for_files(plot);
        file.plot_name = plot.kind ? plot.type : bindings.type_of(plot);
        file.plot_title = plot.kind ? plot.title : bindings.title_of(plot);
        file.of_variables = !plot.kind;
        file.part = plot.part;
        while (!signals.empty()) {
            // The signals of one plot of a raw file have the same points: each scale of
            // setplot new has one there, as in ngspice-47 (run 2026-12-27)
            const auto scale = [&](const std::string& signal) { return solvers::computed_waveform(request.waveforms, signal)->scale; };
            const auto others = raw && !plot.kind ? std::ranges::stable_partition(signals, [&, first = scale(signals.front())](const auto& signal) {
                return *scale(signal) == *first;
            }).begin() : signals.end();
            file.signals.assign(signals.begin(), others);
            signals.erase(signals.begin(), others);
            request.data_files.push_back(file);
        }
    }
}

// wrs2p [<file>]: the S-parameters of the sp before it, between two ports, in a Touchstone file
static void request_touchstone_file(ControlBindings& bindings, const ControlCommand& cmd) {
    auto args = cmd.args;
    if (!bindings.expand_arguments(args)) return;
    DataFileRequest file{.form = DataFileRequest::Form::TOUCHSTONE, .path = args.empty() ? "s_param.s2p" : args.front()};
    if (!bindings.expand_file_name(file.path)) return;
    const auto& current = bindings.current;
    if (!current || current->kind != AnalysisRequest::Kind::SP) {
        spdlog::warn("{}: it takes the results of sp, and {}; not written", cmd.raw_command,
                     current ? "the current plot is " + current->name : "there is no analysis before it");
        return;
    }
    const auto ports = bindings.result().netlist().config->sparam.ports.size();
    if (ports != 2) {
        spdlog::warn("{}: it takes two ports, and the netlist has {}: --touchstone writes a file of any number; not written", cmd.raw_command, ports);
        return;
    }
    file.file = bindings.file_number(file.path, false);
    bindings.request_of(*current).data_files.push_back(std::move(file));
}

// The name of a plot of load before its number, by the first of these words that its kind holds,
// as ngspice-47 has it (run 2026-12-27): op of DC Operating Point. psd is here only.
static std::string word_of_plot(const std::string& type) {
    static constexpr std::pair<std::string_view, std::string_view> kWords[] = {
        {"transient", "tran"}, {"op", "op"},       {"function", "tf"},    {"d.c.", "dc"},     {"dc", "dc"},     {"transfer", "dc"},
        {"a.c.", "ac"},        {"ac", "ac"},       {"pz", "pz"},          {"pole-zero", "pz"}, {"disto", "disto"}, {"dist", "dist"},
        {"noise", "noise"},    {"sens", "sens"},   {"s.p.", "sp"},        {"sp", "sp"},       {"harm", "harm"}, {"periodic", "pss"},
        {"psd", "sp"},
    };
    const auto kind = util::to_lower_copy(type);
    const auto found = std::ranges::find_if(kWords, [&](const auto& entry) { return kind.contains(entry.first); });
    return found == std::end(kWords) ? "unknown" : std::string(found->second);
}

// What a plot of a raw file gives the commands
static solvers::NamedResults results_of(const output::RawPlot& plot) {
    solvers::NamedResults results{.scale = "op", .frequencies = {}, .signals = {}, .of_file = true};
    auto first = plot.variables.begin();
    if (plot.has_scale()) {
        // v(v-sweep) and i(i-sweep) are v-sweep and i-sweep of dc
        results.scale = util::to_lower_copy(first->name);
        if (results.scale.ends_with("-sweep)")) results.scale = results.scale.substr(2, results.scale.size() - 3);
        std::ranges::transform(first->values, std::back_inserter(results.frequencies), [](const Complex& x) { return x.real(); });
        ++first;
    }
    for (; first != plot.variables.end(); ++first) {
        results.signals.push_back(std::make_shared<ComputedWaveform>(ComputedWaveform{first->name, first->values, plot.complex, {}, first->quantity}));
    }
    return results;
}

// load <file> ...: each plot of a raw file becomes one here, and the last is the current one. The
// program writes the files of this run behind all commands, so that they cannot be read here.
static void load_files(ControlBindings& bindings, const ControlCommand& cmd) {
    auto args = cmd.args;
    if (!bindings.expand_arguments(args)) return;
    if (args.empty()) spdlog::warn("load takes raw files, as in load ref.raw");
    for (auto& path : args) {
        if (!bindings.expand_file_name(path)) return;
        const auto place = std::filesystem::path(path).lexically_normal();
        if (const auto own = bindings.plots_of_files.find(place); own != bindings.plots_of_files.end()) {
            spdlog::warn("load {}: this run writes the file, behind all commands: its signals are those of {}, as in setplot {}; left out", path,
                         fmt::join(own->second, " and "), own->second.back());
            continue;
        }
        std::vector<output::RawPlot> plots;
        try {
            plots = output::read_raw_plots(path);
        } catch (const std::runtime_error& e) {
            spdlog::warn("load {}: {}; left out", path, e.what());
            continue;
        }
        for (const auto& plot : plots) {
            auto results = results_of(plot);
            const bool known = results.scale == "time" || results.scale == "frequency" || results.scale.ends_with("-sweep");
            const auto scale = util::to_upper_copy(results.scale);
            bindings.add_loaded_plot(word_of_plot(plot.name), std::move(results), plot.name, plot.title);
            const auto& name = bindings.current->name;
            if (plot.has_scale() && !known) bindings.quantities[name][scale] = plot.variables.front().quantity;
            bindings.write(fmt::format("load {}: {} is {}, {} point{}\n", path, name, plot.name, plot.points(), plot.points() == 1 ? "" : "s"));
        }
    }
}

// A table of waveforms with the same scale of their own, v(b)[2,4] v(a)[2,4]
static std::string own_table(const std::string& heading, const std::vector<std::shared_ptr<const ComputedWaveform>>& columns) {
    const auto& scale = *columns.front()->scale;
    std::string text = fmt::format("\n=== {} ===\n{}", heading, scale.title);
    if (!scale.outer.empty()) text += "\t" + scale.outer_title;
    for (const auto& column : columns) {
        text += column->complex ? fmt::format("\t{0}_real\t{0}_imag", column->title) : "\t" + column->title;
    }
    for (std::size_t k = 0; k < scale.x.size(); ++k) {
        text += fmt::format("\n{:g}", scale.x[k]);
        if (!scale.outer.empty()) text += fmt::format("\t{:g}", scale.outer[k]);
        for (const auto& column : columns) {
            text += fmt::format("\t{:g}", column->values[k].real());
            if (column->complex) text += fmt::format("\t{:g}", column->values[k].imag());
        }
    }
    return text + "\n";
}

// The tables of waveforms with scales of their own, one for each scale. `every_plot`: one
// with all points of a plot has the name of its analysis, and not that of a spectrum only.
static std::string own_tables(const ControlBindings& bindings, std::vector<std::shared_ptr<const ComputedWaveform>> own, bool every_plot) {
    std::string text;
    while (!own.empty()) {
        const auto scale = own.front()->scale;
        const auto others = std::ranges::stable_partition(own, [&](const auto& column) { return *column->scale == *scale; }).begin();
        const auto* plot = bindings.plot_named(scale->plot);
        const bool named = plot && scale->whole &&
                           (every_plot || ControlBindings::has_names(*plot) || plot->kind == AnalysisRequest::Kind::DISTO ||
                            bindings.scales.contains(plot->name));
        const std::string heading = scale->plot.empty() ? "Values by Index" : plot && !plot->kind ? bindings.title_of(*plot)
                                  : named ? bindings.type_of(*plot) : "Selected Points";
        text += own_table(heading, {own.begin(), others});
        own.erase(own.begin(), others);
    }
    return text;
}

// print line, print col and print > file: the values of the signals here, as lines
// x = 3 and p = ( 1 2 3 ), or in tables. As usual only the numbers have lines.
enum class PrintLayout { USUAL, LINES, COLUMNS };
static std::string printed_values(const ControlBindings& bindings, const std::vector<std::string>& given, PrintLayout layout) {
    // all and tran1.all: every signal of the analysis
    std::vector<std::string> signals;
    for (const auto& signal : given) {
        const auto dot = signal.find('.');
        const std::string prefix = dot == std::string::npos ? "" : signal.substr(0, dot + 1);
        const auto* plot = prefix.empty() ? (bindings.current ? &*bindings.current : nullptr) : bindings.plot_named(signal.substr(0, dot));
        if (!plot || !util::equals_icase(signal.substr(prefix.size()), "all")) {
            signals.push_back(signal);
            continue;
        }
        const auto& result = bindings.result_of(*plot);
        const auto every = result.named() ? result.named()->names() : solvers::every_signal(*result.netlist().circuit);
        for (const auto& name : every) signals.push_back(prefix + name);
    }
    std::string lines;
    std::vector<std::shared_ptr<const ComputedWaveform>> own;
    for (const auto& signal : signals) {
        try {
            const auto value = bindings.value_of_signal(signal);
            if (value.number && layout != PrintLayout::COLUMNS) {
                lines += fmt::format("{} = {}\n", signal, printed(*value.number, "{:g}"));
                continue;
            }
            auto waveform = value.number ? ComputedWaveform{"", {value.number->value}, value.number->complex,
                                                            std::make_shared<WaveformScale>(WaveformScale{"", "index", "Index", {0.0}})}
                                         : *value.waveform;
            waveform.title = signal;
            if (layout == PrintLayout::LINES) {
                lines += signal + " = (";
                for (const auto& x : waveform.values) lines += " " + printed({x, waveform.complex}, "{:g}");
                lines += " )\n";
                continue;
            }
            if (!waveform.scale) waveform.scale = std::make_shared<WaveformScale>(bindings.result_named(value.plot).scale());
            own.push_back(std::make_shared<ComputedWaveform>(std::move(waveform)));
        } catch (const std::runtime_error& e) {
            spdlog::warn("print {}: {}; left out", signal, e.what());
        }
    }
    return lines + own_tables(bindings, std::move(own), true);
}

// print [<analysis>] <signal> ...: the signals go to the .PRINT table of the
// analysis named first (print ac v(out)), else of the last analysis command
// before it, or of that of setplot, else of every analysis. What is one number,
// v(b)[3], x or t50, is a line of its own behind the output of the analysis, and
// ranges and rows, v(b)[2,4] and vector(5), have tables there, one for each scale.
static void print_signals(ControlBindings& bindings, const ControlCommand& cmd) {
    using Kind = AnalysisRequest::Kind;
    static const std::map<std::string, Kind> kTables = {
        {"op", Kind::OP}, {"dc", Kind::DC}, {"tran", Kind::TRAN}, {"ac", Kind::AC}, {"disto", Kind::DISTO}};
    auto args = cmd.args;
    if (args.empty() || !bindings.expand_arguments(args)) return;
    auto layout = PrintLayout::USUAL;
    if (args.size() > 1 && (util::equals_icase(args.front(), "line") || util::equals_icase(args.front(), "col"))) {
        layout = util::equals_icase(args.front(), "line") ? PrintLayout::LINES : PrintLayout::COLUMNS;
        args.erase(args.begin());
    }
    std::string analysis = bindings.last_analysis;
    const auto named = kTables.find(util::to_lower_copy(args.front()));

    // Of a named analysis the last result is the current one for this command
    const ControlBindings::CurrentPlot restore{bindings.current};
    if (named != kTables.end()) {
        analysis = named->first;
        if (!bindings.current || bindings.current->kind != named->second) {
            const auto plot = std::ranges::find(bindings.plots.rbegin(), bindings.plots.rend(), named->second, &ControlBindings::Plot::kind);
            bindings.current = plot == bindings.plots.rend() ? std::nullopt : std::optional(*plot);
        }
    }
    const auto& current = bindings.current;
    const auto kind = current ? current->kind : std::nullopt;
    const auto table = std::ranges::find_if(kTables, [&](const auto& one) { return one.second == kind; });
    const bool on_current = current && table != kTables.end();

    const auto list_of = [](SimulationConfig::Output& output, Kind of) -> std::vector<std::string>& {
        return of == Kind::OP ? output.print_op_signals : of == Kind::DC ? output.print_dc_signals
             : of == Kind::TRAN ? output.print_tran_signals : of == Kind::AC ? output.print_ac_signals : output.print_disto_signals;
    };
    const auto to_current = [&](const std::string& signal) {
        auto& config = bindings.readings[current->reading]->config;
        auto& signals = list_of(config.output, *kind);
        if (kind == Kind::DISTO) {
            // Behind each of its plots: one table has all products
            const auto known = solvers::commands_of(config.control_sweeps.disto, bindings.request_of(*current).index,
                                                    &ControlWaveformSweep<SimulationConfig::Distortion>::first_print, signals);
            if (std::ranges::any_of(known, [&](const auto& before) { return util::equals_icase(before, signal); })) return;
        }
        signals.push_back(signal);
        bindings.give_signals(signals, signals.size() - 1);
    };
    std::vector<std::shared_ptr<const ComputedWaveform>> own;
    std::shared_ptr<const WaveformScale> whole;  // of a spectrum, whose waveforms have none
    auto signals = expression_arguments(args, named != kTables.end() ? 1 : 0);
    bindings.write_out_all(signals);
    if (cmd.output_file || layout != PrintLayout::USUAL) {
        try {
            bindings.write(printed_values(bindings, signals, layout), &cmd);
        } catch (const std::runtime_error& e) {
            spdlog::warn("{}: {}; left out", cmd.raw_command, e.what());
        }
        return;
    }
    for (const auto& signal : signals) {
        // tran1.all as behind setplot tran1
        if (const auto dot = signal.find('.'); dot != std::string::npos && util::equals_icase(signal.substr(dot), ".all")) {
            if (const auto* plot = bindings.plot_named(signal.substr(0, dot))) {
                const auto before = std::pair{bindings.last_analysis, bindings.measured};
                const ControlBindings::CurrentPlot back{bindings.current};
                bindings.take_plot(*plot);
                print_signals(bindings, {.type = ControlCommandType::PRINT, .raw_command = "print all", .args = {"all"}});
                std::tie(bindings.last_analysis, bindings.measured) = before;
                continue;
            }
        }
        try {
            const auto column = bindings.column(signal, kind);
            if (const auto& number = column.number) {
                bindings.write(fmt::format("{} = {}\n", signal, printed(*number, "{:g}")));
            } else if (column.own && column.own->scale) {
                own.push_back(column.own);
            } else if (column.own) {
                if (!whole) whole = std::make_shared<WaveformScale>(bindings.result().scale());
                auto scaled = std::make_shared<ComputedWaveform>(*column.own);
                scaled->scale = whole;
                own.push_back(std::move(scaled));
            } else if (on_current && (column.reference || analysis == table->first)) {
                to_current(column.signal);
            } else {
                for (const auto& [name, of] : kTables) {
                    if (analysis.empty() || analysis == name) list_of(bindings.with_results().config.output, of).push_back(column.signal);
                }
            }
        } catch (const std::runtime_error& e) {
            spdlog::warn("print {}: {}; left out", signal, e.what());
        }
    }
    bindings.write(own_tables(bindings, std::move(own), false));
}

// display [<signal> ...]: the signals of the current plot and the variables on it, or those
// named, each with its kind and its number of points, in the form of ngspice-47 (run 2026-12-27)
static void display(ControlBindings& bindings, const ControlCommand& cmd) {
    auto args = cmd.args;
    if (!bindings.expand_arguments(args)) return;
    std::string text;
    const auto chosen = bindings.scales.find(bindings.current ? bindings.current->name : "");
    const auto line = [&](const std::string& name, const std::string& given, bool complex, std::size_t points, bool own_scale = false) {
        const bool scale = chosen == bindings.scales.end() ? own_scale : util::equals_icase(chosen->second->name, name);
        const auto quantity = bindings.current ? bindings.chosen_quantity(bindings.current->name, name).value_or(given) : given;
        text += fmt::format("    {:<20}: {}, {}, {} long{}\n", name, quantity, complex ? "complex" : "real", points, scale ? " [default scale]" : "");
    };
    const auto quantity = [](const std::string& name) {
        const auto dot = name.find('.');
        const bool of_plot = dot != std::string::npos && name.find('(') > dot;  // tran1.time
        const auto key = util::to_lower_copy(of_plot ? name.substr(dot + 1) : name);
        if (key == "time" || key == "frequency" || key == "temp-sweep" || key == "res-sweep") return key;
        if (key == "v-sweep" || (key.starts_with("v") && names_of_expression(name).one_signal)) return std::string("voltage");
        if (key == "i-sweep" || (key.starts_with("i") && names_of_expression(name).one_signal)) return std::string("current");
        return std::string("notype");
    };
    const auto variable = [&](const std::string& name) {
        try {
            const auto value = bindings.value_of_signal(name);
            line(name, quantity(name), value.number ? value.number->complex : value.waveform->complex,
                 value.number ? 1 : value.waveform->values.size());
        } catch (const std::runtime_error& e) {
            spdlog::warn("display {}: {}", name, e.what());
        }
    };
    if (!args.empty() && !(args.size() == 1 && util::equals_icase(args.front(), "all"))) {
        bindings.write_out_all(args);
        for (const auto& name : args) variable(name);
        bindings.write(text, &cmd);
        return;
    }

    const auto& current = bindings.current;
    if (current && current->kind) {
        const auto& result = bindings.result();
        const auto* named = result.named();
        if (const auto scale = result.own_scale(); *current->kind != AnalysisRequest::Kind::OP && !(named && named->frequencies.empty())) {
            line(scale.name, quantity(scale.name), false, result.points(), true);
        }
        const auto signals = !current->signals.empty() ? current->signals : named ? named->names() : solvers::every_signal(*result.netlist().circuit);
        for (const auto& name : signals) {
            const auto known = named ? named->find(name) : nullptr;
            line(name, known && !known->quantity.empty() ? known->quantity : quantity(name), known ? known->complex : result.gives_waveforms(),
                 result.points());
        }
    }
    for (const auto& name : bindings.variables_of(current ? current->name : ControlBindings::kConstants)) variable(name);
    if (!current) {
        for (const auto& [name, value] : ControlBindings::kConstantValues) {
            if (!bindings.is_constant(name)) line(util::to_lower_copy(name), "notype", false, 1);
        }
    }
    const auto heading = fmt::format("Here are the vectors currently active:\nTitle: {}\nName: {} ({})\n",
                                     current ? bindings.title_of(*current) : "Constant values",
                                     current ? current->name : ControlBindings::kConstants, current ? bindings.type_of(*current) : "constants");
    bindings.write(text.empty() ? "There are no vectors currently active.\n" : heading + text, &cmd);
}

// meas <analysis> <name> <function> <signal> ...: a waveform of let stands where
// a signal does, as p, p=0.5 or v(b)=p; the measure reads it by its reference, which
// is one of the plot that is measured, whichever is the current one.
// Nothing when the measure cannot be read.
static std::optional<std::vector<std::string>> measured_waveforms(ControlBindings& bindings, std::vector<std::string> args,
                                                                  const ControlBindings::Plot& plot) {
    static const std::set<std::string> kKeywords = {"AT", "FROM", "TO", "TD", "VAL", "RISE", "FALL", "CROSS", "WHEN", "FIND", "TRIG",
                                                    "TARG", "PARAM", "GOAL", "MINVAL", "WEIGHT", "TARGET", "DEFAULT"};
    const ControlBindings::CurrentPlot restore{bindings.current};
    bindings.current = plot;
    std::string complex, own;
    const auto names_node = [&](const std::string& word) {
        return !word.empty() && !std::isdigit(static_cast<unsigned char>(word.front())) &&
               word.find_first_of("()[]{}'\"+-*/^") == std::string::npos && bindings.has_node(plot, word);
    };
    // f(v(b)) of define, and vp(b) in degrees: the measure takes the values from here
    const auto computed = [&](const std::string& word) {
        const auto text = bindings.functions.written_out(word);
        return text != word || (bindings.functions.degrees && word.contains('(')) ? bindings.column(word, plot.kind).signal : std::string();
    };
    // S_2_1 of sp, vm(b) of fft and expressions of them: a number stays. As in AC, a
    // signal alone is its real part, and a complex variable is refused
    const auto read_named = [&](std::string& word) {
        static const std::set<std::string> kNoSignals = {"LAST", "MAX", "MIN", "PP", "AVG", "RMS", "INTEG", "INTEGRAL", "MAX_AT", "MIN_AT"};
        const auto key = util::to_upper_copy(word);
        if (word.empty() || std::string_view("'{").contains(word.front()) || kKeywords.contains(key) || kNoSignals.contains(key)) return;
        const auto value = bindings.value_of_signal(util::par_expression(word).value_or(word));
        if (value.number) return;
        if (value.waveform->scale || value.plot != plot.name) own = word;
        const bool signal = names_of_expression(word).one_signal || bindings.result().named()->find(word);
        if (value.waveform->complex && !signal) complex = word;
        auto real = std::make_shared<ComputedWaveform>(*value.waveform);
        real->title = word;
        real->complex = false;
        word = bindings.reference(std::move(real));
    };
    const auto read = [&](std::string& word) {
        if (ControlBindings::has_names(plot) || bindings.scales.contains(plot.name)) return read_named(word);
        if (const auto signal = computed(word); !signal.empty()) {
            word = signal;
            return;
        }
        const auto key = util::to_upper_copy(word);
        auto waveform = kKeywords.contains(key) ? nullptr : bindings.waveform_variable(key, plot.name);
        const auto constant = bindings.constant_waveforms.find(key);
        if (!waveform && !kKeywords.contains(key) && constant != bindings.constant_waveforms.end()) waveform = constant->second;
        if (!waveform && bindings.complex_numbers.contains(key)) complex = word;
        if (!waveform && !kKeywords.contains(key) && names_node(word)) word = "v(" + word + ")";
        if (!waveform) return;
        if (waveform->scale && !waveform->scale->is_that_of(plot.name)) own = word;
        if (waveform->complex) complex = word;
        word = bindings.reference(waveform);
    };
    for (std::size_t k = 3; k < args.size(); ++k) {
        const auto equal = args[k].find('=');
        std::string left = args[k].substr(0, equal), right = equal == std::string::npos ? "" : args[k].substr(equal + 1);
        const bool assigns = kKeywords.contains(util::to_upper_copy(left));
        read(left);
        if (!assigns) read(right);
        args[k] = left + (equal == std::string::npos ? "" : "=" + right);
    }
    if (!own.empty()) {
        spdlog::warn("meas {}: {} has points of its own, and a measure takes those of {}; left out", args[1], own, plot.name);
        return std::nullopt;
    }
    if (complex.empty()) return args;
    spdlog::warn("meas {}: {} is complex{}, and a measure takes real numbers: let x=mag({}) or db({}) before it; left out",
                 args[1], complex, bindings.result_of(plot).place_of_complex(), complex, complex);
    return std::nullopt;
}

// The words of a command behind its name. Quotes keep their blanks, and are taken away.
static std::vector<std::string> words_with_quotes(const std::string& command) {
    std::vector<std::string> words;
    char quote = '\0';
    bool inside = false;
    for (const char c : command) {
        if (quote ? c == quote : c == '"' || c == '\'') {
            quote = quote ? '\0' : c;
            if (!inside) words.emplace_back();
            inside = true;
        } else if (!quote && std::isspace(static_cast<unsigned char>(c))) {
            inside = false;
        } else {
            if (!inside) words.emplace_back();
            inside = true;
            words.back() += c;
        }
    }
    words.erase(words.begin());
    return words;
}

// echo [-n] <text>: a line of the output, -n without its end. As in ngspice-47
// (run 2026-12-26), one blank stands between two words, quotes keep their
// blanks, and quotes and braces are not written: out_{$r}.txt.
static void echo(ControlBindings& bindings, const ControlCommand& cmd) {
    auto command = cmd.raw_command;
    take_output_file(command);
    auto words = words_with_quotes(command);
    const bool open = !words.empty() && words.front() == "-n";
    if (open) words.erase(words.begin());
    std::erase_if(words, [&](std::string& word) {
        const bool written = !word.empty();
        bindings.expand(word, true);
        return written && word.empty();  // a name without a value
    });
    for (auto& word : words) std::erase_if(word, [](char c) { return c == '{' || c == '}'; });
    bindings.write(fmt::format("{}{}", fmt::join(words, " "), open ? "" : "\n"), &cmd);
}

// strcmp <variable> <text> <text>: $variable is 0 when they are the same, -1 when the
// first stands before the second, and 1 behind it. ngspice-47 gives the difference
// of the first letters that differ (run 2026-12-27).
static void compare_texts(ControlBindings& bindings, const ControlCommand& cmd) {
    const auto words = words_with_quotes(cmd.raw_command);
    if (words.size() != 3) {
        spdlog::warn("{}: strcmp takes the name of a variable and two texts; left out", cmd.raw_command);
        return;
    }
    std::string left = words[1], right = words[2];
    if (!bindings.expand(left) || !bindings.expand(right)) return;
    for (auto* text : {&left, &right}) std::erase_if(*text, [](char c) { return c == '{' || c == '}'; });
    const int order = left.compare(right);
    bindings.words.insert_or_assign(util::to_upper_copy(words[0]), ControlWords(order < 0 ? "-1" : order > 0 ? "1" : "0"));
}

// compose <variable> values <value> ..., or with the parameters of CommandFunctions::compose
static void compose(ControlBindings& bindings, const ControlCommand& cmd) {
    try {
        auto args = cmd.args;
        if (args.size() < 2) throw std::runtime_error("expected compose <variable> values <value> ... or <parameter>=<value> ...");
        if (!bindings.expand_arguments(args)) return;
        const auto number = [&](std::string text) {
            if (text.size() > 1 && text.front() == '{' && text.back() == '}') text = text.substr(1, text.size() - 2);
            const auto value = bindings.evaluate_any(text);
            if (!value.number) throw std::runtime_error(fmt::format("{} is a waveform, and one number is needed", text));
            return *value.number;
        };
        auto row = std::make_shared<ComputedWaveform>(ComputedWaveform{args.front(), {}});
        if (util::equals_icase(args[1], "values")) {
            if (args.size() < 3) throw std::runtime_error("values needs a number behind it");
            for (std::size_t k = 2; k < args.size(); ++k) {
                const auto value = number(args[k]);
                row->values.push_back(value.value);
                row->complex = row->complex || value.complex;
            }
        } else {
            std::map<std::string, Real> parameters;
            for (const auto& setting : read_settings(fmt::format("{}", fmt::join(args.begin() + 1, args.end(), " ")))) {
                if (!setting.value) throw std::runtime_error(fmt::format("{} has no value", setting.name));
                const auto value = number(*setting.value);
                if (value.complex) throw std::runtime_error(fmt::format("{} is complex", setting.name));
                parameters[util::to_lower_copy(setting.name)] = value.value.real();
            }
            for (const Real x : bindings.functions.compose(parameters)) row->values.emplace_back(x);
        }
        if (row->values.size() == 1) {
            bindings.assign_number(args.front(), {row->values.front(), row->complex});
            return;
        }
        WaveformScale numbers{"", "index", "Index", std::vector<Real>(row->values.size())};
        std::iota(numbers.x.begin(), numbers.x.end(), 0.0);
        row->scale = std::make_shared<WaveformScale>(std::move(numbers));
        bindings.assign_waveform(args.front(), {{}, std::move(row), ""});
    } catch (const std::runtime_error& e) {
        spdlog::warn("{}: {}; left out", cmd.raw_command, e.what());
    }
}
// save <signal> ...: the files of the analyses from here on have these signals and
// those of .SAVE, up to the next reset, as in ngspice-47 (run 2026-12-27). The
// other results are there for the commands.
static void save_signals(ControlBindings& bindings, const ControlCommand& cmd) {
    auto args = cmd.args;
    if (!bindings.expand_arguments(args)) return;
    if (args.empty()) spdlog::warn("save takes signals, all or none");
    else bindings.save(waveform_arguments(args, 0));
}

// Whether fft, psd, spec and fourier have the transient that they take, of tran or of load
static bool on_transient(const ControlBindings& bindings, const std::string& command) {
    const auto& current = bindings.current;
    if (current && bindings.is_scale(*current, "time")) return true;
    spdlog::warn("{}: it takes the results of a transient, and {}; left out", command,
                 current ? "the current plot is " + current->name : "there is no analysis before it");
    return false;
}

// That of linearize
static const solvers::TransientResult* current_transient(const ControlBindings& bindings, const std::string& command) {
    if (!on_transient(bindings, command)) return nullptr;
    const auto* transient = std::get_if<solvers::TransientResult>(&bindings.result().analysis().values);
    if (!transient) {
        spdlog::warn("{}: {} is of a file, and linearize takes a transient of the netlist: write linearize before the write of the file; left out",
                     command, bindings.current->name);
    }
    return transient;
}

// setscale [<signal>]: the values of a signal or variable of the current plot stand in place of
// its time, frequency or swept value, in print, wrdata, write, meas, deriv() and
// integ(), as in ngspice-47 (run 2026-12-27). Its own scale by its name takes it back.
static void set_scale(ControlBindings& bindings, const ControlCommand& cmd) {
    auto args = cmd.args;
    if (!bindings.expand_arguments(args)) return;
    const auto signals = expression_arguments(args, 0);
    try {
        if (!bindings.current) throw std::runtime_error("there is no plot before it");
        if (signals.size() > 1) throw std::runtime_error("it takes one signal");
        const auto plot = *bindings.current;
        const auto* result = plot.kind ? &bindings.result() : nullptr;
        if (signals.empty()) {
            const auto chosen = bindings.scales.find(plot.name);
            const std::string name = chosen != bindings.scales.end() ? chosen->second->name : result ? result->own_scale().name : "";
            bindings.write(name.empty() ? fmt::format("Each variable of {} has its own scale\n", plot.name)
                                        : fmt::format("The scale of {} is {}\n", plot.name, name));
            return;
        }
        if (result && util::equals_icase(signals.front(), result->own_scale().name)) return bindings.choose_scale(plot, nullptr);
        const auto value = bindings.value_of_signal(signals.front());
        if (value.number) throw std::runtime_error(fmt::format("{} is one number", signals.front()));
        if (value.waveform->complex) {
            throw std::runtime_error(fmt::format("{0} is complex, and a scale has real numbers: let x=mag({0}) before it", signals.front()));
        }
        if (result && value.waveform->values.size() != result->points()) {
            throw std::runtime_error(fmt::format("{} has {} points, and {} has {}", signals.front(), value.waveform->values.size(), plot.name,
                                                 result->points()));
        }
        const std::string name = bindings.with_node_names(signals.front(), true);
        auto scale = std::make_shared<WaveformScale>(WaveformScale{plot.name, name, name, {}});
        scale->quantity = bindings.chosen_quantity(plot.name, name).value_or("");
        std::ranges::transform(value.waveform->values, std::back_inserter(scale->x), [](const Complex& x) { return x.real(); });
        if (result) {
            const auto own = result->own_scale();
            scale->outer_title = own.outer_title;
            scale->outer = own.outer;
            scale->whole = true;
        }
        bindings.choose_scale(plot, std::move(scale));
    } catch (const std::runtime_error& e) {
        spdlog::warn("{}: {}; left out", cmd.raw_command, e.what());
    }
}

// settype <quantity> <signal> ...: what display and write call the signals of the current plot
static void set_quantity(ControlBindings& bindings, const ControlCommand& cmd) {
    static const std::set<std::string> kQuantities = {
        "notype", "time", "frequency", "voltage", "current", "voltage-density", "current-density", "voltage^2-density", "current^2-density",
        "temperature", "charge", "capacitance", "admittance", "impedance", "power", "phase", "decibel", "s-param", "temp-sweep", "res-sweep",
        "pole", "zero"};
    auto args = cmd.args;
    if (!bindings.expand_arguments(args)) return;
    if (args.size() < 2) {
        spdlog::warn("{}: settype takes a quantity and signals, as in settype power p; left out", cmd.raw_command);
        return;
    }
    const auto quantity = util::to_lower_copy(args.front());
    if (!kQuantities.contains(quantity)) {
        spdlog::warn("{}: no quantity {}: there are {}; left out", cmd.raw_command, args.front(), fmt::join(kQuantities, ", "));
        return;
    }
    auto signals = expression_arguments(args, 1);
    bindings.write_out_all(signals);
    for (const auto& signal : signals) {
        try {
            if (!bindings.current) throw std::runtime_error("there is no plot before it");
            (void)bindings.value_of_signal(signal);
            const auto& plot = bindings.current->name;
            const auto name = bindings.with_node_names(signal, true);
            bindings.quantities[plot][util::to_upper_copy(name)] = quantity;
            if (const auto chosen = bindings.scales.find(plot); chosen != bindings.scales.end() && util::equals_icase(chosen->second->name, name)) {
                auto scale = *chosen->second;
                scale.quantity = quantity;
                bindings.choose_scale(*bindings.current, std::make_shared<WaveformScale>(std::move(scale)));
            }
        } catch (const std::runtime_error& e) {
            spdlog::warn("settype {} {}: {}; left out", args.front(), signal, e.what());
        }
    }
}

// linearize [<signal> ...]: the current transient at even times, from TSTART on
// every TSTEP, or by the variables lin-tstart, lin-tstop and lin-tstep, as a new
// plot. As in ngspice-47 (run 2026-12-27) but for its last point, which may lie
// behind TSTOP there. Its variables are there too.
static void linearize(ControlBindings& bindings, const ControlCommand& cmd) {
    auto args = cmd.args;
    if (!bindings.expand_arguments(args)) return;
    const auto* transient = current_transient(bindings, cmd.raw_command);
    if (!transient) return;
    const auto source = *bindings.current;
    const auto& result = bindings.result();
    const auto& own = bindings.plot_variables[source.name].waveforms;
    std::vector<std::string> signals;
    std::map<std::string, std::shared_ptr<const ComputedWaveform>> variables;  // by their names in upper case
    auto asked = expression_arguments(args, 0);
    bindings.write_out_all(asked);
    for (const auto& name : asked) {
        const auto key = util::to_upper_copy(name);
        const auto signal = bindings.with_node_names(name, true);
        const auto waveform = bindings.waveform_named(key);
        try {
            if (waveform && (!waveform->scale || waveform->scale->is_that_of(source.name))) {
                variables[key] = waveform;
            } else if (waveform) {
                throw std::runtime_error("it has points of its own");
            } else if (!names_of_expression(signal).one_signal && !util::equals_icase(signal, "all")) {
                throw std::runtime_error("it is no signal and no waveform of let");
            } else if (!util::equals_icase(signal, "all")) {
                (void)result.values(signal, 0, 1);
            }
            signals.push_back(signal);
        } catch (const std::runtime_error& e) {
            spdlog::warn("linearize {}: {}; left out", name, e.what());
        }
    }
    if (!asked.empty() && signals.empty()) return;
    const bool every = asked.empty() || std::ranges::any_of(signals, [](const auto& name) { return util::equals_icase(name, "all"); });
    if (every) {
        signals.clear();
        for (const auto& [key, waveform] : own) {
            if (!waveform->scale || waveform->scale->is_that_of(source.name)) variables[key] = waveform;
        }
    }

    auto& sweeps = bindings.readings[source.reading]->config.control_sweeps.tran;
    auto times = sweeps[bindings.request_of(source).index].sweep;
    Real* const grid[] = {&times.start_time, &times.end_time, &times.initial_step};
    for (std::size_t k = 0; k < std::size(grid); ++k) {
        if (const auto value = bindings.scalar_value(std::string(ControlBindings::kGridVariables[k]))) *grid[k] = value->value.real();
    }
    std::optional<solvers::EvenTimes> even;
    try {
        even.emplace(result.own_scale().x, times.start_time, times.end_time, times.initial_step);
    } catch (const std::runtime_error& e) {
        spdlog::warn("{}: {}; left out", cmd.raw_command, e.what());
        return;
    }
    times.end_time = even->times().back();  // for another linearize
    const auto& output = bindings.readings[source.reading]->config;
    sweeps.push_back({times, output.output.print_tran_signals.size(), output.measures.size()});
    bindings.add_derived_plot(source, AnalysisRequest::Kind::TRAN, "tran", sweeps.size() - 1,
                              {ConvergenceStatus::SUCCESS, even->values(*transient)}, std::move(signals));
    for (const auto& [key, waveform] : variables) {
        bindings.plot_variables[bindings.current->name].waveforms[key] = std::make_shared<ComputedWaveform>(
            ComputedWaveform{waveform->title, even->values(waveform->values), waveform->complex});
    }
    bindings.last_analysis = "tran";
    spdlog::info("LINEARIZE: {} has {} points", bindings.current->name, even->times().size());
}

// The waveforms of fft and fourier: signals, variables and expressions of the
// transient, with a value for each of its times
static std::vector<std::shared_ptr<const ComputedWaveform>> transient_waveforms(const ControlBindings& bindings, const std::string& command,
                                                                                std::vector<std::string> signals) {
    bindings.write_out_all(signals);
    const auto points = bindings.result().points();
    std::vector<std::shared_ptr<const ComputedWaveform>> waveforms;
    for (std::size_t k = 0; k < signals.size(); ++k) {
        if (util::equals_icase(signals[k], "all")) {
            const auto every = solvers::every_signal(*bindings.result().netlist().circuit);
            signals.erase(signals.begin() + static_cast<std::ptrdiff_t>(k));
            signals.insert(signals.begin() + static_cast<std::ptrdiff_t>(k), every.begin(), every.end());
        }
        auto signal = bindings.with_node_names(signals[k], true);
        try {
            const auto text = bindings.functions.written_out(signals[k]);
            if (text != signals[k]) signal = signals[k];
            const auto value = evaluate_command(bindings.with_node_names(text, true), bindings.sources());
            if (value.number) throw std::runtime_error("it is one number");
            const auto& scale = value.waveform->scale;
            if ((scale && !scale->is_that_of(bindings.current->name)) || value.waveform->values.size() != points) {
                throw std::runtime_error(fmt::format("it has not the times of {}", bindings.current->name));
            }
            if (value.waveform->complex) throw std::runtime_error("it is complex");
            waveforms.push_back(std::make_shared<ComputedWaveform>(ComputedWaveform{signal, value.waveform->values}));
        } catch (const std::runtime_error& e) {
            spdlog::warn("{} {}: {}; left out", command, signals[k], e.what());
        }
    }
    return waveforms;
}

// The frequencies of spec <start> <stop> <step>, with the limits of ngspice-47 (run 2026-12-27)
static std::vector<Real> frequencies_of_spec(const std::vector<Real>& numbers, Real span, Real step_of_time) {
    constexpr Real kRounding = 1e-6;
    constexpr Real kMostFrequencies = 1e6;
    const Real first = numbers[0], last = numbers[1], step = numbers[2];
    const Real most = 0.5 / step_of_time, least = 1.0 / span;
    if (!(first >= 0.0) || !(last >= first)) throw std::runtime_error(fmt::format("no frequencies rise from {:g} to {:g} Hz", first, last));
    if (!(step >= least * (1.0 - kRounding))) {
        throw std::runtime_error(fmt::format("the time of {:g} s tells frequencies apart that are {:g} Hz apart or more, and not {:g} Hz",
                                             span, least, step));
    }
    if (last > most * (1.0 + kRounding)) {
        throw std::runtime_error(fmt::format("{:g} Hz is above {:g} Hz, half the rate of the points", last, most));
    }
    const Real steps = std::floor((last - first) / step + kRounding);
    if (steps >= kMostFrequencies) throw std::runtime_error(fmt::format("{:g} frequencies are more than {:g}", steps + 1.0, kMostFrequencies));
    std::vector<Real> frequencies;
    for (Real k = 0.0; k <= steps; ++k) frequencies.push_back(first + k * step);
    return frequencies;
}

// fft <signal> ...: the spectra of the current transient, as a new plot. Its times are to be
// even, where ngspice-47 takes any for even ones, without a message.
static void add_spectrum(ControlBindings& bindings, const ControlCommand& cmd) {
    const bool psd = cmd.type == ControlCommandType::PSD, spec = cmd.type == ControlCommandType::SPEC;
    const char* command = psd ? "psd" : spec ? "spec" : "fft";
    auto args = cmd.args;
    if (!bindings.expand_arguments(args)) return;
    // Behind the numbers of the command stand the signals
    std::vector<Real> numbers;
    const std::size_t count = psd ? 1 : spec ? 3 : 0;
    try {
        while (numbers.size() < count && numbers.size() + 1 < args.size()) numbers.push_back(bindings.evaluate(args[numbers.size()]));
    } catch (const std::exception&) {
        numbers.clear();  // a signal
    }
    if (args.empty() || numbers.size() < count) {
        spdlog::warn("{}: {}; left out", cmd.raw_command,
                     psd    ? "psd takes the number of frequencies to average over and signals, as in psd 5 v(b)"
                     : spec ? "spec takes the first and the last frequency, their step and signals, as in spec 0 10k 100 v(b)"
                            : "fft takes signals, as in fft v(b)");
        return;
    }
    if (!on_transient(bindings, cmd.raw_command)) return;
    const auto times = bindings.result().own_scale().x;
    if (!solvers::evenly_spaced(times)) {
        spdlog::warn("{}: the times of {} are not evenly spaced, so that it gives no spectrum: write linearize before it; left out",
                     cmd.raw_command, bindings.current->name);
        return;
    }
    const Real span = times.back() - times.front(), step = span / static_cast<Real>(times.size() - 1);
    solvers::NamedResults spectrum{"frequency", {}, {}};
    if (spec) {
        try {
            spectrum.frequencies = frequencies_of_spec(numbers, span, step);
        } catch (const std::runtime_error& e) {
            spdlog::warn("{}: {}; left out", cmd.raw_command, e.what());
            return;
        }
    } else {
        spectrum.frequencies = solvers::spectrum_frequencies(times.size(), step);
    }
    const auto waveforms = transient_waveforms(bindings, command, expression_arguments(args, count));
    if (waveforms.empty()) return;
    const auto window = bindings.window.factors(times.size());
    std::string powers;
    std::vector<std::string> signals;
    std::map<std::string, std::shared_ptr<const ComputedWaveform>> variables;
    for (const auto& waveform : waveforms) {
        ComputedWaveform values{waveform->title, {}, !psd};
        if (spec) {
            values.values = solvers::amplitudes_at(spectrum.frequencies, waveform->values, step, bindings.window);
        } else {
            values.values = solvers::amplitude_spectrum(waveform->values, window);
        }
        if (psd) {
            const auto density = solvers::power_density(values.values, times.size(), step);
            const Real power = std::accumulate(density.begin(), density.end(), 0.0) * spectrum.frequencies.at(1);
            const bool signal = names_of_expression(waveform->title).one_signal;
            const std::string unit = !signal ? "" : util::to_lower_copy(waveform->title).starts_with("i(") ? "A" : "V";
            powers += fmt::format("psd {}: total power up to {:g} Hz = {:g}{}, its root {:g}{}\n", waveform->title, spectrum.frequencies.back(),
                                  power, unit.empty() ? "" : " " + unit + "^2", std::sqrt(power), unit.empty() ? "" : " " + unit);
            const auto means = solvers::smoothed(density, static_cast<std::size_t>(std::max(numbers.front(), 1.0)));
            values.values.assign(means.begin(), means.end());
            values.quantity = "notype";
        }
        spectrum.signals.push_back(std::make_shared<ComputedWaveform>(std::move(values)));
        signals.push_back(waveform->title);
        const auto names = names_of_expression(waveform->title);
        if (names.names.size() == 1 && names.names.front() == waveform->title) {
            variables[util::to_upper_copy(waveform->title)] = spectrum.signals.back();
        }
    }
    bindings.add_derived_plot(*bindings.current, AnalysisRequest::Kind::SPECTRUM, "sp", 0,
                              {ConvergenceStatus::SUCCESS, std::move(spectrum)}, std::move(signals));
    bindings.plot_variables[bindings.current->name].waveforms = std::move(variables);
    bindings.last_analysis = "spectrum";
    if (psd) bindings.plots.back().type = bindings.current->type = "PSD";
    if (!powers.empty()) bindings.write(powers);
    spdlog::info("{}: {} has {} frequencies, window {}", command, bindings.current->name, bindings.result().points(), bindings.window.name);
}

// fourier <frequency> <signal> ...: the table of .FOUR for the current transient
static void print_fourier(ControlBindings& bindings, const ControlCommand& cmd) {
    auto args = cmd.args;
    if (!bindings.expand_arguments(args)) return;
    if (args.size() < 2) {
        spdlog::warn("{}: fourier takes a frequency and signals, as in fourier 1k v(b)", cmd.raw_command);
        return;
    }
    if (!on_transient(bindings, cmd.raw_command)) return;
    Real frequency = 0.0;
    try {
        frequency = bindings.evaluate(args.front());
    } catch (const std::exception& e) {
        spdlog::warn("{}: {}; left out", cmd.raw_command, e.what());
        return;
    }
    const auto times = bindings.result().own_scale().x;
    for (const auto& waveform : transient_waveforms(bindings, "fourier", expression_arguments(args, 1))) {
        std::vector<Real> values;
        std::ranges::transform(waveform->values, std::back_inserter(values), [](const Complex& value) { return value.real(); });
        const auto result = FourierAnalyzer::analyze(times, values, frequency, waveform->title,
                                                     static_cast<std::uint32_t>(bindings.fourier_lines - 1));
        bindings.write(FourierAnalyzer::table_of(result));
    }
}

// What a command makes of the order of the commands behind it
struct Flow {
    enum class Kind {
        NEXT,      // the next one
        BREAK,     // leaves `count` loops
        CONTINUE,  // the next pass of the loop `count` - 1 loops around this one
        JUMP,      // goes on at the command `count`, a label
        LEAVE      // the end of the block
    };
    Kind kind = Kind::NEXT;
    std::size_t count = 0;
};

// The labels that a goto can reach: those of the blocks around it, each branch of
// an if for itself, from the innermost out, as in ngspice-47 (run 2026-12-27)
class Labels {
public:
    explicit Labels(const std::vector<ControlCommand>& commands) : commands_(commands), around_(commands.size(), kOutside) {
        std::size_t block = kOutside;  // the command that opens it
        for (std::size_t k = 0; k < commands.size(); ++k) {
            const auto type = commands[k].type;
            const bool closes = type == ControlCommandType::END || type == ControlCommandType::ELSE;
            if (closes && block != kOutside) block = around_[block];
            around_[k] = block;
            if (opens_control_block(type) || type == ControlCommandType::ELSE) block = k;
        }
    }

    std::optional<std::size_t> from(std::size_t command, const std::string& name) const {
        for (auto block = around_[command];; block = around_[block]) {
            for (std::size_t k = 0; k < commands_.size(); ++k) {
                if (around_[k] == block && commands_[k].type == ControlCommandType::LABEL && !commands_[k].args.empty() &&
                    util::equals_icase(commands_[k].args.front(), name)) return k;
            }
            if (block == kOutside) return std::nullopt;
        }
    }

    /// The end of the outermost block around a command, or the command outside of blocks
    std::size_t end_of_blocks(std::size_t command) const {
        if (around_[command] == kOutside) return command;
        while (command < commands_.size() && (around_[command] != kOutside || commands_[command].type != ControlCommandType::END)) ++command;
        return command;
    }

private:
    static constexpr std::size_t kOutside = std::numeric_limits<std::size_t>::max();
    const std::vector<ControlCommand>& commands_;
    std::vector<std::size_t> around_;  // the block of each command
};

// The number of loops that break and continue name: the digits that begin the first
// argument, as in ngspice-47, or nothing when it has no effect
static std::optional<std::size_t> loops_to_leave(const ControlCommand& cmd, const char* name) {
    if (cmd.args.empty()) return 1;
    std::size_t levels = 0;
    const auto& token = cmd.args.front();
    if (std::from_chars(token.data(), token.data() + token.size(), levels).ec == std::errc::result_out_of_range) {
        levels = std::numeric_limits<std::size_t>::max();
    }
    if (cmd.args.size() > 1) spdlog::warn("{} ignores arguments after '{}'", name, token);
    if (levels > 0) return levels;
    spdlog::warn("{} with zero levels has no effect", name);
    return std::nullopt;
}

// The passes of a while or dowhile, and the jumps back of a goto
constexpr int kMostPasses = 10000;

// Read selected commands at every nesting depth with the same analysis and variable state.
static Flow execute_commands_range(
    const std::vector<ControlCommand>& commands,
    size_t start, size_t limit, size_t depth,
    ControlBindings& bindings, const Labels& labels, std::map<std::size_t, int>& jumps_back)
{
    // One pass of a loop. Returns whether it goes on; what leaves it is in `leaving`
    Flow leaving;
    auto execute_loop_body = [&](size_t opener, size_t end) {
        for (const auto& [name, value] : bindings.variables) {
            bindings.evaluator().set_variable(name, value);
        }
        leaving = execute_commands_range(commands, opener + 1, end, depth + 1, bindings, labels, jumps_back);
        if (leaving.kind != Flow::Kind::BREAK && leaving.kind != Flow::Kind::CONTINUE) return leaving.kind == Flow::Kind::NEXT;
        if (--leaving.count > 0) return false;
        const bool next = leaving.kind == Flow::Kind::CONTINUE;
        leaving = {};
        return next;
    };

    auto request_analysis = [&](const std::string& directive, const ControlCommand& cmd,
                                const char* print_target = nullptr) {
        auto args = cmd.args;
        if (!bindings.expand_arguments(args)) return;
        const bool measures = directive == ".MEAS";
        auto& netlist = measures ? bindings.with_results() : bindings.now();
        const auto measured = netlist.config.measures.size();
        const auto* plot = measures && !args.empty() ? bindings.plot_to_measure(args.front()) : nullptr;
        const bool own_x = plot && (ControlBindings::has_names(*plot) || bindings.scales.contains(plot->name));
        if (plot) {
            try {
                const auto read = measured_waveforms(bindings, args, *plot);
                if (!read) return;
                args = *read;
                bindings.write_values_of_measures(*plot, args, own_x);
            } catch (const std::runtime_error& e) {
                spdlog::warn("{}: {}; left out", cmd.raw_command, e.what());
                return;
            }
        } else if (measures && !args.empty() && util::equals_icase(args.front(), "sp")) {
            spdlog::warn("{}: there is no sp or fft before it; left out", cmd.raw_command);
            return;
        }
        if (own_x) {
            auto& own = bindings.request_of(*plot).measures;
            const auto before = own.size();
            std::swap(netlist.config.measures, own);
            run_control_analysis(directive, args, {cmd.line_number, netlist.source}, netlist.evaluator, netlist.config, *netlist.circuit, netlist.alterations);
            std::swap(netlist.config.measures, own);
            if (own.size() > before) {
                const auto chosen = bindings.scales.find(plot->name);
                own.back().over = chosen != bindings.scales.end() ? chosen->second
                                : before > 0 ? own.front().over : std::make_shared<WaveformScale>(bindings.result_of(*plot).own_scale());
                bindings.take_name_of_variable(*plot, own.back().name);
            }
            return;
        }
        if (!run_control_analysis(directive, args, {cmd.line_number, netlist.source}, netlist.evaluator, netlist.config, *netlist.circuit,
                                  netlist.alterations)) return;
        if (plot && netlist.config.measures.size() > measured) {
            const auto name = netlist.config.measures.back().name;
            bindings.give_measures(*plot, measured);
            bindings.take_name_of_variable(*plot, name);
        }
        if (!measures) bindings.begin_plot();
        if (print_target) bindings.last_analysis = print_target;
    };

    size_t next_compound = start;
    size_t i = start;
    // Behind a loop: at its end, or at the label of a goto in it that stands here.
    // Returns whether these commands end too
    const auto leave = [&](size_t end) {
        i = end;
        if (leaving.kind == Flow::Kind::NEXT) return false;
        if (leaving.kind != Flow::Kind::JUMP || leaving.count < start || leaving.count >= limit) return true;
        i = leaving.count;
        leaving = {};
        return false;
    };
    for (; i < limit; ++i) {
        const auto& cmd = commands[i];
        if (depth == 0 && i >= next_compound && opens_control_block(cmd.type)) {
            next_compound = bindings.capture_repeat_counts(commands, i, limit);
        }

        switch (cmd.type) {
            case ControlCommandType::IF: {
                bool selected = false;
                if (cmd.args.empty()) {
                    spdlog::warn("IF command missing condition: {}", cmd.raw_command);
                } else {
                    auto condition = fmt::format("{}", fmt::join(cmd.args, " "));
                    try {
                        selected = bindings.expand(condition) &&
                                   bindings.evaluate(condition) != 0.0;
                        spdlog::info("IF: condition='{}' evaluated to {}", condition, selected);
                    } catch (const std::exception& e) {
                        spdlog::error("IF condition evaluation failed: {}", e.what());
                    }
                }

                if (!selected) {
                    const int target = find_matching_block_end(commands, i, limit, true);
                    if (target != -1) {
                        i = static_cast<size_t>(target);
                    } else {
                        spdlog::error("IF command without matching END: {}", cmd.raw_command);
                    }
                }
                break;
            }

            case ControlCommandType::ELSE: {
                // ELSE command: skip to END (reached when IF condition was true)
                int end_index = find_matching_block_end(commands, i, limit, false);
                if (end_index != -1) {
                    i = static_cast<size_t>(end_index);
                    spdlog::debug("ELSE: Skipping to END at index {}", i);
                } else {
                    spdlog::error("ELSE command without matching END");
                }
                break;
            }

            case ControlCommandType::END: {
                // END command: do nothing (block terminator)
                spdlog::debug("END command reached");
                break;
            }

            case ControlCommandType::ECHO:
                echo(bindings, cmd);
                break;

            case ControlCommandType::LET: {
                // Let command: variable assignment
                // Format: let <var> = <expression>
                if (cmd.args.size() >= 3 && cmd.args[1] == "=") {
                    std::string var_name = cmd.args[0];
                    // v{$run}, p[1] and p[1:2]
                    if (std::string name = var_name.substr(0, var_name.find('[')); name.contains('$')) {
                        const auto written = name.size();
                        if (!bindings.expand(name)) break;
                        var_name.replace(0, written, name);
                    }
                    const auto bracket = var_name.find('[');
                    std::string index = bracket == std::string::npos ? "" : util::trim_copy(var_name.substr(bracket));
                    if (!index.empty() && (index.size() < 3 || index.back() != ']' || !bindings.expand(index))) {
                        spdlog::warn("Invalid LET command syntax: {}", cmd.raw_command);
                        break;
                    }

                    auto expression = fmt::format("{}", fmt::join(cmd.args.begin() + 2, cmd.args.end(), " "));
                    if (!bindings.expand(expression)) break;
                    try {
                        const auto result = bindings.evaluate_any(expression);
                        const ControlBindings::PlotOfName plot(bindings, var_name);
                        if (!index.empty()) {
                            bindings.assign_points(util::trim_copy(var_name.substr(0, var_name.find('['))),
                                                   index.substr(1, index.size() - 2), result);
                            spdlog::info("LET: {} = {}", var_name, expression);
                            break;
                        }
                        if (result.waveform) {
                            bindings.assign_waveform(var_name, result);
                            spdlog::info("LET: {} = {} ({} points)", var_name, expression, result.waveform->values.size());
                            break;
                        }
                        bindings.assign_number(var_name, *result.number);
                        spdlog::info("LET: {} = {} (evaluated: {})", var_name, expression, printed(*result.number, "{}"));
                    } catch (const std::exception& e) {
                        spdlog::error("LET command failed for '{}': {}", var_name, e.what());
                    }
                } else {
                    spdlog::warn("Invalid LET command syntax: {}", cmd.raw_command);
                }
                break;
            }

            case ControlCommandType::PRINT:
                print_signals(bindings, cmd);
                break;

            // The analysis commands mean what their directives mean: dc, ac,
            // disto and tran are read by the parsers of .DC, .AC, .DISTO and .TRAN
            // (run_control_analysis), op asks for the operating point as .OP
            // does. Each is run in its place, with its print and measure
            // commands.
            case ControlCommandType::DC:
                request_analysis(".DC", cmd, "dc");
                break;
            case ControlCommandType::AC:
                request_analysis(".AC", cmd, "ac");
                break;
            case ControlCommandType::TRAN:
                request_analysis(".TRAN", cmd, "tran");
                break;
            case ControlCommandType::OP: {
                auto& config = bindings.now().config;
                config.op_requested = true;
                config.control_sweeps.order.push_back(
                    {AnalysisRequest::Kind::OP, config.output.print_op_signals.size(), 1, bindings.now().alterations.size()});
                bindings.begin_plot();
                bindings.last_analysis = "op";
                break;
            }

            case ControlCommandType::TF:
                request_analysis(".TF", cmd, "tf");
                break;

            case ControlCommandType::NOISE:
                request_analysis(".NOISE", cmd, "noise");
                break;

            case ControlCommandType::DISTO:
                request_analysis(".DISTO", cmd, "disto");
                break;

            case ControlCommandType::PZ:
                request_analysis(".PZ", cmd, "pz");
                break;

            case ControlCommandType::SP:
                request_analysis(".SP", cmd, "sp");
                break;

            case ControlCommandType::SENS:
                request_analysis(".SENS", cmd, "sens");
                break;

            case ControlCommandType::MEAS:
                // meas <analysis> <name> <measure>: read as a .MEASURE line
                request_analysis(".MEAS", cmd);
                break;

            case ControlCommandType::ALTER:
                alter_control_device(cmd.args, bindings);
                break;

            case ControlCommandType::ALTERMOD:
                alter_model(bindings, cmd);
                break;

            case ControlCommandType::ALTERPARAM:
                alter_parameter(bindings, cmd);
                break;

            case ControlCommandType::RESET:
                spdlog::info("RESET: reading the netlist again");
                bindings.reset(cmd.line_number);
                break;

            case ControlCommandType::RUN:
                // The analyses of the netlist's lines, here
                if (auto& netlist = bindings.now(); netlist.lines.run(netlist.config, netlist.alterations.size())) {
                    bindings.begin_plot();
                    bindings.last_analysis.clear();  // print adds to every table
                } else {
                    spdlog::warn("run: the netlist has no analysis line");
                }
                break;

            case ControlCommandType::PLOT:
                spdlog::info("PLOT command recognized (not executed in this phase)");
                break;

            case ControlCommandType::SET:
            case ControlCommandType::UNSET:
            case ControlCommandType::OPTION:
                change_settings(bindings, cmd);
                break;

            case ControlCommandType::DEFINE:
            case ControlCommandType::UNDEFINE:
            case ControlCommandType::SETSEED:
                change_functions(bindings, cmd);
                break;

            case ControlCommandType::SAVE:
                save_signals(bindings, cmd);
                break;

            case ControlCommandType::LINEARIZE:
                linearize(bindings, cmd);
                break;

            case ControlCommandType::SETSCALE:
                set_scale(bindings, cmd);
                break;

            case ControlCommandType::SETTYPE:
                set_quantity(bindings, cmd);
                break;

            case ControlCommandType::FFT:
            case ControlCommandType::PSD:
            case ControlCommandType::SPEC:
                add_spectrum(bindings, cmd);
                break;

            case ControlCommandType::FOURIER:
                print_fourier(bindings, cmd);
                break;

            case ControlCommandType::SETPLOT:
                choose_plot(bindings, cmd.args);
                break;

            case ControlCommandType::COMPOSE:
                compose(bindings, cmd);
                break;

            case ControlCommandType::STRCMP:
                compare_texts(bindings, cmd);
                break;

            case ControlCommandType::DISPLAY:
                display(bindings, cmd);
                break;

            case ControlCommandType::DESTROY:
                destroy_plots(bindings, cmd);
                break;

            case ControlCommandType::UNLET:
                forget_variables(bindings, cmd);
                break;

            case ControlCommandType::WRDATA:
            case ControlCommandType::WRITE:
                request_data_file(bindings, cmd);
                break;

            case ControlCommandType::FOREACH: {
                // FOREACH command: foreach <var> <value1> <value2> ...
                if (cmd.args.size() < 2) {
                    spdlog::warn("FOREACH command requires at least 2 arguments: {}", cmd.raw_command);
                    break;
                }

                std::string loop_var = cmd.args[0];

                // Find matching END
                int end_index = find_matching_block_end(commands, i, limit, false);
                if (end_index == -1) {
                    spdlog::error("FOREACH command without matching END: {}", cmd.raw_command);
                    break;
                }

                // Snapshot the expanded list before the body can change its names.
                std::vector<std::string> values;
                for (auto it = cmd.args.begin() + 1; it != cmd.args.end(); ++it) {
                    std::vector<std::string> words{*it};
                    if (bindings.expand_arguments(words)) std::ranges::move(words, std::back_inserter(values));
                }
                spdlog::info("FOREACH: var={}, values={}", loop_var, values.size());

                // Execute loop body for each value
                for (const auto& value_str : values) {
                    try {
                        bind_foreach_word(bindings, loop_var, value_str);
                        if (!execute_loop_body(i, static_cast<size_t>(end_index))) break;
                    } catch (const ParseError&) {
                        throw;
                    } catch (const std::exception& e) {
                        spdlog::error("FOREACH iteration failed for value '{}': {}", value_str, e.what());
                    }
                }

                if (leave(static_cast<size_t>(end_index))) return leaving;
                break;
            }

            case ControlCommandType::WHILE:
            case ControlCommandType::DOWHILE: {
                const bool post_test = cmd.type == ControlCommandType::DOWHILE;
                const char* name = post_test ? "DOWHILE" : "WHILE";
                if (cmd.args.empty()) {
                    spdlog::warn("{} command requires a condition: {}", name, cmd.raw_command);
                    break;
                }

                const auto condition = fmt::format("{}", fmt::join(cmd.args, " "));

                // Find matching END
                int end_index = find_matching_block_end(commands, i, limit, false);
                if (end_index == -1) {
                    spdlog::error("{} command without matching END: {}", name, cmd.raw_command);
                    break;
                }

                spdlog::info("{}: condition={}", name, condition);

                // Execute while loop (with maximum iteration limit for safety)
                int iteration = 0;

                while (iteration < kMostPasses) {
                    try {
                        // DOWHILE enters the body once before evaluating its condition.
                        if (!post_test || iteration > 0) {
                            auto current = condition;
                            if (!bindings.expand(current) ||
                                bindings.evaluate(current) == 0.0) break;
                        }

                        spdlog::debug("  {} iteration {}", name, iteration);

                        if (!execute_loop_body(i, static_cast<size_t>(end_index))) break;

                        iteration++;
                    } catch (const ParseError&) {
                        throw;
                    } catch (const std::exception& e) {
                        spdlog::error("{} iteration {} failed: {}", name, iteration, e.what());
                        break;
                    }
                }

                if (iteration >= kMostPasses) {
                    spdlog::warn("{} loop exceeded maximum iterations ({})", name, kMostPasses);
                }

                if (leave(static_cast<size_t>(end_index))) return leaving;
                break;
            }

            case ControlCommandType::REPEAT: {
                // REPEAT command: repeat <count>
                if (cmd.args.empty()) {
                    spdlog::warn("REPEAT command requires a count: {}", cmd.raw_command);
                    break;
                }

                const int end_index = find_matching_block_end(commands, i, limit, false);
                if (end_index == -1) {
                    spdlog::error("REPEAT command without matching END: {}", cmd.raw_command);
                    break;
                }
                const auto captured = bindings.repeat_counts.find(i);
                const int repeat_count = captured != bindings.repeat_counts.end()
                    ? captured->second : safe_stoi(cmd.args[0], "REPEAT").value_or(0);
                if (repeat_count < 0) {
                    spdlog::warn("REPEAT count must be nonnegative: {}", cmd.args[0]);
                }

                spdlog::info("REPEAT: count={}", repeat_count);

                // Execute repeat loop
                for (int iteration = 0; iteration < repeat_count; ++iteration) {
                    try {
                        spdlog::debug("  REPEAT iteration {}/{}", iteration + 1, repeat_count);

                        if (!execute_loop_body(i, static_cast<size_t>(end_index))) break;
                    } catch (const ParseError&) {
                        throw;
                    } catch (const std::exception& e) {
                        spdlog::error("REPEAT iteration {} failed: {}", iteration, e.what());
                        break;
                    }
                }

                if (leave(static_cast<size_t>(end_index))) return leaving;
                break;
            }

            case ControlCommandType::BREAK:
                if (const auto levels = loops_to_leave(cmd, "BREAK")) {
                    if (*levels > depth) spdlog::warn("BREAK requests {} levels at loop depth {}", *levels, depth);
                    if (depth > 0) return {Flow::Kind::BREAK, std::min(*levels, depth)};
                }
                break;

            case ControlCommandType::CONTINUE:
                // Out of all loops, when there are not so many, as in ngspice-47
                if (const auto levels = loops_to_leave(cmd, "CONTINUE")) {
                    if (*levels <= depth) return {Flow::Kind::CONTINUE, *levels};
                    spdlog::warn("CONTINUE requests {} levels at loop depth {}", *levels, depth);
                    if (depth > 0) return {Flow::Kind::BREAK, depth};
                }
                break;

            case ControlCommandType::LABEL:
                if (cmd.args.empty()) spdlog::warn("{}: a label needs a name", cmd.raw_command);
                break;

            case ControlCommandType::GOTO: {
                auto args = cmd.args;
                if (!bindings.expand_arguments(args)) break;
                if (args.size() != 1) {
                    spdlog::error("{}: goto takes the name of one label", cmd.raw_command);
                    break;
                }
                auto label = labels.from(i, args.front());
                if (!label) {
                    // Behind the blocks around it, as in ngspice-47
                    label = labels.end_of_blocks(i);
                    spdlog::error("{}: there is no label {} {}", cmd.raw_command, args.front(),
                                  *label == i ? "outside of the blocks" : "in the blocks around it, which end here");
                    if (*label == i) break;
                }
                if (*label < i && ++jumps_back[i] > kMostPasses) {
                    spdlog::warn("{} exceeded maximum iterations ({})", cmd.raw_command, kMostPasses);
                    break;
                }
                leaving = {Flow::Kind::JUMP, *label};
                if (leave(i)) return leaving;
                break;
            }

            case ControlCommandType::QUIT:
                // quit and exit end the block: ngspice leaves here, so what
                // follows is not read. The requests before it run, and the
                // directives of the netlist, whatever the block holds.
                spdlog::info("QUIT: the rest of the .CONTROL block is skipped");
                return {Flow::Kind::LEAVE};

            case ControlCommandType::LOAD:
                load_files(bindings, cmd);
                break;

            case ControlCommandType::WRS2P:
                request_touchstone_file(bindings, cmd);
                break;

            default:  // the reading of the command has given the warning
                break;
        }
    }
    return {};
}

// The commands of the .CONTROL block of readings.front(). Each reset adds a reading
// by `read`; the variables of the block are in the last.
void execute_control_commands(std::vector<std::unique_ptr<ControlledNetlist>>& readings, const NetlistReader& read)
{
    auto& control_block = readings.front()->config.control_block.value();
    if (!control_block.enabled || control_block.commands.empty()) {
        return;
    }

    spdlog::info("Executing .CONTROL block with {} commands", control_block.commands.size());
    ControlBindings bindings{.readings = readings, .read = read, .variables = control_block.variables};

    try {
        std::map<std::size_t, int> jumps_back;
        execute_commands_range(control_block.commands, 0, control_block.commands.size(), 0, bindings,
                               Labels(control_block.commands), jumps_back);
    } catch (const ControlBindings::CommandsEnd&) {
        spdlog::debug("The commands end before the block does");
    }
    bindings.now().config.control_sweeps.first_text = std::move(bindings.first_text);
    bindings.now().config.control_sweeps.first_files = std::move(bindings.first_files);
    if (readings.size() > 1) bindings.now().config.control_block->variables = control_block.variables;
    spdlog::info(".CONTROL block execution complete");
}

} // namespace kirimaspice::parser

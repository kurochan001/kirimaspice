// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Read .CONTROL blocks and split command lines into words and expressions.
#include "control_syntax.hpp"
#include "control_words.hpp"
#include "parse_state.hpp"
#include "kirimaspice/util/ascii.hpp"
#include "kirimaspice/util/expression_names.hpp"
#include "kirimaspice/util/string_utils.hpp"
#include "kirimaspice/util/units.hpp"

#include <fmt/ranges.h>
#include <spdlog/spdlog.h>
#include <algorithm>
#include <iterator>
#include <sstream>
#include <tuple>

namespace kirimaspice::parser {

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
std::vector<std::string> expression_arguments(const std::vector<std::string>& tokens, std::size_t first) {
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
        for (int depth = 0; end < line.size() && (depth > 0 || !util::is_space(line[end])); ++end) {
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
std::optional<std::pair<std::string, bool>> take_output_file(std::string& line) {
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
    std::transform(keyword.begin(), keyword.end(), keyword.begin(), util::to_upper);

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
        std::transform(directive_upper.begin(), directive_upper.end(), directive_upper.begin(), util::to_upper);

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

bool opens_control_block(ControlCommandType type) {
    return type == ControlCommandType::IF || type == ControlCommandType::FOREACH ||
           type == ControlCommandType::WHILE || type == ControlCommandType::DOWHILE ||
           type == ControlCommandType::REPEAT;
}

// Stop at the end of the current loop body when looking for a matching terminator.
int find_matching_block_end(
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

// name, name=value or name = value; a value in brackets may have blanks
std::vector<Setting> read_settings(const std::string& text) {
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

} // namespace kirimaspice::parser

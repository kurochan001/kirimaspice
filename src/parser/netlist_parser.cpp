// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/netlist_parser.cpp
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/circuit/behavioral_lines.hpp"
#include "kirimaspice/devices/behavioral_source.hpp"
#include "kirimaspice/parser/control_alterations.hpp"
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/circuit/rational_function.hpp"
#include "kirimaspice/circuit/subcircuit.hpp"
#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/capacitor.hpp"
#include "kirimaspice/devices/diode.hpp"
#include "kirimaspice/devices/inductor.hpp"
#include "kirimaspice/devices/mesfet.hpp"
#include "kirimaspice/devices/resistor.hpp"
#include "kirimaspice/devices/mosfet_level3_params.hpp"
#include "kirimaspice/devices/mosfet_bsim3_params.hpp"
#include "kirimaspice/devices/mosfet_bsim4_params.hpp"
#include "kirimaspice/devices/switch.hpp"
#include "kirimaspice/devices/tline_lossless.hpp"
#include "kirimaspice/devices/tline_lossy.hpp"
#include "kirimaspice/devices/voltage_source.hpp"
#include "kirimaspice/measure/analysis_measures.hpp"
#include <tao/pegtl.hpp>
#include <exprtk.hpp>
#include <spdlog/spdlog.h>
#include <fmt/ranges.h>  // fmt::join
#include <fstream>
#include <sstream>
#include <string_view>
#include <cmath>
#include <cctype>
#include <cstring>
#include <charconv>
#include <optional>  // For safe_stod/safe_stoi
#include <algorithm>
#include <limits>
#include <regex>
#include <filesystem>
#include <set>
#include <utility>

#include "kirimaspice/util/units.hpp"
#include "kirimaspice/util/expression_constants.hpp"
#include "kirimaspice/util/expression_functions.hpp"
#include "kirimaspice/util/expression_names.hpp"
#include "kirimaspice/util/quiet_log.hpp"
#include "kirimaspice/util/string_utils.hpp"
#include "kirimaspice/util/source_syntax.hpp"

namespace kirimaspice::parser {
namespace pegtl = tao::pegtl;

// The parameter with the temperature of the circuit in degrees Celsius
static const std::string kTemperatureName = "TEMPER";

//==============================================================================
// Helper Functions
//==============================================================================

// The number of an .OPTIONS value, with its scale factor or unit as an
// element value takes it (util::parse_value_with_unit), as ngspice-45.2 reads
// reltol=10m as 0.01 (run 2026-11-28); nothing, with a warning, for a value
// that is not a number. Every numeric option is read here or in safe_stoi.
inline std::optional<double> safe_stod(const std::string& str, const std::string& param_name = "") {
    try {
        const double value = util::parse_value_with_unit(str);
        if (!std::isfinite(value)) {
            spdlog::warn("Numeric value '{}' for {} is not finite", str, param_name);
            return std::nullopt;
        }
        return value;
    } catch (const std::exception&) {
        spdlog::warn("Invalid numeric value '{}' for {}: not a number", str, param_name);
        return std::nullopt;
    }
}

// The number of points of an AC sweep, per decade, per octave or in all: a
// whole number of at least 1. .AC and the ac control command both read it
// here.
static std::uint32_t read_ac_point_count(const std::string& token) {
    std::size_t end = 0;
    long value = 0;
    try {
        value = std::stol(token, &end);
    } catch (const std::exception&) {
        end = 0;
    }
    if (end != token.size() || value < 1 || value > std::numeric_limits<std::int32_t>::max()) {
        throw std::runtime_error(fmt::format(
            "the number of points of an AC sweep must be a whole number of at least 1, not '{}'",
            token));
    }
    return static_cast<std::uint32_t>(value);
}

// The whole number of an .OPTIONS value, read as safe_stod reads it
// (itl1=1k is 1000, as in ngspice-45.2); nothing, with a warning, for a value
// that is not a whole number in the range of int
inline std::optional<int> safe_stoi(const std::string& str, const std::string& param_name = "") {
    const auto value = safe_stod(str, param_name);
    if (!value) {
        return std::nullopt;
    }
    if (*value != std::trunc(*value) || *value < std::numeric_limits<int>::min() ||
        *value > std::numeric_limits<int>::max()) {
        spdlog::warn("Invalid integer value '{}' for {}: not a whole number", str, param_name);
        return std::nullopt;
    }
    return static_cast<int>(*value);
}

using kirimaspice::util::parse_value_with_unit;

// The times of a transient analysis, TSTEP TSTOP [TSTART [TMAX]] (the values
// of a .TRAN line without UIC, or the arguments of the tran command of a
// .CONTROL block), into transient. As in ngspice-47: TSTART must be less
// than TSTOP ("TSTART is invalid, must be less than TSTOP"), and a TMAX of 0
// is not given (.tran 10n 100n 0 0 runs as .tran 10n 100n), so that no step
// is limited to 0; a TMAX that is not given is TSTEP. A negative TMAX is an
// error (ngspice-47 stops that run with "Timestep too small"). A TSTART that
// is not given stays as an earlier line set it (0 at first). Nothing is
// written into transient when a value is wrong.
static void read_transient_times(const std::vector<std::string>& values,
                                 SimulationConfig::Transient& transient) {
    const Real tstep = parse_value_with_unit(values.at(0));
    const Real tstop = parse_value_with_unit(values.at(1));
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

// The text of a netlist with each line ended by a line feed alone: the
// carriage return of a CRLF line end is removed, as ngspice-47 reads such a
// netlist. Every text the parser reads goes through here once, as it is
// read (read_netlist_file, parse_string), so that no '\r' is left at the end
// of a line to be joined into the line a '+' line continues, or to keep a
// directive such as .ENDIF from being recognized.
static std::string without_carriage_returns(std::string text) {
    std::size_t out = 0;
    for (std::size_t in = 0; in < text.size(); ++in) {
        if (text[in] == '\r' && (in + 1 == text.size() || text[in + 1] == '\n')) {
            continue;
        }
        text[out++] = text[in];
    }
    text.resize(out);
    return text;
}

static std::string_view statement_of(std::string_view line) {
    // A semicolon ends even a quoted expression. The other markers must
    // start a word outside quotes and braces, and '$' must stand alone
    // so that the control language can still expand $name and $&name.
    const auto space = [](unsigned char c) { return std::isspace(c); };
    char quote = 0;
    std::size_t braces = 0;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (c == ';') return line.substr(0, i);
        if (quote) {
            if (c == quote) quote = 0;
        } else if (c == '\'' || c == '"') {
            quote = c;
        } else if (c == '{') {
            ++braces;
        } else if (c == '}' && braces) {
            --braces;
        } else if (!braces && (i == 0 || space(line[i - 1]))) {
            if (c == '$' && (i + 1 == line.size() || space(line[i + 1]))) {
                return line.substr(0, i);
            }
            if (c == '/' && line.substr(i).starts_with("//")) {
                return line.substr(0, i);
            }
        }
    }
    return line;
}

// Strip comments on physical lines, before expanding files or joining '+' lines.
// Only the main deck has a title. Keep every line feed for diagnostics.
static std::string without_comments(std::string_view text, bool has_title) {
    std::string result;
    result.reserve(text.size());
    while (!text.empty()) {
        const auto end = text.find('\n');
        const auto line = text.substr(0, end);
        result += has_title ? line : statement_of(line);
        if (end == std::string_view::npos) {
            break;
        }
        result += '\n';
        text.remove_prefix(end + 1);
        has_title = false;
    }
    return result;
}

static std::string read_netlist_file(std::ifstream& file, bool has_title) {
    std::stringstream buffer;
    buffer << file.rdbuf();
    return without_comments(without_carriage_returns(buffer.str()), has_title);
}

// Preprocess continuation lines
// SPICE syntax: lines starting with '+' are continuations of previous line
// @param content: netlist content with potential continuation lines
// @return: netlist with continuation lines joined to previous lines
std::string preprocess_continuations(const std::string& content) {
    std::istringstream input(content);
    std::ostringstream output;
    std::string line;
    std::string accumulated_line;
    // Comment lines and lines of blanks met while a line is being continued:
    // they do not end it, and are written after it
    std::vector<std::string> held_lines;
    bool first_line = true;

    bool title_pending = false;  // the title, written even when it is empty
    auto flush = [&]() {
        if (!accumulated_line.empty() || title_pending) {
            output << accumulated_line << '\n';
            accumulated_line.clear();
            title_pending = false;
        }
        for (const auto& held : held_lines) {
            output << held << '\n';
        }
        held_lines.clear();
    };

    while (std::getline(input, line)) {
        // The first line is the title, whatever it holds, ';' included, and
        // also when it is empty, as ngspice-47 takes it: with V1 a 0 1 on the
        // second line after an empty first one, it gives i(v1) = -1 mA (run
        // 2026-11-15). A '+' line after it continues the title, so it is not
        // an element, as in ngspice-47.
        if (first_line) {
            first_line = false;
            title_pending = true;
            accumulated_line = line;
            continue;
        }

        std::string trimmed = line;
        trimmed.erase(trimmed.begin(), std::find_if(trimmed.begin(), trimmed.end(), [](unsigned char ch) {
            return !std::isspace(ch);
        }));
        trimmed.erase(std::find_if(trimmed.rbegin(), trimmed.rend(), [](unsigned char ch) {
            return !std::isspace(ch);
        }).base(), trimmed.end());

        // Check if this is a continuation line (starts with '+')
        if (!trimmed.empty() && trimmed[0] == '+') {
            // Remove leading '+' and trim again
            std::string continuation = trimmed.substr(1);
            continuation.erase(continuation.begin(), std::find_if(continuation.begin(), continuation.end(), [](unsigned char ch) {
                return !std::isspace(ch);
            }));

            // Append to accumulated line with space separator
            if (!accumulated_line.empty()) {
                accumulated_line += " " + continuation;
            } else {
                // Continuation without previous line - treat as regular line (parser will warn)
                accumulated_line = continuation;
            }
        } else if (!accumulated_line.empty() && (trimmed.empty() || trimmed[0] == '*')) {
            // A comment line or a line of blanks inside a continued line
            held_lines.push_back(line);
        } else {
            // Not a continuation line: write the accumulated one first
            flush();

            if (line.empty()) {
                output << '\n';
            } else {
                accumulated_line = line;
            }
        }
    }

    flush();
    return output.str();
}

// The netlist with each expression in single quotes, R1 a b '2*rv', written in
// braces, as ngspice reads it. The quotes that do not hold an expression of
// the netlist stay: those of .MEASURE, which reads its own (par('v(a)/2')),
// of the lists of signals and the .CONTROL block, of a comment, and the text
// of VERSION='4.8.3' on a .MODEL card.
static std::string braces_for_quotes(const std::string& content) {
    static const std::set<std::string> kOwnQuotes = {".MEAS", ".MEASURE", ".PRINT", ".PLOT",
                                                     ".SAVE", ".TITLE", ".INCLUDE", ".INC", ".LIB"};
    if (content.find('\'') == std::string::npos) {
        return content;
    }
    std::istringstream input(content);
    std::string out;
    out.reserve(content.size());
    std::string line;
    bool title = true;
    bool inside_control = false;
    while (std::getline(input, line)) {
        const std::size_t first = line.find_first_not_of(" \t");
        std::string directive;
        if (!title && first != std::string::npos && line[first] == '.') {
            directive = util::to_upper_copy(
                util::trim_copy(line.substr(first, line.find_first_of(" \t", first) - first)));
        }
        if (directive == ".CONTROL") inside_control = true;
        if (!title && !inside_control && first != std::string::npos && line[first] != '*' &&
            !kOwnQuotes.contains(directive)) {
            for (std::size_t open = line.find('\'', first + 1); open != std::string::npos; open = line.find('\'', open + 1)) {
                const std::size_t close = line.find('\'', open + 1);
                if (close == std::string::npos) {
                    break;  // no pair: the line's parser names it
                }
                const std::size_t equals = line.find_last_not_of(" \t", open - 1);
                const bool is_text = directive == ".MODEL" && line[equals] == '=' &&
                    util::to_upper_copy(util::trim_copy(line.substr(0, equals))).ends_with("VERSION");
                if (!is_text && line.find('{', open) >= close) {
                    line[open] = '{';
                    line[close] = '}';
                }
                open = close;
            }
        }
        if (directive == ".ENDC") inside_control = false;
        title = false;
        out += line;
        out += '\n';
    }
    return out;
}

// What a .LIB line gives after its keyword: the file, in quotes or not, and
// the section after it, separated by blanks or tabs ("" without one). `file`
// and `size` are the position and length of the file as written, quotes
// included. A file name in quotes may hold blanks.
struct LibraryReference {
    std::string path;
    std::string section;
    std::size_t file = 0;
    std::size_t size = 0;
};
static LibraryReference read_library_reference(const std::string& text) {
    LibraryReference reference;
    reference.file = std::min(text.find_first_not_of(" \t"), text.size());
    std::size_t end = reference.file;
    if (end < text.size() && (text[end] == '"' || text[end] == '\'')) {
        const std::size_t close = text.find(text[end], end + 1);
        if (close != std::string::npos) {
            reference.path = text.substr(end + 1, close - end - 1);
            end = close + 1;
        }
    }
    if (end == reference.file) {
        end = std::min(text.find_first_of(" \t", end), text.size());
        reference.path = text.substr(reference.file, end - reference.file);
    }
    reference.size = end - reference.file;
    reference.section = util::trim_copy(text.substr(end));
    return reference;
}

// Preprocess .INCLUDE directives recursively
// @param content: netlist content (may contain .INCLUDE directives)
// @param base_path: base directory for resolving relative paths
// @param included_files: set of already included files (for circular detection)
// @param depth: current include depth (for depth limit)
// @return: preprocessed netlist with all .INCLUDE directives expanded
// The .LIB lines of an included file name their library relative to that
// file, but they are read after every include has been inserted, from the
// netlist's directory (preprocess_lib_sections). Each such line names a
// library that lies next to the included file by its absolute path, so it
// is found where the manual says, relative to the file that names it.
static std::string anchor_library_paths(const std::string& content,
                                        const std::filesystem::path& dir) {
    std::istringstream input(content);
    std::ostringstream output;
    std::string line;
    while (std::getline(input, line)) {
        const std::size_t start = line.find_first_not_of(" \t");
        if (start != std::string::npos && line.size() >= start + 5) {
            std::string keyword = line.substr(start, 4);
            std::transform(keyword.begin(), keyword.end(), keyword.begin(), ::toupper);
            const char after = line[start + 4];
            if (keyword == ".LIB" && (after == ' ' || after == '\t')) {
                const auto library = read_library_reference(line.substr(start + 4));
                const std::filesystem::path path(library.path);
                std::error_code ec;
                if (!library.path.empty() && !path.is_absolute() &&
                    std::filesystem::is_regular_file(dir / path, ec)) {
                    line.replace(start + 4 + library.file, library.size,
                                 "\"" + (dir / path).string() + "\"");
                }
            }
        }
        output << line << '\n';
    }
    return output.str();
}

std::string preprocess_includes(
    const std::string& content,
    const std::filesystem::path& base_path,
    std::set<std::filesystem::path>& included_files,
    int depth = 0)
{
    // Depth limit: 10 levels max (ngspice-compatible)
    constexpr int MAX_INCLUDE_DEPTH = 10;
    if (depth > MAX_INCLUDE_DEPTH) {
        throw std::runtime_error(
            fmt::format("Include depth limit exceeded (max {})", MAX_INCLUDE_DEPTH));
    }

    std::istringstream input(content);
    std::ostringstream output;
    std::string line;
    int line_number = 0;

    while (std::getline(input, line)) {
        ++line_number;

        std::string trimmed = line;
        trimmed.erase(trimmed.begin(), std::find_if(trimmed.begin(), trimmed.end(), [](unsigned char ch) {
            return !std::isspace(ch);
        }));
        trimmed.erase(std::find_if(trimmed.rbegin(), trimmed.rend(), [](unsigned char ch) {
            return !std::isspace(ch);
        }).base(), trimmed.end());

        // Check for .INCLUDE directive, or its short form .INC (as in ngspice)
        std::string directive_upper = trimmed.substr(0, trimmed.find_first_of(" \t"));
        std::transform(directive_upper.begin(), directive_upper.end(),
                       directive_upper.begin(), ::toupper);
        {
            if (directive_upper == ".INCLUDE" || directive_upper == ".INC") {
                // Extract filepath (everything after the keyword)
                std::string filepath_str = trimmed.substr(directive_upper.size());

                // Trim leading/trailing whitespace
                filepath_str.erase(filepath_str.begin(), std::find_if(filepath_str.begin(), filepath_str.end(), [](unsigned char ch) {
                    return !std::isspace(ch);
                }));
                filepath_str.erase(std::find_if(filepath_str.rbegin(), filepath_str.rend(), [](unsigned char ch) {
                    return !std::isspace(ch);
                }).base(), filepath_str.end());

                // Remove quotes if present
                if (filepath_str.size() >= 2 &&
                    ((filepath_str.front() == '"' && filepath_str.back() == '"') ||
                     (filepath_str.front() == '\'' && filepath_str.back() == '\''))) {
                    filepath_str = filepath_str.substr(1, filepath_str.size() - 2);
                }

                if (filepath_str.empty()) {
                    throw ParseError("Invalid .INCLUDE syntax: missing filepath", line_number);
                }

                // Resolve filepath (absolute or relative to base_path)
                std::filesystem::path include_path(filepath_str);
                if (!include_path.is_absolute()) {
                    include_path = base_path / include_path;
                }

                // Canonicalize path (resolve .. and symlinks)
                std::filesystem::path canonical_path;
                try {
                    canonical_path = std::filesystem::canonical(include_path);
                } catch (const std::filesystem::filesystem_error& e) {
                    throw ParseError(
                        fmt::format("Cannot resolve include path '{}': {}",
                                  include_path.string(), e.what()),
                        line_number);
                }

                // Check for circular includes
                if (included_files.count(canonical_path)) {
                    throw ParseError(
                        fmt::format("Circular include detected: '{}'", canonical_path.string()),
                        line_number);
                }

                // Check if file exists
                if (!std::filesystem::exists(canonical_path)) {
                    throw ParseError(
                        fmt::format("Include file not found: '{}'", canonical_path.string()),
                        line_number);
                }

                // Check if readable
                if (!std::filesystem::is_regular_file(canonical_path)) {
                    throw ParseError(
                        fmt::format("Include path is not a regular file: '{}'", canonical_path.string()),
                        line_number);
                }

                // Read included file
                std::ifstream include_file(canonical_path);
                if (!include_file) {
                    throw ParseError(
                        fmt::format("Cannot open include file: '{}'", canonical_path.string()),
                        line_number);
                }

                const std::string include_content =
                    anchor_library_paths(read_netlist_file(include_file, false), canonical_path.parent_path());

                spdlog::debug("Including file: {} (depth {})", canonical_path.string(), depth);

                // Add to included files set
                included_files.insert(canonical_path);

                // Recursively preprocess included file
                std::string processed_content = preprocess_includes(
                    include_content,
                    canonical_path.parent_path(),  // Base path for included file
                    included_files,
                    depth + 1
                );

                // Remove from set (allow re-including from different branches)
                included_files.erase(canonical_path);

                // Insert processed content
                output << processed_content;

                // Continue to next line (don't output .INCLUDE directive itself)
                continue;
            }
        }

        // Not an .INCLUDE directive, output as-is
        output << line << '\n';
    }

    return output.str();
}

// A directive of .IF preprocessing: its name in upper case, .IF, .ELIF, .ELSE
// or .ENDIF, and the text after it with leading blanks removed
struct ConditionalDirective {
    std::string name;
    std::string rest;
};

// The directive of .IF preprocessing that a line (without its comment and
// surrounding blanks) holds, if any. As in ngspice-47, the name ends at a
// blank or at the '(' of the condition (.if(0)), and .ELSEIF is another
// spelling of .ELIF. .ELSE and .ENDIF stand alone on their lines.
static std::optional<ConditionalDirective> conditional_directive(const std::string& trimmed) {
    if (trimmed.empty() || trimmed[0] != '.') {
        return std::nullopt;
    }
    std::size_t end = 1;
    while (end < trimmed.size() && std::isalpha(static_cast<unsigned char>(trimmed[end]))) {
        ++end;
    }
    std::string name = trimmed.substr(0, end);
    std::transform(name.begin(), name.end(), name.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    if (name == ".ELSEIF") {
        name = ".ELIF";
    }
    if (name != ".IF" && name != ".ELIF" && name != ".ELSE" && name != ".ENDIF") {
        return std::nullopt;
    }
    if (end < trimmed.size() && trimmed[end] != ' ' && trimmed[end] != '\t' &&
        trimmed[end] != '(') {
        return std::nullopt;
    }
    std::string rest = trimmed.substr(end);
    rest.erase(0, rest.find_first_not_of(" \t"));
    if ((name == ".ELSE" || name == ".ENDIF") && !rest.empty()) {
        return std::nullopt;
    }
    return ConditionalDirective{name, rest};
}

// Preprocess .IF/.ELIF/.ELSE/.ENDIF conditional directives
// @param content: netlist content (may contain conditional directives)
// @param evaluator: expression evaluator for condition evaluation
// @return: preprocessed netlist with conditional blocks resolved
std::string preprocess_conditionals(
    const std::string& content,
    parser::ExpressionEvaluator& evaluator)
{
    std::istringstream input(content);
    std::ostringstream output;
    std::string line;
    int line_number = 0;

    // Stack to track nested conditionals
    // Each entry: {condition_met, else_taken, inside_true_branch}
    struct ConditionalState {
        bool condition_met;  // True if any condition (.IF or .ELIF) was met
        bool else_taken;     // True if we're in .ELSE block
        bool inside_true_branch;  // True if we're currently in a true branch
    };
    std::vector<ConditionalState> cond_stack;

    while (std::getline(input, line)) {
        ++line_number;
        if (line_number == 1) {
            output << line << '\n';  // The title may look like a directive.
            continue;
        }

        std::string trimmed = line;
        trimmed.erase(0, trimmed.find_first_not_of(" \t"));
        trimmed.erase(trimmed.find_last_not_of(" \t") + 1);

        if (trimmed.empty()) {
            // Empty line - output if not in false branch
            if (cond_stack.empty() || cond_stack.back().inside_true_branch) {
                output << line << '\n';
            }
            continue;
        }

        // Check for conditional directives (conditional_directive)
        const std::optional<ConditionalDirective> directive = conditional_directive(trimmed);
        const std::string directive_upper = directive ? directive->name : std::string();

        if (directive_upper == ".IF") {
            // .IF directive
            const std::string& condition = directive->rest;

            if (condition.empty()) {
                throw ParseError(".IF directive missing condition", line_number);
            }

            // Evaluate condition only if parent branch is true
            bool eval_result = false;
            if (cond_stack.empty() || cond_stack.back().inside_true_branch) {
                try {
                    Real value = evaluator.evaluate(condition);
                    eval_result = (value != 0.0);  // Non-zero is true
                    spdlog::debug("Line {}: .IF {} evaluated to {}", line_number, condition, eval_result);
                } catch (const std::exception& e) {
                    throw ParseError(
                        fmt::format("Failed to evaluate .IF condition '{}': {}", condition, e.what()),
                        line_number);
                }
            }

            // Push new conditional state
            cond_stack.push_back({eval_result, false, eval_result});
            continue;  // Don't output .IF directive itself

        } else if (directive_upper == ".ELIF") {
            // .ELIF directive (or .ELSEIF)
            if (cond_stack.empty()) {
                throw ParseError(".ELIF without matching .IF", line_number);
            }

            if (cond_stack.back().else_taken) {
                throw ParseError(".ELIF after .ELSE", line_number);
            }

            const std::string& condition = directive->rest;

            if (condition.empty()) {
                throw ParseError(".ELIF directive missing condition", line_number);
            }

            // Evaluate only if no previous condition was met
            bool eval_result = false;
            if (!cond_stack.back().condition_met) {
                // Only evaluate if parent branch is true
                if (cond_stack.size() == 1 || cond_stack[cond_stack.size() - 2].inside_true_branch) {
                    try {
                        Real value = evaluator.evaluate(condition);
                        eval_result = (value != 0.0);
                        spdlog::debug("Line {}: .ELIF {} evaluated to {}", line_number, condition, eval_result);
                    } catch (const std::exception& e) {
                        throw ParseError(
                            fmt::format("Failed to evaluate .ELIF condition '{}': {}", condition, e.what()),
                            line_number);
                    }
                }
            }

            // Update state
            if (eval_result) {
                cond_stack.back().condition_met = true;
                cond_stack.back().inside_true_branch = true;
            } else {
                cond_stack.back().inside_true_branch = false;
            }
            continue;  // Don't output .ELIF directive itself

        } else if (directive_upper == ".ELSE") {
            // .ELSE directive
            if (cond_stack.empty()) {
                throw ParseError(".ELSE without matching .IF", line_number);
            }

            if (cond_stack.back().else_taken) {
                throw ParseError("Multiple .ELSE in same conditional block", line_number);
            }

            cond_stack.back().else_taken = true;

            // Enter .ELSE branch only if no condition was met and the
            // enclosing branch is active
            const bool parent_active =
                cond_stack.size() == 1 || cond_stack[cond_stack.size() - 2].inside_true_branch;
            cond_stack.back().inside_true_branch = parent_active && !cond_stack.back().condition_met;
            continue;  // Don't output .ELSE directive itself

        } else if (directive_upper == ".ENDIF") {
            // .ENDIF directive
            if (cond_stack.empty()) {
                throw ParseError(".ENDIF without matching .IF", line_number);
            }

            cond_stack.pop_back();
            continue;  // Don't output .ENDIF directive itself

        } else {
            // Regular line - output if in true branch
            if (cond_stack.empty() || cond_stack.back().inside_true_branch) {
                output << line << '\n';
            }
        }
    }

    // Check for unclosed conditionals
    if (!cond_stack.empty()) {
        throw ParseError(
            fmt::format("{} unclosed .IF directive(s)", cond_stack.size()),
            line_number);
    }

    return output.str();
}

//==============================================================================
// .CONTROL/.ENDC Block Preprocessor
//==============================================================================

// Keep the two operands of a waveform probe together when the deck has
// blanks inside its parentheses, for example V(positive, negative).
static std::vector<std::string> waveform_arguments(const std::vector<std::string>& tokens, std::size_t first) {
    std::vector<std::string> signals;
    for (std::size_t i = first; i < tokens.size(); ++i) {
        const auto& token = tokens[i];
        if (!signals.empty() && signals.back().find('(') != std::string::npos &&
            signals.back().back() != ')' && token.find('(') == std::string::npos) {
            signals.back() += " " + token;
        } else {
            signals.push_back(token);
        }
    }
    return signals;
}

/// Parse a single control command line
/// Recognizes command type and extracts arguments
static ControlCommand parse_control_command(const std::string& line) {
    ControlCommand cmd;
    cmd.raw_command = line;
    cmd.type = ControlCommandType::UNKNOWN;

    // Tokenize the line
    std::vector<std::string> tokens = util::split_netlist_tokens(line);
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
            const auto left = util::split_netlist_tokens(line.substr(0, equal));
            if (left.size() == 2) {
                cmd.args = {left[1], "="};
                const auto expression = util::split_netlist_tokens(line.substr(equal + 1));
                cmd.args.insert(cmd.args.end(), expression.begin(), expression.end());
            }
        }
    } else if (keyword == "TF") {
        cmd.type = ControlCommandType::TF;
        cmd.args.assign(tokens.begin() + 1, tokens.end());
    } else if (keyword == "NOISE") {
        cmd.type = ControlCommandType::NOISE;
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
    } else if (keyword == "RUN") {
        cmd.type = ControlCommandType::RUN;
        cmd.args = std::vector<std::string>(tokens.begin() + 1, tokens.end());
    } else if (keyword == "PLOT") {
        cmd.type = ControlCommandType::PLOT;
        cmd.args = std::vector<std::string>(tokens.begin() + 1, tokens.end());
    } else if (keyword == "SET") {
        cmd.type = ControlCommandType::SET;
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
    } else if (keyword == "BREAK") {
        cmd.type = ControlCommandType::BREAK;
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
/// @return: preprocessed netlist with control blocks removed
std::string preprocess_control_blocks(
    const std::string& content,
    ControlBlock& control_block)
{
    std::istringstream input(content);
    std::ostringstream output;
    std::string line;
    int line_number = 0;
    bool inside_control = false;
    bool found_control = false;

    while (std::getline(input, line)) {
        ++line_number;

        std::string trimmed = line;
        trimmed.erase(0, trimmed.find_first_not_of(" \t"));
        trimmed.erase(trimmed.find_last_not_of(" \t") + 1);

        if (trimmed.empty()) {
            // Empty line - output if not in control block
            if (!inside_control) {
                output << line << '\n';
            }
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
            continue;  // Don't output .CONTROL directive

        } else if (directive_upper == ".ENDC") {
            // .ENDC directive
            if (!inside_control) {
                throw ParseError(".ENDC without matching .CONTROL", line_number);
            }
            inside_control = false;
            continue;  // Don't output .ENDC directive

        } else if (inside_control) {
            // Command line inside control block - parse it
            ControlCommand cmd = parse_control_command(trimmed);
            control_block.commands.push_back(cmd);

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

//==============================================================================
// .CONTROL/.ENDC Command Execution
//==============================================================================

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

// An analysis command of a .control block, read by the parser of its
// directive (defined with the directive parsers below)
static bool run_control_analysis(const std::string& directive, const std::vector<std::string>& args,
                                 parser::ExpressionEvaluator& evaluator, SimulationConfig& config,
                                 circuit::CircuitGraph& circuit, ControlAlterations& edits);
struct ParseState;
static void parse_measure_directive(const std::vector<std::string>& tokens, ParseState& state);
static void parse_sens_directive(const std::vector<std::string>& tokens, ParseState& state);
static void parse_pz_directive(const std::vector<std::string>& tokens, ParseState& state);
static void parse_tf_directive(const std::vector<std::string>& tokens, ParseState& state);

// The analyses that the lines of the netlist ask for. The run command asks for
// all of them where it stands; those of a netlist without it follow the
// .CONTROL block, as in ngspice-47.
class LineAnalyses {
public:
    LineAnalyses(const SimulationConfig& config, std::vector<DCSweepConfig> dc,
                 std::vector<SimulationConfig::Transient> tran, std::vector<SimulationConfig::AC> ac)
        : dc_(std::move(dc)), tran_(std::move(tran)), ac_(std::move(ac)), op_(config.op_requested),
          pz_(config.pz.enabled ? config.earlier_pz.size() + 1 : 0),
          tf_(config.tf.enabled ? config.earlier_tf.size() + 1 : 0),
          noise_(config.noise.enabled ? config.earlier_noise.size() + 1 : 0),
          outputs_(config.sensitivity.outputs.size()), ac_sensitivities_(config.ac_sensitivity.size()),
          sparam_(config.sparam) {}

    // There is one S-parameter request: the last
    static void request_sparam(SimulationConfig& config, std::size_t alterations) {
        auto& order = config.control_sweeps.order;
        std::erase_if(order, [](const auto& earlier) { return earlier.kind == Kind::SP; });
        order.push_back({Kind::SP, 0, 1, alterations});
    }

    // The run command, after `alterations` of them
    bool run(SimulationConfig& config, std::size_t alterations) {
        const auto before = config.control_sweeps.order.size();
        const auto every = [](Kind) { return true; };
        request(config, alterations, every);
        run_ = true;
        return config.control_sweeps.order.size() > before;
    }

    // The end of the netlist: the lines without a run command. Commands of the
    // same kind take the place of the .DC, .TRAN, .AC, .OP and .SP lines.
    void finish(SimulationConfig& config) {
        if (run_) return;
        const auto commands = config.control_sweeps.order;
        request(config, AnalysisRequest::kAllAlterations, [&](Kind kind) {
            return std::ranges::none_of(commands, [&](const auto& command) { return command.kind == kind; });
        });
    }

private:
    using Kind = AnalysisRequest::Kind;

    template <class Wanted>
    void request(SimulationConfig& config, std::size_t alterations, Wanted wanted) {
        auto& runs = config.control_sweeps;
        const auto add = [&](Kind kind, std::size_t index = 0, std::size_t count = 1) {
            runs.order.push_back({kind, index, count, alterations});
        };
        const auto add_sweeps = [&](Kind kind, const auto& lines, auto& sweeps, auto& last, const auto& prints) {
            if (lines.empty() || !wanted(kind)) return;
            for (const auto& line : lines) {
                add(kind, sweeps.size());
                sweeps.push_back({line, prints.size(), config.measures.size()});
            }
            last = lines.back();
        };
        const auto add_each = [&](Kind kind, std::size_t number) {
            for (std::size_t k = 0; k < number; ++k) add(kind, k);
        };
        add_sweeps(Kind::DC, dc_, runs.dc, config.dc_sweep, config.output.print_dc_signals);
        if (op_ && wanted(Kind::OP)) add(Kind::OP);
        add_each(Kind::PZ, pz_);
        add_each(Kind::TF, tf_);
        if (outputs_ > 0) add(Kind::SENS, 0, outputs_);
        add_each(Kind::AC_SENS, ac_sensitivities_);
        add_sweeps(Kind::TRAN, tran_, runs.tran, config.transient, config.output.print_tran_signals);
        add_sweeps(Kind::AC, ac_, runs.ac, config.ac, config.output.print_ac_signals);
        if (sparam_.enabled && wanted(Kind::SP)) {
            request_sparam(config, alterations);
            config.sparam = sparam_;
        }
        add_each(Kind::NOISE, noise_);
    }

    std::vector<DCSweepConfig> dc_;
    std::vector<SimulationConfig::Transient> tran_;
    std::vector<SimulationConfig::AC> ac_;
    bool op_;
    std::size_t pz_, tf_, noise_, outputs_, ac_sensitivities_;
    SParameterConfig sparam_;
    bool run_ = false;
};

// ngspice-47 keeps foreach words ($name) separate from let scalars ($&name).
// Scalars first assigned before an analysis belong to the constant plot. A
// scalar first assigned on an analysis plot lasts until the next analysis.
struct ControlBindings {
    ControlBindings(ControlAlterations& edits, LineAnalyses& of_lines) : alterations(edits), lines(of_lines) {}
    ControlAlterations& alterations;
    LineAnalyses& lines;
    std::map<std::string, std::string> words;
    std::map<std::string, Real> constants;
    std::map<std::string, Real> plot_scalars;
    std::map<size_t, int> repeat_counts;
    bool on_analysis_plot = false;
    std::string last_analysis;  // Target of an unqualified print command

    void assign_scalar(const std::string& name, Real value) {
        const auto key = util::to_upper_copy(name);
        auto& scalars = !on_analysis_plot || constants.count(key) ? constants : plot_scalars;
        scalars[key] = value;
    }

    std::optional<Real> scalar_value(const std::string& key) const {
        const auto& scalars = constants.count(key) ? constants : plot_scalars;
        const auto it = scalars.find(key);
        if (it != scalars.end()) return it->second;
        return std::nullopt;
    }

    void begin_plot() {
        on_analysis_plot = true;
        plot_scalars.clear();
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

    bool expand_arguments(std::vector<std::string>& arguments) const {
        return std::all_of(arguments.begin(), arguments.end(),
                           [&](std::string& argument) { return expand(argument); });
    }

    // Expand each selected request at the point where the loop reaches it.
    // Keep the original foreach spelling, including SPICE scale suffixes.
    bool expand(std::string& argument) const {
        size_t pos = 0;
        while ((pos = argument.find('$', pos)) != std::string::npos) {
            const bool scalar = argument.compare(pos, 2, "$&") == 0;
            const size_t start = pos + (scalar ? 2 : 1);
            size_t end = start;
            while (end < argument.size()) {
                const auto c = static_cast<unsigned char>(argument[end]);
                if (!std::isalnum(c) && c != '_' && c != '.') break;
                ++end;
            }
            if (end == start) {
                pos = start;
                continue;
            }
            const auto key = util::to_upper_copy(argument.substr(start, end - start));
            std::optional<std::string> value;
            if (scalar) {
                if (const auto scalar = scalar_value(key)) value = fmt::format("{}", *scalar);
            } else {
                const auto it = words.find(key);
                if (it != words.end()) value = it->second;
            }
            if (!value) {
                spdlog::error("No such control variable: {}", argument.substr(pos, end - pos));
                return false;
            }
            argument.replace(pos, end - pos, *value);
            pos += value->size();
        }
        return true;
    }
};

// The expression of let, if, while or dowhile with the comparison words of
// ngspice's control language (gt, lt, ge, le, eq, ne) written as ExprTk's
// operators. The words and, or and not are ExprTk's own. A word is an
// operator only between two operands, so a parameter named ne stays a name.
static std::string control_comparisons(const std::string& expression) {
    static const std::map<std::string, std::string_view> kComparisons = {
        {"GT", ">"}, {"LT", "<"}, {"GE", ">="}, {"LE", "<="}, {"EQ", "=="}, {"NE", "!="}};
    const auto in_word = [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.';
    };
    std::string out;
    char before = '\0';  // the last character that is not a blank
    for (std::size_t i = 0; i < expression.size();) {
        if (!in_word(expression[i])) {
            if (!std::isspace(static_cast<unsigned char>(expression[i]))) before = expression[i];
            out += expression[i++];
            continue;
        }
        std::size_t end = i;
        while (end < expression.size() && in_word(expression[end])) ++end;
        const std::string word = expression.substr(i, end - i);
        const auto next = expression.find_first_not_of(" \t", end);
        const bool operand_after = next != std::string::npos &&
            (in_word(expression[next]) || std::string_view("(+-").find(expression[next]) != std::string_view::npos);
        const auto comparison = kComparisons.find(util::to_upper_copy(word));
        if (comparison != kComparisons.end() && (in_word(before) || before == ')') && operand_after) {
            out += comparison->second;
            before = comparison->second.back();
        } else {
            out += word;
            before = word.back();
        }
        i = end;
    }
    return out;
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

// Numeric foreach words are also available to bare expressions in existing
// decks. When a word becomes text, restore the earlier scalar or parameter.
static void bind_foreach_word(ControlBindings& bindings, const std::string& name,
                              const std::string& word, std::map<std::string, Real>& variables,
                              parser::ExpressionEvaluator& evaluator, const SimulationConfig& config) {
    const auto key = util::to_upper_copy(name);
    bindings.words[key] = word;
    std::optional<Real> numeric;
    try {
        numeric = parse_value_with_unit(word);
    } catch (const std::runtime_error&) {
        numeric = bindings.scalar_value(key);
    }
    if (numeric) {
        assign_control_value(variables, evaluator, name, *numeric);
        return;
    }
    const auto prior = find_control_name(variables, name);
    if (prior != variables.end()) {
        variables.erase(prior);
        const auto param = find_control_name(config.global_params, name);
        if (param == config.global_params.end()) evaluator.remove_variable(name);
        else evaluator.set_variable(name, param->second);
    }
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
static void alter_control_device(std::vector<std::string> args, const ControlBindings& bindings,
                                 ExpressionEvaluator& evaluator, circuit::CircuitGraph& circuit) {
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
        const auto device = circuit.get_device(target);
        if (util::equals_icase(parameter, "ac") && expression.starts_with('[')) {
            alter_ac_input(bindings.alterations, device, expression);
            return;
        }
        const Real value = evaluator.evaluate(expression);
        if (std::isfinite(value) && bindings.alterations.assign(device, parameter, value)) {
            spdlog::info("ALTER: device '{}', parameter '{}' = {}", target, parameter, value);
        } else {
            spdlog::warn("ALTER: failed to set parameter '{}' on device '{}'", parameter, target);
        }
    } catch (const std::exception& e) {
        spdlog::error("ALTER command failed: {}", e.what());
    }
}

// More loops than any block nests: each loop leaves and passes the rest on
// (BREAK asks for at most its own depth)
constexpr size_t kLeaveControlBlock = std::numeric_limits<size_t>::max();

// Read selected commands at every nesting depth with the same analysis and variable state.
// The result is the number of enclosing loops still to leave.
static size_t execute_commands_range(
    const std::vector<ControlCommand>& commands,
    size_t start, size_t limit, size_t depth,
    parser::ExpressionEvaluator& evaluator,
    SimulationConfig& config,
    std::map<std::string, Real>& variables,
    ControlBindings& bindings,
    circuit::CircuitGraph& circuit)
{
    auto execute_loop_body = [&](size_t opener, size_t end) {
        for (const auto& [name, value] : variables) {
            evaluator.set_variable(name, value);
        }
        return execute_commands_range(commands, opener + 1, end, depth + 1, evaluator,
                                      config, variables, bindings, circuit);
    };

    auto request_analysis = [&](const std::string& directive, const ControlCommand& cmd,
                                const char* print_target = nullptr) {
        auto args = cmd.args;
        if (!bindings.expand_arguments(args)) return;
        if (!run_control_analysis(directive, args, evaluator, config, circuit, bindings.alterations)) return;
        if (directive != ".MEAS") bindings.begin_plot();
        if (print_target) bindings.last_analysis = print_target;
    };

    size_t next_compound = start;
    for (size_t i = start; i < limit; ++i) {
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
                                   evaluator.evaluate(control_comparisons(condition)) != 0.0;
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
                // Echo command: output message to log
                if (!cmd.args.empty()) {
                    spdlog::info("ECHO: {}", cmd.args[0]);
                }
                break;

            case ControlCommandType::LET: {
                // Let command: variable assignment
                // Format: let <var> = <expression>
                if (cmd.args.size() >= 3 && cmd.args[1] == "=") {
                    std::string var_name = cmd.args[0];

                    auto expression = fmt::format("{}", fmt::join(cmd.args.begin() + 2, cmd.args.end(), " "));
                    if (!bindings.expand(expression)) break;
                    try {
                        Real value = evaluator.evaluate(control_comparisons(expression));
                        bindings.assign_scalar(var_name, value);
                        assign_control_value(variables, evaluator, var_name, value);
                        spdlog::info("LET: {} = {} (evaluated: {})", var_name, expression, value);
                    } catch (const std::exception& e) {
                        spdlog::error("LET command failed for '{}': {}", var_name, e.what());
                    }
                } else {
                    spdlog::warn("Invalid LET command syntax: {}", cmd.raw_command);
                }
                break;
            }

            case ControlCommandType::PRINT: {
                // print writes the values of its signals, as in ngspice, and
                // the output files keep every signal: they go to the .PRINT
                // table of the analysis named first (print ac v(out)), else of
                // the last analysis command before it, else of every analysis
                if (cmd.args.empty()) {
                    break;
                }
                auto args = cmd.args;
                if (!bindings.expand_arguments(args)) break;
                std::string first_arg = args[0];
                std::transform(first_arg.begin(), first_arg.end(), first_arg.begin(), ::tolower);
                std::size_t signal_start = 0;
                std::string analysis = bindings.last_analysis;
                if (first_arg == "dc" || first_arg == "tran" || first_arg == "ac") {
                    analysis = first_arg;
                    signal_start = 1;
                }
                for (const auto& signal : waveform_arguments(args, signal_start)) {
                    if (analysis.empty() || analysis == "dc") config.output.print_dc_signals.push_back(signal);
                    if (analysis.empty() || analysis == "tran") config.output.print_tran_signals.push_back(signal);
                    if (analysis.empty() || analysis == "ac") config.output.print_ac_signals.push_back(signal);
                }
                break;
            }

            // The analysis commands mean what their directives mean: dc, ac
            // and tran are read by the parsers of .DC, .AC and .TRAN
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
            case ControlCommandType::OP:
                config.op_requested = true;
                config.control_sweeps.order.push_back(
                    {AnalysisRequest::Kind::OP, 0, 1, bindings.alterations.size()});
                bindings.begin_plot();
                bindings.last_analysis = "op";
                break;

            case ControlCommandType::TF:
                request_analysis(".TF", cmd, "tf");
                break;

            case ControlCommandType::NOISE:
                request_analysis(".NOISE", cmd, "noise");
                break;

            case ControlCommandType::PZ:
                request_analysis(".PZ", cmd, "pz");
                break;

            case ControlCommandType::SP:
                request_analysis(".SP", cmd, "sp");
                break;

            case ControlCommandType::SENS:
                request_analysis(".SENS", cmd);
                break;

            case ControlCommandType::MEAS:
                // meas <analysis> <name> <measure>: read as a .MEASURE line
                request_analysis(".MEAS", cmd);
                break;

            case ControlCommandType::ALTER:
                alter_control_device(cmd.args, bindings, evaluator, circuit);
                break;

            case ControlCommandType::RUN:
                // The analyses of the netlist's lines, here
                if (bindings.lines.run(config, bindings.alterations.size())) {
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
                spdlog::info("SET command recognized (not executed in this phase)");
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
                    auto word = *it;
                    if (bindings.expand(word)) values.push_back(std::move(word));
                }
                spdlog::info("FOREACH: var={}, values={}", loop_var, values.size());

                // Execute loop body for each value
                for (const auto& value_str : values) {
                    try {
                        bind_foreach_word(bindings, loop_var, value_str, variables, evaluator, config);
                        const size_t levels = execute_loop_body(i, static_cast<size_t>(end_index));
                        if (levels > 1) return levels - 1;
                        if (levels == 1) break;
                    } catch (const ParseError&) {
                        throw;
                    } catch (const std::exception& e) {
                        spdlog::error("FOREACH iteration failed for value '{}': {}", value_str, e.what());
                    }
                }

                // Skip to END
                i = static_cast<size_t>(end_index);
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
                const int MAX_ITERATIONS = 10000;
                int iteration = 0;

                while (iteration < MAX_ITERATIONS) {
                    try {
                        // DOWHILE enters the body once before evaluating its condition.
                        if (!post_test || iteration > 0) {
                            auto current = condition;
                            if (!bindings.expand(current) ||
                                evaluator.evaluate(control_comparisons(current)) == 0.0) break;
                        }

                        spdlog::debug("  {} iteration {}", name, iteration);

                        const size_t levels = execute_loop_body(i, static_cast<size_t>(end_index));
                        if (levels > 1) return levels - 1;
                        if (levels == 1) break;

                        iteration++;
                    } catch (const ParseError&) {
                        throw;
                    } catch (const std::exception& e) {
                        spdlog::error("{} iteration {} failed: {}", name, iteration, e.what());
                        break;
                    }
                }

                if (iteration >= MAX_ITERATIONS) {
                    spdlog::warn("{} loop exceeded maximum iterations ({})", name, MAX_ITERATIONS);
                }

                // Skip to END
                i = static_cast<size_t>(end_index);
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

                        const size_t levels = execute_loop_body(i, static_cast<size_t>(end_index));
                        if (levels > 1) return levels - 1;
                        if (levels == 1) break;
                    } catch (const ParseError&) {
                        throw;
                    } catch (const std::exception& e) {
                        spdlog::error("REPEAT iteration {} failed: {}", iteration, e.what());
                        break;
                    }
                }

                // Skip to END
                i = static_cast<size_t>(end_index);
                break;
            }

            case ControlCommandType::BREAK: {
                size_t levels = 1;
                if (!cmd.args.empty()) {
                    // ngspice-47 reads the leading decimal digits of the first argument.
                    const auto& token = cmd.args.front();
                    const auto parsed = std::from_chars(token.data(), token.data() + token.size(), levels);
                    if (parsed.ec == std::errc::result_out_of_range) levels = std::numeric_limits<size_t>::max();
                    if (parsed.ec == std::errc::invalid_argument) levels = 0;
                    if (cmd.args.size() > 1) spdlog::warn("BREAK ignores arguments after '{}'", token);
                }
                if (levels == 0) {
                    spdlog::warn("BREAK with zero levels has no effect");
                } else {
                    if (levels > depth) spdlog::warn("BREAK requests {} levels at loop depth {}", levels, depth);
                    if (depth > 0) return std::min(levels, depth);
                }
                break;
            }

            case ControlCommandType::QUIT:
                // quit and exit end the block: ngspice leaves here, so what
                // follows is not read. The requests before it run, and the
                // directives of the netlist, whatever the block holds.
                spdlog::info("QUIT: the rest of the .CONTROL block is skipped");
                return kLeaveControlBlock;

            default:
                spdlog::warn("Unknown command type: {}", cmd.raw_command);
                break;
        }
    }
    return 0;
}

static void execute_control_commands(
    ControlBlock& control_block,
    parser::ExpressionEvaluator& evaluator,
    SimulationConfig& config,
    circuit::CircuitGraph& circuit,
    ControlAlterations& alterations,
    LineAnalyses& lines)
{
    if (!control_block.enabled || control_block.commands.empty()) {
        return;
    }

    spdlog::info("Executing .CONTROL block with {} commands", control_block.commands.size());
    ControlBindings bindings(alterations, lines);

    execute_commands_range(control_block.commands, 0, control_block.commands.size(), 0, evaluator,
                           config, control_block.variables, bindings, circuit);
    spdlog::info(".CONTROL block execution complete");
}

//==============================================================================
// .LIB Section Selection Preprocessor
//==============================================================================

/// Extract a specific section from a library file
/// Searches for .LIB section_name ... .ENDL blocks
static std::string extract_lib_section(
    const std::string& content,
    const std::string& section_name)
{
    std::istringstream input(content);
    std::ostringstream output;
    std::string line;
    bool inside_section = false;
    bool found_section = false;

    while (std::getline(input, line)) {
        const std::string trimmed = util::trim_copy(line);

        // Check for .LIB directive
        if (trimmed.size() >= 4) {
            std::string directive_upper = trimmed.substr(0, std::min<size_t>(5, trimmed.size()));
            std::transform(directive_upper.begin(), directive_upper.end(),
                         directive_upper.begin(), ::toupper);

            if (directive_upper == ".LIB " || directive_upper.substr(0, 4) == ".LIB") {
                // Extract section name
                std::string lib_section = trimmed.substr(4);
                lib_section.erase(lib_section.begin(), std::find_if(lib_section.begin(), lib_section.end(), [](unsigned char ch) {
                    return !std::isspace(ch);
                }));
                lib_section.erase(std::find_if(lib_section.rbegin(), lib_section.rend(), [](unsigned char ch) {
                    return !std::isspace(ch);
                }).base(), lib_section.end());

                // Case-insensitive section name comparison
                std::string lib_section_upper = lib_section;
                std::string target_section_upper = section_name;
                std::transform(lib_section_upper.begin(), lib_section_upper.end(),
                             lib_section_upper.begin(), ::toupper);
                std::transform(target_section_upper.begin(), target_section_upper.end(),
                             target_section_upper.begin(), ::toupper);

                if (lib_section_upper == target_section_upper) {
                    inside_section = true;
                    found_section = true;
                    continue;  // Don't output .LIB directive
                }
            } else if (trimmed.size() >= 5 && directive_upper == ".ENDL") {
                if (inside_section) {
                    inside_section = false;
                    continue;  // Don't output .ENDL directive
                }
            }
        }

        // Output lines inside the target section
        if (inside_section) {
            output << line << '\n';
        }
    }

    if (!found_section) {
        throw std::runtime_error(
            fmt::format("Library section '{}' not found", section_name));
    }

    return output.str();
}

/// The library sections being inserted, each a file and the upper-case name
/// of its section ("" for a whole file). A section that is already being
/// inserted would never end; another section of the same file is fine.
using LibraryChain = std::set<std::pair<std::filesystem::path, std::string>>;

/// Preprocess .LIB directives with optional section selection
static std::string preprocess_lib_sections(
    const std::string& content,
    const std::filesystem::path& base_path,
    LibraryChain& inserting,
    int depth = 0)
{
    // Depth limit: 10 levels max (ngspice-compatible)
    constexpr int MAX_LIB_DEPTH = 10;
    if (depth > MAX_LIB_DEPTH) {
        throw std::runtime_error(
            fmt::format("Library include depth limit exceeded (max {})", MAX_LIB_DEPTH));
    }

    std::istringstream input(content);
    std::ostringstream output;
    std::string line;
    int line_number = 0;

    while (std::getline(input, line)) {
        ++line_number;

        std::string trimmed = line;
        trimmed.erase(trimmed.begin(), std::find_if(trimmed.begin(), trimmed.end(), [](unsigned char ch) {
            return !std::isspace(ch);
        }));
        trimmed.erase(std::find_if(trimmed.rbegin(), trimmed.rend(), [](unsigned char ch) {
            return !std::isspace(ch);
        }).base(), trimmed.end());

        // Check for .LIB directive
        if (trimmed.size() >= 4) {
            std::string directive_upper = trimmed.substr(0, 4);
            std::transform(directive_upper.begin(), directive_upper.end(),
                         directive_upper.begin(), ::toupper);

            if (directive_upper == ".LIB") {
                // Extract filepath and optional section
                std::string args = trimmed.substr(4);
                args.erase(args.begin(), std::find_if(args.begin(), args.end(), [](unsigned char ch) {
                    return !std::isspace(ch);
                }));
                args.erase(std::find_if(args.rbegin(), args.rend(), [](unsigned char ch) {
                    return !std::isspace(ch);
                }).base(), args.end());

                if (args.empty()) {
                    throw ParseError("Invalid .LIB syntax: missing filepath", line_number);
                }

                const auto library = read_library_reference(args);
                const std::string& filepath_str = library.path;
                const std::string& section_name = library.section;

                if (filepath_str.empty()) {
                    throw ParseError("Invalid .LIB syntax: empty filepath", line_number);
                }

                // Resolve filepath (absolute or relative to base_path)
                std::filesystem::path lib_path(filepath_str);
                if (!lib_path.is_absolute()) {
                    lib_path = base_path / lib_path;
                }

                // Canonicalize path
                std::filesystem::path canonical_path;
                try {
                    canonical_path = std::filesystem::canonical(lib_path);
                } catch (const std::filesystem::filesystem_error& e) {
                    throw ParseError(
                        fmt::format("Cannot resolve library path '{}': {}",
                                  lib_path.string(), e.what()),
                        line_number);
                }

                // Check for circular includes: the same section of the same file
                std::string section_upper = section_name;
                std::transform(section_upper.begin(), section_upper.end(), section_upper.begin(),
                               [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
                const auto key = std::make_pair(canonical_path, section_upper);
                if (inserting.count(key)) {
                    throw ParseError(
                        section_name.empty()
                            ? fmt::format("Circular library include detected: '{}'",
                                          canonical_path.string())
                            : fmt::format("Circular library include detected: section '{}' of '{}'",
                                          section_name, canonical_path.string()),
                        line_number);
                }

                // Check if file exists
                if (!std::filesystem::exists(canonical_path)) {
                    throw ParseError(
                        fmt::format("Library file not found: '{}'", canonical_path.string()),
                        line_number);
                }

                // Check if readable
                if (!std::filesystem::is_regular_file(canonical_path)) {
                    throw ParseError(
                        fmt::format("Library path is not a regular file: '{}'", canonical_path.string()),
                        line_number);
                }

                // Read library file
                std::ifstream lib_file(canonical_path);
                if (!lib_file) {
                    throw ParseError(
                        fmt::format("Cannot open library file: '{}'", canonical_path.string()),
                        line_number);
                }

                std::string file_content = read_netlist_file(lib_file, false);

                // Extract section if specified
                if (!section_name.empty()) {
                    spdlog::debug("Loading library section '{}' from: {} (depth {})",
                                section_name, canonical_path.string(), depth);
                    try {
                        file_content = extract_lib_section(file_content, section_name);
                    } catch (const std::exception& e) {
                        throw ParseError(
                            fmt::format("Failed to extract section '{}' from '{}': {}",
                                      section_name, canonical_path.string(), e.what()),
                            line_number);
                    }
                } else {
                    spdlog::debug("Loading entire library file: {} (depth {})",
                                canonical_path.string(), depth);
                }

                // Recursively preprocess library file, with this section on
                // the chain while it is inserted (it may be inserted again in
                // a different branch)
                inserting.insert(key);
                std::string processed_content = preprocess_lib_sections(
                    file_content,
                    canonical_path.parent_path(),
                    inserting,
                    depth + 1);
                inserting.erase(key);

                // Output processed content
                output << processed_content;

                continue;  // Skip original .LIB directive
            }
        }

        // Regular line - output as-is
        output << line << '\n';
    }

    return output.str();
}

//==============================================================================
// PEGTL Grammar Definition (Simplified line-by-line approach)
//==============================================================================
namespace grammar {

// Line content (everything except newline)
struct line_content : pegtl::star<pegtl::not_one<'\n', '\r'>> {};

// Line with newline
struct content_line : pegtl::seq<line_content, pegtl::eol> {};

// Netlist structure: first line is title, then other lines, then EOF
struct netlist : pegtl::seq<
    content_line,  // Title line
    pegtl::star<content_line>,  // Other lines
    pegtl::eof
> {};

} // namespace grammar

//==============================================================================
// Parse State
//==============================================================================
class TimedSourceWaveform;
struct ParseState {
    // Top-level sources that need a .control tran not yet read.
    std::vector<std::shared_ptr<TimedSourceWaveform>>* pending_source_times = nullptr;
    circuit::CircuitGraph* circuit = nullptr;
    ExpressionEvaluator* evaluator = nullptr;
    SimulationConfig* config = nullptr;  // NEW: Simulation configuration
    std::size_t line_number = 1;

    // The sweeps of the lines .DC, .TRAN and .AC, each an analysis of its own
    std::vector<DCSweepConfig> dc_lines;
    std::vector<SimulationConfig::Transient> tran_lines;
    std::vector<SimulationConfig::AC> ac_lines;
    bool has_mc_line = false;

    // The reference temperature for elements with no model card of their own.
    Real default_tnom_kelvin() const {
        return core::celsius_to_kelvin(config->nominal_temperature_celsius.value_or(27.0));
    }

    // Subcircuit parsing state
    std::optional<circuit::SubcircuitDefinition> current_subcircuit;
    bool inside_subcircuit = false;

    // Elements whose model or subcircuit had not been read yet, with their
    // line numbers. They are parsed again after the whole netlist has been
    // read.
    std::vector<std::pair<std::string, std::size_t>> deferred_elements;
    bool resolving_deferred = false;
    // The .MODEL cards whose name is a type keyword of an element line (NPN,
    // NMOS, NMF, ...), in upper case (read_model_context)
    std::set<std::string> keyword_named_cards;
    // The .MODEL cards of the current body that each instance reads with its
    // own parameters (keep_card_for_instances): the names as written, by name
    // in upper case
    std::map<std::string, std::string> instance_cards;
    std::set<std::string> warned_directives;  // each named in one warning
    std::set<std::string> warned_card_names;  // "<what>: <name>", each in one warning
    // The parameters that the .FUNC bodies of a B expression see: the
    // instance's in a subcircuit body (SubstitutedLine::parameters), else
    // the global ones
    const std::map<std::string, Real>* function_parameters = nullptr;

    // M of the subcircuit instances around a body line, multiplied together;
    // and the equal elements in parallel that the element being read stands
    // for, that times the M of its own line (parse_element)
    Real instance_copies = 1.0;
    Real copies = 1.0;
};

// Thrown by an element parser when the element names a model or a
// subcircuit that has not been read. A .MODEL line and a .SUBCKT definition
// apply to the whole netlist wherever they stand, so process_line puts the
// element aside and parses it again at the end; only then is a missing
// definition an error.
class UnresolvedDefinition : public ParseError {
public:
    using ParseError::ParseError;
};

// The letter that gives an element's type, in upper case: the first of its
// name, or of the last part of a name in a subcircuit (X1.Vs is a V); 0 for an
// empty name
static char element_letter(const std::string& name) {
    const auto dot = name.rfind('.');
    const std::size_t first = (dot == std::string::npos) ? 0 : dot + 1;
    return first < name.size() ? static_cast<char>(std::toupper(static_cast<unsigned char>(name[first]))) : '\0';
}

// The value of a token on an element line: a brace expression, evaluated with
// the parameters read so far, or a number with an optional scale factor. A
// '{' without its '}' at the end of the token is an error, as in ngspice-47
// ("Closing \"}\" not found"), not the expression without its last character.
static Real read_element_value(const std::string& token, ParseState& state) {
    if (!token.empty() && token.front() == '{') {
        if (token.size() < 2 || token.back() != '}') {
            throw ParseError(fmt::format("closing '}}' not found in '{}'", token),
                             state.line_number);
        }
        return state.evaluator->evaluate(token.substr(1, token.size() - 2));
    }
    return parse_value_with_unit(token);
}

// AREA of a D, Q, J or Z line, by name or as the bare number after the model
static bool is_positional_area(const std::string& token) {
    return token.find('=') == std::string::npos && !util::equals_icase(token, "OFF");
}
static Real read_area(const std::string& token, const std::string& name, ParseState& state) {
    const Real area = read_element_value(token, state);
    if (!(area > 0.0) || !std::isfinite(area)) {
        throw ParseError(fmt::format("{}: the area must be positive", name), state.line_number);
    }
    return area;
}

static Real require_positive_copies(Real copies, const std::string& name, const ParseState& state) {
    if (!(copies > 0.0) || !std::isfinite(copies)) {
        throw ParseError(fmt::format("{}: M must be positive", name), state.line_number);
    }
    return copies;
}

//==============================================================================
// PEGTL Actions
//==============================================================================
template<typename Rule>
struct action {};


// The frequency sweep <DEC|LIN|OCT> <points> <fstart> <fstop> at
// tokens[first] onwards, as .AC and .NOISE give it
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

static void parse_ac_directive(const std::vector<std::string>& tokens, ParseState& state) {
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
static void parse_sp_directive(const std::vector<std::string>& tokens, ParseState& state) {
    if (tokens.size() < 5) {
        throw ParseError("Invalid .SP syntax: .SP <DEC|LIN|OCT> <num_points> <start_freq> <stop_freq>",
                         state.line_number);
    }
    const auto sweep = read_ac_sweep(tokens, 1, {}, state);
    auto& sparam = state.config->sparam;
    if (sparam.enabled) spdlog::warn("Line {}: only the last .SP is run", state.line_number);
    sparam.sweep_type = util::to_upper_copy(tokens[1]);
    sparam.num_points = sweep.num_points;
    sparam.start_freq = sweep.start_freq;
    sparam.stop_freq = sweep.stop_freq;
    sparam.enabled = true;
    if (tokens.size() > 5 && parse_value_with_unit(tokens[5]) != 0.0) {
        spdlog::warn("Line {}: .SP does not compute the noise parameters", state.line_number);
    }
}

// .NOISE V(<out>[,<ref>]) <source> <DEC|LIN|OCT> <points> <fstart> <fstop>
// [<points per summary>], as ngspice's: the output noise at V(out, ref) and
// the input-referred noise at the source over the sweep (NoiseSolver).
// The points per summary, which ngspice uses for its per-device summary,
// are not used.
static void parse_noise_directive(const std::vector<std::string>& tokens, ParseState& state) {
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
    noise.enabled = true;
    if (state.config->noise.enabled)
        state.config->earlier_noise.push_back(std::move(state.config->noise));
    state.config->noise = std::move(noise);
}

static bool parse_dc_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // Parse .DC directive (DC Sweep)
    // Syntax 1D: .DC source_name start stop step
    // Syntax 2D: .DC source1 start1 stop1 step1 source2 start2 stop2 step2
    // Example 1D: .DC V1 0 10 1
    // Example 2D: .DC V1 0 5 0.5 V2 0 3 1

    // Skip if incomplete (for backward compatibility with existing tests)
    if (tokens.size() < 5) {
        spdlog::warn("Skipping incomplete .DC directive at line {} (expected: .DC source start stop step)",
                    state.line_number);
        return false;
    }

    // A sweep is four values, and a nested sweep four more. Any other count
    // is an error, as in ngspice-47 ("Bad syntax" for .dc V1 0 1 0.5 V2 0 1),
    // not a sweep with the rest of the line dropped.
    if (tokens.size() != 5 && tokens.size() != 9) {
        throw ParseError(
            fmt::format("Invalid .DC: {} values; a sweep is <source> <start> <stop> <step>, "
                        "and a nested sweep four more",
                        tokens.size() - 1),
            state.line_number);
    }

    // Parse primary sweep (required)
    auto primary_sweep = std::make_shared<DCSweepConfig>();
    primary_sweep->source_name = tokens[1];
    primary_sweep->start_value = parse_value_with_unit(tokens[2]);
    primary_sweep->stop_value = parse_value_with_unit(tokens[3]);
    primary_sweep->step_value = parse_value_with_unit(tokens[4]);
    primary_sweep->nested_sweep = nullptr;  // Will be set if 2D sweep

    // Validate primary sweep
    if (primary_sweep->step_value == 0.0) {
        throw ParseError(fmt::format("Invalid .DC: step value cannot be zero"),
                        state.line_number);
    }

    // Check for nested sweep (2D)
    if (tokens.size() == 9) {
        // Parse secondary sweep
        auto nested_sweep = std::make_shared<DCSweepConfig>();
        nested_sweep->source_name = tokens[5];
        nested_sweep->start_value = parse_value_with_unit(tokens[6]);
        nested_sweep->stop_value = parse_value_with_unit(tokens[7]);
        nested_sweep->step_value = parse_value_with_unit(tokens[8]);
        nested_sweep->nested_sweep = nullptr;  // No 3D sweeps supported

        // Validate nested sweep
        if (nested_sweep->step_value == 0.0) {
            throw ParseError(fmt::format("Invalid .DC: nested step value cannot be zero"),
                            state.line_number);
        }

        primary_sweep->nested_sweep = nested_sweep;

        spdlog::info("Parsed .DC (2D): primary={} [{}, {}, step={}], nested={} [{}, {}, step={}]",
                    primary_sweep->source_name,
                    primary_sweep->start_value, primary_sweep->stop_value, primary_sweep->step_value,
                    nested_sweep->source_name,
                    nested_sweep->start_value, nested_sweep->stop_value, nested_sweep->step_value);
    } else {
        spdlog::info("Parsed .DC (1D): source={}, start={}, stop={}, step={}",
                    primary_sweep->source_name,
                    primary_sweep->start_value, primary_sweep->stop_value, primary_sweep->step_value);
    }

    // Store DC sweep configuration
    state.config->dc_sweep = *primary_sweep;
    state.config->dc_sweep_enabled = true;

    return true;
}

static bool parse_tran_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // Parse .TRAN directive (Transient analysis)
    // Syntax: .TRAN TSTEP TSTOP [TSTART [TMAX]] [UIC]
    // Example: .tran 0.1m 5m
    // Example: .tran 1u 100u 0 0.5u
    // Example: .tran 0.5m 50m UIC

    if (tokens.size() < 3) {
        spdlog::warn("Skipping incomplete .TRAN directive at line {} (expected: .TRAN tstep tstop [tstart] [tmax] [UIC])",
                    state.line_number);
        return false;
    }

    // Helper to check if a token is the UIC flag
    auto is_uic = [](const std::string& s) {
        std::string upper = s;
        std::transform(upper.begin(), upper.end(), upper.begin(), ::toupper);
        return upper == "UIC";
    };

    // Collect numeric tokens (skip UIC flag)
    std::vector<std::string> numeric_tokens;
    bool has_uic = false;
    for (size_t i = 1; i < tokens.size(); ++i) {
        if (is_uic(tokens[i])) {
            has_uic = true;
        } else {
            numeric_tokens.push_back(tokens[i]);
        }
    }

    if (numeric_tokens.size() < 2) {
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

static bool run_control_analysis(const std::string& directive, const std::vector<std::string>& args,
                                 parser::ExpressionEvaluator& evaluator, SimulationConfig& config,
                                 circuit::CircuitGraph& circuit, ControlAlterations& edits) {
    std::vector<std::string> tokens{directive};
    tokens.insert(tokens.end(), args.begin(), args.end());
    ParseState state;
    state.circuit = &circuit;
    state.evaluator = &evaluator;
    state.config = &config;
    state.line_number = 0;
    using Kind = AnalysisRequest::Kind;
    const auto record = [&](Kind kind, std::size_t index, std::size_t count = 1) {
        config.control_sweeps.order.push_back({kind, index, count, edits.size()});
    };
    if (directive == ".MEAS") {
        parse_measure_directive(tokens, state);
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
        parse_sp_directive(tokens, state);
        LineAnalyses::request_sparam(config, edits.size());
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
    } else {
        if (!parse_tran_directive(tokens, state)) return false;
        record(Kind::TRAN, config.control_sweeps.tran.size());
        config.control_sweeps.tran.push_back({config.transient, config.output.print_tran_signals.size(),
                                              config.measures.size()});
    }
    return true;
}

static void parse_options_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // Parse .OPTION directive (ngspice-compatible)
    // Syntax: .OPTION optname=value optname=value ...
    // Supported options:
    //   Integration methods: method=trap|gear|euler|bdf2|bdf3|gear2|gear3|tr_bdf2|ndf2|auto
    //   Error estimation: error_est=physical|predictor_corrector|combined
    //   Tolerances: trtol, chgtol, abstol, reltol, vntol, lte_abstol, lte_reltol
    //   Iteration limits: itl1, itl2, itl4
    //   Numerical stability and temperatures: gmin, cshunt, temp, tnom
    //   Integration parameters: maxord (1-6)
    //   Source Stepping: source_stepping, source_steps, source_start
    //   Gmin Stepping: gmin_stepping, gmin_steps, gmin_start, gmin_end
    //   Voltage Limiting: voltage_limiting

    for (size_t i = 1; i < tokens.size(); ++i) {
        std::string option = tokens[i];

        // Find '=' separator
        size_t eq_pos = option.find('=');
        if (eq_pos == std::string::npos) {
            spdlog::warn("Skipping malformed .OPTION parameter (no '='): {}", option);
            continue;
        }

        std::string opt_name = option.substr(0, eq_pos);
        std::string opt_value = option.substr(eq_pos + 1);

        // Convert option name to lowercase for comparison
        std::transform(opt_name.begin(), opt_name.end(), opt_name.begin(), ::tolower);
        std::transform(opt_value.begin(), opt_value.end(), opt_value.begin(), ::tolower);

        // Parse integration method
        if (opt_name == "method") {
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
        } else if (opt_name == "tnom") {
            // read_model_context reads the top-level option before creating any device.
            if (state.inside_subcircuit) {
                spdlog::warn("Line {}: .OPTIONS TNOM inside a .SUBCKT is ignored", state.line_number);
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
        else {
            spdlog::warn("Unknown .OPTION parameter: {}", opt_name);
        }
    }

    spdlog::debug("Parsed .OPTION directive with {} parameters", tokens.size() - 1);
}

static void parse_ic_directive(const std::vector<std::string>& tokens, ParseState& state) {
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

static void parse_nodeset_directive(const std::vector<std::string>& tokens, ParseState& state) {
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

static void parse_print_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // Parse .PRINT directive (Selective signal output)
    // Syntax: .PRINT dc|tran|ac signal1 signal2 ...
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
        spdlog::warn("Invalid .PRINT syntax (expected: .PRINT dc|tran|ac signal1 signal2 ...)");
        return;
    }

    std::string analysis_type = tokens[1];
    std::transform(analysis_type.begin(), analysis_type.end(), analysis_type.begin(), ::tolower);

    // Validate analysis type
    if (analysis_type != "dc" && analysis_type != "tran" && analysis_type != "ac") {
        spdlog::warn("Invalid .PRINT analysis type: {} (expected dc|tran|ac)", analysis_type);
        return;
    }

    // .PRINT DC, .PRINT TRAN and .PRINT AC are recorded as directives of
    // their own (SimulationConfig::directives_read), since a program may
    // print one kind and not another
    std::string kind = analysis_type;
    util::to_upper_inplace(kind);
    state.config->directives_read.insert(".PRINT " + kind);

    const auto signals = waveform_arguments(tokens, 2);
    for (const auto& signal : signals) {

        // Store signal in config (analysis type is implicit, can be extracted later)
        state.config->output.print_signals.push_back(signal);
        if (analysis_type == "tran") {
            state.config->output.print_tran_signals.push_back(signal);
        } else if (analysis_type == "dc") {
            state.config->output.print_dc_signals.push_back(signal);
        } else {
            state.config->output.print_ac_signals.push_back(signal);
        }
        spdlog::debug("Added .PRINT signal: {}", signal);
    }

    spdlog::debug("Parsed .PRINT {} directive with {} signals", analysis_type, signals.size());
}

static void parse_save_directive(const std::vector<std::string>& tokens, ParseState& state) {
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

static void parse_global_directive(const std::vector<std::string>& tokens, ParseState& state) {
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

// The value of a global .PARAM assignment, a number or an expression in
// braces or not (util::read_parameter_value), with the constants of every
// expression, the parameters given and the .FUNC functions
static Real evaluate_param_value(const std::string& value_str, const std::map<std::string, Real>& params,
                                 const SimulationConfig& config) {
    // The constants of every expression, the parameters known so far and
    // the .FUNC functions
    exprtk::symbol_table<Real> symbol_table;
    for (const auto& constant : util::kExpressionConstants) {
        symbol_table.add_constant(constant.name, constant.value);
    }
    for (const auto& [name, value] : params) {
        // Check ExprTk return value
        if (!symbol_table.add_constant(name, value)) {
            spdlog::warn(".PARAM: Failed to add constant '{}' to symbol table", name);
        }
    }

    util::ExpressionFunctions functions(config.global_funcs, params, &config.random);
    functions.add_to(symbol_table);

    auto evaluate = [&](const std::string& expr) -> Real {
        return functions.evaluate(expr, symbol_table, fmt::format("Failed to parse .PARAM expression '{}'", expr));
    };
    return util::read_parameter_value(value_str, evaluate);
}

static StepConfig read_step_config(const std::vector<std::string>& tokens, std::size_t line_number) {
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
    }

    if (step_config.sweep_type == StepType::DEC || step_config.sweep_type == StepType::OCT) {
        if (step_config.start_value <= 0 || step_config.stop_value <= 0) {
            throw ParseError("Invalid .STEP: start and stop values must be positive for DEC/OCT sweep",
                            line_number);
        }
        if (step_config.step_value < 1) {
            throw ParseError("Invalid .STEP: points per decade/octave must be >= 1",
                            line_number);
        }
    }

    return step_config;
}

static Real first_step_value(const StepConfig& step) {
    return step.sweep_type == StepType::LIST ? step.list_values.front() : step.start_value;
}

static void parse_step_directive(const std::vector<std::string>& tokens, ParseState& state) {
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

static void parse_sens_directive(const std::vector<std::string>& tokens, ParseState& state) {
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
            throw ParseError(fmt::format("Invalid .SENS output: {} (expected v(node), v(node,node) or i(source))",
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
static void parse_measure_directive(const std::vector<std::string>& tokens, ParseState& state) {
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
    const auto analysis = kAnalyses.find(util::to_upper_copy(tokens[1]));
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
        std::istringstream stream(packed);
        std::string word;
        std::string goals;
        while (stream >> word) {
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
    auto is_signal = [with_parts](const std::string& word) {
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

    // TRIG or TARG from words[i] on: AT=<t>, or a signal with VAL, TD and an edge
    auto trig_or_targ = [&](std::string& signal, Real& value, MeasureEdge& edge_kind,
                            int& occurrence, std::optional<Real>& td, std::optional<Real>& at) {
        bool has_value = false;
        if (i < words.size() && is_signal(words[i])) {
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
        const auto close = words[i].find(")=");
        if (close == std::string::npos) {
            return false;
        }
        const std::string signal = words[i].substr(0, close + 1);
        const std::string right = words[i].substr(close + 2);
        if (!is_signal(signal)) {
            return false;
        }
        measure.when_signal = signal;
        // One pair of parentheses that closes at the end, as v(a) or v(a,b)
        const bool right_is_one_signal = is_signal(right) &&
                                         std::count(right.begin(), right.end(), '(') == 1 &&
                                         right.find(')') == right.size() - 1;
        // A value first: what evaluates is a value, also a call that has
        // the form of a signal, as if(...) or a .FUNC named vlim(...) in AC
        if (const auto value = number(right)) {
            measure.when_value = *value;
        } else if (right_is_one_signal) {
            // The two signals cross where their difference crosses 0
            measure.when_against = right;
            measure.when_value = 0.0;
        } else if (right.size() > 7 && util::equals_icase(right.substr(0, 4), "par(") &&
                   right.back() == ')' &&
                   ((right[4] == '\'' && right[right.size() - 2] == '\'') ||
                    (right[4] == '{' && right[right.size() - 2] == '}'))) {
            measure.expression = right.substr(5, right.size() - 7);
        } else {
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
        read = trig_or_targ(measure.trig_signal, measure.trig_value, measure.trig_edge,
                            measure.trig_occurrence, measure.trig_td, measure.trig_at) &&
               i < words.size() && util::to_upper_copy(words[i]) == "TARG";
        if (read) {
            ++i;
            read = trig_or_targ(measure.targ_signal, measure.targ_value, measure.targ_edge,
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
        if (a && a->first == "AT" && number(a->second) && i + 1 == words.size()) {
            measure.at = *number(a->second);
            read = true;
        } else if (i < words.size() && util::to_upper_copy(words[i]) == "WHEN") {
            ++i;
            read = when();
        }
    } else {
        static const std::map<std::string, MeasureType> kOverARange = {
            {"MAX", MeasureType::MAX},       {"MIN", MeasureType::MIN},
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

static void parse_temp_directive(const std::vector<std::string>& tokens, ParseState& state) {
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

static void parse_mc_directive(const std::vector<std::string>& tokens, ParseState& state) {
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

static void parse_tf_directive(const std::vector<std::string>& tokens, ParseState& state) {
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

static void parse_four_directive(const std::vector<std::string>& tokens, ParseState& state) {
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
        bool valid_signal = false;
        if (signal.size() >= 4) {
            const char kind = static_cast<char>(std::tolower(static_cast<unsigned char>(signal[0])));
            if ((kind == 'v' || kind == 'i') && signal[1] == '(' && signal.back() == ')') {
                valid_signal = true;
            }
        }
        if (!valid_signal) {
            throw ParseError(fmt::format("Invalid .FOUR signal format: {} (expected v(node), v(node,node) or i(source))", signal),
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

static void parse_pz_directive(const std::vector<std::string>& tokens, ParseState& state) {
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

static void parse_disto_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // Parse .DISTO directive (Distortion analysis)
    // Syntax: .DISTO RLOAD INTER [SKEW]
    // Example: .DISTO 1k 0        (harmonic distortion only)
    // Example: .DISTO 10k 1       (intermodulation distortion only)
    // Example: .DISTO 1k 2 1.1    (both, with skew=1.1)
    // INTER: 0=harmonic, 1=intermodulation, 2=both
    // SKEW: F2/F1 ratio for IMD (optional, default=1.0)
    if (tokens.size() < 3) {
        throw ParseError("Invalid .DISTO syntax: .DISTO RLOAD INTER [SKEW]",
                        state.line_number);
    }

    // Parse RLOAD
    Real rload = parse_value_with_unit(tokens[1]);
    if (rload <= 0.0) {
        throw ParseError("Invalid .DISTO: RLOAD must be positive",
                        state.line_number);
    }

    // Parse INTER (analysis mode)
    int inter_value;
    try {
        inter_value = std::stoi(tokens[2]);
    } catch (const std::invalid_argument& e) {
        throw ParseError(fmt::format("Invalid .DISTO INTER value '{}': not a valid integer (expected 0, 1, or 2)", tokens[2]),
                        state.line_number);
    } catch (const std::out_of_range& e) {
        throw ParseError(fmt::format("Invalid .DISTO INTER value '{}': value out of range (expected 0, 1, or 2)", tokens[2]),
                        state.line_number);
    }

    SimulationConfig::Distortion::AnalysisMode mode;
    if (inter_value == 0) {
        mode = SimulationConfig::Distortion::AnalysisMode::HARMONIC;
    } else if (inter_value == 1) {
        mode = SimulationConfig::Distortion::AnalysisMode::INTERMODULATION;
    } else if (inter_value == 2) {
        mode = SimulationConfig::Distortion::AnalysisMode::BOTH;
    } else {
        throw ParseError(fmt::format("Invalid .DISTO INTER value: {} (expected 0, 1, or 2)", inter_value),
                        state.line_number);
    }

    // Parse optional SKEW
    Real skew = 1.0;
    if (tokens.size() >= 4) {
        skew = parse_value_with_unit(tokens[3]);
        if (skew <= 0.0) {
            throw ParseError("Invalid .DISTO: SKEW must be positive",
                            state.line_number);
        }
    }

    // Store configuration
    state.config->distortion.rload = rload;
    state.config->distortion.mode = mode;
    state.config->distortion.f2_f1_ratio = skew;
    state.config->distortion.enabled = true;

    spdlog::info("Parsed .DISTO: rload={} Ω, mode={}, skew={}",
                rload, inter_value, skew);

}

// Makes a voltage source of the circuit a port of the S-parameter analysis
// (SParameterSolver): its resistance z0 lies in series with it in every
// analysis, as for ngspice-47's sources with portnum (run 2026-12-24).
static void make_port(const std::string& source, Real number, const std::string& np, const std::string& nn,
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

static void parse_port_directive(const std::vector<std::string>& tokens, ParseState& state) {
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

static void parse_wcase_directive(const std::vector<std::string>& tokens, ParseState& state) {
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

static void parse_optimize_directive(const std::vector<std::string>& tokens, ParseState& state) {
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
static void parse_func_directive(const std::string& line, ParseState& state) {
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

// The models of the scope that a .MODEL line stands in
static std::map<std::string, ModelDefinition>& model_scope(ParseState& state) {
    return state.inside_subcircuit ? state.config->subcircuit_models[state.current_subcircuit->name]
                                   : state.config->models;
}

// Whether the scope of a .MODEL line has a card of that name already, which
// is then used; the line is named in a warning
static bool warn_if_model_defined(const std::string& model_name, ParseState& state) {
    const auto warn = [&](const std::string& earlier) {
        spdlog::warn("Line {}: model {} is defined again{}; the first definition is used",
                     state.line_number, earlier,
                     state.inside_subcircuit
                         ? fmt::format(" in .SUBCKT {}", state.current_subcircuit->name)
                         : std::string());
        return true;
    };
    for (const auto& [name, earlier] : model_scope(state)) {
        if (util::equals_icase(name, model_name)) {
            return warn(earlier.name);
        }
    }
    if (state.inside_subcircuit) {
        const auto earlier = state.instance_cards.find(util::to_upper_copy(model_name));
        if (earlier != state.instance_cards.end()) {
            return warn(earlier->second);
        }
    }
    return false;
}

// Keeps a .MODEL line of a .SUBCKT body with the body when it holds an
// expression in braces, which may use the parameters of the instance:
// SubcircuitDefinition::substitute_parameters evaluates it for each instance,
// and BodyLineReader reads the card then. False for a card that is the same
// in every instance.
static bool keep_card_for_instances(const std::vector<std::string>& tokens, const std::string& line,
                                    ParseState& state) {
    if (!state.inside_subcircuit || tokens.size() < 3 || line.find('{') == std::string::npos) {
        return false;
    }
    if (!warn_if_model_defined(tokens[1], state)) {
        state.instance_cards.emplace(util::to_upper_copy(tokens[1]), tokens[1]);
        state.current_subcircuit->internal_netlist_lines.push_back(line);
    }
    return true;
}

static void parse_model_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // Parse .MODEL directive (Device model definitions)
    // Syntax: .MODEL <model_name> <type>(<param1>=<value1> <param2>=<value2> ...)
    // Example: .MODEL 2N3904 NPN(IS=1e-14 BF=200 VAF=100)
    if (tokens.size() < 3) {
        throw ParseError("Invalid .MODEL syntax: .MODEL <name> <type>(<params>)",
                        state.line_number);
    }

    std::string model_name = tokens[1];

    // Extract device type (may have parameters attached like "NPN(IS=1e-14")
    std::string device_type_str = tokens[2];
    size_t paren_pos = device_type_str.find('(');
    if (paren_pos != std::string::npos) {
        device_type_str = device_type_str.substr(0, paren_pos);
    }
    std::transform(device_type_str.begin(), device_type_str.end(),
                 device_type_str.begin(), ::toupper);

    // Parse device type
    DeviceType device_type;
    if (device_type_str == "DAC_BRIDGE") {
        device_type = DeviceType::DAC_BRIDGE;
    } else if (device_type_str == "ADC_BRIDGE") {
        device_type = DeviceType::ADC_BRIDGE;
    } else if (device_type_str == "SW") {
        device_type = DeviceType::VSWITCH;
    } else if (device_type_str == "CSW") {
        device_type = DeviceType::ISWITCH;
    } else if (device_type_str == "R" || device_type_str == "RES") {
        device_type = DeviceType::RESISTOR;
    } else if (device_type_str == "C") {
        device_type = DeviceType::CAPACITOR;
    } else if (device_type_str == "L") {
        device_type = DeviceType::INDUCTOR;
    } else if (device_type_str == "NPN") {
        device_type = DeviceType::BJT_NPN;
    } else if (device_type_str == "PNP") {
        device_type = DeviceType::BJT_PNP;
    } else if (device_type_str == "D" || device_type_str == "DIODE") {
        device_type = DeviceType::DIODE;
    } else if (device_type_str == "NMOS") {
        device_type = DeviceType::MOSFET_N;
    } else if (device_type_str == "PMOS") {
        device_type = DeviceType::MOSFET_P;
    } else if (device_type_str == "NMF") {
        device_type = DeviceType::MESFET_N;
    } else if (device_type_str == "PMF") {
        device_type = DeviceType::MESFET_P;
    } else if (device_type_str == "NJF") {
        device_type = DeviceType::JFET_N;
    } else if (device_type_str == "PJF") {
        device_type = DeviceType::JFET_P;
    } else {
        throw ParseError(fmt::format("Unknown .MODEL device type: {} (expected R, C, L, NPN, PNP, D, NMOS, PMOS, NMF, PMF, NJF, PJF, SW, CSW, DAC_BRIDGE, ADC_BRIDGE)",
                                    device_type_str), state.line_number);
    }

    // Parse parameters from parentheses or space-separated
    std::map<std::string, Real> params;
    std::string model_version;  // VERSION, as text

    // Reconstruct parameter string (may span multiple tokens)
    // Include tokens[2] in case it contains parameters (e.g., "NPN(IS=1e-14")
    std::string param_str;
    for (size_t i = 2; i < tokens.size(); ++i) {
        param_str += tokens[i];
        if (i + 1 < tokens.size()) param_str += " ";
    }

    // Extract content inside parentheses OR use space-separated parameters
    size_t paren_open = param_str.find('(');
    size_t paren_close = param_str.rfind(')');

    std::string params_content;
    if (paren_open != std::string::npos && paren_close != std::string::npos
        && paren_close > paren_open) {
        // Parentheses syntax: NMOS(LEVEL=8 VTH0=0.7)
        params_content = param_str.substr(paren_open + 1,
                                         paren_close - paren_open - 1);
    } else if (tokens.size() > 3) {
        // Space-separated syntax: NMOS LEVEL=8 VTH0=0.7
        // tokens[3] onwards are parameters
        for (size_t i = 3; i < tokens.size(); ++i) {
            params_content += tokens[i];
            if (i + 1 < tokens.size()) params_content += " ";
        }
    }

    // Parse key=value pairs. Each is one token, whatever blanks stood around
    // its '=' (util::split_netlist_line), and a brace expression stays in its
    // token when the text is split again.
    if (!params_content.empty()) {
        for (const std::string& current : util::split_netlist_tokens(params_content)) {
            const size_t eq_pos = current.find('=');
            if (eq_pos == std::string::npos) {
                continue;
            }
            std::string key = current.substr(0, eq_pos);
            const std::string value_str = current.substr(eq_pos + 1);

            if (key.empty() || value_str.empty()) {
                continue;
            }

            // Convert key to lowercase
            std::transform(key.begin(), key.end(), key.begin(), ::tolower);

            // VERSION is text, such as 4.8.3, not a number: it is kept as
            // written, for the model that compares it (bsim4_params_from_model)
            if (key == "version") {
                model_version = value_str;
                if (model_version.size() >= 2 &&
                    (model_version.front() == '\'' || model_version.front() == '"') &&
                    model_version.back() == model_version.front()) {
                    model_version = model_version.substr(1, model_version.size() - 2);
                }
                continue;
            }

            // Parse value (support expressions in { } )
            Real value;
            try {
                if (value_str.size() >= 2 && value_str.front() == '{' && value_str.back() == '}') {
                    std::string expr = value_str.substr(1, value_str.size() - 2);
                    value = state.evaluator->evaluate(expr);
                } else {
                    value = parse_value_with_unit(value_str);
                }
            } catch (const std::runtime_error& e) {
                throw ParseError(fmt::format(".MODEL {}: {}: {}", model_name, current, e.what()),
                                 state.line_number);
            }

            params[key] = value;
        }
    }

    // The LEVEL of a MOSFET card selects the device. A LEVEL that no device
    // has is an error, as in ngspice-47, not level 1.
    if (device_type == DeviceType::MOSFET_N || device_type == DeviceType::MOSFET_P) {
        auto level_it = params.find("level");
        if (level_it != params.end()) {
            int level = static_cast<int>(level_it->second);
            // LEVEL 9, ngspice's MOS9, and LEVEL 4, its BSIM1, are among the
            // levels no device has
            static constexpr int known_levels[] = {1, 3, 8, 10, 11, 12, 14, 20, 21, 49, 54};
            if (level_it->second != static_cast<Real>(level) ||
                std::find(std::begin(known_levels), std::end(known_levels), level) ==
                    std::end(known_levels)) {
                throw ParseError(
                    fmt::format("MOSFET model {}: LEVEL={} is not implemented (levels 1, 3, "
                                "8/49, 10, 11, 12, 14/54, 20, 21)",
                                model_name, level_it->second),
                    state.line_number);
            }
            if (level == 3) {
                // MOSFET Level 3 model
                if (device_type == DeviceType::MOSFET_N) {
                    device_type = DeviceType::MOSFET_LEVEL3_N;
                    spdlog::info("Detected Level 3 N-channel MOSFET model: {} (LEVEL={})",
                                model_name, level);
                } else {
                    device_type = DeviceType::MOSFET_LEVEL3_P;
                    spdlog::info("Detected Level 3 P-channel MOSFET model: {} (LEVEL={})",
                                model_name, level);
                }
            } else if (level == 8 || level == 49) {
                // BSIM3v3 model (ngspice uses LEVEL=8 or LEVEL=49)
                if (device_type == DeviceType::MOSFET_N) {
                    device_type = DeviceType::MOSFET_BSIM3_N;
                    spdlog::info("Detected BSIM3 N-channel MOSFET model: {} (LEVEL={})",
                                model_name, level);
                } else {
                    device_type = DeviceType::MOSFET_BSIM3_P;
                    spdlog::info("Detected BSIM3 P-channel MOSFET model: {} (LEVEL={})",
                                model_name, level);
                }
            } else if (level == 14 || level == 54) {
                // BSIM4 model: LEVEL 14 (as in ngspice) or 54, another number in use for it
                if (device_type == DeviceType::MOSFET_N) {
                    device_type = DeviceType::MOSFET_BSIM4_N;
                    spdlog::info("Detected BSIM4 N-channel MOSFET model: {} (LEVEL={})",
                                model_name, level);
                } else {
                    device_type = DeviceType::MOSFET_BSIM4_P;
                    spdlog::info("Detected BSIM4 P-channel MOSFET model: {} (LEVEL={})",
                                model_name, level);
                }
            } else if (level == 10) {
                // SiC MOSFET model
                if (device_type == DeviceType::MOSFET_N) {
                    device_type = DeviceType::MOSFET_SIC_N;
                    spdlog::info("Detected SiC N-channel MOSFET model: {} (LEVEL={})",
                                model_name, level);
                } else {
                    device_type = DeviceType::MOSFET_SIC_P;
                    spdlog::info("Detected SiC P-channel MOSFET model: {} (LEVEL={})",
                                model_name, level);
                }
            } else if (level == 11) {
                // GaN HEMT model
                if (device_type == DeviceType::MOSFET_N) {
                    device_type = DeviceType::GAN_HEMT_N;
                    spdlog::info("Detected GaN N-channel HEMT model: {} (LEVEL={})",
                                model_name, level);
                } else {
                    device_type = DeviceType::GAN_HEMT_P;
                    spdlog::info("Detected GaN P-channel HEMT model: {} (LEVEL={})",
                                model_name, level);
                }
            } else if (level == 12) {
                // FinFET model
                if (device_type == DeviceType::MOSFET_N) {
                    device_type = DeviceType::FINFET_N;
                    spdlog::info("Detected FinFET N-channel model: {} (LEVEL={})",
                                model_name, level);
                } else {
                    device_type = DeviceType::FINFET_P;
                    spdlog::info("Detected FinFET P-channel model: {} (LEVEL={})",
                                model_name, level);
                }
            } else if (level == 20) {
                // VDMOS model
                if (device_type == DeviceType::MOSFET_N) {
                    device_type = DeviceType::VDMOS_N;
                    spdlog::info("Detected VDMOS N-channel model: {} (LEVEL={})",
                                model_name, level);
                } else {
                    device_type = DeviceType::VDMOS_P;
                    spdlog::info("Detected VDMOS P-channel model: {} (LEVEL={})",
                                model_name, level);
                }
            } else if (level == 21) {
                // IGBT model
                if (device_type == DeviceType::MOSFET_N) {
                    device_type = DeviceType::IGBT_N;
                    spdlog::info("Detected IGBT N-channel model: {} (LEVEL={})",
                                model_name, level);
                } else {
                    device_type = DeviceType::IGBT_P;
                    spdlog::info("Detected IGBT P-channel model: {} (LEVEL={})",
                                model_name, level);
                }
            }
        }
    }

    // The model parameters are in netlist units here. Only semiconductor
    // cards inherit TNOM. Bridges and switches have no temperature model.
    if (state.config->nominal_temperature_celsius &&
        device_type != DeviceType::ADC_BRIDGE && device_type != DeviceType::DAC_BRIDGE &&
        device_type != DeviceType::VSWITCH && device_type != DeviceType::ISWITCH) {
        params.try_emplace("tnom", *state.config->nominal_temperature_celsius);
    }

    // Store model definition
    ModelDefinition model;
    model.name = model_name;
    model.device_type = device_type;
    model.params = params;
    model.version = model_version;

    // A .MODEL in a .SUBCKT is local to its body, where it hides a global
    // model of its name (BodyLineReader); one at the top level is global.
    // Model names are compared without regard to case (find_model), and of
    // two definitions of a name in one scope the first is used, as in
    // ngspice-47 (run 2026-11-21); the second is named in a warning.
    if (warn_if_model_defined(model_name, state)) {
        return;
    }
    model_scope(state)[model_name] = model;

    spdlog::debug("Parsed .MODEL {} {} ({} parameters)",
                 model_name, device_type_str, params.size());
}

static void parse_subckt_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // Parse .SUBCKT directive
    // Syntax: .SUBCKT <name> <pin1> <pin2> ... [PARAM=VALUE ...]
    if (tokens.size() < 2) {
        throw ParseError("Invalid .SUBCKT syntax: .SUBCKT <name> <pin1> <pin2> ...",
                        state.line_number);
    }

    if (state.inside_subcircuit) {
        throw ParseError("Nested .SUBCKT definitions are not allowed (use X instances instead)",
                        state.line_number);
    }

    std::string subckt_name = tokens[1];
    std::vector<std::string> pins;
    std::map<std::string, Real> params;
    std::map<std::string, std::string> expressions;

    // Parse pins and parameters; the keyword PARAMS: before the parameters
    // is optional, as in ngspice
    for (size_t i = 2; i < tokens.size(); ++i) {
        const std::string& token = tokens[i];
        if (util::equals_icase(token, "PARAMS:")) {
            continue;
        }

        // Check if parameter (contains '=')
        size_t eq_pos = token.find('=');
        if (eq_pos != std::string::npos) {
            // Parameter: PARAM=VALUE
            std::string param_name = token.substr(0, eq_pos);
            std::string param_value_str = token.substr(eq_pos + 1);

            // Convert param name to upper case (SPICE convention)
            std::transform(param_name.begin(), param_name.end(), param_name.begin(), ::toupper);

            // An expression may use the other parameters, so that its value
            // belongs to an instance (SubcircuitDefinition::substitute_parameters).
            // It has one here only when the global parameters are enough.
            params.erase(param_name);
            expressions.erase(param_name);
            if (param_value_str.starts_with('{') && param_value_str.ends_with('}')) {
                expressions[param_name] = param_value_str;
                try {
                    params[param_name] = read_element_value(param_value_str, state);
                } catch (const std::runtime_error&) {
                }
            } else {
                params[param_name] = read_element_value(param_value_str, state);
            }
        } else {
            // Pin name
            pins.push_back(token);
        }
    }

    // Create subcircuit definition
    circuit::SubcircuitDefinition def(subckt_name, pins, state.line_number);
    def.default_params = params;
    def.default_expressions = expressions;

    state.current_subcircuit = def;
    state.inside_subcircuit = true;
    state.instance_cards.clear();

    spdlog::debug("Started .SUBCKT: name={}, pins={}, params={}",
                 subckt_name, pins.size(), params.size());
}

static void parse_ends_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // End of subcircuit definition
    if (!state.inside_subcircuit) {
        throw ParseError(".ENDS without matching .SUBCKT", state.line_number);
    }

    // Optionally verify subcircuit name matches
    if (tokens.size() > 1) {
        std::string ends_name = tokens[1];
        if (ends_name != state.current_subcircuit->name) {
            spdlog::warn("Line {}: .ENDS name '{}' does not match .SUBCKT name '{}'",
                        state.line_number, ends_name, state.current_subcircuit->name);
        }
    }

    // Register subcircuit in circuit
    state.circuit->subcircuits().register_subcircuit(*state.current_subcircuit);

    spdlog::debug("Ended .SUBCKT: name={}, internal_lines={}",
                 state.current_subcircuit->name,
                 state.current_subcircuit->internal_netlist_lines.size());

    // Reset state
    state.current_subcircuit.reset();
    state.inside_subcircuit = false;
}

// Rewrites the expression of a line that has one (circuit::behavioral_lines)
// by `rewrite`; any other line, an element's of the type `letter`, is left as
// it is
static void rewrite_behavioral_expression(std::vector<std::string>& tokens, char letter,
                                          const std::function<std::string(const std::string&)>& rewrite) {
    if (const auto form = circuit::behavioral_form(tokens, letter)) {
        circuit::set_behavioral_expression(tokens, rewrite(form->expression));
    }
}

static std::string map_node_voltages(const std::string& expression,
                                     const std::function<std::string(const std::string&)>& map_node,
                                     const std::function<std::string(const std::string&)>& map_name,
                                     Real copies = 1.0);

// The value of laplace(<x>, <H>) of the element `device` as an expression.
// The states of H are the voltages of nodes of their own, so that every
// analysis solves them as it does a circuit. With s = w p, H = D + (c0 +
// c1 p + ...) / (a0 + a1 p + ... + p^n), and
//     dz1/dt = w z2, ..., dzn/dt = w (K x - a0 z1 - a1 z2 - ...),
//     H x = D x + (c0 z1 + c1 z2 + ...) / K.
// Each state is a capacitor of 1/w F, charged by currents of 1 A/V. w makes
// a0 one, and K the states as large as the output, by whose size the
// tolerances of the voltages must judge them.
static std::string add_transfer_function(const std::string& device, const std::string& x,
                                         const circuit::RationalFunction& h, ParseState& state) {
    const std::size_t n = h.order();
    if (h.numerator.size() > n + 1) {
        throw ParseError(fmt::format("{}: a transfer function whose numerator has the higher power of s; "
                                     "ddt(<x>) is the derivative",
                                     device), state.line_number);
    }
    const Real highest = h.denominator.back();
    const auto numerator = [&](std::size_t k) { return k < h.numerator.size() ? h.numerator[k] : 0.0; };
    // The lowest coefficient, of the numerator if the denominator has only s^n
    std::size_t low = 0;
    while (low < n && h.denominator[low] == 0.0) ++low;
    Real scale = h.denominator[low];
    if (low == n) {
        for (low = 0; low < n && numerator(low) == 0.0;) ++low;
        scale = numerator(low);
    }
    const Real w = low < n ? std::pow(std::abs(scale / highest), 1.0 / static_cast<Real>(n - low)) : 1.0;
    std::vector<Real> a(n), c(n);
    const Real direct = numerator(n) / highest;
    Real largest = 0.0;
    for (std::size_t k = 0; k < n; ++k) {
        const Real power = std::pow(w, static_cast<Real>(k) - static_cast<Real>(n)) / highest;
        a[k] = h.denominator[k] * power;
        c[k] = numerator(k) * power - direct * a[k];
        largest = std::max(largest, std::abs(c[k]));
    }
    if (!(w > 0.0) || !std::isfinite(w) || !std::isfinite(largest)) {
        throw ParseError(fmt::format("{}: the coefficients of the transfer function are too far apart", device),
                         state.line_number);
    }
    std::string value = direct != 0.0 ? fmt::format("({:.17g})*({})", direct, x) : "0";
    if (largest == 0.0) return "(" + value + ")";

    auto& circuit = *state.circuit;
    std::size_t number = 1;
    while (circuit.has_node(fmt::format("{}#laplace{}_1", device, number))) ++number;
    const std::string prefix = fmt::format("{}#laplace{}_", device, number);
    const auto node = [&](std::size_t k) { return prefix + std::to_string(k + 1); };
    for (std::size_t k = 0; k < n; ++k) {
        circuit.add_capacitor(node(k) + "_c", node(k), "0", 1.0 / w);
        if (k + 1 < n) circuit.add_vccs(node(k) + "_g", "0", node(k), node(k + 1), "0", 1.0);
        if (a[k] != 0.0) circuit.add_vccs(node(k) + "_a", node(n - 1), "0", node(k), "0", a[k]);
        if (c[k] != 0.0) value += fmt::format("+({:.17g})*V({})", c[k] / largest, node(k));
    }
    circuit.add_behavioral_source(prefix + "x", "0", node(n - 1), BehavioralSourceType::CURRENT,
                                  fmt::format("({:.17g})*({})", largest, x), state.config->global_funcs,
                                  state.function_parameters ? *state.function_parameters : state.config->global_params);
    return "(" + value + ")";
}

// The expression with the value of each laplace() in it (add_transfer_function)
static std::string with_transfer_functions(std::string expression, const std::string& device, ParseState& state) {
    const auto& own = state.config->global_funcs;
    if (std::any_of(own.begin(), own.end(), [](const auto& f) { return util::equals_icase(f.first, "laplace"); })) {
        return expression;
    }
    std::size_t at = 0;
    while (const auto call = util::find_function_call(expression, "laplace", at)) {
        const auto arguments = util::call_arguments(expression, *call);
        if (call->end == std::string::npos || arguments.size() != 2) {
            throw ParseError(fmt::format("{}: laplace(<x>, <H>) takes an expression and a function of s", device),
                             state.line_number);
        }
        const std::string x = with_transfer_functions(arguments[0], device, state);
        std::string value;
        try {
            value = add_transfer_function(device, x, circuit::read_rational_function(arguments[1], [&](const auto& part) {
                return state.evaluator->evaluate(part);
            }), state);
        } catch (const ParseError&) {
            throw;
        } catch (const std::runtime_error& e) {
            throw ParseError(fmt::format("{}: {}", device, e.what()), state.line_number);
        }
        expression.replace(call->begin, call->end + 1 - call->begin, value);
        at = call->begin + value.size();
    }
    return expression;
}

// An element given by an expression of the solution, in the form of
// circuit::behavioral_lines. V and I are the voltage and the current of a
// source (B, E, G). The others are such sources too, with the equation of the
// element: V(n+,n-)/R of a resistance R, C ddt(V(n+,n-)) of a capacitance C,
// ddt(Q) of a charge Q, and the voltage L ddt(I) of an inductance L. So every
// analysis stamps a BehavioralSource. TC1 and TC2 multiply the value; M, also
// that of a subcircuit instance, multiplies a current and divides an
// inductance.
static void parse_behavioral_device(const std::vector<std::string>& tokens, const circuit::BehavioralForm& form,
                                    const std::string& dev_name, ParseState& state) {
    const std::string& np = tokens[1];
    const std::string& nn = tokens[2];
    std::string expression = form.expression;
    if (const Real copies = state.instance_copies; copies != 1.0) {
        // One of the instance's copies sees its own currents
        const auto same = [](const std::string& name) { return name; };
        expression = map_node_voltages(expression, same, same, copies);
    }
    // The expression reads TEMPER while an analysis runs
    auto parameters = state.config->global_params;
    parameters.erase(kTemperatureName);
    expression = util::substitute_parameter_names(expression, parameters);
    switch (form.kind) {
        case 'R': expression = fmt::format("V({},{})/({})", np, nn, expression); break;
        case 'C': expression = fmt::format("({})*ddt(V({},{}))", expression, np, nn); break;
        case 'Q': expression = fmt::format("ddt({})", expression); break;
        case 'L': expression = fmt::format("({})*ddt(I({}))", expression, dev_name); break;
        default: break;
    }
    expression = with_transfer_functions(expression, dev_name, state);

    devices::ValueScaling coefficients;
    coefficients.tnom = state.default_tnom_kelvin();
    bool reciprocal = form.kind == 'R';
    for (std::size_t k = 3; k + 1 < tokens.size(); ++k) {
        const std::size_t equals = tokens[k].find('=');
        const std::string key = util::to_lower_copy(tokens[k].substr(0, equals));
        Real* coefficient = coefficients.coefficient(key);
        const bool inverts = key == "reciproctc" && form.kind != 'R';
        if (equals == std::string::npos || (!coefficient && !inverts)) {
            spdlog::warn("Line {}: {}: '{}' is not used", state.line_number, dev_name, tokens[k]);
            continue;
        }
        const Real value = read_element_value(tokens[k].substr(equals + 1), state);
        if (coefficient) *coefficient = value;
        else reciprocal = value != 0.0;
    }
    const bool voltage = form.kind == 'V' || form.kind == 'L';
    const BehavioralSourceType type = voltage ? BehavioralSourceType::VOLTAGE : BehavioralSourceType::CURRENT;
    const auto source = state.circuit->add_behavioral_source(
        dev_name, np, nn, type, expression, state.config->global_funcs,
        state.function_parameters ? *state.function_parameters : state.config->global_params);
    if (form.kind == 'L') source->set_dc_conductance(devices::Inductor::kDcConductance * state.copies);
    source->set_scaling(form.kind == 'V' ? 1.0 : form.kind == 'L' ? 1.0 / state.copies : state.copies, coefficients,
                        reciprocal);
}

// The specification of an independent source after its nodes, in any order:
// [DC] <value>, AC [<magnitude> [<phase>]], and a transient waveform
// PULSE, SIN, EXP, PWL or SFFM with its arguments in parentheses (or without
// them, up to the next keyword), separated by spaces or commas; an argument
// may be an expression in braces. Every analysis reads the source through
// VoltageSource or CurrentSource (set_waveform): the operating point and the
// DC sweep take the DC value, or the waveform at time 0 when there is none;
// the transient takes the waveform; AC takes the AC input.
struct SourceSpecification {
    Real dc_value = 0.0;
    bool dc_given = false;
    util::AcInput ac;
    std::shared_ptr<const devices::Waveform> waveform;
    std::optional<Real> port_number;  ///< PORTNUM: the source is this port of the S-parameters
    std::optional<Real> z0;           ///< Z0 of the port [ohm]
};

// The entry that a PORTNUM or Z0 token sets, with or without =<value>, or nullptr
static std::optional<Real>* port_parameter(const std::string& token, SourceSpecification& spec) {
    const auto name = token.substr(0, token.find('='));
    if (util::equals_icase(name, "PORTNUM")) return &spec.port_number;
    if (util::equals_icase(name, "Z0")) return &spec.z0;
    return nullptr;
}

static bool is_waveform_keyword(const std::string& token, std::string& keyword) {
    std::string upper = token.substr(0, token.find('('));
    std::transform(upper.begin(), upper.end(), upper.begin(), ::toupper);
    for (const char* name : {"PULSE", "SIN", "EXP", "PWL", "SFFM"}) {
        if (upper == name) {
            keyword = name;
            return true;
        }
    }
    return false;
}

// The arguments of a waveform: the text inside its parentheses split at
// spaces and commas, each a number or an expression in braces
static std::vector<std::string> split_waveform_arguments(const std::string& inside) {
    std::vector<std::string> arguments;
    std::size_t i = 0;
    while (i < inside.size()) {
        const char c = inside[i];
        if (std::isspace(static_cast<unsigned char>(c)) || c == ',') {
            ++i;
            continue;
        }
        std::size_t end = i;
        if (c == '{') {
            int depth = 0;
            for (; end < inside.size(); ++end) {
                if (inside[end] == '{') ++depth;
                if (inside[end] == '}' && --depth == 0) break;
            }
            ++end;
        } else {
            while (end < inside.size() && !std::isspace(static_cast<unsigned char>(inside[end])) &&
                   inside[end] != ',') {
                ++end;
            }
        }
        arguments.push_back(inside.substr(i, end - i));
        i = end;
    }
    return arguments;
}

using SourceTimes = std::pair<Real, Real>;

template<class Times>
static std::shared_ptr<const devices::Waveform> build_source_waveform(
    const std::string& keyword, const std::vector<Real>& a, size_t line, bool has_tran, Times tran) {
    const auto need = [&](std::size_t low, std::size_t high, const char* syntax) {
        if (a.size() < low || a.size() > high) {
            throw ParseError(fmt::format("{} takes {} ({} given)", keyword, syntax, a.size()),
                             line);
        }
    };
    const auto arg = [&](std::size_t k, auto fallback) { return a.size() > k ? a[k] : fallback(); };
    const auto zero = [] { return 0.0; };
    const auto tstep = [&] { return tran().first; };
    const auto tstop = [&] { return tran().second; };
    const auto per_tstop = [&] { return 1.0 / tran().second; };
    if (keyword == "PULSE") {
        // TD 0, TR and TF TSTEP, PW and PER TSTOP (none: a single pulse)
        need(2, 7, "2 to 7 arguments: V1 V2 [TD [TR [TF [PW [PER]]]]]");
        const Real per = arg(6, tstop);
        return std::make_shared<devices::PulseWaveform>(a[0], a[1], arg(2, zero), arg(3, tstep),
                                                        arg(4, tstep), arg(5, tstop),
                                                        std::isfinite(per) ? per : 0.0);
    }
    if (keyword == "SIN") {
        // FREQ 1/TSTOP, TD, THETA and PHASE 0
        need(2, 6, "2 to 6 arguments: VO VA [FREQ [TD [THETA [PHASE]]]]");
        return std::make_shared<devices::SinWaveform>(a[0], a[1], arg(2, per_tstop), arg(3, zero),
                                                      arg(4, zero), arg(5, zero));
    }
    if (keyword == "EXP") {
        // TD1, TAU1 and TAU2 TSTEP, TD2 TD1 + TSTEP, as ngspice-47 takes them
        // (run 2026-11-21: EXP(0 1) stays at 0 for one TSTEP)
        need(2, 6, "2 to 6 arguments: V1 V2 [TD1 [TAU1 [TD2 [TAU2]]]]");
        const Real td1 = arg(2, tstep);
        const Real tau1 = arg(3, tstep);
        const Real td2 = arg(4, [&] { return td1 + tran().first; });
        const Real tau2 = arg(5, tstep);
        if (tau1 <= 0.0 || tau2 <= 0.0) {
            throw ParseError(has_tran || (a.size() > 3 && a.size() > 5)
                                 ? std::string("EXP needs positive TAU1 and TAU2")
                                 : std::string("EXP needs positive TAU1 and TAU2, which default to "
                                               "the TSTEP of .TRAN, and the netlist has no .TRAN"),
                             line);
        }
        return std::make_shared<devices::ExpWaveform>(a[0], a[1], td1, tau1, td2, tau2);
    }
    if (keyword == "SFFM") {
        // As ngspice-47 takes them (vsrcload.c, read 2026-11-21): FC
        // 5/TSTOP, MDI 90, FS 500/TSTOP (also when given as 0), TD, PHASEM
        // and PHASEC 0; MDI within 0 and FC/FS, named in a warning when it
        // is not
        need(2, 8, "2 to 8 arguments: VO VA [FC [MDI [FS [TD [PHASEM [PHASEC]]]]]]");
        const Real fc = arg(2, [&] { return 5.0 / tran().second; });
        Real mdi = arg(3, [] { return 90.0; });
        const Real fs = (a.size() > 4 && a[4] != 0.0) ? a[4] : 500.0 / tran().second;
        if (fs > 0.0 && mdi > fc / fs) {
            spdlog::warn("Line {}: SFFM: MDI {} is limited to FC/FS = {}", line, mdi, fc / fs);
            mdi = fc / fs;
        } else if (mdi < 0.0) {
            spdlog::warn("Line {}: SFFM: MDI {} is set to 0", line, mdi);
            mdi = 0.0;
        }
        return std::make_shared<devices::SffmWaveform>(a[0], a[1], fc, mdi, fs, arg(5, zero), arg(6, zero),
                                                       arg(7, zero));
    }
    // PWL
    if (a.size() < 2 || a.size() % 2 != 0) {
        throw ParseError(fmt::format("PWL takes pairs of time and value ({} numbers given)",
                                     a.size()),
                         line);
    }
    std::vector<std::pair<Real, Real>> points;
    for (std::size_t k = 0; k < a.size(); k += 2) {
        if (!points.empty() && a[k] < points.back().first) {
            throw ParseError("PWL times must not decrease", line);
        }
        points.emplace_back(a[k], a[k + 1]);
    }
    return std::make_shared<devices::PWLWaveform>(std::move(points));
}

// Only shapes with an omitted timing argument retain their original
// parameters. All runs use the same builder as an explicit .TRAN card.
class TimedSourceWaveform final : public devices::Waveform {
public:
    TimedSourceWaveform(std::string keyword, std::vector<Real> args, size_t line,
                        std::shared_ptr<const devices::Waveform> reference)
        : keyword_(std::move(keyword)), args_(std::move(args)), line_(line),
          reference_(std::move(reference)) {}

    void resolve_reference(const SimulationConfig& config) {
        const SourceTimes times = config.tran_requested
            ? SourceTimes{config.transient.initial_step, config.transient.end_time}
            : SourceTimes{0.0, std::numeric_limits<Real>::infinity()};
        reference_ = build_source_waveform(keyword_, args_, line_, config.tran_requested, [&] { return times; });
    }
    std::shared_ptr<const devices::Waveform> for_transient(Real step, Real stop) const override {
        return build_source_waveform(keyword_, args_, line_, true, [&] { return SourceTimes{step, stop}; });
    }
    const devices::Waveform& reference_shape() const override {
        if (!reference_) throw ParseError("Source timing has not been resolved", line_);
        return *reference_;
    }
    Real evaluate(Real time) const override { return reference_shape().evaluate(time); }
    void breakpoints(Real stop, std::vector<Real>& out) const override {
        reference_shape().breakpoints(stop, out);
    }

private:
    std::string keyword_;
    std::vector<Real> args_;
    size_t line_;
    std::shared_ptr<const devices::Waveform> reference_;
};

static std::shared_ptr<const devices::Waveform> make_waveform(const std::string& keyword,
                                                              const std::vector<Real>& args,
                                                              ParseState& state) {
    struct AwaitControlTimes {};
    bool uses_times = false;
    auto times = [&]() -> SourceTimes {
        uses_times = true;
        if (state.config->tran_requested) {
            return {state.config->transient.initial_step, state.config->transient.end_time};
        }
        if (!state.resolving_deferred) {
            throw UnresolvedDefinition(keyword + " takes the defaults of its arguments from .TRAN",
                                       state.line_number);
        }
        if (state.pending_source_times) throw AwaitControlTimes{};
        return {0.0, std::numeric_limits<Real>::infinity()};
    };
    std::shared_ptr<const devices::Waveform> reference;
    try {
        reference = build_source_waveform(keyword, args, state.line_number, state.config->tran_requested, times);
    } catch (const AwaitControlTimes&) {
        // Complete the nominal shape once the selected control analyses are known.
    }
    if (!uses_times) return reference;
    auto timed = std::make_shared<TimedSourceWaveform>(keyword, args, state.line_number, reference);
    if (!reference) state.pending_source_times->push_back(timed);
    return timed;
}

static SourceSpecification parse_source_specification(const std::vector<std::string>& tokens,
                                                      std::size_t idx, ParseState& state) {
    auto read_value = [&](const std::string& token) { return read_element_value(token, state); };
    SourceSpecification spec;
    while (idx < tokens.size()) {
        const std::string& token = tokens[idx];
        std::string keyword;
        if (util::equals_icase(token, "DC")) {
            ++idx;
            spec.dc_given = true;
            spec.dc_value = 0.0;  // DC without a number is 0
            if (idx < tokens.size() && util::is_value_token(tokens[idx])) {
                spec.dc_value = read_value(tokens[idx++]);
            }
        } else if (util::equals_icase(token, "AC")) {
            idx = util::read_ac_input(tokens, idx, spec.ac, read_value);
        } else if (is_waveform_keyword(token, keyword)) {
            if (spec.waveform) {
                throw ParseError("A source takes one transient waveform", state.line_number);
            }
            // The text from the keyword to its closing parenthesis, or to the
            // next DC, AC, PORTNUM or Z0 when there are no parentheses
            std::string text;
            int depth = 0;
            bool parenthesized = false;
            for (; idx < tokens.size(); ++idx) {
                if (!text.empty() && !parenthesized &&
                    (util::equals_icase(tokens[idx], "DC") || util::equals_icase(tokens[idx], "AC") ||
                     port_parameter(tokens[idx], spec))) {
                    break;
                }
                text += (text.empty() ? "" : " ") + tokens[idx];
                for (char c : tokens[idx]) {
                    if (c == '(') { ++depth; parenthesized = true; }
                    if (c == ')') --depth;
                }
                if (parenthesized && depth == 0) {
                    ++idx;
                    break;
                }
            }
            if (parenthesized && depth != 0) {
                throw ParseError("Malformed " + keyword + " waveform (missing parentheses)",
                                 state.line_number);
            }
            std::string inside;
            if (parenthesized) {
                const auto open = text.find('(');
                inside = text.substr(open + 1, text.rfind(')') - open - 1);
            } else {
                inside = text.substr(keyword.size());
            }
            std::vector<Real> arguments;
            for (const auto& argument : split_waveform_arguments(inside)) {
                arguments.push_back(read_value(argument));
            }
            spec.waveform = make_waveform(keyword, arguments, state);
        } else if (auto* parameter = port_parameter(token, spec)) {
            // PORTNUM <number> and Z0 <ohm>, also with =, as in ngspice-47
            const auto equal = token.find('=');
            ++idx;
            if (equal == std::string::npos && idx == tokens.size()) {
                throw ParseError(token + " needs a value", state.line_number);
            }
            *parameter = read_value(equal == std::string::npos ? tokens[idx++] : token.substr(equal + 1));
        } else if (!spec.dc_given && util::is_value_token(token)) {
            spec.dc_value = read_value(token);
            spec.dc_given = true;
            ++idx;
        } else {
            throw ParseError("Unexpected '" + token + "' in the source", state.line_number);
        }
    }
    return spec;
}

static void parse_voltage_source_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state) {
    if (tokens.size() < 4) {
        throw ParseError("Invalid voltage source syntax", state.line_number);
    }
    const SourceSpecification spec = parse_source_specification(tokens, 3, state);
    if (spec.waveform) {
        state.circuit->add_voltage_source_with_waveform(dev_name, tokens[1], tokens[2],
                                                        spec.dc_value, spec.dc_given,
                                                        spec.ac.magnitude, spec.ac.phase,
                                                        spec.waveform);
    } else {
        state.circuit->add_voltage_source(dev_name, tokens[1], tokens[2], spec.dc_value,
                                          spec.ac.magnitude, spec.ac.phase);
    }
    if (spec.port_number) {
        make_port(dev_name, *spec.port_number, tokens[1], tokens[2], spec.z0.value_or(50.0), state);
    } else if (spec.z0) {
        spdlog::warn("Line {}: {}: Z0 is not used without PORTNUM", state.line_number, dev_name);
    }
    spdlog::debug("Added voltage source: {} {} {} DC={}V AC={}V∠{}°{}", dev_name, tokens[1],
                  tokens[2], spec.dc_value, spec.ac.magnitude, spec.ac.phase,
                  spec.waveform ? " with a waveform" : "");
}

static void parse_current_source_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state) {
    if (tokens.size() < 4) {
        throw ParseError("Invalid current source syntax", state.line_number);
    }
    const SourceSpecification spec = parse_source_specification(tokens, 3, state);
    if (spec.port_number || spec.z0) {
        throw ParseError("PORTNUM and Z0 belong to a voltage source", state.line_number);
    }
    if (spec.waveform) {
        state.circuit->add_current_source_with_waveform(dev_name, tokens[1], tokens[2],
                                                        spec.dc_value, spec.dc_given,
                                                        spec.ac.magnitude, spec.ac.phase,
                                                        spec.waveform);
    } else {
        state.circuit->add_current_source(dev_name, tokens[1], tokens[2], spec.dc_value,
                                          spec.ac.magnitude, spec.ac.phase);
    }
    state.circuit->get_device(dev_name)->set_parallel_copies(state.copies);
    spdlog::debug("Added current source: {} {} {} IDC={}A AC={}A∠{}°{}", dev_name, tokens[1],
                  tokens[2], spec.dc_value, spec.ac.magnitude, spec.ac.phase,
                  spec.waveform ? " with a waveform" : "");
}

// The names a card gives and its device does not use, each named once per
// card: a card read for many elements warns once
static void warn_unused_card_names(ParseState& state, const std::string& what,
                                   const std::vector<std::string>& unused) {
    for (const auto& name : unused) {
        if (state.warned_card_names.insert(what + ": " + name).second) {
            spdlog::warn("{}: {} is not used", what, name);
        }
    }
}

// Takes the parameters of a .MODEL card one by one; those that are left are
// not used (warn_unused_card_names)
class CardParameters {
public:
    explicit CardParameters(const ModelDefinition* card) {
        if (card) left_ = card->params;
    }
    std::optional<Real> take(const std::string& name) {
        const auto node = left_.extract(name);
        return node ? std::optional(node.mapped()) : std::nullopt;
    }
    std::vector<std::string> unused() const {
        std::vector<std::string> names;
        for (const auto& [name, value] : left_) names.push_back(name);
        return names;
    }

private:
    std::map<std::string, Real> left_;
};

// An R, C or L line: its nodes, then the value, a .MODEL card or both, in
// either order, and NAME=value. What the line gives goes before the card. A
// token that begins like a number or with a brace is the value; any other is
// the name of a card.
static void parse_passive_device(const std::vector<std::string>& tokens, char letter, const std::string& dev_name,
                                 ParseState& state) {
    struct Kind {
        const char* what;
        DeviceType type;
        std::vector<std::string> value_names;  // on the line
    };
    static const std::map<char, Kind> kinds = {
        {'R', {"resistor", DeviceType::RESISTOR, {"r", "resistance"}}},
        {'C', {"capacitor", DeviceType::CAPACITOR, {"c", "cap", "capacitance"}}},
        {'L', {"inductor", DeviceType::INDUCTOR, {"l", "inductance"}}}};
    const Kind& kind = kinds.at(letter);
    const auto error = [&](const std::string& text) {
        return ParseError(fmt::format("{}: {}", dev_name, text), state.line_number);
    };
    if (tokens.size() < 4) throw ParseError(fmt::format("Invalid {} syntax", kind.what), state.line_number);

    const auto is_value = [](const std::string& token) {
        return std::isdigit(static_cast<unsigned char>(token[0])) || std::strchr("+-.{", token[0]) != nullptr;
    };
    const auto not_used = [&](const std::string& token) {
        spdlog::warn("Line {}: {}: '{}' is not used", state.line_number, dev_name, token);
    };
    std::optional<Real> value, tc1, tc2, tce, length, width, ac_resistance, initial_condition;
    Real scale = 1.0;
    bool noisy = true;
    std::string card_name;
    const ModelDefinition* card = nullptr;
    for (std::size_t i = 3; i < tokens.size(); ++i) {
        const std::string& token = tokens[i];
        const std::size_t equals = token.find('=');
        if (equals == std::string::npos || token[0] == '{') {
            if (!is_value(token) && !card) {
                card_name = util::to_upper_copy(token);
                card = state.config->find_model(token);
                if (!card) {
                    throw UnresolvedDefinition(fmt::format("Undefined {} model: {}", kind.what, token),
                                               state.line_number);
                }
                if (card->device_type != kind.type) throw error(fmt::format("{} is not a {} model", token, kind.what));
            } else if (is_value(token) && !value) {
                value = read_element_value(token, state);
            } else {
                not_used(token);
            }
            continue;
        }
        const std::string name = util::to_lower_copy(token.substr(0, equals));
        const std::string text = token.substr(equals + 1);
        const auto number = [&] { return read_element_value(text, state); };
        const bool sized = letter != 'L';  // has a length and a width
        if (std::ranges::find(kind.value_names, name) != kind.value_names.end()) {
            if (value) throw error("the value is given twice");
            value = number();
        } else if (name == "tc") {
            // TC=<tc1> [<tc2>], with a blank or a comma between them
            std::string both = text;
            while (i + 1 < tokens.size() && tokens[i + 1].find('=') == std::string::npos &&
                   (is_value(tokens[i + 1]) || tokens[i + 1][0] == ',')) {
                both += " " + tokens[++i];
            }
            int depth = 0;
            for (char& c : both) {
                depth += (c == '{') - (c == '}');
                if (c == ',' && depth == 0) c = ' ';
            }
            const auto coefficients = util::split_netlist_tokens(both);
            if (coefficients.empty() || coefficients.size() > 2) throw error("TC takes one or two coefficients");
            tc1 = read_element_value(coefficients[0], state);
            if (coefficients.size() == 2) tc2 = read_element_value(coefficients[1], state);
        } else if (name == "tc1") {
            tc1 = number();
        } else if (name == "tc2") {
            tc2 = number();
        } else if (name == "tce" && letter == 'R') {
            tce = number();
        } else if (name == "scale") {
            scale = number();
            if (!(scale > 0.0) || !std::isfinite(scale)) throw error("SCALE must be positive");
        } else if (name == "l" && sized) {
            length = number();
        } else if (name == "w" && sized) {
            width = number();
        } else if (name == "ac" && letter == 'R') {
            ac_resistance = number();
        } else if ((name == "noisy" || name == "noise") && letter == 'R') {
            noisy = number() != 0.0;
        } else if (name == "ic" && letter != 'R') {
            initial_condition = number();
        } else {
            not_used(token);
        }
    }

    CardParameters parameters(card);
    devices::ValueScaling scaling;
    scaling.scale = scale;
    scaling.tnom = state.default_tnom_kelvin();
    if (const auto tnom = parameters.take("tnom")) scaling.tnom = core::celsius_to_kelvin(*tnom);
    const auto line_or_card = [&](const std::optional<Real>& line, const char* name) {
        const auto of_card = parameters.take(name);
        return line ? line : of_card;
    };
    scaling.tc1 = line_or_card(tc1, "tc1").value_or(0.0);
    scaling.tc2 = line_or_card(tc2, "tc2").value_or(0.0);

    // The length and the width less what the process takes from them; nothing
    // without a length, or when nothing asks for it
    struct Size {
        Real length, width;
    };
    const auto effective_size = [&](bool needed) -> std::optional<Size> {
        const auto l = line_or_card(length, letter == 'R' ? "l" : "defl");
        const auto default_width = parameters.take("defw");
        auto w = letter == 'R' ? line_or_card(width, "w") : width;
        if (!w) w = default_width;
        const Real shorter = parameters.take("short").value_or(0.0);
        const Real narrower = parameters.take("narrow").value_or(0.0);
        if (!l || !needed) return std::nullopt;
        if (!w) {
            w = 1e-6;
            if (state.warned_card_names.insert(card_name + ": defw").second) {
                spdlog::warn("{} model {}: neither W nor DEFW is given; the width is 1 um", kind.what, card_name);
            }
        }
        const Size size{*l - shorter, *w - narrower};
        if (!(size.length > 0.0 && size.width > 0.0)) throw error("the length and the width must be positive");
        return size;
    };

    const std::string& np = tokens[1];
    const std::string& nn = tokens[2];
    const auto require_value = [&] {
        if (!value) throw error(fmt::format("no value: neither the line nor a {} model gives one", kind.what));
    };
    const auto added = [&]<typename T>(std::type_identity<T>) {
        return std::static_pointer_cast<T>(state.circuit->get_device(dev_name));
    };
    if (letter == 'R') {
        if (const auto of_card = parameters.take("tce"); of_card && !tce) tce = of_card;
        scaling.tce = tce;
        const auto sheet = parameters.take("rsh");
        // KF |I|^AF / (W^WF L^LF f^EF)
        Real kf = parameters.take("kf").value_or(0.0);
        const auto size = effective_size((!value && sheet) || kf > 0.0);
        auto of_card = parameters.take("r");
        if (const auto res = parameters.take("res")) of_card = res;
        if (!value) value = size && sheet ? *sheet * size->length / size->width : of_card;
        const Real af = parameters.take("af").value_or(1.0);
        const Real ef = parameters.take("ef").value_or(1.0);
        const Real wf = parameters.take("wf").value_or(1.0);
        const Real lf = parameters.take("lf").value_or(1.0);
        if (size) kf /= std::pow(size->width, wf) * std::pow(size->length, lf);
        require_value();
        state.circuit->add_resistor(dev_name, np, nn, *value);
        const auto resistor = added(std::type_identity<devices::Resistor>{});
        resistor->set_scaling(scaling);
        if (ac_resistance) resistor->set_ac_resistance(*ac_resistance);
        resistor->set_flicker_noise(kf, af, ef);
        resistor->set_noisy(noisy);
    } else if (letter == 'C') {
        const auto of_card = parameters.take("cap");
        const auto bottom = parameters.take("cj");
        const Real sidewall = parameters.take("cjsw").value_or(0.0);
        const auto thickness = parameters.take("thick");
        const Real permittivity = core::OXIDE_PERMITTIVITY * parameters.take("di").value_or(3.9) / 3.9;
        if (!value) value = of_card;
        const auto size = effective_size(!value && (bottom || sidewall != 0.0 || thickness));
        if (!value && size) {
            if (thickness && !(*thickness > 0.0)) throw error("THICK must be positive");
            const Real per_area = bottom ? *bottom : thickness ? permittivity / *thickness : 0.0;
            value = per_area * size->length * size->width + 2.0 * sidewall * (size->length + size->width);
        }
        require_value();
        state.circuit->add_capacitor(dev_name, np, nn, *value, initial_condition);
        added(std::type_identity<devices::Capacitor>{})->set_scaling(scaling);
    } else {
        const auto of_card = parameters.take("ind");
        if (!value) value = of_card;
        require_value();
        state.circuit->add_inductor(dev_name, np, nn, *value, initial_condition);
        added(std::type_identity<devices::Inductor>{})->set_scaling(scaling);
    }
    state.circuit->get_device(dev_name)->set_parallel_copies(state.copies);
    if (card) {
        std::string what = kind.what;
        what[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(what[0])));
        warn_unused_card_names(state, what + " model " + card_name, parameters.unused());
    }
    spdlog::debug("Added {}: {} {} {} {}", kind.what, dev_name, np, nn, *value);
}

// The card that a type keyword on an element line (NPN, PNP, NMOS, PMOS, NMF,
// PMF) names, or nullptr when the keyword names no card and stands for the
// type with its defaults. An element line names a model, and a card of that
// name is that model wherever it lies in the netlist, as in ngspice-45.2
// (run 2026-11-29: Q1 c b 0 NPN with .model NPN NPN(IS=1e-15 BF=50) carries
// 1.18720e-05 A at VBE = 0.6 V, and an M and a Z line take the cards named
// NMOS and NMF that follow them). While such a card is still further down, the
// line is put off as any line whose model comes later is (UnresolvedDefinition);
// a card of that name that the line cannot see, one local to a subcircuit,
// leaves the keyword.
static const ModelDefinition* card_named_as_keyword(const std::string& keyword, ParseState& state) {
    if (const ModelDefinition* model = state.config->find_model(keyword)) {
        return model;
    }
    if (state.keyword_named_cards.count(keyword) && !state.resolving_deferred) {
        throw UnresolvedDefinition(fmt::format("The model {} is defined further down", keyword),
                                   state.line_number);
    }
    return nullptr;
}

// A negative series resistance of a card (RE and RC of a bipolar transistor,
// RD and RS of a level-3 MOSFET) is not put in the circuit
// (CircuitGraph::series_resistor_node takes the positive ones) and is named,
// once per card. ngspice-45.2 puts the negative resistance in the circuit.
static void warn_negative_series_resistances(
    ParseState& state, const std::string& what,
    std::initializer_list<std::pair<const char*, Real>> resistances) {
    for (const auto& [name, value] : resistances) {
        if (value < 0.0 && state.warned_card_names.insert(what + ": negative " + name).second) {
            spdlog::warn("{}: a negative {} is not used", what, name);
        }
    }
}

static void parse_diode_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state) {
    // Diode: D<name> <anode> <cathode> [model_name] [is=<value> n=<value>]
    // The card gives IS, N, CJO (or CJ0), VJ (or PB) and M (or MJ), with the
    // defaults of ngspice-47 (1e-14 A, 1, 0, 1 V, 0.5), RS, TT, BV and IBV,
    // and, with the defaults of ngspice-45.2 (run 2026-11-29), FC (0.5),
    // XTI, EG and TNOM (in degrees Celsius) of the temperature laws (3,
    // 1.11 eV, 27), and KF and AF of the flicker noise (0, 1); the element
    // line may give IS and N. Every other name is not used and is named in a
    // warning.
    if (tokens.size() < 3) {
        throw ParseError("Invalid diode syntax: D<name> <anode> <cathode> [model | parameters]", state.line_number);
    }
    std::string anode = tokens[1];
    std::string cathode = tokens[2];

    Real is = 1e-14;
    Real n = 1.0;
    Real cj0 = 0.0;
    Real vj = 1.0;
    Real m = 0.5;
    Real tt = 0.0;   // transit time
    Real bv = 0.0;   // breakdown voltage, none when 0
    Real ibv = 0.0;  // current at BV, the device's 1 mA when 0
    Real rs = 0.0;   // series resistance
    Real fc = 0.5;   // the depletion capacitance is a straight line from FC VJ on
    Real xti = 3.0;  // IS(T): the exponent of T/TNOM
    Real eg = 1.11;  // IS(T): the energy gap [eV]
    Real tnom = state.default_tnom_kelvin();
    Real kf = 0.0;   // flicker noise KF |Id|^AF / f
    Real af = 1.0;
    Real area = 1.0;  // scales IS, CJO and IBV, and divides RS

    // Check if tokens[3] is a model reference
    size_t param_start = 3;
    if (tokens.size() > 3) {
        std::string potential_model = tokens[3];
        std::transform(potential_model.begin(), potential_model.end(),
                     potential_model.begin(), ::toupper);

        // Check if it's a parameter (contains '=')
        if (potential_model.find('=') == std::string::npos) {
            // It's a model reference
            const ModelDefinition* found_model = state.config->find_model(potential_model);
            if (found_model != nullptr) {
                const ModelDefinition& model = *found_model;

                // Verify model type
                if (model.device_type != DeviceType::DIODE) {
                    throw ParseError(fmt::format("Model {} is not a DIODE model", potential_model),
                                   state.line_number);
                }

                std::vector<std::string> unused;
                for (const auto& [key, value] : model.params) {
                    if (key == "is") is = value;
                    else if (key == "n") n = value;
                    else if (key == "cjo" || key == "cj0") cj0 = value;
                    else if (key == "vj" || key == "pb") vj = value;
                    else if (key == "m" || key == "mj") m = value;
                    else if (key == "tt") tt = value;
                    else if (key == "bv") bv = value;
                    else if (key == "rs") rs = value;
                    else if (key == "ibv") ibv = value;
                    else if (key == "fc") fc = value;
                    else if (key == "xti") xti = value;
                    else if (key == "eg") eg = value;
                    else if (key == "tnom") tnom = core::celsius_to_kelvin(value);
                    else if (key == "kf") kf = value;
                    else if (key == "af") af = value;
                    else unused.push_back(key);
                }
                warn_unused_card_names(state, "Diode model " + potential_model, unused);
                // ngspice-45.2 takes any FC and has no capacitance (NaN) above
                // VJ for one from 1 on; here that card is an error
                if (!(fc < 1.0)) {
                    throw ParseError(fmt::format("Diode model {}: FC must be below 1 (got {})",
                                                 potential_model, fc),
                                     state.line_number);
                }

                param_start = 4;  // Skip model name in parameter parsing
            }
            else {
                throw UnresolvedDefinition(fmt::format("Undefined diode model: {}", potential_model),
                                      state.line_number);
            }
        }
    }

    // Parse optional parameters (can override model parameters)
    for (size_t i = param_start; i < tokens.size(); ++i) {
        std::string param = tokens[i];
        std::transform(param.begin(), param.end(), param.begin(), ::tolower);

        size_t eq_pos = param.find('=');
        if (eq_pos != std::string::npos) {
            std::string key = param.substr(0, eq_pos);
            std::string value_str = param.substr(eq_pos + 1);

            const Real value = read_element_value(value_str, state);

            if (key == "is") {
                is = value;
            } else if (key == "n") {
                n = value;
            } else if (key == "area") {
                area = read_area(value_str, dev_name, state);
            } else {
                spdlog::warn("Line {}: {}: '{}' is not used", state.line_number, dev_name, tokens[i]);
            }
        } else if (i == 4 && param_start == 4 && is_positional_area(tokens[i])) {
            area = read_area(tokens[i], dev_name, state);
        } else {
            spdlog::warn("Line {}: {}: '{}' is not used", state.line_number, dev_name, tokens[i]);
        }
    }

    // RS, as in SPICE: the junction sits between an internal node and the
    // cathode, and RS between the anode and that node
    std::string junction_anode = anode;
    if (rs > 0.0) {
        junction_anode = dev_name + "#internal";
        state.circuit->add_resistor(dev_name + "#rs", anode, junction_anode, rs / (area * state.copies));
    }
    state.circuit->add_diode(dev_name, junction_anode, cathode, is, n, cj0, vj, m, xti, eg, tnom);
    auto diode = state.circuit->get_device(dev_name);
    if (tt != 0.0) {
        diode->set_parameter("tt", tt);
    }
    if (bv != 0.0) {
        diode->set_parameter("bv", bv);
    }
    if (ibv != 0.0) {
        diode->set_parameter("ibv", ibv);
    }
    diode->set_parameter("fc", fc);
    diode->set_parameter("kf", kf);
    diode->set_parameter("af", af);
    static_cast<devices::Diode&>(*diode).set_area(area);
    diode->set_parallel_copies(state.copies);
    spdlog::debug("Added diode: {} {} {} Is={:.3e}A N={:.3f} Cj0={:.3e}F Vj={:.3f}V M={:.3f}",
                  dev_name, anode, cathode, is, n, cj0, vj, m);
}

// The name of a switch's model on an S or W line, and ON or OFF after it. The
// card gives VT and VH (IT and IH for a W), RON and ROFF, with the defaults of
// ngspice-47: 0, 0, 1 ohm and 1/GMIN.
static devices::SwitchParams read_switch_card(const std::vector<std::string>& tokens, std::size_t model_index,
                                              DeviceType type, const std::string& dev_name, ParseState& state) {
    const std::string& name = tokens[model_index];
    const ModelDefinition* model = state.config->find_model(name);
    if (!model) {
        throw UnresolvedDefinition(fmt::format("Undefined switch model: {}", name), state.line_number);
    }
    const bool voltage = type == DeviceType::VSWITCH;
    if (model->device_type != type) {
        throw ParseError(fmt::format("Model {} is not of the type {}", name, voltage ? "SW" : "CSW"),
                         state.line_number);
    }
    devices::SwitchParams params;
    std::vector<std::string> unused;
    for (const auto& [key, value] : model->params) {
        if (key == (voltage ? "vt" : "it")) {
            params.threshold = value;
        } else if (key == (voltage ? "vh" : "ih")) {
            params.hysteresis = value;
        } else if (key == "ron" || key == "roff") {
            if (!(value > 0.0)) {
                throw ParseError(fmt::format("Model {}: {} must be positive", name, util::to_upper_copy(key)),
                                 state.line_number);
            }
            if (key == "ron") {
                params.on_resistance = value;
            } else {
                params.off_resistance = value;
            }
        } else {
            unused.push_back(util::to_upper_copy(key));
        }
    }
    warn_unused_card_names(state, fmt::format("Model {}", name), unused);
    for (std::size_t i = model_index + 1; i < tokens.size(); ++i) {
        if (util::equals_icase(tokens[i], "ON")) {
            params.initially_on = true;
        } else if (util::equals_icase(tokens[i], "OFF")) {
            params.initially_on = false;
        } else {
            spdlog::warn("Line {}: {}: '{}' is not used", state.line_number, dev_name, tokens[i]);
        }
    }
    return params;
}

// The letter S has two elements, told apart by the form of the line: a switch
// has four nodes and a model, an SCR three nodes and NAME=value parameters
static bool is_switch_line(const std::vector<std::string>& tokens) {
    return tokens.size() > 5 && tokens[4].find('=') == std::string::npos &&
           tokens[5].find('=') == std::string::npos;
}

// A switch in a subcircuit instance with M copies: M equal switches in
// parallel, whose control is the voltage of one and the current of all
static void add_switch_copies(devices::SwitchParams& params, bool current_control, const ParseState& state) {
    params.on_resistance /= state.instance_copies;
    if (params.off_resistance) *params.off_resistance /= state.instance_copies;
    if (current_control) {
        params.threshold *= state.instance_copies;
        params.hysteresis *= state.instance_copies;
    }
}

static void parse_voltage_switch_device(const std::vector<std::string>& tokens, const std::string& dev_name,
                                        ParseState& state) {
    // S<name> <n+> <n-> <nc+> <nc-> <model> [ON|OFF]
    auto params = read_switch_card(tokens, 5, DeviceType::VSWITCH, dev_name, state);
    add_switch_copies(params, false, state);
    state.circuit->add_switch(dev_name, tokens[1], tokens[2], tokens[3], tokens[4], params);
    state.circuit->get_device(dev_name)->set_parallel_copies(state.instance_copies);  // of ROFF = 1 / GMIN
}

static void parse_current_switch_device(const std::vector<std::string>& tokens, const std::string& dev_name,
                                        ParseState& state) {
    if (tokens.size() < 5) {
        throw ParseError("Invalid switch syntax: W<name> <n+> <n-> V<control> <model> [ON|OFF]",
                         state.line_number);
    }
    auto params = read_switch_card(tokens, 4, DeviceType::ISWITCH, dev_name, state);
    add_switch_copies(params, true, state);
    state.circuit->add_switch(dev_name, tokens[1], tokens[2], tokens[3], params);
    state.circuit->get_device(dev_name)->set_parallel_copies(state.instance_copies);
}

static void parse_scr_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state) {
    // SCR (Silicon Controlled Rectifier / Thyristor): S<name> <anode> <cathode> <gate> [model_name | parameters]
    if (is_switch_line(tokens)) {
        parse_voltage_switch_device(tokens, dev_name, state);
        return;
    }
    if (tokens.size() < 4) {
        throw ParseError("Invalid SCR syntax: S<name> <anode> <cathode> <gate> [model | parameters]", state.line_number);
    }
    std::string anode = tokens[1];
    std::string cathode = tokens[2];
    std::string gate = tokens[3];

    // Default SCR_N parameters
    Real vbf = 400.0;   // Forward breakover voltage [V] (100-1200V typical)
    Real igt = 20e-3;   // Gate trigger current [A] (5-50mA typical)
    Real ih = 10e-3;    // Holding current [A] (5-50mA typical)
    Real il = 30e-3;    // Latching current [A] (typically 2-3× IH)
    Real vgt = 1.0;     // Gate trigger voltage [V] (0.7-1.5V typical)
    Real ron = 0.1;     // On-state resistance [Ω] (0.01-1Ω typical)
    Real vtm = 1.5;     // On-state voltage drop [V] (1-2V typical)
    Real dv_dt = 10.0;  // dv/dt rating [V/μs] (optional, future use)
    Real tnom = state.default_tnom_kelvin();

    // Check if tokens[4] is a model reference
    size_t param_start = 4;
    if (tokens.size() > 4) {
        std::string potential_model = tokens[4];
        std::transform(potential_model.begin(), potential_model.end(),
                     potential_model.begin(), ::toupper);

        // Check if it's a parameter (contains '=')
        if (potential_model.find('=') == std::string::npos) {
            // It's a model reference
            const ModelDefinition* found_model = state.config->find_model(potential_model);
            if (found_model != nullptr) {
                const ModelDefinition& model = *found_model;

                // Verify model type
                if (model.device_type != DeviceType::SCR_N && model.device_type != DeviceType::SCR_P) {
                    throw ParseError(fmt::format("Model {} is not an SCR model", potential_model),
                                   state.line_number);
                }

                // Apply model parameters
                if (model.params.count("vbf")) vbf = model.params.at("vbf");
                if (model.params.count("igt")) igt = model.params.at("igt");
                if (model.params.count("ih")) ih = model.params.at("ih");
                if (model.params.count("il")) il = model.params.at("il");
                if (model.params.count("vgt")) vgt = model.params.at("vgt");
                if (model.params.count("ron")) ron = model.params.at("ron");
                if (model.params.count("vtm")) vtm = model.params.at("vtm");
                if (model.params.count("dv_dt")) dv_dt = model.params.at("dv_dt");
                if (model.params.count("tnom")) tnom = core::celsius_to_kelvin(model.params.at("tnom"));

                param_start = 5;  // Skip model name in parameter parsing
            }
            else {
                // As for every model name: one defined nowhere in the netlist
                // is an error, not the defaults without a message. .MODEL has
                // no SCR type, so the name is never found there.
                throw UnresolvedDefinition(
                    fmt::format("Undefined SCR model: {} (an SCR takes NAME=value parameters, "
                                "and a switch four nodes before its model)",
                                potential_model),
                    state.line_number);
            }
        }
    }

    // Parse optional parameters (can override model parameters)
    for (size_t i = param_start; i < tokens.size(); ++i) {
        std::string param = tokens[i];
        std::transform(param.begin(), param.end(), param.begin(), ::tolower);

        size_t eq_pos = param.find('=');
        if (eq_pos != std::string::npos) {
            std::string key = param.substr(0, eq_pos);
            std::string value_str = param.substr(eq_pos + 1);

            const Real value = read_element_value(value_str, state);

            if (key == "vbf") {
                vbf = value;
            } else if (key == "igt") {
                igt = value;
            } else if (key == "ih") {
                ih = value;
            } else if (key == "il") {
                il = value;
            } else if (key == "vgt") {
                vgt = value;
            } else if (key == "ron") {
                ron = value;
            } else if (key == "vtm") {
                vtm = value;
            } else if (key == "dv_dt") {
                dv_dt = value;
            } else if (key == "tnom") {
                tnom = core::celsius_to_kelvin(value);
            } else {
                spdlog::warn("Line {}: {}: '{}' is not used", state.line_number, dev_name, tokens[i]);
            }
        } else {
            spdlog::warn("Line {}: {}: '{}' is not used", state.line_number, dev_name, tokens[i]);
        }
    }

    state.circuit->add_scr_n(dev_name, anode, cathode, gate, vbf, igt, ih, il, vgt, ron, vtm, dv_dt, tnom);
    spdlog::debug("Added SCR_N: {} A={} K={} G={} VBF={:.1f}V IGT={:.3e}A IH={:.3e}A IL={:.3e}A "
                 "VGT={:.3f}V RON={:.3f}Ω VTM={:.3f}V DV_DT={:.1f}V/μs",
                 dev_name, anode, cathode, gate, vbf, igt, ih, il, vgt, ron, vtm, dv_dt);
}

static void parse_triac_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state) {
    // TRIAC (Triode for Alternating Current): Y<name> <mt2> <mt1> <gate> [model_name | parameters]
    // TRIAC implementation - bidirectional thyristor
    if (tokens.size() < 4) {
        throw ParseError("Invalid TRIAC syntax: Y<name> <mt2> <mt1> <gate> [model | parameters]", state.line_number);
    }
    std::string mt2 = tokens[1];
    std::string mt1 = tokens[2];
    std::string gate = tokens[3];

    // Default TRIAC parameters
    Real vbo = 400.0;    // Breakover voltage [V] (100-800V typical, both directions)
    Real igt = 20e-3;    // Gate trigger current [A] (5-50mA typical, both directions)
    Real ih = 10e-3;     // Holding current [A] (5-50mA typical, both directions)
    Real vgt = 1.0;      // Gate trigger voltage [V] (0.7-1.5V typical)
    Real ron = 0.1;      // On-state resistance [Ω] (0.01-1Ω typical)
    Real vtm = 1.5;      // On-state voltage drop [V] (1-2V typical)
    Real dv_dt = 10.0;   // dv/dt rating [V/μs] (optional, for snubber circuit design)
    Real tnom = state.default_tnom_kelvin();

    // Check if tokens[4] is a model reference
    size_t param_start = 4;
    if (tokens.size() > 4) {
        std::string potential_model = tokens[4];
        std::transform(potential_model.begin(), potential_model.end(),
                     potential_model.begin(), ::toupper);

        // Check if it's a parameter (contains '=')
        if (potential_model.find('=') == std::string::npos) {
            // It's a model reference
            const ModelDefinition* found_model = state.config->find_model(potential_model);
            if (found_model != nullptr) {
                const ModelDefinition& model = *found_model;

                // Verify model type
                if (model.device_type != DeviceType::TRIAC) {
                    throw ParseError(fmt::format("Model {} is not a TRIAC model", potential_model),
                                   state.line_number);
                }

                // Apply model parameters
                if (model.params.count("vbo")) vbo = model.params.at("vbo");
                if (model.params.count("igt")) igt = model.params.at("igt");
                if (model.params.count("ih")) ih = model.params.at("ih");
                if (model.params.count("vgt")) vgt = model.params.at("vgt");
                if (model.params.count("ron")) ron = model.params.at("ron");
                if (model.params.count("vtm")) vtm = model.params.at("vtm");
                if (model.params.count("dv_dt") || model.params.count("dvdt")) {
                    dv_dt = model.params.count("dv_dt") ? model.params.at("dv_dt") : model.params.at("dvdt");
                }
                if (model.params.count("tnom")) tnom = core::celsius_to_kelvin(model.params.at("tnom"));

                param_start = 5;  // Skip model name in parameter parsing
            }
            else {
                throw UnresolvedDefinition(
                    fmt::format("Undefined TRIAC model: {} (a TRIAC takes NAME=value parameters)",
                                potential_model),
                    state.line_number);
            }
        }
    }

    // Parse optional parameters (can override model parameters)
    for (size_t i = param_start; i < tokens.size(); ++i) {
        std::string param = tokens[i];
        std::transform(param.begin(), param.end(), param.begin(), ::tolower);

        size_t eq_pos = param.find('=');
        if (eq_pos != std::string::npos) {
            std::string key = param.substr(0, eq_pos);
            std::string value_str = param.substr(eq_pos + 1);

            const Real value = read_element_value(value_str, state);

            if (key == "vbo") {
                vbo = value;
            } else if (key == "igt") {
                igt = value;
            } else if (key == "ih") {
                ih = value;
            } else if (key == "vgt") {
                vgt = value;
            } else if (key == "ron") {
                ron = value;
            } else if (key == "vtm") {
                vtm = value;
            } else if (key == "dv_dt" || key == "dvdt") {
                dv_dt = value;
            } else if (key == "tnom") {
                tnom = core::celsius_to_kelvin(value);
            } else {
                spdlog::warn("Line {}: {}: '{}' is not used", state.line_number, dev_name, tokens[i]);
            }
        } else {
            spdlog::warn("Line {}: {}: '{}' is not used", state.line_number, dev_name, tokens[i]);
        }
    }

    state.circuit->add_triac(dev_name, mt2, mt1, gate, vbo, igt, ih, vgt, ron, vtm, dv_dt, tnom);
    spdlog::debug("Added TRIAC: {} MT2={} MT1={} G={} VBO={:.1f}V IGT={:.3e}A IH={:.3e}A "
                 "VGT={:.3f}V RON={:.3f}Ω VTM={:.3f}V DV_DT={:.1f}V/μs",
                 dev_name, mt2, mt1, gate, vbo, igt, ih, vgt, ron, vtm, dv_dt);
}

// A JFET, J<name> <drain> <gate> <source> <model> [<area>], with the model of an
// NJF or PJF card (devices::JFET, ngspice's level 1). The area multiplies
// BETA, IS, CGS and CGD, as in SPICE. A card parameter the device does not
// use is named in a warning (warn_unused_card_names), as are the tokens
// after the area (OFF, IC=, TEMP=), which the device does not take either.
static void parse_jfet_device(const std::vector<std::string>& tokens, const std::string& dev_name,
                              ParseState& state) {
    if (tokens.size() < 5) {
        throw ParseError("Invalid JFET syntax: J<name> <drain> <gate> <source> <model> [area]",
                         state.line_number);
    }
    const std::string model_name = tokens[4];
    const ModelDefinition* model = state.config->find_model(model_name);
    if (model == nullptr) {
        throw UnresolvedDefinition(fmt::format("Undefined JFET model: {}", model_name), state.line_number);
    }
    if (model->device_type != DeviceType::JFET_N && model->device_type != DeviceType::JFET_P) {
        throw ParseError(fmt::format("Model {} is not a JFET model (NJF or PJF)", model_name),
                         state.line_number);
    }
    Real beta = 1e-4, vto = -2.0, lambda = 0.0, is = 1e-14, n = 1.0, cgs = 0.0, cgd = 0.0;
    Real pb = 1.0, fc = 0.5, tnom = 300.15, eg = 1.11;
    // RD and RS, in series with the drain and the source. VTO moves with
    // the temperature by VTOTC, or by -TCV when the card has no VTOTC; BETA
    // by BETATCE, or by BEX when the card has no BETATCE (a coefficient
    // given as 0 counts as given), as in ngspice-45.2 (run 2026-11-28)
    Real rd = 0.0, rs = 0.0, tcv = 0.0, bex = 0.0;
    std::optional<Real> vtotc, betatce;
    Real kf = 0.0, af = 1.0, doping_tail = 1.0;
    std::vector<std::string> unused;
    for (const auto& [key, value] : model->params) {
        if (key == "beta") beta = value;
        else if (key == "vto") vto = value;
        else if (key == "lambda") lambda = value;
        else if (key == "kf") kf = value;
        else if (key == "af") af = value;
        else if (key == "is") is = value;
        else if (key == "n") n = value;
        else if (key == "cgs") cgs = value;
        else if (key == "cgd") cgd = value;
        else if (key == "pb") pb = value;
        else if (key == "fc") fc = value;
        else if (key == "tnom") tnom = core::celsius_to_kelvin(value);
        else if (key == "eg") eg = value;
        else if (key == "rd")
            rd = value;
        else if (key == "rs")
            rs = value;
        else if (key == "tcv")
            tcv = value;
        else if (key == "vtotc")
            vtotc = value;
        else if (key == "bex")
            bex = value;
        else if (key == "betatce")
            betatce = value;
        else if (key == "level" && value == 1.0) {}
        else if (key == "b") doping_tail = value;
        else unused.push_back(key);
    }
    warn_unused_card_names(state, "JFET model " + model_name, unused);
    if (rd < 0.0 || rs < 0.0) {
        throw ParseError(fmt::format("JFET model {}: RD and RS must not be negative", model_name),
                         state.line_number);
    }
    Real area = 1.0;
    std::vector<std::string> ignored;
    for (std::size_t i = 5; i < tokens.size(); ++i) {
        if (util::starts_with_icase(tokens[i], "AREA=")) {
            area = read_area(tokens[i].substr(5), dev_name, state);
        } else if (i == 5 && is_positional_area(tokens[i])) {
            area = read_area(tokens[i], dev_name, state);
        } else {
            ignored.push_back(tokens[i]);
        }
    }
    const Real size = area * state.copies;
    for (Real* extensive : {&beta, &is, &cgs, &cgd}) *extensive *= size;
    // The flicker noise KF |Id|^AF of M transistors with Id / M each
    kf *= std::pow(state.copies, 1.0 - af);
    warn_unused_card_names(state, "JFET " + dev_name, ignored);
    try {
        // RD and RS, as SPICE has them and as the diode's RS is built: the
        // channel and the gate junctions sit between internal nodes, with a
        // resistor from each terminal to its node; the area and M divide them
        const auto [drain, source] = state.circuit->add_fet_contacts(dev_name, tokens[1], tokens[3],
                                                                   rd / size, rs / size);
        state.circuit->add_jfet(dev_name, drain, tokens[2], source,
                                model->device_type == DeviceType::JFET_P, beta, vto, lambda, is, n,
                                cgs, cgd, pb, fc, tnom, eg, vtotc ? *vtotc : -tcv, bex, betatce,
                                kf, af, doping_tail);
        state.circuit->get_device(dev_name)->set_parallel_copies(state.copies);
    } catch (const std::runtime_error& e) {
        throw ParseError(fmt::format("{}: {}", dev_name, e.what()), state.line_number);
    }
}

static void parse_mesfet_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state) {
    // MESFET: Z<name> <drain> <gate> <source> [model_name | NMF|PMF [parameters]]
    // MESFET (Metal-Semiconductor FET) implementation
    if (tokens.size() < 4) {
        throw ParseError("Invalid MESFET syntax: Z<name> <drain> <gate> <source> [model | NMF|PMF [parameters]]", state.line_number);
    }
    std::string drain = tokens[1];
    std::string gate = tokens[2];
    std::string source = tokens[3];

    // Default MESFET parameters
    int model = 1;           // the netlist's LEVEL: 1, Statz's model, as in ngspice
    Real beta = devices::kDefaultMesfetBeta;  // ngspice-45.2's defaults (mesfet_defaults.hpp)
    // Threshold voltage [V]: the device's default for its polarity
    // (MESFET::default_vto, -2 V for n-channel and +2 V for p-channel
    // depletion), n-channel until the polarity is known
    Real vto = devices::MESFET_N::default_vto;
    Real lambda = devices::kDefaultMesfetLambda;
    Real alpha = 2.0;        // Saturation voltage parameter [1/V] (Curtice)
    Real b = 0.3;            // Doping tail parameter (Statz)
    Real vp = 3.0;           // Pinch-off voltage [V] (Statz)
    Real is = devices::kDefaultMesfetIs;
    Real cgs = devices::kDefaultMesfetCgs;
    Real cgd = devices::kDefaultMesfetCgd;
    Real cds = devices::kDefaultMesfetCds;
    Real pb = devices::kDefaultMesfetPb;      // Built-in potential of the gate charge [V]
    Real kf = 0.0;           // Flicker noise coefficient
    Real af = 1.0;           // Flicker noise current exponent
    Real ef = 1.0;           // Flicker noise frequency exponent
    Real tnom = state.default_tnom_kelvin();
    Real area = 1.0, copies = 1.0;
    Real rd = 0.0, rs = 0.0;

    // Determine channel type: NMF (n-channel) or PMF (p-channel)
    std::string mesfet_type;  // Will be set to "NMF" or "PMF"
    bool is_p_channel = false;
    bool p_model_threshold = false;

    // Check if tokens[4] is a model reference or type specifier
    size_t param_start = 4;
    if (tokens.size() > 4) {
        std::string potential_model = tokens[4];
        std::transform(potential_model.begin(), potential_model.end(),
                     potential_model.begin(), ::toupper);

        // A type specifier (NMF or PMF) that names no card
        if ((potential_model == "NMF" || potential_model == "PMF") &&
            card_named_as_keyword(potential_model, state) == nullptr) {
            mesfet_type = potential_model;
            is_p_channel = (potential_model == "PMF");
            if (is_p_channel) {
                vto = devices::MESFET_P::default_vto;
            }
            param_start = 5;  // Parameters start after type
        }
        // Check if it's a parameter (contains '=')
        else if (potential_model.find('=') == std::string::npos) {
            // It's a model reference
            const ModelDefinition* found_model = state.config->find_model(potential_model);
            if (found_model != nullptr) {
                const ModelDefinition& model_def = *found_model;

                // Verify model type
                if (model_def.device_type != DeviceType::MESFET_N &&
                    model_def.device_type != DeviceType::MESFET_P) {
                    throw ParseError(fmt::format("Model {} is not a MESFET model", potential_model),
                                   state.line_number);
                }

                // Both model cards specify VTO in the N-channel frame.
                is_p_channel = (model_def.device_type == DeviceType::MESFET_P);
                mesfet_type = is_p_channel ? "PMF" : "NMF";
                p_model_threshold = is_p_channel;

                // Apply model parameters
                if (model_def.params.count("level")) model = static_cast<int>(model_def.params.at("level"));
                if (model_def.params.count("beta")) beta = model_def.params.at("beta");
                if (model_def.params.count("vto")) vto = model_def.params.at("vto");
                if (model_def.params.count("lambda")) lambda = model_def.params.at("lambda");
                if (model_def.params.count("alpha")) alpha = model_def.params.at("alpha");
                if (model_def.params.count("b")) b = model_def.params.at("b");
                if (model_def.params.count("is")) is = model_def.params.at("is");
                if (model_def.params.count("cgs")) cgs = model_def.params.at("cgs");
                if (model_def.params.count("cgd")) cgd = model_def.params.at("cgd");
                if (model_def.params.count("cds")) cds = model_def.params.at("cds");
                if (model_def.params.count("pb")) pb = model_def.params.at("pb");
                if (model_def.params.count("rd")) rd = model_def.params.at("rd");
                if (model_def.params.count("rs")) rs = model_def.params.at("rs");
                if (model_def.params.count("kf")) kf = model_def.params.at("kf");
                if (model_def.params.count("af")) af = model_def.params.at("af");
                if (model_def.params.count("ef")) ef = model_def.params.at("ef");
                if (model_def.params.count("tnom")) tnom = core::celsius_to_kelvin(model_def.params.at("tnom"));
                std::vector<std::string> unused;
                for (const auto& [key, value] : model_def.params) {
                    static const std::set<std::string> kMesfet = {
                        "level", "beta", "vto", "lambda", "alpha", "b", "is", "cgs", "cgd",
                        "cds", "pb", "rd", "rs", "kf", "af", "ef", "tnom"};
                    if (!kMesfet.count(key)) unused.push_back(key);
                }
                warn_unused_card_names(state, "MESFET model " + potential_model, unused);

                param_start = 5;  // Skip model name in parameter parsing
            } else {
                throw UnresolvedDefinition(fmt::format("Undefined MESFET model: {}", potential_model),
                                      state.line_number);
            }
        } else {
            // It's a parameter, assume default NMF
            mesfet_type = "NMF";
        }
    } else {
        // No model/type specified, assume default NMF
        mesfet_type = "NMF";
    }

    // Parse optional parameters (can override model parameters)
    for (size_t i = param_start; i < tokens.size(); ++i) {
        std::string param = tokens[i];
        std::transform(param.begin(), param.end(), param.begin(), ::tolower);

        size_t eq_pos = param.find('=');
        if (eq_pos != std::string::npos) {
            std::string key = param.substr(0, eq_pos);
            std::string value_str = param.substr(eq_pos + 1);

            const Real value = read_element_value(value_str, state);

            if (key == "level" || key == "model") {
                model = static_cast<int>(value);
            } else if (key == "area") {
                area = value;
            } else if (key == "m") {
                copies = value;
            } else if (key == "beta") {
                beta = value;
            } else if (key == "vto") {
                vto = value;
                p_model_threshold = false;  // The instance override uses the signed device voltage.
            } else if (key == "lambda") {
                lambda = value;
            } else if (key == "alpha") {
                alpha = value;
            } else if (key == "b") {
                b = value;
            } else if (key == "cgs") {
                cgs = value;
            } else if (key == "cgd") {
                cgd = value;
            } else if (key == "cds") {
                cds = value;
            } else if (key == "pb") {
                pb = value;
            } else if (key == "kf") {
                kf = value;
            } else if (key == "af") {
                af = value;
            } else if (key == "ef") {
                ef = value;
            } else if (key == "tnom") {
                tnom = core::celsius_to_kelvin(value);
            } else {
                spdlog::warn("Line {}: {}: '{}' is not used", state.line_number, dev_name, tokens[i]);
            }
        } else if (i == 5 && param_start == 5 && is_positional_area(tokens[i])) {
            area = read_area(tokens[i], dev_name, state);
        } else {
            spdlog::warn("Line {}: {}: '{}' is not used", state.line_number, dev_name, tokens[i]);
        }
    }
    copies *= state.instance_copies;

    // LEVEL 1, the default, is Statz's model, as ngspice-47's MESFET is (its
    // LEVEL 1); ngspice's other levels are other models, not modelled here.
    // Curtice's model is the library's (CircuitGraph::add_mesfet_n with 1),
    // not a netlist's level.
    if (model != 1) {
        throw ParseError(fmt::format("MESFET LEVEL {} is not modelled: LEVEL 1, the default, is "
                                     "Statz's model, as in ngspice",
                                     model),
                         state.line_number);
    }
    if (rd < 0.0 || rs < 0.0) {
        throw ParseError(fmt::format("{}: MESFET RD and RS must not be negative", dev_name), state.line_number);
    }
    // Parallel copies and channel area both scale the contact conductances.
    // At zero scale the channel is open and needs no internal contact nodes.
    const Real scale = area * copies;
    const auto [channel_drain, channel_source] = state.circuit->add_fet_contacts(
        dev_name, drain, source, scale > 0.0 ? rd / scale : 0.0, scale > 0.0 ? rs / scale : 0.0);
    constexpr int kStatz = 2;  // CircuitGraph::add_mesfet_n's Statz
    model = kStatz;
    const std::string model_str = "Statz";
    if (is_p_channel) {
        state.circuit->add_mesfet_p(dev_name, channel_drain, gate, channel_source, model, beta, vto, lambda, alpha, b, vp,
                                    cgs, cgd, cds, kf, af, ef, tnom);
        auto fet = std::static_pointer_cast<devices::MESFET_P>(state.circuit->get_device(dev_name));
        if (p_model_threshold) fet->set_model_threshold(vto);
        fet->set_instance_scale(area, copies);
        fet->set_gate_saturation_current(is);
        fet->set_gate_potential(pb);
        spdlog::debug("Added MESFET_P: {} D={} G={} S={} model={} BETA={:.3e}A/V² VTO={:.3f}V LAMBDA={:.3f}/V",
                     dev_name, drain, gate, source, model_str, beta, vto, lambda);
    } else {
        state.circuit->add_mesfet_n(dev_name, channel_drain, gate, channel_source, model, beta, vto, lambda, alpha, b, vp,
                                    cgs, cgd, cds, kf, af, ef, tnom);
        auto fet = std::static_pointer_cast<devices::MESFET_N>(state.circuit->get_device(dev_name));
        fet->set_instance_scale(area, copies);
        fet->set_gate_saturation_current(is);
        fet->set_gate_potential(pb);
        spdlog::debug("Added MESFET_N: {} D={} G={} S={} model={} BETA={:.3e}A/V² VTO={:.3f}V LAMBDA={:.3f}/V",
                     dev_name, drain, gate, source, model_str, beta, vto, lambda);
    }
}

// A fourth node precedes the model. Use the same decision when mapping
// the pins of a subcircuit and when constructing the device.
static std::size_t bjt_model_index(const std::vector<std::string>& tokens, const SimulationConfig& config) {
    if (tokens.size() < 6 || tokens[5].find('=') != std::string::npos) return 4;
    const std::string candidate = util::to_upper_copy(tokens[5]);
    return candidate == "NPN" || candidate == "PNP" || config.find_model(candidate) ? 5 : 4;
}

static void parse_bjt_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state) {
    // BJT: Q<name> <collector> <base> <emitter> [substrate] <type_or_model> [is=<value>] [bf=<value>] [n=<value>]
    // type: NPN or PNP, or model_name (e.g., 2N3904)
    if (tokens.size() < 5) {
        throw ParseError("Invalid BJT syntax: Q<name> <collector> <base> <emitter> [substrate] <NPN|PNP|model> [parameters]", state.line_number);
    }
    std::string collector = tokens[1];
    std::string base = tokens[2];
    std::string emitter = tokens[3];
    const auto model_index = bjt_model_index(tokens, *state.config);
    const auto substrate = model_index == 5 ? std::optional(tokens[4]) : std::nullopt;
    const std::string type_or_model = util::to_upper_copy(tokens[model_index]);

    // Check if it's a model reference
    // The card's parameters, then the element line's (set_bjt_parameter)
    bool pnp = false;
    devices::BJTParams params;
    const bool keyword = type_or_model == "NPN" || type_or_model == "PNP";
    const ModelDefinition* found_model = keyword ? card_named_as_keyword(type_or_model, state)
                                                 : state.config->find_model(type_or_model);
    if (keyword && found_model == nullptr) {
        params.tnom = state.default_tnom_kelvin();
        pnp = type_or_model == "PNP";
    } else {
        if (found_model == nullptr) {
            throw UnresolvedDefinition(fmt::format("Undefined BJT model: {}", type_or_model), state.line_number);
        }
        const ModelDefinition& model = *found_model;
        if (model.device_type == DeviceType::BJT_NPN) {
            pnp = false;
        } else if (model.device_type == DeviceType::BJT_PNP) {
            pnp = true;
        } else {
            throw ParseError(fmt::format("Model {} is not a BJT model", type_or_model), state.line_number);
        }
        std::vector<std::string> unused;
        params = devices::bjt_params_from_model(model.params, &unused);
        warn_unused_card_names(state, "BJT model " + type_or_model, unused);
    }

    Real area = 1.0;
    for (size_t i = model_index + 1; i < tokens.size(); ++i) {
        std::string param = tokens[i];
        std::transform(param.begin(), param.end(), param.begin(), ::tolower);
        const size_t eq_pos = param.find('=');
        if (param.starts_with("area=")) {
            area = read_area(param.substr(5), dev_name, state);
        } else if (i == model_index + 1 && is_positional_area(param)) {
            area = read_area(param, dev_name, state);
        } else if (eq_pos == std::string::npos ||
            !devices::set_bjt_parameter(params, param.substr(0, eq_pos),
                                        read_element_value(param.substr(eq_pos + 1), state))) {
            spdlog::warn("Line {}: {}: '{}' is not used", state.line_number, dev_name, tokens[i]);
        }
    }

    // An FC above 0.9999 is taken as 0.9999 (the device limits it), named
    // once per card, as ngspice-45.2 does
    if (params.fc > devices::kBjtMaxFc &&
        state.warned_card_names.insert("BJT " + type_or_model + ": fc limited").second) {
        spdlog::warn("BJT model {}: FC limited to {}", type_or_model, devices::kBjtMaxFc);
    }
    warn_negative_series_resistances(state, "BJT model " + type_or_model,
                                     {{"RB", params.rb}, {"RBM", params.rbm}, {"RE", params.re}, {"RC", params.rc}});
    params = params.sized(area, state.copies);
    state.circuit->add_bjt(dev_name, collector, base, emitter, pnp, params, substrate);
    spdlog::debug("Added BJT_{}: {} C={} B={} E={} Is={:.3e}A BF={:.1f} VAF={:.3g} IKF={:.3g}",
                  pnp ? "PNP" : "NPN", dev_name, collector, base, emitter, params.is,
                  params.beta_f, params.vaf, params.ikf);
}

// Gives a device the parameters of its card or element line by name
// (Device::set_parameter), so that what they do not give keeps the device's
// own default. TNOM is in degrees Celsius in the netlist and in kelvin in the
// device. A parameter the device does not have, or a value it rejects, gets a
// warning.
static void set_parameters_by_name(devices::Device& device, const std::map<std::string, Real>& params,
                                   const std::string& what) {
    for (const auto& [key, written] : params) {
        if (key == "level") {
            continue;
        }
        const Real value = (key == "tnom") ? core::celsius_to_kelvin(written) : written;
        if (!device.set_parameter(key, value)) {
            spdlog::warn("{}: {}={} is not a parameter of this device or is out of range; ignored",
                         what, key, written);
        }
    }
}

// The index of the model token of an M line: 5 when the line has four
// terminals, M<name> <d> <g> <s> <b> <model>, which it has when the sixth token
// names a model or starts with NMOS or PMOS; 4 otherwise, the bulk then tied to
// the source. parse_mosfet_device and the renaming of a subcircuit body both
// read an M line's nodes through this.
static std::size_t mosfet_model_index(const std::vector<std::string>& tokens,
                                      const SimulationConfig& config) {
    if (tokens.size() < 6) {
        return 4;
    }
    std::string candidate = tokens[5];
    std::transform(candidate.begin(), candidate.end(), candidate.begin(), ::toupper);
    const bool nmos_or_pmos = candidate.rfind("NMOS", 0) == 0 || candidate.rfind("PMOS", 0) == 0;
    return (nmos_or_pmos || config.find_model(candidate) != nullptr) ? 5 : 4;
}

static Real mos_parameter(const std::map<std::string, Real>& params, const char* key, Real fallback) {
    const auto found = params.find(key);
    return found == params.end() ? fallback : found->second;
}

// The bulk junctions of a level-1 or level-3 MOSFET, from its card (none
// without a .MODEL card) and its element line. mjsw: the level's default.
static devices::MosBulkCard mos_bulk_card(const ModelDefinition* model, const std::map<std::string, Real>& instance,
                                          Real mjsw) {
    devices::MosBulkCard bulk;
    bulk.mjsw = mjsw;
    if (!model) return bulk;
    const auto& card = model->params;
    bulk.is = mos_parameter(card, "is", bulk.is);
    bulk.js = mos_parameter(card, "js", bulk.js);
    bulk.cbd = mos_parameter(card, "cbd", bulk.cbd);
    bulk.cbs = mos_parameter(card, "cbs", bulk.cbs);
    bulk.cbd_given = card.count("cbd") > 0;
    bulk.cbs_given = card.count("cbs") > 0;
    bulk.cj = mos_parameter(card, "cj", bulk.cj);
    bulk.cjsw = mos_parameter(card, "cjsw", bulk.cjsw);
    bulk.pb = mos_parameter(card, "pb", bulk.pb);
    bulk.mj = mos_parameter(card, "mj", bulk.mj);
    bulk.mjsw = mos_parameter(card, "mjsw", bulk.mjsw);
    bulk.fc = mos_parameter(card, "fc", bulk.fc);
    bulk.ad = mos_parameter(instance, "ad", bulk.ad);
    bulk.as = mos_parameter(instance, "as", bulk.as);
    bulk.pd = mos_parameter(instance, "pd", bulk.pd);
    bulk.ps = mos_parameter(instance, "ps", bulk.ps);
    return bulk;
}

// The explicit resistance takes precedence on each terminal separately.
static std::pair<Real, Real> level1_contact_resistances(ParseState& state, const ModelDefinition* model,
        const std::map<std::string, Real>& instance, const std::string& device, Real copies) {
    if (!model) return {0.0, 0.0};
    const auto& card = model->params;
    const Real sheet = mos_parameter(card, "rsh", 0.0);
    const Real nrd = mos_parameter(instance, "nrd", 1.0), nrs = mos_parameter(instance, "nrs", 1.0);
    const Real rd = mos_parameter(card, "rd", std::max(sheet, 0.0) * std::max(nrd, 0.0));
    const Real rs = mos_parameter(card, "rs", std::max(sheet, 0.0) * std::max(nrs, 0.0));
    warn_negative_series_resistances(state, "MOSFET model " + model->name + " (level 1)",
                                     {{"RSH", sheet}, {"RD", rd}, {"RS", rs}});
    warn_negative_series_resistances(state, device, {{"NRD", nrd}, {"NRS", nrs}});
    // set_parallel_multiplier retains the device default of one for invalid M.
    const Real scale = copies > 0.0 && std::isfinite(copies) ? copies : 1.0;
    return {rd / scale, rs / scale};
}

static void parse_mosfet_device(const std::vector<std::string>& tokens, const std::string& dev_name, const std::string& line, ParseState& state) {
    // MOSFET: M<name> <drain> <gate> <source> [<bulk>] <type_or_model> [parameters]
    // 3-terminal: M<name> <drain> <gate> <source> <NMOS|PMOS|model> [params]
    // 4-terminal: M<name> <drain> <gate> <source> <bulk> <model> [params]

    spdlog::trace("Parsing MOSFET line: {}", line);

    if (tokens.size() < 5) {
        throw ParseError("Invalid MOSFET syntax: M<name> <drain> <gate> <source> [<bulk>] <NMOS|PMOS|model> [parameters]", state.line_number);
    }

    std::string drain = tokens[1];
    std::string gate = tokens[2];
    std::string source = tokens[3];
    std::string bulk;  // Optional (for 4-terminal devices)
    std::string type_or_model;
    size_t param_start_idx;  // Index where optional parameters start

    // Determine if 3-terminal or 4-terminal syntax (mosfet_model_index)
    std::string candidate_model_4 = tokens[4];
    std::transform(candidate_model_4.begin(), candidate_model_4.end(), candidate_model_4.begin(), ::toupper);

    const bool is_4_terminal = mosfet_model_index(tokens, *state.config) == 5;
    if (is_4_terminal) {
        bulk = tokens[4];
        type_or_model = tokens[5];
        std::transform(type_or_model.begin(), type_or_model.end(), type_or_model.begin(), ::toupper);
        param_start_idx = 6;
    }

    if (!is_4_terminal) {
        // 3-terminal syntax (or fallback)
        bulk = source;  // Bulk tied to source by default
        type_or_model = candidate_model_4;
        param_start_idx = 5;
    }

    // Check if it's a model reference
    std::string mosfet_type;
    Real kp = 2e-5;      // Default
    Real w = 10e-6;      // Default
    Real l = 1e-6;       // Default
    Real vth = 0.7;      // Will be set based on type
    Real kf = 0.0;       // Flicker noise coefficient
    Real af = 1.0;       // Flicker noise exponent (level 1: of the frequency)
    Real gamma = 2.0 / 3.0;  // Channel thermal noise coefficient (SPICE's level 1)
    Real gamma_body = 0.0;   // Level 1: GAMMA of the card, the body effect
    Real phi = 0.6;          // Level 1: PHI
    Real lambda = 0.0;       // Level 1: LAMBDA
    Real cgso = 0.0, cgdo = 0.0, cgbo = 0.0;  // Level-1 overlap capacitances per metre
    Real level1_tnom = state.default_tnom_kelvin();
    std::optional<Real> level1_tox;  // Level 1: TOX of the card
    Real mult_i = 1.0;   // BSIM4 variability multiplier for current
    Real mult_q = 1.0;   // BSIM4 variability multiplier for charge
    Real mult_fn = 1.0;  // BSIM4 variability multiplier for flicker noise

    // The SiC MOSFET, GaN HEMT, FinFET, VDMOS and IGBT take their parameters
    // by name with their own defaults (set_parameters_by_name)

    // Check if it's a model reference first (higher priority); NMOS or PMOS
    // may name a card further down the netlist (card_named_as_keyword)
    const ModelDefinition* found_model = (type_or_model == "NMOS" || type_or_model == "PMOS")
                                             ? card_named_as_keyword(type_or_model, state)
                                             : state.config->find_model(type_or_model);

    if (found_model != nullptr) {
        // Model reference found
        spdlog::debug("[Parser] Found model definition for '{}'", type_or_model);

        const ModelDefinition& model = *found_model;

        // Verify model type
        if (model.device_type == DeviceType::MOSFET_N) {
            // A level-1 card takes the defaults of ngspice-47: VTO 0, KP
            // 2e-5, GAMMA 0, PHI 0.6, LAMBDA 0, W = L = 100 um
            mosfet_type = "NMOS";
            vth = 0.0;
            w = 100e-6;
            l = 100e-6;
        } else if (model.device_type == DeviceType::MOSFET_P) {
            mosfet_type = "PMOS";
            vth = 0.0;
            w = 100e-6;
            l = 100e-6;
        } else if (model.device_type == DeviceType::MOSFET_LEVEL3_N ||
                   model.device_type == DeviceType::MOSFET_LEVEL3_P) {
            // Level 3 takes SPICE's DEFW and DEFL, 100 um, as ngspice-47
            mosfet_type = (model.device_type == DeviceType::MOSFET_LEVEL3_N) ? "LEVEL3_N" : "LEVEL3_P";
            w = 100e-6;
            l = 100e-6;
        } else if (model.device_type == DeviceType::MOSFET_BSIM3_N ||
                   model.device_type == DeviceType::MOSFET_BSIM3_P ||
                   model.device_type == DeviceType::MOSFET_BSIM4_N ||
                   model.device_type == DeviceType::MOSFET_BSIM4_P) {
            // BSIM3 and BSIM4 take their instance defaults W = L = 5 um, as
            // ngspice-47
            static const std::map<DeviceType, std::string> kNames = {
                {DeviceType::MOSFET_BSIM3_N, "BSIM3_N"}, {DeviceType::MOSFET_BSIM3_P, "BSIM3_P"},
                {DeviceType::MOSFET_BSIM4_N, "BSIM4_N"}, {DeviceType::MOSFET_BSIM4_P, "BSIM4_P"}};
            mosfet_type = kNames.at(model.device_type);
            w = 5e-6;
            l = 5e-6;
        } else if (model.device_type == DeviceType::MOSFET_SIC_N) {
            mosfet_type = "SIC_N";
        } else if (model.device_type == DeviceType::MOSFET_SIC_P) {
            mosfet_type = "SIC_P";
        } else if (model.device_type == DeviceType::GAN_HEMT_N) {
            mosfet_type = "GAN_HEMT_N";
        } else if (model.device_type == DeviceType::GAN_HEMT_P) {
            mosfet_type = "GAN_HEMT_P";
        } else if (model.device_type == DeviceType::FINFET_N) {
            mosfet_type = "FINFET_N";
        } else if (model.device_type == DeviceType::FINFET_P) {
            mosfet_type = "FINFET_P";
        } else if (model.device_type == DeviceType::VDMOS_N) {
            mosfet_type = "VDMOS_N";
        } else if (model.device_type == DeviceType::VDMOS_P) {
            mosfet_type = "VDMOS_P";
        } else if (model.device_type == DeviceType::IGBT_N) {
            mosfet_type = "IGBT_N";
        } else if (model.device_type == DeviceType::IGBT_P) {
            mosfet_type = "IGBT_P";
        } else {
            throw ParseError(fmt::format("Model {} is not a MOSFET model", type_or_model), state.line_number);
        }

        // Apply model parameters
        spdlog::debug("[Parser] Applying model '{}' parameters (device_type={})", type_or_model, static_cast<int>(model.device_type));
        spdlog::debug("[Parser] Model has {} parameters", model.params.size());

        if (model.params.count("kp")) {
            kp = model.params.at("kp");
            spdlog::debug("[Parser] Found KP in model: {:.3e}", kp);
        } else {
            spdlog::debug("[Parser] KP not found in model, using default: {:.3e}", kp);
        }

        if (model.params.count("w")) w = model.params.at("w");
        if (model.params.count("l")) l = model.params.at("l");
        if (model.params.count("vth")) vth = model.params.at("vth");
        if (model.params.count("vto")) {
            vth = model.params.at("vto");
            spdlog::debug("[Parser] Found VTO in model: {:.3f}", vth);
        }
        if (model.params.count("kf")) kf = model.params.at("kf");
        if (model.params.count("af")) af = model.params.at("af");
        if (mosfet_type == "NMOS" || mosfet_type == "PMOS") {
            // SPICE's level 1: GAMMA is the body effect; the names it does
            // not use are named. TOX gives Cox = 3.9 eps0 / TOX, and a card
            // without KP takes KP = U0 Cox, U0 (or UO) 600 cm^2/Vs, as in
            // ngspice-45.2 (run 2026-11-29); Cox is also that of the flicker
            // noise and of the gate capacitances (MOSFET_Level1::set_oxide_thickness)
            static const std::set<std::string> kLevel1 = {"level", "kp", "w", "l", "vth", "vto",
                                                          "kf", "af", "gamma", "phi", "lambda", "tnom",
                                                          "tox", "u0", "uo", "cgso", "cgdo", "cgbo",
                                                          "cbd", "cbs", "cj", "cjsw", "mj", "mjsw", "pb", "fc",
                                                          "rd", "rs", "rsh", "is", "js"};
            if (model.params.count("cgso")) cgso = model.params.at("cgso");
            if (model.params.count("cgdo")) cgdo = model.params.at("cgdo");
            if (model.params.count("cgbo")) cgbo = model.params.at("cgbo");
            if (const auto it = model.params.find("tnom"); it != model.params.end()) {
                level1_tnom = core::celsius_to_kelvin(it->second);
            }
            if (model.params.count("gamma")) gamma_body = model.params.at("gamma");
            if (model.params.count("phi")) phi = model.params.at("phi");
            if (model.params.count("lambda")) lambda = model.params.at("lambda");
            if (model.params.count("tox")) {
                level1_tox = model.params.at("tox");
                if (!(*level1_tox > 0.0)) {
                    throw ParseError(fmt::format("MOSFET model {} (level 1): TOX must be above 0",
                                                 type_or_model),
                                     state.line_number);
                }
                if (!model.params.count("kp")) {
                    const Real u0 = model.params.count("u0")   ? model.params.at("u0")
                                    : model.params.count("uo") ? model.params.at("uo")
                                                               : 600.0;
                    kp = u0 * 1e-4 * core::OXIDE_PERMITTIVITY / *level1_tox;
                }
            }
            std::vector<std::string> unused;
            for (const auto& [key, value] : model.params) {
                if (!kLevel1.count(key)) {
                    unused.push_back(key);
                }
            }
            warn_unused_card_names(state, "MOSFET model " + type_or_model + " (level 1)", unused);
        }
    } else if (type_or_model == "NMOS" || type_or_model == "PMOS") {
        // Direct type specification (no model defined)
        spdlog::info("[Parser] Using direct type specification for '{}'", type_or_model);
        mosfet_type = type_or_model;
        vth = (mosfet_type == "NMOS") ? 0.7 : -0.7;
    } else {
        // Neither model nor direct type found
        throw UnresolvedDefinition(fmt::format("Undefined MOSFET model: {}", type_or_model), state.line_number);
    }

    // Parse optional parameters (can override model parameters)
    std::map<std::string, Real> instance_params;  // as written, for devices set by name
    for (size_t i = param_start_idx; i < tokens.size(); ++i) {
        std::string param = tokens[i];
        std::transform(param.begin(), param.end(), param.begin(), ::tolower);

        size_t eq_pos = param.find('=');
        if (eq_pos != std::string::npos) {
            std::string key = param.substr(0, eq_pos);
            std::string value_str = param.substr(eq_pos + 1);

            const Real value = read_element_value(value_str, state);
            instance_params[key] = value;

            if (key == "kp") {
                kp = value;
            } else if (key == "w") {
                w = value;
            } else if (key == "l") {
                l = value;
            } else if (key == "vth") {
                vth = value;
            } else if (key == "kf") {
                kf = value;
            } else if (key == "af") {
                af = value;
            } else if (key == "mult_i") {
                mult_i = value;
            } else if (key == "mult_q") {
                mult_q = value;
            } else if (key == "mult_fn") {
                mult_fn = value;
            }
        }
    }

    // The levels below that have no M: one device, not M of them, would be
    // another circuit
    auto require_one_copy = [&](const char* model) {
        if (mos_parameter(instance_params, "m", 1.0) != 1.0) {
            throw ParseError(fmt::format("{}: the {} has no parallel multiplier; write M transistors", dev_name, model),
                             state.line_number);
        }
    };

    // The tokens of the element line that a level does not take are not used,
    // and each is named in a warning (as for the diode and the BJT)
    auto warn_unread_tokens = [&](const std::set<std::string>& taken) {
        for (size_t i = param_start_idx; i < tokens.size(); ++i) {
            std::string key = tokens[i].substr(0, tokens[i].find('='));
            std::transform(key.begin(), key.end(), key.begin(), ::tolower);
            if (tokens[i].find('=') == std::string::npos || !taken.count(key)) {
                spdlog::warn("Line {}: {}: '{}' is not used", state.line_number, dev_name, tokens[i]);
            }
        }
    };

    // Set the parameters of the element line through set(name, value), which
    // says whether the model has the name; any other token is not used, and is
    // named in a warning, as on a level-1 line
    auto set_instance_parameters = [&](const auto& set) {
        for (size_t i = param_start_idx; i < tokens.size(); ++i) {
            const size_t eq_pos = tokens[i].find('=');
            std::string key = tokens[i].substr(0, eq_pos);
            std::transform(key.begin(), key.end(), key.begin(), ::tolower);
            if (eq_pos == std::string::npos || !set(key, instance_params.at(key))) {
                spdlog::warn("Line {}: {}: '{}' is not used", state.line_number, dev_name, tokens[i]);
            }
        }
    };

    if (mosfet_type == "LEVEL3_N" || mosfet_type == "LEVEL3_P") {
        warn_unread_tokens({"w", "l", "m", "nrd", "nrs", "ad", "as", "pd", "ps"});
        // MOSFET Level 3 model: create MOSFETLevel3Params from model parameters
        const ModelDefinition* found_model = state.config->find_model(type_or_model);
        const ModelDefinition& model = *found_model;

        devices::MOSFETLevel3Params level3_params;
        static_cast<devices::MosBulkCard&>(level3_params) =
            mos_bulk_card(&model, instance_params, level3_params.mjsw);
        // VTO, PHI and GAMMA that the card does not give follow from NSUB
        level3_params.vto_given = model.params.count("vto") > 0 || model.params.count("vth0") > 0;
        level3_params.phi_given = model.params.count("phi") > 0;
        level3_params.gamma_given = model.params.count("gamma") > 0;

        level3_params.rd_given = model.params.count("rd") > 0;
        level3_params.rs_given = model.params.count("rs") > 0;

        // Copy all model parameters to MOSFETLevel3Params
        for (const auto& [key, value] : model.params) {
            // Process parameters
            if (key == "tox") level3_params.tox = value;
            else if (key == "nsub") level3_params.nsub = value;
            else if (key == "nss") level3_params.nss = value;
            else if (key == "tpg") level3_params.tpg = static_cast<int>(value);
            else if (key == "xj") level3_params.xj = value;
            else if (key == "nfs") level3_params.nfs = value;
            // Threshold voltage
            else if (key == "vto" || key == "vth0") level3_params.vto = value;
            else if (key == "phi") level3_params.phi = value;
            else if (key == "gamma") level3_params.gamma = value;
            // Mobility
            else if (key == "uo" || key == "u0") level3_params.uo = value;
            else if (key == "kp") level3_params.kp = value;
            else if (key == "theta") level3_params.theta = value;
            else if (key == "vmax") level3_params.vmax = value;
            // Short-channel effects
            else if (key == "eta") level3_params.eta = value;
            else if (key == "kappa") level3_params.kappa = value;
            else if (key == "delta") level3_params.delta = value;
            // Channel length modulation
            else if (key == "lambda") level3_params.lambda = value;
            // Geometry
            else if (key == "w") level3_params.w = value;
            else if (key == "l") level3_params.l = value;
            else if (key == "ld") level3_params.ld = value;
            else if (key == "wd") level3_params.wd = value;
            // Capacitances
            else if (key == "cgso") level3_params.cgso = value;
            else if (key == "cgdo") level3_params.cgdo = value;
            else if (key == "cgbo") level3_params.cgbo = value;
            // Temperature
            else if (key == "tnom") level3_params.tnom = core::celsius_to_kelvin(value);
            // Series resistance
            else if (key == "rsh") level3_params.rsh = value;
            else if (key == "rs") level3_params.rs = value;
            else if (key == "rd") level3_params.rd = value;
            // Noise
            else if (key == "kf") level3_params.kf = value;
            else if (key == "af") level3_params.af = value;
            // LEVEL, and the bulk junctions that mos_bulk_card has read
            else if (key == "level" || key == "is" || key == "js" || key == "cbd" || key == "cbs" ||
                     key == "cj" || key == "cjsw" || key == "pb" || key == "mj" || key == "mjsw" ||
                     key == "fc") {
            }
            // Warn about unrecognized parameters
            else {
                spdlog::warn("Unrecognized Level 3 parameter '{}' in model {}", key, type_or_model);
            }
        }

        // Dimensions, contact square counts and M are instance parameters.
        level3_params.w = w;
        level3_params.l = l;
        level3_params.nrd = mos_parameter(instance_params, "nrd", level3_params.nrd);
        level3_params.nrs = mos_parameter(instance_params, "nrs", level3_params.nrs);
        if (const Real copies = mos_parameter(instance_params, "m", 1.0); copies > 0.0 && std::isfinite(copies)) {
            level3_params.copies = copies;
        } else {
            spdlog::warn("{}: MOSFET parallel multiplier M must be positive and finite; keeping 1", dev_name);
        }
        warn_negative_series_resistances(state, "MOSFET model " + type_or_model + " (level 3)",
                                         {{"RD", level3_params.rd}, {"RS", level3_params.rs}, {"RSH", level3_params.rsh}});
        warn_negative_series_resistances(state, dev_name, {{"NRD", level3_params.nrd}, {"NRS", level3_params.nrs}});
        // LAMBDA is no parameter of SPICE's level 3, and no analysis uses it
        std::vector<std::string> unused;
        if (model.params.count("lambda")) unused.push_back("lambda");
        if (level3_params.kf < 0.0) unused.push_back("a negative kf");
        warn_unused_card_names(state, "MOSFET model " + type_or_model + " (level 3)", unused);

        // Level 3: use bulk node determined earlier (4-terminal or 3-terminal)
        if (mosfet_type == "LEVEL3_N") {
            state.circuit->add_mosfet_level3_n(dev_name, drain, gate, source, bulk, level3_params);
            spdlog::debug("Added MOSFET_Level3_N: {} D={} G={} S={} B={} W={:.3e}m L={:.3e}m Vto={:.3f}V",
                         dev_name, drain, gate, source, bulk, level3_params.w, level3_params.l, level3_params.vto);
        } else {
            state.circuit->add_mosfet_level3_p(dev_name, drain, gate, source, bulk, level3_params);
            spdlog::debug("Added MOSFET_Level3_P: {} D={} G={} S={} B={} W={:.3e}m L={:.3e}m Vto={:.3f}V",
                         dev_name, drain, gate, source, bulk, level3_params.w, level3_params.l, level3_params.vto);
        }
    } else if (mosfet_type == "BSIM3_N" || mosfet_type == "BSIM3_P") {
        const bool p_channel = mosfet_type == "BSIM3_P";
        std::vector<std::string> unused;
        const ModelDefinition& model = *state.config->find_model(type_or_model);
        auto params = devices::bsim3_params_from_card(model.params, p_channel, &unused);
        warn_unused_card_names(state, "BSIM3 model " + type_or_model, unused);
        // VERSION is text: 3.3, 3.30 and 3.3.0 are the version followed
        if (!model.version.empty() && !model.version.starts_with("3.3") &&
            state.warned_card_names.insert("BSIM3 version " + type_or_model).second) {
            spdlog::warn("BSIM3 model {} targets version {}; the equations are those of 3.3.0. Results may differ.",
                         type_or_model, model.version);
        }
        params.w = w;
        params.l = l;
        // W, L, M, AS, AD, PS, PD, NRD and NRS of the element line
        set_instance_parameters([&](const std::string& key, Real value) {
            return devices::set_bsim3_instance_parameter(params, key, value);
        });
        if (p_channel) {
            state.circuit->add_mosfet_bsim3_p(dev_name, drain, gate, source, bulk, params);
        } else {
            state.circuit->add_mosfet_bsim3_n(dev_name, drain, gate, source, bulk, params);
        }
    } else if (mosfet_type == "BSIM4_N" || mosfet_type == "BSIM4_P") {
        // BSIM4 model: create BSIM4Params from model parameters
        const ModelDefinition* found_model = state.config->find_model(type_or_model);
        const ModelDefinition& model = *found_model;

        std::vector<std::string> bsim4_unused;
        devices::BSIM4Params bsim4_params =
            devices::bsim4_params_from_model(model.params, type_or_model, &bsim4_unused,
                                             model.version);
        warn_unused_card_names(state, "BSIM4 model " + type_or_model, bsim4_unused);

        bsim4_params.w = w;
        bsim4_params.l = l;
        bsim4_params.mult_i = mult_i;
        bsim4_params.mult_q = mult_q;
        bsim4_params.mult_fn = mult_fn;
        // W, L, NF, M, AS, AD, PS, PD, NRD, NRS and the MULT_ multipliers of
        // the element line
        set_instance_parameters([&](const std::string& key, Real value) {
            return devices::set_bsim4_instance_parameter(bsim4_params, key, value);
        });

        bsim4_params.compute_derived_params();

        // BSIM4: use bulk node determined earlier (4-terminal or 3-terminal)
        if (mosfet_type == "BSIM4_N") {
            state.circuit->add_mosfet_bsim4_n(dev_name, drain, gate, source, bulk, bsim4_params);
        } else {
            state.circuit->add_mosfet_bsim4_p(dev_name, drain, gate, source, bulk, bsim4_params);
        }
    } else if (mosfet_type == "SIC_N" || mosfet_type == "SIC_P") {
        require_one_copy("SiC MOSFET (level 10)");
        // SiC MOSFET (LEVEL=10): the device with its own defaults (those of
        // its polarity), then the card's parameters and the element line's
        if (mosfet_type == "SIC_N") {
            state.circuit->add_mosfet_sic_n(dev_name, drain, gate, source);
        } else {
            state.circuit->add_mosfet_sic_p(dev_name, drain, gate, source);
        }
        auto sic = state.circuit->get_device(dev_name);
        if (const ModelDefinition* sic_model = state.config->find_model(type_or_model)) {
            set_parameters_by_name(*sic, sic_model->params, "SiC MOSFET model " + type_or_model);
        }
        set_parameters_by_name(*sic, instance_params, "SiC MOSFET " + dev_name);
        spdlog::debug("Added {}: {} D={} G={} S={}", mosfet_type, dev_name, drain, gate, source);
    } else if (mosfet_type == "GAN_HEMT_N" || mosfet_type == "GAN_HEMT_P") {
        require_one_copy("GaN HEMT (level 11)");
        // GaN HEMT (LEVEL=11): the device with its own defaults (those of
        // its polarity), then the card's parameters and the element line's
        if (mosfet_type == "GAN_HEMT_N") {
            state.circuit->add_gan_hemt_n(dev_name, drain, gate, source);
        } else {
            state.circuit->add_gan_hemt_p(dev_name, drain, gate, source);
        }
        auto hemt = state.circuit->get_device(dev_name);
        if (const ModelDefinition* hemt_model = state.config->find_model(type_or_model)) {
            set_parameters_by_name(*hemt, hemt_model->params, "GaN HEMT model " + type_or_model);
        }
        set_parameters_by_name(*hemt, instance_params, "GaN HEMT " + dev_name);
        spdlog::debug("Added {}: {} D={} G={} S={}", mosfet_type, dev_name, drain, gate, source);
    } else if (mosfet_type == "FINFET_N" || mosfet_type == "FINFET_P") {
        require_one_copy("FinFET (level 12)");
        warn_unread_tokens({"l"});
        // FinFET (LEVEL=12): the device with its own defaults, then the
        // card's parameters and the gate length through
        // FinFET::set_parameter, so that the defaults are those of the
        // device and of its polarity
        if (mosfet_type == "FINFET_N") {
            state.circuit->add_finfet_n(dev_name, drain, gate, source);
        } else {
            state.circuit->add_finfet_p(dev_name, drain, gate, source);
        }
        auto finfet = state.circuit->get_device(dev_name);
        const ModelDefinition* finfet_model = state.config->find_model(type_or_model);
        if (finfet_model != nullptr) {
            set_parameters_by_name(*finfet, finfet_model->params, "FinFET model " + type_or_model);
        }
        finfet->set_parameter("l", l);
        spdlog::debug("Added {}: {} D={} G={} S={} L={:.3e}m", mosfet_type, dev_name, drain, gate,
                      source, l);
    } else if (mosfet_type == "VDMOS_N" || mosfet_type == "VDMOS_P") {
        require_one_copy("VDMOS (level 20)");
        // VDMOS (LEVEL=20): the device with its own defaults (those of its
        // polarity), then the card's parameters and the element line's
        if (mosfet_type == "VDMOS_N") {
            state.circuit->add_vdmos_n(dev_name, drain, gate, source);
        } else {
            state.circuit->add_vdmos_p(dev_name, drain, gate, source);
        }
        auto vdmos = state.circuit->get_device(dev_name);
        if (const ModelDefinition* vdmos_model = state.config->find_model(type_or_model)) {
            set_parameters_by_name(*vdmos, vdmos_model->params, "VDMOS model " + type_or_model);
        }
        set_parameters_by_name(*vdmos, instance_params, "VDMOS " + dev_name);
        spdlog::debug("Added {}: {} D={} G={} S={}", mosfet_type, dev_name, drain, gate, source);
    } else if (mosfet_type == "IGBT_N" || mosfet_type == "IGBT_P") {
        require_one_copy("IGBT (level 21)");
        // IGBT (LEVEL=21; drain is the collector, source the emitter): the
        // device with its own defaults, then the card's parameters and the
        // element line's
        if (mosfet_type == "IGBT_N") {
            state.circuit->add_igbt_n(dev_name, drain, gate, source);
        } else {
            state.circuit->add_igbt_p(dev_name, drain, gate, source);
        }
        auto igbt = state.circuit->get_device(dev_name);
        if (const ModelDefinition* igbt_model = state.config->find_model(type_or_model)) {
            set_parameters_by_name(*igbt, igbt_model->params, "IGBT model " + type_or_model);
        }
        set_parameters_by_name(*igbt, instance_params, "IGBT " + dev_name);
        spdlog::debug("Added {}: {} C={} G={} E={}", mosfet_type, dev_name, drain, gate, source);
    } else if (mosfet_type == "NMOS" || mosfet_type == "PMOS") {
        warn_unread_tokens({"kp", "w", "l", "vth", "kf", "af", "m", "ad", "as", "pd", "ps", "nrd", "nrs"});
        const Real copies = mos_parameter(instance_params, "m", 1.0);
        const auto [rd, rs] = level1_contact_resistances(state, found_model, instance_params, dev_name, copies);
        const auto [channel_drain, channel_source] = state.circuit->add_fet_contacts(dev_name, drain, source, rd, rs);
        if (mosfet_type == "NMOS") {
            state.circuit->add_mosfet_n(dev_name, channel_drain, gate, channel_source, kp, w, l, vth, cgso, cgdo, cgbo,
                                        kf, af, gamma, 0.0, 0.0, -1.5, level1_tnom);
        } else {
            state.circuit->add_mosfet_p(dev_name, channel_drain, gate, channel_source, kp, w, l, vth, cgso, cgdo, cgbo,
                                        kf, af, gamma, 0.0, 0.0, -1.5, level1_tnom);
        }
        const auto device = state.circuit->get_device(dev_name);
        const NodeId bulk_id = state.circuit->add_node(bulk);
        auto configure = [&](auto& mosfet) {
            mosfet.set_body(bulk_id, gamma_body, phi, lambda);
            mosfet.set_parallel_multiplier(copies);
            if (level1_tox) mosfet.set_oxide_thickness(*level1_tox);
            const auto junctions = mos_bulk_card(found_model, instance_params, 0.5);
            const auto [drain_is, source_is] = junctions.saturation_currents();
            mosfet.set_bulk_diode_currents(drain_is, source_is);
            mosfet.set_bulk_capacitances(junctions.capacitances());
        };
        if (auto* n = dynamic_cast<devices::MOSFET_N*>(device.get())) configure(*n);
        else if (auto* p = dynamic_cast<devices::MOSFET_P*>(device.get())) configure(*p);
        spdlog::debug("Added MOSFET_{}: {} D={} G={} S={} B={} Kp={:.3e}A/V² W={:.3e}m L={:.3e}m Vth={:.3f}V",
                      mosfet_type == "NMOS" ? "N" : "P", dev_name, drain, gate, source, bulk, kp, w,
                      l, vth);
    }
}

// The tokens of a controlled source in the POLY form, E/F/G/H <n+> <n->
// POLY(<n>) <controls> <coefficients>, with POLY(<n>) in one token and each
// control in its own: for E and G, n pairs of nodes, written <a> <b> or
// (<a>,<b>); for F and H, n voltage sources. Nothing for a line in the
// linear form. An error for a dimension that is not a whole number of at
// least 1 or for too few controls.
struct PolyForm {
    std::size_t dimension = 0;
    std::vector<std::string> tokens;  // name, n+, n-, POLY(<n>), controls, coefficients
    std::size_t first_coefficient = 0;
};

static std::optional<PolyForm> read_poly_form(const std::vector<std::string>& tokens, char letter,
                                              std::size_t line_number) {
    if (tokens.size() < 4 ||
        !(util::starts_with_icase(tokens[3], "POLY(") || util::equals_icase(tokens[3], "POLY"))) {
        return std::nullopt;
    }
    // POLY(<n>), or POLY followed by (<n>)
    std::size_t next = 4;
    std::string dimension = tokens[3].substr(4);
    if (dimension.empty() && next < tokens.size()) {
        dimension = tokens[next++];
    }
    if (dimension.size() < 3 || dimension.front() != '(' || dimension.back() != ')') {
        throw ParseError(fmt::format("{}: POLY needs its dimension, POLY(<n>)", tokens[0]), line_number);
    }
    dimension = dimension.substr(1, dimension.size() - 2);
    std::size_t end = 0;
    long n = 0;
    try {
        n = std::stol(dimension, &end);
    } catch (const std::exception&) {
        end = 0;
    }
    if (end != dimension.size() || n < 1 || n > 64) {
        throw ParseError(fmt::format("{}: the dimension of POLY must be a whole number from 1 to 64, not '{}'",
                                     tokens[0], dimension),
                         line_number);
    }
    PolyForm form;
    form.dimension = static_cast<std::size_t>(n);
    form.tokens = {tokens[0], tokens[1], tokens[2], fmt::format("POLY({})", n)};
    const std::size_t controls = (letter == 'E' || letter == 'G') ? 2 * form.dimension : form.dimension;
    // Controls, with the parentheses and commas of (<a>,<b>) taken away
    while (form.tokens.size() < 4 + controls && next < tokens.size()) {
        std::string token = tokens[next++];
        for (char& c : token) {
            if (c == '(' || c == ')' || c == ',') {
                c = ' ';
            }
        }
        std::istringstream words(token);
        for (std::string word; words >> word;) {
            form.tokens.push_back(word);
        }
    }
    if (form.tokens.size() != 4 + controls) {
        throw ParseError(fmt::format("{}: POLY({}) needs {} {}", tokens[0], n, controls,
                                     (letter == 'E' || letter == 'G') ? "controlling nodes"
                                                                      : "controlling voltage sources"),
                         line_number);
    }
    form.first_coefficient = form.tokens.size();
    form.tokens.insert(form.tokens.end(), tokens.begin() + static_cast<std::ptrdiff_t>(next), tokens.end());
    return form;
}

// A controlled source in the POLY form as a B source of its polynomial, as
// SPICE defines it: with the controls x1 ... xn (the voltages V(a,b) of E
// and G, the currents I(V) of F and H), the coefficients are those of 1,
// then x1 ... xn, then the products of two, x1 x1, x1 x2, ... x1 xn, x2 x2,
// ..., then of three, and so on: every product of a degree, its factors in
// increasing order, in lexicographic order. ngspice-45.2 gives these values
// (run 2026-11-28), and stops on a single coefficient, as this does. E and H
// are voltage-form B sources, G and F current-form ones, with the signs of
// the linear forms. The polynomial is the B source's expression, evaluated
// and differentiated by BehavioralSource in every analysis.
static void parse_poly_controlled_source(const PolyForm& form, char letter, ParseState& state) {
    const std::vector<std::string>& tokens = form.tokens;
    std::vector<std::string> controls;
    for (std::size_t k = 0; k < form.dimension; ++k) {
        if (letter == 'E' || letter == 'G') {
            controls.push_back(fmt::format("V({},{})", tokens[4 + 2 * k], tokens[5 + 2 * k]));
        } else {
            const std::string& source = tokens[4 + k];
            if (element_letter(source) != 'V') {
                throw ParseError(fmt::format("{}: POLY control '{}' must be a voltage source (V<name>)",
                                             tokens[0], source),
                                 state.line_number);
            }
            // The current of one of the instance's copies
            controls.push_back(state.instance_copies == 1.0
                                   ? fmt::format("I({})", source)
                                   : fmt::format("(I({})/{:.17g})", source, state.instance_copies));
        }
    }
    std::vector<Real> coefficients;
    for (std::size_t k = form.first_coefficient; k < tokens.size(); ++k) {
        coefficients.push_back(read_element_value(tokens[k], state));
        if (letter == 'G' || letter == 'F') coefficients.back() *= state.copies;
    }
    if (coefficients.size() < 2) {
        throw ParseError(fmt::format("{}: POLY needs at least two coefficients", tokens[0]),
                         state.line_number);
    }
    // The terms in order: each a list of control indices, nondecreasing
    std::string expression;
    std::vector<std::size_t> factors;  // the present term; empty is the constant
    for (const Real coefficient : coefficients) {
        if (coefficient != 0.0) {
            std::string term = fmt::format("({:.17g})", coefficient);
            for (const std::size_t f : factors) {
                term += "*" + controls[f];
            }
            expression += (expression.empty() ? "" : " + ") + term;
        }
        // The next term: the last factor that can grow does, and those after
        // it take its value; when none can, the degree grows
        std::size_t k = factors.size();
        while (k > 0 && factors[k - 1] + 1 == form.dimension) {
            --k;
        }
        if (k == 0) {
            factors.assign(factors.size() + 1, 0);
        } else {
            const std::size_t value = factors[k - 1] + 1;
            for (std::size_t j = k - 1; j < factors.size(); ++j) {
                factors[j] = value;
            }
        }
    }
    if (expression.empty()) {
        expression = "0";
    }
    const BehavioralSourceType type = (letter == 'E' || letter == 'H') ? BehavioralSourceType::VOLTAGE
                                                                       : BehavioralSourceType::CURRENT;
    state.circuit->add_behavioral_source(
        tokens[0], tokens[1], tokens[2], type, expression, state.config->global_funcs,
        state.function_parameters ? *state.function_parameters : state.config->global_params);
    spdlog::debug("Added {} in the POLY form as {} = {}", tokens[0],
                  type == BehavioralSourceType::VOLTAGE ? "V" : "I", expression);
}

// The POLY form, if the line is in it; true if it was
static bool parse_if_poly_form(const std::vector<std::string>& tokens, char letter, ParseState& state) {
    if (const auto form = read_poly_form(tokens, letter, state.line_number)) {
        parse_poly_controlled_source(*form, letter, state);
        return true;
    }
    return false;
}

// The forms of E and G that are not read here: FREQ and the gates of
// ngspice's manual (sections 5.2.6 and 5.2.7), and VALUE, VOL, CUR, TABLE
// and LAPLACE without a complete expression (circuit::behavioral_lines)
static void refuse_other_forms(const std::vector<std::string>& tokens, std::size_t line_number) {
    if (tokens.size() < 4) return;
    const auto end = std::find_if_not(tokens[3].begin(), tokens[3].end(),
                                      [](unsigned char c) { return std::isalpha(c) != 0; });
    const std::string word = util::to_upper_copy(std::string(tokens[3].begin(), end));
    const bool a_node = end == tokens[3].end() && tokens.size() == 6 && tokens[4].front() != '{';
    if (a_node) return;
    const auto refuse = [&](const std::string& why) {
        throw ParseError(fmt::format("{}: {}", tokens[0], why), line_number);
    };
    for (const std::string_view form : {"FREQ", "AND", "OR", "NAND", "NOR"}) {
        if (word == form) refuse(fmt::format("the form {} is not supported", word));
    }
    for (const std::string_view form : {"VALUE", "VOL", "CUR"}) {
        if (word == form) refuse(fmt::format("write {}={{<expression>}}", word));
    }
    if (word == "LAPLACE") refuse("write LAPLACE {<expression>} {<function of s>}");
    if (word == "TABLE") refuse("write TABLE {<expression>} = (<x0>,<y0>) (<x1>,<y1>) ...");
}

// The tokens of an E, F, G or H line after its last value
static void warn_after_value(const std::vector<std::string>& tokens, std::size_t used, std::size_t line_number) {
    for (std::size_t k = used; k < tokens.size(); ++k) {
        spdlog::warn("Line {}: {}: '{}' is not used", line_number, tokens[0], tokens[k]);
    }
}

static void parse_vcvs_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state) {
    // VCVS: E<name> <n+> <n-> <nc+> <nc-> <gain>
    if (parse_if_poly_form(tokens, 'E', state)) {
        return;
    }
    refuse_other_forms(tokens, state.line_number);
    if (tokens.size() < 6) {
        throw ParseError("Invalid VCVS syntax (E<name> <n+> <n-> <nc+> <nc-> <gain>)", state.line_number);
    }
    std::string np = tokens[1];
    std::string nn = tokens[2];
    std::string ncp = tokens[3];
    std::string ncn = tokens[4];
    std::string gain_str = tokens[5];

    const Real gain = read_element_value(gain_str, state);

    warn_after_value(tokens, 6, state.line_number);
    state.circuit->add_vcvs(dev_name, np, nn, ncp, ncn, gain);
    spdlog::debug("Added VCVS: {} np={} nn={} ncp={} ncn={} gain={}",
                 dev_name, np, nn, ncp, ncn, gain);
}

static void parse_cccs_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state) {
    // CCCS: F<name> <n+> <n-> V<control> <gain>
    if (parse_if_poly_form(tokens, 'F', state)) {
        return;
    }
    if (tokens.size() < 5) {
        throw ParseError("Invalid CCCS syntax (F<name> <n+> <n-> V<control> <gain>)", state.line_number);
    }
    std::string np = tokens[1];
    std::string nn = tokens[2];
    std::string control_vsource = tokens[3];
    std::string gain_str = tokens[4];

    // The control is a voltage source, whose name starts with V (in a
    // subcircuit its last part does, X1.Vs); resolve_controlled_source_references
    // checks the device too
    if (element_letter(control_vsource) != 'V') {
        throw ParseError("CCCS control must reference a voltage source (V<name>)", state.line_number);
    }

    // In an instance of M copies the control is the current of all of them
    const Real gain = read_element_value(gain_str, state) * (state.copies / state.instance_copies);

    warn_after_value(tokens, 5, state.line_number);
    state.circuit->add_cccs(dev_name, np, nn, control_vsource, gain);
    spdlog::debug("Added CCCS: {} np={} nn={} control={} gain={}",
                 dev_name, np, nn, control_vsource, gain);
}

static void parse_vccs_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state) {
    // VCCS: G<name> <n+> <n-> <nc+> <nc-> <transconductance>
    if (parse_if_poly_form(tokens, 'G', state)) {
        return;
    }
    refuse_other_forms(tokens, state.line_number);
    if (tokens.size() < 6) {
        throw ParseError("Invalid VCCS syntax (G<name> <n+> <n-> <nc+> <nc-> <Gm>)", state.line_number);
    }
    std::string np = tokens[1];
    std::string nn = tokens[2];
    std::string ncp = tokens[3];
    std::string ncn = tokens[4];
    std::string gm_str = tokens[5];

    const Real transconductance = read_element_value(gm_str, state) * state.copies;

    warn_after_value(tokens, 6, state.line_number);
    state.circuit->add_vccs(dev_name, np, nn, ncp, ncn, transconductance);
    spdlog::debug("Added VCCS: {} np={} nn={} ncp={} ncn={} Gm={}S",
                 dev_name, np, nn, ncp, ncn, transconductance);
}

static void parse_ccvs_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state) {
    // CCVS: H<name> <n+> <n-> V<control> <transresistance>
    if (parse_if_poly_form(tokens, 'H', state)) {
        return;
    }
    if (tokens.size() < 5) {
        throw ParseError("Invalid CCVS syntax (H<name> <n+> <n-> V<control> <H>)", state.line_number);
    }
    std::string np = tokens[1];
    std::string nn = tokens[2];
    std::string control_vsource = tokens[3];
    std::string h_str = tokens[4];

    // The control is a voltage source, whose name starts with V (in a
    // subcircuit its last part does, X1.Vs); resolve_controlled_source_references
    // checks the device too
    if (element_letter(control_vsource) != 'V') {
        throw ParseError("CCVS control must reference a voltage source (V<name>)", state.line_number);
    }

    // In an instance of M copies the control is the current of all of them
    const Real transresistance = read_element_value(h_str, state) / state.instance_copies;

    warn_after_value(tokens, 5, state.line_number);
    state.circuit->add_ccvs(dev_name, np, nn, control_vsource, transresistance);
    spdlog::debug("Added CCVS: {} np={} nn={} control={} H={}Ω",
                 dev_name, np, nn, control_vsource, transresistance);
}

static void parse_mutual_inductance_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state) {
    // Mutual Inductance: K<name> L<inductor1> L<inductor2> <coupling_coefficient>
    if (tokens.size() < 4) {
        throw ParseError("Invalid mutual inductance syntax (K<name> L<inductor1> L<inductor2> <k>)", state.line_number);
    }
    std::string inductor1_name = tokens[1];
    std::string inductor2_name = tokens[2];
    std::string k_str = tokens[3];

    // The two are inductors, whose names start with L (in a subcircuit their
    // last parts do, X1.L1); resolve_mutual_inductance_references checks the
    // devices too
    if (element_letter(inductor1_name) != 'L') {
        throw ParseError("Mutual inductance first inductor must reference an inductor (L<name>)", state.line_number);
    }
    if (element_letter(inductor2_name) != 'L') {
        throw ParseError("Mutual inductance second inductor must reference an inductor (L<name>)", state.line_number);
    }

    const Real coupling_coefficient = read_element_value(k_str, state);

    // Validate coupling coefficient range
    if (coupling_coefficient < 0.0 || coupling_coefficient > 1.0) {
        throw ParseError(fmt::format("Coupling coefficient k={} out of range [0, 1]", coupling_coefficient), state.line_number);
    }

    state.circuit->add_mutual_inductance(dev_name, inductor1_name, inductor2_name, coupling_coefficient);
    spdlog::debug("Added MutualInductance: {} (L1={}, L2={}, k={})",
                 dev_name, inductor1_name, inductor2_name, coupling_coefficient);
}

static void parse_tline_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state) {
    // Lossless Transmission Line: T<name> <ap> <an> <bp> <bn> Z0=<value> TD=<value>
    // Example: T1 1 0 2 0 Z0=50 TD=10NS
    if (tokens.size() < 5) {
        throw ParseError("Invalid transmission line syntax (T<name> <ap> <an> <bp> <bn> Z0=<value> TD=<value>)", state.line_number);
    }

    std::string ap = tokens[1];
    std::string an = tokens[2];
    std::string bp = tokens[3];
    std::string bn = tokens[4];

    // Parse parameters (Z0=<value>, TD=<value>)
    Real z0 = 0.0;
    Real td = 0.0;
    bool has_z0 = false;
    bool has_td = false;

    for (std::size_t i = 5; i < tokens.size(); ++i) {
        std::string token = tokens[i];
        // Convert to uppercase for case-insensitive matching
        std::string token_upper = token;
        std::transform(token_upper.begin(), token_upper.end(), token_upper.begin(), ::toupper);

        // Find '=' separator
        auto eq_pos = token_upper.find('=');
        if (eq_pos == std::string::npos) {
            continue; // Skip tokens without '='
        }

        std::string param_name = token_upper.substr(0, eq_pos);
        std::string param_value = token.substr(eq_pos + 1); // Use original token for value (preserve case)

        if (param_name == "Z0" || param_name == "ZO") {
            z0 = read_element_value(param_value, state);
            has_z0 = true;
        } else if (param_name == "TD") {
            td = read_element_value(param_value, state);
            has_td = true;
        }
    }

    // Validate required parameters
    if (!has_z0) {
        throw ParseError("Transmission line missing required parameter Z0 (characteristic impedance)", state.line_number);
    }
    if (!has_td) {
        throw ParseError("Transmission line missing required parameter TD (time delay)", state.line_number);
    }
    if (z0 <= 0.0) {
        throw ParseError(fmt::format("Transmission line Z0={} must be positive", z0), state.line_number);
    }
    if (td <= 0.0) {
        throw ParseError(fmt::format("Transmission line TD={} must be positive", td), state.line_number);
    }

    z0 /= state.instance_copies;
    state.circuit->add_tline_lossless(dev_name, ap, an, bp, bn, z0, td);
    spdlog::debug("Added TLineLossless: {} (A={},{}, B={},{}, Z0={} Ω, TD={} s)",
                 dev_name, ap, an, bp, bn, z0, td);
}

static void parse_tline_lumped_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state) {
    // Lossy Transmission Line (O-element):
    // O<name> <ap> <an> <bp> <bn> R=<r> L=<l> C=<c> G=<g> TD=<td>
    if (tokens.size() < 5) {
        throw ParseError("Invalid O-line syntax (O<name> <ap> <an> <bp> <bn> R= L= C= G= TD=)", state.line_number);
    }

    std::string ap = tokens[1];
    std::string an = tokens[2];
    std::string bp = tokens[3];
    std::string bn = tokens[4];

    Real r = 0.0, l = 0.0, c = 0.0, g = 0.0, td = 0.0;
    bool has_td = false;

    for (std::size_t i = 5; i < tokens.size(); ++i) {
        std::string token = tokens[i];
        std::string token_upper = token;
        std::transform(token_upper.begin(), token_upper.end(), token_upper.begin(), ::toupper);

        auto eq_pos = token_upper.find('=');
        if (eq_pos == std::string::npos) continue;

        std::string param = token_upper.substr(0, eq_pos);
        std::string value = token.substr(eq_pos + 1);

        if (param == "R") r = read_element_value(value, state);
        else if (param == "L") l = read_element_value(value, state);
        else if (param == "C") c = read_element_value(value, state);
        else if (param == "G") g = read_element_value(value, state);
        else if (param == "TD") { td = read_element_value(value, state); has_td = true; }
    }

    if (!has_td || td <= 0.0) {
        throw ParseError("O-line missing or invalid TD (>0 required)", state.line_number);
    }

    r /= state.instance_copies;
    l /= state.instance_copies;
    c *= state.instance_copies;
    g *= state.instance_copies;
    state.circuit->add_tline_lossy(dev_name, ap, an, bp, bn, r, l, c, g, td);
    spdlog::debug("Added TLineLossy: {} (A={},{}, B={},{}, R={} L={} C={} G={} TD={} s)",
                  dev_name, ap, an, bp, bn, r, l, c, g, td);
}

static void parse_subcircuit_instance_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state) {
    // Subcircuit instance: X<name> <node1> <node2> ... <subcircuit_type> [PARAM=VALUE ...]
    // Syntax: X1 in out VCC GND OPAMP GAIN=10
    if (tokens.size() < 2) {
        throw ParseError("Invalid subcircuit instance syntax: X<name> <nodes...> <subcircuit_type>",
                        state.line_number);
    }

    std::string instance_name = dev_name;

    const circuit::InstanceLineParts parts = circuit::split_instance_line(tokens);
    if (parts.type.empty()) {
        throw ParseError("Missing subcircuit type in X device", state.line_number);
    }
    if (!state.circuit->subcircuits().has_subcircuit(parts.type)) {
        throw UnresolvedDefinition(
            fmt::format("Subcircuit instance '{}' references undefined subcircuit type '{}'",
                        instance_name, parts.type),
            state.line_number);
    }
    const std::string& subcircuit_type = parts.type;
    const std::vector<std::string>& connected_nodes = parts.nodes;

    std::map<std::string, Real> instance_params;
    for (const auto& [param_name, param_value_str] : parts.assignments) {
        const Real param_value = read_element_value(param_value_str, state);
        instance_params[param_name] = param_value;
    }

    // Create subcircuit instance
    circuit::SubcircuitInstance instance(instance_name, subcircuit_type, connected_nodes, state.line_number);
    instance.instance_params = instance_params;
    // M: so many copies of the subcircuit in parallel, unless M is a
    // parameter that the subcircuit declares
    instance.copies = state.instance_copies;
    if (const auto m = instance_params.find("M");
        m != instance_params.end() && !state.circuit->subcircuits().get_subcircuit(subcircuit_type).has_parameter("M")) {
        instance.copies *= require_positive_copies(m->second, instance_name, state);
    }

    // Add to circuit
    state.circuit->subcircuits().add_instance(instance);

    spdlog::debug("Added subcircuit instance: {} type={}, nodes={}, params={}",
                 instance_name, subcircuit_type, connected_nodes.size(), instance_params.size());
}

// Read the two bracketed port vectors. Brackets can touch the pin names
// or be separated from them by whitespace.
static std::array<std::vector<std::string>, 2> bridge_pins(
        const std::vector<std::string>& tokens, std::size_t line) {
    auto bad = [&] { return ParseError("Expected Aname [inputs] [outputs] model", line); };
    if (tokens.size() < 3) throw bad();
    std::string pins;
    for (auto it = tokens.begin() + 1; it != tokens.end() - 1; ++it) {
        pins += *it;
        pins += ' ';
    }
    std::array<std::vector<std::string>, 2> groups;
    std::size_t pos = 0;
    for (auto& group : groups) {
        pos = pins.find_first_not_of(' ', pos);
        if (pos == std::string::npos || pins[pos++] != '[') throw bad();
        while (true) {
            pos = pins.find_first_not_of(' ', pos);
            if (pos == std::string::npos || pins[pos] == '[') throw bad();
            if (pins[pos] == ']') { ++pos; break; }
            const auto end = pins.find_first_of(" []", pos);
            group.push_back(pins.substr(pos, end - pos));
            pos = end;
        }
        if (group.empty()) throw bad();
    }
    if (pins.find_first_not_of(' ', pos) != std::string::npos || groups[0].size() != groups[1].size())
        throw bad();
    return groups;
}

static void parse_bridge_device(const std::vector<std::string>& tokens, const std::string& name,
                                ParseState& state) {
    const auto pins = bridge_pins(tokens, state.line_number);
    const auto* model = state.config->find_model(tokens.back());
    if (!model) throw UnresolvedDefinition("Undefined bridge model: " + tokens.back(), state.line_number);
    state.circuit->add_bridge(name, pins[0], pins[1], *model);
}

// The letters of the elements the program simulates; an element of another
// letter is not dropped, since the circuit would then be another one
static bool is_element_letter(char letter) {
    return std::string_view("ABCDEFGHIJKLMOQRSTVWXYZ").find(letter) != std::string_view::npos;
}

static ParseError unknown_element_letter(char letter, const std::string& name, std::size_t line) {
    return ParseError(fmt::format("Unknown element letter '{}' in '{}'; the elements are "
                                  "A B C D E F G H I J K L M O Q R S T V W X Y Z",
                                  letter, name),
                      line);
}

// The parameters that mean the same on every element line that takes them:
// M, the number of equal elements in parallel; TEMP, the element's own
// temperature in degrees Celsius; and DTEMP, its difference from the
// circuit's, which TEMP overrides, as in ngspice-47
struct CommonOptions {
    Real copies = 1.0;
    std::optional<Real> temperature;  // [K]
    Real temperature_difference = 0.0;
};

// Takes them from the tokens of the line. An M or Z line keeps its M, which
// its device takes with the M of the subcircuit instances around it.
static CommonOptions take_common_options(std::vector<std::string>& tokens, char letter,
                                         const std::string& name, ParseState& state) {
    const auto is_one_of = [letter](std::string_view letters) { return letters.find(letter) != std::string_view::npos; };
    const auto behavioral = circuit::behavioral_form(tokens, letter);
    const bool has_copies = is_one_of("RCLDQJIGF") || (behavioral && behavioral->kind != 'V');
    const bool has_temperature = is_one_of("RCLDQJMZ") || behavioral;
    CommonOptions options;
    std::vector<std::string> rest;
    for (auto& token : tokens) {
        const auto value = [&] { return read_element_value(token.substr(token.find('=') + 1), state); };
        if (has_copies && util::starts_with_icase(token, "M=")) {
            options.copies = require_positive_copies(value(), name, state);
        } else if (has_temperature && util::starts_with_icase(token, "TEMP=")) {
            options.temperature = core::celsius_to_kelvin(value());
            if (!(*options.temperature > 0.0)) {
                throw ParseError(fmt::format("{}: TEMP must be above absolute zero", name), state.line_number);
            }
        } else if (has_temperature && util::starts_with_icase(token, "DTEMP=")) {
            options.temperature_difference = value();
        } else {
            rest.push_back(std::move(token));
        }
    }
    if (letter == 'M' && state.instance_copies != 1.0) {
        Real copies = state.instance_copies;
        std::erase_if(rest, [&](const std::string& token) {
            if (!util::starts_with_icase(token, "M=")) return false;
            copies *= read_element_value(token.substr(2), state);
            return true;
        });
        rest.push_back(fmt::format("M={:.17g}", copies));
    }
    if (state.instance_copies != 1.0 && (letter == 'A' || letter == 'Y' || (letter == 'S' && !is_switch_line(rest)))) {
        throw ParseError(fmt::format("{}: a subcircuit instance with M cannot hold this element; write M instances", name),
                         state.line_number);
    }
    tokens = std::move(rest);
    return options;
}

// Parse an element line of the given type letter and name: the type is the
// first letter of the name on a line of the top level, and that of the
// element as written in a subcircuit body, whose name is then X1.R1
// (BodyLineReader). A line whose model or subcircuit comes later is deferred.
static void parse_element(const std::vector<std::string>& line_tokens, char dev_type,
                          const std::string& dev_name, const std::string& line,
                          ParseState& state) {
    if (!is_element_letter(dev_type)) {
        throw unknown_element_letter(dev_type, dev_name, state.line_number);
    }
    try {
        std::vector<std::string> tokens = line_tokens;
        const CommonOptions options = take_common_options(tokens, dev_type, dev_name, state);
        state.copies = state.instance_copies * options.copies;
        const std::size_t first_added = state.circuit->get_devices().size();
        const auto behavioral = circuit::behavioral_form(tokens, dev_type);
        if (behavioral) parse_behavioral_device(tokens, *behavioral, dev_name, state);
        else switch (dev_type) {
            case 'A': parse_bridge_device(tokens, dev_name, state); break;
            case 'R': case 'C': case 'L': parse_passive_device(tokens, dev_type, dev_name, state); break;
            case 'B': throw ParseError("a B line needs V=<expression> or I=<expression> after its two nodes",
                                       state.line_number);
            case 'V': parse_voltage_source_device(tokens, dev_name, state); break;
            case 'I': parse_current_source_device(tokens, dev_name, state); break;
            case 'D': parse_diode_device(tokens, dev_name, state); break;
            case 'S': parse_scr_device(tokens, dev_name, state); break;
            case 'W': parse_current_switch_device(tokens, dev_name, state); break;
            case 'Y': parse_triac_device(tokens, dev_name, state); break;
            case 'Z': parse_mesfet_device(tokens, dev_name, state); break;
            case 'J': parse_jfet_device(tokens, dev_name, state); break;
            case 'Q': parse_bjt_device(tokens, dev_name, state); break;
            case 'M': parse_mosfet_device(tokens, dev_name, line, state); break;
            case 'E': parse_vcvs_device(tokens, dev_name, state); break;
            case 'F': parse_cccs_device(tokens, dev_name, state); break;
            case 'G': parse_vccs_device(tokens, dev_name, state); break;
            case 'H': parse_ccvs_device(tokens, dev_name, state); break;
            case 'K': parse_mutual_inductance_device(tokens, dev_name, state); break;
            case 'T': parse_tline_device(tokens, dev_name, state); break;
            case 'O': parse_tline_lumped_device(tokens, dev_name, state); break;
            case 'X': parse_subcircuit_instance_device(tokens, dev_name, state); break;
            default:
                break;  // rejected above
        }
        // The devices of the line: also the resistors of its contacts
        const auto& devices = state.circuit->get_devices();
        for (std::size_t i = first_added; i < devices.size(); ++i) {
            devices[i]->set_own_temperature(options.temperature, options.temperature_difference);
        }
    } catch (const UnresolvedDefinition& e) {
        if (!state.resolving_deferred) {
            state.deferred_elements.emplace_back(line, state.line_number);
            return;
        }
        throw ParseError(fmt::format("Error parsing device '{}': {}", dev_name, e.what()),
                       state.line_number);
    } catch (const std::exception& e) {
        throw ParseError(fmt::format("Error parsing device '{}': {}", dev_name, e.what()),
                       state.line_number);
    }
}

// Helper function to process a single line
// The global .FUNC and .PARAM lines, read before every other line, as
// ngspice-47 reads them (run 2026-11-21): an element may use a parameter
// defined after it; of two definitions of a name (in any case) the last is
// used, also by the elements before it; and a parameter's expression takes
// the values of the others, whatever their order, so `.param b={a*2}`
// followed by `.param a=3k` gives b = 6k. The definitions are solved by
// evaluating those whose names they use are known, until none is left; one
// that is never solved (an undefined name, a definition by itself) is an
// error at its line. The values set before parsing (initial_params, as a
// sweep sets them) are kept. .PARAM lines in a .SUBCKT are its own
// (SubcircuitDefinition::substitute_parameters); .FUNC lines are global
// wherever they are.
static void read_global_definitions(const std::string& content, ParseState& state) {
    struct Definition {
        std::string name, value;
        std::size_t line;
    };
    std::vector<Definition> definitions;
    std::istringstream input(content);
    std::string line;
    std::size_t line_number = 0;
    int depth = 0;
    bool inside_control = false;
    while (std::getline(input, line)) {
        ++line_number;
        if (line_number == 1) {
            continue;  // the title
        }
        util::trim_inplace(line);
        if (line.empty() || line[0] != '.') {
            continue;
        }
        // Commands in a .CONTROL block do not define netlist parameters.
        if (util::equals_icase(line, ".CONTROL")) {
            inside_control = true;
            continue;
        }
        if (inside_control) {
            inside_control = !util::equals_icase(line, ".ENDC");
            continue;
        }
        const auto tokens = util::split_netlist_line(line);
        if (tokens.empty()) {
            continue;
        }
        std::string directive = tokens[0];
        util::to_upper_inplace(directive);
        state.line_number = line_number;
        if (directive == ".SUBCKT") {
            ++depth;
        } else if (directive == ".ENDS") {
            depth = std::max(0, depth - 1);
        } else if (directive == ".FUNC") {
            parse_func_directive(line, state);
        } else if (directive == ".PARAM" && depth == 0) {
            if (tokens.size() < 2) {
                throw ParseError("Invalid .PARAM syntax: .PARAM name=value [name2=value2 ...]",
                                 line_number);
            }
            for (std::size_t i = 1; i < tokens.size(); ++i) {
                const std::size_t eq = tokens[i].find('=');
                if (eq == std::string::npos) {
                    throw ParseError(fmt::format("Invalid .PARAM assignment '{}': expected name=value",
                                                 tokens[i]),
                                     line_number);
                }
                std::string name = tokens[i].substr(0, eq);
                std::string value = tokens[i].substr(eq + 1);
                util::trim_inplace(name);
                util::trim_inplace(value);
                definitions.push_back({name, value, line_number});
            }
        }
    }

    // The last definition of each name, in the order of the lines
    std::map<std::string, std::size_t> last;
    for (std::size_t i = 0; i < definitions.size(); ++i) {
        std::string key = definitions[i].name;
        util::to_upper_inplace(key);
        last[key] = i;
    }
    if (const auto temperature = last.find(kTemperatureName); temperature != last.end()) {
        spdlog::warn("Line {}: .PARAM {} is not used: the name is that of the circuit's temperature",
                     definitions[temperature->second].line, definitions[temperature->second].name);
    }
    std::set<std::string> fixed;
    for (const auto& [name, value] : state.config->global_params) {
        std::string key = name;
        util::to_upper_inplace(key);
        fixed.insert(key);
    }
    std::vector<std::size_t> pending;
    for (const auto& [key, index] : last) {
        if (!fixed.count(key)) {
            pending.push_back(index);
        }
    }
    std::sort(pending.begin(), pending.end());

    std::map<std::string, Real> known = state.config->global_params;
    std::map<std::size_t, std::string> errors;
    bool progress = true;
    while (!pending.empty() && progress) {
        progress = false;
        std::vector<std::size_t> still;
        for (const std::size_t index : pending) {
            const Definition& d = definitions[index];
            try {
                known[d.name] = evaluate_param_value(d.value, known, *state.config);
                if (state.config->random.normal) {
                    const util::ExpressionFunctions functions(state.config->global_funcs, known,
                                                              &state.config->random);
                    if (const auto definition = functions.redrawn_definition(d.value)) {
                        state.config->random.redrawn[util::to_upper_copy(d.name)] = *definition;
                    }
                }
                progress = true;
            } catch (const std::exception& e) {
                errors[index] = e.what();
                still.push_back(index);
            }
        }
        pending = std::move(still);
    }
    if (!pending.empty()) {
        const Definition& d = definitions[pending.front()];
        throw ParseError(fmt::format("Error evaluating .PARAM {} = {}: {}", d.name, d.value,
                                     errors[pending.front()]),
                         d.line);
    }
    for (const auto& [name, value] : known) {
        state.config->global_params[name] = value;
        state.evaluator->set_variable(name, value);
    }
    // The functions as well, before any line is read: an element value, an
    // .IF condition and a .PARAM expression may call them wherever the
    // .FUNC line is, as in ngspice-45.2 (run 2026-11-28).
    state.evaluator->set_functions(state.config->global_funcs, state.config->global_params,
                                   &state.config->random);
    state.line_number = 1;
}

// Read the model names that double as element keywords, and the global
// nominal temperature, before any element is built. An option after the
// element or its card applies just as one before them does (ngspice-47).
static void read_model_context(const std::string& content, ParseState& state) {
    static const std::set<std::string> kKeywords = {"NPN", "PNP", "NMOS", "PMOS", "NMF", "PMF"};
    std::istringstream input(content);
    std::string line;
    std::getline(input, line);  // the title
    bool inside_subcircuit = false;
    std::size_t line_number = 1;
    while (std::getline(input, line)) {
        ++line_number;
        const auto statement = util::ltrim_view(line);
        if (statement.empty() || statement.front() != '.') {
            continue;
        }
        const auto directive = statement.substr(0, statement.find_first_of(" \t\v\f\r"));
        if (util::equals_icase(directive, ".MODEL")) {
            const auto rest = util::ltrim_view(statement.substr(directive.size()));
            const auto name = util::to_upper_copy(rest.substr(0, rest.find_first_of(" \t\v\f\r")));
            if (kKeywords.count(name)) {
                state.keyword_named_cards.insert(name);
            }
        } else if (util::equals_icase(directive, ".SUBCKT")) {
            inside_subcircuit = true;
        } else if (util::equals_icase(directive, ".ENDS")) {
            inside_subcircuit = false;
        } else if (!inside_subcircuit && (util::equals_icase(directive, ".OPTION") ||
                                         util::equals_icase(directive, ".OPTIONS"))) {
            const auto tokens = util::split_netlist_line(statement);
            for (std::size_t i = 1; i < tokens.size(); ++i) {
                const auto eq = tokens[i].find('=');
                if (eq == std::string::npos || !util::equals_icase(tokens[i].substr(0, eq), "tnom")) {
                    continue;
                }
                const auto value = tokens[i].substr(eq + 1);
                // Brace expressions see the same global parameters and functions as elements.
                state.line_number = line_number;
                const auto celsius = value.starts_with('{')
                    ? std::optional<Real>(read_element_value(value, state)) : safe_stod(value, "tnom");
                if (celsius) {
                    if (!std::isfinite(*celsius) || core::celsius_to_kelvin(*celsius) <= 0.0) {
                        throw ParseError(".OPTIONS TNOM must be finite and above absolute zero", line_number);
                    }
                    state.config->nominal_temperature_celsius = *celsius;
                    break;  // ngspice-47 takes the first valid TNOM on this line.
                }
            }
        }
    }
    state.line_number = 1;
}

// The current probes of the netlist (SimulationConfig::current_probes). A B
// expression reads the current of an element as I(name): directly for a
// voltage source, an E or H source and a voltage-form B source, whose
// current is an unknown of the circuit, and for any other element with
// terminals through a 0 V source in series with its first terminal, as
// ngspice-45.2 does (v_r1 between in and in_vmeas_0 for I(R1) of
// R1 in 0 1k; run 2026-11-28). This finds the elements that need one, in
// each scope: an I(name) in a .SUBCKT names an element of that body. A K
// line has no terminal, and a name no element of the scope has gets none;
// both are errors of CircuitGraph::resolve_controlled_source_references.
static void read_current_probes(const std::string& content, SimulationConfig& config) {
    struct Scope {
        std::map<std::string, char> letters;  // each element, in upper case, with its letter
        std::set<std::string> voltage_form;   // the elements given by a voltage, V=
        std::vector<std::string> read;        // the names in I(), in the order read
    };
    std::map<std::string, Scope> scopes;
    std::string scope;  // "" at the top level
    std::istringstream input(content);
    std::string line;
    std::size_t line_number = 0;
    const auto same = [](const std::string& name) { return name; };
    while (std::getline(input, line)) {
        if (++line_number == 1) {
            continue;  // the title
        }
        util::trim_inplace(line);
        if (line.empty() || line[0] == '*') {
            continue;
        }
        const auto tokens = util::split_netlist_line(line);
        if (tokens.empty()) {
            continue;
        }
        if (line[0] == '.') {
            if (util::equals_icase(tokens[0], ".SUBCKT") && tokens.size() > 1) {
                scope = util::to_upper_copy(tokens[1]);
            } else if (util::equals_icase(tokens[0], ".ENDS")) {
                scope.clear();
            }
            continue;
        }
        Scope& here = scopes[scope];
        const std::string name = util::to_upper_copy(tokens[0]);
        here.letters[name] = name[0];
        const auto form = circuit::behavioral_form(tokens, name[0]);
        if (!form) {
            continue;
        }
        if (form->kind == 'V' || form->kind == 'L') {
            here.voltage_form.insert(name);
        }
        (void)map_node_voltages(form->expression, same, [&](const std::string& read) {
            here.read.push_back(util::to_upper_copy(read));
            return read;
        });
    }
    for (const auto& [scope_name, here] : scopes) {
        std::size_t count = 0;
        for (const auto& read : here.read) {
            const auto element = here.letters.find(read);
            if (element == here.letters.end()) {
                continue;
            }
            const char letter = element->second;
            if (letter == 'V' || letter == 'E' || letter == 'H' || letter == 'K' || here.voltage_form.contains(read)) {
                continue;
            }
            auto& probes = config.current_probes[scope_name];
            if (!probes.contains(read)) {
                probes.emplace(read, count++);
            }
        }
    }
}

// Puts the current probes of a scope (its table of read_current_probes) into
// a line of that scope. In a B line, each I(name) of a probed element reads
// the probe instead, I(v_name). The line of a probed element takes the
// probe's node, <node>_vmeas_<k>, in place of its first node, and the
// probe's own line, v_<name> <node> <node>_vmeas_<k> 0, is returned, to be
// read after it: the current into the element's first terminal is the
// probe's branch current.
static std::optional<std::vector<std::string>> apply_current_probe(
    std::vector<std::string>& tokens, const std::map<std::string, std::size_t>& probes) {
    if (probes.empty() || tokens.size() < 2) {
        return std::nullopt;
    }
    const char letter = static_cast<char>(std::toupper(static_cast<unsigned char>(tokens[0][0])));
    rewrite_behavioral_expression(tokens, letter, [&](const std::string& expression) {
        return map_node_voltages(
            expression, [](const std::string& node) { return node; },
            [&](const std::string& name) {
                return probes.contains(util::to_upper_copy(name)) ? "v_" + name : name;
            });
    });
    const auto probe = probes.find(util::to_upper_copy(tokens[0]));
    if (probe == probes.end()) {
        return std::nullopt;
    }
    const std::string node = tokens[1];
    tokens[1] = node + "_vmeas_" + std::to_string(probe->second);
    return std::vector<std::string>{"v_" + tokens[0], node, tokens[1], "0"};
}

void process_line(const std::string& raw_line, ParseState& state) {
    std::string line = raw_line;

    util::trim_inplace(line);

    // Skip empty lines or comment lines
    if (line.empty() || line[0] == '*') {
        return;
    }

    // Check for control cards (directives)
    if (line[0] == '.') {
        auto tokens = util::split_netlist_line(line);
        if (tokens.empty()) {
            return;
        }

        // Use to_upper_inplace utility
        std::string directive = tokens[0];
        util::to_upper_inplace(directive);

        state.config->directives_read.insert(directive);
        if (directive == ".OP") { state.config->op_requested = true; return; }
        if (directive == ".AC") {
            parse_ac_directive(tokens, state);
            state.ac_lines.push_back(state.config->ac);
            return;
        }
        if (directive == ".DC") {
            if (parse_dc_directive(tokens, state)) state.dc_lines.push_back(state.config->dc_sweep);
            return;
        }
        if (directive == ".TRAN") {
            if (parse_tran_directive(tokens, state)) state.tran_lines.push_back(state.config->transient);
            return;
        }
        if (directive == ".OPTION" || directive == ".OPTIONS") { parse_options_directive(tokens, state); return; }
        if (directive == ".IC") { parse_ic_directive(tokens, state); return; }
        if (directive == ".NODESET") { parse_nodeset_directive(tokens, state); return; }
        if (directive == ".PRINT") { parse_print_directive(tokens, state); return; }
        if (directive == ".SAVE") { parse_save_directive(tokens, state); return; }
        if (directive == ".GLOBAL") { parse_global_directive(tokens, state); return; }
        if (directive == ".PARAM") {
            // Inside a .SUBCKT, .PARAM is local: kept with the body and
            // evaluated per instance (SubcircuitDefinition::substitute_parameters);
            // a global one was read before every line (read_global_definitions)
            if (state.inside_subcircuit) {
                state.current_subcircuit->internal_netlist_lines.push_back(line);
            }
            return;
        }
        if (directive == ".STEP") { parse_step_directive(tokens, state); return; }
        if (directive == ".SENS" || directive == ".SENSITIVITY") { parse_sens_directive(tokens, state); return; }
        if (directive == ".MEAS" || directive == ".MEASURE") {
            parse_measure_directive(tokens, state);
            return;
        }
        if (directive == ".TEMP") { parse_temp_directive(tokens, state); return; }
        if (directive == ".MC" || directive == ".MONTECARLO") { parse_mc_directive(tokens, state); return; }
        if (directive == ".TF") { parse_tf_directive(tokens, state); return; }
        if (directive == ".NOISE") { parse_noise_directive(tokens, state); return; }
        if (directive == ".FOUR" || directive == ".FOURIER") { parse_four_directive(tokens, state); return; }
        if (directive == ".PZ") { parse_pz_directive(tokens, state); return; }
        if (directive == ".DISTO") { parse_disto_directive(tokens, state); return; }
        if (directive == ".PORT") { parse_port_directive(tokens, state); return; }
        if (directive == ".SP") { parse_sp_directive(tokens, state); return; }
        if (directive == ".WCASE") { parse_wcase_directive(tokens, state); return; }
        if (directive == ".OPTIMIZE") { parse_optimize_directive(tokens, state); return; }
        if (directive == ".FUNC") { return; }  // read before every line (read_global_definitions)
        if (directive == ".MODEL") {
            if (!keep_card_for_instances(tokens, line, state)) parse_model_directive(tokens, state);
            return;
        }
        if (directive == ".SUBCKT") { parse_subckt_directive(tokens, state); return; }
        if (directive == ".ENDS") { parse_ends_directive(tokens, state); return; }

        // .END ends nothing here (the lines after it are read); any other
        // directive is ignored, and named in one warning
        if (directive == ".END") {
            return;
        }
        if (state.warned_directives.insert(directive).second) {
            static const std::set<std::string> kNotSupported = {".TITLE"};
            if (kNotSupported.count(directive)) {
                spdlog::warn("Line {}: {} is not supported and is ignored", state.line_number,
                             tokens[0]);
            } else {
                spdlog::warn("Line {}: unknown directive {} is ignored", state.line_number,
                             tokens[0]);
            }
        }
        return;
    }

    // If inside subcircuit, accumulate lines to internal netlist
    if (state.inside_subcircuit) {
        state.current_subcircuit->internal_netlist_lines.push_back(line);
        return;
    }

    // Parse device line
    auto tokens = util::split_netlist_line(line);
    if (tokens.empty()) {
        return;
    }

    // The current probes of the top level, put in when the line is first
    // read: a line deferred for its model comes back as it was rewritten
    std::optional<std::vector<std::string>> probe;
    if (!state.resolving_deferred) {
        if (const auto probes = state.config->current_probes.find("");
            probes != state.config->current_probes.end()) {
            const auto before = tokens;
            probe = apply_current_probe(tokens, probes->second);
            if (tokens != before) {
                line = fmt::format("{}", fmt::join(tokens, " "));
            }
        }
    }

    const char dev_type = static_cast<char>(std::toupper(static_cast<unsigned char>(tokens[0][0])));
    parse_element(tokens, dev_type, tokens[0], line, state);
    if (probe) {
        parse_element(*probe, 'V', probe->front(), fmt::format("{}", fmt::join(*probe, " ")),
                      state);
    }
}

// Each V(node) and V(n1,n2) of a B expression with its nodes renamed by
// map_node, and each I(name) with its name renamed by map_name, V and I in
// either case (as CircuitGraph's rewrite_node_voltages reads them). With
// `copies`, each I(name) is divided by it
static std::string map_node_voltages(
    const std::string& expression, const std::function<std::string(const std::string&)>& map_node,
    const std::function<std::string(const std::string&)>& map_name, Real copies) {
    std::string out;
    std::size_t i = 0;
    while (i < expression.size()) {
        const char c = expression[i];
        const bool starts_name = i == 0 ||
            !(std::isalnum(static_cast<unsigned char>(expression[i - 1])) || expression[i - 1] == '_');
        // I(name) names an element: in a body one of the body, as the
        // controlling source of F and H does (X1.name)
        if ((c == 'I' || c == 'i') && starts_name && i + 1 < expression.size() &&
            expression[i + 1] == '(') {
            const std::size_t close = expression.find(')', i + 2);
            if (close != std::string::npos) {
                std::string name = expression.substr(i + 2, close - i - 2);
                name.erase(0, name.find_first_not_of(" \t"));
                name.erase(name.find_last_not_of(" \t") + 1);
                if (!name.empty() && name.find(',') == std::string::npos) {
                    const std::string current = fmt::format("{}({})", c, map_name(name));
                    out += copies == 1.0 ? current : fmt::format("({}/{:.17g})", current, copies);
                    i = close + 1;
                    continue;
                }
            }
        }
        if ((c == 'V' || c == 'v') && starts_name && i + 1 < expression.size() &&
            expression[i + 1] == '(') {
            const std::size_t close = expression.find(')', i + 2);
            if (close != std::string::npos) {
                auto trimmed = [](std::string name) {
                    name.erase(0, name.find_first_not_of(" \t"));
                    name.erase(name.find_last_not_of(" \t") + 1);
                    return name;
                };
                const std::string inside = expression.substr(i + 2, close - i - 2);
                const std::size_t comma = inside.find(',');
                const std::string first = trimmed(inside.substr(0, comma));
                const std::string second =
                    (comma == std::string::npos) ? std::string() : trimmed(inside.substr(comma + 1));
                if (!first.empty() && (comma == std::string::npos || !second.empty())) {
                    out += c;
                    out += '(' + map_node(first);
                    if (comma != std::string::npos) {
                        out += ',' + map_node(second);
                    }
                    out += ')';
                    i = close + 1;
                    continue;
                }
            }
        }
        out += c;
        ++i;
    }
    return out;
}

// A body line of the instance `instance` in the names of the circuit: the
// element's name, and those of the elements it names (the controlling source
// of F and H, the inductors of K, the sources in the I(name) of a B
// expression), prefixed with the instance's name, X1.R1; each node mapped by
// map_node; the nodes in the V(node) of a B expression mapped too. Which tokens are nodes is decided as each element parser reads
// its line.
static std::vector<std::string> rename_body_line(
    std::vector<std::string> tokens, const std::string& instance,
    const std::function<std::string(const std::string&)>& map_node,
    const SimulationConfig& config, std::size_t line_number) {
    const std::string prefix = instance + ".";
    const char type = static_cast<char>(std::toupper(static_cast<unsigned char>(tokens[0][0])));
    auto nodes = [&](std::size_t first, std::size_t last) {
        for (std::size_t k = first; k <= last && k < tokens.size(); ++k) {
            tokens[k] = map_node(tokens[k]);
        }
    };
    auto names = [&](std::size_t first, std::size_t last) {
        for (std::size_t k = first; k <= last && k < tokens.size(); ++k) {
            tokens[k] = prefix + tokens[k];
        }
    };
    if (circuit::behavioral_form(tokens, type)) {
        nodes(1, 2);
        rewrite_behavioral_expression(tokens, type, [&](const std::string& expression) {
            return map_node_voltages(expression, map_node, [&](const std::string& name) { return prefix + name; });
        });
        tokens[0] = prefix + tokens[0];
        return tokens;
    }
    switch (type) {
        case 'A': {
            auto pins = bridge_pins(tokens, line_number);
            const auto model = tokens.back();
            tokens.resize(1);
            for (auto& group : pins) {
                tokens.emplace_back("[");
                for (const auto& pin : group) tokens.push_back(map_node(pin));
                tokens.emplace_back("]");
            }
            tokens.push_back(model);
            break;
        }
        case 'R': case 'C': case 'L': case 'V': case 'I': case 'D': case 'B':
            nodes(1, 2);
            break;
        case 'E': case 'G':
            if (auto form = read_poly_form(tokens, type, line_number)) {
                tokens = std::move(form->tokens);
                nodes(1, 2);
                nodes(4, form->first_coefficient - 1);
                break;
            }
            nodes(1, 4);
            break;
        case 'T': case 'O':
            nodes(1, 4);
            break;
        case 'F': case 'H':
            if (auto form = read_poly_form(tokens, type, line_number)) {
                tokens = std::move(form->tokens);
                nodes(1, 2);
                names(4, form->first_coefficient - 1);
                break;
            }
            nodes(1, 2);
            names(3, 3);
            break;
        case 'W':
            nodes(1, 2);
            names(3, 3);
            break;
        case 'S':
            nodes(1, is_switch_line(tokens) ? 4 : 3);
            break;
        case 'K':
            names(1, 2);
            break;
        case 'Q':
            nodes(1, bjt_model_index(tokens, config) - 1);
            break;
        case 'Z': case 'Y': case 'J':
            nodes(1, 3);
            break;
        case 'M':
            if (tokens.size() < 5) {
                throw ParseError(fmt::format("Invalid MOSFET line in a subcircuit: '{}'",
                                             fmt::join(tokens, " ")), line_number);
            }
            nodes(1, mosfet_model_index(tokens, config) - 1);
            break;
        case 'X': {
            const circuit::InstanceLineParts parts = circuit::split_instance_line(tokens);
            nodes(1, parts.nodes.size());
            break;
        }
        default:
            throw unknown_element_letter(type, tokens[0], line_number);
    }
    tokens[0] = prefix + tokens[0];
    return tokens;
}

// The SubcircuitLineReader of the parser: a body line, renamed into its
// instance (rename_body_line), goes through process_line as a line of the
// top level does, with the models and parameters of the whole netlist.
class BodyLineReader : public circuit::SubcircuitLineReader {
public:
    explicit BodyLineReader(const SimulationConfig& config) : config_(config) {
        for (const auto& [name, value] : config_.global_params) {
            evaluator_.set_variable(name, value);
        }
        evaluator_.set_functions(config_.global_funcs, config_.global_params, &config_.random);
    }

    const std::map<std::string, Real>& global_params() const override {
        return config_.global_params;
    }

    const std::map<std::string, std::string>& global_functions() const override {
        return config_.global_funcs;
    }

    const RandomNumbers& random_numbers() const override { return config_.random; }

    void read(circuit::CircuitGraph& circuit, const std::string& line,
              const std::string& subcircuit_name,
              const std::string& instance_name,
              const std::function<std::string(const std::string&)>& map_node,
              std::size_t line_number,
              const std::map<std::string, Real>& parameters, Real copies) override {
        std::vector<std::string> tokens = util::split_netlist_line(line);
        if (tokens.empty()) {
            return;
        }
        if (tokens[0][0] == '.') {
            // A .MODEL line here is a card of this instance, in place of the
            // one that the instance before it had (keep_card_for_instances).
            // .PARAM lines are the parameters' (substitute_parameters); the
            // other directives of a body are read with the netlist
            if (util::equals_icase(tokens[0], ".MODEL")) {
                SimulationConfig& config = own_config(subcircuit_name);
                std::erase_if(config.models, [&](const auto& entry) {
                    return util::equals_icase(entry.first, tokens[1]);
                });
                ParseState state;
                state.config = &config;
                state.evaluator = &evaluator_;
                state.line_number = line_number;
                parse_model_directive(tokens, state);
            }
            return;
        }
        SimulationConfig& config = config_for(subcircuit_name);
        // The current probes of this body (read_current_probes): the probe's
        // line is a line of the body too, read after the element's
        std::optional<std::vector<std::string>> probe;
        if (const auto probes = config_.current_probes.find(util::to_upper_copy(subcircuit_name));
            probes != config_.current_probes.end()) {
            probe = apply_current_probe(tokens, probes->second);
        }
        auto read_tokens = [&](std::vector<std::string> body_tokens) {
            const char type =
                static_cast<char>(std::toupper(static_cast<unsigned char>(body_tokens[0][0])));
            body_tokens = rename_body_line(std::move(body_tokens), instance_name, map_node, config,
                                           line_number);
            ParseState state;
            state.circuit = &circuit;
            state.evaluator = &evaluator_;
            state.config = &config;
            state.line_number = line_number;
            state.resolving_deferred = true;  // every model is known by now
            state.instance_copies = copies;
            if (!parameters.empty()) {
                state.function_parameters = &parameters;
            }
            parse_element(body_tokens, type, body_tokens[0],
                          fmt::format("{}", fmt::join(body_tokens, " ")), state);
        };
        read_tokens(std::move(tokens));
        if (probe) {
            read_tokens(std::move(*probe));
        }
    }

private:
    /// The configuration a body of the subcircuit reads its lines with: the
    /// netlist's, with the subcircuit's own .MODEL lines in place of the
    /// global models of their names (SimulationConfig::subcircuit_models)
    SimulationConfig& config_for(const std::string& subcircuit_name) {
        const auto local = config_.subcircuit_models.find(subcircuit_name);
        if (!scoped_configs_.contains(subcircuit_name) &&
            (local == config_.subcircuit_models.end() || local->second.empty())) {
            return config_;
        }
        return own_config(subcircuit_name);
    }

    /// The configuration of one subcircuit's bodies, apart from the netlist's
    SimulationConfig& own_config(const std::string& subcircuit_name) {
        auto [it, inserted] = scoped_configs_.try_emplace(subcircuit_name, config_);
        const auto local = config_.subcircuit_models.find(subcircuit_name);
        if (inserted && local != config_.subcircuit_models.end()) {
            for (const auto& [name, model] : local->second) {
                std::erase_if(it->second.models,
                              [&](const auto& entry) { return util::equals_icase(entry.first, name); });
                it->second.models[name] = model;
            }
        }
        return it->second;
    }

    SimulationConfig config_;
    std::map<std::string, SimulationConfig> scoped_configs_;
    ExpressionEvaluator evaluator_;
};

// Process each line
template<>
struct action<grammar::content_line> {
    template<typename Input>
    static void apply(const Input& in, ParseState& state) {
        std::string line = in.string();

        // Remove trailing newline
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) {
            line.pop_back();
        }

        if (state.line_number == 1) {
            // First line is title
            // Use trim_inplace utility
            util::trim_inplace(line);

            state.circuit->set_title(line);
            spdlog::debug("Parsed title: {}", line);
        } else {
            // Process other lines
            process_line(line, state);
        }

        state.line_number++;
    }
};

// Random numbers that can be drawn once more in the same order
class DrawnNumbers {
public:
    explicit DrawnNumbers(RandomNumbers source) : source_(std::move(source)) {}

    /// The numbers from the first one on
    static RandomNumbers from_the_first(const std::shared_ptr<DrawnNumbers>& drawn) {
        drawn->next_ = 0;
        RandomNumbers out = drawn->source_;
        if (out.uniform) out.uniform = [drawn] { return drawn->draw(drawn->source_.uniform); };
        if (out.normal) out.normal = [drawn] { return drawn->draw(drawn->source_.normal); };
        return out;
    }

private:
    Real draw(const std::function<Real()>& number) {
        if (next_ == drawn_.size()) drawn_.push_back(number());
        return drawn_[next_++];
    }

    RandomNumbers source_;
    std::vector<Real> drawn_;
    std::size_t next_ = 0;
};

// A temperature in degrees Celsius without the rounding of its value in
// kelvin, so that a netlist may compare it with a number
static Real celsius_of(Real kelvin) {
    return std::round((kelvin - core::ZERO_CELSIUS_IN_KELVIN) * 1e9) / 1e9;
}

// The temperature that the lines .TEMP and .OPTIONS TEMP of a netlist give,
// as far as they are written with numbers, in degrees Celsius
static Real written_temperature(const std::string& content) {
    std::optional<Real> option, directive;
    const auto number = [](const std::string& text, std::optional<Real>& value) {
        try {
            value = parse_value_with_unit(text);
        } catch (const std::runtime_error&) {
            // An expression: the temperature is known when the netlist is read
        }
    };
    std::istringstream lines(content);
    std::string line;
    while (std::getline(lines, line)) {
        util::trim_inplace(line);
        if (line.empty() || line.front() != '.') continue;
        const auto tokens = util::split_netlist_line(line);
        if (tokens.size() > 1 && util::equals_icase(tokens.front(), ".TEMP")) number(tokens[1], directive);
        if (!util::starts_with_icase(line, ".OPT")) continue;
        for (const auto& token : tokens) {
            if (util::starts_with_icase(token, "temp=")) number(token.substr(5), option);
        }
    }
    return directive.value_or(option.value_or(27.0));
}

//==============================================================================
// NetlistParser::Impl
//==============================================================================
class NetlistParser::Impl {
public:
    NetlistParseResult parse(
        const std::string& netlist,
        const std::unordered_map<std::string, Real>& initial_params = {},
        const RandomNumbers& random = {}
    ) {
        std::string content;
        try {
            content = circuit::behavioral_lines(braces_for_quotes(netlist));
        } catch (const circuit::LineError& e) {
            throw ParseError(e.what(), e.line);
        }
        // The names of the parameters are not case-sensitive
        auto given = initial_params;
        std::optional<Real> celsius;
        for (auto it = given.begin(); it != given.end();) {
            if (!util::equals_icase(it->first, kTemperatureName)) {
                ++it;
                continue;
            }
            celsius = it->second;
            it = given.erase(it);
        }
        auto result = circuit::values_read_temperature(content)
            ? parse_at_temperature(std::make_shared<const std::string>(std::move(content)), given, celsius, random)
            : parse_with_step(content, given, {}, random);
        if (celsius) set_temperature(result.config, core::celsius_to_kelvin(*celsius));
        return result;
    }

    // Legacy: parse and return circuit only (for backward compatibility)
    std::unique_ptr<circuit::CircuitGraph> parse_legacy(const std::string& content) {
        NetlistParseResult result = parse(content);
        return std::move(result.circuit);
    }

private:
    using Parameters = std::unordered_map<std::string, Real>;

    static void set_temperature(SimulationConfig& config, Real kelvin) {
        config.temperature = kelvin;
        config.temperature_explicitly_set = true;
        config.temp_sweep.enabled = false;
    }

    // A netlist whose values read TEMPER, a parameter with the temperature
    // of the circuit in degrees Celsius: `celsius`, or that of the netlist's
    // own .TEMP and .OPTIONS TEMP lines. Another temperature needs the
    // netlist read again (SimulationConfig::read_at_temperature), with the
    // same random numbers.
    NetlistParseResult parse_at_temperature(const std::shared_ptr<const std::string>& content,
                                            const Parameters& given, std::optional<Real> celsius,
                                            const RandomNumbers& random) {
        const auto numbers = std::make_shared<DrawnNumbers>(random);
        const auto read = [&](Real at) {
            return parse_with_step(*content, given, {{kTemperatureName, at}}, DrawnNumbers::from_the_first(numbers));
        };
        // The temperature stands on a line of its own, which may come after
        // the values, or is set by a command of a .CONTROL block
        Real assumed = celsius.value_or(written_temperature(*content));
        auto result = read(assumed);
        const auto temperature_of = [](const SimulationConfig& config) {
            return celsius_of(config.temp_sweep.enabled && !config.temp_sweep.temperatures.empty()
                                  ? config.temp_sweep.temperatures.front() : config.temperature);
        };
        for (int round = 0; !celsius && temperature_of(result.config) != assumed; ++round) {
            if (round == 2) throw ParseError("the temperature of the netlist depends on TEMPER", 0);
            assumed = temperature_of(result.config);
            result = read(assumed);
        }

        let_read_at_temperature(result.config, content, given, numbers);
        return result;
    }

    static void let_read_at_temperature(SimulationConfig& config, const std::shared_ptr<const std::string>& content,
                                        const Parameters& given, const std::shared_ptr<DrawnNumbers>& numbers) {
        config.read_at_temperature = [content, given, numbers,
                                      alterations = config.control_sweeps.alterations](Real kelvin) {
            const util::QuietLog quiet(spdlog::level::err);  // the first reading gave its messages
            Impl parser;
            auto again = std::make_shared<NetlistParseResult>(parser.parse_with_step(
                *content, given, {{kTemperatureName, celsius_of(kelvin)}}, DrawnNumbers::from_the_first(numbers)));
            set_temperature(again->config, kelvin);
            let_read_at_temperature(again->config, content, given, numbers);
            again->circuit->set_simulation_config(&again->config);
            again->circuit->expand_all_subcircuits();
            if (alterations) again->config.control_sweeps.alterations->follow(*alterations);
            return NetlistAtTemperature{{again, again->circuit.get()}, {again, &again->config}};
        };
    }

    // The netlist with the parameters `given` and `more`; without one given,
    // the first value of a .STEP where the netlist cannot be read otherwise
    NetlistParseResult parse_with_step(const std::string& content, const Parameters& given, const Parameters& more,
                                       const RandomNumbers& random) {
        Parameters initial_params = given;
        initial_params.insert(more.begin(), more.end());
        if (!given.empty()) {
            return parse_circuit(content, initial_params, random);
        }
        try {
            return parse_circuit(content, initial_params, random);
        } catch (const ParseError&) {
            // An unseeded parse can fail when a .STEP supplies a parameter
            // used by an element, a .PARAM or an .IF. Try the first value
            // from the deck, accepting it only if the normal parser selects
            // that sweep (after conditionals, control blocks and subcircuits).
            std::istringstream lines(content);
            std::string line;
            std::getline(lines, line);  // title
            std::size_t line_number = 1;
            while (std::getline(lines, line)) {
                ++line_number;
                util::trim_inplace(line);
                if (line.empty() || line.front() != '.') continue;
                const auto tokens = util::split_netlist_line(line);
                if (tokens.empty() || !util::equals_icase(tokens.front(), ".STEP")) continue;
                try {
                    const auto step = read_step_config(tokens, line_number);
                    const Real first = first_step_value(step);
                    auto with_step = initial_params;
                    with_step.emplace(step.param_name, first);
                    auto result = parse_circuit(content, with_step, random);
                    const auto& active = result.config.step_configs;
                    if (!active.empty() && util::equals_icase(active.front().param_name, step.param_name) &&
                        first_step_value(active.front()) == first) {
                        return result;
                    }
                } catch (const std::runtime_error&) {
                    // A directive in a discarded branch may not even be valid.
                }
            }
            throw;
        }
    }

    NetlistParseResult parse_circuit(const std::string& content,
                                     const std::unordered_map<std::string, Real>& initial_params,
                                     const RandomNumbers& random) {
        // Check for empty netlist
        if (content.empty()) {
            throw ParseError("Empty netlist", 1);
        }

        auto circuit = std::make_unique<circuit::CircuitGraph>();
        ExpressionEvaluator eval;
        SimulationConfig config;
        config.global_params.insert(initial_params.begin(), initial_params.end());
        config.random = random;

        std::vector<std::shared_ptr<TimedSourceWaveform>> pending_source_times;
        ParseState state;
        state.circuit = circuit.get();
        state.evaluator = &eval;
        state.config = &config;

        // ngspice-47 resolves global parameters before selecting the elements
        // of an .IF, including definitions that follow the conditional.
        read_global_definitions(content, state);
        std::string preprocessed_content = preprocess_conditionals(content, eval);

        // Preprocess .CONTROL/.ENDC blocks
        ControlBlock control_block;
        control_block.enabled = false;  // Default: no control block
        try {
            preprocessed_content = preprocess_control_blocks(preprocessed_content, control_block);
            if (control_block.enabled) {
                spdlog::debug(".CONTROL/.ENDC block found with {} commands", control_block.commands.size());
                config.control_block = control_block;
                state.pending_source_times = &pending_source_times;
            }
        } catch (const ParseError& e) {
            throw;  // Re-throw ParseError as-is
        } catch (const std::exception& e) {
            throw ParseError(fmt::format(".CONTROL/.ENDC preprocessing failed: {}", e.what()), 0);
        }

        read_current_probes(preprocessed_content, config);
        read_model_context(preprocessed_content, state);

        pegtl::memory_input input(preprocessed_content, "netlist");

        // The grammar reads each line up to its line feed. A line it cannot
        // read ends the parse, so it is an error, not the end of the netlist:
        // the line and every line after it would be dropped. Only a carriage
        // return that does not end a line stops it (without_carriage_returns
        // has removed those that do).
        bool read_to_end = false;
        try {
            read_to_end = pegtl::parse<grammar::netlist, action>(input, state);
        } catch (const pegtl::parse_error& e) {
            throw ParseError(e.what(), state.line_number);
        }
        if (!read_to_end) {
            throw ParseError(
                fmt::format("Line {}: the line cannot be read: it holds a carriage return "
                            "that does not end it",
                            state.line_number),
                state.line_number);
        }

        // A .SUBCKT must end with .ENDS, as ngspice requires ("Mismatch of
        // .subckt ... .ends"); otherwise every later line would be its body
        if (state.inside_subcircuit && state.current_subcircuit) {
            throw ParseError(fmt::format(".SUBCKT {} has no .ENDS",
                                         state.current_subcircuit->name),
                             state.current_subcircuit->definition_line);
        }

        // Parse the elements whose model or subcircuit is defined further
        // down the netlist (UnresolvedDefinition). They are top-level lines,
        // so they are parsed outside any .SUBCKT.
        state.resolving_deferred = true;
        const bool was_inside_subcircuit = state.inside_subcircuit;
        state.inside_subcircuit = false;
        for (const auto& [line, line_number] : state.deferred_elements) {
            state.line_number = line_number;
            process_line(line, state);
        }
        state.inside_subcircuit = was_inside_subcircuit;

        // Resolve control voltage source references for CCCS and CCVS
        circuit->resolve_controlled_source_references();

        // Resolve inductor references for MutualInductance devices
        circuit->resolve_mutual_inductance_references();

        // Execute control block commands (if present)
        ControlAlterations alterations;
        // .OPTIONS may stand after a .TRAN line, whose own values are its times
        for (auto& line : state.tran_lines) {
            const auto own = std::exchange(line, config.transient);
            line.start_time = own.start_time;
            line.end_time = own.end_time;
            line.initial_step = own.initial_step;
            line.max_step = own.max_step;
            line.use_initial_conditions = own.use_initial_conditions;
        }
        LineAnalyses lines(config, std::move(state.dc_lines), std::move(state.tran_lines), std::move(state.ac_lines));
        if (config.control_block.has_value()) {
            execute_control_commands(config.control_block.value(), eval, config, *circuit, alterations, lines);
            for (const auto& shape : pending_source_times) shape->resolve_reference(config);
        }

        lines.finish(config);

        circuit->set_node_shunt_capacitance(config.cshunt);

        // Subcircuit bodies are read as the top level is, at expansion
        circuit->set_subcircuit_line_reader(std::make_shared<BodyLineReader>(config));

        measure::mark_combined_measures(config.measures);

        if (!alterations.empty()) {
            config.control_sweeps.alterations = std::make_shared<ControlAlterations>(std::move(alterations));
        }
        return NetlistParseResult(std::move(circuit), std::move(config));
    }
};

//==============================================================================
// ExpressionEvaluator::Impl
//==============================================================================
class ExpressionEvaluator::Impl {
public:
    Impl() {
        // IMPORTANT: Do NOT call add_constants() or add_package() with default functions
        // This causes variable name conflicts (e.g., "sum", "min", "max" are built-in functions)
        // Only add explicitly needed constants
        // Check ExprTk return values
        for (const auto& constant : util::kExpressionConstants) {
            if (!symbol_table_.add_constant(constant.name, constant.value)) {
                spdlog::warn("ExpressionEvaluator: Failed to add constant '{}'", constant.name);
            }
        }
    }

    void set_variable(const std::string& name, Real value) {
        // ExprTk identifiers are case insensitive. Keep the backing storage
        // stable for every spelling of a registered name.
        const auto key = util::to_upper_copy(name);
        const auto [it, inserted] = variables_.insert_or_assign(key, value);
        if (inserted && !symbol_table_.add_variable(key, it->second)) {
            variables_.erase(it);
            spdlog::warn("ExpressionEvaluator: Failed to add variable '{}'", name);
        }
    }

    void remove_variable(const std::string& name) {
        const auto it = variables_.find(util::to_upper_copy(name));
        if (it == variables_.end()) return;
        symbol_table_.remove_variable(it->first);
        variables_.erase(it);
    }

    // The .FUNC functions, in place of those set before
    void set_functions(const std::map<std::string, std::string>& global_funcs,
                       const std::map<std::string, Real>& parameters, const RandomNumbers* random) {
        functions_.remove_from(symbol_table_);
        functions_ = util::ExpressionFunctions(global_funcs, parameters, random);
        functions_.add_to(symbol_table_);
    }

    Real evaluate(const std::string& expression) {
        return functions_.evaluate(expression, symbol_table_, "Expression parse error: " + expression);
    }

private:
    exprtk::symbol_table<Real> symbol_table_;
    // IMPORTANT: Use std::map instead of std::unordered_map
    // std::map guarantees that references to elements remain valid when new elements are added
    // ExprTk's symbol_table stores references to variables, so reference stability is critical
    std::map<std::string, Real> variables_;  // Persistent storage for variables

    // User-defined functions (must persist while symbol_table is in use)
    util::ExpressionFunctions functions_;
};

//==============================================================================
// NetlistParser Implementation
//==============================================================================
NetlistParser::NetlistParser() : pimpl_(std::make_unique<Impl>()) {}
NetlistParser::~NetlistParser() = default;

NetlistParseResult
NetlistParser::parse_file(
    const std::string& filepath,
    const std::unordered_map<std::string, Real>& initial_params,
    const RandomNumbers& random
) {
    std::ifstream file(filepath);
    if (!file) {
        throw std::runtime_error("Cannot open file: " + filepath);
    }

    const std::string text = read_netlist_file(file, true);

    // Preprocess .INCLUDE directives
    std::filesystem::path file_path(filepath);
    std::filesystem::path base_path = file_path.parent_path();
    if (base_path.empty()) {
        base_path = std::filesystem::current_path();
    }

    std::set<std::filesystem::path> included_files;
    std::string after_includes = preprocess_includes(text, base_path, included_files);

    // Preprocess .LIB directives
    LibraryChain library_chain;
    std::string after_lib = preprocess_lib_sections(after_includes, base_path, library_chain);

    // Preprocess continuation lines
    std::string preprocessed = preprocess_continuations(after_lib);

    spdlog::info("Parsing netlist: {}", filepath);
    return pimpl_->parse(preprocessed, initial_params, random);
}

NetlistParseResult
NetlistParser::parse_string(
    const std::string& netlist,
    const std::unordered_map<std::string, Real>& initial_params,
    const RandomNumbers& random
) {
    // Preprocess .LIB directives
    std::filesystem::path base_path = std::filesystem::current_path();
    LibraryChain library_chain;
    const auto text = without_comments(without_carriage_returns(netlist), true);
    std::string after_lib = preprocess_lib_sections(text, base_path, library_chain);

    // Preprocess continuation lines
    std::string preprocessed = preprocess_continuations(after_lib);
    return pimpl_->parse(preprocessed, initial_params, random);
}

// Legacy methods (for backward compatibility)
std::unique_ptr<circuit::CircuitGraph>
NetlistParser::parse_file_legacy(const std::string& filepath) {
    std::ifstream file(filepath);
    if (!file) {
        throw std::runtime_error("Cannot open file: " + filepath);
    }

    const std::string text = read_netlist_file(file, true);

    // Preprocess .INCLUDE directives
    std::filesystem::path file_path(filepath);
    std::filesystem::path base_path = file_path.parent_path();
    if (base_path.empty()) {
        base_path = std::filesystem::current_path();
    }

    std::set<std::filesystem::path> included_files;
    std::string after_includes = preprocess_includes(text, base_path, included_files);

    // Preprocess .LIB directives
    LibraryChain library_chain;
    std::string after_lib = preprocess_lib_sections(after_includes, base_path, library_chain);

    // Preprocess continuation lines
    std::string preprocessed = preprocess_continuations(after_lib);

    spdlog::info("Parsing netlist (legacy): {}", filepath);
    return pimpl_->parse_legacy(preprocessed);
}

std::unique_ptr<circuit::CircuitGraph>
NetlistParser::parse_string_legacy(const std::string& netlist) {
    // Preprocess .LIB directives
    std::filesystem::path base_path = std::filesystem::current_path();
    LibraryChain library_chain;
    const auto text = without_comments(without_carriage_returns(netlist), true);
    std::string after_lib = preprocess_lib_sections(text, base_path, library_chain);

    // Preprocess continuation lines
    std::string preprocessed = preprocess_continuations(after_lib);
    return pimpl_->parse_legacy(preprocessed);
}

//==============================================================================
// ExpressionEvaluator Implementation
//==============================================================================
ExpressionEvaluator::ExpressionEvaluator()
    : pimpl_(std::make_unique<Impl>()) {}
ExpressionEvaluator::~ExpressionEvaluator() = default;

void ExpressionEvaluator::set_variable(const std::string& name, Real value) {
    pimpl_->set_variable(name, value);
}

void ExpressionEvaluator::remove_variable(const std::string& name) {
    pimpl_->remove_variable(name);
}

void ExpressionEvaluator::set_functions(const std::map<std::string, std::string>& global_funcs,
                                        const std::map<std::string, Real>& parameters,
                                        const RandomNumbers* random) {
    pimpl_->set_functions(global_funcs, parameters, random);
}

Real ExpressionEvaluator::evaluate(const std::string& expression) {
    return pimpl_->evaluate(expression);
}

} // namespace kirimaspice::parser

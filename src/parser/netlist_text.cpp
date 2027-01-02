// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/netlist_text.cpp
#include "netlist_text.hpp"

#include "open_subcircuits.hpp"

#include "kirimaspice/circuit/subcircuit.hpp"
#include "kirimaspice/util/ascii.hpp"
#include "kirimaspice/util/ascii_regex.hpp"
#include "kirimaspice/util/conditional_blocks.hpp"
#include "kirimaspice/util/string_utils.hpp"

#include <fmt/format.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <regex>
#include <sstream>
#include <utility>
#include <vector>

namespace kirimaspice::parser {

// The word that a line begins with, in capitals
static std::string first_word(std::string_view line) {
    const auto text = util::ltrim_view(line);
    return util::to_upper_copy(text.substr(0, text.find_first_of(" \t")));
}

// The text of a netlist with each line ended by a line feed alone: the
// carriage return of a CRLF line end is removed, as ngspice-47 reads such a
// netlist. Every text the parser reads goes through here once, as it is
// read (read_netlist_file), so that no '\r' is left at the end
// of a line to be joined into the line a '+' line continues, or to keep a
// directive such as .ENDIF from being recognized.
std::string without_carriage_returns(std::string text) {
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

// A physical line without its comment
std::string_view statement_of(std::string_view line) {
    // A semicolon ends even a quoted expression. The other markers must
    // start a word outside quotes and braces, and '$' must stand alone
    // so that the control language can still expand $name and $&name.
    const auto space = [](char c) { return util::is_space(c); };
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

// The micro sign behind a number, 10µ, as the scale factor u: in UTF-8, where
// the Greek letter looks the same, and in Latin-1, as LTspice wrote it. The
// names of nodes and elements keep theirs.
std::string with_letter_for_micro(std::string_view line) {
    std::string out;
    out.reserve(line.size());
    for (std::size_t i = 0; i < line.size(); ++i) {
        const auto rest = line.substr(i);
        const std::size_t size = rest.starts_with("\xC2\xB5") || rest.starts_with("\xCE\xBC") ? 2
            : rest.front() == '\xB5' ? 1 : 0;
        // The digits before it, and what stands before them
        const std::size_t digits = out.size() - std::min(out.find_last_not_of("0123456789.") + 1, out.size());
        const unsigned char before = digits < out.size() ? static_cast<unsigned char>(out[out.size() - digits - 1]) : ' ';
        if (size == 0 || digits == 0 || util::is_alnum(before) || before == '_' || before == '#' || before >= 0x80) {
            out += line[i];
            continue;
        }
        out += 'u';
        i += size - 1;
    }
    return out;
}

// Strip comments on physical lines, before expanding files or joining '+' lines.
// Only the main deck has a title. Keep every line feed for diagnostics.
std::string without_comments(std::string_view text, bool has_title) {
    std::string result;
    result.reserve(text.size());
    while (!text.empty()) {
        const auto end = text.find('\n');
        const auto line = text.substr(0, end);
        result += has_title ? std::string(line) : with_letter_for_micro(statement_of(line));
        if (end == std::string_view::npos) {
            break;
        }
        result += '\n';
        text.remove_prefix(end + 1);
        has_title = false;
    }
    return result;
}

// The points of a PWL waveform in a file, as they stand in a netlist: numbers
// between blanks, commas or line ends. A line that starts with '*', ';' or '#'
// is a comment.
static std::string waveform_file_points(const std::filesystem::path& path, std::size_t line_number, SourceLines& source) {
    std::error_code ec;
    std::ifstream file(path);
    if (!std::filesystem::is_regular_file(path, ec) || !file) {
        throw ParseError(fmt::format("PWL FILE: cannot open '{}'", path.string()), line_number);
    }
    std::ostringstream bytes;
    bytes << file.rdbuf();
    source.add(std::filesystem::canonical(path), bytes.str());
    std::istringstream text(bytes.str());
    std::string points;
    std::size_t numbers = 0;
    for (std::string line; std::getline(text, line);) {
        std::ranges::replace(line, ',', ' ');
        util::trim_inplace(line);
        if (line.empty() || std::strchr("*;#", line.front())) continue;
        std::istringstream words(line);
        for (std::string word; words >> word; ++numbers) {
            if (numbers % 2 == 0 && word.front() == '+') {
                throw ParseError(fmt::format("PWL FILE: '{}' gives the time {} relative to the one before; only "
                                             "absolute times are read", path.string(), word), line_number);
            }
            points += " " + word;
        }
    }
    return points;
}

// The netlist with the points of each waveform V1 a 0 PWL FILE=<path>, or
// PWL(FILE="<path>"), in place of the name of its file, as LTspice and PSpice
// read them. A relative path starts at `dir`, the directory of the netlist or
// of the included file that has the line, as that of .INCLUDE does.
static std::string with_waveform_files(const std::string& content, const std::filesystem::path& dir, SourceLines& source) {
    static const std::regex form =
        util::ascii_regex(R"re((\b[Pp][Ww][Ll])\s*(\()?\s*[Ff][Ii][Ll][Ee](?:\s*=\s*|\s+)("[^"]*"|'[^']*'|[^\s()"']+)\s*(\))?)re");
    std::istringstream input(content);
    std::string out, line;
    out.reserve(content.size());
    for (std::size_t number = 1; std::getline(input, line); ++number) {
        const std::size_t first = line.find_first_not_of(" \t");
        std::smatch found;
        if (first != std::string::npos && std::strchr("VvIi", line[first]) &&
            util::to_upper_copy(line).find("FILE") != std::string::npos && std::regex_search(line, found, form) &&
            found[2].matched == found[4].matched) {
            std::string name = found[3];
            if (name.front() == '"' || name.front() == '\'') name = name.substr(1, name.size() - 2);
            const std::filesystem::path path(name);
            source.at = source.lines.at(number - 1);
            line = found.prefix().str() + "PWL(" +
                waveform_file_points(path.is_absolute() ? path : dir / path, number, source) + ")" + found.suffix().str();
        }
        out += line;
        out += '\n';
    }
    return out;
}

std::size_t SourceLines::add(const std::filesystem::path& path, std::string bytes) {
    std::error_code ec;
    auto canonical = std::filesystem::weakly_canonical(path, ec);
    const auto known = std::ranges::find(files, canonical, &File::canonical);
    if (known != files.end()) return static_cast<std::size_t>(known - files.begin());
    // The first one is the netlist itself, whose lines need no file name
    std::string name;
    if (!files.empty()) {
        const auto below = canonical.lexically_relative(std::filesystem::current_path(ec));
        name = below.empty() || *below.begin() == ".." ? canonical.string() : below.string();
    }
    files.push_back({path, std::move(canonical), std::move(bytes), std::move(name)});
    return files.size() - 1;
}

std::optional<SourceLines::Line> SourceLines::place_of(std::size_t number) const {
    if (number == 0 || number > lines.size()) return std::nullopt;
    return lines[number - 1];
}

ParseError SourceLines::placed(const ParseError& error) const {
    if (error.has_file()) return error;
    const auto line = at ? at : place_of(error.line());
    if (!line) return error;
    return {error.what(), line->number, files[line->file].name};
}

static std::string name_of_line(std::size_t number, const std::string& file) {
    return file.empty() ? std::to_string(number) : fmt::format("{} of {}", number, file);
}

std::string to_string(const LineNumber& line) {
    const auto place = line.source ? line.source->place_of(line.value) : std::nullopt;
    return place ? name_of_line(place->number, line.source->files[place->file].name) : std::to_string(line.value);
}

std::string ParseError::place() const {
    return line_ == 0 ? "" : "line " + name_of_line(line_, file());
}

// The text of a netlist or of a file that it includes. `source` gets the
// file, and its lines become those of `source`.
static std::string read_netlist_file(std::istream& file, const std::filesystem::path& path, bool has_title,
                                     SourceLines& source) {
    std::stringstream buffer;
    buffer << file.rdbuf();
    std::string text = buffer.str();
    const auto count = static_cast<std::size_t>(std::ranges::count(text, '\n')) + 1;
    const std::size_t index = source.add(path, text);
    source.lines.clear();
    for (std::size_t number = 1; number <= count; ++number) source.lines.push_back({index, number});
    return with_waveform_files(without_comments(without_carriage_returns(std::move(text)), has_title),
                               path.has_parent_path() ? path.parent_path() : std::filesystem::current_path(), source);
}

// Preprocess continuation lines
// SPICE syntax: lines starting with '+' are continuations of previous line
// @param content: netlist content with potential continuation lines
// @return: netlist with continuation lines joined to previous lines, and an
//          empty line in place of each, so that every line keeps its number
std::string preprocess_continuations(const std::string& content) {
    std::istringstream input(content);
    std::ostringstream output;
    std::string line;
    std::string accumulated_line;
    // Comment lines and lines of blanks met while a line is being continued,
    // which do not end it, and the places of its continuations: they are
    // written after it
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
        trimmed.erase(trimmed.begin(), std::find_if(trimmed.begin(), trimmed.end(), [](char ch) {
            return !util::is_space(ch);
        }));
        trimmed.erase(std::find_if(trimmed.rbegin(), trimmed.rend(), [](char ch) {
            return !util::is_space(ch);
        }).base(), trimmed.end());

        // Check if this is a continuation line (starts with '+')
        if (!trimmed.empty() && trimmed[0] == '+') {
            // Remove leading '+' and trim again
            std::string continuation = trimmed.substr(1);
            continuation.erase(continuation.begin(), std::find_if(continuation.begin(), continuation.end(), [](char ch) {
                return !util::is_space(ch);
            }));

            // Append to accumulated line with space separator
            if (!accumulated_line.empty() || title_pending) {
                accumulated_line += " " + continuation;
                held_lines.emplace_back();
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

namespace {

// Drops one pair of quotes around the whole of an expression in braces,
// {"q*2"} or {'q*2'}
void drop_quotes_in_braces(std::string& line) {
    for (std::size_t open = line.find('{'); open != std::string::npos; open = line.find('{', open + 1)) {
        const std::size_t first = line.find_first_not_of(" \t", open + 1);
        if (first == std::string::npos || (line[first] != '"' && line[first] != '\'')) continue;
        const std::size_t last = line.find(line[first], first + 1);
        if (last == std::string::npos) return;
        if (const std::size_t close = line.find_first_not_of(" \t", last + 1); close != std::string::npos && line[close] == '}') {
            line[first] = line[last] = ' ';
        }
    }
}

// Writes a blank for each comma that stands between a value and the next
// name=, or at the end of the line: .model d1 d (is=1f, n=1). One in braces,
// quotes or brackets, max(a,b), stays; those around all parameters of a card
// are no brackets of a value.
void drop_commas_between_values(std::string& line, bool card) {
    int depth = 0;
    char quote = 0;
    std::size_t around = std::string::npos;  // where the bracket around the parameters of a card opens
    if (card) {
        const std::size_t equals = line.find('=');
        const std::size_t open = line.find('(');
        if (open < equals) around = open;
    }
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (quote) {
            if (c == quote) quote = 0;
        } else if (c == '"' || c == '\'') {
            quote = c;
        } else if (std::strchr("([{", c)) {
            if (i != around) ++depth;
        } else if (std::strchr(")]}", c)) {
            if (depth > 0) --depth;
        } else if (c == ',' && depth == 0) {
            std::size_t next = std::min(line.find_first_not_of(" \t", i + 1), line.size());
            const bool at_end = next == line.size() || (around != std::string::npos && line[next] == ')');
            const std::size_t name = next;
            while (next < line.size() && (util::is_alnum(line[next]) || line[next] == '_')) ++next;
            const std::size_t equals = std::min(line.find_first_not_of(" \t", next), line.size());
            const bool name_follows = next > name && equals < line.size() && line[equals] == '=' && line.substr(equals, 2) != "==";
            if (at_end || name_follows) line[i] = ' ';
        }
    }
}

// Drops the word VCVS behind the nodes of an E line, VCCS of a G, CCCS of an F
// and CCVS of an H line. It is a node where the line has no more words than it
// needs, G1 a b vccs 0 2m.
void drop_source_kind(std::string& line) {
    static const std::map<char, std::string> kWords = {{'E', "VCVS"}, {'G', "VCCS"}, {'F', "CCCS"}, {'H', "CCVS"}};
    const char letter = util::to_upper(util::ltrim_view(line)[0]);
    const auto word = kWords.find(letter);
    if (word == kWords.end()) return;
    const auto tokens = util::split_netlist_line(line);
    if (tokens.size() < 5 || !util::equals_icase(tokens[3], word->second)) return;
    const auto words = std::ranges::count_if(tokens, [](const auto& token) { return !token.contains('='); });
    if ((letter == 'E' || letter == 'G') && words == 6) return;
    std::size_t at = 0;
    for (std::size_t k = 0; k < 3; ++k) at = line.find(tokens[k], at) + tokens[k].size();
    at = line.find(tokens[3], at);
    line.replace(at, tokens[3].size(), tokens[3].size(), ' ');
}

}  // namespace

// The netlist without the marks that libraries write around values and that
// mean nothing (docs/spec/MODEL_LIBRARIES.md, rule 5): quotes in braces,
// commas between parameters, and the kind of a controlled source. Every word
// keeps its place. The commands of a .CONTROL block and the directives with
// their own quotes stay.
std::string values_without_marks(const std::string& content) {
    std::istringstream input(content);
    std::string out;
    out.reserve(content.size());
    std::string line;
    bool title = true;
    bool inside_control = false;
    while (std::getline(input, line)) {
        const auto text = util::ltrim_view(line);
        if (!title && !text.empty()) {
            const std::string directive = text[0] == '.' ? first_word(line) : "";
            if (directive == ".CONTROL") inside_control = true;
            if (directive == ".ENDC") inside_control = false;
            const bool card = directive == ".MODEL";
            const bool element = util::is_alpha(text[0]);
            if (!inside_control && (card || element || directive == ".PARAM" || directive == ".PARAMS" || directive == ".SUBCKT")) {
                drop_quotes_in_braces(line);
                if (directive != ".SUBCKT" && util::to_upper(text[0]) != 'X') drop_commas_between_values(line, card);
                if (element) drop_source_kind(line);
            }
        }
        title = false;
        out += line;
        out += '\n';
    }
    return out;
}

// The netlist with each expression in single quotes, R1 a b '2*rv', written in
// braces, as ngspice reads it. The quotes that do not hold an expression of
// the netlist stay: those of .MEASURE, which reads its own (par('v(a)/2')),
// of the lists of signals and the .CONTROL block, of a comment, and the text
// of VERSION='4.8.3' on a .MODEL card.
std::string braces_for_quotes(const std::string& content) {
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

// The netlist with each function that a .PARAM line defines, .param f(x)='2*x',
// written as the .FUNC line it means, as ngspice reads it. The function stands
// alone on its line. .PARAMS, another spelling of .PARAM, is written as that.
std::string functions_of_param_lines(const std::string& content) {
    std::istringstream input(content);
    std::string out;
    out.reserve(content.size());
    std::string line;
    for (bool title = true; std::getline(input, line); title = false) {
        if (!title && first_word(line) == ".PARAMS") line[line.find_first_of("sS", line.find('.'))] = ' ';
        const auto text = util::trim_copy(line);
        const auto name = text.find_first_not_of(" \t", 6);
        const auto open = text.find('(');
        const auto close = text.find(')', open);
        const auto equals = close == std::string::npos ? close : text.find_first_not_of(" \t", close + 1);
        if (!title && util::starts_with_icase(text, ".PARAM") && name != std::string::npos && name > 6 &&
            open < text.find_first_of("={") && equals != std::string::npos && text[equals] == '=') {
            const auto body = util::trim_copy(text.substr(equals + 1));
            line = fmt::format(".FUNC {} {}", text.substr(name, close + 1 - name),
                               body.starts_with('{') ? body : "{" + body + "}");
        }
        out += line;
        out += '\n';
    }
    return out;
}

namespace {

struct Word {
    std::size_t begin, end;  // its place in a line
};

// Behind the '}' of the expression that begins at `open`
std::size_t behind_braces(const std::string& line, std::size_t open) {
    int depth = 0;
    for (std::size_t i = open; i < line.size(); ++i) {
        depth += (line[i] == '{') - (line[i] == '}');
        if (depth == 0) return i + 1;
    }
    return line.size();
}

bool in_name(char c) { return util::is_alnum(c) || c == '_'; }

// The names between two places of a line that stand for themselves, between
// blanks, commas and parentheses. What is in braces is an expression, and a
// name before '=' is that of an argument. With `after_equals`, those alone
// that follow an '=', directly or as a further part of a list, ic=v0,v1.
std::vector<Word> single_names(const std::string& line, std::size_t begin, bool after_equals) {
    std::vector<Word> words;
    const auto next = [&](std::size_t i) { return std::min(line.find_first_not_of(" \t", i), line.size()); };
    char before = ' ';  // the last character that was no blank, or the one that a list follows
    for (std::size_t i = next(begin); i < line.size(); i = next(i)) {
        if (line[i] == '{') {
            i = behind_braces(line, i);
            before = before == '=' && next(i) < line.size() && line[next(i)] == ',' ? '=' : 'x';
            continue;
        }
        if (std::strchr("=(),", line[i])) {
            if (line[i] != ',' || before != '=') before = line[i];
            ++i;
            continue;
        }
        const std::size_t end = std::min(line.find_first_of(" \t=(),{", i), line.size());
        const bool is_name = !util::is_digit(line[i]) &&
            std::all_of(line.begin() + static_cast<std::ptrdiff_t>(i), line.begin() + static_cast<std::ptrdiff_t>(end), in_name);
        const std::size_t follows = next(end);
        const char after = follows < line.size() ? line[follows] : ' ';
        const bool named = after == '=' || (after == '(' && follows == end);
        if (is_name && !named && (!after_equals || before == '=')) words.push_back({i, end});
        before = before == '=' && after == ',' ? '=' : 'x';
        i = end;
    }
    return words;
}

// Whether the text of a value is an expression, not a number or something in
// braces or quotes: a name, a parenthesis, or an operator behind a number
bool is_bare_expression(std::string_view text) {
    while (!text.empty() && (text[0] == '-' || text[0] == '+')) text.remove_prefix(1);
    if (text.empty() || text[0] == '{' || text[0] == '"') return false;
    if (!util::is_digit(text[0]) && text[0] != '.') return true;
    for (std::size_t i = 1; i < text.size(); ++i) {
        if (!std::strchr("+-*/^%()<>=!&|?:", text[i])) continue;
        // The sign of an exponent, 1e-3
        const bool exponent = (text[i] == '-' || text[i] == '+') && (text[i - 1] == 'e' || text[i - 1] == 'E') &&
            i + 1 < text.size() && util::is_digit(text[i + 1]);
        if (!exponent) return true;
    }
    return false;
}

// Puts braces around the expressions that stand without them for a value,
// r=w*1k, and that `counts` takes. An expression ends at a blank, and also at a
// comma or a closing parenthesis that none within it opens.
void brace_bare_expressions(std::string& line, const std::function<bool(std::string_view)>& counts) {
    for (std::size_t i = 0; i < line.size();) {
        if (line[i] == '{') {
            i = behind_braces(line, i);
            continue;
        }
        if (line[i++] != '=') continue;
        const std::size_t begin = std::min(line.find_first_not_of(" \t", i), line.size());
        std::size_t end = begin;
        int depth = 0;
        while (end < line.size() && line[end] != ' ' && line[end] != '\t') {
            if (depth == 0 && (line[end] == ',' || line[end] == ')')) break;
            if (line[end] == '(') ++depth;
            if (line[end] == ')') --depth;
            end = line[end] == '{' ? behind_braces(line, end) : end + 1;
        }
        i = end;
        const auto text = std::string_view(line).substr(begin, end - begin);
        if (begin == end || !is_bare_expression(text) || !counts(text)) continue;
        line.insert(end, "}");
        line.insert(begin, "{");
        i += 2;
    }
}

}  // namespace

// The netlist with each parameter that stands alone for a value, R1 a b rv or
// M1 d g s b nch w=wn, written in braces, as ngspice-47 reads the lines of
// elements, of .MODEL and of .SUBCKT. Where a value may stand and the word is
// the name of a parameter, it is the parameter, also if a .MODEL has the name;
// a word that no parameter has stays, for the line's parser to name. In a
// .SUBCKT its own parameters count too. Behind a '=' an expression of
// parameters without blanks needs no braces either, l=w*2. Other expressions
// need their braces or quotes, and so do the values of the other directives.
std::string braces_for_parameter_names(const std::string& content, const std::map<std::string, Real>& global_params) {
    static const std::set<std::string> kSourceWords = {"DC", "AC", "PULSE", "SIN", "EXP", "PWL", "SFFM", "AM", "TRNOISE",
                                                       "TRRANDOM", "DISTOF1", "DISTOF2", "PORTNUM", "Z0"};
    std::vector<std::string> lines;
    std::istringstream input(content);
    for (std::string line; std::getline(input, line);) lines.push_back(std::move(line));

    // The names of the parameters of each .SUBCKT, by its line: those of the
    // line itself and of the .PARAM lines of its body
    const auto directive_of = [](const std::string& line) {
        const std::size_t first = line.find_first_not_of(" \t");
        if (first == std::string::npos || line[first] != '.') return std::string();
        return util::to_upper_copy(line.substr(first, line.find_first_of(" \t", first) - first));
    };
    std::map<std::size_t, std::set<std::string>> own_names;
    std::vector<std::size_t> open;
    bool inside_control = false;
    for (std::size_t i = 1; i < lines.size(); ++i) {
        const std::string directive = directive_of(lines[i]);
        if (directive == ".CONTROL") inside_control = true;
        if (directive == ".ENDC") inside_control = false;
        const auto text = util::ltrim_view(lines[i]);
        if (directive == ".SUBCKT" || (!inside_control && !text.empty() && util::to_upper(text[0]) == 'X')) {
            brace_bare_expressions(lines[i], [](std::string_view) { return true; });
        }
        if (directive == ".SUBCKT") open.push_back(i);
        if (directive == ".ENDS" && !open.empty()) open.pop_back();
        if (open.empty() || (directive != ".SUBCKT" && directive != ".PARAM")) continue;
        for (const auto& token : util::split_netlist_line(lines[i])) {
            if (const auto equals = token.find('='); equals != std::string::npos) {
                own_names[open.back()].insert(util::to_upper_copy(token.substr(0, equals)));
            }
        }
    }
    std::set<std::string> global_names;
    for (const auto& [name, value] : global_params) global_names.insert(util::to_upper_copy(name));
    const auto is_parameter = [&](const std::string& name) {
        return global_names.contains(name) ||
            std::ranges::any_of(open, [&](std::size_t line) { return own_names[line].contains(name); });
    };
    // Whether a text is an expression of parameters: it names one at least, and
    // no other word but functions. So mfg=ON-Semi and v(1)*k stay as they are.
    const auto is_of_parameters = [&](std::string_view text) {
        bool any = false;
        for (std::size_t i = 0; i < text.size();) {
            const std::size_t begin = i;
            while (i < text.size() && (util::is_alnum(text[i]) || text[i] == '_' || text[i] == '.')) ++i;
            if (i == begin) {
                ++i;
                continue;
            }
            if (util::is_digit(text[begin]) || text[begin] == '.') continue;
            const auto word = util::to_upper_copy(std::string(text.substr(begin, i - begin)));
            if (i < text.size() && text[i] == '(') {
                if (word == "V" || word == "I") return false;
            } else if (!is_parameter(word)) {
                return false;
            } else {
                any = true;
            }
        }
        return any;
    };

    open.clear();
    inside_control = false;
    for (std::size_t i = 1; i < lines.size(); ++i) {
        std::string& line = lines[i];
        const std::size_t first = line.find_first_not_of(" \t");
        if (first == std::string::npos) continue;
        const std::string directive = directive_of(line);
        if (directive == ".CONTROL") inside_control = true;
        if (directive == ".ENDC") inside_control = false;
        if (directive == ".ENDS" && !open.empty()) open.pop_back();
        if (directive == ".SUBCKT") open.push_back(i);
        const char letter = util::to_upper(line[first]);
        if (inside_control || (letter == '.' ? directive != ".SUBCKT" && directive != ".MODEL" : !util::is_alpha(letter)) ||
            letter == 'B') {
            continue;
        }

        if (letter != 'X' && directive != ".SUBCKT") brace_bare_expressions(line, is_of_parameters);
        std::vector<Word> values = single_names(line, first, true);
        if (letter != '.') {
            // The words without '=' that stand for a value, by the element
            std::vector<Word> words;
            for (std::size_t at = first; at < line.size();) {
                std::size_t end = at;
                while (end < line.size() && line[end] != ' ' && line[end] != '\t') {
                    end = line[end] == '{' ? behind_braces(line, end) : end + 1;
                }
                words.push_back({at, end});
                at = std::min(line.find_first_not_of(" \t", end), line.size());
            }
            const auto behind = [&](std::size_t count) {
                return words.size() > count ? single_names(line, words[count].begin, false) : std::vector<Word>{};
            };
            std::vector<Word> more;
            switch (letter) {
                case 'R': case 'C': case 'L':
                case 'V': case 'I':
                    more = behind(3);
                    if (letter == 'V' || letter == 'I') {
                        std::erase_if(more, [&](const Word& w) {
                            return kSourceWords.contains(util::to_upper_copy(line.substr(w.begin, w.end - w.begin)));
                        });
                    }
                    break;
                case 'E': case 'G': case 'F': case 'H': {
                    // The gain is the last word; the other forms have more or
                    // fewer words, or an expression
                    const std::size_t count = letter == 'E' || letter == 'G' ? 5 : 4;
                    if (words.size() == count + 1 || (words.size() > count && line.find('=', words[count].end) != std::string::npos)) {
                        more = behind(count);
                        if (more.empty() || more.front().begin != words[count].begin) more.clear();
                        else more.erase(more.begin() + 1, more.end());
                    }
                    break;
                }
                case 'K':
                    if (words.size() > 3) more = behind(words.size() - 1);
                    break;
                default:
                    break;
            }
            values.insert(values.end(), more.begin(), more.end());
        }
        std::ranges::sort(values, {}, &Word::begin);
        for (auto word = values.rbegin(); word != values.rend(); ++word) {
            if (word != values.rbegin() && word->begin == std::prev(word)->begin) continue;
            if (!is_parameter(util::to_upper_copy(line.substr(word->begin, word->end - word->begin)))) continue;
            line.insert(word->end, "}");
            line.insert(word->begin, "{");
        }
    }
    std::string out;
    out.reserve(content.size());
    for (const auto& line : lines) out += line + '\n';
    return out;
}

// The netlist with each .SUBCKT that stands in the body of another named
// <outer>.<inner>, on its own lines and on the X lines that mean it: those of
// that body and of the definitions inside it. The nearest definition of a name
// counts (docs/spec/MODEL_LIBRARIES.md, rule 4). around: the names of the outer
// ones, by those of the inner ones.
std::string name_nested_subcircuits(const std::string& content, std::map<std::string, std::string>& around) {
    std::vector<std::string> lines;
    std::istringstream input(content);
    bool any = false;
    OpenSubcircuits open;
    for (std::string line; std::getline(input, line);) {
        if (!lines.empty()) open.read(line);
        any = any || open.names().size() > 1;
        lines.push_back(std::move(line));
    }
    // Without the .ENDS of a definition the next one seems to stand in it: the
    // parser names what has no end
    if (!any || open.inside()) return content;

    const auto replace_word = [](std::string& line, std::size_t from, const std::string& word, const std::string& name) {
        line.replace(line.find(word, from), word.size(), name);
    };
    struct Body {
        std::string name;
        std::size_t blocks = 0;  // the .IF blocks around the line
    };
    std::vector<Body> bodies;
    std::map<std::string, std::string> known;  // by the name in upper case
    std::vector<std::pair<std::size_t, std::string>> instances;  // the X lines in bodies, each with its body
    for (std::size_t i = 1; i < lines.size(); ++i) {
        std::string& line = lines[i];
        const auto text = util::ltrim_view(line);
        if (text.empty()) continue;
        if (text[0] != '.') {
            if (!bodies.empty() && util::to_upper(text[0]) == 'X') instances.emplace_back(i, bodies.back().name);
            continue;
        }
        if (bodies.empty() && first_word(line) != ".SUBCKT") continue;
        if (const auto block = util::conditional_directive(line)) {
            if (block->name == ".IF") ++bodies.back().blocks;
            if (block->name == ".ENDIF") --bodies.back().blocks;
            continue;
        }
        const auto tokens = util::split_netlist_line(line);
        const std::string directive = util::to_upper_copy(tokens[0]);
        const std::size_t behind = line.find('.') + directive.size();
        if (directive == ".SUBCKT" && tokens.size() > 1) {
            std::string name = tokens[1];
            if (!bodies.empty()) {
                if (bodies.back().blocks > 0) {
                    throw ParseError(fmt::format(".SUBCKT {} stands in an .IF block of the body of {}: the blocks of a body "
                                                 "are decided by each instance, and a definition is the same in all of them",
                                                 name, bodies.back().name), i + 1);
                }
                name = bodies.back().name + "." + name;
                replace_word(line, behind, tokens[1], name);
                around[name] = bodies.back().name;
            }
            known.emplace(util::to_upper_copy(name), name);
            bodies.push_back({name});
        } else if (directive == ".ENDS") {
            const std::string& name = bodies.back().name;
            if (tokens.size() > 1 && util::ends_with_icase(name, "." + tokens[1])) replace_word(line, behind, tokens[1], name);
            bodies.pop_back();
        }
    }
    for (const auto& [i, body] : instances) {
        std::string& line = lines[i];
        const std::string type = circuit::split_instance_line(util::split_netlist_line(line)).type;
        if (type.empty()) continue;
        for (std::string scope = body; !scope.empty(); scope = around.contains(scope) ? around.at(scope) : "") {
            const auto found = known.find(util::to_upper_copy(scope + "." + type));
            if (found == known.end()) continue;
            // The type is the last word before the values
            const auto values = std::min(line.find('='), line.size());
            std::size_t begin = std::string::npos;
            for (std::size_t at = line.find(type); at != std::string::npos && at < values; at = line.find(type, at + 1)) {
                const auto apart = [&](std::size_t k) { return k >= line.size() || line[k] == ' ' || line[k] == '\t'; };
                const auto next = line.find_first_not_of(" \t", at + type.size());
                if (at > 0 && apart(at - 1) && apart(at + type.size()) && (next == std::string::npos || line[next] != '=')) begin = at;
            }
            if (begin != std::string::npos) line.replace(begin, type.size(), scope + "." + type);
            break;
        }
    }
    std::string out;
    out.reserve(content.size());
    for (const auto& line : lines) out += line + '\n';
    return out;
}

// db(v(out)), mag(), ph(), real() and imag() of one voltage or current, on the lines
// that name AC outputs, as the signals vdb(out), vm(out), vp(out), vr(out) and
// vi(out), which are the same in ngspice-47 (run 2026-12-25). db(v(out)[2]) is vdb(out)[2].
std::string ac_parts_written_out(const std::string& content) {
    static const std::regex form = util::ascii_regex(
        R"re(\b([Dd][Bb]|[Mm][Aa][Gg]|[Pp][Hh]|[Rr][Ee][Aa][Ll]|[Ii][Mm][Aa][Gg])\(\s*([VvIi])\(([^()]*)\)\s*(\[[^\[\]()]*\])?\s*\))re");
    static const std::set<std::string> kCommands = {".PRINT", "PRINT", "WRDATA", "WRITE", "LET", "IF", "WHILE", "DOWHILE", "ALTER"};
    static const std::map<std::string, std::string> kLetters = {
        {"DB", "db"}, {"MAG", "m"}, {"PH", "p"}, {"REAL", "r"}, {"IMAG", "i"}};
    std::string out;
    out.reserve(content.size());
    std::istringstream input(content);
    bool title = true;
    for (std::string line; std::getline(input, line); title = false) {
        const auto words = util::split_netlist_line(line.substr(0, 200));
        const std::string first = words.empty() ? "" : util::to_upper_copy(words[0]);
        const std::string second = words.size() < 2 ? "" : util::to_upper_copy(words[1]);
        const bool names_signals = kCommands.contains(first) || first.starts_with(".MEAS") || first.starts_with("MEAS");
        if (!title && names_signals && second != "TRAN" && second != "DC") {
            std::string changed;
            auto rest = line.cbegin();
            for (std::sregex_iterator m(line.begin(), line.end(), form), end; m != end; ++m) {
                changed.append(rest, line.cbegin() + m->position());
                changed += (*m)[2].str() + kLetters.at(util::to_upper_copy((*m)[1].str())) + "(" + (*m)[3].str() + ")" + (*m)[4].str();
                rest = line.cbegin() + m->position() + m->length();
            }
            line = changed.append(rest, line.cend());
        }
        out += line + '\n';
    }
    return out;
}

// The .MEASURE lines as LTspice allows them, written as this parser reads them:
// - without an analysis, .meas x max v(a), when the netlist has one kind of
//   .TRAN, .DC and .AC, whose measure it then is;
// - with an expression of signals that is not in par('...'), avg v(a)*i(V1);
// - with PARAM <expression> for PARAM='<expression>'.
std::string measures_written_out(const std::string& content) {
    static const std::set<std::string> kAnalyses = {"TRAN", "DC", "AC"};
    static const std::set<std::string> kOther = {"OP", "TF", "NOISE", "SP", "DISTO"};
    static const std::set<std::string> kOfExpressions = {"AVG", "MAX", "MIN", "PP", "RMS", "INTEG", "FIND",
                                                         "MAX_AT", "MIN_AT", "INTEGRAL"};
    static const std::set<std::string> kMeasures = {"WHEN", "TRIG", "PARAM", "DERIV"};
    static const std::set<std::string> kAfter = {"FROM", "TO", "TRIG", "TARG", "WHEN", "AT", "TD", "RISE", "FALL", "CROSS",
                                                 "GOAL", "MINVAL", "WEIGHT"};
    const auto word_of = [](const std::string& line, std::size_t begin) {
        const std::size_t end = std::min(line.find_first_of(" \t=", begin), line.size());
        return util::to_upper_copy(line.substr(begin, end - begin));
    };
    std::set<std::string> found;
    std::vector<std::string> lines;
    std::istringstream input(content);
    for (std::string line; std::getline(input, line);) {
        if (!lines.empty()) {
            const std::size_t first = std::min(line.find_first_not_of(" \t"), line.size());
            const std::string word = word_of(line, first);
            if (word.starts_with('.') && kAnalyses.contains(word.substr(1))) found.insert(word.substr(1));
        }
        lines.push_back(std::move(line));
    }
    for (std::size_t i = 1; i < lines.size(); ++i) {
        std::string& line = lines[i];
        const auto next_word = [&](std::size_t at) {  // the place behind the word at `at`
            return std::min(line.find_first_not_of(" \t", std::min(line.find_first_of(" \t", at), line.size())), line.size());
        };
        const std::size_t first = std::min(line.find_first_not_of(" \t"), line.size());
        const std::string directive = word_of(line, first);
        if (directive != ".MEAS" && directive != ".MEASURE") continue;
        const std::size_t second = next_word(first), third = next_word(second);
        const std::string analysis = word_of(line, second), after = word_of(line, third);
        std::size_t measure = next_word(third);
        if (!kAnalyses.contains(analysis) && !kOther.contains(analysis) &&
            (kOfExpressions.contains(after) || kMeasures.contains(after))) {
            if (found.size() != 1) continue;
            measure = third + found.begin()->size() + 1;
            line.insert(second, *found.begin() + " ");
        }
        const std::string kind = word_of(line, measure);
        const std::size_t begin = std::min(line.find_first_not_of(" \t", measure + kind.size()), line.size());
        if (begin == line.size() || line[begin] == '=' || line.find('\'', begin) != std::string::npos) continue;
        if (kind == "PARAM") {
            line = line.substr(0, measure) + "PARAM='" + util::trim_copy(line.substr(begin)) + "'";
            continue;
        }
        if (!kOfExpressions.contains(kind)) continue;
        // The expression ends at the next word of the measure outside parentheses
        std::size_t end = begin;
        const auto open = line.find('(', begin);
        const std::string name = util::to_upper_copy(line.substr(begin, open == std::string::npos ? 0 : open - begin));
        bool computed = open != std::string::npos && !name.starts_with('V') && !name.starts_with('I') && name != "PAR" &&
                        line[begin] != '@';
        for (int depth = 0; end < line.size(); ++end) {
            const char c = line[end];
            depth += (c == '(' || c == '{' || c == '[') - (c == ')' || c == '}' || c == ']');
            if (depth == 0 && std::strchr("+-*/^", c)) computed = true;
            if (depth == 0 && (c == ' ' || c == '\t') && kAfter.contains(word_of(line, std::min(line.find_first_not_of(" \t", end), line.size())))) break;
        }
        if (!computed) continue;
        line = line.substr(0, begin) + "par('" + util::trim_copy(line.substr(begin, end - begin)) + "')" + line.substr(end);
    }
    std::string out;
    out.reserve(content.size());
    for (const auto& line : lines) out += line + '\n';
    return out;
}

// What a .LIB line gives after its keyword: the file, in quotes or not, and
// the section after it, separated by blanks or tabs ("" without one). A file
// name in quotes may hold blanks.
struct LibraryReference {
    std::string path;
    std::string section;
};

static LibraryReference read_library_reference(const std::string& text) {
    LibraryReference reference;
    std::size_t end = 0;
    if (!text.empty() && (text[0] == '"' || text[0] == '\'')) {
        const std::size_t close = text.find(text[0], 1);
        if (close != std::string::npos) {
            reference.path = text.substr(1, close - 1);
            end = close + 1;
        }
    }
    if (end == 0) {
        end = std::min(text.find_first_of(" \t"), text.size());
        reference.path = text.substr(0, end);
    }
    reference.section = util::trim_copy(text.substr(end));
    return reference;
}

// The .MODEL cards that are like another one, .model new AKO:base [type]
// (IS=2f), "a kind of" in PSpice, written out: the type and the parameters of
// the base, then their own, of which the later ones count. ngspice-47 does so
// in its PSpice mode. The base is a card of the same .SUBCKT, of one around it
// or a global one, anywhere in the netlist, and may be like another one itself.
std::string write_out_like_cards(const std::string& content) {
    struct Card {
        std::string name, type, parameters, base;  // the base in capitals
        std::size_t line = 0;
    };
    // The cards by the name of their .SUBCKT, empty outside, and their own
    std::map<std::pair<std::string, std::string>, Card> cards;
    std::vector<std::string> lines;
    std::istringstream input(content);
    std::string line;
    OpenSubcircuits open;
    bool any = false;
    struct Like {
        std::vector<std::string> scopes;  // its own first, then those around it, at last ""
        std::string name;
    };
    std::map<std::size_t, Like> likes;
    while (std::getline(input, line)) {
        lines.push_back(line);
        const std::string text = util::trim_copy(line);
        if (lines.size() == 1 || text.empty() || text.front() != '.') continue;
        std::istringstream words(text);
        std::string directive, name;
        words >> directive;
        open.read(text);
        if (!(words >> name)) continue;
        if (!util::equals_icase(directive, ".MODEL")) continue;
        std::vector<std::string> scopes{""};
        for (const auto& around : open.names()) scopes.insert(scopes.begin(), util::to_upper_copy(around));
        std::string rest;
        std::getline(words, rest);
        rest = util::trim_copy(rest);
        Card card;
        card.name = name;
        card.line = lines.size();
        const auto take_word = [&] {
            const auto end = std::min(rest.find_first_of(" \t("), rest.size());
            const std::string word = rest.substr(0, end);
            rest = util::trim_copy(rest.substr(end));
            return word;
        };
        if (util::starts_with_icase(rest, "AKO:")) {
            rest = util::trim_copy(rest.substr(4));
            card.base = util::to_upper_copy(take_word());
            if (card.base.empty()) throw ParseError(".MODEL " + name + ": AKO: needs the name of a model", card.line);
            any = true;
            likes[lines.size() - 1] = {scopes, util::to_upper_copy(name)};
        }
        // The type is there unless a parameter follows an AKO
        const auto parameter_follows = [&] {
            const std::size_t end = rest.find_first_of(" \t(=");
            const std::size_t next = rest.find_first_not_of(" \t", end);
            return next != std::string::npos && rest[next] == '=';
        };
        if (card.base.empty() || (!rest.empty() && !parameter_follows())) card.type = take_word();
        if (!rest.empty() && rest.front() == '(' && rest.back() == ')') rest = rest.substr(1, rest.size() - 2);
        card.parameters = rest;
        cards.emplace(std::pair(scopes.front(), util::to_upper_copy(name)), std::move(card));  // the first of a name counts
    }
    if (!any) return content;

    const auto written_out = [&](auto& self, const Like& like, std::size_t depth) -> Card {
        const Card card = cards.at({like.scopes.front(), like.name});
        if (card.base.empty()) return card;
        const auto fail = [&](const std::string& why) {
            return ParseError(fmt::format(".MODEL {}: {}", card.name, why), card.line);
        };
        // Of a chain of all these cards no one is left to refer to
        if (depth == likes.size()) throw fail("the AKO: cards refer to each other in a circle");
        const auto base_scope = std::ranges::find_if(like.scopes, [&](const auto& scope) { return cards.contains({scope, card.base}); });
        if (base_scope == like.scopes.end()) throw fail("no .MODEL " + card.base + " for AKO:");
        Card base = self(self, {{base_scope, like.scopes.end()}, card.base}, depth + 1);
        if (!card.type.empty() && !util::equals_icase(card.type, base.type)) {
            throw fail(fmt::format("the type {} is not {}, that of {}", card.type, base.type, card.base));
        }
        base.name = card.name;
        base.parameters += " " + card.parameters;
        return base;
    };
    for (const auto& [index, like] : likes) {
        const Card card = written_out(written_out, like, 0);
        lines[index] = fmt::format(".MODEL {} {} ({})", card.name, card.type, card.parameters);
    }
    std::string out;
    for (const auto& text : lines) out += text + '\n';
    return out;
}

// The lines of the analyses, of .OPTIONS and of the other directives that take
// numbers, with each expression in braces written as its value: .tran {dt}
// {5*tau}, .options reltol={tol}, .ic v(out)={v0}. ngspice-47 evaluates them
// likewise before it reads the line. The parsers of these lines then see
// numbers only. An expression has the global parameters and functions; the
// lines of .SUBCKT bodies and of .CONTROL blocks stay as they are, and .MEASURE
// and .PRINT read their own expressions.
std::string evaluate_directive_values(const std::string& content, parser::ExpressionEvaluator& evaluator) {
    static const std::set<std::string> kWithNumbers = {
        ".TRAN", ".PSS", ".DC", ".AC", ".NOISE", ".SP", ".DISTO", ".PZ", ".TF", ".SENS", ".SENSITIVITY", ".IC", ".NODESET",
        ".OPTION", ".OPTIONS", ".TEMP", ".STEP", ".WCASE", ".OPTIMIZE", ".MC", ".MONTECARLO", ".FOUR", ".FOURIER"};
    if (content.find('{') == std::string::npos) return content;
    std::istringstream input(content);
    std::string out;
    out.reserve(content.size());
    std::string line;
    OpenSubcircuits open_subcircuits;
    bool inside_control = false;
    for (std::size_t number = 1; std::getline(input, line); ++number) {
        const std::size_t first = line.find_first_not_of(" \t");
        if (number > 1 && first != std::string::npos && line[first] == '.') {
            const std::string directive =
                util::to_upper_copy(util::trim_copy(line.substr(first, line.find_first_of(" \t", first) - first)));
            open_subcircuits.read(line);
            if (directive == ".CONTROL") inside_control = true;
            if (directive == ".ENDC") inside_control = false;
            const bool elsewhere = inside_control || open_subcircuits.inside();
            // Behind the frequency of .FOUR stand signals, par({...}) among them
            const bool first_only = directive.starts_with(".FOUR");
            std::size_t open = !elsewhere && kWithNumbers.contains(directive) ? line.find('{') : std::string::npos;
            while (open != std::string::npos) {
                if (first_only && line.find_first_not_of(" \t", first + directive.size()) != open) break;
                std::size_t close = open;
                for (int depth = 0; close < line.size(); ++close) {
                    if (line[close] == '{') ++depth;
                    if (line[close] == '}' && --depth == 0) break;
                }
                if (close == line.size()) break;  // no pair: the line's parser names it
                const std::string expression = line.substr(open + 1, close - open - 1);
                std::string value;
                try {
                    value = fmt::format("{}", evaluator.evaluate(expression));
                } catch (const std::exception& e) {
                    throw ParseError(fmt::format("{}: cannot evaluate {{{}}}: {}", directive, expression, e.what()), number);
                }
                line.replace(open, close - open + 1, value);
                open = line.find('{', open + value.size());
            }
        }
        out += line;
        out += '\n';
    }
    return out;
}

// The netlist with the .IF blocks of its top level resolved: their directives
// and the lines not taken are left empty, so that every line keeps its number.
// The blocks inside a .SUBCKT stay. Each instance decides them with its own
// parameters (SubcircuitDefinition::substitute_parameters); here only their
// order is checked.
std::string preprocess_conditionals(
    const std::string& content,
    parser::ExpressionEvaluator& evaluator)
{
    std::istringstream input(content);
    std::string output;
    output.reserve(content.size());
    std::string line;
    util::ConditionalBlocks blocks;
    std::vector<util::ConditionalBlocks> bodies;  // the blocks of each .SUBCKT around the line
    std::size_t number = 0;
    while (std::getline(input, line)) {
        ++number;
        // The title may look like a directive
        const bool may_be_one = number > 1 && util::ltrim_view(line).starts_with('.');
        const auto directive = may_be_one ? util::conditional_directive(line) : std::nullopt;
        try {
            if (directive && blocks.taken() && !bodies.empty() &&
                (directive->name == ".IF" || bodies.back().depth() > 0)) {
                bodies.back().read(*directive, [](const std::string&) { return 0.0; });
            } else if (directive) {
                blocks.read(*directive, [&](const std::string& condition) { return evaluator.evaluate(condition); });
                line.clear();
            } else if (may_be_one && blocks.taken()) {
                const std::string word = first_word(line);
                if (word == ".SUBCKT") bodies.emplace_back();
                if (word == ".ENDS" && !bodies.empty()) {
                    if (bodies.back().depth() > 0) throw std::runtime_error("an .IF of the .SUBCKT has no .ENDIF before .ENDS");
                    bodies.pop_back();
                }
            }
        } catch (const std::runtime_error& e) {
            throw ParseError(e.what(), number);
        }
        if (blocks.taken()) output += line;
        output += '\n';
    }
    if (blocks.depth() > 0) throw ParseError(fmt::format("{} unclosed .IF directive(s)", blocks.depth()), number);
    return output;
}

namespace {

// A text and the place of each of its lines
struct PlacedText {
    std::string text;
    std::vector<SourceLines::Line> lines;
};

// The lines between .LIB <section> and .ENDL of a library
PlacedText library_section(const PlacedText& library, const std::string& section) {
    PlacedText out;
    std::istringstream input(library.text);
    bool inside = false, found = false;
    std::string line;
    for (std::size_t number = 0; std::getline(input, line); ++number) {
        const std::string text = util::trim_copy(line);
        if (util::starts_with_icase(text, ".LIB")) {
            if (util::equals_icase(util::trim_copy(text.substr(4)), section)) {
                inside = found = true;
                continue;
            }
        } else if (inside && util::starts_with_icase(text, ".ENDL")) {
            inside = false;
            continue;
        }
        if (inside) {
            out.text += line + '\n';
            out.lines.push_back(library.lines.at(number));
        }
    }
    if (!found) throw std::runtime_error(fmt::format("Library section '{}' not found", section));
    return out;
}

// Puts the files that .INCLUDE (or its short form .INC, as in ngspice) and
// .LIB name in place of these lines, in one pass: each may stand in what the
// other one inserts (docs/spec/MODEL_LIBRARIES.md, rule 1). A path starts at
// the directory of the file that names it; what is not there is looked for from
// the directories of the files around it, from the inside out to the netlist's.
class FileInsertion {
public:
    /// `with_includes`: whether the .INCLUDE lines of the netlist itself count
    FileInsertion(std::filesystem::path folder, bool with_includes, SourceLines& source)
        : folders_{std::move(folder)}, with_includes_(with_includes), source_(source) {}

    /// The netlist, whose lines are those of the source, which gets the lines of the result
    std::string insert(std::string netlist) {
        auto whole = inserted({std::move(netlist), std::move(source_.lines)}, 0);
        source_.lines = std::move(whole.lines);
        return std::move(whole.text);
    }

private:
    PlacedText inserted(const PlacedText& content, int depth) {
        constexpr int kMostLevels = 10;  // as in ngspice
        if (depth > kMostLevels) throw ParseError(fmt::format("Include depth limit exceeded (max {})", kMostLevels), 0);
        PlacedText out;
        out.text.reserve(content.text.size());
        std::istringstream input(content.text);
        std::string line;
        for (std::size_t number = 1; std::getline(input, line); ++number) {
            const auto place = content.lines.at(number - 1);
            source_.at = place;
            const std::string directive = first_word(line);
            std::optional<PlacedText> file;
            if ((with_includes_ || depth > 0) && (directive == ".INCLUDE" || directive == ".INC")) {
                file = included(util::trim_copy(util::ltrim_view(line).substr(directive.size())), number, depth);
            } else if (directive.starts_with(".LIB")) {
                file = library(util::trim_copy(util::ltrim_view(line).substr(4)), number, depth);
            }
            if (file) {
                out.text += file->text;
                out.lines.insert(out.lines.end(), file->lines.begin(), file->lines.end());
            } else {
                out.text += line + '\n';
                out.lines.push_back(place);
            }
        }
        return out;
    }

    /// The path that a line of the innermost file names; where no file is, that
    /// from `otherwise`, for the message
    std::filesystem::path looked_for(const std::string& name, const std::filesystem::path& otherwise) const {
        std::error_code ec;
        for (auto folder = folders_.rbegin(); folder != folders_.rend(); ++folder) {
            if (auto path = *folder / name; std::filesystem::is_regular_file(path, ec)) return path;
        }
        return otherwise / name;
    }

    PlacedText included(std::string name, std::size_t number, int depth) {
        if (name.size() >= 2 && (name.front() == '"' || name.front() == '\'') && name.back() == name.front()) {
            name = name.substr(1, name.size() - 2);
        }
        if (name.empty()) throw ParseError("Invalid .INCLUDE syntax: missing filepath", number);
        const auto path = existing(looked_for(name, folders_.back()), "include", number);
        return file_inserted(path, "", number, depth, fmt::format("Circular include detected: '{}'", path.string()));
    }

    PlacedText library(const std::string& words, std::size_t number, int depth) {
        if (words.empty()) throw ParseError("Invalid .LIB syntax: missing filepath", number);
        const auto reference = read_library_reference(words);
        if (reference.path.empty()) throw ParseError("Invalid .LIB syntax: empty filepath", number);
        const auto path = existing(looked_for(reference.path, folders_.front()), "library", number);
        return file_inserted(path, reference.section, number, depth,
            reference.section.empty()
                ? fmt::format("Circular library include detected: '{}'", path.string())
                : fmt::format("Circular library include detected: section '{}' of '{}'", reference.section, path.string()));
    }

    /// The file without .. and symbolic links in its path
    static std::filesystem::path existing(const std::filesystem::path& path, const char* kind, std::size_t number) {
        std::error_code error;
        auto canonical = std::filesystem::canonical(path, error);
        if (error) {
            throw ParseError(fmt::format("Cannot resolve {} path '{}': {}", kind, path.string(), error.message()), number);
        }
        if (!std::filesystem::is_regular_file(canonical, error)) {
            throw ParseError(fmt::format("The {} path is not a regular file: '{}'", kind, canonical.string()), number);
        }
        return canonical;
    }

    PlacedText file_inserted(const std::filesystem::path& path, const std::string& section, std::size_t number,
                             int depth, const std::string& circle) {
        // What is being inserted may stand again in another branch, not in itself
        const auto key = std::pair(path, util::to_upper_copy(section));
        if (!inserting_.insert(key).second) throw ParseError(circle, number);
        std::ifstream file(path);
        if (!file) throw ParseError(fmt::format("Cannot open file: '{}'", path.string()), number);
        const auto named_at = source_.at;
        PlacedText content;
        content.text = read_netlist_file(file, path, false, source_);
        content.lines = std::exchange(source_.lines, {});
        source_.at = named_at;
        spdlog::debug("Inserting {} (depth {})", section.empty() ? path.string() : path.string() + " " + section, depth);
        if (!section.empty()) {
            try {
                content = library_section(content, section);
            } catch (const std::exception& e) {
                throw ParseError(fmt::format("Failed to extract section '{}' from '{}': {}", section, path.string(), e.what()),
                                 number);
            }
        }
        folders_.push_back(path.parent_path());
        auto out = inserted(content, depth + 1);
        folders_.pop_back();
        inserting_.erase(key);
        return out;
    }

    std::vector<std::filesystem::path> folders_;  ///< of the netlist and of the files around the line
    bool with_includes_;
    SourceLines& source_;
    /// The files being inserted, each with the name of its section in capitals, "" for all of it
    std::set<std::pair<std::filesystem::path, std::string>> inserting_;
};

}  // namespace

// The netlist in `input` with the files that it includes in place of the lines
// that name them, and with its continuation lines joined. `path` is that of the
// netlist, or empty for a text without a file, and `source` gets the files and
// the places of the lines; its `at` is that of an error that is no ParseError.
std::string whole_netlist(std::istream& input, const std::filesystem::path& path, bool with_includes,
                          SourceLines& source) {
    const auto folder = path.has_parent_path() ? path.parent_path() : std::filesystem::current_path();
    try {
        std::string text = read_netlist_file(input, path, true, source);
        text = FileInsertion(folder, with_includes, source).insert(std::move(text));
        source.at.reset();
        return preprocess_continuations(text);
    } catch (const ParseError& error) {
        throw source.placed(error);
    }
}

} // namespace kirimaspice::parser

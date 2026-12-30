// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/netlist_text.cpp
#include "netlist_text.hpp"

#include "kirimaspice/util/string_utils.hpp"

#include <fmt/format.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <optional>
#include <regex>
#include <sstream>
#include <utility>
#include <vector>

namespace kirimaspice::parser {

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
        if (size == 0 || digits == 0 || std::isalnum(before) || before == '_' || before == '#' || before >= 0x80) {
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
    static const std::regex form(R"re((\bPWL)\s*(\()?\s*FILE(?:\s*=\s*|\s+)("[^"]*"|'[^']*'|[^\s()"']+)\s*(\))?)re",
                                 std::regex::icase);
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
// alone on its line.
std::string functions_of_param_lines(const std::string& content) {
    std::istringstream input(content);
    std::string out;
    out.reserve(content.size());
    std::string line;
    for (bool title = true; std::getline(input, line); title = false) {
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

bool in_name(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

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
        const bool is_name = !std::isdigit(static_cast<unsigned char>(line[i])) &&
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

}  // namespace

// The netlist with each parameter that stands alone for a value, R1 a b rv or
// M1 d g s b nch w=wn, written in braces, as ngspice-47 reads the lines of
// elements, of .MODEL and of .SUBCKT. Where a value may stand and the word is
// the name of a parameter, it is the parameter, also if a .MODEL has the name;
// a word that no parameter has stays, for the line's parser to name. In a
// .SUBCKT its own parameters count too. Expressions need their braces or
// quotes, and so do the values of the other directives.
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
    for (std::size_t i = 1; i < lines.size(); ++i) {
        const std::string directive = directive_of(lines[i]);
        if (directive == ".SUBCKT") open.push_back(i);
        if (directive == ".ENDS" && !open.empty()) open.pop_back();
        if (open.empty() || (directive != ".SUBCKT" && directive != ".PARAM")) continue;
        for (const auto& token : util::split_netlist_line(lines[i])) {
            if (const auto equals = token.find('='); equals != std::string::npos) {
                own_names[open.back()].insert(util::to_upper_copy(token.substr(0, equals)));
            }
        }
    }
    if (global_params.empty() && own_names.empty()) return content;

    std::set<std::string> global_names;
    for (const auto& [name, value] : global_params) global_names.insert(util::to_upper_copy(name));
    const auto is_parameter = [&](const std::string& name) {
        return global_names.contains(name) ||
            std::ranges::any_of(open, [&](std::size_t line) { return own_names[line].contains(name); });
    };

    open.clear();
    bool inside_control = false;
    for (std::size_t i = 1; i < lines.size(); ++i) {
        std::string& line = lines[i];
        const std::size_t first = line.find_first_not_of(" \t");
        if (first == std::string::npos) continue;
        const std::string directive = directive_of(line);
        if (directive == ".CONTROL") inside_control = true;
        if (directive == ".ENDC") inside_control = false;
        if (directive == ".ENDS" && !open.empty()) open.pop_back();
        if (directive == ".SUBCKT") open.push_back(i);
        const char letter = static_cast<char>(std::toupper(static_cast<unsigned char>(line[first])));
        if (inside_control || (letter == '.' ? directive != ".SUBCKT" && directive != ".MODEL" : !std::isalpha(letter)) ||
            letter == 'B') {
            continue;
        }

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

// db(v(out)), mag(), ph(), real() and imag() of one voltage or current, on the lines
// that name AC outputs, as the signals vdb(out), vm(out), vp(out), vr(out) and
// vi(out), which are the same in ngspice-47 (run 2026-12-25). db(v(out)[2]) is vdb(out)[2].
std::string ac_parts_written_out(const std::string& content) {
    static const std::regex form(R"re(\b(db|mag|ph|real|imag)\(\s*([vi])\(([^()]*)\)\s*(\[[^\[\]()]*\])?\s*\))re", std::regex::icase);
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

// Preprocess .INCLUDE directives recursively
// @param content: netlist content (may contain .INCLUDE directives)
// @param base_path: base directory for resolving relative paths
// @param included_files: set of already included files (for circular detection)
// @param depth: current include depth (for depth limit)
// @param source: has the lines of `content`, and gets those of the result
// @return: preprocessed netlist with all .INCLUDE directives expanded
static std::string preprocess_includes(
    const std::string& content,
    const std::filesystem::path& base_path,
    std::set<std::filesystem::path>& included_files,
    int depth,
    SourceLines& source)
{
    const auto lines_of_content = std::exchange(source.lines, {});
    // Depth limit: 10 levels max (ngspice-compatible)
    constexpr int MAX_INCLUDE_DEPTH = 10;
    if (depth > MAX_INCLUDE_DEPTH) {
        throw ParseError(fmt::format("Include depth limit exceeded (max {})", MAX_INCLUDE_DEPTH), 0);
    }

    std::istringstream input(content);
    std::ostringstream output;
    std::string line;
    int line_number = 0;

    while (std::getline(input, line)) {
        ++line_number;
        source.at = lines_of_content.at(static_cast<std::size_t>(line_number) - 1);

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
                                  include_path.string(), e.code().message()),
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

                std::vector<SourceLines::Line> before;
                before.swap(source.lines);
                const std::string include_content =
                    anchor_library_paths(read_netlist_file(include_file, canonical_path, false, source),
                                         canonical_path.parent_path());

                spdlog::debug("Including file: {} (depth {})", canonical_path.string(), depth);

                // Add to included files set
                included_files.insert(canonical_path);

                // Recursively preprocess included file
                std::string processed_content = preprocess_includes(
                    include_content,
                    canonical_path.parent_path(),  // Base path for included file
                    included_files,
                    depth + 1,
                    source
                );
                before.insert(before.end(), source.lines.begin(), source.lines.end());
                source.lines = std::move(before);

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
        source.lines.push_back(*source.at);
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

// The .MODEL cards that are like another one, .model new AKO:base [type]
// (IS=2f), "a kind of" in PSpice, written out: the type and the parameters of
// the base, then their own, of which the later ones count. ngspice-47 does so
// in its PSpice mode. The base is a card of the same .SUBCKT or a global one,
// anywhere in the netlist, and may be like another one itself.
std::string write_out_like_cards(const std::string& content) {
    struct Card {
        std::string name, type, parameters, base;  // the base in capitals
        std::size_t line = 0;
    };
    // The cards by the name of their .SUBCKT, empty outside, and their own
    std::map<std::pair<std::string, std::string>, Card> cards;
    std::vector<std::string> lines;
    std::istringstream input(content);
    std::string scope, line;
    bool any = false;
    struct Like { std::string scope, name; };
    std::map<std::size_t, Like> likes;
    while (std::getline(input, line)) {
        lines.push_back(line);
        const std::string text = util::trim_copy(line);
        if (lines.size() == 1 || text.empty() || text.front() != '.') continue;
        std::istringstream words(text);
        std::string directive, name;
        words >> directive;
        if (util::equals_icase(directive, ".ENDS")) scope.clear();
        if (!(words >> name)) continue;
        if (util::equals_icase(directive, ".SUBCKT")) scope = util::to_upper_copy(name);
        if (!util::equals_icase(directive, ".MODEL")) continue;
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
            likes[lines.size() - 1] = {scope, util::to_upper_copy(name)};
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
        cards.emplace(std::pair(scope, util::to_upper_copy(name)), std::move(card));  // the first of a name counts
    }
    if (!any) return content;

    const auto written_out = [&](auto& self, const Like& like, std::size_t depth) -> Card {
        const Card card = cards.at({like.scope, like.name});
        if (card.base.empty()) return card;
        const auto fail = [&](const std::string& why) {
            return ParseError(fmt::format(".MODEL {}: {}", card.name, why), card.line);
        };
        // Of a chain of all these cards no one is left to refer to
        if (depth == likes.size()) throw fail("the AKO: cards refer to each other in a circle");
        const std::string base_scope = cards.contains({like.scope, card.base}) ? like.scope : "";
        if (!cards.contains({base_scope, card.base})) throw fail("no .MODEL " + card.base + " for AKO:");
        Card base = self(self, {base_scope, card.base}, depth + 1);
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
    bool elsewhere = false;  // in a .SUBCKT body or a .CONTROL block
    for (std::size_t number = 1; std::getline(input, line); ++number) {
        const std::size_t first = line.find_first_not_of(" \t");
        if (number > 1 && first != std::string::npos && line[first] == '.') {
            const std::string directive =
                util::to_upper_copy(util::trim_copy(line.substr(first, line.find_first_of(" \t", first) - first)));
            if (directive == ".SUBCKT" || directive == ".CONTROL") elsewhere = true;
            if (directive == ".ENDS" || directive == ".ENDC") elsewhere = false;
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

// Preprocess .IF/.ELIF/.ELSE/.ENDIF conditional directives
// @param content: netlist content (may contain conditional directives)
// @param evaluator: expression evaluator for condition evaluation
// @return: preprocessed netlist with conditional blocks resolved; the
//          directives and the lines not taken are left empty, so that every
//          line keeps its number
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
            // Empty line
            output << '\n';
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
            output << '\n';  // in place of the .IF line
            continue;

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
            output << '\n';  // in place of the .ELIF line
            continue;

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
            output << '\n';  // in place of the .ELSE line
            continue;

        } else if (directive_upper == ".ENDIF") {
            // .ENDIF directive
            if (cond_stack.empty()) {
                throw ParseError(".ENDIF without matching .IF", line_number);
            }

            cond_stack.pop_back();
            output << '\n';  // in place of the .ENDIF line
            continue;

        } else {
            // Regular line - output if in true branch
            const bool taken = cond_stack.empty() || cond_stack.back().inside_true_branch;
            output << (taken ? line : std::string()) << '\n';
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

/// Extract a specific section from a library file
/// Searches for .LIB section_name ... .ENDL blocks
static std::string extract_lib_section(
    const std::string& content,
    const std::string& section_name,
    std::vector<SourceLines::Line>& lines)
{
    const auto lines_of_content = std::exchange(lines, {});
    std::size_t number = 0;
    std::istringstream input(content);
    std::ostringstream output;
    std::string line;
    bool inside_section = false;
    bool found_section = false;

    while (std::getline(input, line)) {
        ++number;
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
            lines.push_back(lines_of_content.at(number - 1));
        }
    }

    if (!found_section) {
        throw std::runtime_error(
            fmt::format("Library section '{}' not found", section_name));
    }

    return output.str();
}

// The library sections being inserted, each a file and the upper-case name
// of its section ("" for a whole file). A section that is already being
// inserted would never end; another section of the same file is fine.
using LibraryChain = std::set<std::pair<std::filesystem::path, std::string>>;

/// Preprocess .LIB directives with optional section selection
static std::string preprocess_lib_sections(
    const std::string& content,
    const std::filesystem::path& base_path,
    LibraryChain& inserting,
    int depth,
    SourceLines& source)
{
    const auto lines_of_content = std::exchange(source.lines, {});
    // Depth limit: 10 levels max (ngspice-compatible)
    constexpr int MAX_LIB_DEPTH = 10;
    if (depth > MAX_LIB_DEPTH) {
        throw ParseError(fmt::format("Library include depth limit exceeded (max {})", MAX_LIB_DEPTH), 0);
    }

    std::istringstream input(content);
    std::ostringstream output;
    std::string line;
    int line_number = 0;

    while (std::getline(input, line)) {
        ++line_number;
        source.at = lines_of_content.at(static_cast<std::size_t>(line_number) - 1);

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
                                  lib_path.string(), e.code().message()),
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

                std::vector<SourceLines::Line> before;
                before.swap(source.lines);
                std::string file_content = read_netlist_file(lib_file, canonical_path, false, source);
                source.at = lines_of_content.at(static_cast<std::size_t>(line_number) - 1);

                // Extract section if specified
                if (!section_name.empty()) {
                    spdlog::debug("Loading library section '{}' from: {} (depth {})",
                                section_name, canonical_path.string(), depth);
                    try {
                        file_content = extract_lib_section(file_content, section_name, source.lines);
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
                    depth + 1,
                    source);
                inserting.erase(key);
                before.insert(before.end(), source.lines.begin(), source.lines.end());
                source.lines = std::move(before);

                // Output processed content
                output << processed_content;

                continue;  // Skip original .LIB directive
            }
        }

        // Regular line - output as-is
        output << line << '\n';
        source.lines.push_back(*source.at);
    }

    return output.str();
}

// The netlist in `input` with the files that it includes in place of the lines
// that name them, and with its continuation lines joined. `path` is that of the
// netlist, or empty for a text without a file, and `source` gets the files and
// the places of the lines; its `at` is that of an error that is no ParseError.
std::string whole_netlist(std::istream& input, const std::filesystem::path& path, bool with_includes,
                          SourceLines& source) {
    const auto folder = path.has_parent_path() ? path.parent_path() : std::filesystem::current_path();
    try {
        std::string text = read_netlist_file(input, path, true, source);
        if (with_includes) {
            std::set<std::filesystem::path> included;
            text = preprocess_includes(text, folder, included, 0, source);
        }
        LibraryChain inserting;
        text = preprocess_lib_sections(text, folder, inserting, 0, source);
        source.at.reset();
        return preprocess_continuations(text);
    } catch (const ParseError& error) {
        throw source.placed(error);
    }
}

} // namespace kirimaspice::parser

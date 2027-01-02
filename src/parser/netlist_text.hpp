// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/netlist_text.hpp
// The text of a netlist before its lines are read: comments, continuation
// lines, .INCLUDE and .LIB files, and the branches of .IF
#pragma once

#include "kirimaspice/parser/netlist_parser.hpp"

#include <fmt/format.h>

#include <filesystem>
#include <iosfwd>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kirimaspice::parser {

/// Where the lines of a text come from into which files are inserted
struct SourceLines {
    struct File {
        std::filesystem::path path;
        std::filesystem::path canonical;
        std::string bytes;  ///< as they were read
        std::string name;   ///< in messages: below the working directory if it is there; empty for the netlist
    };
    struct Line {
        std::size_t file;    ///< in `files`
        std::size_t number;  ///< from 1 on
    };
    std::vector<File> files;   ///< in the order in which they are read, each once
    std::vector<Line> lines;   ///< of the text, one after the other
    std::optional<Line> at;    ///< the line that is being read, for an error before the text is complete

    /// The index of a file that has been read
    std::size_t add(const std::filesystem::path& path, std::string bytes);

    /// The place of a line of the text, or nothing for a line that no file has
    std::optional<Line> place_of(std::size_t number) const;

    /// An error of the text with its line's own number and file. One that has them stays as it is.
    ParseError placed(const ParseError& error) const;
};

/// The number of a line in the text of a netlist with its included files. A
/// message that writes one out ("Line {}: ...") names the line as an editor
/// shows it: by its number in its own file and, for an included one, the file.
struct LineNumber {
    std::size_t value = 1;
    std::shared_ptr<const SourceLines> source;

    LineNumber& operator=(std::size_t number) {
        value = number;
        return *this;
    }
    operator std::size_t() const { return value; }
};
std::string to_string(const LineNumber& line);

std::string without_carriage_returns(std::string text);
std::string without_comments(std::string_view text, bool has_title);
std::string_view statement_of(std::string_view line);
std::string with_letter_for_micro(std::string_view line);
std::string whole_netlist(std::istream& input, const std::filesystem::path& path, bool with_includes,
                          SourceLines& source);
std::string preprocess_continuations(const std::string& content);
std::string values_without_marks(const std::string& content);
std::string braces_for_quotes(const std::string& content);
std::string functions_of_param_lines(const std::string& content);
std::string measures_written_out(const std::string& content);
std::string ac_parts_written_out(const std::string& content);
std::string name_nested_subcircuits(const std::string& content, std::map<std::string, std::string>& around);
std::string braces_for_parameter_names(const std::string& content, const std::map<std::string, Real>& global_params);
std::string preprocess_conditionals(
    const std::string& content,
    parser::ExpressionEvaluator& evaluator);
std::string write_out_like_cards(const std::string& content);
std::string evaluate_directive_values(
    const std::string& content,
    parser::ExpressionEvaluator& evaluator);

} // namespace kirimaspice::parser

template <>
struct fmt::formatter<kirimaspice::parser::LineNumber> : fmt::formatter<std::string> {
    auto format(const kirimaspice::parser::LineNumber& line, fmt::format_context& context) const {
        return fmt::formatter<std::string>::format(to_string(line), context);
    }
};

// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/netlist_text.hpp
// The text of a netlist before its lines are read: comments, continuation
// lines, .INCLUDE and .LIB files, and the branches of .IF
#pragma once

#include "kirimaspice/parser/netlist_parser.hpp"

#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kirimaspice::parser {

/// The library sections being inserted, each a file and the upper-case name
/// of its section ("" for a whole file). A section that is already being
/// inserted would never end; another section of the same file is fine.
using LibraryChain = std::set<std::pair<std::filesystem::path, std::string>>;

/// Where the lines of a text come from into which files are inserted, for the
/// command inspect
struct SourceLines {
    struct File {
        std::filesystem::path path;
        std::filesystem::path canonical;
        std::string bytes;  ///< as it stands on the disk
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
};

std::string without_carriage_returns(std::string text);
std::string without_comments(std::string_view text, bool has_title);
std::string_view statement_of(std::string_view line);
std::string with_letter_for_micro(std::string_view line);
std::string with_waveform_files(const std::string& content, const std::filesystem::path& dir,
                                SourceLines* source = nullptr);
std::string read_netlist_file(std::ifstream& file, const std::filesystem::path& path, bool has_title,
                              SourceLines* source = nullptr);
std::string preprocess_continuations(const std::string& content);
std::string braces_for_quotes(const std::string& content);
std::string functions_of_param_lines(const std::string& content);
std::string measures_written_out(const std::string& content);
std::string ac_parts_written_out(const std::string& content);
std::string braces_for_parameter_names(const std::string& content, const std::map<std::string, Real>& global_params);
std::string preprocess_includes(
    const std::string& content,
    const std::filesystem::path& base_path,
    std::set<std::filesystem::path>& included_files,
    int depth = 0,
    SourceLines* source = nullptr);
std::string preprocess_conditionals(
    const std::string& content,
    parser::ExpressionEvaluator& evaluator);
std::string write_out_like_cards(const std::string& content);
std::string evaluate_directive_values(
    const std::string& content,
    parser::ExpressionEvaluator& evaluator);
std::string preprocess_lib_sections(
    const std::string& content,
    const std::filesystem::path& base_path,
    LibraryChain& inserting,
    int depth = 0,
    SourceLines* source = nullptr);

} // namespace kirimaspice::parser

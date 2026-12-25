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
#include <set>
#include <string>
#include <string_view>
#include <utility>

namespace kirimaspice::parser {

/// The library sections being inserted, each a file and the upper-case name
/// of its section ("" for a whole file). A section that is already being
/// inserted would never end; another section of the same file is fine.
using LibraryChain = std::set<std::pair<std::filesystem::path, std::string>>;

std::string without_carriage_returns(std::string text);
std::string without_comments(std::string_view text, bool has_title);
std::string with_waveform_files(const std::string& content, const std::filesystem::path& dir);
std::string read_netlist_file(std::ifstream& file, const std::filesystem::path& dir, bool has_title);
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
    int depth = 0);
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
    int depth = 0);

} // namespace kirimaspice::parser

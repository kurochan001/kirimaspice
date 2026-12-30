// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Words and blocks shared by the reader and the command interpreter.
#pragma once

#include "control_commands.hpp"

namespace kirimaspice::parser {

// One of the words of set, unset and option
struct Setting {
    std::string name;
    std::optional<std::string> value;  // behind an =
    std::string text() const { return value ? name + "=" + *value : name; }
};

std::vector<std::string> expression_arguments(const std::vector<std::string>& tokens, std::size_t first);
std::optional<std::pair<std::string, bool>> take_output_file(std::string& line);
bool opens_control_block(ControlCommandType type);
int find_matching_block_end(
    const std::vector<ControlCommand>& commands,
    size_t opener,
    size_t limit,
    bool find_else);
std::vector<Setting> read_settings(const std::string& text);

} // namespace kirimaspice::parser

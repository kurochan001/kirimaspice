// Copyright (c) 2027 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/open_subcircuits.hpp
#pragma once

#include "kirimaspice/util/string_utils.hpp"

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kirimaspice::parser {

/// The .SUBCKT definitions around the lines of a text that are read one after
/// the other. One may stand in another (docs/spec/MODEL_LIBRARIES.md, rule 4).
class OpenSubcircuits {
public:
    /// Read a line: behind .SUBCKT its body begins, behind .ENDS that of the
    /// definition around it goes on
    void read(std::string_view line) {
        line = util::ltrim_view(line);
        if (!line.starts_with('.')) return;
        const auto [directive, rest] = first_word(line);
        if (util::equals_icase(directive, ".SUBCKT")) {
            names_.emplace_back(first_word(util::ltrim_view(rest)).first);
        } else if (util::equals_icase(directive, ".ENDS") && !names_.empty()) {
            names_.pop_back();
        }
    }

    bool inside() const { return !names_.empty(); }

    /// Their names as written, from the outside inwards
    const std::vector<std::string>& names() const { return names_; }

private:
    static std::pair<std::string_view, std::string_view> first_word(std::string_view text) {
        const auto end = std::min(text.find_first_of(" \t\v\f\r"), text.size());
        return {text.substr(0, end), text.substr(end)};
    }

    std::vector<std::string> names_;
};

}  // namespace kirimaspice::parser

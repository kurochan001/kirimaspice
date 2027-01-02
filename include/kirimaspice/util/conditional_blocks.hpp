// Copyright (c) 2027 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/util/conditional_blocks.hpp
#pragma once

#include "kirimaspice/util/ascii.hpp"
#include "kirimaspice/util/string_utils.hpp"

#include <fmt/format.h>

#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace kirimaspice::util {

/// A directive of an .IF block: its name in upper case, .IF, .ELIF, .ELSE or
/// .ENDIF, and the text after it with leading blanks removed
struct ConditionalDirective {
    std::string name;
    std::string condition;
};

/// The directive of an .IF block that a line (without its comment) holds, if
/// any. As in ngspice-47, the name ends at a blank or at the '(' of the
/// condition (.if(0)), and .ELSEIF is another spelling of .ELIF. .ELSE and
/// .ENDIF stand alone on their lines.
inline std::optional<ConditionalDirective> conditional_directive(std::string_view line) {
    line = trim_view(line);
    if (line.empty() || line[0] != '.') return std::nullopt;
    std::size_t end = 1;
    while (end < line.size() && is_alpha(line[end])) ++end;
    std::string name = to_upper_copy(line.substr(0, end));
    if (name == ".ELSEIF") name = ".ELIF";
    if (name != ".IF" && name != ".ELIF" && name != ".ELSE" && name != ".ENDIF") return std::nullopt;
    if (end < line.size() && line[end] != ' ' && line[end] != '\t' && line[end] != '(') return std::nullopt;
    std::string rest(ltrim_view(line.substr(end)));
    if ((name == ".ELSE" || name == ".ENDIF") && !rest.empty()) return std::nullopt;
    return ConditionalDirective{std::move(name), std::move(rest)};
}

/// The .IF blocks around the lines of a text that are read one after the
/// other, and which of their branches are taken
class ConditionalBlocks {
public:
    /// The value of a condition
    using Evaluate = std::function<double(const std::string& condition)>;

    /// Whether the line behind the directives read so far is taken
    bool taken() const { return blocks_.empty() || blocks_.back().taken; }

    std::size_t depth() const { return blocks_.size(); }

    /// Read a directive. A condition in a branch that is not taken, or behind
    /// a branch that was, is not evaluated.
    /// @throws std::runtime_error for a directive that does not fit, and for a
    ///         condition without a value
    void read(const ConditionalDirective& directive, const Evaluate& evaluate) {
        const auto& [name, condition] = directive;
        if (name == ".IF") {
            const bool holds = value_of(directive, taken(), evaluate);
            blocks_.push_back({.around = taken(), .met = holds, .taken = holds});
            return;
        }
        if (blocks_.empty()) throw std::runtime_error(name + " without matching .IF");
        Block& block = blocks_.back();
        if (name == ".ENDIF") {
            blocks_.pop_back();
        } else if (name == ".ELIF") {
            if (block.last) throw std::runtime_error(".ELIF after .ELSE");
            block.taken = value_of(directive, block.around && !block.met, evaluate);
            block.met = block.met || block.taken;
        } else {
            if (block.last) throw std::runtime_error("Multiple .ELSE in same conditional block");
            block.last = true;
            block.taken = block.around && !block.met;
        }
    }

private:
    struct Block {
        bool around;  ///< whether the lines around the block are taken
        bool met;     ///< whether a condition of the block was met
        bool taken;
        bool last = false;  ///< in the branch of .ELSE
    };

    static bool value_of(const ConditionalDirective& directive, bool counts, const Evaluate& evaluate) {
        if (directive.condition.empty()) throw std::runtime_error(directive.name + " directive missing condition");
        if (!counts) return false;
        try {
            return evaluate(directive.condition) != 0.0;
        } catch (const std::exception& e) {
            throw std::runtime_error(
                fmt::format("Failed to evaluate {} condition '{}': {}", directive.name, directive.condition, e.what()));
        }
    }

    std::vector<Block> blocks_;
};

}  // namespace kirimaspice::util

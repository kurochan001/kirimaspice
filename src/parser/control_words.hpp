// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/control_words.hpp
//
// The variables of set and foreach in a .CONTROL block, and the references to
// them in its commands: $x, $v[2], $#v and $?x.
#pragma once

#include "kirimaspice/core/types.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kirimaspice::parser {

/// The words of a command: those of util::split_netlist_tokens, but that a
/// reference in braces belongs to the word around it: let v{$run} = {$dt}.v(b)
std::vector<std::string> command_words(std::string_view line);

/// The value of a variable of set: one word, or a list, ( 1k 2k "5 k" )
class ControlWords {
public:
    /// What stands behind the = of a set, or TRUE for a variable without one.
    /// As in ngspice-47 (run 2026-12-27) a number has its value, 2k is 2000,
    /// but here with all its digits.
    static ControlWords read(const std::optional<std::string>& text);

    /// One word as it is written
    explicit ControlWords(std::string word) : words_{{std::move(word), std::nullopt}} {}

    /// A list of words as they are written
    explicit ControlWords(const std::vector<std::string>& words);

    bool is_list() const { return list_; }
    std::size_t size() const { return words_.size(); }

    /// The words with one blank between them. `message`: a number has 6 digits
    std::string text(bool message) const;

    /// Those that an index names: 2, 2-3, 2- or -3, from 1 on
    /// @throws std::runtime_error when the index is none of these, or no word is there
    ControlWords at(const std::string& index) const;

private:
    struct Word {
        std::string text;
        std::optional<Real> number;
    };
    ControlWords() = default;
    std::vector<Word> words_;
    bool list_ = false;
};

/// A reference in the text of a command
struct WordReference {
    enum class Kind {
        WORD,    ///< $x
        NUMBER,  ///< $&x, of let or meas
        COUNT,   ///< $#x
        KNOWN    ///< $?x
    };
    Kind kind;
    std::string name;
    std::size_t begin, end;            ///< its place, without an index
    std::optional<std::string> index;  ///< what stands in the brackets behind it
    std::size_t index_end;             ///< behind these

    /// The one at a $, or nothing when no name stands there
    static std::optional<WordReference> at(const std::string& text, std::size_t dollar);

    /// Its place with the braces around it: {$x}
    std::pair<std::size_t, std::size_t> place(const std::string& text, bool with_index) const;
};

}  // namespace kirimaspice::parser

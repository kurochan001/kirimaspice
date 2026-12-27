// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/control_words.cpp
#include "control_words.hpp"

#include "kirimaspice/util/string_utils.hpp"
#include "kirimaspice/util/units.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <stdexcept>

namespace kirimaspice::parser {

namespace {

bool is_blank(char c) { return std::isspace(static_cast<unsigned char>(c)); }
bool in_name(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.'; }

/// The place of the bracket that closes the one at `open`, or npos
std::size_t closing_bracket(std::string_view text, std::size_t open) {
    int depth = 0;
    for (std::size_t k = open; k < text.size(); ++k) {
        depth += (text[k] == '[') - (text[k] == ']');
        if (depth == 0) return k;
    }
    return std::string_view::npos;
}

/// Behind the reference in braces that begins at `brace`, or 0 without one
std::size_t end_of_braced_reference(std::string_view text, std::size_t brace) {
    std::size_t k = brace + 1;
    if (k >= text.size() || text[k] != '$') return 0;
    if (++k < text.size() && std::string_view("&#?").contains(text[k])) ++k;
    const std::size_t name = k;
    while (k < text.size() && in_name(text[k])) ++k;
    if (k == name) return 0;
    if (k < text.size() && text[k] == '[') {
        k = closing_bracket(text, k);
        if (k == std::string_view::npos) return 0;
        ++k;
    }
    return k < text.size() && text[k] == '}' ? k + 1 : 0;
}

/// 2k, -1.5u or 5V, but not 2N2222 and 4k7: these stay as they are written
std::optional<Real> number_of(const std::string& word) {
    Real value = 0.0;
    const char* end = word.data() + word.size();
    const char* begin = word.data() + (word.starts_with('+') ? 1 : 0);
    const auto digits = std::from_chars(begin, end, value);
    if (digits.ec != std::errc() || !std::all_of(digits.ptr, end, [](unsigned char c) { return std::isalpha(c); })) return std::nullopt;
    if (std::isalpha(static_cast<unsigned char>(*(*begin == '-' ? begin + 1 : begin)))) return std::nullopt;  // inf and nan
    try {
        return util::parse_value_with_unit(word);
    } catch (const std::runtime_error&) {
        return std::nullopt;
    }
}

}  // namespace

std::vector<std::string> command_words(std::string_view line) {
    // The braces of references, and blanks in their brackets, are no ends of words
    constexpr std::string_view kEnds = "{} \t", kMasks = "\x01\x02\x03\x04";
    std::string masked(line);
    for (std::size_t k = 0; k < masked.size(); ++k) {
        const std::size_t end = masked[k] == '{' ? end_of_braced_reference(masked, k) : 0;
        for (; k < end; ++k) {
            if (const auto place = kEnds.find(masked[k]); place != std::string_view::npos) masked[k] = kMasks[place];
        }
        if (end > 0) --k;
    }
    auto words = util::split_netlist_tokens(masked);
    for (auto& word : words) {
        for (char& c : word) {
            if (const auto place = kMasks.find(c); place != std::string_view::npos) c = kEnds[place];
        }
    }
    return words;
}

ControlWords::ControlWords(const std::vector<std::string>& words) : list_(true) {
    for (const auto& word : words) words_.push_back({word, std::nullopt});
}

ControlWords ControlWords::read(const std::optional<std::string>& given) {
    if (!given) return ControlWords("TRUE");
    std::string text = util::trim_copy(*given);
    ControlWords value;
    value.list_ = text.size() > 1 && text.front() == '(' && text.back() == ')';
    if (value.list_) text = text.substr(1, text.size() - 2);
    for (std::size_t at = 0; at < text.size();) {
        if (is_blank(text[at])) {
            ++at;
            continue;
        }
        const bool quoted = (text[at] == '"' || text[at] == '\'') && text.find(text[at], at + 1) != std::string::npos;
        const auto end = quoted ? text.find(text[at], at + 1) : std::min(text.find_first_of(" \t", at), text.size());
        const std::string word = quoted ? text.substr(at + 1, end - at - 1) : text.substr(at, end - at);
        value.words_.push_back({word, quoted ? std::nullopt : number_of(word)});
        at = quoted ? end + 1 : end;
    }
    if (!value.list_ && value.words_.empty()) value.words_.push_back({"", std::nullopt});
    return value;
}

std::string ControlWords::text(bool message) const {
    std::string all;
    for (const auto& word : words_) {
        if (&word != &words_.front()) all += ' ';
        all += word.number ? (message ? fmt::format("{:g}", *word.number) : fmt::format("{}", *word.number)) : word.text;
    }
    return all;
}

ControlWords ControlWords::at(const std::string& index) const {
    const auto dash = index.find('-');
    const auto place = [&](std::string text, std::size_t otherwise) {
        util::trim_inplace(text);
        if (text.empty() && dash != std::string::npos) return otherwise;
        std::size_t k = 0;
        const auto read = std::from_chars(text.data(), text.data() + text.size(), k);
        if (read.ec != std::errc() || read.ptr != text.data() + text.size()) {
            throw std::runtime_error("the words of a list have the numbers 2, 2-3, 2- or -3");
        }
        return k;
    };
    const auto first = place(index.substr(0, dash), 1);
    const auto last = std::min(dash == std::string::npos ? first : place(index.substr(dash + 1), words_.size()), words_.size());
    if (first < 1 || first > last) {
        throw std::runtime_error(fmt::format("the list has {} word{}, from 1 on", words_.size(), words_.size() == 1 ? "" : "s"));
    }
    ControlWords some;
    some.list_ = dash != std::string::npos;
    some.words_.assign(words_.begin() + static_cast<std::ptrdiff_t>(first - 1), words_.begin() + static_cast<std::ptrdiff_t>(last));
    return some;
}

std::optional<WordReference> WordReference::at(const std::string& text, std::size_t dollar) {
    std::size_t begin = dollar + 1;
    const char mark = begin < text.size() ? text[begin] : '\0';
    const Kind kind = mark == '&' ? Kind::NUMBER : mark == '#' ? Kind::COUNT : mark == '?' ? Kind::KNOWN : Kind::WORD;
    if (kind != Kind::WORD) ++begin;
    std::size_t end = begin;
    // $&v1#input_impedance is a result of tf
    while (end < text.size() && (in_name(text[end]) || (kind == Kind::NUMBER && end > begin && text[end] == '#'))) ++end;
    if (end == begin) return std::nullopt;
    WordReference reference{kind, text.substr(begin, end - begin), dollar, end, std::nullopt, end};
    if (kind == Kind::WORD && end < text.size() && text[end] == '[') {
        if (const auto close = closing_bracket(text, end); close != std::string::npos) {
            reference.index = text.substr(end + 1, close - end - 1);
            reference.index_end = close + 1;
        }
    }
    return reference;
}

std::pair<std::size_t, std::size_t> WordReference::place(const std::string& text, bool with_index) const {
    const auto last = with_index ? index_end : end;
    const bool braces = begin > 0 && text[begin - 1] == '{' && last < text.size() && text[last] == '}';
    return braces ? std::pair{begin - 1, last + 1} : std::pair{begin, last};
}

}  // namespace kirimaspice::parser

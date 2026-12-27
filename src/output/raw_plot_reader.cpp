// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/output/raw_plot_reader.cpp
#include "kirimaspice/output/raw_plot_reader.hpp"
#include "kirimaspice/util/string_utils.hpp"

#include <bit>
#include <charconv>
#include <cstring>
#include <filesystem>
#include <fmt/format.h>
#include <fstream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string_view>

namespace kirimaspice::output {

namespace {

/// The text of a file, from which lines, words and bytes are taken
class Source {
public:
    explicit Source(std::string text) : text_(std::move(text)) {}

    bool at_end() const { return place_ == text_.size(); }
    std::size_t bytes_left() const { return text_.size() - place_; }

    std::string_view line() {
        const auto end = std::min(text_.find('\n', place_), text_.size());
        std::string_view line = std::string_view(text_).substr(place_, end - place_);
        place_ = std::min(end + 1, text_.size());
        if (line.ends_with('\r')) line.remove_suffix(1);
        return line;
    }

    /// Up to the next blank
    std::string_view word() {
        place_ = std::min(text_.find_first_not_of(kBlanks, place_), text_.size());
        const auto end = std::min(text_.find_first_of(kBlanks, place_), text_.size());
        const auto word = std::string_view(text_).substr(place_, end - place_);
        place_ = end;
        return word;
    }

    void skip_blanks() { place_ = std::min(text_.find_first_not_of(kBlanks, place_), text_.size()); }

    Real number_of_bytes() {
        static_assert(sizeof(Real) == 8 && std::endian::native == std::endian::little);
        if (bytes_left() < sizeof(Real)) throw std::runtime_error("it ends within its values");
        Real value = 0.0;
        std::memcpy(&value, text_.data() + place_, sizeof(Real));
        place_ += sizeof(Real);
        return value;
    }

private:
    static constexpr const char* kBlanks = " \t\r\n";
    std::string text_;
    std::size_t place_ = 0;
};

template <class Number>
Number number(std::string_view word) {
    Number value{};
    const auto [end, error] = std::from_chars(word.data(), word.data() + word.size(), value);
    // 1e-400, too small for a double, is 0
    const bool small = error == std::errc::result_out_of_range && word.find_first_of("eE") + 1 == word.find('-', 1);
    if (end != word.data() + word.size() || word.empty() || (error != std::errc() && !small)) {
        throw std::runtime_error(fmt::format("{} is no number", word.empty() ? "its end" : "\"" + std::string(word.substr(0, 40)) + "\""));
    }
    return value;
}

/// "1.5" or "1.5,-0.5"
Complex complex_number(std::string_view word) {
    const auto comma = word.find(',');
    if (comma == std::string_view::npos) return number<Real>(word);
    return {number<Real>(word.substr(0, comma)), number<Real>(word.substr(comma + 1))};
}

RawPlot read_plot(Source& source) {
    RawPlot plot;
    std::optional<std::size_t> count, points;
    std::size_t bytes = 0;
    while (true) {
        if (source.at_end()) throw std::runtime_error("it has no values");
        const auto line = source.line();
        const auto colon = line.find(':');
        if (util::trim_copy(std::string(line)).empty()) continue;
        if (colon == std::string_view::npos) throw std::runtime_error("it is no raw file of SPICE3");
        const auto field = util::to_lower_copy(std::string(line.substr(0, colon)));
        auto value = util::trim_copy(std::string(line.substr(colon + 1)));
        if (field == "title") {
            plot.title = value;
        } else if (field == "plotname") {
            plot.name = value;
        } else if (field == "flags") {
            const auto flags = util::split_netlist_line(util::to_lower_copy(value));
            for (const auto& flag : flags) {
                if (flag == "complex") plot.complex = true;
                else if (flag != "real" && flag != "padded") throw std::runtime_error(fmt::format("its flag {} is not supported", flag));
            }
        } else if (field == "no. variables") {
            count = number<std::size_t>(value);
        } else if (field == "no. points") {
            points = number<std::size_t>(value);
        } else if (field == "variables") {
            if (!count) throw std::runtime_error("it does not say how many variables it has");
            // The first one may stand on this line, and behind the quantity more words
            while (plot.variables.size() < *count) {
                if (value.empty()) {
                    if (source.at_end()) throw std::runtime_error("it ends within its variables");
                    value = util::trim_copy(std::string(source.line()));
                }
                const auto words = util::split_netlist_line(value);
                if (words.size() < 3) throw std::runtime_error(fmt::format("\"{}\" is no variable", value.substr(0, 40)));
                plot.variables.push_back({words[1], util::to_lower_copy(words[2]), {}});
                value.clear();
            }
        } else if (field == "values" || field == "binary") {
            if (plot.variables.empty() || !points || *points == 0) throw std::runtime_error("it has no values");
            // Before memory is taken for them: a byte for each digit and each blank
            bytes = field == "binary" ? (plot.complex ? 16 : 8) : 2;
            if (*points > source.bytes_left() / bytes / plot.variables.size()) throw std::runtime_error("it ends within its values");
            for (auto& variable : plot.variables) variable.values.reserve(*points);
            for (std::size_t point = 0; point < *points; ++point) {
                if (field == "values") number<std::size_t>(source.word());
                for (auto& variable : plot.variables) {
                    if (field == "values") {
                        variable.values.push_back(complex_number(source.word()));
                    } else {
                        const Real real = source.number_of_bytes();
                        variable.values.emplace_back(real, plot.complex ? source.number_of_bytes() : 0.0);
                    }
                }
            }
            if (field == "values") source.skip_blanks();
            return plot;
        }
        // Date, Command, Option and such have no part in the results
    }
}

}  // namespace

bool RawPlot::has_scale() const {
    if (variables.empty()) return false;
    const auto& first = variables.front();
    const auto name = util::to_lower_copy(first.name);
    return points() > 1 || first.quantity == "time" || first.quantity == "frequency" || name.ends_with("-sweep") || name.ends_with("-sweep)");
}

std::vector<RawPlot> read_raw_plots(const std::string& path) {
    std::error_code error;
    if (!std::filesystem::exists(path, error)) throw std::runtime_error("there is no such file");
    if (!std::filesystem::is_regular_file(path, error)) throw std::runtime_error("it is no regular file");
    std::ifstream file(path, std::ios::binary);
    if (!file.is_open()) throw std::runtime_error("it cannot be opened");
    Source source(std::string(std::istreambuf_iterator<char>(file), {}));
    std::vector<RawPlot> plots;
    do {
        plots.push_back(read_plot(source));
    } while (!source.at_end());
    return plots;
}

}  // namespace kirimaspice::output

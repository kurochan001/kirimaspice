// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/control_results.cpp
#include "control_results.hpp"

#include "control_functions.hpp"

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/measure/analysis_measures.hpp"
#include "kirimaspice/solvers/output_signal.hpp"
#include "kirimaspice/util/expression_names.hpp"
#include "kirimaspice/util/expression_operators.hpp"
#include "kirimaspice/util/quiet_log.hpp"
#include "kirimaspice/util/string_utils.hpp"

#include <fmt/ranges.h>  // fmt::join
#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <iterator>
#include <limits>
#include <map>
#include <numbers>
#include <numeric>
#include <set>
#include <span>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <utility>

namespace kirimaspice::parser {

namespace {

using OperatingPoint = solvers::RequestedAnalysis::OperatingPoint;

template <class... Cases>
struct Overloaded : Cases... {
    using Cases::operator()...;
};

/// The place of the bracket that closes the one at `open`
std::size_t closing(const std::string& text, std::size_t open) {
    int depth = 0;
    for (std::size_t i = open; i < text.size(); ++i) {
        depth += std::string_view("([{").contains(text[i]) ? 1 : std::string_view(")]}").contains(text[i]) ? -1 : 0;
        if (depth == 0) return i;
    }
    throw std::runtime_error(fmt::format("{} has no closing bracket", text));
}

std::string without_outer_parentheses(std::string text) {
    for (util::trim_inplace(text); text.starts_with('(') && closing(text, 0) == text.size() - 1; util::trim_inplace(text)) {
        text = text.substr(1, text.size() - 2);
    }
    return text;
}

bool begins_name(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_'; }
bool in_name(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.' || c == '#'; }

/// Whether a word is an operator, as in x gt (y), and no function or value
bool is_operator(const std::string& name) {
    static constexpr std::array kWords = {"gt", "lt", "ge", "le", "eq", "ne", "and", "or", "not", "nand", "nor", "xor", "xnor"};
    return std::ranges::any_of(kWords, [&](const char* word) { return util::equals_icase(name, word); });
}

/// The parts of an expression, in their order
struct Part {
    enum class Kind { NUMBER, NAME, FUNCTION, SIGNAL, GROUP, POINT, OTHER };
    Kind kind;
    std::string text;       ///< as written; of FUNCTION its name
    std::string inside{};   ///< the brackets of FUNCTION, GROUP and POINT
    std::string plot{};     ///< dc1 of the SIGNAL dc1.v(b), whose text is v(b)
};

std::vector<Part> parts_of(const std::string& text) {
    using enum Part::Kind;
    std::vector<Part> parts;
    for (std::size_t i = 0; i < text.size();) {
        const char c = text[i];
        std::size_t end = i + 1;
        if (c == '(' || c == '[') {
            end = closing(text, i);
            parts.push_back({c == '(' ? GROUP : POINT, text.substr(i, end + 1 - i), text.substr(i + 1, end - i - 1)});
            i = end + 1;
        } else if (c == '@') {
            // The value of a device, @m1[gm]
            const auto open = text.find('[', i);
            if (open == std::string::npos) throw std::runtime_error(fmt::format("{} has no closing bracket", text.substr(i) + "["));
            end = closing(text, open) + 1;
            parts.push_back({SIGNAL, text.substr(i, end - i), ""});
            i = end;
        } else if (begins_name(c)) {
            while (end < text.size() && in_name(text[end])) ++end;
            // m1:vto of sens, but not in x>1?a:b
            if (end + 1 < text.size() && text[end] == ':' && begins_name(text[end + 1]) && !text.contains('?')) {
                for (++end; end < text.size() && in_name(text[end]);) ++end;
            }
            const std::string name = text.substr(i, end - i);
            const auto open = std::min(text.find_first_not_of(" \t", end), text.size());
            if (open == text.size() || text[open] != '(') {
                parts.push_back({NAME, name, ""});
                i = end;
                continue;
            }
            if (is_operator(name)) {
                parts.push_back({OTHER, name, ""});
                i = end;
                continue;
            }
            const auto close = closing(text, open);
            // v(a,b), idb(r1), par('v(a)*2'), dc1.v(b)
            const auto dot = name.rfind('.');
            const std::string head = name.substr(dot == std::string::npos ? 0 : dot + 1);
            if (util::names_signal(name, std::string_view(text).substr(open + 1, close - open - 1))) {
                parts.push_back({SIGNAL, head + text.substr(open, close + 1 - open), "",
                                 dot == std::string::npos ? "" : name.substr(0, dot)});
            } else {
                parts.push_back({FUNCTION, name, text.substr(open + 1, close - open - 1)});
            }
            i = close + 1;
        } else if (std::isdigit(static_cast<unsigned char>(c)) || c == '.') {
            while (end < text.size() && (in_name(text[end]) || (std::string_view("+-").contains(text[end]) &&
                                                                std::string_view("eE").contains(text[end - 1])))) ++end;
            parts.push_back({NUMBER, text.substr(i, end - i), ""});
            i = end;
        } else {
            parts.push_back({OTHER, std::string(1, c), ""});
            ++i;
        }
    }
    return parts;
}

/// The value apart from what stands beside it: 0.5 before gt is no 0.5g
std::string literal(Real value) {
    const auto text = fmt::format("{}", value);
    return text.starts_with('-') ? " (" + text + ") " : " " + text + " ";
}

/// An operand of an expression, or what stands between two
struct Item {
    std::string text;                                  ///< for the evaluator, with numbers and names of waveforms
    std::string written;                               ///< as the command has it, for messages
    bool operand = false;
    std::optional<CommandValue> number{};              ///< that the text gives
    std::shared_ptr<const ComputedWaveform> waveform{};  ///< that the text names
    std::size_t points = 0;                            ///< of the waveforms in the text; 0 for a number
    std::string plot{};                                ///< that these belong to; none for rows, vector(5)
    std::shared_ptr<const WaveformScale> scale{};      ///< when the points are not those of the plot

    bool complex() const { return number ? number->complex : waveform && waveform->complex; }
};

/// For a place that takes real numbers. `where`: " in AC" for a waveform there
[[noreturn]] void refuse_complex(const std::string& written, const char* where) {
    if (util::equals_icase(written, "i")) {
        throw std::runtime_error("i is the imaginary unit, as no variable and no parameter has this name");
    }
    const auto open = written.find('(');
    const std::string kind = util::to_upper_copy(written.substr(0, open));
    std::string parts;
    if ((kind == "V" || kind == "I") && written.find_first_of("+-*/^") == std::string::npos) {
        for (const char* part : {"m", "db", "p", "r", "i"}) {
            parts += fmt::format("{}{}{}{}", parts.empty() ? "" : ", ", written[0], part, written.substr(1));
        }
    } else {
        parts = fmt::format("mag({0}), db({0}), ph({0}), real({0}), imag({0})", written);
    }
    throw std::runtime_error(fmt::format("{} is a complex number{}: name a part of it, {}", written, where, parts));
}

/// Where the first comma stands outside inner brackets, or npos
std::size_t first_comma(const std::string& text) {
    int depth = 0;
    for (std::size_t k = 0; k < text.size(); ++k) {
        depth += (text[k] == '(' || text[k] == '[') - (text[k] == ')' || text[k] == ']');
        if (text[k] == ',' && depth == 0) return k;
    }
    return std::string::npos;
}
bool has_comma(const std::string& text) { return first_comma(text) != std::string::npos; }

/// Functions of this file, in lower case, with one argument
enum class WaveformFunction { LENGTH, MEAN, RUNNING_MEAN, NORMALIZED, LARGEST, SMALLEST, DEVIATION, INTEGRAL, SLOPE, CONTINUOUS_PHASE,
                              GROUP_DELAY, MAGNITUDE, DECIBEL, PHASE, REAL_PART, IMAGINARY_PART, TIMES_I, CONJUGATE };
std::optional<WaveformFunction> waveform_function(const std::string& name) {
    using enum WaveformFunction;
    static const std::map<std::string, WaveformFunction> kFunctions = {
        {"length", LENGTH}, {"mean", MEAN}, {"avg", RUNNING_MEAN}, {"norm", NORMALIZED}, {"vecmax", LARGEST}, {"maximum", LARGEST}, {"vecmin", SMALLEST},
        {"minimum", SMALLEST}, {"stddev", DEVIATION}, {"integ", INTEGRAL}, {"deriv", SLOPE}, {"cph", CONTINUOUS_PHASE},
        {"cphase", CONTINUOUS_PHASE}, {"group_delay", GROUP_DELAY}, {"mag", MAGNITUDE}, {"magnitude", MAGNITUDE}, {"db", DECIBEL}, {"ph", PHASE},
        {"phase", PHASE}, {"real", REAL_PART}, {"re", REAL_PART}, {"imag", IMAGINARY_PART}, {"im", IMAGINARY_PART},
        {"j", TIMES_I}, {"conj", CONJUGATE}};
    const auto found = kFunctions.find(util::to_lower_copy(name));
    return found == kFunctions.end() ? std::nullopt : std::optional(found->second);
}

/// The rows of numbers: vector(3) is 0 1 2, and unitvec(3) is 1 1 1
bool is_row_function(const std::string& name) { return util::equals_icase(name, "vector") || util::equals_icase(name, "unitvec"); }

/// Whether the brackets behind an operand name several points: [2,4], or by the scale [[1u,2u]]
bool is_range_of_scale(const Part& index) {
    const std::string inside = util::trim_copy(index.inside);
    return inside.starts_with('[') && closing(inside, 0) == inside.size() - 1;
}
bool is_range(const Part& index) { return has_comma(index.inside) || is_range_of_scale(index); }

/// Functions of ngspice that are not here, for the message
bool is_unknown_waveform_function(const std::string& name) {
    static constexpr std::array kNames = {"unwrap", "cvector", "vecd", "fft", "ifft",
                                          "sortorder", "m3avg", "mtimeavg"};
    return std::ranges::any_of(kNames, [&](const char* known) { return util::equals_icase(name, known); });
}

/// One expression and those inside it
class Evaluation {
public:
    explicit Evaluation(const ExpressionSources& sources) : sources_(sources) {}

    /// Its value: a number, or a waveform
    Item value_of(const std::string& expression) { return value_of(items_of(expression), util::trim_copy(expression)); }

private:
    const ExpressionSources& sources_;
    ComputedWaveforms waveforms_;  // that the texts name

    Item number_item(const CommandValue& value, const std::string& written) const {
        return {literal(value.value.real()), written, true, value};
    }
    /// @param plot that has its points, unless it has a scale of its own
    Item waveform_item(std::shared_ptr<const ComputedWaveform> waveform, const std::string& plot, const std::string& written) {
        waveforms_.push_back(waveform);
        const auto points = waveform->values.size();
        const auto scale = waveform->scale;
        return {solvers::computed_waveform_name(waveforms_.size() - 1), written, true, {}, std::move(waveform), points,
                scale ? scale->plot : plot, scale};
    }
    /// The values at the points of `like`
    Item waveform_item(std::vector<Complex> values, bool complex, const Item& like, const std::string& written) {
        return waveform_item(std::make_shared<ComputedWaveform>(ComputedWaveform{written, std::move(values), complex, like.scale}),
                             like.plot, written);
    }

    /// A signal or the scale of a plot. Those of the current plot stay in the
    /// text but where they come as waveforms (PlotResult::gives_waveforms).
    Item signal(const std::string& text, const std::string& plot) {
        const auto& result = plot.empty() ? sources_.result() : sources_.plot(plot);
        const std::string written = plot.empty() ? text : plot + "." + text;
        if (plot.empty() && !result.gives_waveforms() && result.points() > 1) return {text, written, true, {}, {}, result.points(), result.plot()};
        auto values = result.values(text, 0, result.points());
        if (solvers::ac_part_of(text.substr(0, text.find('('))) == "p") {
            for (auto& value : values.values) value *= sources_.functions->radian();
        }
        if (result.points() == 1) return number_item({values.values.front(), values.complex}, written);
        values.title = written;
        return waveform_item(std::make_shared<ComputedWaveform>(std::move(values)), result.plot(), written);
    }

    /// A plot, or null when it has no results: const, one of setplot new, and one
    /// that destroy has taken away
    static const PlotResult* results_or_null(const std::function<const PlotResult&()>& plot) {
        try {
            return &plot();
        } catch (const std::runtime_error&) {
            return nullptr;
        }
    }

    /// The number of points, and the plot, of an expression with two operands.
    /// Of two plots it is the current one, whose signals the text may name, when
    /// that has these points, and else the first: its scale has a value for each.
    /// A row, vector(5), takes the scale of the other.
    void join(Item& all, const Item& more) const {
        if (!more.points) return;
        if (all.points && all.points != more.points) {
            throw std::runtime_error(fmt::format("{} has {} points and {} has {}", all.written, all.points, more.written, more.points));
        }
        if (!all.points || (all.plot.empty() && !more.plot.empty())) {
            all.plot = more.plot;
            all.scale = more.scale;
        } else if (const auto* current = !more.plot.empty() && all.plot != more.plot ? results_or_null(sources_.result) : nullptr;
                   current && current->points() == all.points) {
            all.plot = current->plot();
            if (all.scale && all.scale->whole) all.scale = nullptr;  // these are the points of that plot now
        }
        if (!all.points) all.written = more.written;
        all.points = more.points;
    }

    /// One operand of all the items: their text
    Item joined(const std::vector<Item>& items, const std::string& written) const {
        for (std::size_t k = 1; k < items.size(); ++k) {
            const auto &left = items[k - 1], &right = items[k];
            const bool taken = left.number || right.number || left.waveform || right.waveform;
            if (left.operand && right.operand && taken) {
                throw std::runtime_error(fmt::format("no operator stands between {} and {}", left.written, right.written));
            }
        }
        Item all;
        for (const auto& item : items) {
            if (item.number && !(std::isfinite(item.number->value.real()) && std::isfinite(item.number->value.imag()))) {
                throw std::runtime_error(fmt::format("{} is not a finite number", item.written));
            }
            all.text += item.text;
            join(all, item);
        }
        all.written = written;
        all.operand = true;
        return all;
    }

    /// The values of an operand of real numbers at `count` points
    std::vector<Complex> values_at(const Item& item, std::size_t first, std::size_t count) const {
        const std::string text = control_comparisons(item.text);
        const auto of_waveforms = [&](const circuit::CircuitGraph& circuit, const SimulationConfig& config) {
            solvers::WaveformExpression expression(text, circuit, config.global_params, config.global_funcs, waveforms_);
            std::vector<Complex> values;
            for (std::size_t k = first; k < first + count; ++k) values.emplace_back(expression.value_of_waveforms(k));
            return values;
        };
        const auto* result = item.plot.empty() ? nullptr
                           : results_or_null([&]() -> const PlotResult& { return sources_.plot(item.plot); });
        if (!result) {
            const auto [circuit, config] = sources_.netlist();
            return of_waveforms(circuit, config);
        }
        // Signals of the plot may stand in the text
        if (!result->gives_waveforms() && result->points() == item.points) return result->values(text, first, count, waveforms_).values;
        return of_waveforms(*result->netlist().circuit, *result->netlist().config);
    }

    Item value_of(const std::vector<Item>& items, const std::string& written) {
        if (items.size() == 1 && (items.front().number || items.front().waveform)) return items.front();
        const Item all = joined(items, written);
        if (std::ranges::any_of(items, &Item::complex)) return Arithmetic(*this, items, written).value();
        if (!all.points) return number_item({sources_.evaluate(all.text)}, written);
        return waveform_item(values_at(all, 0, all.points), false, all, written);
    }

    /// + - * / ^ of complex numbers and waveforms, in the order that the
    /// expressions of real numbers have: -a^2 is -(a^2). Powers in a row have
    /// their brackets here.
    class Arithmetic {
    public:
        Arithmetic(Evaluation& all, const std::vector<Item>& items, const std::string& written)
            : all_(all), written_(written) {
            // Blanks have gone into the texts
            for (const auto& item : items) items_.push_back(&item);
        }
        Item value() {
            const Operand sum = read_sum();
            if (next_ < items_.size()) stop();
            if (!sum.points) return all_.number_item({sum.values.front(), true}, written_);
            return all_.waveform_item(sum.values, true, sum, written_);
        }

    private:
        struct Operand : Item {
            std::vector<Complex> values;
        };
        Evaluation& all_;
        const std::string& written_;
        std::vector<const Item*> items_;
        std::size_t next_ = 0;

        [[noreturn]] void stop() const {
            const std::string at = next_ < items_.size() ? util::trim_copy(items_[next_]->text) : "the end";
            // x > 1 of a number, which has no order
            const auto number = std::ranges::find_if(items_, [](const Item* item) { return item->number && item->number->complex; });
            if (number != items_.end() && (is_operator(at) || std::string_view("<>=!&|?").contains(at.front()))) {
                refuse_complex((*number)->written, "");
            }
            throw std::runtime_error(fmt::format("complex numbers are computed with + - * / ^ and functions, and here stands {}", at));
        }
        /// The operator that comes next, one of `kinds`, or 0
        char take(std::string_view kinds) {
            if (next_ == items_.size() || items_[next_]->operand) return '\0';
            const std::string text = util::trim_copy(items_[next_]->text);
            if (text.size() != 1 || !kinds.contains(text.front())) return '\0';
            ++next_;
            return text.front();
        }
        Operand combined(const Operand& a, const Operand& b, char sign) const {
            Operand out;
            out.points = a.points;
            out.plot = a.plot;
            out.scale = a.scale;
            out.written = a.written;
            all_.join(out, b);
            out.written = written_;
            const auto count = std::max(a.values.size(), b.values.size());
            for (std::size_t k = 0; k < count; ++k) {
                const Complex x = a.values[a.values.size() == 1 ? 0 : k], y = b.values[b.values.size() == 1 ? 0 : k];
                out.values.push_back(sign == '+' ? x + y : sign == '-' ? x - y : sign == '*' ? x * y : sign == '/' ? x / y
                                                                                                                  : power(x, y));
            }
            return out;
        }
        static Complex power(const Complex& x, const Complex& y) {
            // Whole powers without the rounding of the logarithm
            if (y.imag() == 0.0 && y.real() == std::trunc(y.real()) && std::abs(y.real()) <= 64.0) {
                Complex product = 1.0;
                for (int k = 0; k < std::abs(static_cast<int>(y.real())); ++k) product *= x;
                return y.real() < 0.0 ? 1.0 / product : product;
            }
            return std::pow(x, y);
        }
        Operand read_sum() {
            Operand sum = read_product();
            while (const char sign = take("+-")) sum = combined(sum, read_product(), sign);
            return sum;
        }
        Operand read_product() {
            Operand product = read_signed();
            while (const char sign = take("*/")) product = combined(product, read_signed(), sign);
            return product;
        }
        Operand read_signed() {
            const char sign = take("+-");
            if (!sign) return read_power();
            Operand value = read_signed();
            if (sign == '-') std::ranges::for_each(value.values, [](Complex& x) { x = -x; });
            return value;
        }
        Operand read_power() {
            Operand base = read_operand();
            if (take("^")) {
                const char sign = take("+-");
                Operand exponent = read_operand();
                if (sign == '-') std::ranges::for_each(exponent.values, [](Complex& x) { x = -x; });
                base = combined(base, exponent, '^');
            }
            return base;
        }
        Operand read_operand() {
            if (next_ == items_.size() || !items_[next_]->operand) stop();
            const Item& item = *items_[next_++];
            Operand operand{all_.value_of(std::vector{item}, item.written), {}};
            operand.values = operand.number ? std::vector{operand.number->value} : operand.waveform->values;
            return operand;
        }
    };

    /// The number that an index gives, of `last` + 1 points: the nearest one, as in
    /// ngspice-47 (run 2026-12-26: 1.4 is 1, 1.5 is 2)
    std::size_t place_of(const std::string& written, const std::string& index, std::size_t last) const {
        const Real asked = std::floor(number_in(written, index) + 0.5);
        const Real taken = std::clamp(asked, 0.0, static_cast<Real>(last));
        if (taken != asked) {
            spdlog::warn("{}: there is no point {}, the {} is {}", written, asked, asked < 0 ? "first" : "last", taken);
        }
        return static_cast<std::size_t>(taken);
    }
    Real number_in(const std::string& written, const std::string& index) const {
        const Real value = evaluate_number(index, sources_);
        if (std::isnan(value)) throw std::runtime_error(fmt::format("{}: {} is not a number", written, index));
        return value;
    }

    /// v(b)[2,4]: the points from one to the other, with both, and backwards in [4,2].
    /// v(b)[[1u,2u]]: those whose time, frequency or swept value lies between the
    /// two numbers. As in ngspice-47 (run 2026-12-26), but that they keep their
    /// places on the scale: there the first one stands at the start of it.
    Item range(const Item& given, const Part& index) {
        const std::string written = given.written + index.text;
        const Item of = given.points || given.number ? given : value_of(std::vector{given}, given.written);
        const bool by_scale = is_range_of_scale(index);
        std::string first = by_scale ? util::trim_copy(index.inside) : index.inside;
        if (by_scale) first = first.substr(1, first.size() - 2);
        std::string last = first;
        if (const auto comma = first_comma(first); comma != std::string::npos) {
            last = first.substr(comma + 1);
            first.resize(comma);
        }
        if (has_comma(last)) throw std::runtime_error(fmt::format("{}: a range has two ends", written));
        if (by_scale && !of.points) throw std::runtime_error(fmt::format("{}: {} is one number", written, of.written));

        std::vector<std::size_t> places;
        const WaveformScale scale = of.scale ? *of.scale : of.points ? sources_.plot(of.plot).scale() : WaveformScale{};
        if (by_scale) {
            const Real from = number_in(written, first), to = number_in(written, last);
            places = places_between(scale, std::min(from, to), std::max(from, to));
            if (places.empty()) {
                const auto [least, most] = std::ranges::minmax(scale.x);
                throw std::runtime_error(fmt::format("{}: no point lies there, {} goes from {} to {}", written, scale.title, least, most));
            }
            if (from > to) std::ranges::reverse(places);
        } else {
            const auto end = std::max<std::size_t>(of.points, 1) - 1;
            const auto from = place_of(written, first, end), to = place_of(written, last, end);
            for (auto k = from; k != to; from < to ? ++k : --k) places.push_back(k);
            places.push_back(to);
        }
        if (!of.points) return number_item(*of.number, written);

        const auto [low, high] = std::ranges::minmax(places);
        const auto values = of.waveform ? of.waveform->values : values_at(of, low, high - low + 1);
        const std::size_t begin = of.waveform ? 0 : low;
        const bool complex = of.waveform && of.waveform->complex;
        if (places.size() == 1) return number_item({values[low - begin], complex}, written);
        WaveformScale own{scale.plot, scale.name, scale.title, {}, scale.outer_title, {}};
        ComputedWaveform range{written, {}, complex, {}};
        for (const auto k : places) {
            range.values.push_back(values[k - begin]);
            own.x.push_back(scale.x[k]);
            if (!scale.outer.empty()) own.outer.push_back(scale.outer[k]);
        }
        range.scale = std::make_shared<WaveformScale>(std::move(own));
        return waveform_item(std::make_shared<ComputedWaveform>(std::move(range)), "", written);
    }

    /// The points of a scale from `low` to `high`. One beside an end by less than
    /// a millionth of its distance to the next point is there but for its rounding.
    static std::vector<std::size_t> places_between(const WaveformScale& scale, Real low, Real high) {
        const auto& x = scale.x;
        std::vector<std::size_t> places;
        for (std::size_t k = 0; k < x.size(); ++k) {
            Real step = std::numeric_limits<Real>::infinity();
            if (k > 0) step = std::abs(x[k] - x[k - 1]);
            if (k + 1 < x.size()) step = std::min(step, std::abs(x[k + 1] - x[k]));
            const Real rounding = std::isfinite(step) ? 1e-6 * step : 0.0;
            if (x[k] >= low - rounding && x[k] <= high + rounding) places.push_back(k);
        }
        return places;
    }

    /// vector(5) and unitvec(5), whose points stand for their own numbers
    Item row(const Part& part, const std::string& written) {
        constexpr Real kMostPoints = 1e8;
        const Real count = std::floor(evaluate_number(part.inside, sources_) + 0.5);
        if (!(count >= 1.0 && count <= kMostPoints)) {
            throw std::runtime_error(fmt::format("{}: the number of points is from 1 to {}", written, kMostPoints));
        }
        WaveformScale numbers{"", "index", "Index", std::vector<Real>(static_cast<std::size_t>(count))};
        std::iota(numbers.x.begin(), numbers.x.end(), 0.0);
        ComputedWaveform row{written, std::vector<Complex>(numbers.x.size(), 1.0)};
        if (util::equals_icase(part.text, "vector")) std::ranges::copy(numbers.x, row.values.begin());
        if (count == 1.0) return number_item({row.values.front()}, written);
        row.scale = std::make_shared<WaveformScale>(std::move(numbers));
        return waveform_item(std::make_shared<ComputedWaveform>(std::move(row)), "", written);
    }

    /// The operand at one of its points; a number is a waveform of one point
    Item point(const Item& of, const Part& index) {
        const std::string written = of.written + index.text;
        if (!of.points) {
            const Item number = of.number ? of : value_of(std::vector{of}, of.written);
            place_of(written, index.inside, 0);
            return number_item(*number.number, written);
        }
        const auto k = place_of(written, index.inside, of.points - 1);
        if (of.waveform) return number_item({of.waveform->values[k], of.waveform->complex}, written);
        return number_item({values_at(of, k, 1).front()}, written);
    }

    Item item_of(const Part& part) {
        using enum Part::Kind;
        switch (part.kind) {
            case SIGNAL: {
                // Outside AC the expression of par('...') is one like the others
                const auto text = util::par_expression(part.text);
                if (!text || !part.plot.empty() || sources_.result().is_ac()) return signal(part.text, part.plot);
                return group(*text, part.text);
            }
            case NAME:
                return name(part.text);
            case GROUP:
                return group(part.inside, part.text);
            case FUNCTION:
                return function(part);
            default:
                return {part.text, part.text, part.kind == NUMBER};
        }
    }

    Item item_of_result(const CommandResult& known, const std::string& written) {
        return known.waveform ? waveform_item(known.waveform, known.plot, written) : number_item(*known.number, written);
    }

    Item name(const std::string& text) {
        if (const auto known = sources_.variable(text)) return item_of_result(*known, text);
        const bool scale = util::equals_icase(text, "time") || util::equals_icase(text, "frequency");
        if (scale && sources_.result().is_scale(text)) return signal(text, "");
        return {text, text, !is_operator(text)};
    }

    Item group(const std::string& inside, const std::string& written) {
        if (const auto comma = first_comma(inside); comma != std::string::npos) {
            // (3,4) is 3 + 4 i
            const std::string imaginary = inside.substr(comma + 1);
            if (has_comma(imaginary)) throw std::runtime_error(fmt::format("{}: a complex number has two parts", written));
            return value_of(std::vector{value_of(inside.substr(0, comma)), Item{"+", "+"}, times_i(value_of(imaginary), imaginary)}, written);
        }
        const auto items = items_of(inside);
        if (items.size() == 1 && (items.front().number || items.front().waveform)) {
            Item only = items.front();
            only.written = written;
            return only;
        }
        if (std::ranges::any_of(items, &Item::complex)) return value_of(items, written);
        Item all = joined(items, written);
        all.text = "(" + all.text + ")";
        return all;
    }

    Item function(const Part& part) {
        const std::string written = part.text + "(" + part.inside + ")";
        const bool own = sources_.is_function(part.text);
        if (const auto kind = waveform_function(part.text); kind && !own) {
            if (has_comma(part.inside) || util::trim_copy(part.inside).empty()) {
                throw std::runtime_error(fmt::format("{}() takes one argument", part.text));
            }
            return of_waveform(*kind, part, written);
        }
        if (const auto known = own ? std::nullopt : sources_.result_with_brackets(written)) return item_of_result(*known, written);
        if (!own && is_row_function(part.text)) return row(part, written);
        if (!own && is_unknown_waveform_function(part.text)) {
            throw std::runtime_error(fmt::format("the function {}() of ngspice is not implemented here", part.text));
        }
        if (!own && CommandFunctions::is_random(part.text)) return random(part, written);
        const auto items = items_of(part.inside);
        if (std::ranges::any_of(items, &Item::complex)) return of_complex(part, value_of(items, part.inside), written);
        Item all = joined(items, written);
        const auto angle = own || !sources_.functions->degrees ? std::nullopt : angle_of(part.text);
        if (angle == Angle::ARGUMENT) all.text = fmt::format("({})/{}", all.text, sources_.functions->radian());
        all.text = part.text + "(" + all.text + ")";
        if (angle == Angle::VALUE) all.text = fmt::format("({}*{})", all.text, sources_.functions->radian());
        return all;
    }

    /// What of a function is an angle, in the unit of set units=. As in ngspice-47
    /// (run 2026-12-27) that is so of sinh() too, but not of exp()
    enum class Angle { ARGUMENT, VALUE };
    static std::optional<Angle> angle_of(const std::string& function) {
        static const std::set<std::string> kOfAngles = {"sin", "cos", "tan", "sinh", "cosh", "tanh"};
        static const std::set<std::string> kAngles = {"asin", "acos", "atan", "atan2"};
        const auto name = util::to_lower_copy(function);
        return kOfAngles.contains(name) ? std::optional(Angle::ARGUMENT) : kAngles.contains(name) ? std::optional(Angle::VALUE) : std::nullopt;
    }

    /// sgauss(0) and its like: a number for each value of the argument
    Item random(const Part& part, const std::string& written) {
        if (has_comma(part.inside) || util::trim_copy(part.inside).empty()) {
            throw std::runtime_error(fmt::format("{}() takes one argument", part.text));
        }
        const Item x = value_of(items_of(part.inside), part.inside);
        return changed(x, written, x.complex(), [&](const Complex& z) {
            const Real real = sources_.functions->random(part.text, z.real());
            return Complex(real, x.complex() ? sources_.functions->random(part.text, z.imag()) : 0.0);
        });
    }

    /// `change` of each value of a number or a waveform
    Item changed(const Item& x, const std::string& written, bool complex, const std::function<Complex(const Complex&)>& change) {
        if (x.number) return number_item({change(x.number->value), complex}, written);
        std::vector<Complex> values;
        values.reserve(x.points);
        for (const auto& z : x.waveform->values) values.push_back(change(z));  // one after another, as the running mean needs it
        return waveform_item(std::move(values), complex, x, written);
    }

    /// A function of ExprTk with a complex argument: the principal values
    Item of_complex(const Part& part, const Item& x, const std::string& written) {
        using Change = Complex (*)(const Complex&);
        static const std::map<std::string, Change> kFunctions = {
            {"sqrt", [](const Complex& z) { return std::sqrt(z); }}, {"exp", [](const Complex& z) { return std::exp(z); }},
            {"ln", [](const Complex& z) { return std::log(z); }}, {"log", [](const Complex& z) { return std::log(z); }},
            {"log10", [](const Complex& z) { return std::log10(z); }}};
        const std::string name = util::to_lower_copy(part.text);
        if (!sources_.is_function(part.text)) {
            if (name == "abs") return changed(x, written, false, [](const Complex& z) { return Complex(std::abs(z)); });
            if (const auto known = kFunctions.find(name); known != kFunctions.end()) return changed(x, written, true, known->second);
        }
        refuse(x, part.inside);
    }

    /// A complex value where a real one is needed
    [[noreturn]] void refuse(const Item& x, const std::string& written) const {
        refuse_complex(written, x.number ? "" : x.plot.empty() ? " in AC" : sources_.plot(x.plot).place_of_complex());
    }

    Item times_i(const Item& x, const std::string& written) {
        return changed(x, written, true, [](const Complex& z) { return Complex(0.0 - z.imag(), z.real()); });
    }

    Item of_waveform(WaveformFunction kind, const Part& part, const std::string& written) {
        using enum WaveformFunction;
        const Real radian = sources_.functions->radian();
        const auto items = items_of(part.inside);
        if (kind == LENGTH) {
            const Item all = joined(items, part.inside);
            if (!all.points) value_of(items, part.inside);  // names without a value
            else if (items.size() > 1 || !items.front().waveform) values_at(all, 0, 1);
            return number_item({static_cast<Real>(std::max<std::size_t>(all.points, 1))}, written);
        }
        const bool part_of_value = kind == MAGNITUDE || kind == DECIBEL || kind == PHASE || kind == REAL_PART || kind == IMAGINARY_PART ||
                                   kind == CONJUGATE;
        if (part_of_value && std::ranges::none_of(items, &Item::complex)) {
            // Of real numbers these are expressions, and the text stays one
            Item all = joined(items, written);
            const std::string x = "(" + all.text + ")";
            all.text = kind == MAGNITUDE ? "abs" + x : kind == DECIBEL ? "(20*log10(abs" + x + "))" : kind == REAL_PART || kind == CONJUGATE ? x
                     : kind == IMAGINARY_PART ? "(0*" + x + ")" : fmt::format("if({}<0,{},0)", x, std::numbers::pi * radian);
            return all;
        }
        const Item x = value_of(items, part.inside);
        switch (kind) {
            case MAGNITUDE: return changed(x, written, false, [](const Complex& z) { return Complex(std::abs(z)); });
            case DECIBEL: return changed(x, written, false, [](const Complex& z) { return Complex(20.0 * std::log10(std::abs(z))); });
            case PHASE: return changed(x, written, false, [&](const Complex& z) { return Complex(std::arg(z) * radian); });
            case REAL_PART: return changed(x, written, false, [](const Complex& z) { return Complex(z.real()); });
            case IMAGINARY_PART: return changed(x, written, false, [](const Complex& z) { return Complex(z.imag()); });
            case CONJUGATE: return changed(x, written, true, [](const Complex& z) { return std::conj(z); });
            case TIMES_I: return times_i(x, written);
            case CONTINUOUS_PHASE: return changed(x, written, false, [&, phase = ContinuousPhase()](const Complex& z) mutable {
                return Complex(phase(z) * radian);
            });
            case GROUP_DELAY: {
                // -d phase / d omega, whatever the unit of phases
                const auto scale = !x.waveform ? WaveformScale{} : x.scale ? *x.scale : sources_.plot(x.plot).scale();
                if (!x.complex() || scale.name != "frequency" || x.waveform->values.size() < 2) {
                    throw std::runtime_error(fmt::format("group_delay() takes a complex signal over the frequency, as v(b) of ac, and not {}",
                                                         part.inside));
                }
                std::vector<Real> phases;
                std::ranges::transform(x.waveform->values, std::back_inserter(phases), ContinuousPhase());
                const auto slopes = slope(scale.x, phases);
                std::vector<Complex> delays;
                for (const Real one : slopes) delays.emplace_back(-one / (2.0 * std::numbers::pi));
                return waveform_item(std::move(delays), false, x, written);
            }
            case MEAN: {
                if (x.number) return number_item(*x.number, written);
                const auto& all = x.waveform->values;
                const Complex sum = std::accumulate(all.begin(), all.end(), Complex{});
                return finite({sum / static_cast<Real>(all.size()), x.waveform->complex}, written);
            }
            case RUNNING_MEAN: {
                // Of the points up to each one, not weighted by their distances, as in ngspice-47 (run 2026-12-27)
                Complex sum;
                Real count = 0.0;
                return changed(x, written, x.complex(), [&](const Complex& z) { return (sum += z) / ++count; });
            }
            case NORMALIZED: {
                Real largest = x.number ? std::abs(x.number->value) : 0.0;
                if (x.waveform) for (const auto& z : x.waveform->values) largest = std::max(largest, std::abs(z));
                if (!(largest > 0.0)) throw std::runtime_error(fmt::format("{} is 0 at every point", part.inside));
                return changed(x, written, x.complex(), [&](const Complex& z) { return z / largest; });
            }
            default:
                break;
        }
        if (x.complex()) refuse(x, part.inside);
        if (kind == LARGEST || kind == SMALLEST) {
            if (x.number) return number_item(*x.number, written);
            Real extreme = x.waveform->values.front().real();
            for (const auto& value : x.waveform->values) {
                if (std::isnan(value.real())) throw std::runtime_error(fmt::format("{} has no value at every point", part.inside));
                extreme = kind == LARGEST ? std::max(extreme, value.real()) : std::min(extreme, value.real());
            }
            return finite({extreme}, written);
        }
        if (x.number) throw std::runtime_error(fmt::format("{}() takes a waveform, and {} is one number", part.text, part.inside));
        std::vector<Real> y;
        for (const auto& value : x.waveform->values) y.push_back(value.real());
        if (kind == DEVIATION) {
            const Real count = static_cast<Real>(y.size());
            const Real mean = std::accumulate(y.begin(), y.end(), 0.0) / count;
            const Real squares = std::accumulate(y.begin(), y.end(), 0.0, [&](Real sum, Real v) { return sum + (v - mean) * (v - mean); });
            return finite({std::sqrt(squares / (count - 1.0))}, written);
        }
        const WaveformScale over = x.scale ? *x.scale : sources_.plot(x.plot).scale();
        std::vector<Complex> values;
        // Each sweep of a nested DC sweep begins anew
        for (std::size_t from = 0, end = 0; from < y.size(); from = end) {
            for (end = from + 1; end < y.size() && (over.outer.empty() || over.outer[end] == over.outer[from]);) ++end;
            const std::span<const Real> xs(over.x.data() + from, end - from), ys(y.data() + from, end - from);
            const auto one = kind == INTEGRAL ? integral(xs, ys) : slope(xs, ys);
            values.insert(values.end(), one.begin(), one.end());
        }
        return waveform_item(std::move(values), false, x, written);
    }

    Item finite(const CommandValue& value, const std::string& written) const {
        if (!std::isfinite(value.value.real()) || !std::isfinite(value.value.imag())) {
            throw std::runtime_error(fmt::format("{} is not a finite number", written));
        }
        return number_item(value, written);
    }

    /// The phase of one point after the other, without the jumps of 2 pi, from the first one on
    class ContinuousPhase {
    public:
        Real operator()(const Complex& z) {
            constexpr Real kTurn = 2.0 * std::numbers::pi;
            const Real phase = std::arg(z);
            before_ = before_ ? phase - kTurn * std::round((phase - *before_) / kTurn) : phase;
            return *before_;
        }

    private:
        std::optional<Real> before_;
    };

    /// By trapezoids, 0 at the first point
    static std::vector<Real> integral(std::span<const Real> x, std::span<const Real> y) {
        std::vector<Real> sum(y.size());
        for (std::size_t k = 1; k < y.size(); ++k) sum[k] = sum[k - 1] + 0.5 * (x[k] - x[k - 1]) * (y[k] + y[k - 1]);
        return sum;
    }

    /// Of the parabola through each point and its neighbours, at the ends
    /// that through the last three, as ngspice-47 has it (run 2026-12-26)
    static std::vector<Real> slope(std::span<const Real> x, std::span<const Real> y) {
        const auto n = y.size();
        if (n < 2) throw std::runtime_error("deriv() needs two points");
        const auto between = [&](std::size_t k) { return (y[k + 1] - y[k]) / (x[k + 1] - x[k]); };
        if (n == 2) return {between(0), between(0)};
        std::vector<Real> slopes(n);
        for (std::size_t k = 0; k < n; ++k) {
            const auto first = std::clamp<std::size_t>(k, 1, n - 2) - 1;
            const Real curvature = (between(first + 1) - between(first)) / (x[first + 2] - x[first]);
            slopes[k] = between(first) + curvature * (2.0 * x[k] - x[first] - x[first + 1]);
        }
        return slopes;
    }

    std::vector<Item> items_of(const std::string& expression) {
        std::vector<Item> items;
        for (const auto& part : parts_of(util::trim_copy(expression))) {
            if (part.kind != Part::Kind::POINT) {
                if (part.text != " " && part.text != "\t") items.push_back(item_of(part));
                else if (!items.empty()) items.back().text += part.text;
                continue;
            }
            if (items.empty() || !items.back().operand) {
                throw std::runtime_error(fmt::format("{} stands behind no signal", part.text));
            }
            const Item of = std::move(items.back());
            items.back() = is_range(part) ? range(of, part) : point(of, part);
        }
        return items;
    }
};

}  // namespace

CommandResult evaluate_command(const std::string& expression, const ExpressionSources& sources) {
    const auto value = Evaluation(sources).value_of(util::PowersFromTheRight::bracketed(expression));
    return {value.number, value.waveform, value.plot};
}

Real evaluate_number(const std::string& expression, const ExpressionSources& sources) {
    return real_number(evaluate_command(expression, sources), expression);
}

Real real_number(const CommandResult& value, const std::string& expression) {
    if (value.waveform) {
        throw std::runtime_error(fmt::format("{} has {} points{}, and one number is needed: name the point, as in v(b)[0], or "
                                             "take mean(), vecmax() or vecmin()",
                                             util::trim_copy(expression), value.waveform->values.size(),
                                             value.plot.empty() ? "" : " in " + value.plot));
    }
    if (value.number->complex) refuse_complex(util::trim_copy(expression), "");
    return value.number->value.real();
}

ExpressionNames names_of_expression(const std::string& expression) {
    using enum Part::Kind;
    ExpressionNames found;
    std::vector<Part> parts;
    try {
        parts = parts_of(expression);
    } catch (const std::runtime_error&) {
        found.points = true;  // evaluate_command() gives the reason
        return found;
    }
    for (const auto& part : parts) {
        if (part.kind == NAME) found.names.push_back(part.text);
        found.signals = found.signals || part.kind == SIGNAL;
        found.points = found.points || part.kind == POINT || !part.plot.empty() ||
            (part.kind == FUNCTION && part.text.contains('.'));  // pz1.pole(1)
        found.functions = found.functions || part.kind == FUNCTION;
        found.of_waveforms = found.of_waveforms ||
            (part.kind == FUNCTION &&
             (waveform_function(part.text) || is_row_function(part.text) || is_unknown_waveform_function(part.text) ||
              CommandFunctions::is_random(part.text))) ||
            (part.kind == GROUP && has_comma(part.inside));  // (3,4)
        if (part.kind != GROUP && part.kind != FUNCTION && part.kind != POINT) continue;
        const auto inside = names_of_expression(part.inside);
        found.names.insert(found.names.end(), inside.names.begin(), inside.names.end());
        found.signals = found.signals || inside.signals;
        found.points = found.points || inside.points;
        found.functions = found.functions || inside.functions;
        found.of_waveforms = found.of_waveforms || inside.of_waveforms;
    }
    found.one_signal = parts.size() == 1 && parts.front().kind == SIGNAL;
    return found;
}

std::string replace_names_of_expression(const std::string& expression,
                                        const std::function<std::string(const std::string&, bool)>& text_of,
                                        const std::function<bool(const std::string&)>& stays) {
    using enum Part::Kind;
    std::vector<Part> parts;
    try {
        parts = parts_of(expression);
    } catch (const std::runtime_error&) {
        return expression;  // evaluate_command() gives the reason
    }
    const auto operand = [](const Part& part) { return part.kind != POINT && part.text != " " && part.text != "\t"; };
    const bool alone = std::ranges::count_if(parts, operand) == 1;
    std::string out;
    for (const auto& part : parts) {
        if (part.kind == NAME) {
            out += is_operator(part.text) ? part.text : text_of(part.text, alone);
        } else if (const auto call = part.text + "(" + part.inside + ")"; part.kind == FUNCTION && stays(call)) {
            out += call;
        } else if (part.kind == GROUP || part.kind == FUNCTION || part.kind == POINT) {
            const bool index = part.kind == POINT;
            out += part.kind == FUNCTION ? part.text : "";
            out += (index ? "[" : "(") + replace_names_of_expression(part.inside, text_of, stays) + (index ? "]" : ")");
        } else {
            out += (part.plot.empty() ? "" : part.plot + ".") + part.text;
        }
    }
    return out;
}

/// The parts of `text` between its commas outside of inner brackets
static std::vector<std::string> between_commas(std::string text) {
    std::vector<std::string> parts;
    for (std::size_t comma; (comma = first_comma(text)) != std::string::npos; text = text.substr(comma + 1)) {
        parts.push_back(util::trim_copy(text.substr(0, comma)));
    }
    parts.push_back(util::trim_copy(text));
    return parts;
}

std::string replace_calls_of_expression(
    const std::string& expression,
    const std::function<std::optional<std::string>(const std::string&, const std::vector<std::string>&)>& text_of) {
    using enum Part::Kind;
    std::string out;
    for (const auto& part : parts_of(expression)) {
        if (part.kind == GROUP || part.kind == FUNCTION || part.kind == POINT) {
            const bool index = part.kind == POINT;
            const auto inside = replace_calls_of_expression(part.inside, text_of);
            const auto call = part.kind == FUNCTION ? text_of(part.text, between_commas(inside)) : std::nullopt;
            out += call ? *call : (part.kind == FUNCTION ? part.text : "") + (index ? "[" : "(") + inside + (index ? "]" : ")");
        } else {
            out += (part.plot.empty() ? "" : part.plot + ".") + part.text;
        }
    }
    return out;
}

std::string replace_arguments_of_expression(const std::string& expression, const std::vector<std::string>& arguments,
                                            const std::vector<std::string>& values) {
    using enum Part::Kind;
    const auto value_of = [&](const std::string& name) -> const std::string* {
        const auto known = std::ranges::find_if(arguments, [&](const auto& argument) { return util::equals_icase(argument, name); });
        return known == arguments.end() ? nullptr : &values.at(static_cast<std::size_t>(known - arguments.begin()));
    };
    std::string out;
    for (const auto& part : parts_of(expression)) {
        if (part.kind == GROUP || part.kind == FUNCTION || part.kind == POINT) {
            const bool index = part.kind == POINT;
            out += (part.kind == FUNCTION ? part.text : "") + (index ? "[" : "(") +
                   replace_arguments_of_expression(part.inside, arguments, values) + (index ? "]" : ")");
        } else if (const auto* value = part.kind == NAME ? value_of(part.text) : nullptr) {
            out += "(" + *value + ")";
        } else if (const auto open = part.text.find('('); part.kind == SIGNAL && open != std::string::npos) {
            // The names of nodes: v(x,y)
            auto nodes = between_commas(part.text.substr(open + 1, part.text.size() - open - 2));
            for (auto& node : nodes) {
                if (const auto* name = value_of(node)) node = *name;
            }
            out += (part.plot.empty() ? "" : part.plot + ".") + part.text.substr(0, open) + fmt::format("({})", fmt::join(nodes, ","));
        } else {
            out += (part.plot.empty() ? "" : part.plot + ".") + part.text;
        }
    }
    return out;
}

// The expression of let, if, while or dowhile with the comparison words of
// ngspice's control language (gt, lt, ge, le, eq, ne) written as ExprTk's
// operators. The words and, or and not are ExprTk's own. A word is an
// operator only between two operands, so a parameter named ne stays a name.
std::string control_comparisons(const std::string& expression) {
    static const std::map<std::string, std::string_view> kComparisons = {
        {"GT", ">"}, {"LT", "<"}, {"GE", ">="}, {"LE", "<="}, {"EQ", "=="}, {"NE", "!="}};
    const auto in_word = [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.';
    };
    std::string out;
    char before = '\0';  // the last character that is not a blank
    for (std::size_t i = 0; i < expression.size();) {
        if (!in_word(expression[i])) {
            if (!std::isspace(static_cast<unsigned char>(expression[i]))) before = expression[i];
            out += expression[i++];
            continue;
        }
        std::size_t end = i;
        while (end < expression.size() && in_word(expression[end])) ++end;
        const std::string word = expression.substr(i, end - i);
        const auto next = expression.find_first_not_of(" \t", end);
        const bool operand_after = next != std::string::npos &&
            (in_word(expression[next]) || std::string_view("(+-").find(expression[next]) != std::string_view::npos);
        const auto comparison = kComparisons.find(util::to_upper_copy(word));
        if (comparison != kComparisons.end() && (in_word(before) || before == ')') && operand_after) {
            out += comparison->second;
            before = comparison->second.back();
        } else {
            out += word;
            before = word.back();
        }
        i = end;
    }
    return out;
}

PlotResult::PlotResult(std::string plot, NetlistReading netlist, std::shared_ptr<const solvers::RequestedAnalysis> result,
                       const DCSweepConfig* sweep, std::optional<solvers::NamedResults> named, std::size_t part)
    : plot_(std::move(plot)), netlist_(std::move(netlist)), result_(std::move(result)), named_(std::move(named)), part_(part),
      names_{std::holds_alternative<solvers::TransientResult>(result_->values) ? WaveformScale{plot_, "time", "Time (s)", {}}
             : is_scale("frequency") ? WaveformScale{plot_, "frequency", "Frequency (Hz)", {}}
             : is_scale("time") ? WaveformScale{plot_, "time", "Time (s)", {}}
             : named_ ? WaveformScale{plot_, named_->scale, named_->scale, {}} : WaveformScale{plot_, "op", "op", {}}} {
    if (!sweep) return;
    names_.name = sweep->scale_name();
    names_.title = sweep->source_name;
    if (sweep->nested_sweep) names_.outer_title = sweep->nested_sweep->source_name;
}

std::size_t PlotResult::points() const {
    return std::visit(Overloaded{[](const OperatingPoint&) { return std::size_t{1}; },
                                 [](const DCSweepResult& dc) { return dc.points.size(); },
                                 [](const solvers::TransientResult& tran) { return tran.timepoints.size(); },
                                 [](const solvers::ACResult& ac) { return ac.frequency_points.size(); },
                                 [](const solvers::DistortionResult& disto) { return disto.frequencies.size(); },
                                 [&](const auto&) { return named_->points(); }}, result_->values);
}

bool PlotResult::is_scale(const std::string& name) const {
    if (named_) return !named_->frequencies.empty() && util::equals_icase(name, named_->scale);
    return util::equals_icase(name, std::holds_alternative<solvers::TransientResult>(result_->values) ? "time" : gives_waveforms() ? "frequency" : "");
}

bool PlotResult::is_ac() const { return std::holds_alternative<solvers::ACResult>(result_->values); }

bool PlotResult::gives_waveforms() const {
    return is_ac() || named_ || std::holds_alternative<solvers::DistortionResult>(result_->values);
}

const char* PlotResult::place_of_complex() const {
    if (is_ac()) return " in AC";
    const auto* own = std::get_if<solvers::NamedResults>(&result_->values);
    return !own ? "" : own->of_file ? " in the file" : " of a spectrum";
}

std::string PlotResult::known_names() const {
    constexpr std::size_t kMost = 12;
    auto names = named_->names();
    const bool more = names.size() > kMost;
    if (more) names.resize(kMost);
    return names.empty() ? "none" : fmt::format("{}{}", fmt::join(names, ", "), more ? ", ..." : "");
}

WaveformScale PlotResult::own_scale() const {
    WaveformScale scale = names_;
    std::visit(Overloaded{
        [&](const OperatingPoint&) { scale.x = {0.0}; },
        [&](const DCSweepResult& dc) {
            for (const auto& point : dc.points) {
                scale.x.push_back(point.sweep_value);
                if (point.nested_sweep_value) scale.outer.push_back(*point.nested_sweep_value);
            }
        },
        [&](const solvers::TransientResult& tran) {
            for (const auto& point : tran.timepoints) scale.x.push_back(point.time);
        },
        [&](const solvers::ACResult& ac) {
            for (const auto& point : ac.frequency_points) scale.x.push_back(point.frequency);
        },
        [&](const solvers::DistortionResult& disto) { scale.x = disto.frequencies; },
        [&](const auto&) { scale.x = named_->frequencies.empty() ? std::vector{0.0} : named_->frequencies; }}, result_->values);
    scale.whole = true;
    return scale;
}

ComputedWaveform PlotResult::values(const std::string& given, std::size_t first, std::size_t count,
                                    const ComputedWaveforms& waveforms) const {
    const auto& circuit = *netlist_.circuit;
    const auto& config = *netlist_.config;
    const std::string text = without_outer_parentheses(given);
    ComputedWaveform out{text, {}, false};
    out.values.reserve(count);
    const auto each = [&](const auto& points, const auto& value_at) {
        for (std::size_t k = first; k < first + count; ++k) out.values.push_back(value_at(points.at(k), k));
    };
    // A signal of small-signal solutions
    const auto each_of = [&](const solvers::AnalysisSignal& signal, const auto& points, const auto& solution_of) {
        out.complex = signal.part.empty();
        each(points, [&](const auto& point, std::size_t k) {
            const Complex value = signal.value_in(solution_of(point), circuit.num_nodes() - 1, k);
            return out.complex ? value : Complex(solvers::ac_part(value, signal.part));
        });
    };
    // An expression stands without par('...') but in AC, where it is another thing
    const auto real_signal = [&](const char* analysis) {
        const bool own = solvers::waveform_signal(circuit, text) || util::par_expression(text);
        return solvers::read_analysis_signal(analysis, own ? text : "par('" + text + "')", circuit, config, nullptr, waveforms);
    };
    std::visit(Overloaded{
        [&](const OperatingPoint& op) { out.values.push_back(real_signal("OP").value_at(op.point, 0.0, 0)); },
        [&](const DCSweepResult& dc) {
            const auto signal = real_signal("DC");
            each(dc.points, [&](const auto& point, std::size_t k) { return signal.value_at(point, 0.0, k); });
        },
        [&](const solvers::TransientResult& tran) {
            if (is_scale(text)) {
                each(tran.timepoints, [](const auto& point, std::size_t) { return point.time; });
                return;
            }
            const auto signal = real_signal("TRAN");
            each(tran.timepoints, [&](const auto& point, std::size_t k) { return signal.value_at(point, point.time, k); });
        },
        [&](const solvers::ACResult& ac) {
            if (is_scale(text)) {
                each(ac.frequency_points, [](const auto& point, std::size_t) { return point.frequency; });
                return;
            }
            each_of(solvers::read_analysis_signal("AC", text, circuit, config, &ac.operating_point), ac.frequency_points,
                    [](const auto& point) -> const auto& { return point.solution; });
        },
        [&](const solvers::DistortionResult& disto) {
            if (is_scale(text)) {
                each(disto.frequencies, [](Real frequency, std::size_t) { return Complex(frequency); });
                return;
            }
            each_of(solvers::read_analysis_signal("DISTO", text, circuit, config), disto.products.at(part_).phasors,
                    [](const auto& phasors) -> const auto& { return phasors; });
        },
        [&](const auto& result) {
            if (is_scale(text)) {
                each(named_->frequencies, [](Real frequency, std::size_t) { return Complex(frequency); });
                return;
            }
            // vdb(b) is a part of v(b), as in AC, and vdb(S_2_1) of S_2_1
            const auto open = std::min(text.find('('), text.size());
            auto part = solvers::ac_part_of(text.substr(0, open)).value_or("");
            auto whole = named_->find(text);
            if (whole) part.clear();
            else if (!part.empty()) whole = named_->find(text.front() + text.substr(open));
            if (!whole && open < text.size()) whole = named_->find(text.substr(open + 1, text.size() - open - 2));
            if (!whole && named_->of_file) whole = named_->difference(text.front() + text.substr(open));
            if (!whole) {
                const bool spectrum = std::is_same_v<std::decay_t<decltype(result)>, solvers::NamedResults> && !named_->of_file;
                throw std::runtime_error(fmt::format("{} is not in {}{}, which has {}", text, spectrum ? "the spectrum " : "", plot_, known_names()));
            }
            out.complex = part.empty() && whole->complex;
            each(whole->values, [&](const Complex& value, std::size_t) {
                return part.empty() ? value : Complex(solvers::ac_part(value, part));
            });
        }}, result_->values);
    return out;
}

Real PlotResult::measure(const std::vector<MeasureConfig>& asked, const std::string& name,
                         const ComputedWaveforms& waveforms) const {
    const util::QuietLog quiet(spdlog::level::err);  // the output of the analysis has its messages
    const auto& circuit = *netlist_.circuit;
    const measure::MeasureNames names{netlist_.config->global_params, netlist_.config->global_funcs};
    std::vector<MeasureConfig> measures, own;
    std::ranges::partition_copy(asked, std::back_inserter(own), std::back_inserter(measures), [](const auto& one) { return one.over != nullptr; });
    auto all = std::visit(Overloaded{
        [&](const OperatingPoint&) { return std::vector<MeasureResult>(); },
        [&](const DCSweepResult& dc) { return measure::dc_sweep_measures(measures, circuit, dc, names, waveforms); },
        [&](const solvers::TransientResult& tran) { return measure::transient_measures(measures, circuit, tran, names, waveforms); },
        [&](const solvers::ACResult& ac) { return measure::ac_measures(measures, circuit, ac, names, waveforms); },
        [&](const auto&) { return std::vector<MeasureResult>(); }}, result_->values);
    std::ranges::move(measure::command_measures(own, names, waveforms), std::back_inserter(all));
    const MeasureResult* found = nullptr;
    for (const auto& result : all) {
        if (!util::equals_icase(result.name, name)) continue;
        if (result.outer_sweep_value && found) {
            throw std::runtime_error(fmt::format("the measure {} has a value for each value of the outer source", result.name));
        }
        found = &result;
    }
    if (!found) throw std::runtime_error(fmt::format("the measure {} is of several analyses, and has its value after them", name));
    if (!found->success) throw std::runtime_error(fmt::format("the measure {} failed", found->name));
    return found->value;
}

}  // namespace kirimaspice::parser

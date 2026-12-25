// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/control_results.cpp
#include "control_results.hpp"

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/measure/analysis_measures.hpp"
#include "kirimaspice/solvers/output_signal.hpp"
#include "kirimaspice/util/expression_names.hpp"
#include "kirimaspice/util/quiet_log.hpp"
#include "kirimaspice/util/string_utils.hpp"

#include <fmt/format.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <stdexcept>
#include <string_view>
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
bool in_name(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.'; }

/// Whether a word is an operator, as in x gt (y), and no function or value
bool is_operator(const std::string& name) {
    static constexpr std::array kWords = {"gt", "lt", "ge", "le", "eq", "ne", "and", "or", "not", "nand", "nor", "xor", "xnor"};
    return std::ranges::any_of(kWords, [&](const char* word) { return util::equals_icase(name, word); });
}

/// The parts of an expression, in their order
struct Part {
    enum class Kind { NUMBER, NAME, FUNCTION, SIGNAL, GROUP, POINT, OTHER };
    Kind kind;
    std::string text;    ///< as written; of FUNCTION its name
    std::string inside;  ///< the brackets of FUNCTION, GROUP and POINT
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
            // v(a,b), idb(r1), par('v(a)*2')
            if (solvers::ac_part_of(name) || util::equals_icase(name, "par")) {
                parts.push_back({SIGNAL, name + text.substr(open, close + 1 - open), ""});
            } else if (const auto dot = name.rfind('.'); dot != std::string::npos && solvers::ac_part_of(name.substr(dot + 1))) {
                throw std::runtime_error(fmt::format("{}: the signals of another plot are read behind setplot {}",
                                                     text.substr(i, close + 1 - i), name.substr(0, dot)));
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

/// An operand of the expression that is written out, or what stands between two
struct Item {
    std::string text;
    std::string written;                 ///< as the command has it, for messages
    bool operand = false;
    bool waveform = false;               ///< it names signals
    std::optional<CommandValue> value{}; ///< that the text gives
};

Item value_item(const CommandValue& value, const std::string& written) {
    return {literal(value.value.real()), written, true, false, value};
}

[[noreturn]] void refuse_complex(const std::string& signal) {
    const std::string kind = util::to_upper_copy(signal.substr(0, signal.find('(')));
    std::string parts;
    if (kind == "V" || kind == "I") {
        for (const char* part : {"m", "db", "p", "r", "i"}) {
            parts += fmt::format("{}{}{}{}", parts.empty() ? ": name a part of it, " : ", ", signal[0], part, signal.substr(1));
        }
    }
    throw std::runtime_error(fmt::format("{} is a complex number in AC{}", signal, parts));
}

/// The number that an index gives, of `last` + 1 points: the nearest one, as in
/// ngspice-47 (run 2026-12-26: 1.4 is 1, 1.5 is 2)
std::size_t point_of(const Item& operand, const Part& index, std::size_t last, const ExpressionSources& sources) {
    const std::string written = operand.written + index.text;
    int depth = 0;
    for (const char c : index.inside) {
        depth += (c == '(' || c == '[') - (c == ')' || c == ']');
        if (c == ',' && depth == 0) throw std::runtime_error(fmt::format("{}: one point is read, not a range", written));
    }
    const Real place = evaluate_command(index.inside, sources);
    if (std::isnan(place)) throw std::runtime_error(fmt::format("{}: {} is not a number", written, index.inside));
    const Real asked = std::floor(place + 0.5);
    const Real taken = std::clamp(asked, 0.0, static_cast<Real>(last));
    if (taken != asked) {
        spdlog::warn("{}: there is no point {}, the {} is {}", written, asked, asked < 0 ? "first" : "last", taken);
    }
    return static_cast<std::size_t>(taken);
}

Item item_of(const Part& part, const ExpressionSources& sources) {
    using enum Part::Kind;
    const auto signal = [&](const std::string& text) {
        const auto& result = sources.result();
        return result.points() == 1 ? value_item(result.at(text, 0), text) : Item{text, text, true, true};
    };
    switch (part.kind) {
        case SIGNAL:
            return signal(part.text);
        case NAME: {
            if (const auto value = sources.variable(part.text)) return value_item({*value}, part.text);
            const bool scale = util::equals_icase(part.text, "time") || util::equals_icase(part.text, "frequency");
            if (scale && sources.result().is_scale(part.text)) return signal(part.text);
            return {part.text, part.text, !is_operator(part.text)};
        }
        case GROUP: {
            const auto inner = write_out_points(part.inside, sources);
            if (inner.single) return value_item(*inner.single, part.text);
            return {"(" + inner.text + ")", part.text, true, inner.waveform};
        }
        case FUNCTION: {
            const auto inner = write_out_points(part.inside, sources);
            const std::string written = part.text + "(" + part.inside + ")";
            if (util::equals_icase(part.text, "length")) {
                if (!inner.waveform && !inner.single) sources.evaluate(inner.text);  // names without a value
                return value_item({static_cast<Real>(inner.waveform ? sources.result().points() : 1)}, written);
            }
            if (inner.single && inner.single->complex) refuse_complex(part.inside);
            return {part.text + "(" + inner.text + ")", written, true, inner.waveform};
        }
        default:
            return {part.text, part.text, part.kind == NUMBER};
    }
}

}  // namespace

WrittenOut write_out_points(const std::string& expression, const ExpressionSources& sources) {
    std::vector<Item> items;
    for (const auto& part : parts_of(util::trim_copy(expression))) {
        if (part.kind != Part::Kind::POINT) {
            if (part.text != " " && part.text != "\t") items.push_back(item_of(part, sources));
            else if (!items.empty()) items.back().text += part.text;
            continue;
        }
        if (items.empty() || !items.back().operand) {
            throw std::runtime_error(fmt::format("{} stands behind no signal", part.text));
        }
        const Item of = std::move(items.back());
        // A number is a waveform of one point
        std::optional<CommandValue> value = of.value;
        if (!value && !of.waveform) value = CommandValue{sources.evaluate(of.text)};
        const auto k = point_of(of, part, value ? 0 : sources.result().points() - 1, sources);
        items.back() = value_item(value ? *value : sources.result().at(of.text, k), of.written + part.text);
    }
    for (std::size_t k = 1; k < items.size(); ++k) {
        const auto &left = items[k - 1], &right = items[k];
        if (left.operand && right.operand && (left.value || right.value)) {
            throw std::runtime_error(fmt::format("no operator stands between {} and {}", left.written, right.written));
        }
    }
    WrittenOut out;
    if (items.size() == 1) out.single = items.front().value;
    for (const auto& item : items) {
        out.text += item.text;
        out.waveform = out.waveform || item.waveform;
        if (out.single || !item.value) continue;
        if (item.value->complex) refuse_complex(item.written);
        if (!std::isfinite(item.value->value.real())) {
            throw std::runtime_error(fmt::format("{} is not a finite number", item.written));
        }
    }
    return out;
}

Real evaluate_command(const std::string& expression, const ExpressionSources& sources) {
    const auto written = write_out_points(expression, sources);
    if (written.waveform) {
        const auto& result = sources.result();
        throw std::runtime_error(fmt::format("{} has {} points in {}, and one number is needed: name the point, as in v(b)[0]",
                                             util::trim_copy(expression), result.points(), result.plot()));
    }
    if (!written.single) return sources.evaluate(written.text);
    if (written.single->complex) refuse_complex(util::trim_copy(expression));
    return written.single->value.real();
}

ExpressionNames names_of_expression(const std::string& expression) {
    using enum Part::Kind;
    ExpressionNames found;
    std::vector<Part> parts;
    try {
        parts = parts_of(expression);
    } catch (const std::runtime_error&) {
        found.points = true;  // write_out_points gives the reason
        return found;
    }
    for (const auto& part : parts) {
        if (part.kind == NAME) found.names.push_back(part.text);
        found.signals = found.signals || part.kind == SIGNAL;
        found.points = found.points || part.kind == POINT || (part.kind == FUNCTION && util::equals_icase(part.text, "length"));
        if (part.kind != GROUP && part.kind != FUNCTION && part.kind != POINT) continue;
        const auto inside = names_of_expression(part.inside);
        found.names.insert(found.names.end(), inside.names.begin(), inside.names.end());
        found.signals = found.signals || inside.signals;
        found.points = found.points || inside.points;
    }
    return found;
}

PlotResult::PlotResult(std::string plot, NetlistReading netlist, std::shared_ptr<const solvers::RequestedAnalysis> result)
    : plot_(std::move(plot)), netlist_(std::move(netlist)), result_(std::move(result)) {}

std::size_t PlotResult::points() const {
    return std::visit(Overloaded{[](const OperatingPoint&) { return std::size_t{1}; },
                                 [](const DCSweepResult& dc) { return dc.points.size(); },
                                 [](const solvers::TransientResult& tran) { return tran.timepoints.size(); },
                                 [](const solvers::ACResult& ac) { return ac.frequency_points.size(); }}, result_->values);
}

bool PlotResult::is_scale(const std::string& name) const {
    return (util::equals_icase(name, "time") && std::holds_alternative<solvers::TransientResult>(result_->values)) ||
           (util::equals_icase(name, "frequency") && std::holds_alternative<solvers::ACResult>(result_->values));
}

CommandValue PlotResult::at(const std::string& waveform, std::size_t point) const {
    const auto& circuit = *netlist_.circuit;
    const auto& config = *netlist_.config;
    const std::string text = without_outer_parentheses(waveform);
    // An expression stands without par('...') but in AC, where it is another thing
    const auto real_signal = [&](const char* analysis) {
        const bool own = solvers::waveform_signal(circuit, text) || util::par_expression(text);
        return solvers::read_analysis_signal(analysis, own ? text : "par('" + text + "')", circuit, config);
    };
    return std::visit(Overloaded{
        [&](const OperatingPoint& op) { return CommandValue{real_signal("OP").value_at(op.point, 0.0)}; },
        [&](const DCSweepResult& dc) { return CommandValue{real_signal("DC").value_at(dc.points.at(point), 0.0)}; },
        [&](const solvers::TransientResult& tran) {
            const auto& values = tran.timepoints.at(point);
            if (is_scale(text)) return CommandValue{values.time};
            return CommandValue{real_signal("TRAN").value_at(values, values.time)};
        },
        [&](const solvers::ACResult& ac) {
            const auto& values = ac.frequency_points.at(point);
            if (is_scale(text)) return CommandValue{values.frequency};
            const auto signal = solvers::read_analysis_signal("AC", text, circuit, config, &ac.operating_point);
            const auto value = signal.value_in(values.solution, circuit.num_nodes() - 1);
            return signal.part.empty() ? CommandValue{value, true} : CommandValue{solvers::ac_part(value, signal.part)};
        }}, result_->values);
}

Real PlotResult::measure(const std::vector<MeasureConfig>& measures, const std::string& name) const {
    const util::QuietLog quiet(spdlog::level::err);  // the output of the analysis has its messages
    const auto& circuit = *netlist_.circuit;
    const measure::MeasureNames names{netlist_.config->global_params, netlist_.config->global_funcs};
    const auto all = std::visit(Overloaded{
        [&](const OperatingPoint&) { return std::vector<MeasureResult>(); },
        [&](const DCSweepResult& dc) { return measure::dc_sweep_measures(measures, circuit, dc, names); },
        [&](const solvers::TransientResult& tran) { return measure::transient_measures(measures, circuit, tran, names); },
        [&](const solvers::ACResult& ac) { return measure::ac_measures(measures, circuit, ac, names); }}, result_->values);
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

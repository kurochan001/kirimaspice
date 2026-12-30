// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/solvers/named_results.cpp
#include "kirimaspice/solvers/named_results.hpp"

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/devices/voltage_source.hpp"
#include "kirimaspice/solvers/requested_analysis.hpp"
#include "kirimaspice/util/string_utils.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <functional>
#include <map>
#include <optional>
#include <string_view>
#include <utility>

#include <fmt/format.h>

namespace kirimaspice::solvers {

/// A name as it is compared: in lower case, without blanks
static std::string plain(std::string name) {
    std::erase_if(name, [](unsigned char c) { return std::isspace(c); });
    return util::to_lower_copy(name);
}

/// x1.r1 for r.x1.r1, the name of ngspice for an element of a subcircuit, or the same name
static std::string without_letter_of_element(const std::string& name) {
    const auto dot = name.find(".x");
    const bool letter = dot != std::string::npos && dot > 0 && std::isalpha(static_cast<unsigned char>(name[dot - 1])) &&
                        (dot == 1 || name[dot - 2] == '_');
    return letter ? name.substr(0, dot - 1) + name.substr(dot + 1) : name;
}

std::shared_ptr<const ComputedWaveform> NamedResults::find(const std::string& name) const {
    std::vector<std::string> names{plain(name), without_letter_of_element(plain(name))};
    if (of_file && name.find('(') == std::string::npos) {
        for (const char* letter : {"v(", "i("}) names.push_back(letter + plain(name) + ")");
    }
    for (const auto& wanted : names) {
        const auto found = std::ranges::find(signals, wanted, [](const auto& known) { return plain(known->title); });
        if (found != signals.end()) return *found;
    }
    return nullptr;
}

std::shared_ptr<const ComputedWaveform> NamedResults::difference(const std::string& name) const {
    const auto text = plain(name);
    const auto comma = text.find(',');
    if (!text.starts_with("v(") || !text.ends_with(')') || comma == std::string::npos) return nullptr;
    const auto voltage = [&](const std::string& node) {
        if (node == "0") return std::make_shared<const ComputedWaveform>(ComputedWaveform{"0", std::vector<Complex>(points())});
        return find("v(" + node + ")");
    };
    const auto first = voltage(text.substr(2, comma - 2)), second = voltage(text.substr(comma + 1, text.size() - comma - 2));
    if (!first || !second) return nullptr;
    auto between = std::make_shared<ComputedWaveform>(ComputedWaveform{name, first->values, first->complex || second->complex, {}, "voltage"});
    std::ranges::transform(first->values, second->values, between->values.begin(), std::minus{});
    return between;
}

std::vector<std::string> NamedResults::names() const {
    std::vector<std::string> names;
    for (std::size_t k = 0; k < std::min(listed, signals.size()); ++k) names.push_back(signals[k]->title);
    return names;
}

static void add(NamedResults& results, const std::string& name, std::vector<Complex> values, bool complex, const std::string& quantity) {
    results.signals.push_back(std::make_shared<ComputedWaveform>(ComputedWaveform{name, std::move(values), complex, {}, quantity}));
}

static void add(NamedResults& results, const std::string& name, const std::vector<Real>& values, const std::string& quantity) {
    add(results, name, std::vector<Complex>(values.begin(), values.end()), false, quantity);
}

/// The element and the part of it that a noise source is, as ngspice-47 names them
/// (run 2026-12-27): R1_thermal is thermal of r1, M1_thermal id of m1, D1#rs_thermal
/// rs of d1, and any _flicker 1overf
static std::pair<std::string, std::string> element_and_part(const std::string& source) {
    static constexpr std::pair<std::string_view, std::string_view> kParts[] = {
        {"_shot_ic", "ic"}, {"_shot_ib", "ib"}, {"_shot", "id"}, {"_flicker", "1overf"}, {"_thermal", "thermal"},
        {"_induced_gate", "induced_gate"}, {"_source_partition", "source_partition"}};
    const std::string name = util::to_lower_copy(source);
    if (const auto part = name.rfind("#osdi"); part != std::string::npos &&
        part + 5 < name.size() && name.find_first_not_of("0123456789", part + 5) == std::string::npos) {
        return {name.substr(0, part), name.substr(part + 1)};
    }
    const auto known = std::ranges::find_if(kParts, [&](const auto& kind) { return name.ends_with(kind.first); });
    if (known == std::end(kParts)) return {name, ""};
    std::string element = name.substr(0, name.size() - known->first.size());
    std::string part(known->second);
    const auto dot = element.rfind('.');
    const char letter = element.at(dot == std::string::npos ? 0 : dot + 1);
    if (const auto inner = element.find('#'); inner != std::string::npos) {
        part = element.substr(inner + 1) + (part == "thermal" ? "" : "_" + part);
        element.resize(inner);
    } else if (part == "thermal" && letter == 'q' && element.ends_with("_rb")) {
        element.resize(element.size() - 3);
        part = "rb";
    } else if (part == "thermal" && std::string_view("mjzq").contains(letter)) {
        part = "id";
    }
    return {element, part};
}

static std::vector<NamedResults> results_of_noise(const circuit::CircuitGraph& circuit, const SimulationConfig::Noise& asked,
                                                  const NoiseResult& noise) {
    const auto& frequencies = noise.frequency_points;
    const std::string input =
        std::dynamic_pointer_cast<const devices::VoltageSource>(circuit.get_device(asked.input_source)) ? "voltage" : "current";
    NamedResults densities{"frequency", frequencies, {}}, totals{"noise", {}, {}};
    add(densities, "onoise_spectrum", noise.output_noise, "voltage-density");
    add(densities, "inoise_spectrum", noise.input_referred_noise, input + "-density");
    const auto add_totals = [&](const std::string& element, const NoiseTotals& rms) {
        add(totals, "onoise_total" + element, std::vector{rms.output}, "voltage");
        add(totals, "inoise_total" + element, std::vector{rms.input_referred}, input);
    };
    add_totals("", noise.totals);

    // Accumulate sampled power and integrated power independently.
    // The empty part name denotes the sum for the element.
    struct Part {
        std::vector<Real> power;
        NoiseTotals rms;
    };
    std::map<std::string, std::map<std::string, Part>> elements;
    for (const auto& [source, squares] : noise.contributions) {
        const auto [element, part] = element_and_part(source);
        for (const auto& name : {std::string(), part}) {
            auto& sum = elements[element][name];
            sum.power.resize(squares.size());
            std::ranges::transform(sum.power, squares, sum.power.begin(), std::plus{});
            sum.rms.add_independent(noise.source_totals.at(source));
            if (part.empty()) break;
        }
    }
    for (const auto& [element, parts] : elements) {
        for (const auto& [part, data] : parts) {
            const std::string name = "_" + element + (part.empty() ? "" : "_" + part);
            std::vector<Real> output;
            output.reserve(data.power.size());
            for (Real power : data.power) output.push_back(std::sqrt(power));
            add(densities, "onoise" + name, output, "voltage-density");
            add_totals(name, data.rms);
        }
    }
    if (!asked.with_parts) densities.listed = totals.listed = 2;
    return {std::move(densities), std::move(totals)};
}

static NamedResults results_of_transfer(const SimulationConfig::TF& asked, const TransferFunctionResult& tf) {
    NamedResults results{"tf", {}, {}};
    const std::string output = plain(asked.output_signal);
    add(results, "transfer_function", std::vector{tf.transfer_gain}, "notype");
    // v1#output_impedance for i(V1), as it is that at the source
    add(results, output.starts_with("i(") ? output.substr(2, output.size() - 3) + "#output_impedance" : "output_impedance_at_" + output,
        std::vector{tf.output_resistance}, "impedance");
    add(results, plain(asked.input_source) + "#input_impedance", std::vector{tf.input_resistance}, "impedance");
    return results;
}

static NamedResults results_of_poles(const PoleZeroResult& pz) {
    NamedResults results{"pz", {}, {}};
    for (const auto& [word, roots] : {std::pair{"pole", &pz.poles}, {"zero", &pz.zeros}}) {
        for (std::size_t k = 0; k < roots->size(); ++k) {
            add(results, fmt::format("{}({})", word, k + 1), std::vector<Complex>{(*roots)[k].value}, true, "notype");
        }
    }
    return results;
}

/// r1 for the value of a resistor or another element, m1_w for a value of its
/// line, m1:vto and d1:rs for one of its model
static std::string name_of_sensitivity(const std::string& device, const std::string& parameter) {
    static constexpr std::string_view kValues[] = {"resistance", "capacitance", "inductance", "dc"};
    static constexpr std::string_view kOfTheLine[] = {"w", "l", "area", "nfin", "acmag", "acphase"};
    std::string element = util::to_lower_copy(device);
    const std::string name = util::to_lower_copy(parameter);
    if (const auto inner = element.find('#'); inner != std::string::npos) {
        element[inner] = ':';  // the resistance inside a device: rs of its model
        return element;
    }
    if (std::ranges::contains(kValues, name)) return element;
    return element + (std::ranges::contains(kOfTheLine, name) ? "_" : ":") + name;
}

static std::vector<NamedResults> results_of_sensitivity(const SimulationConfig& asked, const AnalysisRequest& request,
                                                        const SensitivityAnalysisResult& sens) {
    std::vector<NamedResults> plots;
    for (std::size_t k = 0; k < request.count; ++k) {
        auto& results = plots.emplace_back(NamedResults{"sens", {}, {}});
        for (const auto& row : sens.sensitivities) {
            if (row.output != asked.sensitivity.outputs.at(request.index + k)) continue;
            add(results, name_of_sensitivity(row.device_name, row.parameter_name), std::vector{row.sensitivity}, "notype");
        }
    }
    return plots;
}

static std::vector<NamedResults> results_of_ac_sensitivity(const SimulationConfig::ACSensitivity& asked, const ACSensitivityResult& sens) {
    std::vector<NamedResults> plots;
    for (const auto& output : asked.outputs) {
        auto& results = plots.emplace_back(NamedResults{"frequency", {}, {}});
        std::vector<std::string> names;  // in the order of the rows
        std::map<std::string, std::vector<Complex>> values;
        for (const auto& row : sens.rows) {
            if (row.output != output) continue;
            const auto name = name_of_sensitivity(row.device, row.parameter);
            if (!values.contains(name)) names.push_back(name);
            if (name == names.front()) results.frequencies.push_back(row.frequency);
            values[name].push_back(row.derivative);
        }
        for (const auto& name : names) {
            if (values[name].size() == results.points()) add(results, name, std::move(values[name]), true, "notype");
        }
    }
    return plots;
}

using ComplexMatrix = std::vector<std::vector<Complex>>;

/// The solution X of A X = B, or nothing when A has no inverse but for the
/// rounding: the elements of A are of the order of 1
static std::optional<ComplexMatrix> solution(ComplexMatrix a, ComplexMatrix b) {
    constexpr Real kRounding = 1e-12;
    const auto n = a.size();
    for (std::size_t column = 0; column < n; ++column) {
        std::size_t pivot = column;
        for (std::size_t row = column + 1; row < n; ++row) {
            if (std::abs(a[row][column]) > std::abs(a[pivot][column])) pivot = row;
        }
        if (!(std::abs(a[pivot][column]) > kRounding)) return std::nullopt;
        std::swap(a[pivot], a[column]);
        std::swap(b[pivot], b[column]);
        for (std::size_t row = 0; row < n; ++row) {
            if (row == column) continue;
            const Complex factor = a[row][column] / a[column][column];
            for (std::size_t k = 0; k < n; ++k) {
                a[row][k] -= factor * a[column][k];
                b[row][k] -= factor * b[column][k];
            }
        }
    }
    for (std::size_t row = 0; row < n; ++row) {
        for (auto& value : b[row]) value /= a[row][row];
    }
    return b;
}

/// S of the power waves, and Y and Z. With D of the roots of the port resistances
/// the waves a and b = S a give V = D (a + b) and I = D^-1 (a - b), so that
/// Z = D (1 - S)^-1 (1 + S) D and Y = D^-1 (1 + S)^-1 (1 - S) D^-1. Without a path
/// from the ports to ground there is no Z, and with a short of them no Y.
static NamedResults results_of_sparameters(const SParameterResult& sp) {
    NamedResults results{"frequency", {}, {}};
    const auto n = sp.ports.size();
    std::vector<ComplexMatrix> s, y, z;
    for (const auto& point : sp.frequency_points) {
        results.frequencies.push_back(point.frequency);
        s.push_back(point.S_matrix);
        ComplexMatrix sum = point.S_matrix, difference = point.S_matrix;
        for (std::size_t i = 0; i < n; ++i) {
            for (std::size_t j = 0; j < n; ++j) {
                const Real one = i == j ? 1.0 : 0.0;
                sum[i][j] = one + point.S_matrix[i][j];
                difference[i][j] = one - point.S_matrix[i][j];
            }
        }
        const auto scaled = [&](std::optional<ComplexMatrix> matrix, bool impedance, std::vector<ComplexMatrix>& list) {
            if (!matrix) return;
            for (std::size_t i = 0; i < n; ++i) {
                for (std::size_t j = 0; j < n; ++j) {
                    const Real roots = std::sqrt(sp.ports[i].impedance * sp.ports[j].impedance);
                    (*matrix)[i][j] *= impedance ? roots : 1.0 / roots;
                }
            }
            list.push_back(std::move(*matrix));
        };
        scaled(solution(sum, difference), false, y);
        scaled(solution(difference, sum), true, z);
    }
    for (const auto& [letter, quantity, list] : {std::tuple{'S', "s-param", &s}, {'Y', "admittance", &y}, {'Z', "impedance", &z}}) {
        if (list->size() != results.frequencies.size()) continue;
        for (std::size_t i = 0; i < n; ++i) {
            for (std::size_t j = 0; j < n; ++j) {
                std::vector<Complex> values;
                for (const auto& matrix : *list) values.push_back(matrix[i][j]);
                add(results, fmt::format("{}_{}_{}", letter, i + 1, j + 1), std::move(values), true, quantity);
            }
        }
    }
    return results;
}

std::vector<NamedResults> named_results(const circuit::CircuitGraph& circuit, const SimulationConfig& asked,
                                        const AnalysisRequest& request, const RequestedAnalysis& analysis) {
    if (const auto* named = std::get_if<NamedResults>(&analysis.values)) return {*named};
    if (const auto* noise = std::get_if<NoiseResult>(&analysis.values)) {
        return results_of_noise(circuit, one_of(asked.earlier_noise, asked.noise, request.index), *noise);
    }
    if (const auto* tf = std::get_if<TransferFunctionResult>(&analysis.values)) {
        return {results_of_transfer(one_of(asked.earlier_tf, asked.tf, request.index), *tf)};
    }
    if (const auto* pz = std::get_if<PoleZeroResult>(&analysis.values)) return {results_of_poles(*pz)};
    if (const auto* sens = std::get_if<SensitivityAnalysisResult>(&analysis.values)) return results_of_sensitivity(asked, request, *sens);
    if (const auto* sens = std::get_if<ACSensitivityResult>(&analysis.values)) {
        return results_of_ac_sensitivity(asked.ac_sensitivity.at(request.index), *sens);
    }
    if (const auto* sp = std::get_if<SParameterResult>(&analysis.values)) return {results_of_sparameters(*sp)};
    return {};
}

}  // namespace kirimaspice::solvers

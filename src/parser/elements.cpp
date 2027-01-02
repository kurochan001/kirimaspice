// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/elements.cpp
#include "elements.hpp"

#ifdef KIRIMASPICE_WITH_OSDI
#include "element_words.hpp"
#include "kirimaspice/osdi/instance.hpp"
#endif
#include "directives.hpp"
#include "semiconductors.hpp"

#include "kirimaspice/circuit/behavioral_lines.hpp"
#include "kirimaspice/circuit/rational_function.hpp"
#include "kirimaspice/devices/behavioral_source.hpp"
#include "kirimaspice/devices/capacitor.hpp"
#include "kirimaspice/devices/current_source.hpp"
#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/inductor.hpp"
#include "kirimaspice/devices/random_waveform.hpp"
#include "kirimaspice/devices/resistor.hpp"
#include "kirimaspice/devices/tline_lossless.hpp"
#include "kirimaspice/devices/tline_lossy.hpp"
#include "kirimaspice/devices/voltage_source.hpp"
#include "kirimaspice/util/ascii.hpp"
#include "kirimaspice/util/expression_constants.hpp"
#include "kirimaspice/util/expression_functions.hpp"
#include "kirimaspice/util/expression_names.hpp"
#include "kirimaspice/util/source_syntax.hpp"
#include "kirimaspice/util/string_utils.hpp"
#include "kirimaspice/util/units.hpp"

#include <fmt/ranges.h>  // fmt::join
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <numbers>
#include <set>
#include <sstream>
#include <string_view>
#include <utility>

namespace kirimaspice::parser {

// Rewrites the expression of a line that has one (circuit::behavioral_lines)
// by `rewrite`; any other line, an element's of the type `letter`, is left as
// it is
void rewrite_behavioral_expression(std::vector<std::string>& tokens, char letter,
                                   const std::function<std::string(const std::string&)>& rewrite) {
    if (const auto form = circuit::behavioral_form(tokens, letter)) {
        circuit::set_behavioral_expression(tokens, rewrite(form->expression));
    }
}

// The value of laplace(<x>, <H>) of the element `device` as an expression.
// The states of H are the voltages of nodes of their own, so that every
// analysis solves them as it does a circuit. With s = w p, H = D + (c0 +
// c1 p + ...) / (a0 + a1 p + ... + p^n), and
//     dz1/dt = w z2, ..., dzn/dt = w (K x - a0 z1 - a1 z2 - ...),
//     H x = D x + (c0 z1 + c1 z2 + ...) / K.
// Each state is a capacitor of 1/w F, charged by currents of 1 A/V. w makes
// a0 one, and K the states as large as the output, by whose size the
// tolerances of the voltages must judge them.
static std::string add_transfer_function(const std::string& device, const std::string& x,
                                         const circuit::RationalFunction& h, ParseState& state) {
    const std::size_t n = h.order();
    if (h.numerator.size() > n + 1) {
        throw ParseError(fmt::format("{}: a transfer function whose numerator has the higher power of s; "
                                     "ddt(<x>) is the derivative",
                                     device), state.line_number);
    }
    const Real highest = h.denominator.back();
    const auto numerator = [&](std::size_t k) { return k < h.numerator.size() ? h.numerator[k] : 0.0; };
    // The lowest coefficient, of the numerator if the denominator has only s^n
    std::size_t low = 0;
    while (low < n && h.denominator[low] == 0.0) ++low;
    Real scale = h.denominator[low];
    if (low == n) {
        for (low = 0; low < n && numerator(low) == 0.0;) ++low;
        scale = numerator(low);
    }
    const Real w = low < n ? std::pow(std::abs(scale / highest), 1.0 / static_cast<Real>(n - low)) : 1.0;
    std::vector<Real> a(n), c(n);
    const Real direct = numerator(n) / highest;
    Real largest = 0.0;
    for (std::size_t k = 0; k < n; ++k) {
        const Real power = std::pow(w, static_cast<Real>(k) - static_cast<Real>(n)) / highest;
        a[k] = h.denominator[k] * power;
        c[k] = numerator(k) * power - direct * a[k];
        largest = std::max(largest, std::abs(c[k]));
    }
    if (!(w > 0.0) || !std::isfinite(w) || !std::isfinite(largest)) {
        throw ParseError(fmt::format("{}: the coefficients of the transfer function are too far apart", device),
                         state.line_number);
    }
    std::string value = direct != 0.0 ? fmt::format("({:.17g})*({})", direct, x) : "0";
    if (largest == 0.0) return "(" + value + ")";

    auto& circuit = *state.circuit;
    std::size_t number = 1;
    while (circuit.has_node(fmt::format("{}#laplace{}_1", device, number))) ++number;
    const std::string prefix = fmt::format("{}#laplace{}_", device, number);
    const auto node = [&](std::size_t k) { return prefix + std::to_string(k + 1); };
    for (std::size_t k = 0; k < n; ++k) {
        circuit.add_capacitor(node(k) + "_c", node(k), "0", 1.0 / w);
        if (k + 1 < n) circuit.add_vccs(node(k) + "_g", "0", node(k), node(k + 1), "0", 1.0);
        if (a[k] != 0.0) circuit.add_vccs(node(k) + "_a", node(n - 1), "0", node(k), "0", a[k]);
        if (c[k] != 0.0) value += fmt::format("+({:.17g})*V({})", c[k] / largest, node(k));
    }
    circuit.add_behavioral_source(prefix + "x", "0", node(n - 1), BehavioralSourceType::CURRENT,
                                  fmt::format("({:.17g})*({})", largest, x), state.config->global_funcs,
                                  state.function_parameters ? *state.function_parameters : state.config->global_params);
    return "(" + value + ")";
}

// The expression with the value of each laplace() in it (add_transfer_function)
static std::string with_transfer_functions(std::string expression, const std::string& device, ParseState& state) {
    const auto& own = state.config->global_funcs;
    if (std::any_of(own.begin(), own.end(), [](const auto& f) { return util::equals_icase(f.first, "laplace"); })) {
        return expression;
    }
    std::size_t at = 0;
    while (const auto call = util::find_function_call(expression, "laplace", at)) {
        const auto arguments = util::call_arguments(expression, *call);
        if (call->end == std::string::npos || arguments.size() != 2) {
            throw ParseError(fmt::format("{}: laplace(<x>, <H>) takes an expression and a function of s", device),
                             state.line_number);
        }
        const std::string x = with_transfer_functions(arguments[0], device, state);
        std::string value;
        try {
            value = add_transfer_function(device, x, circuit::read_rational_function(arguments[1], [&](const auto& part) {
                return state.evaluator->evaluate(part);
            }), state);
        } catch (const ParseError&) {
            throw;
        } catch (const std::runtime_error& e) {
            throw ParseError(fmt::format("{}: {}", device, e.what()), state.line_number);
        }
        expression.replace(call->begin, call->end + 1 - call->begin, value);
        at = call->begin + value.size();
    }
    return expression;
}

// The expression with the output of the table of FREQ in its place, if it is one
// (circuit::kFrequencyTable). The input and the output are the voltages of two
// nodes of their own, and a devices::FrequencyResponse stands between them.
static std::string with_frequency_table(const std::string& expression, const std::string& device, ParseState& state) {
    const auto call = util::find_function_call(expression, circuit::kFrequencyTable, 0);
    if (!call) return expression;
    const auto arguments = util::call_arguments(expression, *call);
    const auto refuse = [&](const std::string& why) {
        throw ParseError(fmt::format("{}: FREQ: {}", device, why), state.line_number);
    };
    if (call->begin != 0 || call->end != expression.size() - 1 || arguments.size() < 6 || arguments.size() % 3 != 0) {
        refuse("the brackets of its expression do not match");
    }
    std::vector<Real> numbers;
    for (std::size_t k = 1; k < arguments.size(); ++k) numbers.push_back(state.evaluator->evaluate(arguments[k]));
    const int format = static_cast<int>(numbers[0]);
    const Real delay = numbers[1], radians = std::numbers::pi / 180.0;
    std::vector<devices::FrequencyTable::Entry> entries;
    if (format & circuit::kRealAndImaginary) {
        if (format != circuit::kRealAndImaginary) refuse("R_I stands without MAG and RAD");
        std::vector<std::pair<Real, Complex>> values;
        for (std::size_t k = 2; k + 2 < numbers.size(); k += 3) {
            values.emplace_back(numbers[k], Complex(numbers[k + 1], numbers[k + 2]));
        }
        entries = devices::FrequencyTable::from_complex(values);
    } else {
        for (std::size_t k = 2; k + 2 < numbers.size(); k += 3) {
            const Real magnitude = numbers[k + 1], phase = numbers[k + 2];
            entries.push_back({numbers[k], format & circuit::kPlainMagnitude ? magnitude : std::pow(10.0, magnitude / 20.0),
                               format & circuit::kRadians ? phase : phase * radians});
        }
    }

    const std::string in = device + "#freq_in", out = device + "#freq_out";
    try {
        state.circuit->add_frequency_response(device + "#freq", out, in, devices::FrequencyTable(std::move(entries), delay));
    } catch (const std::invalid_argument& e) {
        refuse(e.what());
    }
    state.circuit->add_behavioral_source(in + "_x", "0", in, BehavioralSourceType::CURRENT,
                                         with_transfer_functions(arguments[0], device, state), state.config->global_funcs,
                                         state.function_parameters ? *state.function_parameters
                                                                   : state.config->global_params);
    return fmt::format("V({})", out);
}

// An element given by an expression of the solution, in the form of
// circuit::behavioral_lines. V and I are the voltage and the current of a
// source (B, E, G). The others are such sources too, with the equation of the
// element: V(n+,n-)/R of a resistance R, C ddt(V(n+,n-)) of a capacitance C,
// ddt(Q) of a charge Q, and the voltage L ddt(I) of an inductance L. So every
// analysis stamps a BehavioralSource. A resistance may name a card, L and W
// too, which change nothing (docs/spec/MODEL_LIBRARIES.md, rule 7): its value
// is the expression. TC1 and TC2 of the line multiply the value; M, also
// that of a subcircuit instance, multiplies a current and divides an
// inductance.
static void parse_behavioral_device(const std::vector<std::string>& tokens, const circuit::BehavioralForm& form,
                                    const std::string& dev_name, ParseState& state) {
    const std::string& np = tokens[1];
    const std::string& nn = tokens[2];
    std::string expression = form.expression;
    if (const Real copies = state.instance_copies; copies != 1.0) {
        // One of the instance's copies sees its own currents
        const auto same = [](const std::string& name) { return name; };
        expression = map_node_voltages(expression, same, same, copies);
    }
    // The expression reads TEMPER while an analysis runs
    auto parameters = state.config->global_params;
    parameters.erase(kTemperatureName);
    expression = util::substitute_parameter_names(expression, parameters);
    switch (form.kind) {
        case 'R': expression = fmt::format("V({},{})/({})", np, nn, expression); break;
        case 'C': expression = fmt::format("({})*ddt(V({},{}))", expression, np, nn); break;
        case 'Q': expression = fmt::format("ddt({})", expression); break;
        case 'L': expression = fmt::format("({})*ddt(I({}))", expression, dev_name); break;
        default: break;
    }
    expression = with_transfer_functions(with_frequency_table(expression, dev_name, state), dev_name, state);

    devices::ValueScaling coefficients;
    coefficients.tnom = state.default_tnom_kelvin();
    bool reciprocal = form.kind == 'R';
    for (std::size_t k = 3; k + 1 < tokens.size(); ++k) {
        const std::size_t equals = tokens[k].find('=');
        const std::string key = util::to_lower_copy(tokens[k].substr(0, equals));
        if (form.kind == 'R' && equals == std::string::npos) {
            const auto* card = state.config->find_model(tokens[k]);
            if (card && card->device_type == DeviceType::RESISTOR) continue;
            if (!card && !state.resolving_deferred) {
                throw UnresolvedDefinition(fmt::format("Undefined resistor model: {}", tokens[k]), state.line_number);
            }
        }
        if (form.kind == 'R' && (key == "l" || key == "w")) continue;
        Real* coefficient = coefficients.coefficient(key);
        const bool inverts = key == "reciproctc" && form.kind != 'R';
        if (equals == std::string::npos || (!coefficient && !inverts)) {
            warn_unused_token(state, dev_name, tokens[k]);
            continue;
        }
        const Real value = read_element_value(tokens[k].substr(equals + 1), state);
        if (coefficient) *coefficient = value;
        else reciprocal = value != 0.0;
    }
    const bool voltage = form.kind == 'V' || form.kind == 'L';
    const BehavioralSourceType type = voltage ? BehavioralSourceType::VOLTAGE : BehavioralSourceType::CURRENT;
    const auto source = state.circuit->add_behavioral_source(
        dev_name, np, nn, type, expression, state.config->global_funcs,
        state.function_parameters ? *state.function_parameters : state.config->global_params);
    if (form.kind == 'C' || form.kind == 'Q') source->set_only_charge();
    if (form.kind == 'L') source->set_dc_conductance(devices::Inductor::kDcConductance * state.copies);
    source->set_scaling(form.kind == 'V' ? 1.0 : form.kind == 'L' ? 1.0 / state.copies : state.copies, coefficients,
                        reciprocal);
}

// The specification of an independent source after its nodes, in any order:
// [DC] <value>, AC [<magnitude> [<phase>]], and a transient waveform
// PULSE, SIN, EXP, PWL, SFFM or AM with its arguments in parentheses (or without
// them, up to the next keyword), separated by spaces or commas; an argument
// may be an expression in braces. Every analysis reads the source through
// VoltageSource or CurrentSource (set_waveform): the operating point and the
// DC sweep take the DC value, or the waveform at time 0 when there is none;
// the transient takes the waveform; AC takes the AC input.
// The resistances, inductance and capacitance that LTspice gives a C, an L or a
// V on its own line. Its help shows how they are connected: RSER in series with
// the value, for a C also LSER, with RLSHUNT across it; RPAR and CPAR across
// all of these. They become elements of the circuit with names of their own,
// C1#rser, and nodes C1#rser and C1#lser between them.
class Parasitics {
public:
    explicit Parasitics(char letter) : letter_(letter) {}

    bool any() const { return rser_ || lser_ || rpar_ || cpar_ || rlshunt_; }

    /// The value that the name sets, or nullptr if the element has none of it
    std::optional<Real>* find(const std::string& name) {
        const auto key = util::to_lower_copy(name);
        if (key == "rser") return &rser_;
        if (key == "cpar") return &cpar_;
        if (key == "rpar" && letter_ != 'V') return &rpar_;
        if (key == "lser" && letter_ == 'C') return &lser_;
        if (key == "rlshunt" && letter_ == 'C') return &rlshunt_;
        return nullptr;
    }

    /// Adds the elements around the element between these nodes
    /// @return the nodes of the element itself
    std::pair<std::string, std::string> add(const std::string& element, const std::string& first, const std::string& second,
                                            ParseState& state) const {
        const auto number = [&](const std::optional<Real>& value, const char* name, bool may_be_zero) {
            if (value && !(*value > 0.0 || (may_be_zero && *value == 0.0))) {
                throw ParseError(fmt::format("{}: {} must {}", element, name, may_be_zero ? "not be negative" : "be positive"),
                                 state.line_number);
            }
            return value.value_or(0.0);
        };
        const auto added = [&](const std::string& name) { state.circuit->get_device(name)->set_parallel_copies(state.copies); };
        std::pair nodes(first, second);
        if (const Real rser = number(rser_, "RSER", true); rser > 0.0) {
            nodes.first = element + "#rser";
            state.circuit->add_resistor(element + "#rser", first, nodes.first, rser);
            added(element + "#rser");
        }
        const Real shunt = number(rlshunt_, "RLSHUNT", false);
        if (const Real lser = number(lser_, "LSER", true); lser > 0.0) {
            nodes.second = element + "#lser";
            state.circuit->add_inductor(element + "#lser", nodes.second, second, lser, std::nullopt);
            added(element + "#lser");
            if (shunt > 0.0) {
                state.circuit->add_resistor(element + "#rlshunt", nodes.second, second, shunt);
                added(element + "#rlshunt");
            }
        }
        if (const Real rpar = number(rpar_, "RPAR", false); rpar > 0.0) {
            state.circuit->add_resistor(element + "#rpar", first, second, rpar);
            added(element + "#rpar");
        }
        if (const Real cpar = number(cpar_, "CPAR", true); cpar > 0.0) {
            state.circuit->add_capacitor(element + "#cpar", first, second, cpar, std::nullopt);
            added(element + "#cpar");
        }
        return nodes;
    }

private:
    char letter_;
    std::optional<Real> rser_, lser_, rpar_, cpar_, rlshunt_;
};

// Whether the token names the maker, the part or the ratings of an R, C or L,
// which LTspice keeps on the line and no simulation uses: mfg="A B" pn="123"
// type="X5R" V=25 Irms=2.5 Ipk=3 tol=1 pwr=0.1. A text in quotes may hold
// blanks; `i` then moves to the token that ends it.
static bool is_part_data(const std::vector<std::string>& tokens, std::size_t& i) {
    static const std::set<std::string> names = {"mfg", "pn", "type", "v", "irms", "ipk", "tol", "pwr"};
    const auto equals = tokens[i].find('=');
    if (equals == std::string::npos || !names.contains(util::to_lower_copy(tokens[i].substr(0, equals)))) return false;
    if (equals + 1 < tokens[i].size() && tokens[i][equals + 1] == '"') {
        bool open = tokens[i].size() == equals + 2 || tokens[i].back() != '"';
        while (open && i + 1 < tokens.size()) open = tokens[++i].back() != '"';
    }
    return true;
}

struct SourceSpecification {
    Real dc_value = 0.0;
    bool dc_given = false;
    util::AcInput ac;
    util::DistortionInputs distortion;  ///< DISTOF1 and DISTOF2
    std::shared_ptr<const devices::Waveform> waveform;
    std::optional<Real> port_number;  ///< PORTNUM: the source is this port of the S-parameters
    std::optional<Real> z0;           ///< Z0 of the port [ohm]
    Parasitics parasitics{'V'};
};

// The RSER or CPAR that the token gives, or nullptr
static std::optional<Real>* parasitic_value(const std::string& token, SourceSpecification& spec) {
    const auto equals = token.find('=');
    return equals == std::string::npos ? nullptr : spec.parasitics.find(token.substr(0, equals));
}

// The entry that DISTOF1 or DISTOF2 sets, or nullptr
static std::optional<util::AcInput>* distortion_input(const std::string& token, SourceSpecification& spec) {
    if (util::equals_icase(token, "DISTOF1")) return &spec.distortion[0];
    if (util::equals_icase(token, "DISTOF2")) return &spec.distortion[1];
    return nullptr;
}

// The entry that a PORTNUM or Z0 token sets, with or without =<value>, or nullptr
static std::optional<Real>* port_parameter(const std::string& token, SourceSpecification& spec) {
    const auto name = token.substr(0, token.find('='));
    if (util::equals_icase(name, "PORTNUM")) return &spec.port_number;
    if (util::equals_icase(name, "Z0")) return &spec.z0;
    return nullptr;
}

static bool is_waveform_keyword(const std::string& token, std::string& keyword) {
    std::string upper = token.substr(0, token.find('('));
    std::transform(upper.begin(), upper.end(), upper.begin(), util::to_upper);
    if (upper == "SINE") upper = "SIN";  // LTspice's name of it, which ngspice-47 takes too
    for (const char* name : {"PULSE", "SIN", "EXP", "PWL", "SFFM", "AM", "TRNOISE", "TRRANDOM"}) {
        if (upper == name) {
            keyword = name;
            return true;
        }
    }
    return false;
}

// The arguments of a waveform: the text inside its parentheses split at
// spaces and commas, each a number or an expression in braces
static std::vector<std::string> split_waveform_arguments(const std::string& inside) {
    std::vector<std::string> arguments;
    std::size_t i = 0;
    while (i < inside.size()) {
        const char c = inside[i];
        if (util::is_space(c) || c == ',') {
            ++i;
            continue;
        }
        std::size_t end = i;
        if (c == '{') {
            int depth = 0;
            for (; end < inside.size(); ++end) {
                if (inside[end] == '{') ++depth;
                if (inside[end] == '}' && --depth == 0) break;
            }
            ++end;
        } else {
            while (end < inside.size() && !util::is_space(inside[end]) &&
                   inside[end] != ',') {
                ++end;
            }
        }
        arguments.push_back(inside.substr(i, end - i));
        i = end;
    }
    return arguments;
}

using SourceTimes = std::pair<Real, Real>;

template<class Times>
static std::shared_ptr<const devices::Waveform> build_source_waveform(
    const std::string& keyword, const std::vector<Real>& a, const LineNumber& line, bool has_tran, Times tran) {
    const auto need = [&](std::size_t low, std::size_t high, const char* syntax) {
        if (a.size() < low || a.size() > high) {
            throw ParseError(fmt::format("{} takes {} ({} given)", keyword, syntax, a.size()),
                             line);
        }
    };
    const auto arg = [&](std::size_t k, auto fallback) { return a.size() > k ? a[k] : fallback(); };
    const auto zero = [] { return 0.0; };
    const auto tstep = [&] { return tran().first; };
    const auto tstop = [&] { return tran().second; };
    const auto per_tstop = [&] { return 1.0 / tran().second; };
    if (keyword == "PULSE") {
        // TD 0, TR and TF TSTEP, PW and PER TSTOP (none: a single pulse)
        // NP, the number of pulses, 0 for no end
        need(2, 8, "2 to 8 arguments: V1 V2 [TD [TR [TF [PW [PER [NP]]]]]]");
        const Real per = arg(6, tstop);
        const Real pulses = arg(7, zero);
        if (!(pulses >= 0.0) || pulses != std::floor(pulses)) {
            throw ParseError(fmt::format("the number of pulses NP must be a whole number, not {}", pulses), line);
        }
        return std::make_shared<devices::PulseWaveform>(a[0], a[1], arg(2, zero), arg(3, tstep),
                                                        arg(4, tstep), arg(5, tstop),
                                                        std::isfinite(per) ? per : 0.0, pulses);
    }
    if (keyword == "SIN") {
        // FREQ 1/TSTOP, TD, THETA and PHASE 0; LTspice's NCYCLES, 0 for no end
        need(2, 7, "2 to 7 arguments: VO VA [FREQ [TD [THETA [PHASE [NCYCLES]]]]]");
        if (a.size() > 6 && !(a[6] >= 0.0)) throw ParseError("NCYCLES of a SIN must not be negative", line);
        return std::make_shared<devices::SinWaveform>(a[0], a[1], arg(2, per_tstop), arg(3, zero),
                                                      arg(4, zero), arg(5, zero), arg(6, zero));
    }
    if (keyword == "EXP") {
        // TD1, TAU1 and TAU2 TSTEP, TD2 TD1 + TSTEP, as ngspice-47 takes them
        // (run 2026-11-21: EXP(0 1) stays at 0 for one TSTEP)
        need(2, 6, "2 to 6 arguments: V1 V2 [TD1 [TAU1 [TD2 [TAU2]]]]");
        const Real td1 = arg(2, tstep);
        const Real tau1 = arg(3, tstep);
        const Real td2 = arg(4, [&] { return td1 + tran().first; });
        const Real tau2 = arg(5, tstep);
        if (tau1 <= 0.0 || tau2 <= 0.0) {
            throw ParseError(has_tran || (a.size() > 3 && a.size() > 5)
                                 ? std::string("EXP needs positive TAU1 and TAU2")
                                 : std::string("EXP needs positive TAU1 and TAU2, which default to "
                                               "the TSTEP of .TRAN, and the netlist has no .TRAN"),
                             line);
        }
        return std::make_shared<devices::ExpWaveform>(a[0], a[1], td1, tau1, td2, tau2);
    }
    if (keyword == "SFFM") {
        // As ngspice-47 takes them (vsrcload.c, read 2026-11-21): FC
        // 5/TSTOP, MDI 90, FS 500/TSTOP (also when given as 0), TD, PHASEM
        // and PHASEC 0; MDI within 0 and FC/FS, named in a warning when it
        // is not
        need(2, 8, "2 to 8 arguments: VO VA [FC [MDI [FS [TD [PHASEM [PHASEC]]]]]]");
        const Real fc = arg(2, [&] { return 5.0 / tran().second; });
        Real mdi = arg(3, [] { return 90.0; });
        const Real fs = (a.size() > 4 && a[4] != 0.0) ? a[4] : 500.0 / tran().second;
        if (fs > 0.0 && mdi > fc / fs) {
            spdlog::warn("Line {}: SFFM: MDI {} is limited to FC/FS = {}", line, mdi, fc / fs);
            mdi = fc / fs;
        } else if (mdi < 0.0) {
            spdlog::warn("Line {}: SFFM: MDI {} is set to 0", line, mdi);
            mdi = 0.0;
        }
        return std::make_shared<devices::SffmWaveform>(a[0], a[1], fc, mdi, fs, arg(5, zero), arg(6, zero),
                                                       arg(7, zero));
    }
    if (keyword == "TRNOISE") {
        need(2, 7, "2 to 7 arguments: NA NT [NALPHA [NAMP [RTSAM [RTSCAPT [RTSEMT]]]]]");
        const devices::NoiseWaveform::Parameters noise{a[0], a[1], arg(2, zero), arg(3, zero), arg(4, zero), arg(5, zero),
                                                       arg(6, zero)};
        if (noise.white < 0.0 || noise.flicker < 0.0 || noise.step < 0.0) {
            throw ParseError("TRNOISE: NA, NT and NAMP must not be negative", line);
        }
        if (noise.flicker > 0.0 && !(noise.exponent > 0.0 && noise.exponent < 2.0)) {
            throw ParseError("TRNOISE: NALPHA must lie between 0 and 2", line);
        }
        if (noise.telegraph != 0.0 && !(noise.capture > 0.0 && noise.emission > 0.0)) {
            throw ParseError("TRNOISE: RTSAM needs positive times RTSCAPT and RTSEMT", line);
        }
        if (noise.step == 0.0 && (noise.white > 0.0 || noise.flicker > 0.0)) {
            spdlog::warn("Line {}: TRNOISE: with NT = 0 there is no noise of NA and NAMP", line);
        }
        return std::make_shared<devices::NoiseWaveform>(noise);
    }
    if (keyword == "TRRANDOM") {
        need(2, 5, "2 to 5 arguments: TYPE TS [TD [PARAM1 [PARAM2]]]");
        using Type = devices::RandomLevelsWaveform::Type;
        if (a[0] != 1.0 && a[0] != 2.0 && a[0] != 3.0 && a[0] != 4.0) {
            throw ParseError("TRRANDOM: TYPE is 1 (uniform), 2 (normal), 3 (exponential) or 4 (Poisson)", line);
        }
        const auto type = static_cast<Type>(static_cast<int>(a[0]));
        const Real delay = arg(2, zero), first = arg(3, [] { return 1.0; });
        if (!(a[1] > 0.0) || delay < 0.0) throw ParseError("TRRANDOM needs TS above 0 and TD of at least 0", line);
        if (first < 0.0) throw ParseError("TRRANDOM: PARAM1 must not be negative", line);
        return std::make_shared<devices::RandomLevelsWaveform>(type, a[1], delay, first, arg(4, zero));
    }
    // AM: VMA 1, FM 5/TSTOP, FC 500/TSTOP, TD, PHASEM and PHASEC 0, as
    // ngspice-47 takes them (vsrcload.c, read 2026-12-25)
    need(2, 8, "2 to 8 arguments: VO VMO [VMA [FM [FC [TD [PHASEM [PHASEC]]]]]]");
    return std::make_shared<devices::AmWaveform>(a[0], a[1], arg(2, [] { return 1.0; }),
                                                 arg(3, [&] { return 5.0 / tran().second; }),
                                                 arg(4, [&] { return 500.0 / tran().second; }), arg(5, zero),
                                                 arg(6, zero), arg(7, zero));
}

// R=<time> and TD=<delay> after a PWL: the time from which it repeats (-1:
// it does not), and how much later all of it comes
struct PwlOptions {
    std::optional<Real> repeat_from;
    Real delay = 0.0;
};

// Whether the token is an option of a PWL, whose value then is set
static bool read_pwl_option(const std::string& token, PwlOptions& options, ParseState& state) {
    const auto equal = token.find('=');
    if (equal == std::string::npos) return false;
    const auto name = token.substr(0, equal);
    if (util::equals_icase(name, "TD")) {
        options.delay = read_element_value(token.substr(equal + 1), state);
        return true;
    }
    if (!util::equals_icase(name, "R")) return false;
    const Real from = read_element_value(token.substr(equal + 1), state);
    options.repeat_from = from < -0.5 ? std::nullopt : std::optional(from);
    return true;
}

static std::shared_ptr<const devices::Waveform> make_pwl(const std::vector<Real>& a, const PwlOptions& options,
                                                         std::size_t line) {
    if (a.size() < 2 || a.size() % 2 != 0) {
        throw ParseError(fmt::format("PWL takes pairs of time and value ({} numbers given)",
                                     a.size()),
                         line);
    }
    std::vector<std::pair<Real, Real>> points;
    for (std::size_t k = 0; k < a.size(); k += 2) {
        if (!points.empty() && a[k] < points.back().first) {
            throw ParseError("PWL times must not decrease", line);
        }
        points.emplace_back(a[k], a[k + 1]);
    }
    try {
        return std::make_shared<devices::PWLWaveform>(std::move(points), options.delay, options.repeat_from);
    } catch (const std::invalid_argument& e) {
        throw ParseError(e.what(), line);
    }
}

// Only shapes with an omitted timing argument retain their original
// parameters. All runs use the same builder as an explicit .TRAN card.
class TimedSourceWaveform final : public devices::Waveform {
public:
    TimedSourceWaveform(std::string keyword, std::vector<Real> args, LineNumber line,
                        std::shared_ptr<const devices::Waveform> reference)
        : keyword_(std::move(keyword)), args_(std::move(args)), line_(std::move(line)),
          reference_(std::move(reference)) {}

    void resolve_reference(const SimulationConfig& config) {
        const SourceTimes times = config.tran_requested
            ? SourceTimes{config.transient.initial_step, config.transient.end_time}
            : SourceTimes{0.0, std::numeric_limits<Real>::infinity()};
        reference_ = build_source_waveform(keyword_, args_, line_, config.tran_requested, [&] { return times; });
    }
    std::shared_ptr<const devices::Waveform> for_transient(Real step, Real stop, std::uint64_t) const override {
        try {
            return build_source_waveform(keyword_, args_, line_, true, [&] { return SourceTimes{step, stop}; });
        } catch (const ParseError& error) {
            throw line_.source->placed(error);  // the parser has returned long ago
        }
    }
    const devices::Waveform& reference_shape() const override {
        if (!reference_) throw ParseError("Source timing has not been resolved", line_);
        return *reference_;
    }
    Real evaluate(Real time) const override { return reference_shape().evaluate(time); }
    void breakpoints(Real stop, std::size_t periods, std::vector<Real>& out) const override {
        reference_shape().breakpoints(stop, periods, out);
    }

private:
    std::string keyword_;
    std::vector<Real> args_;
    LineNumber line_;
    std::shared_ptr<const devices::Waveform> reference_;
};

void resolve_source_times(const std::vector<std::shared_ptr<TimedSourceWaveform>>& sources,
                          const SimulationConfig& config) {
    for (const auto& source : sources) source->resolve_reference(config);
}

static std::shared_ptr<const devices::Waveform> make_waveform(const std::string& keyword,
                                                              const std::vector<Real>& args,
                                                              ParseState& state) {
    struct AwaitControlTimes {};
    bool uses_times = false;
    auto times = [&]() -> SourceTimes {
        uses_times = true;
        if (state.config->tran_requested) {
            return {state.config->transient.initial_step, state.config->transient.end_time};
        }
        if (!state.resolving_deferred) {
            throw UnresolvedDefinition(keyword + " takes the defaults of its arguments from .TRAN",
                                       state.line_number);
        }
        if (state.pending_source_times) throw AwaitControlTimes{};
        return {0.0, std::numeric_limits<Real>::infinity()};
    };
    std::shared_ptr<const devices::Waveform> reference;
    try {
        reference = build_source_waveform(keyword, args, state.line_number, state.config->tran_requested, times);
    } catch (const AwaitControlTimes&) {
        // Complete the nominal shape once the selected control analyses are known.
    }
    if (!uses_times) return reference;
    auto timed = std::make_shared<TimedSourceWaveform>(keyword, args, state.line_number, reference);
    if (!reference) state.pending_source_times->push_back(timed);
    return timed;
}

static SourceSpecification parse_source_specification(const std::vector<std::string>& tokens,
                                                      std::size_t idx, ParseState& state) {
    auto read_value = [&](const std::string& token) { return read_element_value(token, state); };
    SourceSpecification spec;
    while (idx < tokens.size()) {
        const std::string& token = tokens[idx];
        std::string keyword;
        if (util::equals_icase(token, "DC")) {
            ++idx;
            spec.dc_given = true;
            spec.dc_value = 0.0;  // DC without a number is 0
            if (idx < tokens.size() && util::is_value_token(tokens[idx])) {
                spec.dc_value = read_value(tokens[idx++]);
            }
        } else if (util::equals_icase(token, "AC")) {
            idx = util::read_ac_input(tokens, idx, spec.ac, read_value);
        } else if (auto* input = distortion_input(token, spec)) {
            idx = util::read_ac_input(tokens, idx, input->emplace(), read_value, token);
        } else if (is_waveform_keyword(token, keyword)) {
            if (spec.waveform) {
                throw ParseError("A source takes one transient waveform", state.line_number);
            }
            // The text from the keyword to its closing parenthesis, or to the
            // next DC, AC, DISTOF1, DISTOF2, PORTNUM or Z0 when there are no parentheses
            std::string text;
            PwlOptions pwl;
            const auto pwl_option = [&] {
                return keyword == "PWL" && idx < tokens.size() && read_pwl_option(tokens[idx], pwl, state);
            };
            int depth = 0;
            bool parenthesized = false;
            for (; idx < tokens.size(); ++idx) {
                if (!text.empty() && !parenthesized &&
                    (util::equals_icase(tokens[idx], "DC") || util::equals_icase(tokens[idx], "AC") ||
                     distortion_input(tokens[idx], spec) || port_parameter(tokens[idx], spec) ||
                     parasitic_value(tokens[idx], spec) || pwl_option())) {
                    break;
                }
                text += (text.empty() ? "" : " ") + tokens[idx];
                for (char c : tokens[idx]) {
                    if (c == '(') { ++depth; parenthesized = true; }
                    if (c == ')') --depth;
                }
                if (parenthesized && depth == 0) {
                    ++idx;
                    break;
                }
            }
            if (parenthesized && depth != 0) {
                throw ParseError("Malformed " + keyword + " waveform (missing parentheses)",
                                 state.line_number);
            }
            std::string inside;
            if (parenthesized) {
                const auto open = text.find('(');
                inside = text.substr(open + 1, text.rfind(')') - open - 1);
            } else {
                inside = text.substr(std::min(text.find_first_of(" \t"), text.size()));
            }
            std::vector<Real> arguments;
            for (const auto& argument : split_waveform_arguments(inside)) {
                if (keyword == "PWL" && arguments.size() % 2 == 0 && !arguments.empty() && argument[0] == '+') {
                    spdlog::warn("Line {}: PWL: {} is a time from 0, as in ngspice; LTspice counts it from the point "
                                 "before", state.line_number, argument);
                }
                arguments.push_back(read_value(argument));
            }
            while (pwl_option()) ++idx;
            spec.waveform = keyword == "PWL" ? make_pwl(arguments, pwl, state.line_number)
                                             : make_waveform(keyword, arguments, state);
        } else if (auto* parameter = port_parameter(token, spec)) {
            // PORTNUM <number> and Z0 <ohm>, also with =, as in ngspice-47
            const auto equal = token.find('=');
            ++idx;
            if (equal == std::string::npos && idx == tokens.size()) {
                throw ParseError(token + " needs a value", state.line_number);
            }
            *parameter = read_value(equal == std::string::npos ? tokens[idx++] : token.substr(equal + 1));
        } else if (auto* parasitic = parasitic_value(token, spec)) {
            *parasitic = read_value(token.substr(token.find('=') + 1));
            ++idx;
        } else if (!spec.dc_given && util::is_value_token(token)) {
            spec.dc_value = read_value(token);
            spec.dc_given = true;
            ++idx;
        } else {
            throw ParseError("Unexpected '" + token + "' in the source", state.line_number);
        }
    }
    return spec;
}

static void parse_voltage_source_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state) {
    if (tokens.size() < 4) {
        throw ParseError("Invalid voltage source syntax", state.line_number);
    }
    const SourceSpecification spec = parse_source_specification(tokens, 3, state);
    // A port has the impedance Z0 and no other
    if (spec.port_number && spec.parasitics.any()) {
        throw ParseError(dev_name + ": a port (PORTNUM) takes no RSER or CPAR", state.line_number);
    }
    const auto [np, nn] = spec.parasitics.add(dev_name, tokens[1], tokens[2], state);
    if (spec.waveform) {
        state.circuit->add_voltage_source_with_waveform(dev_name, np, nn,
                                                        spec.dc_value, spec.dc_given,
                                                        spec.ac.magnitude, spec.ac.phase,
                                                        spec.waveform);
    } else {
        state.circuit->add_voltage_source(dev_name, np, nn, spec.dc_value,
                                          spec.ac.magnitude, spec.ac.phase);
    }
    std::static_pointer_cast<devices::VoltageSource>(state.circuit->get_device(dev_name))
        ->set_distortion_inputs(spec.distortion);
    if (spec.port_number) {
        make_port(dev_name, *spec.port_number, tokens[1], tokens[2], spec.z0.value_or(50.0), state);
    } else if (spec.z0) {
        spdlog::warn("Line {}: {}: Z0 is not used without PORTNUM", state.line_number, dev_name);
    }
    spdlog::debug("Added voltage source: {} {} {} DC={}V AC={}V∠{}°{}", dev_name, tokens[1],
                  tokens[2], spec.dc_value, spec.ac.magnitude, spec.ac.phase,
                  spec.waveform ? " with a waveform" : "");
}

static void parse_current_source_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state) {
    if (tokens.size() < 4) {
        throw ParseError("Invalid current source syntax", state.line_number);
    }
    const SourceSpecification spec = parse_source_specification(tokens, 3, state);
    if (spec.port_number || spec.z0) {
        throw ParseError("PORTNUM and Z0 belong to a voltage source", state.line_number);
    }
    if (spec.parasitics.any()) throw ParseError("RSER and CPAR belong to a voltage source", state.line_number);
    if (spec.waveform) {
        state.circuit->add_current_source_with_waveform(dev_name, tokens[1], tokens[2],
                                                        spec.dc_value, spec.dc_given,
                                                        spec.ac.magnitude, spec.ac.phase,
                                                        spec.waveform);
    } else {
        state.circuit->add_current_source(dev_name, tokens[1], tokens[2], spec.dc_value,
                                          spec.ac.magnitude, spec.ac.phase);
    }
    const auto source = std::static_pointer_cast<devices::CurrentSource>(state.circuit->get_device(dev_name));
    source->set_distortion_inputs(spec.distortion);
    source->set_parallel_copies(state.copies);
    spdlog::debug("Added current source: {} {} {} IDC={}A AC={}A∠{}°{}", dev_name, tokens[1],
                  tokens[2], spec.dc_value, spec.ac.magnitude, spec.ac.phase,
                  spec.waveform ? " with a waveform" : "");
}

// Takes the parameters of a .MODEL card one by one; those that are left are
// not used (warn_unused_card_names)
class CardParameters {
public:
    explicit CardParameters(const ModelDefinition* card) {
        if (card) left_ = card->params;
    }
    std::optional<Real> take(const std::string& name) {
        const auto node = left_.extract(name);
        return node ? std::optional(node.mapped()) : std::nullopt;
    }
    std::vector<std::string> unused() const {
        std::vector<std::string> names;
        for (const auto& [name, value] : left_) names.push_back(name);
        return names;
    }

private:
    std::map<std::string, Real> left_;
};

// An R, C or L line: its nodes, then the value, a .MODEL card or both, in
// either order, and NAME=value. What the line gives goes before the card. A
// token that begins like a number or with a brace is the value; any other is
// the name of a card.
static void parse_passive_device(const std::vector<std::string>& tokens, char letter, const std::string& dev_name,
                                 ParseState& state) {
    struct Kind {
        const char* what;
        DeviceType type;
        std::vector<std::string> value_names;  // on the line
    };
    static const std::map<char, Kind> kinds = {
        {'R', {"resistor", DeviceType::RESISTOR, {"r", "resistance"}}},
        {'C', {"capacitor", DeviceType::CAPACITOR, {"c", "cap", "capacitance"}}},
        {'L', {"inductor", DeviceType::INDUCTOR, {"l", "inductance"}}}};
    const Kind& kind = kinds.at(letter);
    const auto error = [&](const std::string& text) {
        return ParseError(fmt::format("{}: {}", dev_name, text), state.line_number);
    };
    if (tokens.size() < 4) throw ParseError(fmt::format("Invalid {} syntax", kind.what), state.line_number);

    const auto is_value = [](const std::string& token) {
        return util::is_digit(token[0]) || std::strchr("+-.{", token[0]) != nullptr;
    };
    const auto not_used = [&](const std::string& token) {
        warn_unused_token(state, dev_name, token);
    };
    std::optional<Real> value, tc1, tc2, tce, length, width, ac_resistance, initial_condition;
    Real scale = 1.0;
    bool noisy = true;
    std::string card_name;
    const ModelDefinition* card = nullptr;
    Parasitics parasitics(letter);
    for (std::size_t i = 3; i < tokens.size(); ++i) {
        if (is_part_data(tokens, i)) continue;
        const std::string& token = tokens[i];
        const std::size_t equals = token.find('=');
        if (equals == std::string::npos || token[0] == '{') {
            if (!is_value(token) && !card) {
                card_name = util::to_upper_copy(token);
                card = state.config->find_model(token);
                if (!card) {
                    throw UnresolvedDefinition(fmt::format("Undefined {} model: {}", kind.what, token),
                                               state.line_number);
                }
                if (card->device_type != kind.type) throw error(fmt::format("{} is not a {} model", token, kind.what));
            } else if (is_value(token) && !value) {
                value = read_element_value(token, state);
            } else {
                not_used(token);
            }
            continue;
        }
        const std::string name = util::to_lower_copy(token.substr(0, equals));
        const std::string text = token.substr(equals + 1);
        const auto number = [&] { return read_element_value(text, state); };
        const bool sized = letter != 'L';  // has a length and a width
        if (std::ranges::find(kind.value_names, name) != kind.value_names.end()) {
            if (value) throw error("the value is given twice");
            value = number();
        } else if (name == "tc") {
            // TC=<tc1> [<tc2>], with a blank or a comma between them
            std::string both = text;
            while (i + 1 < tokens.size() && tokens[i + 1].find('=') == std::string::npos &&
                   (is_value(tokens[i + 1]) || tokens[i + 1][0] == ',')) {
                both += " " + tokens[++i];
            }
            int depth = 0;
            for (char& c : both) {
                depth += (c == '{') - (c == '}');
                if (c == ',' && depth == 0) c = ' ';
            }
            const auto coefficients = util::split_netlist_tokens(both);
            if (coefficients.empty() || coefficients.size() > 2) throw error("TC takes one or two coefficients");
            tc1 = read_element_value(coefficients[0], state);
            if (coefficients.size() == 2) tc2 = read_element_value(coefficients[1], state);
        } else if (name == "tc1") {
            tc1 = number();
        } else if (name == "tc2") {
            tc2 = number();
        } else if (name == "tce" && letter == 'R') {
            tce = number();
        } else if (name == "scale") {
            scale = number();
            if (!(scale > 0.0) || !std::isfinite(scale)) throw error("SCALE must be positive");
        } else if (name == "l" && sized) {
            length = number() * state.config->size_scale;
        } else if (name == "w" && sized) {
            width = number() * state.config->size_scale;
        } else if (name == "ac" && letter == 'R') {
            ac_resistance = number();
        } else if ((name == "noisy" || name == "noise") && letter == 'R') {
            noisy = number() != 0.0;
        } else if (name == "ic" && letter != 'R') {
            initial_condition = number();
        } else if (auto* parasitic = letter == 'R' ? nullptr : parasitics.find(name)) {
            *parasitic = number();
        } else {
            not_used(token);
        }
    }

    CardParameters parameters(card);
    devices::ValueScaling scaling;
    scaling.scale = scale;
    scaling.tnom = state.default_tnom_kelvin();
    if (const auto tnom = parameters.take("tnom")) scaling.tnom = core::celsius_to_kelvin(*tnom);
    const auto line_or_card = [&](const std::optional<Real>& line, const char* name) {
        const auto of_card = parameters.take(name);
        return line ? line : of_card;
    };
    if (letter == 'R') {
        // TC1R and TC2R are the same two
        for (const auto& [name, coefficient] : {std::pair{"tc1r", &tc1}, {"tc2r", &tc2}}) {
            const auto of_card = parameters.take(name);
            if (!*coefficient) *coefficient = of_card;
        }
    }
    scaling.tc1 = line_or_card(tc1, "tc1").value_or(0.0);
    scaling.tc2 = line_or_card(tc2, "tc2").value_or(0.0);

    // The length and the width less what the process takes from them; nothing
    // without a length, or when nothing asks for it
    struct Size {
        Real length, width;
    };
    const auto effective_size = [&](bool needed) -> std::optional<Size> {
        const auto l = line_or_card(length, letter == 'R' ? "l" : "defl");
        const auto default_width = parameters.take("defw");
        auto w = letter == 'R' ? line_or_card(width, "w") : width;
        if (!w) w = default_width;
        Real shorter = parameters.take("short").value_or(0.0);
        Real narrower = parameters.take("narrow").value_or(0.0);
        if (letter == 'R') {
            // Of each of the two sides
            shorter += 2.0 * parameters.take("dlr").value_or(0.0);
            narrower += 2.0 * parameters.take("dw").value_or(0.0);
        }
        if (!l || !needed) return std::nullopt;
        if (!w) {
            w = 1e-6;
            if (state.warned_card_names.insert(card_name + ": defw").second) {
                spdlog::warn("{} model {}: neither W nor DEFW is given; the width is 1 um", kind.what, card_name);
            }
        }
        const Size size{*l - shorter, *w - narrower};
        if (!(size.length > 0.0 && size.width > 0.0)) throw error("the length and the width must be positive");
        return size;
    };

    const auto [np, nn] = parasitics.add(dev_name, tokens[1], tokens[2], state);
    const auto require_value = [&] {
        if (!value) throw error(fmt::format("no value: neither the line nor a {} model gives one", kind.what));
    };
    const auto added = [&]<typename T>(std::type_identity<T>) {
        return std::static_pointer_cast<T>(state.circuit->get_device(dev_name));
    };
    if (letter == 'R') {
        if (const auto of_card = parameters.take("tce"); of_card && !tce) tce = of_card;
        scaling.tce = tce;
        const auto sheet = parameters.take("rsh");
        // KF |I|^AF / (W^WF L^LF f^EF)
        Real kf = parameters.take("kf").value_or(0.0);
        const auto size = effective_size((!value && sheet) || kf > 0.0);
        auto of_card = parameters.take("r");
        if (const auto res = parameters.take("res")) of_card = res;
        if (!value) value = size && sheet ? *sheet * size->length / size->width : of_card;
        const Real af = parameters.take("af").value_or(1.0);
        const Real ef = parameters.take("ef").value_or(1.0);
        const Real wf = parameters.take("wf").value_or(1.0);
        const Real lf = parameters.take("lf").value_or(1.0);
        if (size) kf /= std::pow(size->width, wf) * std::pow(size->length, lf);
        require_value();
        state.circuit->add_resistor(dev_name, np, nn, *value);
        const auto resistor = added(std::type_identity<devices::Resistor>{});
        resistor->set_scaling(scaling);
        if (ac_resistance) resistor->set_ac_resistance(*ac_resistance);
        resistor->set_flicker_noise(kf, af, ef);
        resistor->set_noisy(noisy);
    } else if (letter == 'C') {
        const auto of_card = parameters.take("cap");
        // COX and CAPSW are CJ and CJSW in ngspice-47
        const auto either = [&](const char* name, const char* other) {
            const auto value = parameters.take(name);
            return value ? value : parameters.take(other);
        };
        const auto bottom = either("cj", "cox");
        const Real sidewall = either("cjsw", "capsw").value_or(0.0);
        const auto thickness = parameters.take("thick");
        const Real permittivity = core::OXIDE_PERMITTIVITY * parameters.take("di").value_or(3.9) / 3.9;
        if (!value) value = of_card;
        const auto size = effective_size(!value && (bottom || sidewall != 0.0 || thickness));
        if (!value && size) {
            if (thickness && !(*thickness > 0.0)) throw error("THICK must be positive");
            const Real per_area = bottom ? *bottom : thickness ? permittivity / *thickness : 0.0;
            value = per_area * size->length * size->width + 2.0 * sidewall * (size->length + size->width);
        }
        require_value();
        state.circuit->add_capacitor(dev_name, np, nn, *value, initial_condition);
        added(std::type_identity<devices::Capacitor>{})->set_scaling(scaling);
    } else {
        const auto of_card = parameters.take("ind");
        if (!value) value = of_card;
        require_value();
        state.circuit->add_inductor(dev_name, np, nn, *value, initial_condition);
        added(std::type_identity<devices::Inductor>{})->set_scaling(scaling);
    }
    state.circuit->get_device(dev_name)->set_parallel_copies(state.copies);
    if (card) {
        std::string what = kind.what;
        what[0] = util::to_upper(what[0]);
        warn_unused_card_names(state, what + " model " + card_name, parameters.unused());
    }
    spdlog::debug("Added {}: {} {} {} {}", kind.what, dev_name, np, nn, *value);
}

std::optional<PolyForm> read_poly_form(const std::vector<std::string>& tokens, char letter,
                                       std::size_t line_number) {
    if (tokens.size() < 4 ||
        !(util::starts_with_icase(tokens[3], "POLY(") || util::equals_icase(tokens[3], "POLY"))) {
        return std::nullopt;
    }
    // POLY(<n>), or POLY followed by (<n>)
    std::size_t next = 4;
    std::string dimension = tokens[3].substr(4);
    if (dimension.empty() && next < tokens.size()) {
        dimension = tokens[next++];
    }
    if (dimension.size() < 3 || dimension.front() != '(' || dimension.back() != ')') {
        throw ParseError(fmt::format("{}: POLY needs its dimension, POLY(<n>)", tokens[0]), line_number);
    }
    dimension = dimension.substr(1, dimension.size() - 2);
    std::size_t end = 0;
    long n = 0;
    try {
        n = std::stol(dimension, &end);
    } catch (const std::exception&) {
        end = 0;
    }
    if (end != dimension.size() || n < 1 || n > 64) {
        throw ParseError(fmt::format("{}: the dimension of POLY must be a whole number from 1 to 64, not '{}'",
                                     tokens[0], dimension),
                         line_number);
    }
    PolyForm form;
    form.dimension = static_cast<std::size_t>(n);
    form.tokens = {tokens[0], tokens[1], tokens[2], fmt::format("POLY({})", n)};
    const std::size_t controls = (letter == 'E' || letter == 'G') ? 2 * form.dimension : form.dimension;
    // Controls, with the parentheses and commas of (<a>,<b>) taken away
    while (form.tokens.size() < 4 + controls && next < tokens.size()) {
        std::string token = tokens[next++];
        for (char& c : token) {
            if (c == '(' || c == ')' || c == ',') {
                c = ' ';
            }
        }
        std::istringstream words(token);
        for (std::string word; words >> word;) {
            form.tokens.push_back(word);
        }
    }
    if (form.tokens.size() != 4 + controls) {
        throw ParseError(fmt::format("{}: POLY({}) needs {} {}", tokens[0], n, controls,
                                     (letter == 'E' || letter == 'G') ? "controlling nodes"
                                                                      : "controlling voltage sources"),
                         line_number);
    }
    form.first_coefficient = form.tokens.size();
    form.tokens.insert(form.tokens.end(), tokens.begin() + static_cast<std::ptrdiff_t>(next), tokens.end());
    return form;
}

// A controlled source in the POLY form as a B source of its polynomial, as
// SPICE defines it: with the controls x1 ... xn (the voltages V(a,b) of E
// and G, the currents I(V) of F and H), the coefficients are those of 1,
// then x1 ... xn, then the products of two, x1 x1, x1 x2, ... x1 xn, x2 x2,
// ..., then of three, and so on: every product of a degree, its factors in
// increasing order, in lexicographic order. ngspice-45.2 gives these values
// (run 2026-11-28), and stops on a single coefficient, as this does. E and H
// are voltage-form B sources, G and F current-form ones, with the signs of
// the linear forms. The polynomial is the B source's expression, evaluated
// and differentiated by BehavioralSource in every analysis.
static void parse_poly_controlled_source(const PolyForm& form, char letter, ParseState& state) {
    const std::vector<std::string>& tokens = form.tokens;
    std::vector<std::string> controls;
    for (std::size_t k = 0; k < form.dimension; ++k) {
        if (letter == 'E' || letter == 'G') {
            controls.push_back(fmt::format("V({},{})", tokens[4 + 2 * k], tokens[5 + 2 * k]));
        } else {
            const std::string& source = tokens[4 + k];
            if (element_letter(source) != 'V') {
                throw ParseError(fmt::format("{}: POLY control '{}' must be a voltage source (V<name>)",
                                             tokens[0], source),
                                 state.line_number);
            }
            // The current of one of the instance's copies
            controls.push_back(state.instance_copies == 1.0
                                   ? fmt::format("I({})", source)
                                   : fmt::format("(I({})/{:.17g})", source, state.instance_copies));
        }
    }
    std::vector<Real> coefficients;
    for (std::size_t k = form.first_coefficient; k < tokens.size(); ++k) {
        coefficients.push_back(read_element_value(tokens[k], state));
        if (letter == 'G' || letter == 'F') coefficients.back() *= state.copies;
    }
    if (coefficients.size() < 2) {
        throw ParseError(fmt::format("{}: POLY needs at least two coefficients", tokens[0]),
                         state.line_number);
    }
    // The terms in order: each a list of control indices, nondecreasing
    std::string expression;
    std::vector<std::size_t> factors;  // the present term; empty is the constant
    for (const Real coefficient : coefficients) {
        if (coefficient != 0.0) {
            std::string term = fmt::format("({:.17g})", coefficient);
            for (const std::size_t f : factors) {
                term += "*" + controls[f];
            }
            expression += (expression.empty() ? "" : " + ") + term;
        }
        // The next term: the last factor that can grow does, and those after
        // it take its value; when none can, the degree grows
        std::size_t k = factors.size();
        while (k > 0 && factors[k - 1] + 1 == form.dimension) {
            --k;
        }
        if (k == 0) {
            factors.assign(factors.size() + 1, 0);
        } else {
            const std::size_t value = factors[k - 1] + 1;
            for (std::size_t j = k - 1; j < factors.size(); ++j) {
                factors[j] = value;
            }
        }
    }
    if (expression.empty()) {
        expression = "0";
    }
    const BehavioralSourceType type = (letter == 'E' || letter == 'H') ? BehavioralSourceType::VOLTAGE
                                                                       : BehavioralSourceType::CURRENT;
    state.circuit->add_behavioral_source(
        tokens[0], tokens[1], tokens[2], type, expression, state.config->global_funcs,
        state.function_parameters ? *state.function_parameters : state.config->global_params);
    spdlog::debug("Added {} in the POLY form as {} = {}", tokens[0],
                  type == BehavioralSourceType::VOLTAGE ? "V" : "I", expression);
}

// The POLY form, if the line is in it; true if it was
static bool parse_if_poly_form(const std::vector<std::string>& tokens, char letter, ParseState& state) {
    if (const auto form = read_poly_form(tokens, letter, state.line_number)) {
        parse_poly_controlled_source(*form, letter, state);
        return true;
    }
    return false;
}

// The forms of E and G that are not read here: the gates of ngspice's manual
// (section 5.2.7), and VALUE, VOL, CUR, TABLE, LAPLACE and FREQ without a
// complete expression (circuit::behavioral_lines)
static void refuse_other_forms(const std::vector<std::string>& tokens, std::size_t line_number) {
    if (tokens.size() < 4) return;
    const auto end = std::find_if_not(tokens[3].begin(), tokens[3].end(),
                                      [](char c) { return util::is_alpha(c); });
    const std::string word = util::to_upper_copy(std::string(tokens[3].begin(), end));
    const bool a_node = end == tokens[3].end() && tokens.size() == 6 && tokens[4].front() != '{';
    if (a_node) return;
    const auto refuse = [&](const std::string& why) {
        throw ParseError(fmt::format("{}: {}", tokens[0], why), line_number);
    };
    for (const std::string_view form : {"AND", "OR", "NAND", "NOR"}) {
        if (word == form) refuse(fmt::format("the form {} is not supported", word));
    }
    for (const std::string_view form : {"VALUE", "VOL", "CUR"}) {
        if (word == form) refuse(fmt::format("write {}={{<expression>}}", word));
    }
    if (word == "LAPLACE") refuse("write LAPLACE {<expression>} {<function of s>}");
    if (word == "FREQ") refuse("write FREQ {<expression>} = [DB|MAG] [DEG|RAD] [R_I] (<f0>,<m0>,<p0>) (<f1>,<m1>,<p1>) ...");
    if (word == "TABLE") refuse("write TABLE {<expression>} = (<x0>,<y0>) (<x1>,<y1>) ...");
}

// The tokens of an E, F, G or H line after its last value
static void warn_after_value(const std::vector<std::string>& tokens, std::size_t used, ParseState& state) {
    for (std::size_t k = used; k < tokens.size(); ++k) {
        warn_unused_token(state, tokens[0], tokens[k]);
    }
}

static void parse_vcvs_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state) {
    // VCVS: E<name> <n+> <n-> <nc+> <nc-> <gain>
    if (parse_if_poly_form(tokens, 'E', state)) {
        return;
    }
    refuse_other_forms(tokens, state.line_number);
    if (tokens.size() < 6) {
        throw ParseError("Invalid VCVS syntax (E<name> <n+> <n-> <nc+> <nc-> <gain>)", state.line_number);
    }
    std::string np = tokens[1];
    std::string nn = tokens[2];
    std::string ncp = tokens[3];
    std::string ncn = tokens[4];
    std::string gain_str = tokens[5];

    const Real gain = read_element_value(gain_str, state);

    warn_after_value(tokens, 6, state);
    state.circuit->add_vcvs(dev_name, np, nn, ncp, ncn, gain);
    spdlog::debug("Added VCVS: {} np={} nn={} ncp={} ncn={} gain={}",
                 dev_name, np, nn, ncp, ncn, gain);
}

static void parse_cccs_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state) {
    // CCCS: F<name> <n+> <n-> V<control> <gain>
    if (parse_if_poly_form(tokens, 'F', state)) {
        return;
    }
    if (tokens.size() < 5) {
        throw ParseError("Invalid CCCS syntax (F<name> <n+> <n-> V<control> <gain>)", state.line_number);
    }
    std::string np = tokens[1];
    std::string nn = tokens[2];
    std::string control_vsource = tokens[3];
    std::string gain_str = tokens[4];

    // The control is a voltage source, whose name starts with V (in a
    // subcircuit its last part does, X1.Vs); resolve_controlled_source_references
    // checks the device too
    if (element_letter(control_vsource) != 'V') {
        throw ParseError("CCCS control must reference a voltage source (V<name>)", state.line_number);
    }

    // In an instance of M copies the control is the current of all of them
    const Real gain = read_element_value(gain_str, state) * (state.copies / state.instance_copies);

    warn_after_value(tokens, 5, state);
    state.circuit->add_cccs(dev_name, np, nn, control_vsource, gain);
    spdlog::debug("Added CCCS: {} np={} nn={} control={} gain={}",
                 dev_name, np, nn, control_vsource, gain);
}

static void parse_vccs_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state) {
    // VCCS: G<name> <n+> <n-> <nc+> <nc-> <transconductance>
    if (parse_if_poly_form(tokens, 'G', state)) {
        return;
    }
    refuse_other_forms(tokens, state.line_number);
    if (tokens.size() < 6) {
        throw ParseError("Invalid VCCS syntax (G<name> <n+> <n-> <nc+> <nc-> <Gm>)", state.line_number);
    }
    std::string np = tokens[1];
    std::string nn = tokens[2];
    std::string ncp = tokens[3];
    std::string ncn = tokens[4];
    std::string gm_str = tokens[5];

    const Real transconductance = read_element_value(gm_str, state) * state.copies;

    warn_after_value(tokens, 6, state);
    state.circuit->add_vccs(dev_name, np, nn, ncp, ncn, transconductance);
    spdlog::debug("Added VCCS: {} np={} nn={} ncp={} ncn={} Gm={}S",
                 dev_name, np, nn, ncp, ncn, transconductance);
}

static void parse_ccvs_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state) {
    // CCVS: H<name> <n+> <n-> V<control> <transresistance>
    if (parse_if_poly_form(tokens, 'H', state)) {
        return;
    }
    if (tokens.size() < 5) {
        throw ParseError("Invalid CCVS syntax (H<name> <n+> <n-> V<control> <H>)", state.line_number);
    }
    std::string np = tokens[1];
    std::string nn = tokens[2];
    std::string control_vsource = tokens[3];
    std::string h_str = tokens[4];

    // The control is a voltage source, whose name starts with V (in a
    // subcircuit its last part does, X1.Vs); resolve_controlled_source_references
    // checks the device too
    if (element_letter(control_vsource) != 'V') {
        throw ParseError("CCVS control must reference a voltage source (V<name>)", state.line_number);
    }

    // In an instance of M copies the control is the current of all of them
    const Real transresistance = read_element_value(h_str, state) / state.instance_copies;

    warn_after_value(tokens, 5, state);
    state.circuit->add_ccvs(dev_name, np, nn, control_vsource, transresistance);
    spdlog::debug("Added CCVS: {} np={} nn={} control={} H={}Ω",
                 dev_name, np, nn, control_vsource, transresistance);
}

static void parse_mutual_inductance_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state) {
    // Mutual Inductance: K<name> L<inductor1> L<inductor2> [L<inductor3> ...] <coupling_coefficient>
    // With more than two inductors each pair of them has this coefficient, as
    // in PSpice and LTspice
    std::size_t value = 1;
    // The names start with L (in a subcircuit their last parts do, X1.L1);
    // resolve_mutual_inductance_references checks the devices too
    while (value < tokens.size() && element_letter(tokens[value]) == 'L') ++value;
    if (value < 3 && value < tokens.size() && tokens.size() > 3) {
        throw ParseError(fmt::format("Mutual inductance must reference inductors (L<name>), not '{}'", tokens[value]),
                         state.line_number);
    }
    if (value < 3 || value >= tokens.size()) {
        throw ParseError("Invalid mutual inductance syntax (K<name> L<inductor1> L<inductor2> [L<inductor3> ...] <k>)",
                         state.line_number);
    }

    const Real coupling_coefficient = read_element_value(tokens[value], state);
    if (!(std::abs(coupling_coefficient) <= 1.0)) {
        throw ParseError(fmt::format("Coupling coefficient k={} out of range [-1, 1]", coupling_coefficient), state.line_number);
    }
    warn_after_value(tokens, value + 1, state);

    // Every pair is a device: K1, or K1#L1#L2, K1#L1#L3, ... of several
    for (std::size_t a = 1; a < value; ++a) {
        for (std::size_t b = a + 1; b < value; ++b) {
            const auto name = value == 3 ? dev_name : fmt::format("{}#{}#{}", dev_name, tokens[a], tokens[b]);
            state.circuit->add_mutual_inductance(name, tokens[a], tokens[b], coupling_coefficient);
        }
    }
}

static void parse_tline_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state) {
    // Lossless Transmission Line: T<name> <ap> <an> <bp> <bn> Z0=<value> TD=<value>
    // or F=<frequency> [NL=<length in wavelengths at F>] in the place of TD
    // Example: T1 1 0 2 0 Z0=50 TD=10NS
    if (tokens.size() < 5) {
        throw ParseError("Invalid transmission line syntax (T<name> <ap> <an> <bp> <bn> Z0=<value> TD=<value>, or F=<value> NL=<value> for TD)",
                         state.line_number);
    }

    std::string ap = tokens[1];
    std::string an = tokens[2];
    std::string bp = tokens[3];
    std::string bn = tokens[4];

    // Parse parameters
    Real z0 = 0.0;
    std::optional<Real> delay, frequency, wavelengths;
    bool has_z0 = false;

    for (std::size_t i = 5; i < tokens.size(); ++i) {
        std::string token = tokens[i];
        // Convert to uppercase for case-insensitive matching
        std::string token_upper = token;
        std::transform(token_upper.begin(), token_upper.end(), token_upper.begin(), util::to_upper);

        // Find '=' separator
        auto eq_pos = token_upper.find('=');
        const std::string param_name = token_upper.substr(0, eq_pos);
        const std::string param_value =
            eq_pos == std::string::npos ? "" : token.substr(eq_pos + 1);  // as written

        if (eq_pos != std::string::npos && (param_name == "Z0" || param_name == "ZO")) {
            z0 = read_element_value(param_value, state);
            has_z0 = true;
        } else if (eq_pos != std::string::npos && param_name == "TD") {
            delay = read_element_value(param_value, state);
        } else if (eq_pos != std::string::npos && param_name == "F") {
            frequency = read_element_value(param_value, state);
        } else if (eq_pos != std::string::npos && param_name == "NL") {
            wavelengths = read_element_value(param_value, state);
        } else {
            warn_unused_token(state, dev_name, token);
        }
    }

    // Validate required parameters
    if (!has_z0) {
        throw ParseError("Transmission line missing required parameter Z0 (characteristic impedance)", state.line_number);
    }
    if (!delay && !frequency) {
        throw ParseError("Transmission line missing required parameter TD (time delay), or F and NL", state.line_number);
    }
    // NL wavelengths of a wave of the frequency F, a quarter by default, as in
    // ngspice-47, where TD goes before both, too
    const Real td = delay ? *delay : wavelengths.value_or(0.25) / *frequency;
    if (z0 <= 0.0) {
        throw ParseError(fmt::format("Transmission line Z0={} must be positive", z0), state.line_number);
    }
    if (!(td > 0.0) || !std::isfinite(td)) {
        throw ParseError(delay ? fmt::format("Transmission line TD={} must be positive", td)
                               : "Transmission line F and NL must be positive",
                         state.line_number);
    }

    z0 /= state.instance_copies;
    state.circuit->add_tline_lossless(dev_name, ap, an, bp, bn, z0, td);
    spdlog::debug("Added TLineLossless: {} (A={},{}, B={},{}, Z0={} Ω, TD={} s)",
                 dev_name, ap, an, bp, bn, z0, td);
}

// A lossy line's values per unit length and its delay
struct LossyLineValues {
    Real r = 0.0;
    Real l = 0.0;
    Real c = 0.0;
    Real g = 0.0;
    Real td = 0.0;
};

// The values of an LTRA card, whose length LEN gives the delay LEN sqrt(L C).
// ngspice's controls of its own convolution (REL, ABS, COMPACTREL, ...) have
// no meaning here
static LossyLineValues read_ltra_card(const std::string& name, ParseState& state) {
    const ModelDefinition* model = state.config->find_model(name);
    if (!model) {
        throw UnresolvedDefinition(fmt::format("Undefined LTRA model: {}", name), state.line_number);
    }
    if (model->device_type != DeviceType::TLINE_LOSSY) {
        throw ParseError(fmt::format("Model {} is not of the type LTRA", name), state.line_number);
    }
    LossyLineValues line;
    Real length = 0.0;
    const std::map<std::string, Real*> known = {
        {"r", &line.r}, {"l", &line.l}, {"c", &line.c}, {"g", &line.g}, {"len", &length}};
    std::vector<std::string> unused;
    for (const auto& [key, value] : model->params) {
        if (const auto it = known.find(key); it != known.end()) {
            *it->second = value;
        } else {
            unused.push_back(util::to_upper_copy(key));
        }
    }
    warn_unused_card_names(state, fmt::format("Model {}", name), unused);
    if (!(line.l > 0.0) || !(line.c > 0.0) || !(length > 0.0)) {
        throw ParseError(fmt::format("Model {}: L, C and LEN must be above 0 (a line without L or C is not "
                                     "supported)", name),
                         state.line_number);
    }
    line.td = length * std::sqrt(line.l * line.c);
    return line;
}

static void parse_lossy_line_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state) {
    // Lossy Transmission Line (O-element):
    // O<name> <ap> <an> <bp> <bn> R=<r> L=<l> C=<c> G=<g> TD=<td>
    // O<name> <ap> <an> <bp> <bn> <LTRA model>
    if (tokens.size() < 6) {
        throw ParseError("Invalid O-line syntax (O<name> <ap> <an> <bp> <bn> R= L= C= G= TD=, or the name of an "
                         "LTRA model)", state.line_number);
    }

    LossyLineValues line;
    if (tokens[5].find('=') == std::string::npos) {
        line = read_ltra_card(tokens[5], state);
        for (std::size_t i = 6; i < tokens.size(); ++i) warn_unused_token(state, dev_name, tokens[i]);
    } else {
        const std::map<std::string, Real*> known = {
            {"R", &line.r}, {"L", &line.l}, {"C", &line.c}, {"G", &line.g}, {"TD", &line.td}};
        for (std::size_t i = 5; i < tokens.size(); ++i) {
            const auto eq_pos = tokens[i].find('=');
            const auto it = known.find(util::to_upper_copy(tokens[i].substr(0, eq_pos)));
            if (eq_pos != std::string::npos && it != known.end()) {
                *it->second = read_element_value(tokens[i].substr(eq_pos + 1), state);
            } else {
                warn_unused_token(state, dev_name, tokens[i]);
            }
        }
        if (!(line.td > 0.0)) {
            throw ParseError("O-line missing or invalid TD (>0 required)", state.line_number);
        }
    }

    line.r /= state.instance_copies;
    line.l /= state.instance_copies;
    line.c *= state.instance_copies;
    line.g *= state.instance_copies;
    state.circuit->add_tline_lossy(dev_name, tokens[1], tokens[2], tokens[3], tokens[4],
                                   line.r, line.l, line.c, line.g, line.td);
}

static void parse_subcircuit_instance_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state) {
    // Subcircuit instance: X<name> <node1> <node2> ... <subcircuit_type> [PARAM=VALUE ...]
    // Syntax: X1 in out VCC GND OPAMP GAIN=10
    if (tokens.size() < 2) {
        throw ParseError("Invalid subcircuit instance syntax: X<name> <nodes...> <subcircuit_type>",
                        state.line_number);
    }

    std::string instance_name = dev_name;

    const circuit::InstanceLineParts parts = circuit::split_instance_line(tokens);
    if (parts.type.empty()) {
        throw ParseError("Missing subcircuit type in X device", state.line_number);
    }
    if (!state.circuit->subcircuits().has_subcircuit(parts.type)) {
        throw UnresolvedDefinition(
            fmt::format("Subcircuit instance '{}' references undefined subcircuit type '{}'",
                        instance_name, parts.type),
            state.line_number);
    }
    const std::string& subcircuit_type = parts.type;
    const std::vector<std::string>& connected_nodes = parts.nodes;
    for (const auto& node : connected_nodes) circuit::require_node_name(node);

    std::map<std::string, Real> instance_params;
    for (const auto& [param_name, param_value_str] : parts.assignments) {
        const Real param_value = read_element_value(param_value_str, state);
        instance_params[param_name] = param_value;
    }

    // A misspelt name changes nothing in the body: say so once per subcircuit.
    // The bodies of .FUNC functions see the parameters too.
    const auto& definition = state.circuit->subcircuits().get_subcircuit(subcircuit_type);
    const auto& functions = state.config->global_funcs;
    for (const auto& [param_name, value] : instance_params) {
        const bool used = param_name == "M" || state.circuit->subcircuits().reads_parameter(subcircuit_type, param_name) ||
            std::any_of(functions.begin(), functions.end(), [&name = param_name](const auto& function) {
                return util::reads_name(function.second, name);
            });
        if (!used && state.warned_card_names.insert("X " + definition.name + ": " + param_name).second) {
            spdlog::warn("Line {}: {}: {} is not used: subcircuit {} has no parameter of this name",
                         state.line_number, instance_name, param_name, definition.name);
        }
    }

    // Create subcircuit instance
    circuit::SubcircuitInstance instance(instance_name, subcircuit_type, connected_nodes, state.line_number);
    instance.instance_params = instance_params;
    // M: so many copies of the subcircuit in parallel, unless M is a
    // parameter that the subcircuit declares
    instance.copies = state.instance_copies;
    if (const auto m = instance_params.find("M");
        m != instance_params.end() && !definition.has_parameter("M")) {
        instance.copies *= require_copies(m->second, instance_name, state);
        if (is_left_out(instance.copies, instance_name, state)) return;
    }

    // Add to circuit
    state.circuit->subcircuits().add_instance(instance);

    spdlog::debug("Added subcircuit instance: {} type={}, nodes={}, params={}",
                 instance_name, subcircuit_type, connected_nodes.size(), instance_params.size());
}

// Read the two bracketed port vectors. Brackets can touch the pin names
// or be separated from them by whitespace.
std::array<std::vector<std::string>, 2> bridge_pins(
        const std::vector<std::string>& tokens, std::size_t line) {
    auto bad = [&] { return ParseError("Expected Aname [inputs] [outputs] model", line); };
    if (tokens.size() < 3) throw bad();
    std::string pins;
    for (auto it = tokens.begin() + 1; it != tokens.end() - 1; ++it) {
        pins += *it;
        pins += ' ';
    }
    std::array<std::vector<std::string>, 2> groups;
    std::size_t pos = 0;
    for (auto& group : groups) {
        pos = pins.find_first_not_of(' ', pos);
        if (pos == std::string::npos || pins[pos++] != '[') throw bad();
        while (true) {
            pos = pins.find_first_not_of(' ', pos);
            if (pos == std::string::npos || pins[pos] == '[') throw bad();
            if (pins[pos] == ']') { ++pos; break; }
            const auto end = pins.find_first_of(" []", pos);
            group.push_back(pins.substr(pos, end - pos));
            pos = end;
        }
        if (group.empty()) throw bad();
    }
    if (pins.find_first_not_of(' ', pos) != std::string::npos || groups[0].size() != groups[1].size())
        throw bad();
    return groups;
}

static void parse_bridge_device(const std::vector<std::string>& tokens, const std::string& name,
                                ParseState& state) {
    const auto pins = bridge_pins(tokens, state.line_number);
    const auto* model = state.config->find_model(tokens.back());
    if (!model) throw UnresolvedDefinition("Undefined bridge model: " + tokens.back(), state.line_number);
    state.circuit->add_bridge(name, pins[0], pins[1], *model);
}

#ifdef KIRIMASPICE_WITH_OSDI
static void parse_osdi_device(const std::vector<std::string>& tokens, const std::string& name,
                              ParseState& state) {
    const auto module = osdi_module_index(tokens, state.line_number);
    const std::vector<std::string> terminals(tokens.begin() + 1, tokens.begin() + module);
    std::vector<osdi::Setting> settings;
    for (std::size_t i = module + 1; i < tokens.size(); ++i) {
        const auto& token = tokens[i];
        const auto eq = token.find('=');
        settings.push_back({token.substr(0, eq), read_element_value(token.substr(eq + 1), state)});
    }
    state.circuit->add_osdi(name, *state.config->osdi_catalog, tokens[module],
                            terminals, settings, state.config->temperature);
}
#endif

// The letters of the elements the program simulates; an element of another
// letter is not dropped, since the circuit would then be another one
static bool is_element_letter(char letter) {
    return std::string_view("ABCDEFGHIJKLMOQRSTVWXYZ").find(letter) != std::string_view::npos;
}

ParseError unknown_element_letter(char letter, const std::string& name, std::size_t line) {
    return ParseError(fmt::format("Unknown element letter '{}' in '{}'; the elements are "
                                  "A B C D E F G H I J K L M O Q R S T V W X Y Z",
                                  letter, name),
                      line);
}

// The parameters that mean the same on every element line that takes them:
// M, the number of equal elements in parallel; TEMP, the element's own
// temperature in degrees Celsius; and DTEMP, its difference from the
// circuit's, which TEMP overrides, as in ngspice-47
struct CommonOptions {
    Real copies = 1.0;
    std::optional<Real> temperature;  // [K]
    Real temperature_difference = 0.0;
};

// Takes them from the tokens of the line. An M or Z line keeps its M, which
// its device takes with the M of the subcircuit instances around it.
static CommonOptions take_common_options(std::vector<std::string>& tokens, char letter,
                                         const std::string& name, ParseState& state) {
    const auto is_one_of = [letter](std::string_view letters) { return letters.find(letter) != std::string_view::npos; };
    const auto behavioral = circuit::behavioral_form(tokens, letter);
    const bool has_copies = is_one_of("RCLDQJIGF") || (behavioral && behavioral->kind != 'V');
    const bool has_temperature = is_one_of("RCLDQJMZ") || behavioral;
    CommonOptions options;
    std::vector<std::string> rest;
    for (auto& token : tokens) {
        const auto value = [&] { return read_element_value(token.substr(token.find('=') + 1), state); };
        if (has_copies && util::starts_with_icase(token, "M=")) {
            options.copies = require_copies(value(), name, state);
        } else if (has_temperature && util::starts_with_icase(token, "TEMP=")) {
            options.temperature = core::celsius_to_kelvin(value());
            if (!(*options.temperature > 0.0)) {
                throw ParseError(fmt::format("{}: TEMP must be above absolute zero", name), state.line_number);
            }
        } else if (has_temperature && util::starts_with_icase(token, "DTEMP=")) {
            options.temperature_difference = value();
        } else {
            if ((letter == 'M' || letter == 'Z') && util::starts_with_icase(token, "M=") && value() == 0.0) options.copies = 0.0;
            rest.push_back(std::move(token));
        }
    }
    if (letter == 'M' && state.instance_copies != 1.0) {
        Real copies = state.instance_copies;
        std::erase_if(rest, [&](const std::string& token) {
            if (!util::starts_with_icase(token, "M=")) return false;
            copies *= read_element_value(token.substr(2), state);
            return true;
        });
        rest.push_back(fmt::format("M={:.17g}", copies));
    }
    if (state.instance_copies != 1.0 && (letter == 'A' || letter == 'N' || letter == 'Y' || (letter == 'S' && !is_switch_line(rest)))) {
        throw ParseError(fmt::format("{}: a subcircuit instance with M cannot hold this element; write M instances", name),
                         state.line_number);
    }
    tokens = std::move(rest);
    return options;
}

// Parse an element line of the given type letter and name: the type is the
// first letter of the name on a line of the top level, and that of the
// element as written in a subcircuit body, whose name is then X1.R1
// (BodyLineReader). A line whose model or subcircuit comes later is deferred.
void parse_element(const std::vector<std::string>& line_tokens, char dev_type,
                   const std::string& dev_name, const std::string& line,
                   ParseState& state) {
    if (!is_element_letter(dev_type) && !(dev_type == 'N' && state.config->osdi_catalog)) {
        throw unknown_element_letter(dev_type, dev_name, state.line_number);
    }
    try {
        std::vector<std::string> tokens = line_tokens;
        const CommonOptions options = take_common_options(tokens, dev_type, dev_name, state);
        if (is_left_out(options.copies, dev_name, state)) return;
        state.copies = state.instance_copies * options.copies;
        const std::size_t first_added = state.circuit->get_devices().size();
        const auto behavioral = circuit::behavioral_form(tokens, dev_type);
        if (behavioral) parse_behavioral_device(tokens, *behavioral, dev_name, state);
        else switch (dev_type) {
#ifdef KIRIMASPICE_WITH_OSDI
            case 'N': parse_osdi_device(tokens, dev_name, state); break;
#endif
            case 'A': parse_bridge_device(tokens, dev_name, state); break;
            case 'R': case 'C': case 'L': parse_passive_device(tokens, dev_type, dev_name, state); break;
            case 'B': throw ParseError("a B line needs V=<expression> or I=<expression> after its two nodes",
                                       state.line_number);
            case 'V': parse_voltage_source_device(tokens, dev_name, state); break;
            case 'I': parse_current_source_device(tokens, dev_name, state); break;
            case 'D': parse_diode_device(tokens, dev_name, state); break;
            case 'S': parse_scr_device(tokens, dev_name, state); break;
            case 'W': parse_current_switch_device(tokens, dev_name, state); break;
            case 'Y': parse_triac_device(tokens, dev_name, state); break;
            case 'Z': parse_mesfet_device(tokens, dev_name, state); break;
            case 'J': parse_jfet_device(tokens, dev_name, state); break;
            case 'Q': parse_bjt_device(tokens, dev_name, state); break;
            case 'M': parse_mosfet_device(tokens, dev_name, line, state); break;
            case 'E': parse_vcvs_device(tokens, dev_name, state); break;
            case 'F': parse_cccs_device(tokens, dev_name, state); break;
            case 'G': parse_vccs_device(tokens, dev_name, state); break;
            case 'H': parse_ccvs_device(tokens, dev_name, state); break;
            case 'K': parse_mutual_inductance_device(tokens, dev_name, state); break;
            case 'T': parse_tline_device(tokens, dev_name, state); break;
            case 'O': parse_lossy_line_device(tokens, dev_name, state); break;
            case 'X': parse_subcircuit_instance_device(tokens, dev_name, state); break;
            default:
                break;  // rejected above
        }
        // The devices of the line: also the resistors of its contacts
        const auto& devices = state.circuit->get_devices();
        for (std::size_t i = first_added; i < devices.size(); ++i) {
            devices[i]->set_own_temperature(options.temperature, options.temperature_difference);
            devices[i]->set_netlist_line(state.line_number);
        }
    } catch (const UnresolvedDefinition& e) {
        if (!state.resolving_deferred) {
            state.deferred_elements.emplace_back(line, state.line_number);
            return;
        }
        throw ParseError(fmt::format("Error parsing device '{}': {}", dev_name, e.what()),
                       state.line_number);
    } catch (const std::exception& e) {
        throw ParseError(fmt::format("Error parsing device '{}': {}", dev_name, e.what()),
                       state.line_number);
    }
}

// Each V(node) and V(n1,n2) of a B expression with its nodes renamed by
// map_node, and each I(name) with its name renamed by map_name, V and I in
// either case (as CircuitGraph's rewrite_node_voltages reads them). With
// `copies`, each I(name) is divided by it
std::string map_node_voltages(
    const std::string& expression, const std::function<std::string(const std::string&)>& map_node,
    const std::function<std::string(const std::string&)>& map_name, Real copies) {
    std::string out;
    std::size_t i = 0;
    while (i < expression.size()) {
        const char c = expression[i];
        const bool starts_name = i == 0 ||
            !(util::is_alnum(expression[i - 1]) || expression[i - 1] == '_');
        // I(name) names an element: in a body one of the body, as the
        // controlling source of F and H does (X1.name)
        if ((c == 'I' || c == 'i') && starts_name && i + 1 < expression.size() &&
            expression[i + 1] == '(') {
            const std::size_t close = expression.find(')', i + 2);
            if (close != std::string::npos) {
                std::string name = expression.substr(i + 2, close - i - 2);
                name.erase(0, name.find_first_not_of(" \t"));
                name.erase(name.find_last_not_of(" \t") + 1);
                if (!name.empty() && name.find(',') == std::string::npos) {
                    const std::string current = fmt::format("{}({})", c, map_name(name));
                    out += copies == 1.0 ? current : fmt::format("({}/{:.17g})", current, copies);
                    i = close + 1;
                    continue;
                }
            }
        }
        if ((c == 'V' || c == 'v') && starts_name && i + 1 < expression.size() &&
            expression[i + 1] == '(') {
            const std::size_t close = expression.find(')', i + 2);
            if (close != std::string::npos) {
                auto trimmed = [](std::string name) {
                    name.erase(0, name.find_first_not_of(" \t"));
                    name.erase(name.find_last_not_of(" \t") + 1);
                    return name;
                };
                const std::string inside = expression.substr(i + 2, close - i - 2);
                const std::size_t comma = inside.find(',');
                const std::string first = trimmed(inside.substr(0, comma));
                const std::string second =
                    (comma == std::string::npos) ? std::string() : trimmed(inside.substr(comma + 1));
                if (!first.empty() && (comma == std::string::npos || !second.empty())) {
                    out += c;
                    out += '(' + map_node(first);
                    if (comma != std::string::npos) {
                        out += ',' + map_node(second);
                    }
                    out += ')';
                    i = close + 1;
                    continue;
                }
            }
        }
        out += c;
        ++i;
    }
    return out;
}

} // namespace kirimaspice::parser

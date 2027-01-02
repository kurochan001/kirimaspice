// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/model_alterations.cpp
#include "model_alterations.hpp"

#include "kirimaspice/circuit/subcircuit.hpp"
#include "kirimaspice/util/ascii.hpp"
#include "kirimaspice/util/string_utils.hpp"

#include <fmt/ranges.h>  // fmt::join

#include <algorithm>
#include <set>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace kirimaspice::parser {

namespace {

using Names = std::vector<std::set<std::string>>;

/// The names that mean the same parameter to the reader of this card
/// (devices::DiodeParams and the like). A name that the reader does not take
/// stands in no group: altered, it is reported as not used and leaves the
/// value that the card gives.
const Names& same_parameters(const ModelDefinition& card) {
    static const Names diode = {{"is", "js"}, {"ik", "ikf"}, {"isw", "jsw"}, {"bv", "var", "vb", "vrb"}, {"ib", "ibv"},
                                {"nbv", "nz"}, {"trs", "trs1"}, {"cj", "cj0", "cjo"}, {"pb", "vj"}, {"m", "mj"},
                                {"cjp", "cjsw"}, {"php", "vjsw"}, {"tnom", "tref"}, {"cta", "ctc"}, {"tpb", "tvj"}};
    static const Names bipolar = {{"bf", "beta_f"}, {"n", "nf"}, {"br", "beta_r"}, {"va", "vaf"}, {"var", "vb"}, {"ik", "ikf"},
                                  {"nk", "nkf"}, {"pe", "vje"}, {"me", "mje"}, {"pc", "vjc"}, {"mc", "mjc"},
                                  {"ccs", "cjs", "csub"}, {"ps", "vjs"}, {"mjs", "ms"}, {"tnom", "tref"}, {"trb", "trb1"},
                                  {"trbm1", "trm1"}, {"trbm2", "trm2"}, {"tre", "tre1"}, {"trc", "trc1"}};
    static const Names jfet_level2 = {{"vt0", "vto"}, {"pb", "vbi"}};
    static const Names mos_level1 = {{"vth", "vto"}, {"u0", "uo"}};
    static const Names mos_level3 = {{"vth0", "vto"}, {"u0", "uo"}};
    static const Names bsim3 = {{"vth0", "vtho", "vto"}, {"u0", "uo"}, {"jssw", "jsw"}, {"cgs1", "cgsl"}, {"cgd1", "cgdl"}};
    static const Names bsim4 = {{"vth0", "vtho", "vto"}, {"tox", "toxe"}, {"nch", "ndep"}, {"idovvds", "idovvdsc"}};
    static const Names finfet = {{"vth", "vth0", "vto"}};
    static const Names wide_gap = {{"vth", "vto"}};
    static const Names igbt = {{"veg_th", "vge_th", "vth"}, {"vce", "vce_sat", "vcesat"}, {"ceg", "cge"}, {"cce", "cec"}};
    static const Names power_mosfet = {{"vth0", "vto"}, {"tcvth", "vtotc"}, {"bex", "mu"}};
    static const Names resistor = {{"r", "res"}, {"tc1", "tc1r"}, {"tc2", "tc2r"}};
    static const Names capacitor = {{"cj", "cox"}, {"cjsw", "capsw"}};
    static const Names triac = {{"dv_dt", "dvdt"}};
    static const Names none;
    switch (card.device_type) {
        case DeviceType::DIODE: return diode;
        case DeviceType::BJT_NPN:
        case DeviceType::BJT_PNP: return bipolar;
        case DeviceType::JFET_N:
        case DeviceType::JFET_P: {
            const auto level = card.params.find("level");
            return level != card.params.end() && level->second == 2.0 ? jfet_level2 : none;
        }
        case DeviceType::MOSFET_N:
        case DeviceType::MOSFET_P: return mos_level1;
        case DeviceType::MOSFET_LEVEL3_N:
        case DeviceType::MOSFET_LEVEL3_P: return mos_level3;
        case DeviceType::MOSFET_BSIM3_N:
        case DeviceType::MOSFET_BSIM3_P: return bsim3;
        case DeviceType::MOSFET_BSIM4_N:
        case DeviceType::MOSFET_BSIM4_P: return bsim4;
        case DeviceType::FINFET_N:
        case DeviceType::FINFET_P: return finfet;
        case DeviceType::MOSFET_SIC_N:
        case DeviceType::MOSFET_SIC_P:
        case DeviceType::GAN_HEMT_N:
        case DeviceType::GAN_HEMT_P: return wide_gap;
        case DeviceType::IGBT_N:
        case DeviceType::IGBT_P: return igbt;
        case DeviceType::POWER_MOSFET_N:
        case DeviceType::POWER_MOSFET_P: return power_mosfet;
        case DeviceType::RESISTOR: return resistor;
        case DeviceType::CAPACITOR: return capacitor;
        case DeviceType::TRIAC: return triac;
        default: return none;
    }
}

/// The .SUBCKT of an instance by its path, X1.X2, or nullptr
const circuit::SubcircuitDefinition* subcircuit_of(const std::string& path, const circuit::SubcircuitRegistry& subcircuits) {
    const circuit::SubcircuitDefinition* definition = nullptr;
    const auto enter = [&](const std::string& type) {
        definition = subcircuits.has_subcircuit(type) ? &subcircuits.get_subcircuit(type) : nullptr;
    };
    for (std::size_t begin = 0; begin <= path.size();) {
        const auto end = std::min(path.find('.', begin), path.size());
        const auto name = path.substr(begin, end - begin);
        std::string type;
        if (begin == 0) {
            const auto& all = subcircuits.get_instances();
            const auto instance = std::ranges::find_if(all, [&](const auto& x) { return util::equals_icase(x.instance_name, name); });
            if (instance != all.end()) type = instance->subcircuit_type;
        } else {
            for (const auto& line : definition->internal_netlist_lines) {
                const auto tokens = util::split_netlist_line(line);
                if (!tokens.empty() && util::equals_icase(tokens.front(), name)) type = circuit::split_instance_line(tokens).type;
            }
        }
        enter(type);
        if (!definition) return nullptr;
        begin = end + 1;
    }
    return definition;
}

bool in_name(char c) { return util::is_alnum(c) || c == '_' || c == '.'; }

/// An expression without the braces or quotes around all of it
std::string without_braces(std::string text) {
    util::trim_inplace(text);
    const bool around = text.size() > 1 && ((text.front() == '{' && text.back() == '}') || (text.front() == '\'' && text.back() == '\''));
    return around ? text.substr(1, text.size() - 2) : text;
}

}  // namespace

ModelAssignments read_model_assignments(const std::string& given) {
    const std::string text = util::trim_copy(given);
    ModelAssignments read;
    const auto fail = [] { throw std::runtime_error("expected altermod <model> <parameter>=<value> ..."); };
    const auto add = [&](const std::string& parameter, const std::string& value) {
        read.values.emplace_back(util::to_lower_copy(util::trim_copy(parameter)), without_braces(value));
        if (read.values.back().first.empty() || read.values.back().second.empty()) fail();
    };
    const auto name = [&](std::string word) {
        util::trim_inplace(word);
        const auto colon = word.rfind(':');
        if (colon != std::string::npos) read.instance = word.substr(0, colon);
        read.model = colon == std::string::npos ? word : word.substr(colon + 1);
        if (read.model.empty()) fail();
    };
    if (text.starts_with('@')) {
        const auto open = text.find('['), close = text.find(']');
        if (open == std::string::npos || close == std::string::npos || close < open) fail();
        name(text.substr(1, open - 1));
        const auto value = text.find_first_not_of(" \t=", close + 1);
        add(text.substr(open + 1, close - open - 1), value == std::string::npos ? "" : text.substr(value));
        return read;
    }
    // Each parameter begins at the name in front of an = outside of brackets
    std::vector<std::pair<std::size_t, std::size_t>> names;  // from its begin to the =
    int depth = 0;
    for (std::size_t k = 0; k < text.size(); ++k) {
        depth += (std::string_view("([{").contains(text[k]) ? 1 : 0) - (std::string_view(")]}").contains(text[k]) ? 1 : 0);
        if (text[k] != '=' || depth > 0) continue;
        if (text.substr(k, 2) == "==") {
            ++k;
            continue;
        }
        std::size_t end = k;
        while (end > 0 && util::is_space(text[end - 1])) --end;
        std::size_t begin = end;
        while (begin > 0 && in_name(text[begin - 1])) --begin;
        if (begin < end) names.emplace_back(begin, k);
    }
    if (names.empty()) {
        // altermod nm vto 1
        const auto words = util::split_netlist_tokens(text);
        if (words.size() < 3) fail();
        name(words[0]);
        add(words[1], fmt::format("{}", fmt::join(words.begin() + 2, words.end(), " ")));
        return read;
    }
    const auto models = util::split_netlist_tokens(text.substr(0, names.front().first));
    if (util::equals_icase(util::trim_copy(text.substr(names.front().first, names.front().second - names.front().first)), "file")) {
        throw std::runtime_error("the cards of another file are not read by it");
    }
    if (models.size() != 1) fail();
    name(models.front());
    for (std::size_t k = 0; k < names.size(); ++k) {
        const auto [begin, equal] = names[k];
        const auto end = k + 1 < names.size() ? names[k + 1].first : text.size();
        add(text.substr(begin, equal - begin), text.substr(equal + 1, end - equal - 1));
    }
    return read;
}

bool has_model_card(const std::string& instance, const std::string& model, const SimulationConfig& config,
                    const circuit::SubcircuitRegistry& subcircuits) {
    if (instance.empty()) return config.find_model(model) != nullptr;
    const auto* definition = subcircuit_of(instance, subcircuits);
    if (!definition) return false;
    if (const auto cards = config.subcircuit_models.find(definition->name);
        cards != config.subcircuit_models.end() && cards->second.contains(model)) return true;
    // One with braces, which each instance reads for itself (keep_card_for_instances)
    return std::ranges::any_of(definition->internal_netlist_lines, [&](const std::string& line) {
        const auto tokens = util::split_netlist_line(line);
        return tokens.size() > 2 && util::equals_icase(tokens[0], ".MODEL") && util::equals_icase(tokens[1], model);
    });
}

void alter_model_card(ModelDefinition& card, const std::string& instance, const std::vector<AlteredModel>& altered) {
    for (const auto& one : altered) {
        if (!util::equals_icase(one.instance, instance) || !util::equals_icase(one.model, card.name)) continue;
        for (const auto& names : same_parameters(card)) {
            if (names.contains(one.parameter)) std::erase_if(card.params, [&](const auto& known) { return names.contains(known.first); });
        }
        card.params[one.parameter] = one.value;
    }
}

}  // namespace kirimaspice::parser

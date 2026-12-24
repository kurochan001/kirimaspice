// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "binned_models.hpp"

#include "kirimaspice/util/string_utils.hpp"

#include <algorithm>
#include <stdexcept>
#include <tuple>

#include <fmt/format.h>
#include <fmt/ranges.h>

namespace kirimaspice::parser {

namespace {

// The sizes a card is for; only BSIM3 and BSIM4 cards with all four limits
// are chosen by size, as in ngspice-47 (run 2026-12-25)
struct Bin {
    const ModelDefinition* card;
    Real lmin, lmax, wmin, wmax;

    bool holds(Real l, Real w, Real margin) const {
        return l >= lmin - margin && l <= lmax + margin && w >= wmin - margin && w <= wmax + margin;
    }
};

std::vector<Bin> bins_of(const std::vector<const ModelDefinition*>& cards) {
    std::vector<Bin> bins;
    for (const auto* card : cards) {
        const auto& p = card->params;
        const auto lmin = p.find("lmin"), lmax = p.find("lmax"), wmin = p.find("wmin"), wmax = p.find("wmax");
        const auto type = card->device_type;
        const bool bsim = type == DeviceType::MOSFET_BSIM3_N || type == DeviceType::MOSFET_BSIM3_P ||
                          type == DeviceType::MOSFET_BSIM4_N || type == DeviceType::MOSFET_BSIM4_P;
        if (bsim && lmin != p.end() && lmax != p.end() && wmin != p.end() && wmax != p.end()) {
            bins.push_back({card, lmin->second, lmax->second, wmin->second, wmax->second});
        }
    }
    return bins;
}

std::string names_of(const std::vector<const ModelDefinition*>& cards) {
    std::vector<std::string> names;
    for (const auto* card : cards) names.push_back(card->name);
    return fmt::format("{}", fmt::join(names, ", "));
}

}  // namespace

std::string_view binned_model_base(std::string_view card_name) {
    const auto dot = card_name.rfind('.');
    if (dot == std::string_view::npos || dot == 0 || dot + 1 == card_name.size() ||
        card_name.find_first_not_of("0123456789", dot + 1) != std::string_view::npos) {
        return {};
    }
    return card_name.substr(0, dot);
}

MosfetCards find_mosfet_cards(const SimulationConfig& config, std::string_view name) {
    MosfetCards own, global;
    const auto cards_of = [&](const ModelDefinition& card) -> MosfetCards& { return card.of_subcircuit ? own : global; };
    if (const auto* card = config.find_model(name)) cards_of(*card).named = card;
    const std::string first = std::string(name) + ".";
    for (auto it = config.models.lower_bound(first);
         it != config.models.end() && util::starts_with_icase(it->first, first); ++it) {
        if (util::equals_icase(binned_model_base(it->first), name)) cards_of(it->second).sizes.push_back(&it->second);
    }
    return own.empty() ? global : own;
}

const ModelDefinition& choose_card_of_size(const std::vector<const ModelDefinition*>& cards, std::string_view name,
                                           const std::map<std::string, Real>& instance, bool width_of_one_finger) {
    const auto bins = bins_of(cards);
    if (bins.empty()) {
        throw std::invalid_argument(fmt::format(
            "Undefined MOSFET model: {} ({} can be chosen by size only as BSIM3 or BSIM4 with LMIN, LMAX, WMIN and "
            "WMAX)", name, names_of(cards)));
    }
    const auto l = instance.find("l"), w = instance.find("w"), nf = instance.find("nf");
    if (l == instance.end() || w == instance.end()) {
        throw std::invalid_argument(fmt::format(
            "MOSFET model {} has a card for each range of sizes ({}); the element line needs L and W", name,
            names_of(cards)));
    }
    const Real width = width_of_one_finger && nf != instance.end() && nf->second > 0.0 ? w->second / nf->second
                                                                                      : w->second;
    // A size on a common limit of two cards belongs to the one that starts
    // there, whatever the order of the cards. A size that no card holds may
    // be up to 1 nm outside, as in ngspice-47: limits are often written with
    // few digits. 1 pm is the rounding of a size.
    for (const Real margin : {1e-12, 1.001e-9}) {
        const Bin* best = nullptr;
        for (const auto& bin : bins) {
            if (bin.holds(l->second, width, margin) &&
                (!best || std::tie(bin.lmin, bin.wmin) > std::tie(best->lmin, best->wmin))) {
                best = &bin;
            }
        }
        if (best) return *best->card;
    }
    throw std::invalid_argument(fmt::format("MOSFET model {}: none of its cards ({}) is for L={:g} and W={:g}", name,
                                            names_of(cards), l->second, width));
}

}  // namespace kirimaspice::parser

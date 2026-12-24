// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The card of a MOSFET whose process has one card for each range of sizes:
// nch.1, nch.2, ... with LMIN, LMAX, WMIN and WMAX, for elements that name nch.

#pragma once

#include "kirimaspice/core/types.hpp"

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace kirimaspice::parser {

/// The name without its number for a name such as nch.1, else empty
std::string_view binned_model_base(std::string_view card_name);

/// What the model name of an M line may mean: one card of that name, or else
/// the cards of its sizes
struct MosfetCards {
    const ModelDefinition* named = nullptr;
    std::vector<const ModelDefinition*> sizes;

    bool empty() const { return named == nullptr && sizes.empty(); }
};

/// The cards that the model name of an M line reaches. Those of the
/// subcircuit's own hide those of the netlist, whether they are one card or
/// several; in one scope a card of just that name goes first.
MosfetCards find_mosfet_cards(const SimulationConfig& config, std::string_view name);

/// The card for the size on the element line (names in lower case). Throws
/// std::invalid_argument, which says why, when there is none.
const ModelDefinition& choose_card_of_size(const std::vector<const ModelDefinition*>& cards, std::string_view name,
                                           const std::map<std::string, Real>& instance, bool width_of_one_finger);

}  // namespace kirimaspice::parser

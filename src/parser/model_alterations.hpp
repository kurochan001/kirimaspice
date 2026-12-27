// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/model_alterations.hpp
//
// What the command altermod of a .CONTROL block changes in the .MODEL cards.
// The netlist is read again with the new values, so that each device takes them
// as it takes those of the card.
#pragma once

#include "kirimaspice/core/types.hpp"

#include <string>
#include <vector>

namespace kirimaspice::circuit {
class SubcircuitRegistry;
}

namespace kirimaspice::parser {

/// A parameter of a .MODEL card with its new value
struct AlteredModel {
    std::string instance;   ///< of the subcircuit with the card, X1.X2; empty at the top level
    std::string model;
    std::string parameter;  ///< in lower case
    Real value;

    /// nm, or x1.x2:nm as ngspice names the card of an instance
    std::string name() const { return instance.empty() ? model : instance + ":" + model; }
};

/// The words of an altermod command
struct ModelAssignments {
    std::string instance, model;
    std::vector<std::pair<std::string, std::string>> values;  ///< each parameter with its expression
};

/// Reads nm vto = 1 kp = 200u, nm vto 1 and @nm[vto] = 1
/// @throws std::runtime_error when it is none of these
ModelAssignments read_model_assignments(const std::string& text);

/// Whether the netlist has the card
bool has_model_card(const std::string& instance, const std::string& model, const SimulationConfig& config,
                    const circuit::SubcircuitRegistry& subcircuits);

/// Gives the card of an instance, or with an empty name of the top level, those
/// of the new values that are its own. One name of a parameter takes the place
/// of another of the same: vto that of vth0.
void alter_model_card(ModelDefinition& card, const std::string& instance, const std::vector<AlteredModel>& altered);

}  // namespace kirimaspice::parser

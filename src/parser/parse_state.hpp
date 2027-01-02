// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/parse_state.hpp
// What the reader of a netlist knows while it goes through the lines, and the
// reading of single values. The comments of the functions stand at their
// definitions, here and in the other headers of this directory.
#pragma once

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/circuit/subcircuit.hpp"
#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/core/types.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "netlist_text.hpp"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kirimaspice::parser {

struct AlteredModel;
struct InspectedLines;
class TimedSourceWaveform;

// The parameter with the temperature of the circuit in degrees Celsius
inline const std::string kTemperatureName = "TEMPER";

struct ParseState {
    // Top-level sources that need a .control tran not yet read.
    std::vector<std::shared_ptr<TimedSourceWaveform>>* pending_source_times = nullptr;
    circuit::CircuitGraph* circuit = nullptr;
    ExpressionEvaluator* evaluator = nullptr;
    SimulationConfig* config = nullptr;  // NEW: Simulation configuration
    InspectedLines* inspected = nullptr;  // of the command inspect
    LineNumber line_number;

    // The sweeps of the lines .DC, .TRAN, .AC and .DISTO, each an analysis of its own
    std::vector<DCSweepConfig> dc_lines;
    std::vector<SimulationConfig::Transient> tran_lines;
    std::vector<SimulationConfig::AC> ac_lines;
    std::vector<SimulationConfig::Distortion> disto_lines;
    std::optional<std::pair<LineNumber, solvers::PeriodicOptions>> pss;
    bool has_mc_line = false;

    // The reference temperature for elements with no model card of their own.
    Real default_tnom_kelvin() const {
        return core::celsius_to_kelvin(config->nominal_temperature_celsius.value_or(27.0));
    }

    // Subcircuit parsing state
    std::optional<circuit::SubcircuitDefinition> current_subcircuit;
    bool inside_subcircuit = false;

    // Elements whose model or subcircuit had not been read yet, with their
    // line numbers. They are parsed again after the whole netlist has been
    // read.
    std::vector<std::pair<std::string, std::size_t>> deferred_elements;
    bool resolving_deferred = false;
    // The .MODEL cards whose name is a type keyword of an element line (NPN,
    // NMOS, NMF, ...), in upper case (read_model_context)
    std::set<std::string> keyword_named_cards;
    // The .MODEL cards of the netlist's top level named <base>.<number>, by
    // <base>, in upper case (read_model_context): the choice among them needs
    // all of them
    std::map<std::string, std::set<std::string>> cards_by_size;
    // The .MODEL cards of the current body that each instance reads with its
    // own parameters (keep_card_for_instances): the names as written, by name
    // in upper case
    std::map<std::string, std::string> instance_cards;
    // The .IF blocks of the current body that are open, and the names in upper
    // case of the .MODEL cards in them
    std::size_t open_blocks = 0;
    std::set<std::string> cards_in_blocks;
    // The bodies that hold the current one, from the outside inwards, with
    // what goes on behind its .ENDS
    struct OuterBody {
        circuit::SubcircuitDefinition definition;
        std::map<std::string, std::string> instance_cards;
        std::size_t open_blocks;
        std::set<std::string> cards_in_blocks;
    };
    std::vector<OuterBody> outer_bodies;
    std::set<std::string> warned_directives;  // each named in one warning
    std::set<std::string> warned_card_names;  // "<what>: <name>", each in one warning
                                               // (BodyLineReader keeps them for the bodies)
    // What altermod has changed in the .MODEL cards of the netlist's top level
    const std::vector<AlteredModel>* altered_models = nullptr;
    // The parameters that the .FUNC bodies of a B expression see: the
    // instance's in a subcircuit body (SubstitutedLine::parameters), else
    // the global ones
    const std::map<std::string, Real>* function_parameters = nullptr;

    // M of the subcircuit instances around a body line, multiplied together;
    // and the equal elements in parallel that the element being read stands
    // for, that times the M of its own line (parse_element)
    Real instance_copies = 1.0;
    Real copies = 1.0;
};

// Thrown by an element parser when the element names a model or a
// subcircuit that has not been read. A .MODEL line and a .SUBCKT definition
// apply to the whole netlist wherever they stand, so process_line puts the
// element aside and parses it again at the end; only then is a missing
// definition an error.
class UnresolvedDefinition : public ParseError {
public:
    using ParseError::ParseError;
};

void warn_option_without_value(const std::string& name);
std::optional<double> safe_stod(const std::string& str, const std::string& param_name = "");
std::uint32_t read_ac_point_count(const std::string& token);
std::optional<int> safe_stoi(const std::string& str, const std::string& param_name = "");
char element_letter(const std::string& name);
Real read_element_value(const std::string& token, ParseState& state);
bool is_positional_area(const std::string& token);
Real read_area(const std::string& token, const std::string& name, ParseState& state);
Real require_copies(Real copies, const std::string& name, const ParseState& state);
/// Whether an element line with M=0 stands for no element, as in ngspice-47;
/// says so once for a line
bool is_left_out(Real copies, const std::string& name, ParseState& state);
void warn_unused_token(ParseState& state, const std::string& dev_name, const std::string& token);
void warn_unused_card_names(ParseState& state, const std::string& what,
                            const std::vector<std::string>& unused);

} // namespace kirimaspice::parser

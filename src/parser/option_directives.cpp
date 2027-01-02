// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Simulation options, initial conditions and node hints.
#include "directives.hpp"
#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/parser/transient_options.hpp"
#include "kirimaspice/util/ascii.hpp"
#include "kirimaspice/util/string_utils.hpp"
#include "kirimaspice/util/units.hpp"

#include <spdlog/spdlog.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <type_traits>
#include <variant>

namespace kirimaspice::parser {

using util::parse_value_with_unit;

// The options of other simulators that are a word without a value, NOACCT or
// AUTOSTOP. The switches of kirimaspice itself are in value_of_lone_option.
enum class ForeignFlag {
    NO_EFFECT,    // on the results: it chooses what is printed, logged or kept,
                  // or asks for what kirimaspice does in any case
    UNSUPPORTED,  // it changes the computation, the points that are kept, or
                  // which netlists are read
};

static std::optional<ForeignFlag> foreign_flag(const std::string& name) {
    using enum ForeignFlag;
    static const std::map<std::string, ForeignFlag> flags = {
        // ngspice-47, manual chapter 11.1. KLU is the solver here, and gives
        // what SPARSE gives; the level 3 MOSFET follows the published
        // equations, which ngspice computes with BADMOS3.
        {"acct", NO_EFFECT}, {"noacct", NO_EFFECT}, {"noinit", NO_EFFECT}, {"list", NO_EFFECT},
        {"nomod", NO_EFFECT}, {"nopage", NO_EFFECT}, {"node", NO_EFFECT}, {"norefvalue", NO_EFFECT},
        {"opts", NO_EFFECT}, {"seedinfo", NO_EFFECT}, {"keepopinfo", NO_EFFECT}, {"klu", NO_EFFECT},
        {"sparse", NO_EFFECT}, {"badmos3", NO_EFFECT},
        {"autostop", UNSUPPORTED}, {"interp", UNSUPPORTED}, {"noopiter", UNSUPPORTED},
        {"noopac", UNSUPPORTED}, {"trytocompact", UNSUPPORTED},
        // PSpice, reference guide, .OPTIONS. STEPGMIN tries Gmin stepping and
        // then supply stepping where Newton's method fails, as OP_FALLBACK does.
        {"expand", NO_EFFECT}, {"library", NO_EFFECT}, {"nobias", NO_EFFECT}, {"noecho", NO_EFFECT},
        {"nooutmsg", NO_EFFECT}, {"noprbmsg", NO_EFFECT}, {"noreuse", NO_EFFECT}, {"stepgmin", NO_EFFECT},
        {"noictranslate", UNSUPPORTED},
        // LTspice, help page of .OPTIONS
        {"debugtran", NO_EFFECT}, {"fastaccess", NO_EFFECT}, {"logopinfo", NO_EFFECT},
        {"logparams", NO_EFFECT}, {"nomarch", NO_EFFECT}, {"no_caret_warning", NO_EFFECT},
        {"allow_ambiguous_models", UNSUPPORTED}, {"flagloads", UNSUPPORTED}, {"reject_number_tails", UNSUPPORTED},
    };
    const auto it = flags.find(name);
    return it == flags.end() ? std::nullopt : std::optional(it->second);
}

// The value of an option written as a word alone: 1 for the switches of
// kirimaspice, and nothing for the options that need a value
static std::string value_of_lone_option(const std::string& name) {
    static const std::set<std::string> switches = {
        "adaptive_step", "op_fallback", "source_stepping", "gmin_stepping", "dyn_gmin", "continuation",
        "pseudo_transient", "voltage_limiting", "wnflag"};
    return switches.contains(name) ? "1" : "";
}

OptionText split_option(const std::string& token) {
    const auto eq = token.find('=');
    const std::string name = util::to_lower_copy(token.substr(0, eq));
    return {name, eq == std::string::npos ? value_of_lone_option(name) : token.substr(eq + 1)};
}

bool is_off(const OptionText& option) { return option.value == "0" || util::equals_icase(option.value, "false"); }

bool saves_currents(const std::string& name) {
    return name == "savecurrents" || name == "savecurrents_mos1" || name == "savecurrents_bsim3" ||
           name == "savecurrents_bsim4";
}

// An option of kTransientNumbers. DC analyses take RELTOL, ABSTOL and VNTOL too.
static void read_transient_number(const TransientNumber& number, const std::string& name, const std::string& value,
                                  SimulationConfig& config) {
    auto& tran = config.transient;
    std::visit([&](auto field) {
        using Value = std::remove_cvref_t<decltype(tran.*field)>;
        if constexpr (std::is_same_v<Value, Real>) {
            const auto v = safe_stod(value, name);
            if (!v) return;
            tran.*field = *v;
            if (number.name == "reltol") config.dc.reltol = *v;
            else if (number.name == "abstol") config.dc.abstol = *v;
            else if (number.name == "vntol") config.dc.vntol = *v;
        } else {
            const auto v = safe_stoi(value, name);
            if (!v) return;
            if (number.name == "maxord" && (*v < 1 || *v > 6)) {
                spdlog::warn("MAXORD={} out of range [1,6], using default", *v);
                return;
            }
            if constexpr (std::is_same_v<Value, bool>) tran.*field = *v != 0;
            else tran.*field = static_cast<std::uint32_t>(*v);
        }
        spdlog::debug("Set {}={}", name, value);
    }, number.field);
}

std::vector<std::string> parse_options_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // Parse .OPTION directive (ngspice-compatible)
    // Syntax: .OPTION optname=value switch optname=value ...
    // Supported options:
    //   Integration methods: method=trap|gear|euler|bdf2|bdf3|gear2|gear3|tr_bdf2|ndf2|auto
    //   Error estimation: error_est=physical|predictor_corrector|combined
    //   Tolerances: trtol, chgtol, abstol, reltol, vntol, lte_abstol, lte_reltol
    //   Iteration limits: itl1, itl2, itl4
    //   Numerical stability and temperatures: gmin, cshunt, temp, tnom
    //   Random waveforms of sources: seed
    //   Models: wnflag (the width that chooses among binned BSIM4 cards),
    //   scale (the unit of the sizes on element lines)
    //   Integration parameters: maxord (1-6)
    //   Source Stepping: source_stepping, source_steps, source_start
    //   Gmin Stepping: gmin_stepping, gmin_steps, gmin_start, gmin_end
    //   Voltage Limiting: voltage_limiting

    std::vector<std::string> unknown;
    for (size_t i = 1; i < tokens.size(); ++i) {
        const OptionText option = split_option(tokens[i]);
        const std::string& opt_name = option.name;
        const std::string opt_value = util::to_lower_copy(option.value);

        if (const auto flag = foreign_flag(opt_name)) {
            if (*flag == ForeignFlag::UNSUPPORTED && !is_off(option)) {
                spdlog::warn("Line {}: .OPTIONS {} is not supported and is ignored", state.line_number,
                             util::to_upper_copy(opt_name));
            }
        }
        // read_output_probes has put the probes of the currents into the circuit
        else if (saves_currents(opt_name)) {
            if (opt_name != "savecurrents" && !is_off(option)) {
                spdlog::warn("Line {}: .OPTIONS {} saves the currents into the terminals, as SAVECURRENTS does, "
                             "but not the inner ones, such as @m1[ibd]",
                             state.line_number, util::to_upper_copy(opt_name));
            }
        }
        // METHOD and ERROR_EST
        else if (const auto word = std::ranges::find(kTransientWords, opt_name == "errmethod" ? "error_est" : opt_name, &TransientWord::name);
                 word != kTransientWords.end()) {
            if (opt_value.empty()) {
                warn_option_without_value(opt_name);
            } else if (word->set(state.config->transient, opt_value)) {
                spdlog::debug("Set {}={}", opt_name, opt_value);
            } else if (word->name == "method") {
                spdlog::warn("Ignoring unknown integration method: {}", opt_value);
            } else {
                spdlog::warn("Unknown error estimation method: {}, using default", opt_value);
            }
        }
        // The tolerances, limits and switches of the transient. Its step is fixed by
        // default, chosen by the local truncation error with ADAPTIVE_STEP=1, as a
        // person decided on 2026-12-06 (TransientSolver::run_adaptive_timestepping)
        else if (const auto number = std::ranges::find(kTransientNumbers, opt_name == "maxorder" ? "maxord" : opt_name, &TransientNumber::name);
                 number != kTransientNumbers.end()) {
            read_transient_number(*number, opt_name, opt_value, *state.config);
        }
        // Parse iteration limits (SPICE standard)
        else if (opt_name == "itl1") {
            if (auto v = safe_stoi(opt_value, "itl1")) {
                state.config->dc.max_iterations = *v;
                spdlog::debug("Set ITL1 (DC max iterations)={}", *v);
            }
        } else if (opt_name == "itl2") {
            if (auto v = safe_stoi(opt_value, "itl2")) {
                state.config->dc.dc_sweep_max_iterations = *v;
                spdlog::debug("Set ITL2 (DC sweep max iterations)={}", *v);
            }
        } else if (opt_name == "itl6") {
            if (auto v = safe_stoi(opt_value, "itl6")) {
                state.config->dc.source_stepping_max_iterations = *v;
                spdlog::debug("Set ITL6 (Source stepping iterations)={}", *v);
            }
        }
        // Parse numerical stability parameters
        else if (opt_name == "gmin") {
            if (auto v = safe_stod(opt_value, "gmin")) {
                state.config->gmin = *v;
                spdlog::debug("Set GMIN (minimum conductance)={}", *v);
            }
        } else if (opt_name == "cshunt") {
            if (auto v = safe_stod(opt_value, "cshunt")) {
                if (*v < 0.0) {
                    spdlog::warn("Line {}: .OPTIONS CSHUNT={} is negative and ignored", state.line_number, opt_value);
                } else {
                    state.config->cshunt = *v;
                    spdlog::debug("Set CSHUNT (capacitance from each node to ground)={}", *v);
                }
            }
        } else if (opt_name == "seed") {
            if (auto v = safe_stod(opt_value, "seed")) {
                if (*v < 1.0 || *v != std::floor(*v) || *v > 0x1p53) {
                    spdlog::warn("Line {}: .OPTIONS SEED={} is no positive integer and ignored", state.line_number, opt_value);
                } else {
                    state.config->seed = static_cast<std::uint64_t>(*v);
                }
            }
        } else if (opt_name == "tnom" || opt_name == "wnflag" || opt_name == "scale") {
            // read_model_context reads the top-level option before creating any device.
            if (state.inside_subcircuit) {
                spdlog::warn("Line {}: .OPTIONS {} inside a .SUBCKT is ignored", state.line_number,
                             util::to_upper_copy(opt_name));
            }
        } else if (opt_name == "temp") {
            if (auto v = safe_stod(opt_value, "temp")) {
                const auto kelvin = core::celsius_to_kelvin(*v);
                if (!core::valid_kelvin(kelvin)) {
                    throw ParseError(".OPTIONS TEMP must be finite and above absolute zero", state.line_number);
                }
                state.config->temperature = kelvin;
                state.config->temperature_explicitly_set = true;
                spdlog::debug("Set TEMP={}°C ({}K)", *v, state.config->temperature);
            }
        }
        // Parse Source Stepping parameters
        else if (opt_name == "source_stepping") {
            if (auto v = safe_stoi(opt_value, "source_stepping")) {
                state.config->dc.enable_source_stepping = (*v != 0);
                spdlog::debug("Set source_stepping={}", state.config->dc.enable_source_stepping);
            }
        } else if (opt_name == "source_steps") {
            if (auto v = safe_stoi(opt_value, "source_steps")) {
                state.config->dc.source_stepping_steps = *v;
                spdlog::debug("Set source_steps={}", *v);
            }
        } else if (opt_name == "source_start") {
            if (auto v = safe_stod(opt_value, "source_start")) {
                state.config->dc.source_stepping_start = *v;
                spdlog::debug("Set source_start={}", *v);
            }
        }
        else if (opt_name == "op_fallback") {
            if (auto v = safe_stoi(opt_value, "op_fallback")) {
                state.config->dc.op_fallback = (*v != 0);
                spdlog::debug("Set op_fallback={}", state.config->dc.op_fallback);
            }
        }
        // Parse Gmin Stepping parameters
        else if (opt_name == "gmin_stepping") {
            if (auto v = safe_stoi(opt_value, "gmin_stepping")) {
                state.config->dc.enable_gmin_stepping = (*v != 0);
                spdlog::debug("Set gmin_stepping={}", state.config->dc.enable_gmin_stepping);
            }
        } else if (opt_name == "gmin_steps") {
            if (auto v = safe_stoi(opt_value, "gmin_steps")) {
                state.config->dc.gmin_stepping_steps = *v;
                spdlog::debug("Set gmin_steps={}", *v);
            }
        } else if (opt_name == "gmin_start") {
            if (auto v = safe_stod(opt_value, "gmin_start")) {
                state.config->dc.gmin_start = *v;
                spdlog::debug("Set gmin_start={}", *v);
            }
        } else if (opt_name == "gmin_end") {
            if (auto v = safe_stod(opt_value, "gmin_end")) {
                state.config->dc.gmin_end = *v;
                spdlog::debug("Set gmin_end={}", *v);
            }
        }
        // Parse Dynamic Gmin parameters
        else if (opt_name == "dyn_gmin") {
            if (auto v = safe_stoi(opt_value, "dyn_gmin")) {
                state.config->dc.enable_dynamic_gmin = (*v != 0);
                spdlog::debug("Set dyn_gmin={}", state.config->dc.enable_dynamic_gmin);
            }
        } else if (opt_name == "dyn_gmin_start") {
            if (auto v = safe_stod(opt_value, "dyn_gmin_start")) {
                state.config->dc.dynamic_gmin_start = *v;
                spdlog::debug("Set dyn_gmin_start={}", *v);
            }
        } else if (opt_name == "dyn_gmin_min") {
            if (auto v = safe_stod(opt_value, "dyn_gmin_min")) {
                state.config->dc.dynamic_gmin_min = *v;
                spdlog::debug("Set dyn_gmin_min={}", *v);
            }
        } else if (opt_name == "dyn_gmin_max") {
            if (auto v = safe_stod(opt_value, "dyn_gmin_max")) {
                state.config->dc.dynamic_gmin_max = *v;
                spdlog::debug("Set dyn_gmin_max={}", *v);
            }
        } else if (opt_name == "dyn_gmin_inc") {
            if (auto v = safe_stod(opt_value, "dyn_gmin_inc")) {
                state.config->dc.dynamic_gmin_increase_factor = *v;
                spdlog::debug("Set dyn_gmin_inc={}", *v);
            }
        } else if (opt_name == "dyn_gmin_dec") {
            if (auto v = safe_stod(opt_value, "dyn_gmin_dec")) {
                state.config->dc.dynamic_gmin_decrease_factor = *v;
                spdlog::debug("Set dyn_gmin_dec={}", *v);
            }
        } else if (opt_name == "dyn_gmin_stall") {
            if (auto v = safe_stoi(opt_value, "dyn_gmin_stall")) {
                state.config->dc.dynamic_gmin_stall_iterations = *v;
                spdlog::debug("Set dyn_gmin_stall={}", *v);
            }
        } else if (opt_name == "dyn_gmin_improve") {
            if (auto v = safe_stod(opt_value, "dyn_gmin_improve")) {
                state.config->dc.dynamic_gmin_improvement_threshold = *v;
                spdlog::debug("Set dyn_gmin_improve={}", *v);
            }
        } else if (opt_name == "dyn_gmin_target") {
            if (auto v = safe_stod(opt_value, "dyn_gmin_target")) {
                state.config->dc.dynamic_gmin_residual_target = *v;
                spdlog::debug("Set dyn_gmin_target={}", *v);
            }
        }
        // Continuation method
        else if (opt_name == "continuation") {
            if (auto v = safe_stoi(opt_value, "continuation")) {
                state.config->dc.enable_continuation_method = (*v != 0);
                spdlog::debug("Set continuation={}", state.config->dc.enable_continuation_method);
            }
        } else if (opt_name == "continuation_steps") {
            if (auto v = safe_stoi(opt_value, "continuation_steps")) {
                state.config->dc.continuation_steps = *v;
                spdlog::debug("Set continuation_steps={}", *v);
            }
        } else if (opt_name == "continuation_start") {
            if (auto v = safe_stod(opt_value, "continuation_start")) {
                state.config->dc.continuation_start = *v;
                spdlog::debug("Set continuation_start={}", *v);
            }
        }
        // Pseudo transient
        else if (opt_name == "pseudo_transient") {
            if (auto v = safe_stoi(opt_value, "pseudo_transient")) {
                state.config->dc.enable_pseudo_transient = (*v != 0);
                spdlog::debug("Set pseudo_transient={}", state.config->dc.enable_pseudo_transient);
            }
        } else if (opt_name == "pseudo_dt") {
            if (auto v = safe_stod(opt_value, "pseudo_dt")) {
                state.config->dc.pseudo_transient_dt = *v;
                spdlog::debug("Set pseudo_dt={}", *v);
            }
        } else if (opt_name == "pseudo_steps") {
            if (auto v = safe_stoi(opt_value, "pseudo_steps")) {
                state.config->dc.pseudo_transient_steps = *v;
                spdlog::debug("Set pseudo_steps={}", *v);
            }
        } else if (opt_name == "pseudo_cap") {
            if (auto v = safe_stod(opt_value, "pseudo_cap")) {
                state.config->dc.pseudo_transient_capacitance = *v;
                spdlog::debug("Set pseudo_cap={}", *v);
            }
        }
        // Parse Voltage Limiting parameter
        else if (opt_name == "voltage_limiting") {
            if (auto v = safe_stoi(opt_value, "voltage_limiting")) {
                state.config->dc.enable_voltage_limiting = (*v != 0);
                spdlog::debug("Set voltage_limiting={}", state.config->dc.enable_voltage_limiting);
            }
        }
        // How LTspice stores and prints its waveforms
        else if (opt_name == "plotwinsize" || opt_name == "numdgt") {
        }
        else {
            unknown.push_back(opt_name);
        }
    }

    spdlog::debug("Parsed .OPTION directive with {} parameters", tokens.size() - 1);
    return unknown;
}

void parse_ic_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // Parse .IC directive (Initial Conditions for transient analysis)
    // Syntax: .IC V(node1)=value V(node2)=value ...
    // Example: .IC V(out)=2.5 V(n1)=1.2
    for (size_t i = 1; i < tokens.size(); ++i) {
        std::string ic_spec = tokens[i];

        // Parse V(node)=value
        size_t eq_pos = ic_spec.find('=');
        if (eq_pos == std::string::npos) {
            spdlog::warn("Skipping malformed .IC specification (no '='): {}", ic_spec);
            continue;
        }

        std::string node_spec = ic_spec.substr(0, eq_pos);  // "V(node)"
        std::string value_str = ic_spec.substr(eq_pos + 1);  // "value"

        // Extract node name from V(node)
        if (node_spec.size() < 3 || util::to_upper(node_spec[0]) != 'V' || node_spec[1] != '(') {
            spdlog::warn("Invalid .IC node specification (expected V(node)): {}", node_spec);
            continue;
        }

        size_t close_paren = node_spec.find(')');
        if (close_paren == std::string::npos) {
            spdlog::warn("Invalid .IC node specification (missing ')'): {}", node_spec);
            continue;
        }

        std::string node_name = node_spec.substr(2, close_paren - 2);
        Real value = parse_value_with_unit(value_str);

        // Store in config
        state.config->ic[node_name] = value;
        spdlog::debug("Set .IC V({})={}", node_name, value);
    }

    spdlog::debug("Parsed .IC directive with {} initial conditions", tokens.size() - 1);
}

void parse_nodeset_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // Parse .NODESET directive (Initial guess for DC analysis convergence)
    // Syntax: .NODESET V(node1)=value V(node2)=value ...
    // Example: .NODESET V(out)=2.5 V(n1)=1.2
    for (size_t i = 1; i < tokens.size(); ++i) {
        std::string nodeset_spec = tokens[i];

        // Parse V(node)=value
        size_t eq_pos = nodeset_spec.find('=');
        if (eq_pos == std::string::npos) {
            spdlog::warn("Skipping malformed .NODESET specification (no '='): {}", nodeset_spec);
            continue;
        }

        std::string node_spec = nodeset_spec.substr(0, eq_pos);  // "V(node)"
        std::string value_str = nodeset_spec.substr(eq_pos + 1);  // "value"

        // Extract node name from V(node)
        if (node_spec.size() < 3 || util::to_upper(node_spec[0]) != 'V' || node_spec[1] != '(') {
            spdlog::warn("Invalid .NODESET node specification (expected V(node)): {}", node_spec);
            continue;
        }

        size_t close_paren = node_spec.find(')');
        if (close_paren == std::string::npos) {
            spdlog::warn("Invalid .NODESET node specification (missing ')'): {}", node_spec);
            continue;
        }

        std::string node_name = node_spec.substr(2, close_paren - 2);
        Real value = parse_value_with_unit(value_str);

        // Store in config
        state.config->nodeset[node_name] = value;
        spdlog::debug("Set .NODESET V({})={}", node_name, value);
    }

    spdlog::debug("Parsed .NODESET directive with {} node hints", tokens.size() - 1);
}

} // namespace kirimaspice::parser

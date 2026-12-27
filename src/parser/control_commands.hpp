// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/control_commands.hpp
// The commands of a .CONTROL block, and the analyses in their order
#pragma once

#include "model_alterations.hpp"

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/core/types.hpp"
#include "kirimaspice/parser/control_alterations.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace kirimaspice::parser {

class TimedSourceWaveform;

// The analyses that the lines of the netlist ask for. The run command asks for
// all of them where it stands; those of a netlist without it follow the
// .CONTROL block, as in ngspice-47.
class LineAnalyses {
public:
    LineAnalyses() = default;
    LineAnalyses(const SimulationConfig& config, std::vector<DCSweepConfig> dc,
                 std::vector<SimulationConfig::Transient> tran, std::vector<SimulationConfig::AC> ac,
                 std::vector<SimulationConfig::Distortion> disto)
        : dc_(std::move(dc)), tran_(std::move(tran)), ac_(std::move(ac)), disto_(std::move(disto)), op_(config.op_requested),
          pz_(config.pz.enabled ? config.earlier_pz.size() + 1 : 0),
          tf_(config.tf.enabled ? config.earlier_tf.size() + 1 : 0),
          noise_(config.noise.enabled ? config.earlier_noise.size() + 1 : 0),
          outputs_(config.sensitivity.outputs.size()), ac_sensitivities_(config.ac_sensitivity.size()),
          sparam_(config.sparam) {}

    // There is one S-parameter request: the last. What print and echo wrote
    // behind the one before it stays in its place.
    static void request_sparam(SimulationConfig& config, std::size_t alterations) {
        auto& order = config.control_sweeps.order;
        std::string text;
        if (const auto earlier = std::ranges::find(order, Kind::SP, &AnalysisRequest::kind); earlier != order.end()) {
            (earlier == order.begin() ? text : std::prev(earlier)->text) += earlier->text;
            order.erase(earlier);
        }
        order.push_back({Kind::SP, 0, 1, alterations});
        order.back().text = std::move(text);
    }

    // The run command, after `alterations` of them
    bool run(SimulationConfig& config, std::size_t alterations) {
        const auto before = config.control_sweeps.order.size();
        const auto every = [](Kind) { return true; };
        request(config, alterations, every);
        run_ = true;
        return config.control_sweeps.order.size() > before;
    }

    // Whether the run command asked for them
    bool ran() const { return run_; }

    // The end of a netlist without a run command. Commands take the place of
    // the .DC, .TRAN, .AC, .DISTO, .OP and .SP lines of the kinds in `commanded`.
    void finish(SimulationConfig& config, const std::set<AnalysisRequest::Kind>& commanded) {
        request(config, AnalysisRequest::kAllAlterations, [&](Kind kind) { return !commanded.contains(kind); });
    }

private:
    using Kind = AnalysisRequest::Kind;

    template <class Wanted>
    void request(SimulationConfig& config, std::size_t alterations, Wanted wanted) {
        auto& runs = config.control_sweeps;
        const auto add = [&](Kind kind, std::size_t index = 0, std::size_t count = 1) {
            runs.order.push_back({kind, index, count, alterations});
        };
        const auto add_sweeps = [&](Kind kind, const auto& lines, auto& sweeps, auto& last, const auto& prints) {
            if (lines.empty() || !wanted(kind)) return;
            for (const auto& line : lines) {
                add(kind, sweeps.size());
                sweeps.push_back({line, prints.size(), config.measures.size()});
            }
            last = lines.back();
        };
        const auto add_each = [&](Kind kind, std::size_t number) {
            for (std::size_t k = 0; k < number; ++k) add(kind, k);
        };
        add_sweeps(Kind::DC, dc_, runs.dc, config.dc_sweep, config.output.print_dc_signals);
        if (op_ && wanted(Kind::OP)) add(Kind::OP, config.output.print_op_signals.size());
        add_each(Kind::PZ, pz_);
        add_each(Kind::TF, tf_);
        if (outputs_ > 0) add(Kind::SENS, 0, outputs_);
        add_each(Kind::AC_SENS, ac_sensitivities_);
        add_sweeps(Kind::TRAN, tran_, runs.tran, config.transient, config.output.print_tran_signals);
        add_sweeps(Kind::AC, ac_, runs.ac, config.ac, config.output.print_ac_signals);
        if (sparam_.enabled && wanted(Kind::SP)) {
            request_sparam(config, alterations);
            config.sparam = sparam_;
        }
        add_sweeps(Kind::DISTO, disto_, runs.disto, config.distortion, config.output.print_disto_signals);
        add_each(Kind::NOISE, noise_);
    }

    std::vector<DCSweepConfig> dc_;
    std::vector<SimulationConfig::Transient> tran_;
    std::vector<SimulationConfig::AC> ac_;
    std::vector<SimulationConfig::Distortion> disto_;
    bool op_ = false;
    std::size_t pz_ = 0, tf_ = 0, noise_ = 0, outputs_ = 0, ac_sensitivities_ = 0;
    SParameterConfig sparam_;
    bool run_ = false;
};

// A parameter that the command alterparam has changed
struct AlteredParameter {
    std::string subcircuit;  // whose parameter it is; empty for a global one
    std::string name;
    std::string text;        // the new value, as behind the = of a .PARAM line
    std::size_t line;        // of the command
};

// What the commands of a .CONTROL block change in a netlist that is read again
struct ReadingChanges {
    std::vector<AlteredParameter> parameters;  // alterparam, from the last reset on
    std::vector<AlteredModel> models;          // altermod, up to the next reset
    std::string options;                       // option and set: the text of their .OPTIONS lines
    std::optional<Real> temperature;           // [K], of option temp
};

class DrawnNumbers;  // in netlist_parser.cpp

// The netlist as it was read, on which the commands of its .CONTROL block work
struct ControlledNetlist {
    std::unique_ptr<circuit::CircuitGraph> circuit;
    SimulationConfig config;
    ExpressionEvaluator evaluator;
    LineAnalyses lines;
    ControlAlterations alterations;
    std::vector<std::shared_ptr<TimedSourceWaveform>> pending_source_times;
    std::set<std::string> warned_card_names;
    std::vector<AlteredModel> altered_models;
    /// Reads the netlist again as this one was, up to the commands, with
    /// other values of global parameters and at a temperature [K]
    std::function<std::unique_ptr<ControlledNetlist>(const std::map<std::string, Real>&, Real)> read_again;
    /// The circuit with the alterations in force and its subcircuits expanded,
    /// for an analysis whose result a command needs. Empty where the program
    /// reads the netlist again for each value of a .STEP: the commands from
    /// there on have their results then.
    std::function<NetlistReading()> read_for_analysis;
    std::shared_ptr<DrawnNumbers> numbers;  // that the random functions have given
};

// Reads the netlist with changes, and with the random numbers of another
// reading or, without one, with the next
using NetlistReader = std::function<std::unique_ptr<ControlledNetlist>(const ReadingChanges&, const ControlledNetlist*)>;

std::vector<std::string> waveform_arguments(const std::vector<std::string>& tokens, std::size_t first);
std::string preprocess_control_blocks(
    const std::string& content,
    ControlBlock& control_block);
void execute_control_commands(std::vector<std::unique_ptr<ControlledNetlist>>& readings, const NetlistReader& read);

} // namespace kirimaspice::parser

// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/control_commands.hpp
// The commands of a .CONTROL block, and the analyses in their order
#pragma once

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/core/types.hpp"
#include "kirimaspice/parser/control_alterations.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace kirimaspice::parser {

// The analyses that the lines of the netlist ask for. The run command asks for
// all of them where it stands; those of a netlist without it follow the
// .CONTROL block, as in ngspice-47.
class LineAnalyses {
public:
    LineAnalyses(const SimulationConfig& config, std::vector<DCSweepConfig> dc,
                 std::vector<SimulationConfig::Transient> tran, std::vector<SimulationConfig::AC> ac,
                 std::vector<SimulationConfig::Distortion> disto)
        : dc_(std::move(dc)), tran_(std::move(tran)), ac_(std::move(ac)), disto_(std::move(disto)), op_(config.op_requested),
          pz_(config.pz.enabled ? config.earlier_pz.size() + 1 : 0),
          tf_(config.tf.enabled ? config.earlier_tf.size() + 1 : 0),
          noise_(config.noise.enabled ? config.earlier_noise.size() + 1 : 0),
          outputs_(config.sensitivity.outputs.size()), ac_sensitivities_(config.ac_sensitivity.size()),
          sparam_(config.sparam) {}

    // There is one S-parameter request: the last
    static void request_sparam(SimulationConfig& config, std::size_t alterations) {
        auto& order = config.control_sweeps.order;
        std::erase_if(order, [](const auto& earlier) { return earlier.kind == Kind::SP; });
        order.push_back({Kind::SP, 0, 1, alterations});
    }

    // The run command, after `alterations` of them
    bool run(SimulationConfig& config, std::size_t alterations) {
        const auto before = config.control_sweeps.order.size();
        const auto every = [](Kind) { return true; };
        request(config, alterations, every);
        run_ = true;
        return config.control_sweeps.order.size() > before;
    }

    // The end of the netlist: the lines without a run command. Commands of the
    // same kind take the place of the .DC, .TRAN, .AC, .DISTO, .OP and .SP lines.
    void finish(SimulationConfig& config) {
        if (run_) return;
        const auto commands = config.control_sweeps.order;
        request(config, AnalysisRequest::kAllAlterations, [&](Kind kind) {
            return std::ranges::none_of(commands, [&](const auto& command) { return command.kind == kind; });
        });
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
    bool op_;
    std::size_t pz_, tf_, noise_, outputs_, ac_sensitivities_;
    SParameterConfig sparam_;
    bool run_ = false;
};

std::vector<std::string> waveform_arguments(const std::vector<std::string>& tokens, std::size_t first);
std::string preprocess_control_blocks(
    const std::string& content,
    ControlBlock& control_block);
void execute_control_commands(
    ControlBlock& control_block,
    parser::ExpressionEvaluator& evaluator,
    SimulationConfig& config,
    circuit::CircuitGraph& circuit,
    ControlAlterations& alterations,
    LineAnalyses& lines);

} // namespace kirimaspice::parser

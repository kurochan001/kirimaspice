// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/core/matrix_types.hpp"
#include "kirimaspice/core/types.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"
#include "kirimaspice/util/string_utils.hpp"
#include <spdlog/spdlog.h>
#include <algorithm>
#include <set>
#include <string>
#include <vector>

namespace kirimaspice::output {

/// The signals that the output files hold: every node voltage and branch
/// current, or, with .SAVE, those it names, as ngspice-45.2 keeps in its raw
/// file the scale and the vectors of its .save lines, of every analysis, and
/// everything for .save all (run 2026-11-28) and nothing for .save none; the print command of a
/// .control block keeps everything there, and here (Output::saved_signals
/// holds the .SAVE lines' signals alone). .OPTIONS SAVECURRENTS adds every
/// current to those of .SAVE, as in ngspice-47 (run 2026-12-26), and .PROBE adds its
/// signals to those of .SAVE or to all. A signal is v(<node>), i(<source>), an operating
/// value @<device>[<value>] or a node's name; names are not case-sensitive. One that names
/// no node or source is left out with a warning. The raw files (ASCII and
/// binary) and the SSF file take their signals from here.
class SavedSignals {
public:
    /// @param node_names the circuit's node names, ground first
    ///        (CircuitGraph::get_node_names)
    /// @param branch_names the names of the branches, in their order
    /// @param probe_nodes the nodes behind the probes of currents
    ///        (CircuitGraph::probe_nodes), which only .SAVE by name keeps
    /// @param device_values the names of the operating values of devices
    ///        (CircuitGraph::device_value_names), which only .SAVE and .PROBE by name keep
    SavedSignals(const SimulationConfig::Output& output, const std::vector<std::string>& node_names,
                 const std::vector<std::string>& branch_names, const std::set<std::string>& probe_nodes = {},
                 const std::vector<std::string>& device_values = {})
        : node_names_(node_names), branch_names_(branch_names), device_values_(device_values),
          keep_values_(device_values.size(), false) {
        const std::size_t nodes = node_names.empty() ? 0 : node_names.size() - 1;
        const bool all = output.saved_signals.empty();
        std::vector<bool> circuit_nodes(nodes);
        for (std::size_t k = 0; k < nodes; ++k) circuit_nodes[k] = !probe_nodes.contains(node_names[k + 1]);
        keep_nodes_ = all ? circuit_nodes : std::vector<bool>(nodes, false);
        keep_branches_.assign(branch_names.size(), all || output.save_currents);
        // Those of .PROBE are among the signals of .SAVE already, if there are any
        for (const auto& signal : all ? output.probe_signals : output.saved_signals) {
            if (util::equals_icase(signal, "all")) {
                keep_nodes_ = circuit_nodes;
                keep_branches_.assign(branch_names.size(), true);
                continue;
            }
            if (util::equals_icase(signal, "none")) continue;  // none but the others, as in ngspice-47
            std::string kind = "V";
            std::string name = signal;
            const auto open = signal.find('(');
            if (open != std::string::npos && signal.back() == ')') {
                kind = signal.substr(0, open);
                name = signal.substr(open + 1, signal.size() - open - 2);
            }
            bool found = false;
            for (std::size_t k = 0; k < device_values.size(); ++k) {
                if (!device_values[k].empty() && util::equals_icase(device_values[k], name)) {
                    keep_values_[k] = true;
                    found = true;
                }
            }
            if (found) continue;
            if (util::equals_icase(kind, "V")) {
                for (std::size_t id = 1; id < node_names.size(); ++id) {
                    if (util::equals_icase(node_names[id], name)) {
                        keep_nodes_[id - 1] = true;
                        found = true;
                    }
                }
            } else if (util::equals_icase(kind, "I")) {
                for (std::size_t k = 0; k < branch_names.size(); ++k) {
                    if (util::equals_icase(branch_names[k], name)) {
                        keep_branches_[k] = true;
                        found = true;
                    }
                }
            }
            if (!found) {
                const bool probed = std::find(output.probe_signals.begin(), output.probe_signals.end(), signal) != output.probe_signals.end();
                spdlog::warn("{} {}: no such node, element or value; left out", probed ? ".PROBE" : ".SAVE", signal);
            }
        }
    }

    bool keeps_all() const {
        return std::find(keep_nodes_.begin(), keep_nodes_.end(), false) == keep_nodes_.end() &&
               std::find(keep_branches_.begin(), keep_branches_.end(), false) == keep_branches_.end() &&
               std::find(keep_values_.begin(), keep_values_.end(), true) == keep_values_.end();
    }

    /// The node names the files take, ground first as the writers expect
    std::vector<std::string> node_names() const {
        std::vector<std::string> names;
        if (!node_names_.empty()) {
            names.push_back(node_names_.front());
        }
        for (std::size_t k = 0; k < keep_nodes_.size(); ++k) {
            if (keep_nodes_[k]) names.push_back(node_names_[k + 1]);
        }
        return names;
    }

    /// The names of the branch currents the files take, and then those of the
    /// operating values of devices, @<device>[<value>] (branch_signal)
    std::vector<std::string> branch_names() const {
        std::vector<std::string> names;
        for (std::size_t k = 0; k < keep_branches_.size(); ++k) {
            if (keep_branches_[k]) names.push_back(branch_names_[k]);
        }
        for (std::size_t k = 0; k < keep_values_.size(); ++k) {
            if (keep_values_[k]) names.push_back(device_values_[k]);
        }
        return names;
    }

    /// The kept node voltages of a solution (node k + 1 at element k)
    DenseVector nodes(const DenseVector& voltages) const { return pick(voltages, keep_nodes_); }
    /// The kept branch currents and operating values, as branch_names has them
    DenseVector branches(const DenseVector& currents, const DenseVector& device_values = {}) const {
        DenseVector kept = pick(currents, keep_branches_);
        const DenseVector values = pick(device_values, keep_values_);
        kept.insert(kept.end(), values.begin(), values.end());
        return kept;
    }

    DCSweepResult apply(DCSweepResult result) const {
        for (auto& point : result.points) {
            point.node_voltages = nodes(point.node_voltages);
            point.branch_currents = branches(point.branch_currents, point.device_values);
        }
        return result;
    }

    solvers::TransientResult apply(solvers::TransientResult result) const {
        for (auto& point : result.timepoints) {
            point.node_voltages = nodes(point.node_voltages);
            point.branch_currents = branches(point.branch_currents, point.device_values);
        }
        return result;
    }

private:
    static DenseVector pick(const DenseVector& values, const std::vector<bool>& keep) {
        DenseVector kept;
        for (std::size_t k = 0; k < values.size() && k < keep.size(); ++k) {
            if (keep[k]) kept.push_back(values[k]);
        }
        return kept;
    }

    std::vector<std::string> node_names_, branch_names_, device_values_;
    std::vector<bool> keep_nodes_, keep_branches_, keep_values_;
};

}  // namespace kirimaspice::output

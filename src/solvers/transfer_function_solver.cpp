// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/solvers/transfer_function_solver.cpp
#include "kirimaspice/solvers/transfer_function_solver.hpp"

#include <fmt/format.h>
#include <fmt/ostream.h>
#include <spdlog/spdlog.h>

#include <cmath>
#include <iostream>
#include <optional>

#include "kirimaspice/devices/current_source.hpp"
#include "kirimaspice/devices/voltage_source.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/output_signal.hpp"
#include "kirimaspice/util/string_utils.hpp"

namespace kirimaspice {

namespace {

/// The resistance printed for an input that draws no current, as ngspice
/// prints 1e20 for an infinite impedance
constexpr Real kInfiniteResistance = 1e20;

/// The input of .TF: an independent voltage source, by its branch, or an
/// independent current source, by its nodes
struct Input {
    bool voltage = true;
    BranchId branch = 0;
    NodeId np = NODE_GND, nn = NODE_GND;
};

std::optional<Input> input_source(const circuit::CircuitGraph& circuit, const std::string& name) {
    std::shared_ptr<devices::Device> device;
    try {
        device = circuit.get_device(name);
    } catch (const std::exception&) {
        return std::nullopt;
    }
    if (auto v = std::dynamic_pointer_cast<devices::VoltageSource>(device)) {
        return Input{true, v->branch_id(), NODE_GND, NODE_GND};
    }
    if (auto i = std::dynamic_pointer_cast<devices::CurrentSource>(device)) {
        return Input{false, 0, i->nodes()[0], i->nodes()[1]};
    }
    return std::nullopt;
}

/// Sets `success` when the three results are finite. A value that is not
/// finite is no result: a gain beyond the range of a double is inf, and the
/// difference of two such nodes is nan. The analysis then fails with a
/// message, as .AC and .NOISE fail on such a value; ngspice-45.2 prints inf
/// and nan there (run 2026-11-28).
void finish(TransferFunctionResult& result) {
    const struct {
        const char* what;
        Real value;
    } values[] = {{"transfer function", result.transfer_gain},
                  {"input resistance", result.input_resistance},
                  {"output resistance", result.output_resistance}};
    for (const auto& v : values) {
        if (!std::isfinite(v.value)) {
            spdlog::error(".TF: the {} is not finite ({})", v.what, v.value);
            return;
        }
    }
    result.success = true;
}

}  // namespace

TransferFunctionSolver::TransferFunctionSolver(const circuit::CircuitGraph& circuit,
                                               const SimulationConfig& config)
    : circuit_(circuit), config_(config) {}

// The small-signal DC transfer function, as SPICE's .TF gives it: the
// circuit linearized at its operating point (every device's AC stamp at
// omega = 0, ACSolver::solve_excited), the sources' own values left out.
// With 1 at the input (1 V across a voltage source, 1 A through a current
// source, from n+ to n-), the output is the gain, and the input draws the
// current, or has the voltage, of the input resistance. With 1 A into the
// output (out of its second node), the input set to 0, the output's voltage
// is the output resistance. For a current output, i(<source>) of a voltage
// source, the gain is that source's branch current (into its + terminal)
// and its resistance is the driving-point resistance when observing the input
// voltage source itself. For another current output ngspice reports 1e20.
TransferFunctionResult TransferFunctionSolver::analyze() {
    TransferFunctionResult result;
    result.output_signal = config_.tf.output_signal;
    result.input_source = config_.tf.input_source;

    const auto output = solvers::output_signal(circuit_, config_.tf.output_signal);
    if (!output) {
        spdlog::error(".TF: the output must be v(<node>), v(<node>,<node>) or i(<voltage source>) of the "
                      "circuit, not {}",
                      config_.tf.output_signal);
        return result;
    }
    const auto input = input_source(circuit_, config_.tf.input_source);
    if (!input) {
        spdlog::error(".TF: the input must be an independent voltage or current source, not {}",
                      config_.tf.input_source);
        return result;
    }

    const std::size_t nodes = circuit_.num_nodes() - 1;
    auto voltage = [](const ComplexDenseVector& x, NodeId node) {
        return (node == NODE_GND || node - 1 >= x.size()) ? 0.0 : x[node - 1].real();
    };
    auto inject = [](ComplexMNASystem& sys, NodeId node, Real current) {
        if (node != NODE_GND) {
            sys.I[node - 1] += Complex(current, 0.0);
        }
    };

    solvers::ACSolver small_signal(circuit_, config_);
    const ComplexDenseVector x = small_signal.solve_excited(0.0, [&](ComplexMNASystem& sys) {
        if (input->voltage) {
            sys.I[sys.num_nodes + input->branch] = Complex(1.0, 0.0);
        } else {
            inject(sys, input->np, -1.0);
            inject(sys, input->nn, 1.0);
        }
    });
    if (x.empty()) {
        spdlog::error(".TF: the operating point or the small-signal solution failed");
        return result;
    }
    result.transfer_gain = output->value_in(x, nodes).real();
    if (input->voltage) {
        // The branch current flows into the + terminal: the source delivers -I
        const std::size_t k = nodes + input->branch;
        const Real current = k < x.size() ? -x[k].real() : 0.0;
        result.input_resistance = current != 0.0 ? 1.0 / current : kInfiniteResistance;
    } else {
        result.input_resistance = voltage(x, input->nn) - voltage(x, input->np);
    }

    if (output->current) {
        result.output_resistance = (input->voltage && output->branch == input->branch)
            ? result.input_resistance : kInfiniteResistance;
        finish(result);
        return result;
    }
    const ComplexDenseVector y = small_signal.solve_excited(0.0, [&](ComplexMNASystem& sys) {
        inject(sys, output->first, 1.0);
        inject(sys, output->second, -1.0);
    });
    if (y.empty()) {
        spdlog::error(".TF: the small-signal solution for the output resistance failed");
        return result;
    }
    result.output_resistance = voltage(y, output->first) - voltage(y, output->second);
    finish(result);
    return result;
}

void TransferFunctionSolver::print_result(const TransferFunctionResult& result) {
    if (!result.success) {
        fmt::print(std::cout, "\nTransfer function analysis FAILED\n");
        return;
    }
    fmt::print(std::cout, "\nTransfer Function Analysis Results\n");
    fmt::print(std::cout, "===================================\n");
    fmt::print(std::cout, "Output: {}\n", result.output_signal);
    fmt::print(std::cout, "Input:  {}\n\n", result.input_source);
    fmt::print(std::cout, "Transfer Gain:     {:.6e}\n", result.transfer_gain);
    fmt::print(std::cout, "Input Resistance:  {:.6e} Ω\n", result.input_resistance);
    fmt::print(std::cout, "Output Resistance: {:.6e} Ω\n\n", result.output_resistance);
}

} // namespace kirimaspice

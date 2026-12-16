// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/solvers/pole_zero_solver.cpp
#include "kirimaspice/solvers/pole_zero_solver.hpp"

#include "kirimaspice/devices/capacitor.hpp"
#include "kirimaspice/devices/current_source.hpp"
#include "kirimaspice/devices/inductor.hpp"
#include "kirimaspice/devices/voltage_source.hpp"
#include "kirimaspice/solvers/output_signal.hpp"
#include "kirimaspice/solvers/solver_factory.hpp"
#include "kirimaspice/solvers/temperature_utils.hpp"

#include <fmt/format.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <map>
#include <numbers>
#include <stdexcept>

namespace kirimaspice {
namespace {

using Port = solvers::OutputSignal;

Port voltage(NodeId positive, NodeId negative) {
    Port port;
    port.first = positive;
    port.second = negative;
    return port;
}

Port branch(BranchId index) {
    Port port;
    port.current = true;
    port.branch = index;
    return port;
}

// A port reads u^T x. The same incidence column u injects a unit input.
template<class Add>
void port_entries(const Port& port, std::uint32_t nodes, Add add) {
    if (port.current) {
        add(nodes + port.branch, 1.0);
    } else {
        if (port.first != NODE_GND) add(port.first - 1, 1.0);
        if (port.second != NODE_GND) add(port.second - 1, -1.0);
    }
}

DenseVector excitation(const Port& port, const MNASystem& system) {
    DenseVector rhs(system.b.size(), 0.0);
    port_entries(port, system.num_nodes, [&](auto row, Real sign) { rhs[row] += sign; });
    return rhs;
}

struct Storage {
    Port port;
    long double weight;  // C for a voltage across a capacitor, -L for a branch current
};

struct Polynomial {
    long double c0, c1, c2;
};

// Discard only roundoff relative to the terms from which this coefficient
// was formed. A small physical time constant by itself is significant.
long double coefficient(std::initializer_list<long double> terms) {
    long double sum = 0, magnitude = 0;
    for (const auto term : terms) {
        sum += term;
        magnitude += std::abs(term);
    }
    return std::isfinite(magnitude) &&
           std::abs(sum) <= 32 * std::numeric_limits<Real>::epsilon() * magnitude ? 0 : sum;
}

long double difference(long double a, long double b) {
    return coefficient({a, -b});
}

std::vector<ComplexPoleZero> roots(Polynomial p) {
    const auto scale = std::max({std::abs(p.c0), std::abs(p.c1), std::abs(p.c2)});
    if (!std::isfinite(p.c0) || !std::isfinite(p.c1) || !std::isfinite(p.c2))
        throw std::runtime_error("non-finite transfer polynomial");
    if (scale != 0.0L) {
        p.c0 /= scale;
        p.c1 /= scale;
        p.c2 /= scale;
    }
    std::vector<ComplexPoleZero> result;
    auto root = [&](long double re, long double im = 0.0L) {
        ComplexPoleZero z;
        z.value = {static_cast<Real>(re), static_cast<Real>(im)};
        if (!std::isfinite(z.value.real()) || !std::isfinite(z.value.imag()))
            throw std::runtime_error("pole or zero outside the finite range");
        z.is_real = im == 0.0L;
        const Real magnitude = std::abs(z.value);
        z.frequency_hz = magnitude / (2.0 * std::numbers::pi_v<Real>);
        z.damping_ratio = magnitude > 0.0 ? -z.value.real() / magnitude : 0.0;
        result.push_back(z);
    };
    if (p.c2 == 0) {
        if (p.c1 != 0) root(-p.c0 / p.c1);
        return result;
    }
    const long double discriminant = difference(p.c1 * p.c1, 4 * p.c0 * p.c2);
    if (discriminant < 0) {
        const auto re = -p.c1 / (2 * p.c2);
        const auto im = std::sqrt(-discriminant) / (2 * std::abs(p.c2));
        root(re, im);
        root(re, -im);
    } else if (discriminant == 0) {
        root(-p.c1 / (2 * p.c2));
        root(-p.c1 / (2 * p.c2));
    } else {
        const auto q = -0.5L * (p.c1 + std::copysign(std::sqrt(discriminant), p.c1));
        root(q / p.c2);
        root(p.c0 / q);
    }
    return result;
}

Port named_drive(const circuit::CircuitGraph& circuit, const std::string& name) {
    const auto device = circuit.get_device(name);
    if (const auto* v = dynamic_cast<const devices::VoltageSource*>(device.get()))
        return branch(v->branch_id());
    if (const auto* i = dynamic_cast<const devices::CurrentSource*>(device.get()))
        return voltage(i->nodes()[1], i->nodes()[0]);  // current leaves its positive node
    throw std::runtime_error("input must be an independent voltage or current source: " + name);
}

void add_voltage_constraint(MNASystem& system, BranchId id, NodeId np, NodeId nn) {
    const auto row = system.num_nodes + id;
    port_entries(voltage(np, nn), system.num_nodes, [&](auto node, Real sign) {
        system.G.add_entry(node, row, sign);
        system.G.add_entry(row, node, sign);
    });
}

void solve_transfer(const circuit::CircuitGraph& circuit, const SimulationConfig::PZ& pz,
                    Real temperature, PoleZeroResult& result) {
    const Port output = voltage(circuit.get_node_id(pz.node1), circuit.get_node_id(pz.node2));
    if (output.first == output.second)
        throw std::runtime_error("the two output terminals are the same node");
    const auto fixed_branches = static_cast<BranchId>(circuit.get_voltage_sources().size());
    BranchId branches = fixed_branches;
    Port drive;
    Port input_terminals;
    std::string input_label = pz.input_source;
    using Drive = SimulationConfig::PZ::Drive;
    if (pz.drive == Drive::NAMED_SOURCE) {
        drive = named_drive(circuit, pz.input_source);
    } else {
        input_terminals = voltage(circuit.get_node_id(pz.input_positive),
                                  circuit.get_node_id(pz.input_negative));
        if (input_terminals.first == input_terminals.second)
            throw std::runtime_error("the two input terminals are the same node");
        drive = pz.drive == Drive::VOLTAGE_PORT ? branch(branches++) : input_terminals;
        input_label = fmt::format("{}({},{})", pz.drive == Drive::VOLTAGE_PORT ? "V" : "I",
                                  pz.input_positive, pz.input_negative);
    }
    result.transfer_function = fmt::format("V({},{})/{}", pz.node1, pz.node2, input_label);

    // G+sE, with capacitors open and one ideal voltage constraint for each
    // inductor at s=0. The existing branch numbers keep their layout.
    std::vector<Storage> storage;
    std::map<std::pair<NodeId, NodeId>, long double> capacitances;
    const BranchId first_coil = branches;
    for (const auto& device : circuit.get_devices()) {
        switch (device->type()) {
        case DeviceType::CAPACITOR: {
            const auto& cap = static_cast<const devices::Capacitor&>(*device);
            // C u u^T is the same in either orientation. Branches across
            // the same two nodes therefore share one storage voltage.
            if (cap.np() != cap.nn())
                capacitances[std::minmax(cap.np(), cap.nn())] += cap.capacitance();
            break;
        }
        case DeviceType::INDUCTOR: {
            const auto& coil = static_cast<const devices::Inductor&>(*device);
            storage.push_back({branch(branches++), -coil.inductance()});
            break;
        }
        case DeviceType::RESISTOR: case DeviceType::VSOURCE: case DeviceType::ISOURCE:
        case DeviceType::VCVS: case DeviceType::VCCS: case DeviceType::CCCS: case DeviceType::CCVS:
            break;
        default:
            throw std::runtime_error("unsupported device in pole-zero analysis: " + device->name());
        }
    }
    if (storage.size() + capacitances.size() > 2)
        throw std::runtime_error("pole-zero analysis supports up to two capacitor node pairs or inductors in total");
    for (const auto& [nodes, capacitance] : capacitances)
        storage.push_back({voltage(nodes.first, nodes.second), capacitance});

    solvers::apply_temperature_to_devices(circuit, temperature);
    MNASystem system;
    system.resize(circuit.num_nodes() - 1, branches);
    if (pz.drive == Drive::VOLTAGE_PORT)
        add_voltage_constraint(system, drive.branch, input_terminals.first, input_terminals.second);
    BranchId coil_branch = first_coil;
    for (const auto& device : circuit.get_devices()) {
        if (device->type() == DeviceType::INDUCTOR) {
            add_voltage_constraint(system, coil_branch++, device->nodes()[0], device->nodes()[1]);
        } else {
            device->stamp_dc_linear(system, system.x);
        }
    }
    auto solver = solvers::make_solver(solvers::choose_backend());
    Real shift = 0.0;
    if (!solver->analyze_and_factorize(system.G)) {
        // A regular pencil of degree at most two cannot be singular at
        // all three of s=0,+1,-1. Even the first shift can be a pole.
        for (const Real trial : {1.0, -1.0}) {
            auto shifted = system.G;
            for (const auto& element : storage) {
                port_entries(element.port, system.num_nodes, [&](auto row, Real a) {
                    port_entries(element.port, system.num_nodes, [&](auto col, Real b) {
                        shifted.add_entry(row, col, trial * element.weight * a * b);
                    });
                });
            }
            if (solver->analyze_and_factorize(shifted)) {
                shift = trial;
                break;
            }
        }
        if (shift == 0.0)
            throw std::runtime_error("singular small-signal matrix at the input and output ports");
    }
    auto solve = [&](const Port& port) {
        DenseVector x(system.b.size());
        if (!solver->solve(excitation(port, system), x) ||
            !std::ranges::all_of(x, [](Real v) { return std::isfinite(v); }))
            throw std::runtime_error("the DC small-signal solve failed");
        return x;
    };

    // E = U diag(d) U^T. One solve per column of U gives the port
    // matrix A = U^T G^-1 U diag(d); det(I+sA) is the denominator.
    // With v = U^T G^-1 b and w = c^T G^-1 U diag(d), the numerator
    // is H(0) det(I+sA) - s w adj(I+sA) v.
    const auto driven = solve(drive);
    const long double gain = output.value_in(driven, system.num_nodes);
    std::array<std::array<long double, 2>, 2> a{};
    std::array<long double, 2> v{}, w{};
    for (std::size_t j = 0; j < storage.size(); ++j) {
        const auto x = solve(storage[j].port);
        v[j] = storage[j].port.value_in(driven, system.num_nodes);
        w[j] = output.value_in(x, system.num_nodes) * storage[j].weight;
        for (std::size_t i = 0; i < storage.size(); ++i)
            a[i][j] = storage[i].port.value_in(x, system.num_nodes) * storage[j].weight;
    }
    const auto& [a00, a01] = a[0];
    const auto& [a10, a11] = a[1];
    Polynomial denominator{1, coefficient({a00, a11}), difference(a00 * a11, a01 * a10)};
    // Accumulate each coefficient of the bordered determinant with the
    // magnitudes of *all* its products. A rank deficiency can cancel terms
    // from different cofactors even if neither cofactor is small.
    Polynomial numerator{gain,
        coefficient({gain * a00, gain * a11, -w[0] * v[0], -w[1] * v[1]}),
        coefficient({gain * a00 * a11, -gain * a01 * a10,
                     -w[0] * a11 * v[0], w[0] * a01 * v[1],
                     -w[1] * a00 * v[1], w[1] * a10 * v[0]})};

    if (shift != 0.0) {
        auto translate = [&](Polynomial& p) {
            p.c0 = difference(p.c0, shift * difference(p.c1, shift * p.c2));
            p.c1 = difference(p.c1, 2 * shift * p.c2);
        };
        translate(denominator);
        translate(numerator);
    }
    // The limit from positive real s, including common factors at zero.
    const std::array<long double, 3> n{numerator.c0, numerator.c1, numerator.c2};
    const std::array<long double, 3> d{denominator.c0, denominator.c1, denominator.c2};
    const auto first_n = std::find_if(n.begin(), n.end(), [](auto x) { return x != 0; });
    const auto first_d = std::find_if(d.begin(), d.end(), [](auto x) { return x != 0; });
    if (first_d == d.end()) throw std::runtime_error("singular transfer denominator");
    if (first_n != n.end()) {
        const auto order = (first_n - n.begin()) - (first_d - d.begin());
        if (order == 0) result.dc_gain = static_cast<Real>(*first_n / *first_d);
        if (order < 0) result.dc_gain = std::copysign(std::numeric_limits<Real>::infinity(),
                                                      *first_n / *first_d);
    }

    using Type = SimulationConfig::PZ::AnalysisType;
    if (pz.type != Type::POLES_ONLY) {
        if (numerator.c0 == 0 && numerator.c1 == 0 && numerator.c2 == 0)
            throw std::runtime_error("the transfer is identically zero");
        result.zeros = roots(numerator);
    }
    if (pz.type != Type::ZEROS_ONLY) result.poles = roots(denominator);
    result.success = true;
}

} // namespace

PoleZeroResult PoleZeroSolver::analyze(const circuit::CircuitGraph& circuit,
                                       const SimulationConfig& config) {
    return analyze(circuit, config.pz, config.temperature);
}

PoleZeroResult PoleZeroSolver::analyze(const circuit::CircuitGraph& circuit,
                                       const SimulationConfig::PZ& request, Real temperature) {
    PoleZeroResult result;
    if (!request.enabled) return result;
    try {
        solve_transfer(circuit, request, temperature, result);
    } catch (const std::exception& e) {
        result.error_message = e.what();
        spdlog::error(".PZ: {}", result.error_message);
    }
    return result;
}

void PoleZeroSolver::print_result(const PoleZeroResult& result) {
    if (!result.success) {
        fmt::print("\nPole-Zero analysis failed: {}\n", result.error_message);
        return;
    }

    fmt::print("\n");
    fmt::print("Pole-Zero Analysis Results\n");
    fmt::print("===========================\n");
    fmt::print("Transfer Function: {}\n", result.transfer_function);
    fmt::print("DC Gain: {:.6e}\n", result.dc_gain);
    fmt::print("\n");

    // Print poles
    if (!result.poles.empty()) {
        fmt::print("Poles (s-plane):\n");
        fmt::print("{:>5} {:>15} {:>15} {:>15} {:>12}\n",
                   "No.", "Real (σ)", "Imag (jω)", "Frequency (Hz)", "Damping (ζ)");
        fmt::print("{:->5} {:->15} {:->15} {:->15} {:->12}\n",
                   "", "", "", "", "");

        for (size_t i = 0; i < result.poles.size(); ++i) {
            const auto& pole = result.poles[i];
            fmt::print("{:5d} {:15.6e} {:15.6e} {:15.6e} {:12.6f}\n",
                      i + 1,
                      pole.value.real(),
                      pole.value.imag(),
                      pole.frequency_hz,
                      pole.damping_ratio);
        }
        fmt::print("\n");
    }

    // Print zeros
    if (!result.zeros.empty()) {
        fmt::print("Zeros (s-plane):\n");
        fmt::print("{:>5} {:>15} {:>15} {:>15} {:>12}\n",
                   "No.", "Real (σ)", "Imag (jω)", "Frequency (Hz)", "Damping (ζ)");
        fmt::print("{:->5} {:->15} {:->15} {:->15} {:->12}\n",
                   "", "", "", "", "");

        for (size_t i = 0; i < result.zeros.size(); ++i) {
            const auto& zero = result.zeros[i];
            fmt::print("{:5d} {:15.6e} {:15.6e} {:15.6e} {:12.6f}\n",
                      i + 1,
                      zero.value.real(),
                      zero.value.imag(),
                      zero.frequency_hz,
                      zero.damping_ratio);
        }
        fmt::print("\n");
    }
}

} // namespace kirimaspice

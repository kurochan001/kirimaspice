// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/solvers/pole_zero_solver.cpp
#include "kirimaspice/solvers/pole_zero_solver.hpp"

#include "kirimaspice/devices/behavioral_source.hpp"
#include "kirimaspice/devices/bjt_npn.hpp"
#include "kirimaspice/devices/bjt_pnp.hpp"
#include "kirimaspice/devices/capacitor.hpp"
#include "kirimaspice/devices/current_source.hpp"
#include "kirimaspice/devices/finfet.hpp"
#include "kirimaspice/devices/ground_path.hpp"
#include "kirimaspice/devices/inductor.hpp"
#include "kirimaspice/devices/jfet.hpp"
#include "kirimaspice/devices/mesfet.hpp"
#include "kirimaspice/devices/mosfet_bsim3.hpp"
#include "kirimaspice/devices/mosfet_bsim4.hpp"
#include "kirimaspice/devices/mosfet_level1.hpp"
#include "kirimaspice/devices/mosfet_level3.hpp"
#include "kirimaspice/devices/mutual_inductance.hpp"
#include "kirimaspice/devices/voltage_source.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/output_signal.hpp"
#include "kirimaspice/solvers/pencil_roots.hpp"
#include "kirimaspice/solvers/solver_factory.hpp"
#include "kirimaspice/solvers/temperature_utils.hpp"

#include <fmt/format.h>
#include <fmt/ostream.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <initializer_list>
#include <iostream>
#include <limits>
#include <map>
#include <numbers>
#include <numeric>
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

constexpr unsigned max_storage = 4;
using Polynomial = std::array<long double, max_storage + 1>;  // ascending powers
using PortMatrix = std::array<Polynomial, max_storage + 1>;

// A coefficient may cancel between different determinants. Keep the scale
// of every constituent product until all terms of that power are present.
struct CoefficientSum {
    long double sum = 0, magnitude = 0;

    void add(long double term) {
        sum += term;
        magnitude += std::abs(term);
    }

    long double value() const {
        return std::isfinite(magnitude) &&
               std::abs(sum) <= 32 * std::numeric_limits<Real>::epsilon() * magnitude ? 0 : sum;
    }
};

// The contribution to E is the injection column times a weighted sum
// of sensing rows. A controlled charge may sense a different port.
struct Storage {
    Port port;
    struct Term { Port sense; long double weight; };
    std::vector<Term> terms;

    long double value_in(const DenseVector& x, std::uint32_t nodes) const {
        CoefficientSum total;
        for (const auto& [sense, weight] : terms) total.add(weight * sense.value_in(x, nodes));
        return total.value();
    }
};

long double coefficient(std::initializer_list<long double> terms) {
    CoefficientSum total;
    for (const auto term : terms) total.add(term);
    return total.value();
}

// Expand a minor of the at-most-5x5 port matrix along its first row.
// The signs alternate over the remaining columns.
void add_minor(CoefficientSum& total, const PortMatrix& matrix,
               unsigned rows, unsigned columns, long double product = 1) {
    if (rows == 0) {
        total.add(product);
        return;
    }
    const auto row = std::countr_zero(rows);
    for (unsigned left = columns; left != 0; left &= left - 1) {
        const auto col = std::countr_zero(left);
        add_minor(total, matrix, rows & (rows - 1), columns ^ (1u << col),
                  product * matrix[row][col]);
        product = -product;
    }
}

struct Transfer {
    Polynomial numerator{}, denominator{};
};

Transfer transfer_polynomials(const PortMatrix& matrix, unsigned n, long double shift) {
    // In det(I+tA), the coefficient of t^k is the sum of the principal
    // minors of A of size k. Border each minor by v, w and gain for the
    // transfer numerator, det([I+tA, v; t*w, gain]).
    std::array<CoefficientSum, max_storage + 1> num{}, den{};
    const unsigned border = 1u << n;
    for (unsigned subset = 0; subset < border; ++subset) {
        const auto power = std::popcount(subset);
        add_minor(den[power], matrix, subset, subset);
        add_minor(num[power], matrix, subset | border, subset | border);
    }
    auto polynomial = [&](const auto& sums) -> Polynomial {
        // Translate t=s-shift with the binomial coefficients, retaining the
        // scale of the terms which may cancel in each coefficient.
        Polynomial poly{};
        for (unsigned j = 0; j <= n; ++j) {
            CoefficientSum sum;
            long double factor = 1;
            for (unsigned k = j; k <= n; ++k) {
                sum.add(factor * sums[k].value());
                factor *= -shift * (k + 1) / (k + 1 - j);
            }
            poly[j] = sum.value();
        }
        return poly;
    };
    return {polynomial(num), polynomial(den)};
}

// Start at the inflection and bracket an outer real root. For a cubic with
// a double root, this selects the simple root and leaves the double root to
// the quadratic. Reversed Horner evaluation avoids cubing a large frequency.
long double real_cubic_root(const Polynomial& p, long double inflection) {
    const auto [d, c, b, a, quartic] = p;
    auto value = [&](long double x) {
        if (std::abs(x) <= 1)
            return std::fma(std::fma(std::fma(a, x, b), x, c), x, d);
        const auto u = 1 / x;
        const auto reversed = std::fma(std::fma(std::fma(d, u, c), u, b), u, a);
        return x < 0 ? -reversed : reversed;
    };
    long double near = inflection;
    const auto at_turn = value(near);
    if (at_turn == 0) return near;
    const bool negative = std::signbit(at_turn);
    const bool left = negative == std::signbit(a);
    const auto limit = std::numeric_limits<long double>::max();
    long double far = std::copysign(std::max(1.0L, std::abs(near)), left ? -1.0L : 1.0L);
    while (true) {
        const auto at_far = value(far);
        if (at_far == 0) return far;
        if (std::signbit(at_far) != negative) break;
        if (std::abs(far) == limit)
            throw std::runtime_error("pole or zero outside the finite range");
        far = std::copysign(std::min(2 * std::abs(far), limit), far);
    }
    while (true) {
        const auto middle = std::midpoint(near, far);
        if (middle == near || middle == far) return middle;
        const auto at_middle = value(middle);
        if (at_middle == 0) return middle;
        if (std::signbit(at_middle) == negative) near = middle;
        else far = middle;
    }
}

ComplexPoleZero pole_or_zero(long double re, long double im = 0) {
    ComplexPoleZero z;
    z.value = {static_cast<Real>(re), static_cast<Real>(im)};
    if (!std::isfinite(z.value.real()) || !std::isfinite(z.value.imag()))
        throw std::runtime_error("pole or zero outside the finite range");
    z.is_real = im == 0;
    const Real magnitude = std::abs(z.value);
    z.frequency_hz = magnitude / (2.0 * std::numbers::pi_v<Real>);
    z.damping_ratio = magnitude > 0.0 ? -z.value.real() / magnitude : 0.0;
    return z;
}

std::vector<ComplexPoleZero> lower_order_roots(Polynomial p) {
    std::vector<ComplexPoleZero> result;
    auto root = [&](long double re, long double im = 0) {
        result.push_back(pole_or_zero(re, im));
    };
    if (p[3] != 0) {
        const auto [d, c, b, a, quartic] = p;
        if (d == 0) {
            root(0);
            p = {c, b, a, 0};
        } else {
            const auto turn = -(b / 3) / a;
            if (!std::isfinite(turn))
                throw std::runtime_error("pole or zero outside the finite range");
            // A triple root r satisfies c=-br and d=-cr/3. Recognize it
            // before trying to locate a sign change on its flat tangent.
            if (coefficient({c, b * turn}) == 0 && coefficient({d, (c / 3) * turn}) == 0) {
                for (int i = 0; i < 3; ++i) root(turn);
                return result;
            }
            const auto r = real_cubic_root(p, turn);
            root(r);
            // P=(s-r)(a s^2+B s+C). Compute B from the end with less
            // absolute roundoff, including for widely separated poles.
            const auto constant = -d / r;
            const auto tail_scale = (std::abs(constant) + std::abs(c)) / std::abs(r);
            const auto head_scale = std::abs(b) + std::abs(a * r);
            const auto linear = head_scale <= tail_scale ? std::fma(a, r, b) : (constant - c) / r;
            p = {constant, linear, a, 0};
        }
    }
    const auto scale = std::max({std::abs(p[0]), std::abs(p[1]), std::abs(p[2])});
    if (scale != 0) for (auto& x : p) x /= scale;
    const auto [c, b, a, cubic, quartic] = p;
    if (a == 0) {
        if (b != 0) root(-c / b);
        return result;
    }
    const long double discriminant = coefficient({b * b, -4 * c * a});
    if (discriminant < 0) {
        const auto re = -b / (2 * a);
        const auto im = std::sqrt(-discriminant) / (2 * std::abs(a));
        root(re, im);
        root(re, -im);
    } else if (discriminant == 0) {
        root(-b / (2 * a));
        root(-b / (2 * a));
    } else {
        const auto q = -0.5L * (b + std::copysign(std::sqrt(discriminant), b));
        root(q / a);
        root(c / q);
    }
    return result;
}

std::vector<ComplexPoleZero> roots(const Polynomial& p) {
    if (!std::ranges::all_of(p, [](auto x) { return std::isfinite(x); }))
        throw std::runtime_error("non-finite transfer polynomial");
    if (p[4] == 0)
        return lower_order_roots(p);
    if (p[0] == 0) {
        auto result = lower_order_roots({p[1], p[2], p[3], p[4]});
        result.push_back(pole_or_zero(0));
        return result;
    }
    // Scale s by a power of two before forming the monic quartic.
    // The largest monic coefficient after scaling is of order one.
    long double log_scale = -std::numeric_limits<long double>::infinity();
    for (int i = 0; i < 4; ++i) {
        if (p[i] != 0)
            log_scale = std::max(log_scale,
                                 (std::log2(std::abs(p[i])) - std::log2(std::abs(p[4]))) / (4 - i));
    }
    const int exponent = static_cast<int>(std::ceil(log_scale));
    int leading_exp;
    const auto leading = std::frexp(p[4], &leading_exp);
    Polynomial scaled{};
    for (int i = 0; i < 4; ++i) {
        int e;
        const auto m = std::frexp(p[i], &e);
        scaled[i] = std::scalbn(m / leading, e - leading_exp - exponent * (4 - i));
        if (scaled[i] == 0 && p[i] != 0)
            throw std::runtime_error("quartic coefficients outside the finite range");
    }
    const auto [d, c, b, a, unused] = scaled;
    std::vector<ComplexPoleZero> result;
    auto root = [&](long double real, long double imag = 0) {
        result.push_back(pole_or_zero(std::scalbn(real, exponent), std::scalbn(imag, exponent)));
    };
    auto quadratic = [&](long double linear, long double constant) {
        for (const auto& z : lower_order_roots({constant, linear, 1}))
            root(z.value.real(), z.value.imag());
    };
    // A perfect square can have two double roots or a quadruple root.
    if (d > 0) {
        for (const auto q : {std::sqrt(d), -std::sqrt(d)}) {
            if (coefficient({b, -a * a / 4, -2 * q}) == 0 && coefficient({c, -a * q}) == 0) {
                quadratic(a / 2, q);
                quadratic(a / 2, q);
                return result;
            }
        }
    }
    // A real triple root is a root of P, P' and P''. Detect it before
    // roundoff splits it into a simple real root and a conjugate pair.
    for (const auto& candidate : lower_order_roots({2 * b, 6 * a, 12})) {
        if (!candidate.is_real)
            continue;
        const long double r = candidate.value.real();
        const auto r2 = r * r, r3 = r2 * r;
        if (r != 0 && coefficient({r3 * r, a * r3, b * r2, c * r, d}) == 0 &&
            coefficient({4 * r3, 3 * a * r2, 2 * b * r, c}) == 0) {
            root(r);
            root(r);
            root(r);
            root(((d / r) / r) / r);
            return result;
        }
    }
    // (x^2 + h x + q)(x^2 + k x + t). Eliminating h and k gives
    // the cubic below in y=q+t. Its largest real root gives a real
    // factorization: (q-t)^2 = y^2-4d, (h-k)^2 = a^2-4(b-y).
    const auto resolvent = lower_order_roots(
        {coefficient({4 * b * d, -a * a * d, -c * c}), coefficient({a * c, -4 * d}), -b, 1});
    long double y = -std::numeric_limits<long double>::infinity();
    for (const auto& z : resolvent)
        if (z.is_real)
            y = std::max(y, static_cast<long double>(z.value.real()));
    const auto dq = coefficient({y * y, -4 * d});
    const auto dh = coefficient({a * a, -4 * b, 4 * y});
    if (!std::isfinite(y) || dq < 0 || dh < 0)
        throw std::runtime_error("could not factor the quartic transfer polynomial");
    const auto q = (y + std::copysign(std::sqrt(dq), y)) / 2;
    if (q == 0)
        throw std::runtime_error("quartic factor outside the finite range");
    const auto t = d / q;
    long double h, k;
    if (std::abs(q - t) > .25L * (std::abs(q) + std::abs(t))) {
        // Well separated constants let the linear terms follow from
        // h+k=a, ht+kq=c, without subtracting a near-equal pair b,y.
        h = std::fma(a, q, -c) / (q - t);
        k = std::fma(-a, t, c) / (q - t);
    } else {
        h = (a + std::copysign(std::sqrt(dh), a)) / 2;
        k = h == 0 ? 0 : (b - y) / h;
        if (std::abs(h * t + k * q - c) > std::abs(h * q + k * t - c))
            std::swap(h, k);
    }
    quadratic(h, q);
    quadratic(k, t);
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

// The voltage between two terminals as the input: that of the source there,
// which may give the bias too, or one more branch, whose number is counted.
// A source the other way round drives the reversed input, whose transfer to
// the reversed output is the same.
Port voltage_drive(const circuit::CircuitGraph& circuit, const Port& terminals, Port& output, BranchId& branches) {
    for (const auto& device : circuit.get_devices()) {
        const auto* source = dynamic_cast<const devices::VoltageSource*>(device.get());
        if (!source) continue;
        const NodeId positive = source->nodes()[0], negative = source->nodes()[1];
        const bool reversed = positive == terminals.second && negative == terminals.first;
        if (reversed) std::swap(output.first, output.second);
        if (reversed || (positive == terminals.first && negative == terminals.second)) {
            return branch(source->branch_id());
        }
    }
    return branch(branches++);
}

void add_voltage_constraint(MNASystem& system, BranchId id, NodeId np, NodeId nn) {
    const auto row = system.num_nodes + id;
    port_entries(voltage(np, nn), system.num_nodes, [&](auto node, Real sign) {
        system.G.add_entry(node, row, sign);
        system.G.add_entry(row, node, sign);
    });
}

// Newton updates the junction limiters even on a failed iteration, and an
// operating point turns the switches. A separate small-signal request must
// not seed the next analysis with them: the states are those before again
// when this ends.
class KeptStates {
public:
    explicit KeptStates(const std::vector<devices::Device*>& all) {
        for (auto* device : all) {
            if (auto restore = device->checkpoint()) saved_.push_back(std::move(restore));
            device->reset_state();
        }
    }
    ~KeptStates() { for (auto& restore : saved_) restore(); }
    KeptStates(const KeptStates&) = delete;
    KeptStates& operator=(const KeptStates&) = delete;

private:
    std::vector<devices::Device::Checkpoint> saved_;
};

DenseVector solve_bias(const circuit::CircuitGraph& circuit, const SimulationConfig& config) {
    solvers::DCSolver dc(circuit, config);
    DenseVector bias;
    SolverStats stats;
    if (dc.solve(bias, stats) != ConvergenceStatus::SUCCESS)
        throw std::runtime_error("the DC operating point for pole-zero analysis did not converge");
    return bias;
}

// The small signal of a device from its AC stamp, which must be G + s E at
// s = jw: G goes to the system, a capacitance between two nodes to
// `add_capacitance` and any other element of E to `other`. The AC values of
// the sources have no part in it.
template<class AddCapacitance>
void add_ac_stamp(devices::Device& device, const DenseVector& bias, std::uint32_t branches, MNASystem& system,
                  const AddCapacitance& add_capacitance,
                  std::map<std::uint32_t, std::map<std::uint32_t, long double>>& other) {
    using Elements = std::map<std::pair<std::uint32_t, std::uint32_t>, Complex>;
    const auto refuse = [&] {
        throw std::runtime_error("unsupported device in pole-zero analysis: " + device.name() +
                                 ", whose small signal is not that of conductances, capacitances and inductances");
    };
    // Two frequencies outside a table show the same value
    if (device.type() == DeviceType::FREQUENCY_RESPONSE) refuse();
    if (const auto* source = dynamic_cast<const devices::BehavioralSource*>(&device);
        source && (source->reads_frequency() || source->integrates_or_delays())) {
        refuse();
    }
    device.linearize_at(bias);
    const auto stamp = [&](Real omega) {
        ComplexMNASystem ac;
        ac.resize(system.num_nodes, branches);
        ac.zero();
        device.stamp_ac(ac, omega, bias);
        Elements sums;
        for (std::size_t k = 0; k < ac.Y.nnz(); ++k) sums[{ac.Y.rows[k], ac.Y.cols[k]}] += ac.Y.values[k];
        return sums;
    };
    constexpr Real kFar = 1e6;
    const Elements at_one = stamp(1.0), far = stamp(kFar);
    std::map<std::pair<std::uint32_t, std::uint32_t>, Real> charges;
    for (const auto& [at, value] : at_one) {
        const auto there = far.find(at);
        const Complex expected(value.real(), kFar * value.imag());
        if (there == far.end() || !(std::abs(there->second - expected) <= 1e-9 * std::abs(expected))) refuse();
        if (value.real() != 0.0) system.G.add_entry(at.first, at.second, value.real());
        if (value.imag() != 0.0) charges[at] = value.imag();
    }
    // Two nodes with the same negative element for each other have a
    // capacitance between them, and what is left of the diagonal is one to
    // ground, but for the rounding of the sums
    std::map<std::uint32_t, Real> diagonal, size;
    for (const auto& [at, value] : charges) {
        if (at.first == at.second) {
            diagonal[at.first] += value;
            size[at.first] = std::abs(value);
        }
    }
    for (const auto& [at, value] : charges) {
        const auto [row, column] = at;
        if (row == column) continue;
        const auto mirror = charges.find({column, row});
        if (row < system.num_nodes && column < system.num_nodes && mirror != charges.end() && mirror->second == value) {
            if (row < column) add_capacitance(row + 1, column + 1, -value);
            diagonal[row] += value;
        } else {
            other[row][column] += value;
        }
    }
    for (const auto& [row, value] : diagonal) {
        if (std::abs(value) <= 16.0 * std::numeric_limits<Real>::epsilon() * size[row]) continue;
        if (row < system.num_nodes) add_capacitance(row + 1, NODE_GND, value);
        else other[row][row] += value;
    }
}

// The transfer of a circuit with more storage than the closed form of the
// polynomials takes: the poles are the s at which G + sE is singular, and the
// zeros those at which it is with the input as one more column and the output
// as one more row (pencil_roots)
void solve_large_transfer(const MNASystem& system, const std::vector<Storage>& storage, const Port& drive,
                          const Port& output, SimulationConfig::PZ::AnalysisType type, PoleZeroResult& result) {
    const std::uint32_t nodes = system.num_nodes;
    SparseMatrix charge;
    for (const auto& entry : storage) {
        port_entries(entry.port, nodes, [&](auto row, Real a) {
            for (const auto& [sense, weight] : entry.terms) {
                port_entries(sense, nodes, [&](auto col, Real b) {
                    charge.add_entry(row, col, static_cast<Real>(weight * a * b));
                });
            }
        });
    }
    auto bordered = system.G;
    const std::uint32_t last = system.size();
    bordered.n_rows = bordered.n_cols = last + 1;
    port_entries(drive, nodes, [&](auto row, Real sign) { bordered.add_entry(row, last, sign); });
    port_entries(output, nodes, [&](auto col, Real sign) { bordered.add_entry(last, col, sign); });

    const auto poles = solvers::pencil_roots(system.G, charge);
    if (!poles) throw std::runtime_error("singular small-signal matrix at the input and output ports");
    const auto zeros = solvers::pencil_roots(bordered, charge);

    // The gain at s = 0, or beside it with a pole and a zero there
    const auto at_origin = [](const std::vector<Complex>& roots) {
        return std::ranges::count(roots, Complex(0.0, 0.0));
    };
    const auto gain_at = [&](Real s) {
        auto matrix = system.G;
        for (std::size_t k = 0; k < charge.nnz(); ++k) {
            matrix.add_entry(charge.rows[k], charge.cols[k], s * charge.values[k]);
        }
        auto solver = solvers::make_solver(solvers::choose_backend());
        DenseVector x;
        if (!solver->analyze_and_factorize(matrix) || !solver->solve(excitation(drive, system), x)) {
            throw std::runtime_error("the DC small-signal solve failed");
        }
        return output.value_in(x, nodes);
    };
    if (zeros) {
        const auto order = at_origin(*zeros) - at_origin(*poles);
        Real beside = 0.0;
        if (at_origin(*poles) > 0) {
            beside = std::numeric_limits<Real>::infinity();
            for (const auto* roots : {&*poles, &*zeros}) {
                for (const Complex& root : *roots) {
                    if (root != Complex(0.0, 0.0)) beside = std::min(beside, 1e-6 * std::abs(root));
                }
            }
            if (!std::isfinite(beside)) beside = 1.0;
        }
        if (order == 0) result.dc_gain = static_cast<Real>(gain_at(beside));
        if (order < 0) result.dc_gain = std::copysign(std::numeric_limits<Real>::infinity(), gain_at(beside));
    }
    using Type = SimulationConfig::PZ::AnalysisType;
    const auto written = [](const std::vector<Complex>& roots) {
        std::vector<ComplexPoleZero> out;
        for (const Complex& root : roots) out.push_back(pole_or_zero(root.real(), root.imag()));
        return out;
    };
    if (type != Type::POLES_ONLY) {
        if (!zeros) throw std::runtime_error("the transfer is identically zero");
        result.zeros = written(*zeros);
    }
    if (type != Type::ZEROS_ONLY) result.poles = written(*poles);
    result.success = true;
}

void solve_transfer(const circuit::CircuitGraph& circuit, const SimulationConfig::PZ& pz,
                    const SimulationConfig& config, PoleZeroResult& result) {
    Port output = voltage(circuit.get_node_id(pz.node1), circuit.get_node_id(pz.node2));
    if (output.first == output.second)
        throw std::runtime_error("the two output terminals are the same node");
    const auto fixed_branches = static_cast<BranchId>(circuit.prepare());
    circuit.tell_floating_nodes(false);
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
        drive = pz.drive == Drive::VOLTAGE_PORT ? voltage_drive(circuit, input_terminals, output, branches)
                                                : input_terminals;
        input_label = fmt::format("{}({},{})", pz.drive == Drive::VOLTAGE_PORT ? "V" : "I",
                                  pz.input_positive, pz.input_negative);
    }
    result.transfer_function = fmt::format("V({},{})/{}", pz.node1, pz.node2, input_label);

    // G+sE, with capacitors open and one ideal voltage constraint for each
    // inductor at s=0. The existing branch numbers keep their layout.
    std::vector<Storage> storage;
    std::map<DeviceId, std::size_t> coil_index;
    std::vector<const devices::MutualInductance*> couplings;
    using NodePair = std::pair<NodeId, NodeId>;
    std::map<NodePair, std::map<NodePair, long double>> capacitances;
    auto add_charge = [&](NodeId p, NodeId n, NodeId cp, NodeId cn, Real value) {
        if (p == n || cp == cn || value == 0) return;
        const bool same_orientation = (p < n) == (cp < cn);
        capacitances[std::minmax(p, n)][std::minmax(cp, cn)] += same_orientation ? value : -value;
    };
    auto add_capacitance = [&](NodeId p, NodeId n, Real value) { add_charge(p, n, p, n, value); };
    std::vector<devices::Device*> junctions;
    const BranchId first_coil = branches;
    for (const auto& device : circuit.get_devices()) {
        switch (device->type()) {
        case DeviceType::CAPACITOR: {
            const auto& cap = static_cast<const devices::Capacitor&>(*device);
            // C u u^T is the same in either orientation. Branches across
            // the same two nodes therefore share one storage voltage.
            add_capacitance(cap.np(), cap.nn(), cap.capacitance());
            break;
        }
        case DeviceType::INDUCTOR: {
            const auto& coil = static_cast<const devices::Inductor&>(*device);
            if (coil.inductance() == 0.0) break;  // stores nothing; its AC stamp is a short
            coil_index.emplace(coil.id(), storage.size());
            const auto port = branch(branches++);
            storage.push_back({port, {{port, -coil.inductance()}}});
            break;
        }
        case DeviceType::MUTUAL_INDUCTANCE:
            couplings.push_back(static_cast<const devices::MutualInductance*>(device.get()));
            break;
        case DeviceType::MOSFET_N: case DeviceType::MOSFET_P:
        case DeviceType::MOSFET_LEVEL3_N: case DeviceType::MOSFET_LEVEL3_P:
        case DeviceType::BSIM4_ACCESS_RESISTANCE:
        case DeviceType::MOSFET_BSIM3_N: case DeviceType::MOSFET_BSIM3_P:
        case DeviceType::MOSFET_BSIM4_N: case DeviceType::MOSFET_BSIM4_P:
        case DeviceType::BJT_NPN: case DeviceType::BJT_PNP:
        case DeviceType::JFET_N: case DeviceType::JFET_P:
        case DeviceType::FINFET_N: case DeviceType::FINFET_P:
        case DeviceType::MESFET_N: case DeviceType::MESFET_P:
            junctions.push_back(device.get());
            break;
        default:
            if (!device->is_linear()) junctions.push_back(device.get());
        }
    }
    // A current with a relaxation time is an unknown of its own, as that of a coil is
    const BranchId first_delayed = branches;
    for (const auto* device : junctions) branches += device->delayed_currents();
    std::vector<devices::DelayedCurrent> delayed;
    solvers::apply_temperature_to_devices(circuit, config.temperature, config.gmin);
    // The small-signal test source does not change the netlist's DC bias. A
    // linear circuit has the same small signal at any bias.
    DenseVector bias(circuit.num_nodes() - 1 + fixed_branches, 0.0);
    const KeptStates states(junctions);
    if (!junctions.empty()) bias = solve_bias(circuit, config);
    auto junction_admittance = [&](NodeId np, NodeId nn, Real g, Real c) {
        add_capacitance(np, nn, c);
        return g;
    };
    MNASystem system;
    system.resize(circuit.num_nodes() - 1, branches);
    if (pz.drive == Drive::VOLTAGE_PORT && drive.branch >= fixed_branches)
        add_voltage_constraint(system, drive.branch, input_terminals.first, input_terminals.second);
    BranchId coil_branch = first_coil;
    // Charges that are not those of a capacitance between nodes: the row and
    // the column of each, and its value
    std::map<std::uint32_t, std::map<std::uint32_t, long double>> other_charges;
    for (const auto& device : circuit.get_devices()) {
        if (device->type() == DeviceType::INDUCTOR && static_cast<const devices::Inductor&>(*device).inductance() != 0.0) {
            add_voltage_constraint(system, coil_branch++, device->nodes()[0], device->nodes()[1]);
            // The branch of one that has been 0 H carries nothing
            if (const auto own = device->own_branch()) {
                const auto row = system.num_nodes + fixed_branches - 1 - *own;
                system.G.add_entry(row, row, 1.0);
            }
        } else if (device->type() == DeviceType::MOSFET_N) {
            static_cast<const devices::MOSFET_N&>(*device).stamp_small_signal(system.G, bias, add_capacitance);
        } else if (device->type() == DeviceType::MOSFET_P) {
            static_cast<const devices::MOSFET_P&>(*device).stamp_small_signal(system.G, bias, add_capacitance);
        } else if (device->type() == DeviceType::MOSFET_LEVEL3_N) {
            static_cast<const devices::MOSFET_Level3_N&>(*device).stamp_small_signal(system.G, bias, add_capacitance);
        } else if (device->type() == DeviceType::MOSFET_LEVEL3_P) {
            static_cast<const devices::MOSFET_Level3_P&>(*device).stamp_small_signal(system.G, bias, add_capacitance);
        } else if (device->type() == DeviceType::GROUND_PATH) {
            static_cast<const devices::GroundPath&>(*device).stamp_small_signal(system);
        } else if (device->type() == DeviceType::BSIM4_ACCESS_RESISTANCE) {
            device->stamp_dc_nonlinear(system, bias);
        } else if (device->type() == DeviceType::MOSFET_BSIM3_N) {
            static_cast<const devices::MOSFET_BSIM3_N&>(*device).stamp_small_signal(system.G, bias, add_charge);
        } else if (device->type() == DeviceType::MOSFET_BSIM3_P) {
            static_cast<const devices::MOSFET_BSIM3_P&>(*device).stamp_small_signal(system.G, bias, add_charge);
        } else if (device->type() == DeviceType::MOSFET_BSIM4_N) {
            static_cast<const devices::MOSFET_BSIM4_N&>(*device).stamp_small_signal(system.G, bias, add_charge, delayed);
        } else if (device->type() == DeviceType::MOSFET_BSIM4_P) {
            static_cast<const devices::MOSFET_BSIM4_P&>(*device).stamp_small_signal(system.G, bias, add_charge, delayed);
        } else if (device->type() == DeviceType::BJT_NPN) {
            static_cast<const devices::BJT_NPN&>(*device).stamp_small_signal(system.G, bias, add_capacitance, add_charge);
        } else if (device->type() == DeviceType::BJT_PNP) {
            static_cast<const devices::BJT_PNP&>(*device).stamp_small_signal(system.G, bias, add_capacitance, add_charge);
        } else if (device->type() == DeviceType::FINFET_N) {
            static_cast<const devices::FinFET_N&>(*device).stamp_small_signal(system.G, bias, add_capacitance);
        } else if (device->type() == DeviceType::FINFET_P) {
            static_cast<const devices::FinFET_P&>(*device).stamp_small_signal(system.G, bias, add_capacitance);
        } else if (device->type() == DeviceType::MESFET_N) {
            static_cast<const devices::MESFET_N&>(*device).stamp_small_signal(system.G, bias, add_capacitance);
        } else if (device->type() == DeviceType::MESFET_P) {
            static_cast<const devices::MESFET_P&>(*device).stamp_small_signal(system.G, bias, add_capacitance);
        } else if (device->type() == DeviceType::JFET_N) {
            static_cast<const devices::JFET_N&>(*device).stamp_small_signal(system.G, bias, junction_admittance);
        } else if (device->type() == DeviceType::JFET_P) {
            static_cast<const devices::JFET_P&>(*device).stamp_small_signal(system.G, bias, junction_admittance);
        } else if (device->type() != DeviceType::MUTUAL_INDUCTANCE && device->type() != DeviceType::CAPACITOR) {
            add_ac_stamp(*device, bias, fixed_branches, system, add_capacitance, other_charges);
        }
    }
    // i + tau di/dt = the sum of g v + c dv/dt, with tau = 1 / rate
    for (std::uint32_t row = system.num_nodes + first_delayed; const auto& i : delayed) {
        if (i.from != NODE_GND) system.G.add_entry(i.from - 1, row, 1.0);
        if (i.to != NODE_GND) system.G.add_entry(i.to - 1, row, -1.0);
        system.G.add_entry(row, row, 1.0);
        if (i.rate > 0.0) {
            other_charges[row][row] += 1.0L / i.rate;
            for (std::size_t k = 0; k < i.nodes.size(); ++k) {
                if (i.nodes[k] == NODE_GND) continue;
                system.G.add_entry(row, i.nodes[k] - 1, -i.g[k]);
                other_charges[row][i.nodes[k] - 1] -= i.c[k];
            }
        }
        ++row;
    }
    for (const auto& [row, columns] : other_charges) {
        const auto port_of = [&](std::uint32_t index) {
            return index < system.num_nodes ? voltage(index + 1, NODE_GND) : branch(index - system.num_nodes);
        };
        Storage charge{port_of(row), {}};
        for (const auto& [column, value] : columns) charge.terms.push_back({port_of(column), value});
        storage.push_back(std::move(charge));
    }
    for (const auto& [output_nodes, inputs] : capacitances) {
        Storage row{voltage(output_nodes.first, output_nodes.second), {}};
        for (const auto& [nodes, c] : inputs) {
            if (c != 0.0L) row.terms.push_back({voltage(nodes.first, nodes.second), c});
        }
        if (!row.terms.empty()) storage.push_back(std::move(row));
    }
    for (const auto* k : couplings) {
        if (k->mutual_inductance() == 0.0) continue;
        const auto i = coil_index.at(circuit.get_device(k->inductor1_name())->id());
        const auto j = coil_index.at(circuit.get_device(k->inductor2_name())->id());
        const Real mutual = k->mutual_inductance();
        storage[i].terms.push_back({storage[j].port, -mutual});
        storage[j].terms.push_back({storage[i].port, -mutual});
    }
    if (storage.size() > max_storage) {
        solve_large_transfer(system, storage, drive, output, pz.type, result);
        return;
    }
    const auto count = static_cast<unsigned>(storage.size());

    auto solver = solvers::make_solver(solvers::choose_backend());
    Real shift = 0.0;
    if (!solver->analyze_and_factorize(system.G)) {
        // A regular quartic pencil cannot be singular at five distinct points.
        for (const Real trial : {1.0, -1.0, 2.0, -2.0}) {
            auto shifted = system.G;
            for (const auto& entry : storage) {
                port_entries(entry.port, system.num_nodes, [&](auto row, Real a) {
                    for (const auto& [sense, weight] : entry.terms) {
                        port_entries(sense, system.num_nodes, [&](auto col, Real b) {
                            shifted.add_entry(row, col, trial * weight * a * b);
                        });
                    }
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

    // With E = U V^T the reduced matrix is V^T (G + shift E)^-1 U.
    // Each column needs one solve. The border observes the output and
    // drives the input through the same factorization.
    const auto driven = solve(drive);
    PortMatrix matrix{};
    matrix[count][count] = output.value_in(driven, system.num_nodes);
    for (unsigned j = 0; j < count; ++j) {
        const auto x = solve(storage[j].port);
        matrix[j][count] = storage[j].value_in(driven, system.num_nodes);
        matrix[count][j] = output.value_in(x, system.num_nodes);
        for (unsigned i = 0; i < count; ++i)
            matrix[i][j] = storage[i].value_in(x, system.num_nodes);
    }
    auto [numerator, denominator] = transfer_polynomials(matrix, count, shift);
    if (shift != 0) {
        // G is singular. At s=0 the denominator vanishes, and the numerator
        // vanishes exactly when G bordered by the input and output is singular.
        // Translating back from a shift can leave distinct roundoff residues
        // in these constants and give a wrong DC limit for parallel windings.
        denominator[0] = 0;
        if (numerator[0] != 0) {
            auto bordered = system.G;
            const auto last = bordered.n_rows;
            bordered.n_rows = bordered.n_cols = last + 1;
            port_entries(drive, system.num_nodes, [&](auto row, Real sign) { bordered.add_entry(row, last, sign); });
            port_entries(output, system.num_nodes, [&](auto col, Real sign) { bordered.add_entry(last, col, sign); });
            if (!solver->analyze_and_factorize(bordered)) numerator[0] = 0;
        }
    }
    // The limit from positive real s, including common factors at zero.
    const auto first_n = std::find_if(numerator.begin(), numerator.end(), [](auto x) { return x != 0; });
    const auto first_d = std::find_if(denominator.begin(), denominator.end(), [](auto x) { return x != 0; });
    if (first_d == denominator.end()) throw std::runtime_error("singular transfer denominator");
    if (first_n != numerator.end()) {
        const auto order = (first_n - numerator.begin()) - (first_d - denominator.begin());
        if (order == 0) result.dc_gain = static_cast<Real>(*first_n / *first_d);
        if (order < 0) result.dc_gain = std::copysign(std::numeric_limits<Real>::infinity(),
                                                      *first_n / *first_d);
    }

    using Type = SimulationConfig::PZ::AnalysisType;
    if (pz.type != Type::POLES_ONLY) {
        if (first_n == numerator.end())
            throw std::runtime_error("the transfer is identically zero");
        result.zeros = roots(numerator);
    }
    if (pz.type != Type::ZEROS_ONLY) result.poles = roots(denominator);
    result.success = true;
}

} // namespace

PoleZeroResult PoleZeroSolver::analyze(const circuit::CircuitGraph& circuit,
                                       const SimulationConfig& config) {
    return analyze(circuit, config.pz, config);
}

PoleZeroResult PoleZeroSolver::analyze(const circuit::CircuitGraph& circuit,
                                       const SimulationConfig::PZ& request, Real temperature) {
    SimulationConfig config;
    config.temperature = temperature;
    return analyze(circuit, request, config);
}

PoleZeroResult PoleZeroSolver::analyze(const circuit::CircuitGraph& circuit,
                                       const SimulationConfig::PZ& request, const SimulationConfig& config) {
    PoleZeroResult result;
    if (!request.enabled) return result;
    try {
        solve_transfer(circuit, request, config, result);
    } catch (const std::exception& e) {
        result.error_message = e.what();
        spdlog::error(".PZ: {}", result.error_message);
    }
    return result;
}

void PoleZeroSolver::print_result(const PoleZeroResult& result) {
    if (!result.success) {
        fmt::print(std::cout, "\nPole-Zero analysis failed: {}\n", result.error_message);
        return;
    }

    fmt::print(std::cout, "\n");
    fmt::print(std::cout, "Pole-Zero Analysis Results\n");
    fmt::print(std::cout, "===========================\n");
    fmt::print(std::cout, "Transfer Function: {}\n", result.transfer_function);
    fmt::print(std::cout, "DC Gain: {:.6e}\n", result.dc_gain);
    fmt::print(std::cout, "\n");

    // Print poles
    if (!result.poles.empty()) {
        fmt::print(std::cout, "Poles (s-plane):\n");
        fmt::print(std::cout, "{:>5} {:>15} {:>15} {:>15} {:>12}\n",
                   "No.", "Real (σ)", "Imag (jω)", "Frequency (Hz)", "Damping (ζ)");
        fmt::print(std::cout, "{:->5} {:->15} {:->15} {:->15} {:->12}\n",
                   "", "", "", "", "");

        for (size_t i = 0; i < result.poles.size(); ++i) {
            const auto& pole = result.poles[i];
            fmt::print(std::cout, "{:5d} {:15.6e} {:15.6e} {:15.6e} {:12.6f}\n",
                      i + 1,
                      pole.value.real(),
                      pole.value.imag(),
                      pole.frequency_hz,
                      pole.damping_ratio);
        }
        fmt::print(std::cout, "\n");
    }

    // Print zeros
    if (!result.zeros.empty()) {
        fmt::print(std::cout, "Zeros (s-plane):\n");
        fmt::print(std::cout, "{:>5} {:>15} {:>15} {:>15} {:>12}\n",
                   "No.", "Real (σ)", "Imag (jω)", "Frequency (Hz)", "Damping (ζ)");
        fmt::print(std::cout, "{:->5} {:->15} {:->15} {:->15} {:->12}\n",
                   "", "", "", "", "");

        for (size_t i = 0; i < result.zeros.size(); ++i) {
            const auto& zero = result.zeros[i];
            fmt::print(std::cout, "{:5d} {:15.6e} {:15.6e} {:15.6e} {:12.6f}\n",
                      i + 1,
                      zero.value.real(),
                      zero.value.imag(),
                      zero.frequency_hz,
                      zero.damping_ratio);
        }
        fmt::print(std::cout, "\n");
    }
}

} // namespace kirimaspice

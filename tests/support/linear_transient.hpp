// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Independent solutions of linear circuits, to check the points of an
// adaptive transient analysis: the exact waveform, the formula of the
// integration method on the accepted steps, and the error of each step.
#pragma once

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/core/types.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace kirimaspice::test {

using State = std::vector<Real>;
using Matrix = std::vector<State>;

/// x' = a x + b from x(0) = 0: a source switched on at time 0 (UIC). The
/// last state is the voltage of the output node.
struct LinearSystem {
    Matrix a;
    State b;
    bool has_inductor = false;  ///< x[0] is the current out of V1
};

/// V1 at "in" and the sections R1 C1 ... RN CN with the nodes n1 ... nN
inline LinearSystem add_rc_ladder(circuit::CircuitGraph& circuit, const State& r, const State& c,
                                  Real voltage) {
    const std::size_t n = r.size();
    LinearSystem s{Matrix(n, State(n, 0.0)), State(n, 0.0)};
    circuit.add_voltage_source("V1", "in", "0", voltage);
    std::string previous = "in";
    for (std::size_t i = 0; i < n; ++i) {
        const std::string id = std::to_string(i + 1), node = "n" + id;
        circuit.add_resistor("R" + id, previous, node, r[i]);
        circuit.add_capacitor("C" + id, node, "0", c[i]);
        previous = node;
        s.a[i][i] -= 1.0 / (r[i] * c[i]);
        if (i > 0) s.a[i][i - 1] = 1.0 / (r[i] * c[i]);
        if (i + 1 < n) {
            s.a[i][i] -= 1.0 / (r[i + 1] * c[i]);
            s.a[i][i + 1] = 1.0 / (r[i + 1] * c[i]);
        }
    }
    s.b[0] = voltage / (r[0] * c[0]);
    return s;
}

/// V1 - R1 - L1 - C1 to ground, or without R1 when r is 0; the output is
/// the node n1 of the capacitor
inline LinearSystem add_series_rlc(circuit::CircuitGraph& circuit, Real r, Real l, Real c,
                                   Real voltage) {
    circuit.add_voltage_source("V1", "in", "0", voltage);
    if (r > 0.0) circuit.add_resistor("R1", "in", "mid", r);
    circuit.add_inductor("L1", r > 0.0 ? "mid" : "in", "n1", l);
    circuit.add_capacitor("C1", "n1", "0", c);
    return {{{-r / l, -1.0 / l}, {1.0 / c, 0.0}}, {voltage / l, 0.0}, true};
}

/// The exact solution a time dt after the state x0, by the exponential of
/// the matrix {{a, a x0 + b}, {0, 0}} (scaling and squaring)
inline State exact_flow(const LinearSystem& s, const State& x0, Real dt) {
    const std::size_t n = s.b.size();
    const auto product = [n](const Matrix& p, const Matrix& q) {
        Matrix r(n + 1, State(n + 1, 0.0));
        for (std::size_t i = 0; i <= n; ++i)
            for (std::size_t k = 0; k <= n; ++k)
                for (std::size_t j = 0; j <= n; ++j) r[i][j] += p[i][k] * q[k][j];
        return r;
    };
    Matrix h(n + 1, State(n + 1, 0.0));
    Real norm = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        h[i][n] = s.b[i] * dt;
        for (std::size_t j = 0; j < n; ++j) {
            h[i][j] = s.a[i][j] * dt;
            h[i][n] += h[i][j] * x0[j];
        }
        Real row = 0.0;
        for (const Real v : h[i]) row += std::abs(v);
        norm = std::max(norm, row);
    }
    int squarings = 0;
    for (; norm > 0.25; norm *= 0.5) ++squarings;
    for (auto& row : h)
        for (Real& v : row) v = std::ldexp(v, -squarings);
    Matrix sum(n + 1, State(n + 1, 0.0));
    for (std::size_t i = 0; i <= n; ++i) sum[i][i] = 1.0;
    Matrix term = sum;
    for (int k = 1; k <= 16; ++k) {
        term = product(term, h);
        for (std::size_t i = 0; i <= n; ++i)
            for (std::size_t j = 0; j <= n; ++j) sum[i][j] += (term[i][j] /= k);
    }
    for (int k = 0; k < squarings; ++k) sum = product(sum, sum);
    State x = x0;
    for (std::size_t i = 0; i < n; ++i) x[i] += sum[i][n];
    return x;
}

/// The states of the circuit at the points of a result
struct Trajectory {
    State t;
    std::vector<State> x;
};

inline Trajectory trajectory(const circuit::CircuitGraph& circuit, const LinearSystem& s,
                             const solvers::TransientResult& result) {
    Trajectory out;
    for (const auto& point : result.timepoints) {
        State x;
        if (s.has_inductor) x.push_back(-point.branch_currents.at(0));
        for (std::size_t i = 1; x.size() < s.b.size(); ++i)
            x.push_back(point.node_voltages.at(circuit.get_node_id("n" + std::to_string(i)) - 1));
        out.t.push_back(point.time);
        out.x.push_back(std::move(x));
    }
    return out;
}

/// Point n from the points before it by the variable-step BDF formula of
/// the given order (the derivative of the interpolating polynomial at the
/// new point is a x + b), or by the trapezoidal rule for order 0
inline State formula_step(const LinearSystem& s, const Trajectory& p, std::size_t n, int order) {
    const std::size_t size = s.b.size();
    const Real h = p.t[n] - p.t[n - 1];
    const Real share = order == 0 ? 0.5 : 1.0;  // of a x_n + b in the derivative
    State weight(order == 0 ? 2 : order + 1, 0.0);
    if (order == 0) {
        weight = {1.0 / h, -1.0 / h};
    } else {
        for (int q = 1; q <= order; ++q) {
            Real product = 1.0;
            for (int l = 1; l <= order; ++l)
                if (l != q) product *= (p.t[n] - p.t[n - l]) / (p.t[n - q] - p.t[n - l]);
            weight[q] = product / (p.t[n - q] - p.t[n]);
            weight[0] += 1.0 / (p.t[n] - p.t[n - q]);
        }
    }
    Matrix m(size, State(size, 0.0));
    State r(size, 0.0);
    for (std::size_t i = 0; i < size; ++i) {
        r[i] = s.b[i];
        for (std::size_t q = 1; q < weight.size(); ++q) r[i] -= weight[q] * p.x[n - q][i];
        for (std::size_t j = 0; j < size; ++j) {
            m[i][j] = -share * s.a[i][j];
            r[i] += (1.0 - share) * s.a[i][j] * p.x[n - 1][j];
        }
        m[i][i] += weight[0];
    }
    for (std::size_t c = 0; c < size; ++c) {  // Gauss, with pivots
        std::size_t pivot = c;
        for (std::size_t i = c + 1; i < size; ++i)
            if (std::abs(m[i][c]) > std::abs(m[pivot][c])) pivot = i;
        std::swap(m[pivot], m[c]);
        std::swap(r[pivot], r[c]);
        for (std::size_t i = c + 1; i < size; ++i) {
            const Real f = m[i][c] / m[c][c];
            for (std::size_t j = c; j < size; ++j) m[i][j] -= f * m[c][j];
            r[i] -= f * r[c];
        }
    }
    for (std::size_t c = size; c-- > 0;) {
        for (std::size_t j = c + 1; j < size; ++j) r[c] -= m[c][j] * r[j];
        r[c] /= m[c][c];
    }
    return r;
}

/// What the accepted points of an analysis show, for the output voltage
struct StepReport {
    Real worst_error = 0.0;    ///< largest distance from the exact waveform [V]
    Real worst_step = 0.0;     ///< largest error made in one step, over LTE_RELTOL |v| + LTE_ABSTOL
    Real worst_formula = 0.0;  ///< largest distance from the formula of the method [V]
    int highest_order = 0;     ///< highest BDF order that a step used
    Real longest = 0.0;        ///< longest step [s]
    Real growth = 0.0;         ///< largest ratio of a step to the one before
};

/// The formula of step n: the methods start with BE, and BDF2 and BDF3
/// raise the order as points become available
inline int named_order(IntegrationMethod method, std::size_t n) {
    switch (method) {
        case IntegrationMethod::TRAPEZOIDAL: return n == 1 ? 1 : 0;
        case IntegrationMethod::GEAR2: return n <= 2 ? 1 : 2;
        case IntegrationMethod::GEAR3: return n == 1 ? 1 : n <= 3 ? 2 : 3;
        default: return 1;
    }
}

inline StepReport check_steps(const circuit::CircuitGraph& circuit, const LinearSystem& s,
                              const solvers::TransientResult& result,
                              const SimulationConfig::Transient& config) {
    const Trajectory p = trajectory(circuit, s, result);
    const std::size_t out = s.b.size() - 1;
    StepReport report;
    for (std::size_t n = 1; n < p.t.size(); ++n) {
        const Real h = p.t[n] - p.t[n - 1], v = p.x[n][out];
        report.longest = std::max(report.longest, h);
        if (n > 1) report.growth = std::max(report.growth, h / (p.t[n - 1] - p.t[n - 2]));

        const Real exact = exact_flow(s, State(s.b.size(), 0.0), p.t[n])[out];
        report.worst_error = std::max(report.worst_error, std::abs(v - exact));
        const Real from_last = exact_flow(s, p.x[n - 1], h)[out];
        report.worst_step = std::max(
            report.worst_step,
            std::abs(v - from_last) / (config.lte_abstol + config.lte_reltol * std::max(std::abs(v), std::abs(from_last))));

        // With automatic order any one up to MAXORD may have made the step
        const bool automatic = config.use_adaptive_timestep && config.adaptive_order;
        const int first = automatic ? 1 : named_order(config.method, n);
        const int last = automatic ? static_cast<int>(std::min<std::size_t>({n, 3, config.max_order})) : first;
        Real nearest = 1e300;
        int used = first;
        for (int order = first; order <= last; ++order) {
            const State x = formula_step(s, p, n, order);
            const Real off = std::abs(x[out] - v);
            if (off < nearest) {
                nearest = off;
                used = order;
            }
        }
        report.worst_formula = std::max(report.worst_formula, nearest);
        report.highest_order = std::max(report.highest_order, used);
    }
    return report;
}

}  // namespace kirimaspice::test

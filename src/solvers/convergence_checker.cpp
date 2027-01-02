// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

/**
 * @file convergence_checker.cpp
 * @brief Implementation of unified convergence checker
 *
 * @author Claude (Anthropic)
 * @date 2025-12-05
 */

#include "kirimaspice/solvers/convergence_checker.hpp"
#include "kcl_residual.hpp"
#include "kirimaspice/circuit/circuit_graph.hpp"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <functional>
#include <limits>

namespace kirimaspice::solvers {

namespace {
// Of the magnitude of the terms a row of the system adds up: about 4500
// times the double-precision epsilon
constexpr Real kRoundingAllowance = 1e-12;
// What the rounding of a sum of some tens of terms may reach, as a part of
// their size: 16 times the epsilon
constexpr Real kRoundingOfSum = 16 * std::numeric_limits<Real>::epsilon();
}  // namespace

KclResidual::KclResidual(const DenseVector& x, std::uint32_t num_nodes, std::uint32_t num_branches)
    : x_(&x), sum_(static_cast<std::size_t>(num_nodes) + num_branches),
      scale_(sum_.size()), part_(sum_.size()), magnitude_(sum_.size()), touched_(sum_.size()) {
    scratch_.resize(num_nodes, num_branches);
}

void KclResidual::start(const DenseVector& x, MNASystem&& system) {
    x_ = &x;
    scratch_ = std::move(system);
    scratch_.G.clear();
    const std::size_t n = scratch_.size();
    scratch_.b.assign(n, 0.0);
    for (auto* rows : {&sum_, &scale_, &part_, &magnitude_, &conductance_, &branch_terms_, &total_b_}) rows->assign(n, 0.0);
    touched_.assign(n, 0);
}

void KclResidual::start(const DenseVector& x, MNASystem&& system, const LinearStamps& linear) {
    x_ = &x;
    scratch_ = std::move(system);
    scratch_.G.truncate(linear.entries());
    const std::size_t n = scratch_.size();
    scratch_.b.assign(n, 0.0);
    scale_.assign(n, 0.0);
    part_.assign(n, 0.0);
    touched_.assign(n, 0);
    linear.sum_at(x, sum_, magnitude_, branch_terms_);
    conductance_ = linear.conductance();
    total_b_ = linear.b();
}

void KclResidual::count_terms(const KclResidual& devices) {
    for (std::size_t i = 0; i < scale_.size(); ++i) scale_[i] = std::max(scale_[i], devices.scale_[i]);
}

void KclResidual::finish_row(std::size_t row) {
    part_[row] -= scratch_.b[row];
    magnitude_[row] += std::abs(scratch_.b[row]);
    sum_[row] += part_[row];
    scale_[row] = std::max(scale_[row], std::abs(part_[row]));
    if (!total_b_.empty()) total_b_[row] += scratch_.b[row];
    part_[row] = 0.0;
    scratch_.b[row] = 0.0;
    touched_[row] = 0;
}

void KclResidual::accumulate(bool rhs_rows_covered_by_matrix, std::span<const NodeId> rhs_nodes) {
    const auto n = sum_.size();
    const auto& G = scratch_.G;
    const DenseVector& x = *x_;
    const bool keeps_entries = !total_b_.empty();
    rows_.clear();
    for (std::size_t k = first_; k < G.values.size(); ++k) {
        const auto i = G.rows[k];
        const auto j = G.cols[k];
        if (i >= n || j >= n) continue;
        const Real term = G.values[k] * x[j];
        part_[i] += term;
        magnitude_[i] += std::abs(term);
        if (keeps_entries) {
            if (j < scratch_.num_nodes) conductance_[i] += std::abs(G.values[k]);
            else branch_terms_[i] += std::abs(term);
        }
        if (!touched_[i]) {
            touched_[i] = 1;
            rows_.push_back(i);
        }
    }
    for (const auto row : rows_) finish_row(row);
    if (rhs_rows_covered_by_matrix) return;

    if (!rhs_nodes.empty()) {
        // Matrix rows have already been consumed and cleared. Ground has
        // no equation; repeated terminal nodes contribute only once.
        for (const auto node : rhs_nodes) {
            if (node == NODE_GND) continue;
            const auto row = node - 1;
            if (row < n && scratch_.b[row] != 0.0) finish_row(row);
        }
        return;
    }

    // Other devices can write only b. Skip entire blocks of positive
    // zeros; every other bit pattern is checked with the usual numeric test.
    static constexpr std::array<Real, 64> zero{};
    for (std::size_t begin = 0; begin < n; begin += zero.size()) {
        const auto count = std::min(n - begin, zero.size());
        if (std::memcmp(scratch_.b.data() + begin, zero.data(), count * sizeof(Real)) == 0) continue;
        for (std::size_t i = begin; i < begin + count; ++i) {
            if (scratch_.b[i] != 0.0) finish_row(i);
        }
    }
}

bool KclResidual::holds(Real reltol, Real abstol, Real vntol) const {
    for (std::size_t i = 0; i < sum_.size(); ++i) {
        // Large conductances (a line's DC stamp, a held node) can make
        // rounding of the individual terms larger than ABSTOL.
        const bool node = i < scratch_.num_nodes;
        const Real tolerance = reltol * scale_[i] + (node ? abstol : vntol) +
                               kRoundingAllowance * magnitude_[i];
        if (!(std::abs(sum_[i]) <= tolerance)) {
            spdlog::debug("KCL: row {} has {:.3e} {} (tolerance {:.3e})", i, sum_[i],
                          node ? "A" : "V", tolerance);
            return false;
        }
    }
    return true;
}

bool KclResidual::drop_rounding() {
    // A device takes its currents and charges from differences of voltages. At
    // a node near 0 V their rounding is that of the voltages at its other
    // terminals, so each conductance counts with the highest voltage there is.
    const DenseVector& x = *x_;
    const std::size_t n = sum_.size();
    const std::size_t nodes = scratch_.num_nodes;
    Real highest = 0.0;
    for (std::size_t i = 0; i < nodes; ++i) highest = std::max(highest, std::abs(x[i]));
    bool all = true;
    for (std::size_t i = 0; i < n; ++i) {
        if (std::abs(sum_[i]) <= kRoundingOfSum * (highest * conductance_[i] + branch_terms_[i])) {
            sum_[i] = 0.0;
        } else {
            all = false;
        }
    }
    return all;
}

bool kirchhoff_current_law_holds(
    const DenseVector& x, std::uint32_t num_nodes, std::uint32_t num_branches,
    const std::vector<std::function<void(MNASystem&)>>& contributions, Real reltol,
    Real abstol, Real vntol) {
    if (x.size() < static_cast<std::size_t>(num_nodes) + num_branches) return false;
    KclResidual residual(x, num_nodes, num_branches);
    for (const auto& stamp : contributions) residual.add(stamp);
    return residual.holds(reltol, abstol, vntol);
}

bool any_device_limited(const circuit::CircuitGraph& circuit) {
    for (const auto& device : circuit.get_devices()) {
        if (device->limited_in_last_stamp()) {
            return true;
        }
    }
    return false;
}

void apply_voltage_limiting_option(const circuit::CircuitGraph& circuit,
                                   const SimulationConfig& config) {
    if (config.dc.enable_voltage_limiting) {
        return;
    }
    for (const auto& device : circuit.get_devices()) {
        device->set_voltage_limiting(false);
    }
}

ConvergenceChecker::ConvergenceChecker(std::uint32_t num_nodes)
    : num_nodes_(num_nodes) {}

bool ConvergenceChecker::check(const DenseVector& x_new,
                               const DenseVector& x_old,
                               const ConvergenceConfig& config,
                               const DenseVector* f_new) const {
    // Size check
    if (x_new.size() != x_old.size()) {
        spdlog::debug("ConvergenceChecker: size mismatch ({} vs {})",
                     x_new.size(), x_old.size());
        return false;
    }

    if (config.check_residual) {
        // DC mode: check residual + solution change
        if (!f_new) {
            spdlog::warn("ConvergenceChecker: check_residual=true but f_new is nullptr");
            return false;
        }

        // Check solution stability for linear circuit relaxation
        Real tol_multiplier = 1.0;
        if (config.relax_for_linear) {
            bool stable = is_solution_stable(x_new, x_old, config.stability_threshold);
            if (stable) {
                tol_multiplier = config.linear_relax_factor;
            }
        }

        // Check residual
        if (!check_residual_convergence(*f_new, config, tol_multiplier)) {
            return false;
        }

        // Check solution change
        if (!check_solution_change_dc(x_new, x_old, config)) {
            return false;
        }

        spdlog::debug("Convergence achieved");
        return true;
    } else {
        // Transient mode: check solution change only
        return check_solution_change_transient(x_new, x_old, config);
    }
}

bool ConvergenceChecker::is_solution_stable(const DenseVector& x_new,
                                            const DenseVector& x_old,
                                            Real threshold) const {
    for (std::size_t i = 0; i < x_new.size(); ++i) {
        Real change = std::abs(x_new[i] - x_old[i]);
        if (change > threshold) {
            return false;
        }
    }
    return true;
}

bool ConvergenceChecker::check_residual_convergence(const DenseVector& f_new,
                                                    const ConvergenceConfig& config,
                                                    Real tol_multiplier) const {
    for (std::size_t i = 0; i < f_new.size(); ++i) {
        Real residual = std::abs(f_new[i]);

        // Different tolerance for node voltages vs branch currents
        Real tol = (i < num_nodes_)
                       ? config.abstol * tol_multiplier
                       : config.abstol * config.branch_tol_multiplier * tol_multiplier;

        if (residual > tol) {
            spdlog::debug("Residual[{}] = {:.3e} > {:.3e} (not converged)",
                         i, residual, tol);
            return false;
        }
    }
    return true;
}

bool ConvergenceChecker::check_solution_change_dc(const DenseVector& x_new,
                                                  const DenseVector& x_old,
                                                  const ConvergenceConfig& config) const {
    for (std::size_t i = 0; i + config.own_branches < x_new.size(); ++i) {
        const bool node = i < num_nodes_;
        const Real absolute = node ? config.vntol : config.abstol;
        const Real change = std::abs(x_new[i] - x_old[i]);
        const Real relative_change = change / (std::abs(x_new[i]) + absolute);
        if (change > absolute && relative_change > config.reltol) {
            spdlog::debug("{}[{}]: change={:.3e}, rel={:.3e} (not converged)",
                          node ? "Node" : "Branch", node ? i : i - num_nodes_, change, relative_change);
            return false;
        }
    }
    return true;
}

bool ConvergenceChecker::check_solution_change_transient(const DenseVector& x_new,
                                                         const DenseVector& x_old,
                                                         const ConvergenceConfig& config) const {
    // Check voltage convergence (node voltages)
    for (std::size_t i = 0; i < num_nodes_; ++i) {
        Real delta = std::abs(x_new[i] - x_old[i]);
        Real tol = config.reltol * std::max(std::abs(x_new[i]), std::abs(x_old[i])) + config.vntol;

        if (delta > tol) {
            return false;
        }
    }

    // Check current convergence (branch currents)
    for (std::size_t i = num_nodes_; i + config.own_branches < x_new.size(); ++i) {
        Real delta = std::abs(x_new[i] - x_old[i]);
        Real tol = config.reltol * std::max(std::abs(x_new[i]), std::abs(x_old[i])) + config.abstol;

        if (delta > tol) {
            return false;
        }
    }

    return true;
}

std::vector<std::uint32_t> unsettled_nodes(const DenseVector& x_new, const DenseVector& x_old,
                                           std::uint32_t num_nodes, Real reltol, Real vntol) {
    // A value that is no number has not settled either
    const auto change = [&](std::uint32_t row) {
        const Real size = std::abs(x_new[row] - x_old[row]);
        return std::isnan(size) ? std::numeric_limits<Real>::infinity() : size;
    };
    std::vector<std::uint32_t> rows;
    for (std::uint32_t row = 0; row < num_nodes; ++row) {
        const Real level = std::max(std::abs(x_new[row]), std::abs(x_old[row]));
        if (!(change(row) <= reltol * level + vntol)) rows.push_back(row);
    }
    std::ranges::stable_sort(rows, std::greater{}, change);
    return rows;
}

}  // namespace kirimaspice::solvers

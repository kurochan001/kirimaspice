// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/solvers/dc_solver.cpp
#include "kirimaspice/util/string_utils.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/element_value.hpp"
#include "kcl_residual.hpp"
#ifdef KIRIMASPICE_WITH_OSDI
#include "kirimaspice/devices/osdi_device.hpp"
#endif
#include "thyristor_point.hpp"
#include "kirimaspice/solvers/factorization_failure.hpp"

// Only the device headers used directly here are included
#include "kirimaspice/devices/device.hpp"          // Base class for polymorphism
#include "kirimaspice/devices/voltage_source.hpp"  // Source scaling/sweep
#include "kirimaspice/devices/current_source.hpp"  // Source scaling
#include "kirimaspice/devices/ground_path.hpp"
#include "kirimaspice/devices/self_heating.hpp"
#include "kirimaspice/util/quiet_log.hpp"
#include "kirimaspice/solvers/temperature_utils.hpp"
#include "kirimaspice/solvers/parallel_stamper.hpp"
#include "kirimaspice/core/constants.hpp"
#include <spdlog/spdlog.h>
#include <fmt/format.h>
#include <fmt/ranges.h>
#include <algorithm>
#include <cmath>
#include <chrono>
#include <fstream>
#include <iomanip>
#include <cstdlib>
#include <limits>
#include <map>
#include <ranges>
#include <unordered_map>

// OpenMP for parallel device stamping
#ifdef _OPENMP
#include <omp.h>
#endif

namespace kirimaspice::solvers {

DCSolver::DCSolver(const circuit::CircuitGraph& circuit,
                   const SimulationConfig& config)
    : DCSolver(circuit, config, default_solver_execution()) {}

DCSolver::DCSolver(const circuit::CircuitGraph& circuit, const SimulationConfig& config,
                           SolverExecution execution)
    : circuit_(circuit)
    , config_(config)
    , execution_(execution) {
    // Calculate MNA system size
    std::uint32_t num_nodes = circuit_.num_nodes() - 1;  // Exclude GND
    std::uint32_t num_branches = 0;
    std::uint32_t extra_nodes = 0;

    // One branch current variable per device to which CircuitGraph gave a
    // branch id: voltage sources, VCVS, CCVS and voltage-mode B sources, and
    // elements that need their own.
    num_branches = circuit_.prepare();

    // Check circuit size before allocation
    const std::uint32_t total_nodes = num_nodes + extra_nodes;
    if (total_nodes > core::MAX_CIRCUIT_NODES) {
        throw std::runtime_error(fmt::format(
            "Circuit exceeds maximum node limit: {} > {}",
            total_nodes, core::MAX_CIRCUIT_NODES));
    }
    if (num_branches > core::MAX_CIRCUIT_BRANCHES) {
        throw std::runtime_error(fmt::format(
            "Circuit exceeds maximum branch limit: {} > {}",
            num_branches, core::MAX_CIRCUIT_BRANCHES));
    }

    // Resize MNA system (append internal nodes after external nodes)
    mna_.resize(total_nodes, num_branches);
    for (const auto& device : circuit_.get_devices()) {
        if (auto* latch = dynamic_cast<devices::Thyristor*>(device.get())) thyristors_.push_back(latch);
    }

    spdlog::info("DCSolver created: {} nodes, {} branches, total size {}",
                 total_nodes, num_branches, mna_.size());

    // Create linear solver backend (ENV or default)
    lin_solver_ = make_solver(execution.backend);
}

DCSolver::~DCSolver() = default;

void DCSolver::initialize_solution(DenseVector& x) const {
    if (use_initial_guess_override_ && initial_guess_override_.size() == mna_.size()) {
        x = initial_guess_override_;
        spdlog::debug("Using override initial guess ({} variables)", x.size());
        return;
    }
    // Initialize with zeros first
    x.resize(mna_.size());
    std::fill(x.begin(), x.end(), 0.0);

    // Apply .NODESET initial guesses
    // NODESET provides user-specified initial guesses to improve DC convergence
    if (!config_.nodeset.empty()) {
        spdlog::info("Applying .NODESET initial guesses for {} nodes", config_.nodeset.size());

        for (const auto& [node_name, voltage] : config_.nodeset) {
            try {
                NodeId node_id = circuit_.get_node_id(node_name);

                // Skip ground node (node 0)
                if (node_id == NODE_GND) {
                    spdlog::warn(".NODESET V({})={} ignored (ground node must be 0V)",
                                node_name, voltage);
                    continue;
                }

                // MNA system: x[0..num_nodes-1] are node voltages (excluding GND)
                // NodeId 1 -> x[0], NodeId 2 -> x[1], etc.
                std::uint32_t num_nodes = circuit_.num_nodes() - 1;
                if (node_id - 1 < num_nodes) {
                    x[node_id - 1] = voltage;
                    spdlog::debug(".NODESET V({})={:.3f}V applied to x[{}]",
                                 node_name, voltage, node_id - 1);
                } else {
                    spdlog::warn(".NODESET V({})={} failed: NodeId {} out of range",
                                node_name, voltage, node_id);
                }
            } catch (const std::exception& e) {
                spdlog::warn(".NODESET V({})={} failed: {}", node_name, voltage, e.what());
            }
        }
    }

}

void DCSolver::build_mna_system(const DenseVector& node_voltages) {
    // Zero the MNA system
    mna_.zero();

    if (auto* path = circuit_.ground_path()) {
        path->leave_held([&](NodeId node) {
            return std::ranges::any_of(held_nodes_, [&](const HeldNode& held) { return held.row + 1 == node; });
        });
    }

    // Stamp all devices
    stamp_devices(node_voltages);
    circuit_.tell_floating_nodes(true);

    // Nodes held at a voltage (hold_node_voltages, solve_by_warming): a
    // Norton source to ground at the held value
    for (const auto& [row, voltage, conductance] : held_nodes_) {
        mna_.G.add_entry(row, row, conductance);
        mna_.b[row] += conductance * voltage;
    }

    spdlog::debug("Built MNA system: nnz={}", mna_.G.nnz());
}

void DCSolver::hold_node_voltages(const std::map<std::string, Real>& voltages) {
    held_nodes_.clear();
    for (const auto& [node_name, voltage] : voltages) {
        if (!circuit_.has_node(node_name)) {
            spdlog::warn("V({})={} ignored: no such node", node_name, voltage);
            continue;
        }
        const NodeId node_id = circuit_.get_node_id(node_name);
        if (node_id == NODE_GND) {
            spdlog::warn("V({})={} ignored: ground is 0 V", node_name, voltage);
            continue;
        }
        held_nodes_.push_back({static_cast<std::uint32_t>(node_id - 1), voltage});
    }
}

void DCSolver::stamp_devices(const DenseVector& node_voltages) {
    const auto& devices = circuit_.get_devices();

    // Use unified ParallelDeviceStamper
    // benchmark results: threshold=10000 based on empirical data
    ParallelDeviceStamper::execute(
        devices, mna_, thread_local_mna_mgr_,
        [&](const devices::Device& dev, MNASystem& mna) { stamp_device(dev, mna, node_voltages); },
        {.threshold = 10000, .name = "DC", .enabled = execution_.parallel_stamping});
}

void DCSolver::stamp_device(const devices::Device& device, MNASystem& mna, const DenseVector& x) {
    if (device.is_linear()) {
        device.stamp_dc_linear(mna, x);
    } else {
        // GMIN first: it keeps the matrix regular when a nonlinear device
        // (a diode or a transistor) is cut off
        device.stamp_gmin(mna, x);
        device.stamp_dc_nonlinear(mna, x);
    }
}

DenseVector DCSolver::device_residual(const devices::Device& device, const DenseVector& x) const {
    MNASystem part;
    part.resize(mna_.num_nodes, mna_.num_branches);
    part.zero();
    stamp_device(device, part, x);
    DenseVector f(x.size(), 0.0);
    for (std::size_t k = 0; k < part.G.values.size(); ++k) {
        const std::uint32_t i = part.G.rows[k];
        const std::uint32_t j = part.G.cols[k];
        if (i < x.size() && j < x.size()) {
            f[i] += part.G.values[k] * x[j];
        }
    }
    for (std::size_t i = 0; i < std::min(f.size(), part.b.size()); ++i) {
        f[i] -= part.b[i];
    }
    return f;
}

// A small branch current can be lost when large conductance terms cancel.
// Evaluate b - Gx from the original stamps, keeping the rounding error of
// each product (fma) and each addition (Neumaier summation).
Real DCSolver::refine_linear_solution(DenseVector& x, SolverStats& stats) const {
    // A supply current can be as small as ABSTOL. For refinement alone,
    // target half the precision of Real relative to the branch currents
    // and each row's applied current. Keep that scale fixed across trials.
    Real current_scale = config_.dc.abstol;
    for (std::size_t i = mna_.num_nodes; i < x.size(); ++i) {
        current_scale = std::max(current_scale, std::abs(x[i]));
    }
    const Real relative_goal = std::sqrt(std::numeric_limits<Real>::epsilon());

    struct Residual {
        DenseVector rhs;
        Real largest = 0.0;
        Real scaled = 0.0;
    };
    const auto residual = [&](const DenseVector& rhs, const DenseVector& at) {
        ++stats.function_evals;
        Residual r{rhs};
        DenseVector errors(at.size(), 0.0);
        const auto& g = mna_.G;
        for (std::size_t k = 0; k < g.values.size(); ++k) {
            const auto i = g.rows[k];
            const Real a = -g.values[k], b = at[g.cols[k]];
            const Real product = a * b;
            const Real old = r.rhs[i];
            const Real sum = old + product;
            const Real lost = std::abs(old) >= std::abs(product) ? (old - sum) + product : (product - sum) + old;
            errors[i] += std::fma(a, b, -product) + lost;
            r.rhs[i] = sum;
        }
        // KCL errors at different nodes can add in a single branch. Sum
        // their magnitudes in units of each row's tolerance. Voltage
        // constraints still count individually.
        Real current_error = 0.0;
        for (std::size_t i = 0; i < r.rhs.size(); ++i) {
            r.rhs[i] += errors[i];
            const Real error = std::abs(r.rhs[i]);
            if (!std::isfinite(error)) {
                r.largest = r.scaled = std::numeric_limits<Real>::infinity();
                break;
            }
            r.largest = std::max(r.largest, error);
            const bool node = i < mna_.num_nodes;
            const bool sum_currents = node && mna_.num_branches > 0;
            const Real applied = std::abs(mna_.b[i]);
            Real tolerance = (node ? config_.dc.abstol : config_.dc.vntol) + config_.dc.reltol * applied;
            if (sum_currents) tolerance = std::min(tolerance, relative_goal * std::max(current_scale, applied));
            const Real scaled = error / std::max(tolerance, std::numeric_limits<Real>::min());
            if (sum_currents) current_error += scaled;
            else r.scaled = std::max(r.scaled, scaled);
        }
        r.scaled = std::max(r.scaled, current_error);
        return r;
    };

    // Reuse the factors once for G dx = r, where r = b - Gx.
    const auto before = residual(mna_.b, x);
    if (before.scaled <= 1.0 || !std::isfinite(before.scaled)) return before.largest;
    DenseVector dx;
    ++stats.linear_solves;
    if (!lin_solver_->solve(before.rhs, dx)) return before.largest;
    DenseVector corrected(x);
    for (std::size_t i = 0; i < x.size(); ++i) corrected[i] += dx[i];
    const auto after = residual(mna_.b, corrected);
    if (!std::isfinite(after.scaled)) return before.largest;

    // Rounding x + dx can hide a small voltage drop even when the branch
    // current improves. If the scaled residual did not improve, check r - G dx
    // before that rounding, against the original row tolerances. Newton's
    // step and device-current checks still use the rounded candidate.
    if (after.scaled >= before.scaled && residual(before.rhs, dx).scaled > 1.0) return before.largest;
    x.swap(corrected);
    return after.largest;
}

bool DCSolver::check_convergence(const DenseVector& x_new, const DenseVector& x_old,
                                 Real extra_gmin) const {
    const auto& dc_config = config_.dc;

    if (x_new.size() < mna_.b.size() || x_new.size() != x_old.size()) return false;

    // An iterate from a stamp with a limited junction is not a solution yet
    if (any_device_limited(circuit_)) {
        return false;
    }

    // The step
    ConvergenceConfig conv_config;
    conv_config.abstol = dc_config.abstol;
    conv_config.reltol = dc_config.reltol;
    conv_config.vntol = dc_config.vntol;
    conv_config.own_branches = circuit_.num_own_branches();
    ConvergenceChecker checker(mna_.num_nodes);
    if (!checker.check_step_dc(x_new, x_old, conv_config)) {
        return false;
    }

    // KCL at x_new, with each device's current there (as build_mna_system
    // stamps it), the held nodes and the extra gmin
    KclResidual residual(x_new, mna_.num_nodes, mna_.num_branches);
    for (const auto& device : circuit_.get_devices()) {
        residual.add_device(*device, [&](MNASystem& mna) {
            if (device->is_linear()) {
                device->stamp_dc_linear(mna, x_new);
            } else {
                device->stamp_gmin(mna, x_new);
                device->stamp_dc_nonlinear(mna, x_new);
            }
        });
    }
    for (const HeldNode& held : held_nodes_) {
        residual.add([&](MNASystem& mna) {
            mna.G.add_entry(held.row, held.row, held.conductance);
            mna.b[held.row] += held.conductance * held.voltage;
        }, true);
    }
    if (extra_gmin > 0.0) {
        residual.add([&](MNASystem& mna) {
            for (std::uint32_t i = 0; i < mna_.num_nodes; ++i) {
                mna.G.add_entry(i, i, extra_gmin);
            }
        }, true);
    }
    if (!residual.holds(dc_config.reltol, dc_config.abstol, dc_config.vntol)) return false;

    // The stamps at x_new must not have limited a junction either
    return !any_device_limited(circuit_);
}

ConvergenceStatus DCSolver::solve_standard(DenseVector& solution, SolverStats& stats,
                                           const DenseVector* initial_guess,
                                           std::uint32_t min_iterations) {
    ThyristorPoint latches(thyristors_);
    auto start_time = std::chrono::high_resolution_clock::now();

    // Initialize statistics
    stats = SolverStats{};

    // Initialize solution: the initial guess, or the solution a convergence
    // aid reached
    DenseVector x_old;
    if (initial_guess != nullptr) {
        x_old = *initial_guess;
    } else {
        initialize_solution(x_old);
    }

    spdlog::info("Starting DC analysis (max_iter={})", config_.dc.max_iterations);

    // Dynamic gmin adds a shunt from every node to ground while it helps;
    // once the iteration converges with it, the shunt is removed and the
    // iteration goes on to a solution of the circuit itself, as SPICE ends
    // its gmin aids
    bool dynamic_gmin_enabled = config_.dc.enable_dynamic_gmin;
    Real dynamic_gmin_value = std::clamp(config_.dc.dynamic_gmin_start,
                                         config_.dc.dynamic_gmin_min,
                                         config_.dc.dynamic_gmin_max);
    if (!std::isfinite(dynamic_gmin_value) || dynamic_gmin_value < 0.0) {
        dynamic_gmin_value = 0.0;
    }
    Real dynamic_prev_residual = std::numeric_limits<Real>::infinity();
    std::uint32_t dynamic_stall_counter = 0;

    // Newton-Raphson iteration
    for (std::uint32_t iter = 0; iter < config_.dc.max_iterations; ++iter) {
        stats.total_iterations++;

        // Build MNA system for current operating point
        build_mna_system(x_old);
        stats.jacobian_evals++;

        Real applied_gmin = 0.0;
        if (dynamic_gmin_enabled) {
            applied_gmin = std::max(config_.gmin, dynamic_gmin_value);
            if (applied_gmin > 0.0) {
                add_gmin_to_nodes(applied_gmin);
                spdlog::debug("Dynamic Gmin applied (iter {}): {:.3e} S", iter, applied_gmin);
            }
        }

        // Factorize and solve
        bool factorize_ok;
        if (iter == 0) {
            // First iteration: analyze and factorize
            factorize_ok = lin_solver_->analyze_and_factorize(mna_.G);
        } else {
            // Subsequent iterations: refactorize with same pattern
            factorize_ok = lin_solver_->refactorize(mna_.G);

            // If refactorize fails due to sparsity pattern change, fall back to full analysis
            if (!factorize_ok) {
                spdlog::debug("Refactorize failed ({}), falling back to analyze_and_factorize",
                            lin_solver_->last_error());
                factorize_ok = lin_solver_->analyze_and_factorize(mna_.G);
                if (factorize_ok) {
                    spdlog::debug("Fallback to analyze_and_factorize successful");
                } else {
                    spdlog::error("Fallback to analyze_and_factorize also failed: {}",
                                 lin_solver_->last_error());
                }
            }
        }

        if (!factorize_ok) {
            spdlog::error("Matrix factorization failed: {}",
                         factorization_failure(circuit_, *lin_solver_));
            return ConvergenceStatus::SINGULAR_MATRIX;
        }

        // Solve for Newton update: G * dx = -f = b - G*x_old
        // Since we have G*x = b, we solve G*x_new = b
        DenseVector x_new;
        bool solve_ok = lin_solver_->solve(mna_.b, x_new);
        stats.linear_solves++;

        if (!solve_ok) {
            spdlog::error("Linear solve failed: {}", lin_solver_->last_error());
            return ConvergenceStatus::NUMERICAL_ERROR;
        }

        // KIRIMASPICE_DEBUG_DUMP (core/constants.hpp) writes the system of
        // the second Newton iteration to files
        if (iter == 1 && execution_.dump_dc_system) {
            dump_mna_system_to_files(x_new);
        }

        const Real max_residual = refine_linear_solution(x_new, stats);
        Real max_change = 0.0;
        for (std::size_t i = 0; i < x_new.size(); ++i) {
            max_change = std::max(max_change, std::abs(x_new[i] - x_old[i]));
        }

        spdlog::debug("Iter {}: max_residual={:.3e}, max_change={:.3e}",
                      iter, max_residual, max_change);

        if (dynamic_gmin_enabled) {
            const Real improvement_threshold = std::clamp(config_.dc.dynamic_gmin_improvement_threshold, 0.0, 0.99);
            bool residual_improved = std::isfinite(dynamic_prev_residual) ?
                (max_residual < dynamic_prev_residual * (1.0 - improvement_threshold)) : true;

            if (max_residual < config_.dc.dynamic_gmin_residual_target) {
                residual_improved = true;
            }

            if (residual_improved) {
                dynamic_stall_counter = 0;
                Real min_allowed = std::max(config_.dc.dynamic_gmin_min, 0.0);
                if (dynamic_gmin_value > min_allowed) {
                    Real decreased = dynamic_gmin_value * config_.dc.dynamic_gmin_decrease_factor;
                    Real new_value = std::max(min_allowed, decreased);
                    if (new_value < dynamic_gmin_value) {
                        dynamic_gmin_value = new_value;
                        spdlog::debug("Dynamic Gmin decreased to {:.3e} S", dynamic_gmin_value);
                    }
                }
            } else {
                dynamic_stall_counter++;
                std::uint32_t stall_limit = std::max<std::uint32_t>(1, config_.dc.dynamic_gmin_stall_iterations);
                if (dynamic_stall_counter >= stall_limit &&
                    dynamic_gmin_value < config_.dc.dynamic_gmin_max) {
                    Real base = dynamic_gmin_value;
                    if (base <= 0.0) {
                        base = std::max({config_.dc.dynamic_gmin_min, config_.gmin, 1e-15});
                    }
                    Real increased = base * config_.dc.dynamic_gmin_increase_factor;
                    // Protect against overflow and non-finite values
                    if (!std::isfinite(increased) || increased > config_.dc.dynamic_gmin_max) {
                        increased = config_.dc.dynamic_gmin_max;
                    }
                    Real new_value = std::min(config_.dc.dynamic_gmin_max, increased);
                    if (new_value > dynamic_gmin_value) {
                        dynamic_gmin_value = new_value;
                        spdlog::debug("Dynamic Gmin increased to {:.3e} S after {} stalled iterations",
                                      dynamic_gmin_value, dynamic_stall_counter);
                    }
                    dynamic_stall_counter = 0;
                }
            }

            dynamic_prev_residual = max_residual;
        }

        // Check convergence
        if (iter + 1 >= min_iterations && check_convergence(x_new, x_old, applied_gmin) &&
            latches.settled(x_new)) {
            if (applied_gmin > 0.0) {
                // Converged with the dynamic shunt: go on without it
                dynamic_gmin_enabled = false;
                x_old = x_new;
                spdlog::debug("Dynamic Gmin removed after convergence (iter {})", iter);
                continue;
            }
            latches.accept_dc();
            solution = x_new;

            auto end_time = std::chrono::high_resolution_clock::now();
            std::chrono::duration<Real> elapsed = end_time - start_time;
            stats.total_time_seconds = elapsed.count();

            spdlog::info("DC analysis converged in {} iterations ({:.3f} ms)",
                        iter + 1, stats.total_time_seconds * 1000.0);

            return ConvergenceStatus::SUCCESS;
        }

        if (iter + 1 == config_.dc.max_iterations) {
            stats.unsettled_rows = unsettled_nodes(x_new, x_old, mna_.num_nodes, config_.dc.reltol, config_.dc.vntol);
        }

        // Update for next iteration
        x_old = x_new;
    }

    // Failed to converge
    auto end_time = std::chrono::high_resolution_clock::now();
    std::chrono::duration<Real> elapsed = end_time - start_time;
    stats.total_time_seconds = elapsed.count();

    std::vector<std::string> names;
    for (const std::uint32_t row : stats.unsettled_rows | std::views::take(3)) names.push_back(circuit_.unknown_name(row));
    spdlog::warn("DC analysis failed to converge after {} iterations{}", config_.dc.max_iterations,
                 names.empty() ? "" : fmt::format("; {} changed most in the last iteration", fmt::join(names, ", ")));

    return ConvergenceStatus::MAX_ITERATIONS;
}

// Where a current charges a capacitor there is no operating point, and no aid
// of the convergence finds one
template<class Solve>
static ConvergenceStatus unless_current_floats(Solve solve) {
    try {
        return solve();
    } catch (const devices::FloatingCurrentError& e) {
        spdlog::error("{}", e.what());
        return ConvergenceStatus::SINGULAR_MATRIX;
    }
}

ConvergenceStatus DCSolver::solve(DenseVector& solution, SolverStats& stats) {
    last_solution_.clear();
    const auto status = unless_current_floats([&] { return solve_operating_point(solution, stats); });
    if (status == ConvergenceStatus::SUCCESS) last_solution_ = solution;
    return status;
}

// Inner solves must not publish intermediate currents. The public call
// records a solution only once it knows the outcome of the whole run.
ConvergenceStatus DCSolver::solve_operating_point(DenseVector& solution, SolverStats& stats) {
    // Every device at the circuit temperature, 27 C unless .TEMP or
    // .OPTIONS TEMP gives another, as SPICE evaluates them
    apply_temperature_to_devices(circuit_, config_.temperature, config_.gmin);
    apply_voltage_limiting_option(circuit_, config_);
    // An operating point does not depend on the analysis before it: a latch
    // or a switch begins in the state of its line
    if (!continue_from_states_) {
        for (const auto& device : circuit_.get_devices()) device->reset_state();
    }

    std::vector<const devices::HeatPath*> heat_paths;
    for (const auto& device : circuit_.get_devices()) {
        if (const auto* path = dynamic_cast<const devices::HeatPath*>(device.get())) heat_paths.push_back(path);
    }
    const auto status = heat_paths.empty() ? solve_circuit(solution, stats) : solve_by_warming(heat_paths, solution, stats);
#ifdef KIRIMASPICE_WITH_OSDI
    if (status == ConvergenceStatus::SUCCESS) devices::check_osdi_requests(circuit_, solution);
#endif
    return status;
}

ConvergenceStatus DCSolver::solve_circuit(DenseVector& solution, SolverStats& stats) {
    // Check if source stepping is enabled
    if (config_.dc.enable_source_stepping) {
        return solve_with_source_stepping(solution, stats);
    }

    // Check if Gmin stepping is enabled
    if (config_.dc.enable_gmin_stepping) {
        return solve_with_gmin_stepping(solution, stats);
    }

    const auto status = solve_by_newton(solution, stats);
    if (status == ConvergenceStatus::SUCCESS || !config_.dc.op_fallback) {
        return status;
    }
    return solve_with_fallback(solution, stats, status);
}

// The heat of a device raises its current, and that its heat: Newton's method
// may leave for the branch of the equations below the ambient, or stop at a
// point that no device stays at. In time a junction follows
//   C dT/dt = P(T) - G T,
// so each step holds it at its last temperature through C / h, with h the
// step: a conductance that falls from 10 G to 0 as long as the junctions keep
// to small steps of temperature.
ConvergenceStatus DCSolver::solve_by_warming(const std::vector<const devices::HeatPath*>& paths,
                                             DenseVector& solution, SolverStats& stats) {
    constexpr Real kLargestStep = 50.0;    // [K]
    constexpr Real kHottest = 2000.0;      // [K]
    struct Junction {
        const devices::HeatPath* path;
        std::uint32_t row;
    };
    const auto held_before = held_nodes_;
    std::vector<Junction> junctions;
    for (const auto* path : paths) {
        const NodeId node = path->nodes().front();
        const auto row = static_cast<std::uint32_t>(node - 1);
        if (node == NODE_GND || std::ranges::any_of(held_before, [&](const HeldNode& h) { return h.row == row; })) continue;
        junctions.push_back({path, row});
    }

    // The start: every junction at the ambient, or at the voltage of a .NODESET
    for (const Junction& j : junctions) {
        Real start = j.path->idle_voltage();
        for (const auto& [name, voltage] : config_.nodeset) {
            if (circuit_.has_node(name) && circuit_.get_node_id(name) == j.row + 1) start = voltage;
        }
        held_nodes_.push_back({j.row, start});
    }
    // At these temperatures the circuit is one like any other
    DenseVector x;
    ConvergenceStatus status;
    {
        std::vector<devices::HeatedElement*> heated;
        for (const auto& device : circuit_.get_devices()) {
            if (auto* element = dynamic_cast<devices::HeatedElement*>(device.get())) heated.push_back(element);
        }
        const auto let_go = [&](void*) { for (auto* element : heated) element->hold_junction(std::nullopt); };
        const std::unique_ptr<void, decltype(let_go)> guard(this, let_go);
        for (auto* element : heated) {
            for (const HeldNode& h : held_nodes_) {
                if (h.row + 1 == element->junction()) element->hold_junction(h.voltage);
            }
        }
        status = solve_circuit(x, stats);
    }
    held_nodes_ = held_before;
    if (status != ConvergenceStatus::SUCCESS || junctions.empty()) {
        solution = std::move(x);
        return status;
    }

    Real slowness = 10.0, release = 1e-2;  // C / (h G), and below what the step has no end
    std::uint32_t steps = 0;
    const Junction* hottest = &junctions.front();
    const auto temperature = [&](const Junction& j) { return j.path->kelvin(x[j.row]); };
    const auto celsius = [&](const Junction& j) { return temperature(j) - core::celsius_to_kelvin(0.0); };
    while (slowness < 1e8 && ++steps <= 1000 && temperature(*hottest) < kHottest) {
        const bool released = slowness < release;
        if (!released) {
            for (const Junction& j : junctions) {
                held_nodes_.push_back({j.row, x[j.row], slowness * j.path->conductance()});
            }
        }
        // The limiting of voltages and temperatures goes on from the last
        // evaluation: a step that fails must not leave it far away
        std::vector<devices::Device::Checkpoint> states;
        for (const auto& device : circuit_.get_devices()) {
            if (auto state = device->checkpoint()) states.push_back(std::move(state));
        }
        DenseVector next;
        SolverStats step;
        {
            const util::QuietLog quiet(spdlog::level::off);
            status = solve_standard(next, step, &x, 2);
        }
        held_nodes_ = held_before;
        stats.total_iterations += step.total_iterations;
        stats.jacobian_evals += step.jacobian_evals;
        stats.linear_solves += step.linear_solves;
        stats.function_evals += step.function_evals;
        const bool small = status == ConvergenceStatus::SUCCESS &&
                           std::ranges::all_of(junctions, [&](const Junction& j) {
                               return std::abs(next[j.row] - x[j.row]) <= kLargestStep;
                           });
        spdlog::debug("DC: warming step {} at C / (h G) = {:.3g}: {}, {} was at {:.2f} C", steps, slowness,
                      small ? "taken" : "too long", hottest->path->name(), celsius(*hottest));
        if (!small) {
            for (const auto& restore : states) restore();
            if (released) release *= 1e-2;
            slowness *= 5.0;
            continue;
        }
        x = std::move(next);
        hottest = &*std::ranges::max_element(junctions, {}, temperature);
        if (released) {
            spdlog::info("DC: the heated devices settled in {} steps, {} at {:.1f} C", steps, hottest->path->name(),
                         celsius(*hottest));
            solution = std::move(x);
            return ConvergenceStatus::SUCCESS;
        }
        slowness /= 3.0;
    }
    spdlog::error("DC: the temperature of a self-heated device does not settle; {} passed {:.0f} C (thermal runaway)",
                  hottest->path->name(), celsius(*hottest));
    solution = std::move(x);
    return ConvergenceStatus::MAX_ITERATIONS;
}

ConvergenceStatus DCSolver::solve_by_newton(DenseVector& solution, SolverStats& stats) {
    if (config_.dc.enable_continuation_method && !config_.dc.enable_source_stepping) {
        auto status = solve_with_continuation(solution, stats);
        if (status == ConvergenceStatus::SUCCESS) {
            return status;
        }
    }

    // .NODESET, as in SPICE: a first solve with the nodeset nodes held at
    // their values (as .IC holds its nodes, hold_node_voltages), then the
    // hold is released and the iteration goes on from that point to the
    // solution of the circuit. So a nodeset chooses among the solutions of
    // a circuit that has several (a flip-flop), where an initial guess alone
    // may not. Without a solution of the held pass the nodeset is only the
    // initial guess (initialize_solution).
    if (!config_.nodeset.empty()) {
        const auto held_before = held_nodes_;
        for (const auto& [node_name, voltage] : config_.nodeset) {
            if (!circuit_.has_node(node_name)) {
                continue;
            }
            const NodeId node_id = circuit_.get_node_id(node_name);
            if (node_id == NODE_GND) {
                continue;
            }
            const auto row = static_cast<std::uint32_t>(node_id - 1);
            const bool held = std::any_of(held_nodes_.begin(), held_nodes_.end(),
                                          [row](const HeldNode& h) { return h.row == row; });
            if (!held) {
                held_nodes_.push_back({row, voltage});
            }
        }
        DenseVector held_solution;
        SolverStats held_stats;
        const auto held_status = solve_standard(held_solution, held_stats);
        held_nodes_ = held_before;
        if (held_status == ConvergenceStatus::SUCCESS) {
            spdlog::debug("DC: .NODESET pass converged in {} iterations; releasing the nodes",
                          held_stats.total_iterations);
            const auto status = solve_standard(solution, stats, &held_solution);
            stats.total_iterations += held_stats.total_iterations;
            stats.jacobian_evals += held_stats.jacobian_evals;
            stats.linear_solves += held_stats.linear_solves;
            stats.function_evals += held_stats.function_evals;
            if (status == ConvergenceStatus::SUCCESS || !config_.dc.enable_pseudo_transient) {
                return status;
            }
            return solve_with_pseudo_transient(solution, stats);
        }
        spdlog::debug("DC: the .NODESET pass did not converge; the nodeset is an initial guess");
    }

    auto status = solve_standard(solution, stats);
    if (status != ConvergenceStatus::SUCCESS && config_.dc.enable_pseudo_transient) {
        // If this aid fails we return the original Newton failure.
        auto rows = std::move(stats.unsettled_rows);
        auto fallback = solve_with_pseudo_transient(solution, stats);
        if (fallback == ConvergenceStatus::SUCCESS) return fallback;
        stats.unsettled_rows = std::move(rows);
    }

    return status;
}

// When Newton's method alone does not reach the operating point, Gmin
// stepping and then source stepping are tried without being asked, as a
// person decided on 2026-12-06 (TODO, Analyses); a circuit that Newton's
// method solves is not affected. An iteration that still does not settle
// gets Gmin stepping by decades from 10 mS: the default GMIN_START of 1 uS
// hardly loads a circuit of kilohms. The last aid is the pseudo-transient.
// .OPTIONS OP_FALLBACK=0 leaves the failure.
ConvergenceStatus DCSolver::solve_with_fallback(DenseVector& solution, SolverStats& stats,
                                                ConvergenceStatus failed) {
    const DenseVector failed_solution = solution;
    const SolverStats failed_stats = stats;
    struct Aid {
        const char* name;
        ConvergenceStatus (DCSolver::*solve)(DenseVector&, SolverStats&);
    };
    std::vector<Aid> aids = {{"Gmin stepping", &DCSolver::solve_with_gmin_stepping},
                             {"source stepping", &DCSolver::solve_with_source_stepping}};
    if (failed == ConvergenceStatus::MAX_ITERATIONS) {
        // No conductance mends a singular matrix once it is removed
        aids.push_back({"Gmin stepping by decades", &DCSolver::solve_with_gmin_decades});
        // PSEUDO_TRANSIENT=1 has tried it already (solve_by_newton)
        if (!config_.dc.enable_pseudo_transient) {
            aids.push_back({"a pseudo-transient", &DCSolver::solve_with_pseudo_transient});
        }
    }
    const char* tried = "Newton's method alone";
    for (const Aid& aid : aids) {
        spdlog::warn("DC: the operating point did not converge by {}; trying {}", tried, aid.name);
        tried = aid.name;
        DenseVector x;
        SolverStats aid_stats;
        if ((this->*aid.solve)(x, aid_stats) == ConvergenceStatus::SUCCESS) {
            solution = std::move(x);
            stats = aid_stats;
            stats.total_iterations += failed_stats.total_iterations;
            stats.jacobian_evals += failed_stats.jacobian_evals;
            stats.linear_solves += failed_stats.linear_solves;
            stats.function_evals += failed_stats.function_evals;
            return ConvergenceStatus::SUCCESS;
        }
    }
    solution = failed_solution;
    stats = failed_stats;
    return failed;
}

ConvergenceStatus DCSolver::solve_with_gmin_decades(DenseVector& solution, SolverStats& stats) {
    const Real start = config_.dc.gmin_start;
    const auto steps = config_.dc.gmin_stepping_steps;
    config_.dc.gmin_start = std::max(start, 1e-2);
    const Real decades = std::log10(config_.dc.gmin_start / config_.dc.gmin_end);
    if (std::isfinite(decades) && decades > 0.0) {
        const auto by_decades = static_cast<std::uint32_t>(std::ceil(decades - 1e-9)) + 1;
        config_.dc.gmin_stepping_steps = std::max(steps, by_decades);
    }
    const auto status = solve_with_gmin_stepping(solution, stats);
    config_.dc.gmin_start = start;
    config_.dc.gmin_stepping_steps = steps;
    return status;
}

void DCSolver::dump_mna_system_to_files(const DenseVector& x_new) const {
    // Write COO format
    std::ofstream coo_file("debug_coo.txt");
    if (coo_file.is_open()) {
        coo_file << "# COO Format: row col value\n";
        coo_file << "# Matrix size: " << mna_.G.n_rows << " x " << mna_.G.n_cols << "\n";
        coo_file << "# Number of entries: " << mna_.G.nnz() << "\n";
        for (std::size_t k = 0; k < mna_.G.nnz(); ++k) {
            coo_file << mna_.G.rows[k] << " " << mna_.G.cols[k] << " "
                    << std::scientific << std::setprecision(15) << mna_.G.values[k] << "\n";
        }
        coo_file.close();
        spdlog::info("Wrote debug_coo.txt");
    }

    // Write CSC format
    std::vector<std::uint32_t> col_ptr, row_idx;
    std::vector<Real> values_csc;
    mna_.G.to_csc(col_ptr, row_idx, values_csc);

    std::ofstream csc_file("debug_csc.txt");
    if (csc_file.is_open()) {
        csc_file << "# CSC Format\n";
        csc_file << "# Matrix size: " << mna_.G.n_rows << " x " << mna_.G.n_cols << "\n";
        csc_file << "# Number of nonzeros: " << values_csc.size() << "\n\n";

        csc_file << "# col_ptr (length = n_cols + 1 = " << col_ptr.size() << ")\n";
        for (std::size_t i = 0; i < col_ptr.size(); ++i) {
            csc_file << col_ptr[i];
            if (i < col_ptr.size() - 1) csc_file << " ";
        }
        csc_file << "\n\n";

        csc_file << "# row_idx (length = nnz = " << row_idx.size() << ")\n";
        for (std::size_t i = 0; i < row_idx.size(); ++i) {
            csc_file << row_idx[i];
            if (i < row_idx.size() - 1) csc_file << " ";
        }
        csc_file << "\n\n";

        csc_file << "# values (length = nnz = " << values_csc.size() << ")\n";
        csc_file << std::scientific << std::setprecision(15);
        for (std::size_t i = 0; i < values_csc.size(); ++i) {
            csc_file << values_csc[i];
            if (i < values_csc.size() - 1) csc_file << " ";
        }
        csc_file << "\n";
        csc_file.close();
        spdlog::info("Wrote debug_csc.txt");
    }

    // Write b vector
    std::ofstream b_file("debug_b.txt");
    if (b_file.is_open()) {
        b_file << "# RHS vector b (length = " << mna_.b.size() << ")\n";
        b_file << std::scientific << std::setprecision(15);
        for (std::size_t i = 0; i < mna_.b.size(); ++i) {
            b_file << mna_.b[i] << "\n";
        }
        b_file.close();
        spdlog::info("Wrote debug_b.txt");
    }

    // Write x vector
    std::ofstream x_file("debug_x.txt");
    if (x_file.is_open()) {
        x_file << "# Solution vector x (length = " << x_new.size() << ")\n";
        x_file << std::scientific << std::setprecision(15);
        for (std::size_t i = 0; i < x_new.size(); ++i) {
            x_file << x_new[i] << "\n";
        }
        x_file.close();
        spdlog::info("Wrote debug_x.txt");
    }
}

// Source Stepping support

void DCSolver::set_source_scale_factor(Real scale) {
    // Set scale factor for all independent voltage and current sources
    for (const auto& device : circuit_.get_devices()) {
        if (device->type() == DeviceType::VSOURCE) {
            auto* vsrc = dynamic_cast<devices::VoltageSource*>(device.get());
            if (vsrc) {
                vsrc->set_scale_factor(scale);
            }
        } else if (device->type() == DeviceType::ISOURCE) {
            auto* isrc = dynamic_cast<devices::CurrentSource*>(device.get());
            if (isrc) {
                isrc->set_scale_factor(scale);
            }
        }
    }
}

ConvergenceStatus DCSolver::solve_with_source_stepping(DenseVector& solution, SolverStats& stats) {
    ThyristorPoint latches(thyristors_);
    auto start_time = std::chrono::high_resolution_clock::now();

    // Initialize statistics
    stats = SolverStats{};

    spdlog::info("Starting DC analysis with Source Stepping");
    spdlog::info("  Steps: {}", config_.dc.source_stepping_steps);
    spdlog::info("  Start fraction: {:.2f}% ({:.4f})",
                config_.dc.source_stepping_start * 100.0, config_.dc.source_stepping_start);

    // Calculate step increments (logarithmic spacing is more robust)
    std::vector<Real> scale_factors;
    Real start_scale = config_.dc.source_stepping_start;
    Real end_scale = 1.0;

    // Generate scale factors (logarithmic)
    std::uint32_t num_steps = config_.dc.source_stepping_steps;
    if (num_steps == 0 || !std::isfinite(start_scale) || start_scale <= 0.0 || start_scale > 1.0) {
        spdlog::error("Source stepping requires at least one step and a starting fraction in (0, 1]");
        solution.clear();
        return ConvergenceStatus::NUMERICAL_ERROR;
    }
    for (std::uint32_t i = 0; i < num_steps; ++i) {
        // Logarithmic interpolation: log(scale) = log(start) + i/(n-1) * (log(end) - log(start))
        Real log_scale = std::log(start_scale) +
                        (num_steps == 1 ? 1.0 : static_cast<Real>(i) / (num_steps - 1)) *
                        (std::log(end_scale) - std::log(start_scale));
        scale_factors.push_back(std::exp(log_scale));
    }
    scale_factors.back() = 1.0;  // Ensure final step is exactly 1.0

    // Initialize solution vector
    DenseVector x_current;
    initialize_solution(x_current);

    // Source stepping loop
    for (std::uint32_t step = 0; step < num_steps; ++step) {
        Real scale = scale_factors[step];

        spdlog::info("Source Stepping: Step {}/{}, scale={:.4f}",
                    step + 1, num_steps, scale);

        // Set source scale factor
        set_source_scale_factor(scale);

        // Solve DC operating point with current scale factor
        DenseVector x_old = x_current;  // Use previous solution as initial guess

        // Newton-Raphson iteration for this step
        // ITL6: Use source_stepping_max_iterations if set, otherwise use ITL1 (max_iterations)
        std::uint32_t max_iter = (config_.dc.source_stepping_max_iterations > 0)
                                ? config_.dc.source_stepping_max_iterations
                                : config_.dc.max_iterations;
        stats.unsettled_rows.clear();
        bool step_converged = false;
        for (std::uint32_t iter = 0; iter < max_iter; ++iter) {
            stats.total_iterations++;

            // Build MNA system for current operating point
            build_mna_system(x_old);
            stats.jacobian_evals++;

            // Factorize and solve
            bool factorize_ok;
            if (iter == 0 && step == 0) {
                // First iteration of first step: analyze and factorize
                factorize_ok = lin_solver_->analyze_and_factorize(mna_.G);
            } else {
                // Subsequent iterations: refactorize with same pattern
                factorize_ok = lin_solver_->refactorize(mna_.G);

                // If refactorize fails due to sparsity pattern change, fall back to full analysis
                if (!factorize_ok) {
                    spdlog::debug("Refactorize failed, falling back to analyze_and_factorize");
                    factorize_ok = lin_solver_->analyze_and_factorize(mna_.G);
                }
            }

            if (!factorize_ok) {
                spdlog::error("Matrix factorization failed: {}",
                              factorization_failure(circuit_, *lin_solver_));
                // Restore scale factor to 1.0 before returning
                set_source_scale_factor(1.0);
                return ConvergenceStatus::SINGULAR_MATRIX;
            }

            // Solve linear system
            DenseVector x_new;
            bool solve_ok = lin_solver_->solve(mna_.b, x_new);
            stats.linear_solves++;

            if (!solve_ok) {
                spdlog::error("Linear solve failed: {}", lin_solver_->last_error());
                // Restore scale factor to 1.0 before returning
                set_source_scale_factor(1.0);
                return ConvergenceStatus::NUMERICAL_ERROR;
            }

            const Real max_residual = refine_linear_solution(x_new, stats);
            Real max_change = 0.0;
            for (std::size_t i = 0; i < x_new.size(); ++i) {
                max_change = std::max(max_change, std::abs(x_new[i] - x_old[i]));
            }

            spdlog::debug("  Iter {}: max_residual={:.3e}, max_change={:.3e}",
                         iter, max_residual, max_change);

            // Check convergence
            if (check_convergence(x_new, x_old) && latches.settled(x_new)) {
                // Converged for this step
                x_current = x_new;
                step_converged = true;
                spdlog::info("  Step {} converged in {} iterations", step + 1, iter + 1);
                break;
            }

            if (iter + 1 == max_iter) {
                stats.unsettled_rows = unsettled_nodes(x_new, x_old, mna_.num_nodes, config_.dc.reltol, config_.dc.vntol);
            }
            x_old = x_new;
        }

        if (!step_converged) {
            spdlog::warn("Source Stepping: Step {} failed to converge", step + 1);
            // Restore scale factor to 1.0 before returning
            set_source_scale_factor(1.0);
            return ConvergenceStatus::MAX_ITERATIONS;
        }
    }

    // Source stepping completed successfully
    latches.accept_dc();
    solution = x_current;

    // Restore scale factor to 1.0
    set_source_scale_factor(1.0);

    auto end_time = std::chrono::high_resolution_clock::now();
    std::chrono::duration<Real> elapsed = end_time - start_time;
    stats.total_time_seconds = elapsed.count();

    spdlog::info("Source Stepping converged in {} total iterations ({:.3f} ms)",
                stats.total_iterations, stats.total_time_seconds * 1000.0);

    return ConvergenceStatus::SUCCESS;
}

// Gmin Stepping support

void DCSolver::add_gmin_to_nodes(Real gmin) {
    // Add Gmin conductance from each node (except GND) to ground
    // This adds gmin to the diagonal of the conductance matrix G[i,i]
    const std::uint32_t num_nodes = circuit_.num_nodes() - 1; // Exclude GND

    for (std::uint32_t i = 0; i < num_nodes; ++i) {
        // Add Gmin to diagonal: G[i,i] += gmin
        // add_entry() automatically sums duplicates
        mna_.G.add_entry(i, i, gmin);
    }
}

ConvergenceStatus DCSolver::solve_with_gmin_stepping(DenseVector& solution, SolverStats& stats) {
    ThyristorPoint latches(thyristors_);
    auto start_time = std::chrono::high_resolution_clock::now();

    // Initialize statistics
    stats = SolverStats{};

    spdlog::info("Starting DC analysis with Gmin Stepping");
    spdlog::info("  Steps: {}", config_.dc.gmin_stepping_steps);
    spdlog::info("  Gmin range: {:.3e} S -> {:.3e} S",
                config_.dc.gmin_start, config_.dc.gmin_end);

    // Calculate Gmin values (logarithmic spacing from start to end)
    std::vector<Real> gmin_values;
    Real gmin_start = config_.dc.gmin_start;
    Real gmin_end = config_.dc.gmin_end;

    // Generate Gmin values (logarithmic)
    std::uint32_t num_steps = config_.dc.gmin_stepping_steps;
    if (num_steps == 0 || !std::isfinite(gmin_start) || !std::isfinite(gmin_end) ||
        gmin_start <= 0.0 || gmin_end <= 0.0) {
        spdlog::error("Gmin stepping requires at least one step and positive finite conductances");
        solution.clear();
        return ConvergenceStatus::NUMERICAL_ERROR;
    }
    for (std::uint32_t i = 0; i < num_steps; ++i) {
        // Logarithmic interpolation: log(gmin) = log(start) + i/(n-1) * (log(end) - log(start))
        Real log_gmin = std::log(gmin_start) +
                       (num_steps == 1 ? 1.0 : static_cast<Real>(i) / (num_steps - 1)) *
                       (std::log(gmin_end) - std::log(gmin_start));
        gmin_values.push_back(std::exp(log_gmin));
    }
    gmin_values.back() = gmin_end;  // Ensure final step is exactly gmin_end

    // Initialize solution vector
    DenseVector x_current;
    initialize_solution(x_current);

    // Gmin stepping loop
    for (std::uint32_t step = 0; step < num_steps; ++step) {
        Real gmin = gmin_values[step];

        spdlog::info("Gmin Stepping: Step {}/{}, Gmin={:.3e} S",
                    step + 1, num_steps, gmin);

        // Solve DC operating point with current Gmin value
        DenseVector x_old = x_current;  // Use previous solution as initial guess

        // Newton-Raphson iteration for this step
        // ITL6: Use source_stepping_max_iterations if set, otherwise use ITL1 (max_iterations)
        std::uint32_t max_iter = (config_.dc.source_stepping_max_iterations > 0)
                                ? config_.dc.source_stepping_max_iterations
                                : config_.dc.max_iterations;
        stats.unsettled_rows.clear();
        bool step_converged = false;
        for (std::uint32_t iter = 0; iter < max_iter; ++iter) {
            stats.total_iterations++;

            // Build MNA system for current operating point
            build_mna_system(x_old);
            stats.jacobian_evals++;

            // Add Gmin to all nodes (this is the key difference from standard solve)
            add_gmin_to_nodes(gmin);

            // Factorize and solve
            bool factorize_ok;
            if (iter == 0 && step == 0) {
                // First iteration of first step: analyze and factorize
                factorize_ok = lin_solver_->analyze_and_factorize(mna_.G);
            } else {
                // Subsequent iterations: refactorize with same pattern
                factorize_ok = lin_solver_->refactorize(mna_.G);

                // If refactorize fails due to sparsity pattern change, fall back to full analysis
                if (!factorize_ok) {
                    spdlog::debug("Refactorize failed, falling back to analyze_and_factorize");
                    factorize_ok = lin_solver_->analyze_and_factorize(mna_.G);
                }
            }

            if (!factorize_ok) {
                spdlog::error("Matrix factorization failed: {}",
                              factorization_failure(circuit_, *lin_solver_));
                return ConvergenceStatus::SINGULAR_MATRIX;
            }

            // Solve linear system
            DenseVector x_new;
            bool solve_ok = lin_solver_->solve(mna_.b, x_new);
            stats.linear_solves++;

            if (!solve_ok) {
                spdlog::error("Linear solve failed: {}", lin_solver_->last_error());
                return ConvergenceStatus::NUMERICAL_ERROR;
            }

            const Real max_residual = refine_linear_solution(x_new, stats);
            Real max_change = 0.0;
            for (std::size_t i = 0; i < x_new.size(); ++i) {
                max_change = std::max(max_change, std::abs(x_new[i] - x_old[i]));
            }

            spdlog::debug("  Iter {}: max_residual={:.3e}, max_change={:.3e}",
                         iter, max_residual, max_change);

            // Check convergence
            if (check_convergence(x_new, x_old, gmin) && latches.settled(x_new)) {
                // Converged for this step
                x_current = x_new;
                step_converged = true;
                spdlog::info("  Step {} converged in {} iterations", step + 1, iter + 1);
                break;
            }

            if (iter + 1 == max_iter) {
                stats.unsettled_rows = unsettled_nodes(x_new, x_old, mna_.num_nodes, config_.dc.reltol, config_.dc.vntol);
            }
            x_old = x_new;
        }

        if (!step_converged) {
            // Go on from the last step that converged by half of the way to
            // this conductance, on the logarithmic scale
            constexpr Real kSmallestRatio = 1.001;
            constexpr std::size_t kMostSteps = 200;
            if (step > 0 && gmin_values[step - 1] > kSmallestRatio * gmin && gmin_values.size() < kMostSteps) {
                gmin_values.insert(gmin_values.begin() + step, std::sqrt(gmin_values[step - 1] * gmin));
                spdlog::info("Gmin Stepping: Step {} did not converge; trying {:.3e} S first", step + 1,
                             gmin_values[step]);
                num_steps = static_cast<std::uint32_t>(gmin_values.size());
                --step;
                continue;
            }
            spdlog::warn("Gmin Stepping: Step {} failed to converge", step + 1);
            return ConvergenceStatus::MAX_ITERATIONS;
        }
    }

    // The artificial shunt cannot set the final latch.
    latches.finish(false);
    // The steps end with gmin_end from every node to ground; the solution is
    // that of the circuit itself, so a last Newton solve starts from the
    // last step without the extra gmin, as SPICE ends gmin stepping
    {
        SolverStats final_stats;
        const auto final_status = solve_standard(x_current, final_stats, &x_current);
        stats.total_iterations += final_stats.total_iterations;
        stats.jacobian_evals += final_stats.jacobian_evals;
        stats.linear_solves += final_stats.linear_solves;
        stats.function_evals += final_stats.function_evals;
        if (final_status != ConvergenceStatus::SUCCESS) {
            stats.unsettled_rows = std::move(final_stats.unsettled_rows);
            spdlog::warn("Gmin Stepping: the solve without the extra gmin did not converge");
            return final_status;
        }
    }

    // Gmin stepping completed successfully
    solution = x_current;

    auto end_time = std::chrono::high_resolution_clock::now();
    std::chrono::duration<Real> elapsed = end_time - start_time;
    stats.total_time_seconds = elapsed.count();

    spdlog::info("Gmin Stepping converged in {} total iterations ({:.3f} ms)",
                stats.total_iterations, stats.total_time_seconds * 1000.0);

    return ConvergenceStatus::SUCCESS;
}

ConvergenceStatus DCSolver::solve_with_continuation(DenseVector& solution, SolverStats& stats) {
    spdlog::info("Starting DC analysis with continuation method");
    bool original_source = config_.dc.enable_source_stepping;
    auto original_steps = config_.dc.source_stepping_steps;
    auto original_start = config_.dc.source_stepping_start;

    config_.dc.enable_source_stepping = true;
    config_.dc.source_stepping_steps = std::max<std::uint32_t>(2, config_.dc.continuation_steps);
    config_.dc.source_stepping_start = std::clamp(config_.dc.continuation_start, 0.0, 1.0);

    auto status = solve_with_source_stepping(solution, stats);

    config_.dc.enable_source_stepping = original_source;
    config_.dc.source_stepping_steps = original_steps;
    config_.dc.source_stepping_start = original_start;

    return status;
}

// The circuit with a capacitor C from every node to ground, followed in time
// by the backward Euler rule until it is at rest: each step holds the nodes at
// their last voltages through C / h. The solution of Gmin stepping can end at
// a conductance above 0 (a fold), and no smaller step passes that point; in
// time the voltages move on from there to the solution that is left.
// A step that does not converge is taken again, ten times shorter.
ConvergenceStatus DCSolver::solve_with_pseudo_transient(DenseVector& solution, SolverStats& stats) {
    constexpr Real kShortest = 1e6, kLongest = 1e-12;  // C / h [S]; below, no capacitor is left
    const auto max_iterations = config_.dc.max_iterations;
    // Of one step, and of the last. As an aid that nobody asked for it keeps
    // to ITL1; PSEUDO_TRANSIENT=1 may go beyond it
    std::uint32_t of_step = 50, of_last = std::max(max_iterations, of_step);
    if (!config_.dc.enable_pseudo_transient) {
        of_step = std::min(max_iterations, of_step);
        of_last = max_iterations;
    }
    const auto held_before = held_nodes_;
    stats = SolverStats{};
    DenseVector x;
    initialize_solution(x);
    Real hold = std::max(config_.dc.pseudo_transient_capacitance, 1e-18) /
                std::max(config_.dc.pseudo_transient_dt, 1e-15);
    std::uint32_t steps = 0, failed = 0;
    while (hold < kShortest) {
        // After the steps allowed, one without capacitors in any case
        const bool last = steps >= config_.dc.pseudo_transient_steps;
        const bool released = last || hold < kLongest;
        ++steps;
        if (!released) {
            for (std::uint32_t row = 0; row < mna_.num_nodes; ++row) {
                if (std::ranges::none_of(held_before, [row](const HeldNode& h) { return h.row == row; })) {
                    held_nodes_.push_back({row, x[row], hold});
                }
            }
        }
        // As in solve_by_warming: a step that fails must not leave the
        // limiting of voltages far away
        std::vector<devices::Device::Checkpoint> states;
        for (const auto& device : circuit_.get_devices()) {
            if (auto state = device->checkpoint()) states.push_back(std::move(state));
        }
        DenseVector next;
        SolverStats step;
        config_.dc.max_iterations = released ? of_last : of_step;
        ConvergenceStatus status;
        {
            const util::QuietLog quiet(spdlog::level::off);
            status = solve_standard(next, step, &x);
        }
        config_.dc.max_iterations = max_iterations;
        held_nodes_ = held_before;
        stats.total_iterations += step.total_iterations;
        stats.jacobian_evals += step.jacobian_evals;
        stats.linear_solves += step.linear_solves;
        stats.function_evals += step.function_evals;
        stats.unsettled_rows = std::move(step.unsettled_rows);
        const bool converged = status == ConvergenceStatus::SUCCESS;
        spdlog::debug("Pseudo-transient: step {} at C/h={:.3e} S {} in {} iterations", steps, hold,
                      converged ? "converged" : "failed", step.total_iterations);
        if (converged) {
            x = std::move(next);
            if (released) {
                spdlog::info("Pseudo-transient: at rest after {} steps ({} failed), {} iterations", steps, failed,
                             stats.total_iterations);
                solution = std::move(x);
                return ConvergenceStatus::SUCCESS;
            }
            hold /= 10.0;
            continue;
        }
        if (last) break;
        for (const auto& restore : states) restore();
        hold *= 10.0;
        ++failed;
    }
    spdlog::warn("Pseudo-transient: not at rest after {} steps ({} failed)", steps, failed);
    solution = std::move(x);
    return ConvergenceStatus::MAX_ITERATIONS;
}

// ============================================================================
// DC Sweep analysis
// ============================================================================

// What a sweep of a .DC line steps, by its name on the line
std::optional<DCSolver::SweptQuantity> DCSolver::swept_quantity(const std::string& name) {
    if (auto value = element_value(circuit_, name)) {
        return SweptQuantity{std::move(value->set), std::move(value->restore), -std::numeric_limits<Real>::infinity()};
    }
    if (util::equals_icase(name, "TEMP")) {
        const auto set = [this](Real kelvin) {
            config_.temperature = kelvin;
            apply_temperature_to_devices(circuit_, kelvin, config_.gmin);
        };
        return SweptQuantity{[set](Real celsius) { set(core::celsius_to_kelvin(celsius)); },
                             [set, before = config_.temperature] { set(before); }, -core::ZERO_CELSIUS_IN_KELVIN};
    }
    return std::nullopt;
}

void DCSolver::set_initial_guess_override(const DenseVector& guess) {
    initial_guess_override_ = guess;
    use_initial_guess_override_ = true;
}

void DCSolver::clear_initial_guess_override() {
    use_initial_guess_override_ = false;
    initial_guess_override_.clear();
}

// A point of a sweep, as SPICE solves its DC transfer curve: Newton's method
// from the solution of the point before, and from the initial guess with the
// convergence aids (solve) only where that fails. So a circuit with several
// solutions follows the branch it is on, and a sweep up and one down show its
// hysteresis; .NODESET chooses the branch of the first point only.
ConvergenceStatus DCSolver::solve_sweep_point(const DenseVector& previous, DenseVector& solution,
                                              SolverStats& stats) {
    const bool aid_requested = config_.dc.enable_source_stepping || config_.dc.enable_gmin_stepping ||
                               config_.dc.enable_continuation_method;
    if (previous.empty() || aid_requested) {
        return solve_operating_point(solution, stats);
    }
    // Two iterations at least, as in ngspice. A step of the sweep smaller
    // than RELTOL of the voltages would pass the test on the first, whose
    // error is of the order of RELTOL and not of its square.
    // The switches and latches start from their states at that point.
    const auto each_device = [&](auto action) {
        for (const auto& device : circuit_.get_devices()) action(*device);
    };
    each_device([](devices::Device& device) { device.save_state(); });
    auto status = solve_standard(solution, stats, &previous, 2);
    if (status == ConvergenceStatus::SUCCESS) {
#ifdef KIRIMASPICE_WITH_OSDI
        devices::check_osdi_requests(circuit_, solution);
#endif
        return status;
    }
    each_device([](devices::Device& device) { device.restore_state(); });
    spdlog::debug("DC Sweep: no solution from the previous point; solving from the initial guess");
    const SolverStats first = stats;
    continue_from_states_ = true;
    status = solve_operating_point(solution, stats);
    continue_from_states_ = false;
    if (status != ConvergenceStatus::SUCCESS) {
        each_device([](devices::Device& device) { device.restore_state(); });
    }
    stats.total_iterations += first.total_iterations;
    stats.jacobian_evals += first.jacobian_evals;
    stats.linear_solves += first.linear_solves;
    stats.function_evals += first.function_evals;
    return status;
}

// A resistance of 0 and those near it need the current of the resistor among
// the unknowns. Each solver has its system before the first value is set, so
// it gets its size again with the value nearest to 0.
void DCSolver::size_for(const SweptQuantity& quantity, const std::vector<Real>& values) {
    quantity.set(*std::ranges::min_element(values, {}, [](Real value) { return std::abs(value); }));
    if (const auto branches = circuit_.number_branches(); branches != mna_.num_branches) mna_.resize(mna_.num_nodes, branches);
}

// The first sweep of a .DC line runs over its range for each value of the
// second, if there is one, as in ngspice (NETLIST_CONVENTIONS, rule 4): the
// second is the outer loop, and the points are stored in that order.
ConvergenceStatus DCSolver::solve_sweep(const DCSweepConfig& config, DCSweepResult& result) {
    using namespace std::chrono;
    const auto start_time = high_resolution_clock::now();

    last_solution_.clear();
    result.points.clear();
    result.status = ConvergenceStatus::NUMERICAL_ERROR;
    result.total_iterations = 0;
    auto overall = ConvergenceStatus::SUCCESS;

    // Every device at the circuit temperature (see solve)
    apply_temperature_to_devices(circuit_, config_.temperature, config_.gmin);
    apply_voltage_limiting_option(circuit_, config_);

    // The loops, the inner one first
    struct Loop {
        const DCSweepConfig& sweep;
        std::vector<Real> values;
        // Each value has a circuit of its own, from the netlist read again: a
        // parameter, and TEMP where values of the netlist read TEMPER
        bool rereads;
    };
    std::vector<Loop> loops;
    // A circuit with what the loops set in it, in their order
    struct Swept {
        DCSolver* solver;
        std::vector<SweptQuantity> quantities;  // of a loop that reads the netlist again, nothing to set
        std::vector<std::optional<Real>> set;   // what they are set to
        NetlistReading netlist;
        std::shared_ptr<const std::map<std::string, Real>> parameters;
        std::unique_ptr<DCSolver> own;
    };
    const SweptQuantity nothing{[](Real) {}, [] {}, -std::numeric_limits<Real>::infinity()};
    Swept here{this, {}, {}, {}, nullptr, nullptr};
    for (const DCSweepConfig* sweep : {&config, static_cast<const DCSweepConfig*>(config.nested_sweep.get())}) {
        if (!sweep) continue;
        const auto quantity = sweep->parameter ? std::optional(nothing) : swept_quantity(sweep->source_name);
        Loop loop{*sweep, sweep->values(), sweep->parameter};
        spdlog::info("DC sweep of {}: {} points", sweep->source_name, loop.values.size());
        if (!quantity) {
            const bool is_parameter = std::ranges::any_of(config_.global_params, [&](const auto& p) {
                return util::equals_icase(p.first, sweep->source_name);
            });
            spdlog::error("DC Sweep: no voltage source, current source or resistor '{}'; {}", sweep->source_name,
                          is_parameter ? fmt::format("the parameter is swept by .DC PARAM {}", sweep->source_name)
                                       : "TEMP is the temperature");
        } else if (sweep->parameter && !config_.read_with_parameters) {
            spdlog::error("DC Sweep: the circuit has no netlist to read with another value of '{}'", sweep->source_name);
        } else if (loop.values.empty()) {
            spdlog::error("DC Sweep: '{}' needs a nonempty grid of finite values", sweep->source_name);
        } else if (!(std::ranges::min(loop.values) > quantity->above)) {
            spdlog::error("DC Sweep: the values of '{}' must be above {}", sweep->source_name, quantity->above);
        } else {
            loop.rereads = loop.rereads || (util::equals_icase(sweep->source_name, "TEMP") && config_.read_at_temperature);
            loops.push_back(std::move(loop));
            here.quantities.push_back(*quantity);
            continue;
        }
        return result.status = ConvergenceStatus::NUMERICAL_ERROR;
    }
    here.set.resize(loops.size());
    const Loop& inner = loops.front();
    const Loop* outer = loops.size() > 1 ? &loops.back() : nullptr;
    const std::size_t outer_points = outer ? outer->values.size() : 1;
    result.points.reserve(outer_points * inner.values.size());

    // ITL2 is the limit of the iterations of a point
    const std::uint32_t max_iterations = config_.dc.max_iterations;
    if (config_.dc.dc_sweep_max_iterations > 0) config_.dc.max_iterations = config_.dc.dc_sweep_max_iterations;
    const struct AtTheEnd {
        std::function<void()> put_back;
        ~AtTheEnd() { put_back(); }
    } at_the_end{[&] {
        config_.dc.max_iterations = max_iterations;
        for (const SweptQuantity& quantity : here.quantities) quantity.restore();
    }};

    for (std::size_t l = 0; l < loops.size(); ++l) {
        if (!loops[l].rereads) size_for(here.quantities[l], loops[l].values);
    }

    // The circuits that were read again, by the values of the loops that do so
    const bool rereads = std::ranges::any_of(loops, &Loop::rereads);
    std::map<std::vector<Real>, Swept> read;
    const auto circuit_at = [&](const std::vector<Real>& values) -> Swept* {
        std::vector<Real> key;
        std::map<std::string, Real> parameters;
        std::string place;
        Real kelvin = config_.temperature;
        for (std::size_t l = 0; l < loops.size(); ++l) {
            if (!loops[l].rereads) continue;
            key.push_back(values[l]);
            if (!place.empty()) place += ", ";
            if (loops[l].sweep.parameter) {
                parameters[loops[l].sweep.source_name] = values[l];
                place += fmt::format("{} = {}", loops[l].sweep.source_name, values[l]);
            } else {
                kelvin = core::celsius_to_kelvin(values[l]);
                place += fmt::format("{} C", values[l]);
            }
        }
        const auto [it, added] = read.try_emplace(std::move(key));
        Swept& swept = it->second;
        if (!added) return &swept;
        SimulationConfig own = config_;
        own.temperature = kelvin;
        own.read_at_temperature = nullptr;
        own.read_with_parameters = nullptr;
        swept.netlist = parameters.empty() ? config_.read_at_temperature(kelvin)
                                           : config_.read_with_parameters(parameters, kelvin);
        if (swept.netlist.circuit->get_node_names() != circuit_.get_node_names() ||
            swept.netlist.circuit->branch_names() != circuit_.branch_names()) {
            spdlog::error("DC Sweep: an .IF{} gives the circuit other nodes or sources at {}",
                          parameters.empty() ? " that reads TEMPER" : "", place);
            return nullptr;
        }
        swept.parameters = std::make_shared<const std::map<std::string, Real>>(swept.netlist.config->global_params);
        swept.own = std::make_unique<DCSolver>(*swept.netlist.circuit, own, execution_);
        swept.solver = swept.own.get();
        swept.set.resize(loops.size());
        apply_temperature_to_devices(*swept.netlist.circuit, own.temperature, own.gmin);
        apply_voltage_limiting_option(*swept.netlist.circuit, own);
        for (const Loop& loop : loops) {
            auto quantity = loop.rereads ? std::optional(nothing) : swept.solver->swept_quantity(loop.sweep.source_name);
            if (!quantity) {
                spdlog::error("DC Sweep: an .IF leaves the circuit without '{}' at {}", loop.sweep.source_name, place);
                return nullptr;
            }
            if (!loop.rereads) swept.solver->size_for(*quantity, loop.values);
            swept.quantities.push_back(std::move(*quantity));
        }
        return &swept;
    };

    DenseVector previous;
    for (std::size_t j = 0; j < outer_points; ++j) {
        // Each inner sweep starts anew, as in ngspice, so that a circuit
        // with hysteresis does not enter it in the state the sweep before
        // ended in; its other points go on from the one before them
        // (solve_sweep_point)
        previous.clear();
        const Swept* last = nullptr;
        for (std::size_t i = 0; i < inner.values.size(); ++i) {
            DCSweepPoint point;
            point.sweep_value = inner.values[i];
            std::vector<Real> values{point.sweep_value};
            if (outer) values.push_back(outer->values[j]);
            if (outer) point.nested_sweep_value = values.back();
            Swept* const present = rereads ? circuit_at(values) : &here;
            if (!present) {
                result.points.clear();
                return result.status = ConvergenceStatus::NUMERICAL_ERROR;
            }
            Swept& swept = *present;
            for (std::size_t l = loops.size(); l-- > 0;) {
                if (loops[l].rereads || swept.set[l] == values[l]) continue;
                swept.quantities[l].set(values[l]);
                swept.set[l] = values[l];
            }

            if (last && last != &swept) {
                // An .IF may give the two circuits other elements
                std::unordered_map<std::string, const devices::Device*> before;
                for (const auto& device : last->netlist.circuit->get_devices()) before[device->name()] = device.get();
                for (const auto& device : swept.netlist.circuit->get_devices()) {
                    if (const auto same = before.find(device->name()); same != before.end()) {
                        device->continue_from(*same->second);
                    }
                }
            }
            last = &swept;
            // Only an inner loop that reads again comes back to its circuits,
            // where the outer one does not
            if (rereads && !(outer && !outer->rereads)) {
                std::erase_if(read, [&](const auto& entry) { return &entry.second != &swept; });
            }

            // The currents that only one of the two circuits has are the last
            if (!previous.empty()) previous.resize(swept.solver->mna_.size(), 0.0);
            DenseVector solution;
            SolverStats stats;
            point.status = unless_current_floats([&] { return swept.solver->solve_sweep_point(previous, solution, stats); });
            point.iterations = stats.total_iterations;
            point.parameters = swept.parameters;
            result.total_iterations += stats.total_iterations;
            if (point.status == ConvergenceStatus::SUCCESS) {
                const std::size_t node_count = std::min<std::size_t>(mna_.num_nodes, solution.size());
                point.node_voltages.assign(solution.begin(), solution.begin() + node_count);
                point.branch_currents = extract_all_branch_currents(solution);
                point.device_values = swept.solver->circuit_.device_values(solution);
                previous = std::move(solution);
            } else {
                spdlog::warn("DC Sweep: Failed to converge at {} = {}{}", config.source_name, point.sweep_value,
                             outer ? fmt::format(", {} = {}", outer->sweep.source_name, *point.nested_sweep_value) : "");
                overall = point.status;
                previous.clear();
            }
            result.points.push_back(std::move(point));
        }
    }

    const std::chrono::duration<Real> elapsed = high_resolution_clock::now() - start_time;
    spdlog::info("DC Sweep completed: {} points, {} total iterations ({:.3f} ms)", result.points.size(),
                 result.total_iterations, elapsed.count() * 1000.0);
    if (overall == ConvergenceStatus::SUCCESS) last_solution_ = std::move(previous);
    return result.status = overall;
}

ConvergenceStatus DCSolver::solve_temp_sweep(TemperatureSweepResult& result) {
    last_solution_.clear();
    result.points.clear();
    result.status = ConvergenceStatus::NUMERICAL_ERROR;
    result.total_iterations = 0;
    if (config_.read_at_temperature && !config_.temp_sweep.temperatures.empty()) {
        spdlog::error("Temperature Sweep: values of the netlist read TEMPER, for which a DC sweep of TEMP "
                      "(solve_sweep) reads it again");
        return result.status;
    }

    DenseVector previous;
    result.status = run_temperature_sweep(circuit_, config_, [&](Real temp) {
        apply_temperature_to_devices(circuit_, temp, config_.gmin);
        DenseVector solution;
        SolverStats stats;
        const auto status = solve_sweep_point(previous, solution, stats);
        auto& point = result.points.emplace_back();
        point.temperature = temp;
        point.status = status;
        point.iterations = stats.total_iterations;
        result.total_iterations += point.iterations;
        if (status == ConvergenceStatus::SUCCESS) {
            point.node_voltages.assign(solution.begin(), solution.begin() + mna_.num_nodes);
            point.branch_currents = extract_all_branch_currents(solution);
            previous = std::move(solution);
        } else {
            spdlog::warn("Temperature Sweep: Failed to converge at T={:.2f}K ({:.2f}°C)", temp, temp - 273.15);
            previous.clear();
        }
        return status;
    });
    if (result.status == ConvergenceStatus::SUCCESS) last_solution_ = std::move(previous);
    return result.status;
}

// ============================================================================
// Branch current extraction
// ============================================================================

std::optional<Real> DCSolver::get_branch_current(const std::string& device_name) const {
    const auto& branches = circuit_.get_voltage_sources();
    const auto branch = std::find_if(branches.begin(), branches.end(), [&](const auto& device) {
        return util::equals_icase(device->name(), device_name);
    });
    if (branch == branches.end()) {
        return std::nullopt;
    }
    // CircuitGraph assigns branch ids in this order for every voltage-form
    // source, including B sources. The MNA solution uses that same order.
    const std::size_t index = circuit_.num_nodes() - 1 + std::distance(branches.begin(), branch);
    if (index >= last_solution_.size()) {
        return std::nullopt;
    }
    return last_solution_[index];
}

DenseVector DCSolver::extract_all_branch_currents(const DenseVector& solution) const {
    const std::size_t offset = circuit_.num_nodes() - 1;
    const std::size_t count = circuit_.get_voltage_sources().size();
    if (solution.size() < offset + count) {
        return {};
    }
    return DenseVector(solution.begin() + offset, solution.begin() + offset + count);
}

} // namespace kirimaspice::solvers

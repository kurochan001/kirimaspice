// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Integrate one transient step, including Newton convergence, charge
// history and the error estimate shared by the stepping methods.
#include "kirimaspice/solvers/transient_solver.hpp"
#include "kcl_residual.hpp"
#include "thyristor_point.hpp"
#include "kirimaspice/solvers/factorization_failure.hpp"
#include "kirimaspice/devices/device.hpp"                     // Base class
#include "kirimaspice/devices/switch.hpp"
#include "kirimaspice/solvers/parallel_stamper.hpp"
#include "kirimaspice/core/constants.hpp"

#include <fmt/format.h>
#include <fmt/ranges.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <map>
#include <ranges>
#include <set>
#include <utility>

#ifdef TRAPEZOIDAL
#undef TRAPEZOIDAL
#endif

namespace kirimaspice::solvers {

void TransientSolver::stamp_devices_transient(const DenseVector& node_voltages,
                                              Real timestep,
                                              IntegrationMethod method,
                                              const BDFCoefficients* bdf_coef_in,
                                              const TR_BDF2_Coefficients* tr_bdf2_coef) {
    using namespace devices;

    // Compute variable-timestep BDF coefficients if needed
    const BDFCoefficients* bdf_coef = bdf_coef_in;
    BDFCoefficients coef;  // Local storage for computed coefficients

    if (!bdf_coef && (method == IntegrationMethod::GEAR2 || method == IntegrationMethod::GEAR3 ||
                      method == IntegrationMethod::NDF2)) {
        coef = get_bdf_coefficients(method, timestep);
        bdf_coef = &coef;

        spdlog::trace("stamp_devices_transient: method={}, dt={:.3e}, using variable-timestep BDF coefficients",
                     method == IntegrationMethod::GEAR2 ? "GEAR2" :
                     method == IntegrationMethod::GEAR3 ? "GEAR3" : "NDF2", timestep);
    }
    stamped_step_ = {timestep, method, bdf_coef ? std::optional(*bdf_coef) : std::nullopt,
                     tr_bdf2_coef ? std::optional(*tr_bdf2_coef) : std::nullopt};

    // Before the parallel stamping, which must not change device state
    set_device_time(current_time_);

    const bool same_matrix = linear_stamps_->stamp(mna_, node_voltages, stamped_step_);
    factors_hold_ = factors_hold_ && same_matrix;

    // Use unified ParallelDeviceStamper
    // benchmark results: threshold=1000000 (effectively disabled for transient)
    ParallelDeviceStamper::execute(
        nonlinear_, mna_, thread_local_mna_mgr_,
        [&](const Device& dev, MNASystem& mna) {
            dev.stamp_transient(mna, node_voltages, timestep, method, bdf_coef, tr_bdf2_coef);
        },
        {.threshold = 1000000, .name = "Transient", .enabled = execution_.parallel_stamping}
    );
}

IntegrationMethod TransientSolver::startup_method(IntegrationMethod requested) const {
    // A two-stage restart needs no derivative from before the event.
    if (after_event_ && requested == IntegrationMethod::TR_BDF2) {
        return requested;
    }
    // At the initial point there is no measured interval or capacitor current.
    // BE needs just the initial voltages and currents. Ramp the BDF order
    // using accepted steps, so retrying a step never invents history.
    if (history_count_ == 0 || (requested == IntegrationMethod::GEAR2 && history_count_ < 2)) {
        return IntegrationMethod::BACKWARD_EULER;
    }
    if ((requested == IntegrationMethod::GEAR3 || requested == IntegrationMethod::NDF2) &&
        history_count_ < 3) {
        return IntegrationMethod::GEAR2;
    }
    return requested;
}

IntegrationMethod TransientSolver::fixed_step_method(Real dt) const {
    const IntegrationMethod method = startup_method(config_.transient.method);
    const bool three_steps = method == IntegrationMethod::GEAR3 || method == IntegrationMethod::NDF2;
    if (!three_steps && method != IntegrationMethod::GEAR2) return method;

    // The rounding of the times must not decide about a step twice as long
    const auto grows = [](Real step, Real before, Real limit) { return step > (1.0 + 1e-6) * limit * before; };
    const Real last = timestep_history_.back();
    if (grows(dt, last, kLargestGrowth)) return IntegrationMethod::TR_BDF2;
    if (three_steps && (grows(dt, last, kLargestGrowthOfThreeSteps) ||
                        grows(last, timestep_history_[timestep_history_.size() - 2], kLargestGrowthOfThreeSteps))) {
        return IntegrationMethod::GEAR2;
    }
    return method;
}

ConvergenceStatus TransientSolver::solve_timestep(DenseVector& solution,
                                                  Real timestep,
                                                  std::uint32_t& iterations,
                                                  IntegrationMethod method,
                                                  const BDFCoefficients* bdf_coef,
                                                  const TR_BDF2_Coefficients* tr_bdf2_coef) {
    // TR-BDF2 uses two-stage method
    if (method == IntegrationMethod::TR_BDF2 && tr_bdf2_coef == nullptr) {
        // Call dedicated TR-BDF2 solver (two-stage method)
        return solve_timestep_tr_bdf2(solution, timestep, iterations);
    }

    iterations = 0;
    unsettled_nodes_.clear();
    DenseVector x_old = solution, x_new;

    ThyristorPoint latches(thyristors_);
    // Newton-Raphson iteration: check_convergence leaves the circuit
    // linearized at x_new, the system of the next iteration
    stamp_devices_transient(x_old, timestep, method, bdf_coef, tr_bdf2_coef);
    for (std::uint32_t iter = 0; iter < config_.transient.max_iterations; ++iter) {
        iterations++;

        // The solver keeps its analysis while the pattern of the entries stays
        // the same. An iteration may change it: a behavioural source has
        // entries only where its derivatives are not zero.
        if (!factors_hold_) {
            if (!lin_solver_->analyze_and_factorize(mna_.G)) {
                spdlog::error("Linear solver factorization failed: {}",
                             factorization_failure(circuit_, *lin_solver_));
                return ConvergenceStatus::SINGULAR_MATRIX;
            }
            factors_hold_ = nonlinear_.empty();
        }

        // Solve G*x_new = b
        bool solve_ok = lin_solver_->solve(mna_.b, x_new);

        if (!solve_ok) {
            spdlog::error("Linear solver failed: {}", lin_solver_->last_error());
            return ConvergenceStatus::NUMERICAL_ERROR;
        }

        // Check convergence
        if (check_convergence(x_new, x_old, iter)) {
            if (latches.settled(x_new)) {
                latches.finish(true);
                solution = std::move(x_new);
                return ConvergenceStatus::SUCCESS;
            }
            // check_convergence stamped the old region. Solve the new one.
            stamp_devices_transient(x_new, timestep, method, bdf_coef, tr_bdf2_coef);
        }

        if (iter + 1 == config_.transient.max_iterations) {
            unsettled_nodes_ = unsettled_nodes(x_new, x_old, mna_.num_nodes, config_.transient.reltol,
                                               config_.transient.vntol);
        }

        std::swap(x_old, x_new);
    }

    return ConvergenceStatus::MAX_ITERATIONS;
}

std::string TransientSolver::describe_unsettled_nodes(const DenseVector& solution, Real timestep) {
    for (const auto& device : circuit_.get_devices()) {
        if (dynamic_cast<const devices::Switch*>(device.get()) && device->limited_in_last_stamp()) {
            return fmt::format("; {} turns on and off at its threshold (a hysteresis, VH or IH, gives it a state there)",
                               device->name());
        }
    }
    if (unsettled_nodes_.empty()) return {};
    const auto name = [&](std::uint32_t row) { return circuit_.unknown_name(row); };

    // A capacitance is what makes the row of a node depend on the time step
    const auto rows = [&](Real step) {
        stamp_devices_transient(solution, step, IntegrationMethod::BACKWARD_EULER);
        std::map<std::pair<std::uint32_t, std::uint32_t>, Real> entries;
        for (std::size_t k = 0; k < mna_.G.nnz(); ++k) {
            entries[{mna_.G.rows[k], mna_.G.cols[k]}] += mna_.G.values[k];
        }
        return entries;
    };
    auto difference = rows(timestep);
    for (const auto& [entry, value] : rows(2.0 * timestep)) {
        Real& change = difference[entry];
        change = (std::abs(change - value) > 1e-12 * std::abs(value)) ? change - value : 0.0;
    }
    std::set<std::uint32_t> held;
    for (const auto& [entry, change] : difference) {
        if (change != 0.0) held.insert(entry.first);
    }
    restore_device_states();

    std::vector<std::string> bare;
    for (const std::uint32_t row : unsettled_nodes_) {
        if (!held.contains(row) && bare.size() < 3) bare.push_back(name(row));
    }
    std::string text = fmt::format("; {} changed most in the last iteration", name(unsettled_nodes_.front()));
    if (!bare.empty()) {
        text += fmt::format("; no capacitance holds {} (.OPTIONS CSHUNT adds one to every node)",
                            fmt::join(bare, ", "));
    }
    return text;
}

ConvergenceStatus TransientSolver::solve_timestep_tr_bdf2(DenseVector& solution,
                                                          Real timestep,
                                                          std::uint32_t& iterations) {
    // The caller owns the pre-trial device snapshot and restores it on
    // any failure or LTE rejection. Never publish an intermediate solution
    // to the caller, the extrapolator, or the output time grid.
    constexpr Real gamma = 2.0 - 1.41421356237309504880;
    constexpr Real diagonal = gamma / 2.0;
    const Real fraction = after_event_ ? diagonal : gamma;
    const Real end = current_time_;
    TR_BDF2_Coefficients stage{};
    stage.restart = after_event_;
    stage.stage = 1;
    stage.gamma = fraction;
    stage.full_dt = timestep;
    stage.stage_dt = fraction * timestep;
    // A guess that is not the last point is the parabola's value at the end of
    // the step. The first stage ends earlier and starts from the value there.
    const bool guessed = !solution_history_.empty() && solution != solution_history_.back();
    DenseVector intermediate = guessed ? extrapolate(solution_history_, stage.stage_dt, 2) : solution;
    current_time_ = (end - timestep) + stage.stage_dt;
    auto status = solve_timestep(intermediate, stage.stage_dt, iterations,
                                 IntegrationMethod::TR_BDF2, nullptr, &stage);
    current_time_ = end;
    if (status != ConvergenceStatus::SUCCESS) return status;
    accept_timestep_solution(intermediate, true);

    stage.stage = 2;
    stage.stage_dt = (1.0 - fraction) * timestep;
    if (after_event_) {
        // An input jump invalidates the old current/voltage derivative.
        // Alexander's L-stable SDIRK2 uses an implicit Euler stage at d*h
        // and y_end = y_n + (1-d)/d (y_stage - y_n) + d*h*f_end.
        // It shares the diagonal and scalar stability function of TR-BDF2.
        const Real weight = (1.0 - diagonal) / diagonal;
        stage.alpha0 = 1.0;
        stage.alpha1 = -weight;
        stage.alpha2 = weight - 1.0;
        stage.beta0 = diagonal;
    } else {
        // Normalize the BDF2 row to use exactly the same diagonal as
        // stage 1, including roundoff. Only the history weights differ.
        stage.alpha0 = 1.0;
        stage.alpha2 = (1.0 - gamma) * (1.0 - gamma) / (gamma * (2.0 - gamma));
        stage.alpha1 = -(1.0 + stage.alpha2);
        stage.beta0 = diagonal;
    }
    if (guessed) intermediate = solution;
    std::uint32_t second_iterations = 0;
    status = solve_timestep(intermediate, timestep, second_iterations,
                            IntegrationMethod::TR_BDF2, nullptr, &stage);
    iterations += second_iterations;
    if (status == ConvergenceStatus::SUCCESS) solution = std::move(intermediate);
    return status;
}

bool TransientSolver::check_convergence(const DenseVector& x_new, const DenseVector& x_old,
                                        std::uint32_t iteration) {
    const auto& tran_config = config_.transient;

    // An iterate from a stamp with a limited junction is not a solution yet
    const auto limited = [&] {
        return std::ranges::any_of(nonlinear_, [](const auto& device) { return device->limited_in_last_stamp(); });
    };
    bool solved = !limited();

    // KCL at x_new, with each device's stamp of this step there
    // (kirchhoff_current_law_holds), as for the DC iterations. That of the
    // linear devices is the one at hand.
    KclResidual& residual = *residual_;
    const std::uint32_t nodes = mna_.num_nodes, branches = mna_.num_branches;
    residual.start(x_new, std::move(mna_), *linear_stamps_);
    for (const auto& device : nonlinear_) {
        residual.add_device(*device, [&](MNASystem& mna) { stamp_step(*device, mna, x_new, stamped_step_); });
    }
    const auto holds = [&] { return residual.holds(tran_config.reltol, tran_config.abstol, tran_config.vntol); };
    solved = solved && !limited();
    if (solved && !holds()) {
        // The current of a linear device may be the largest at its node
        KclResidual devices(x_new, nodes, branches);
        for (const auto* device : linear_stamps_->devices()) {
            devices.add_device(*device, [&](MNASystem& mna) { stamp_step(*device, mna, x_new, stamped_step_); });
        }
        residual.count_terms(devices);
        solved = holds();
    }
    // Where only the rounding of the currents is left, no tolerance asks for
    // more. A supply's current has the rounding of all that it feeds, which
    // is more than its share of ABSTOL when they are at rest.
    const bool exact = solved && residual.drop_rounding();
    mna_ = residual.take_system();
    if (!solved || exact) return solved;

    // The step just taken: |dx| <= RELTOL max(|x_new|, |x_old|) + VNTOL
    // (ABSTOL for branch currents). It says how far x_new is from the
    // solution only once the iterations settle: the first ones may be short
    // because their start is near, and still far from it by that measure.
    if (iteration >= kSettlingIterations) {
        ConvergenceConfig conv_config;
        conv_config.abstol = tran_config.abstol;
        conv_config.reltol = tran_config.reltol;
        conv_config.vntol = tran_config.vntol;
        conv_config.own_branches = circuit_.num_own_branches();
        conv_config.check_residual = false;
        if (ConvergenceChecker(mna_.num_nodes).check(x_new, x_old, conv_config, nullptr)) return true;
    }

    // The next step, from the currents at x_new and the factors at hand (the
    // simplified Newton step): it is the distance to the solution
    if (!lin_solver_->solve(residual.sums(), next_step_)) return false;
    for (std::size_t i = 0; i + circuit_.num_own_branches() < next_step_.size(); ++i) {
        const Real tolerance = tran_config.reltol * std::abs(x_new[i]) +
                               (i < mna_.num_nodes ? tran_config.vntol : tran_config.abstol);
        if (!(std::abs(next_step_[i]) <= kNextStep * tolerance)) return false;
    }
    return true;
}

void TransientSolver::save_device_states() {
    for (auto* device : moving_) {
        device->save_state();
    }
}

void TransientSolver::restore_device_states() {
    for (auto* device : moving_) {
        device->restore_state();
    }
}

DenseVector TransientSolver::accepted_vector(const DenseVector& solution) {
    DenseVector accepted(solution.size() + 1, 0.0);
    std::copy(solution.begin(), solution.end(), accepted.begin() + 1);
    return accepted;
}

void TransientSolver::accept_devices(const DenseVector& node_voltages) {
    for (auto* device : moving_) device->accept_solution(node_voltages);
}

void TransientSolver::accept_timestep_solution(const DenseVector& solution, bool intermediate) {
    const auto point = accepted_vector(solution);
    if (intermediate) {
        for (auto* device : moving_) device->accept_intermediate(point);
        return;
    }
    accept_devices(point);

    // Save solution history for predictor-corrector error estimation
    // Keep last 3 solutions for quadratic extrapolation
    solution_history_.push_back(solution);
    if (solution_history_.size() > 3) {
        solution_history_.erase(solution_history_.begin());
    }
}

Real TransientSolver::estimate_lte(const DenseVector& solution_low_order,
                                   const DenseVector& solution_high_order) const {
    // Embedded method: LTE ≈ |solution_high - solution_low|
    // Use normalized error: |error| / (reltol * |value| + abstol)

    Real lte_abstol = config_.transient.lte_abstol;
    Real lte_reltol = config_.transient.lte_reltol;
    Real max_lte = 0.0;

    // Check LTE for node voltages only (not branch currents)
    for (std::size_t i = 0; i < mna_.num_nodes; ++i) {
        Real v_low = solution_low_order[i];
        Real v_high = solution_high_order[i];
        Real error = std::abs(v_high - v_low);
        Real scale = lte_reltol * std::max(std::abs(v_high), std::abs(v_low)) + lte_abstol;
        Real normalized_lte = error / scale;

        max_lte = std::max(max_lte, normalized_lte);

        spdlog::trace("LTE estimation: node[{}] V_low={:.6e}, V_high={:.6e}, "
                     "error={:.6e}, normalized_lte={:.6e}",
                     i, v_low, v_high, error, normalized_lte);
    }

    return max_lte;
}

DenseVector TransientSolver::extrapolate(const std::vector<DenseVector>& points, Real dt,
                                         std::uint32_t degree) const {
    DenseVector value = points.back();
    degree = std::min<std::uint32_t>({degree, static_cast<std::uint32_t>(points.size() - 1),
                                      static_cast<std::uint32_t>(timestep_history_.size())});
    if (degree == 0) return value;

    // Newton interpolation through the last accepted endpoints. The two
    // secant slopes of a parabola live at different interval midpoints.
    const auto& last = points.back();
    const auto& before = points[points.size() - 2];
    const Real h1 = timestep_history_.back();
    for (std::size_t i = 0; i < value.size(); ++i) {
        Real slope = (last[i] - before[i]) / h1;
        if (degree > 1) {
            const Real h2 = timestep_history_[timestep_history_.size() - 2];
            const Real previous = (before[i] - points[points.size() - 3][i]) / h2;
            slope += (dt + h1) / (h1 + h2) * (slope - previous);
        }
        value[i] += dt * slope;
    }
    return value;
}

DenseVector TransientSolver::start_of_iterations(Real dt) const {
    // Behind a jump the parabola goes on as far again and further. Newton's
    // method then ends at the other solution of a circuit with two, such as a
    // comparator with hysteresis, and the output jumps to and fro.
    const auto& points = solution_history_;
    if (points.size() < 3) return points.back();
    const Real ratio = timestep_history_.back() / timestep_history_[timestep_history_.size() - 2];
    Real missed = 0.0, moved = 0.0;
    for (std::size_t i = 0; i < mna_.num_nodes; ++i) {
        const Real step = points[2][i] - points[1][i];
        missed = std::max(missed, std::abs(ratio * (points[1][i] - points[0][i]) - step));
        moved = std::max(moved, std::abs(step));
    }
    return missed < moved ? extrapolate(points, dt, 2) : points.back();
}

DenseVector TransientSolver::device_charges(const DenseVector& solution) const {
    const DenseVector node_voltages = accepted_vector(solution);
    DenseVector charges;
    for (const auto& device : circuit_.get_devices()) device->append_charges(node_voltages, charges);
    return charges;
}

// The accepted points of BE lie on a smooth curve of their own, which a
// parabola through three of them follows to h^3: its distance from the next
// point does not contain BE's error of h^2 / 2 x''. That of a line does.
std::uint32_t TransientSolver::error_order(IntegrationMethod method, std::size_t points) {
    return method == IntegrationMethod::BACKWARD_EULER || points < 3 ? 1 : 2;
}

// The divided difference of the last points gives the derivative of the order
// of the formula, as in SPICE, and with it the local error of a step h after a
// step h1: h^2 x''/2 of BE, h^2 (h + h1)^2 / (6 (2 h + h1)) x''' of BDF2
// (2/9 h^3 for equal steps) and h^3 x'''/12 of the trapezoidal rule. BDF3 is
// judged by the error of BDF2, and the methods with a smaller constant by the
// next larger one. While there are only two points, every method is judged by
// BE's error. The distance of the new point from the line (parabola) through
// the points before it is x''/2 (x'''/6) times the product of the times from
// the new point back to each of them, dt, two and three.
Real TransientSolver::error_factor(IntegrationMethod method, std::uint32_t order, Real dt) const {
    const Real two = dt + timestep_history_.back();
    if (order == 1) return dt / two;
    const Real three = two + timestep_history_[timestep_history_.size() - 2];
    const bool trapezoidal = method == IntegrationMethod::TRAPEZOIDAL || method == IntegrationMethod::TR_BDF2;
    return trapezoidal ? 0.5 * dt * dt / (two * three) : dt * two / ((dt + two) * three);
}

// SPICE's rule for a charge. The tolerance is LTE_RELTOL of the charge, or of
// CHGTOL when the charge is smaller, or what the tolerance of its current
// allows in the step.
Real TransientSolver::charge_error(const DenseVector& charges, Real dt, IntegrationMethod method) const {
    if (charge_history_.size() < 2 || charge_history_.back().size() != charges.size()) {
        return 0.0;  // too few points since the start or the last breakpoint
    }
    const std::uint32_t order = error_order(method, charge_history_.size());
    const Real factor = error_factor(method, order, dt);

    const auto& tran = config_.transient;
    const DenseVector predicted = extrapolate(charge_history_, dt, order);
    const auto& last = charge_history_.back();
    const auto& before = charge_history_[charge_history_.size() - 2];
    Real worst = 0.0;
    for (std::size_t i = 0; i < charges.size(); ++i) {
        const Real current = std::max(std::abs(charges[i] - last[i]) / dt,
                                      std::abs(last[i] - before[i]) / timestep_history_.back());
        const Real tolerance = std::max(
            tran.lte_reltol * std::max({std::abs(charges[i]), std::abs(last[i]), tran.chgtol}),
            dt * (tran.abstol + tran.lte_reltol * current));
        worst = std::max(worst, factor * std::abs(charges[i] - predicted[i]) / tolerance);
    }
    return worst;
}

std::pair<Real, bool> TransientSolver::adjust_timestep(Real current_dt,
                                                       Real lte_estimate,
                                                       std::uint32_t order) const {
    // A step is accepted when its normalized estimate is at most TRTOL; the
    // next step aims at lte_target(), with a safety factor of 0.9
    // dt_new = dt_old * 0.9 * (target / LTE)^(1/(order+1))
    const Real target_lte = lte_target();
    Real safety = 0.9;

    bool accept = (lte_estimate <= config_.transient.trtol);

    // Calculate timestep multiplier
    Real exponent = 1.0 / (order + 1.0);
    Real multiplier = safety * std::pow(target_lte / std::max(lte_estimate, 1e-10), exponent);

    // At most twice as long, as in SPICE, and at least half as long: the
    // estimate comes from intervals of about the present length
    multiplier = std::clamp(multiplier, 0.5, kLargestGrowth);

    Real new_dt = current_dt * multiplier;

    // Apply min/max timestep limits
    new_dt = std::max(config_.transient.min_step,
                     std::min(config_.transient.max_step, new_dt));

    spdlog::debug("Timestep adjustment: LTE={:.3e}, multiplier={:.3f}, "
                 "dt: {:.3e} -> {:.3e}, accept={}",
                 lte_estimate, multiplier, current_dt, new_dt, accept);

    return {new_dt, accept};
}

// A step-size controller aims at an error that its acceptance test passes,
// so that a rejected step (estimate above TRTOL) is retried with a shorter
// one (Hairer, Norsett and Wanner, Solving Ordinary Differential Equations
// I, section II.4): 1, the scale of LTE_RELTOL and LTE_ABSTOL, or TRTOL
// when that is smaller. The order control (next_order) and the step
// (adjust_timestep) both measure the estimate against it.
Real TransientSolver::lte_target() const {
    return std::min<Real>(1.0, config_.transient.trtol);
}

IntegrationMethod TransientSolver::method_of_order(std::uint32_t order) const {
    switch (order) {
        case 2:
            // BDF2 is L-stable, the trapezoidal rule only A-stable
            return config_.transient.prefer_trapezoidal ? IntegrationMethod::TRAPEZOIDAL
                                                        : IntegrationMethod::GEAR2;
        case 3:
            return IntegrationMethod::GEAR3;
        default:
            return IntegrationMethod::BACKWARD_EULER;
    }
}

// Order 2 follows as soon as two steps of BE have supplied its history, and
// stays: BE could take a longer step only where a loose tolerance lets both
// take long ones. MAXORD = 3 adds BDF3, judged by the error of BDF2. The order
// whose estimate allows the longer step wins (Hairer, Norsett and Wanner, Solving
// Ordinary Differential Equations I, section III.7).
std::uint32_t TransientSolver::next_order(const DenseVector& accepted, Real dt) const {
    const auto highest = std::max(1u, std::min(history_count_, config_.transient.max_order));
    if (highest < 3 || solution_history_.size() < 3 || timestep_history_.size() < 2) {
        return std::min(highest, 2u);
    }

    const auto error_of = [&](IntegrationMethod method, std::uint32_t order) {
        return error_factor(method, order, dt) * estimate_lte(extrapolate(solution_history_, dt, order), accepted);
    };
    const Real error_be = error_of(IntegrationMethod::BACKWARD_EULER, 1);
    const Real error_bdf2 = error_of(IntegrationMethod::GEAR2, 2);
    const auto longest_step = [&](Real error, Real power) {
        return std::pow(lte_target() / std::max(error, 1e-10), 1.0 / power);
    };
    return longest_step(error_bdf2, 3.0) > longest_step(error_be, 2.0) ? 3 : 2;
}

void TransientSolver::update_history_count() {
    after_event_ = false;
    // Increment history counter, capped at max_order
    if (history_count_ != std::numeric_limits<std::uint32_t>::max()) {
        history_count_++;
    }
    spdlog::trace("History count updated: {}", history_count_);
}

BDFCoefficients TransientSolver::compute_bdf2_coefficients(Real dt_n, Real dt_prev) const {
    // Variable-timestep BDF2 formula
    // Based on Lagrange interpolation with non-uniform timesteps
    //
    // Timestep ratio:
    //   ρ = dt_n / dt_prev
    //
    // Coefficients (corrected formula):
    //   α₀ = (1 + 2ρ) / (1 + ρ)
    //   α₁ = -(1 + ρ)
    //   α₂ = ρ² / (1 + ρ)
    //   β₀ = dt_n  ← CRITICAL FIX: was dt_n/(1+ρ), causing 2x error in g_eq
    //
    // Formula: dV/dt ≈ (α₀*V_{n+1} + α₁*V_n + α₂*V_{n-1}) / β₀
    //
    // Special case (uniform timestep, ρ = 1):
    //   α₀ = 3/2, α₁ = -2, α₂ = 1/2, β₀ = dt
    //   → (3/2*V_{n+1} - 2*V_n + 1/2*V_{n-1}) / dt = (3V_{n+1} - 4V_n + V_{n-1}) / (2dt)  ✓

    Real rho = dt_n / dt_prev;
    Real denom = 1.0 + rho;

    BDFCoefficients coef;
    coef.alpha0 = (1.0 + 2.0 * rho) / denom;
    coef.alpha1 = -(1.0 + rho);
    coef.alpha2 = rho * rho / denom;
    coef.alpha3 = 0.0;  // Not used in BDF2
    coef.beta0 = dt_n;  // CRITICAL FIX: was dt_n / denom

    spdlog::trace("BDF2 coefficients: ρ={:.3f}, α₀={:.6f}, α₁={:.6f}, α₂={:.6f}, β₀={:.3e}",
                 rho, coef.alpha0, coef.alpha1, coef.alpha2, coef.beta0);

    return coef;
}

BDFCoefficients TransientSolver::compute_bdf3_coefficients(Real dt_n, Real dt_prev1, Real dt_prev2) const {
    // Variable-timestep BDF3 formula using Lagrange interpolation
    //
    // BDF3 fits a cubic polynomial through 4 points:
    //   (t_{n+1}, y_{n+1}), (t_n, y_n), (t_{n-1}, y_{n-1}), (t_{n-2}, y_{n-2})
    //
    // Then: y'_{n+1} = dP/dt|_{t=t_{n+1}}
    //
    // Using shifted coordinate s measured from t_n:
    //   s = 0:       t_n       (y_n)
    //   s = dt_n:    t_{n+1}   (y_{n+1})
    //   s = -dt_prev1:          t_{n-1}   (y_{n-1})
    //   s = -(dt_prev1+dt_prev2): t_{n-2}   (y_{n-2})
    //
    // Lagrange interpolation gives:
    //   P(s) = Σ y_i * L_i(s)
    //   P'(s) = Σ y_i * L_i'(s)
    //
    // where L_i(s) = Π_{j≠i} (s - s_j) / (s_i - s_j)
    //
    // Coefficients: α_i = L_i'(dt_n) * dt_n  (normalized by dt_n)
    //
    // For uniform timestep (dt_n = dt_prev1 = dt_prev2 = h):
    //   α₀ = 11/6, α₁ = -3, α₂ = 3/2, α₃ = -1/3, β₀ = h

    Real h0 = dt_n;
    Real h1 = dt_prev1;
    Real h2 = dt_prev2;

    // Time points in shifted coordinate (s measured from t_n)
    Real s0 = h0;                  // t_{n+1}
    Real s1 = 0.0;                 // t_n
    Real s2 = -h1;                 // t_{n-1}
    Real s3 = -(h1 + h2);          // t_{n-2}

    // Evaluate point for derivative: s_eval = s0 = h0
    Real s = h0;

    // L_0'(s0) for y_{n+1}
    // L_0(s) = [(s-s1)(s-s2)(s-s3)] / [(s0-s1)(s0-s2)(s0-s3)]
    // L_0'(s) = [(s-s2)(s-s3) + (s-s1)(s-s3) + (s-s1)(s-s2)] / denom
    Real denom0 = (s0 - s1) * (s0 - s2) * (s0 - s3);
    Real term0 = (s - s2) * (s - s3) + (s - s1) * (s - s3) + (s - s1) * (s - s2);
    Real L0_prime = term0 / denom0;

    // L_1'(s0) for y_n
    // L_1(s) = [(s-s0)(s-s2)(s-s3)] / [(s1-s0)(s1-s2)(s1-s3)]
    Real denom1 = (s1 - s0) * (s1 - s2) * (s1 - s3);
    Real term1 = (s - s2) * (s - s3) + (s - s0) * (s - s3) + (s - s0) * (s - s2);
    Real L1_prime = term1 / denom1;

    // L_2'(s0) for y_{n-1}
    // L_2(s) = [(s-s0)(s-s1)(s-s3)] / [(s2-s0)(s2-s1)(s2-s3)]
    Real denom2 = (s2 - s0) * (s2 - s1) * (s2 - s3);
    Real term2 = (s - s1) * (s - s3) + (s - s0) * (s - s3) + (s - s0) * (s - s1);
    Real L2_prime = term2 / denom2;

    // L_3'(s0) for y_{n-2}
    // L_3(s) = [(s-s0)(s-s1)(s-s2)] / [(s3-s0)(s3-s1)(s3-s2)]
    Real denom3 = (s3 - s0) * (s3 - s1) * (s3 - s2);
    Real term3 = (s - s1) * (s - s2) + (s - s0) * (s - s2) + (s - s0) * (s - s1);
    Real L3_prime = term3 / denom3;

    // BDF coefficients (normalized by h0 = dt_n)
    BDFCoefficients coef;
    coef.alpha0 = L0_prime * h0;
    coef.alpha1 = L1_prime * h0;
    coef.alpha2 = L2_prime * h0;
    coef.alpha3 = L3_prime * h0;
    coef.beta0 = h0;

    // Log for debugging (optional)
    Real rho1 = dt_n / dt_prev1;
    Real rho2 = dt_n / dt_prev2;
    spdlog::trace("BDF3 Lagrange: h_n={:.3e}, h_{{n-1}}={:.3e}, h_{{n-2}}={:.3e}, ρ₁={:.3f}, ρ₂={:.3f}",
                 dt_n, dt_prev1, dt_prev2, rho1, rho2);
    spdlog::trace("BDF3 coefficients: α₀={:.10f}, α₁={:.10f}, α₂={:.10f}, α₃={:.10f}, β₀={:.3e}",
                 coef.alpha0, coef.alpha1, coef.alpha2, coef.alpha3, coef.beta0);

    // Verify for uniform timestep (optional debug check)
    if (std::abs(rho1 - 1.0) < 1e-10 && std::abs(rho2 - 1.0) < 1e-10) {
        Real expected_a0 = 11.0 / 6.0;
        Real expected_a1 = -3.0;
        Real expected_a2 = 1.5;
        Real expected_a3 = -1.0 / 3.0;
        Real err0 = std::abs(coef.alpha0 - expected_a0);
        Real err1 = std::abs(coef.alpha1 - expected_a1);
        Real err2 = std::abs(coef.alpha2 - expected_a2);
        Real err3 = std::abs(coef.alpha3 - expected_a3);
        Real max_err = std::max({err0, err1, err2, err3});
        spdlog::debug("BDF3 uniform timestep verification: max_error={:.2e} (expected < 1e-10)", max_err);
        if (max_err > 1e-6) {
            spdlog::warn("BDF3 uniform timestep coefficients deviate from expected values!");
        }
    }

    return coef;
}

BDFCoefficients TransientSolver::get_bdf_coefficients(IntegrationMethod method, Real dt_n) const {
    if (method == IntegrationMethod::NDF2) {
        if (timestep_history_.size() < 2) return BDFCoefficients::uniform_ndf2(dt_n);
        const Real h1 = timestep_history_.back();
        const Real h2 = timestep_history_[timestep_history_.size() - 2];
        if (h1 == dt_n && h2 == dt_n) return BDFCoefficients::uniform_ndf2(dt_n);

        // On equal steps NDF2 (kappa = -1/9) is (D2 + D3)/2, where Dk
        // differentiates the degree-k interpolant at the new time. Use
        // the same combination on actual accepted times. Both derivatives
        // are exact on quadratics, and D3 cancels half the cubic defect of D2.
        const auto d2 = compute_bdf2_coefficients(dt_n, h1);
        const auto d3 = compute_bdf3_coefficients(dt_n, h1, h2);
        return {0.5 * (d2.alpha0 + d3.alpha0), 0.5 * (d2.alpha1 + d3.alpha1),
                0.5 * (d2.alpha2 + d3.alpha2), 0.5 * d3.alpha3, dt_n};
    }
    if (method == IntegrationMethod::GEAR2 && !timestep_history_.empty()) {
        return compute_bdf2_coefficients(dt_n, timestep_history_.back());
    } else if (method == IntegrationMethod::GEAR3 && timestep_history_.size() >= 2) {
        return compute_bdf3_coefficients(dt_n, timestep_history_.back(),
                                         timestep_history_[timestep_history_.size() - 2]);
    } else {
        // Not enough history: return uniform-timestep coefficients
        BDFCoefficients coef;

        if (method == IntegrationMethod::GEAR2) {
            // Uniform BDF2: (3V_{n+1} - 4V_n + V_{n-1}) / (2dt)
            coef.alpha0 = 1.5;
            coef.alpha1 = -2.0;
            coef.alpha2 = 0.5;
            coef.alpha3 = 0.0;
            coef.beta0 = dt_n;
        } else if (method == IntegrationMethod::GEAR3) {
            // Uniform BDF3: (11V_{n+1} - 18V_n + 9V_{n-1} - 2V_{n-2}) / (6dt)
            coef.alpha0 = 11.0 / 6.0;
            coef.alpha1 = -3.0;
            coef.alpha2 = 1.5;
            coef.alpha3 = -1.0 / 3.0;
            coef.beta0 = dt_n;
        } else {
            // Fallback: Backward Euler
            coef.alpha0 = 1.0;
            coef.alpha1 = -1.0;
            coef.alpha2 = 0.0;
            coef.alpha3 = 0.0;
            coef.beta0 = dt_n;
        }

        spdlog::trace("Using uniform BDF coefficients (insufficient history)");
        return coef;
    }
}

} // namespace kirimaspice::solvers

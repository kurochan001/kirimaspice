// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/solvers/transient_solver.cpp
#include "kirimaspice/solvers/transient_solver.hpp"
#include "kcl_residual.hpp"
#include "thyristor_point.hpp"
#include "kirimaspice/solvers/factorization_failure.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/parser/transient_options.hpp"
#include "kirimaspice/solvers/element_value.hpp"
#include "kirimaspice/solvers/fourier_analyzer.hpp"
#include "kirimaspice/solvers/output_signal.hpp"
#include "kirimaspice/util/expression_names.hpp"
#include "kirimaspice/util/string_utils.hpp"

// Only the device headers used directly here are included; the
// temperature-dependent device headers are in temperature_utils.cpp
#include "kirimaspice/devices/device.hpp"                     // Base class
#include "kirimaspice/devices/voltage_source.hpp"
#include "kirimaspice/devices/current_source.hpp"
#include "kirimaspice/devices/random_waveform.hpp"
#include "kirimaspice/devices/switch.hpp"
#include "kirimaspice/solvers/temperature_utils.hpp"
#include "kirimaspice/solvers/parallel_stamper.hpp"
#include "kirimaspice/core/constants.hpp"
#include <spdlog/spdlog.h>
#include <fmt/format.h>
#include <fmt/ranges.h>
#include <algorithm>
#include <cmath>
#include <chrono>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <numeric>
#include <ranges>
#include <set>
#include <stdexcept>
#include <utility>

#ifdef TRAPEZOIDAL
#undef TRAPEZOIDAL
#endif

// OpenMP for parallel device stamping
#ifdef _OPENMP
#include <omp.h>
#endif

namespace kirimaspice::solvers {

namespace {

// The step from t towards t_stop when the next step would be dt: dt, or the
// rest of the interval when that is shorter than dt or longer by less than
// the rounding of a sum of steps; 0 when t has reached t_stop within that
// rounding. Adding up N steps of dt rounds by at most about N^2 1.1e-16 dt,
// below 1e-5 dt for 300 000 steps, so a rest below that is the rounding of
// the steps, not a step of its own. Of more steps the last may be a short one.
constexpr Real kStepRounding = 1e-5;
// How far apart two points may lie at least, as a part of the longest step
constexpr Real kPointDistance = 2.0 * kStepRounding;

Real step_toward(Real t, Real t_stop, Real dt) {
    const Real tolerance = kStepRounding * dt;
    const Real rest = t_stop - t;
    if (rest <= tolerance) {
        return 0.0;
    }
    return (rest - dt <= tolerance) ? rest : dt;
}

// The time after a step of dt from t: t_stop itself when the step was the
// rest of the interval (step_toward), so the last point lies on t_stop.
Real advance_time(Real t, Real t_stop, Real dt) {
    return (dt == t_stop - t) ? t_stop : t + dt;
}

}  // namespace

TransientSolver::TransientSolver(const circuit::CircuitGraph& circuit,
                                 const SimulationConfig& config)
    : TransientSolver(circuit, config, default_solver_execution()) {}

TransientSolver::TransientSolver(const circuit::CircuitGraph& circuit, const SimulationConfig& config,
                           SolverExecution execution)
    : circuit_(circuit)
    , config_(config)
    , execution_(execution)
    , dc_solver_(std::make_unique<DCSolver>(circuit, config, execution)) {

    // Calculate MNA system size
    std::uint32_t num_nodes = circuit_.num_nodes() - 1;  // Exclude GND
    std::uint32_t num_branches = 0;
    std::uint32_t extra_nodes = 0;

    // One branch current variable per device to which CircuitGraph gave a
    // branch id: voltage sources, VCVS, CCVS and voltage-mode B sources.
    num_branches = static_cast<std::uint32_t>(circuit_.get_voltage_sources().size());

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

    mna_.resize(total_nodes, num_branches);


    spdlog::info("Created TransientSolver (nodes={}, branches={}, system_size={})",
                 total_nodes, num_branches, mna_.size());

    // Create linear solver backend (ENV or default)
    lin_solver_ = make_solver(execution.backend);
    residual_ = std::make_unique<KclResidual>();

    linear_stamps_ = std::make_unique<LinearStamps>(circuit_.get_devices());
    // The current of a coupling is added to those that its inductors accept
    std::vector<devices::Device*> couplings;
    for (const auto& device : circuit_.get_devices()) {
        if (!device->is_linear()) nonlinear_.push_back(device);
        if (auto* latch = dynamic_cast<devices::Thyristor*>(device.get())) thyristors_.push_back(latch);
        if (device->is_static()) continue;
        (device->type() == DeviceType::MUTUAL_INDUCTANCE ? couplings : moving_).push_back(device.get());
    }
    moving_.insert(moving_.end(), couplings.begin(), couplings.end());
}

TransientSolver::~TransientSolver() = default;

TransientResult TransientSolver::solve(Real t_start, Real t_stop, Real timestep, TransientMonitor* monitor) {
    auto start_time = std::chrono::high_resolution_clock::now();

    // After the transient, however it ends, the devices are outside one
    // again: sources take their DC values (Device::set_time)
    struct OutsideTransientOnExit {
        TransientSolver& solver;
        ~OutsideTransientOnExit() {
            solver.set_device_time(std::nullopt);
            solver.monitor_ = nullptr;
            for (auto& restore : solver.restore_elements_ | std::views::reverse) restore();
            solver.restore_elements_.clear();
        }
    } outside_on_exit{*this};
    monitor_ = monitor;
    config_.transient.end_time = t_stop;

    spdlog::info("Starting transient analysis: t=[{}, {}], dt={}", t_start, t_stop, timestep);
    auto result = begin_run(timestep, t_stop);
    if (result.status != ConvergenceStatus::SUCCESS) {
        return result;
    }

    // Step 2: Run time-stepping loop (adaptive or fixed)
    bool success = run_timestepping_loop(result, t_start);
    if (!success) {
        return result;
    }

    // Step 3: Finalize and report
    auto end_time = std::chrono::high_resolution_clock::now();
    std::chrono::duration<Real> elapsed = end_time - start_time;
    result.stats.total_time_seconds = elapsed.count();

    spdlog::info("Transient analysis complete: {} timesteps, {} iterations, {:.3f}s",
                 result.timepoints.size() - 1, result.stats.total_iterations,
                 result.stats.total_time_seconds);

    // Step 4: Fourier analysis of each signal of .FOUR, over the last period
    result.fourier_failed = !run_fourier_analyses(circuit_, config_, result);

    return result;
}

TransientResult TransientSolver::begin_run(Real& timestep, Real stop) {
    // Waveform defaults use the requested output step, before TMAX or a
    // transmission-line delay limits the numerical integration step.
    const Real source_step = config_.tran_requested ? config_.transient.initial_step : timestep;
    device_limit_ = std::numeric_limits<Real>::infinity();
    // No step longer than a device's model allows (Device::max_time_step:
    // the delay of a transmission line), as SPICE limits the step to the
    // shortest line delay
    for (const auto& device : circuit_.get_devices()) {
        device->set_transient_times(source_step, stop, config_.seed);
        const Real limit = device->max_time_step();
        if (limit > 0.0) device_limit_ = std::min(device_limit_, limit);
        if (limit > 0.0 && limit < timestep) {
            spdlog::info("The step is limited to {:g} s by {}", limit, device->name());
            timestep = limit;
        }
        if (limit > 0.0 && limit < config_.transient.max_step) {
            config_.transient.max_step = limit;
        }
    }

    fixed_step_ = timestep;
    planned_stop_ = config_.transient.end_time = stop;
    step_limit_ = most_steps();

    // Every device at the circuit temperature, 27 C unless .TEMP or
    // .OPTIONS TEMP gives another (as DCSolver::solve)
    apply_temperature_to_devices(circuit_, config_.temperature, config_.gmin);
    apply_voltage_limiting_option(circuit_, config_);
    for (const auto& device : circuit_.get_devices()) {
        device->set_transient_tolerance(config_.transient.reltol);
    }

    // Step 1: Initialize simulation (DC operating point / UIC mode / Pure DC),
    // at time 0 whatever t_start is: as in SPICE, the transient is simulated
    // from 0 and only the points from t_start on are kept
    return initialize_simulation(0.0, timestep);
}

/// That of an independent source, or null
static const devices::Waveform* source_waveform(const devices::Device& device) {
    if (const auto* voltage = dynamic_cast<const devices::VoltageSource*>(&device)) return voltage->waveform();
    if (const auto* current = dynamic_cast<const devices::CurrentSource*>(&device)) return current->waveform();
    return nullptr;
}

std::uint32_t TransientSolver::most_steps() const {
    // Without ITL5, ten times the steps that the .TRAN line asks for: corners of
    // the sources and the error of adaptive steps add some. The bounds leave a
    // coarse step its corners, and a TSTOP written by mistake a memory of some GB.
    const Real asked = fixed_step_ > 0.0 ? 10.0 * config_.transient.end_time / fixed_step_ : 0.0;
    return config_.transient.max_timesteps.value_or(static_cast<std::uint32_t>(std::clamp(asked, 1e5, 1e7)));
}

Real TransientSolver::element(const std::string& name) const {
    return constant_element(circuit_, name).present;
}

void TransientSolver::check_settings(const SimulationConfig::Transient& wanted) const {
    parser::check_transient_settings(wanted);
    const auto refuse = [](const std::string& reason) { throw std::invalid_argument(reason); };
    if (const auto most = wanted.max_timesteps.value_or(0); most > 0 && most <= point_steps_) {
        refuse(fmt::format("ITL5 must be 0 or more than the {} steps so far", point_steps_));
    }
    // The present one stays right at its own point, the last
    const bool same_stop = wanted.end_time == config_.transient.end_time;
    if (!same_stop && (!std::isfinite(wanted.end_time) || !(wanted.end_time > point_time_) || !(wanted.end_time > kept_from_))) {
        refuse(fmt::format("TSTOP must be after {:g} s", std::max(point_time_, kept_from_)));
    }
    if (wanted.end_time > planned_stop_) {
        for (const auto& device : circuit_.get_devices()) {
            if (dynamic_cast<const devices::RandomWaveform*>(source_waveform(*device))) {
                refuse(fmt::format("TSTOP must not be after {:g} s, where the random numbers of {} end", planned_stop_, device->name()));
            }
        }
    }
}

bool TransientSolver::change(const TransientChange& asked) {
    auto& now = config_.transient;
    auto wanted = asked.settings;
    check_settings(wanted);
    // Only what has a new value, and each element once
    std::vector<std::pair<ElementValue, Real>> elements;
    std::set<std::string> names;
    for (const auto& [name, value] : asked.elements) {
        auto found = constant_element(circuit_, name);
        check_element_value(found, name, value);
        if (!names.insert(util::to_lower_copy(name)).second) throw std::invalid_argument(fmt::format("{} is given twice", name));
        if (value != found.present) elements.emplace_back(std::move(found), value);
    }

    // Nothing is refused any more
    wanted.max_step = std::min(wanted.max_step, device_limit_);
    const bool lengths = wanted.initial_step != now.initial_step || wanted.max_step != now.max_step;
    const bool start = wanted.use_adaptive_timestep != now.use_adaptive_timestep || wanted.initial_step != now.initial_step;
    bool restart = lengths || start || wanted.method != now.method || !elements.empty();
    // What only adaptive steps use
    if (wanted.use_adaptive_timestep) {
        restart = restart || wanted.adaptive_order != now.adaptive_order || wanted.max_order != now.max_order ||
                  wanted.error_est != now.error_est || wanted.trtol != now.trtol || wanted.chgtol != now.chgtol ||
                  wanted.lte_reltol != now.lte_reltol || wanted.lte_abstol != now.lte_abstol;
    }
    if (lengths) fixed_step_ = std::min(wanted.initial_step, wanted.max_step);
    if (wanted.reltol != now.reltol) {
        for (const auto& device : circuit_.get_devices()) device->set_transient_tolerance(wanted.reltol);
    }
    now = wanted;
    step_limit_ = most_steps();
    pending_.any = true;
    pending_.start = pending_.start || start;
    for (const auto& [element, value] : elements) {
        restore_elements_.push_back(element.restore);
        element.set(value);
    }
    if (!elements.empty()) {
        // As for a device that jumps (follow_jumps)
        arrivals_.insert(point_time_ + kPointDistance * longest_step(fixed_step_));
        pending_.jump = true;
        linear_stamps_->forget();
    }
    // From the initial point it starts anyway, as it would with these options
    if (restart && point_steps_ > 0) restart_integration();
    return restart;
}

static bool run_fourier_analysis(const circuit::CircuitGraph& circuit, const SimulationConfig& config,
                                 const TransientResult& result, const std::string& signal_name) {
    spdlog::info("Performing Fourier analysis on signal: {}", signal_name);

    std::optional<WaveformExpression> expression;
    const auto output = waveform_signal(circuit, signal_name);
    if (const auto text = util::par_expression(signal_name)) {
        try {
            expression.emplace(*text, circuit, config.global_params, config.global_funcs);
        } catch (const std::exception& e) {
            spdlog::error("Fourier signal {}: {}", signal_name, e.what());
            return false;
        }
    } else if (!output) {
        spdlog::error("Unknown Fourier signal: {}", signal_name);
        return false;
    }
    std::vector<Real> time, signal;
    time.reserve(result.timepoints.size());
    signal.reserve(result.timepoints.size());
    for (const auto& tp : result.timepoints) {
        time.push_back(tp.time);
        signal.push_back(expression ? expression->value_at(tp, tp.time) : output->value_at(tp));
    }

    if (time.empty()) {
        spdlog::error("No transient data for Fourier signal: {}", signal_name);
        return false;
    }
    const FourierResult fourier_result = FourierAnalyzer::analyze(
        time, signal, config.fourier.fundamental_freq, signal_name,
        config.fourier.num_harmonics);
    FourierAnalyzer::print_result(fourier_result);
    return fourier_result.success;
}

bool run_fourier_analyses(const circuit::CircuitGraph& circuit, const SimulationConfig& config,
                          const TransientResult& result) {
    if (!config.fourier.enabled) return true;
    std::vector<std::string> signals = config.fourier.signals;
    if (signals.empty()) signals.push_back(config.fourier.signal);
    bool success = true;
    for (const auto& signal : signals) success = run_fourier_analysis(circuit, config, result, signal) && success;
    return success;
}

bool TransientSolver::initialize_dc_operating_point(DenseVector& solution) {
    SolverStats stats;
    ConvergenceStatus status = dc_solver_->solve(solution, stats);

    if (status != ConvergenceStatus::SUCCESS) {
        return false;
    }

    // Initialize device states with DC solution
    accept_timestep_solution(solution);

    return true;
}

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

void TransientSolver::restart_integration() {
    history_count_ = 0;
    current_order_ = 1;
    // Voltages and charges go on from their values at the event; only their
    // slopes jump there
    const auto keep_last = [](std::vector<DenseVector>& points) {
        if (points.size() > 1) points.erase(points.begin(), points.end() - 1);
    };
    keep_last(solution_history_);
    keep_last(charge_history_);
    timestep_history_.clear();
    after_event_ = true;
    at_corner_ = true;
    // A D/A bridge that the host drives to Z has one more entry
    linear_stamps_->forget();
}

Real TransientSolver::longest_step(Real timestep) const {
    return config_.transient.use_adaptive_timestep ? std::max(config_.transient.max_step, timestep) : timestep;
}

Real TransientSolver::same_instant(Real t, Real timestep) const {
    return std::max(8.0 * std::numeric_limits<Real>::epsilon() * t, std::min(config_.transient.min_step, 1e-9 * timestep));
}

Real TransientSolver::arrival_before(Real t, Real end, Real dt) const {
    const Real rounding = kStepRounding * dt;
    const auto next = arrivals_.upper_bound(t);
    return next != arrivals_.end() && *next < end - rounding ? *next : end;
}

bool TransientSolver::follow_corners(Real t, Real dt) {
    // Slopes jump at the start, where the integration starts again (a corner
    // of a source, a switch, a change by the host), and where a corner
    // arrives; lines send such a corner on. A point is worth its step when
    // the wave cut there would miss more than the tolerance: a straight line
    // from x before a bend to y after it misses bend x y / (x + y). So the
    // reflections come to an end, and points that lie close need no more.
    if (std::exchange(at_corner_, false)) {
        const Real longest = config_.transient.use_adaptive_timestep ? config_.transient.max_step : dt;
        for (const auto& device : circuit_.get_devices()) {
            for (const auto& corner : device->sent_corners()) {
                const auto next = arrivals_.lower_bound(corner.arrival);
                const Real after = next == arrivals_.end() ? longest : std::min(longest, *next - corner.arrival);
                const Real before = next == arrivals_.begin() ? longest : std::min(longest, corner.arrival - *std::prev(next));
                const Real missed = corner.bend * before * after / (before + after);
                if (missed > config_.transient.reltol * corner.amplitude + config_.transient.vntol) {
                    arrivals_.insert(next, corner.arrival);
                }
            }
        }
    }
    // A step that ends on an arrival has no rounding: what comes after it, such as the
    // other corners of a short pulse, still gets its points
    const Real same = same_instant(t, dt);
    const auto here = arrivals_.lower_bound(t - same);
    const Real passed = t + (here != arrivals_.end() && *here <= t + same ? same : kStepRounding * dt);
    while (!arrivals_.empty() && *arrivals_.begin() <= passed) {
        arrivals_.erase(arrivals_.begin());
        at_corner_ = true;
    }
    return at_corner_;
}

devices::Device::Onward TransientSolver::onward() const {
    auto most = devices::Device::Onward::SMOOTH;
    for (const auto& device : nonlinear_) most = std::max(most, device->goes_on());
    return most;
}

bool TransientSolver::follow_jumps(Real t, Real dt) {
    using Onward = devices::Device::Onward;
    const Onward next = onward();
    if (next == Onward::SMOOTH) return false;
    restart_integration();
    if (next != Onward::JUMP) return false;
    arrivals_.insert(t + kPointDistance * longest_step(dt));
    return true;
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

bool TransientSolver::retry_failed_trial(Real dt) {
    if (!monitor_) return false;
    // A retry changes only the Newton criteria. Keep this segment, the
    // trial width, the prediction and the integration history intact.
    if (!monitor_->retry(dt, circuit_.netlist_nodes(unsettled_nodes_, 3), *this)) return false;
    pending_.any = false;
    return true;
}

std::tuple<ConvergenceStatus, Real, Real, bool>
TransientSolver::solve_timestep_adaptive(DenseVector& solution,
                                        Real current_dt,
                                        std::uint32_t& iterations,
                                        std::uint32_t& rejects, bool last_attempt) {
    const auto retry = [&](ConvergenceStatus status) {
        return status == ConvergenceStatus::MAX_ITERATIONS &&
               (last_attempt || current_dt <= config_.transient.min_step) && retry_failed_trial(current_dt);
    };
    std::uint32_t reject_count = 0;

    // Retry from the exact accepted time, even at a source breakpoint.
    const Real step_start = current_time_;
    const Real first_dt = current_dt;
    Real switching_margin = kSwitchingMargin;
    ThresholdBracket threshold;

    // Every rejection shortens the step, so the loop ends at min_step
    for (;;) {
        current_time_ = step_start + current_dt;
        if (!(current_time_ > step_start)) {
            return {ConvergenceStatus::TIMESTEP_TOO_SMALL, current_dt, current_dt, false};
        }

        // Save device states before attempting this timestep
        save_device_states();

        const auto& tran = config_.transient;
        const IntegrationMethod method = tran.adaptive_order
            ? method_of_order(current_order_) : startup_method(tran.method);
        if (!tran.adaptive_order) {
            current_order_ = method == IntegrationMethod::BACKWARD_EULER ? 1u :
                             method == IntegrationMethod::GEAR3 ? 3u : 2u;
        }

        // A prediction needs two accepted endpoints in the current segment.
        // COMBINED uses just the embedded estimate until then.
        const bool predict = tran.error_est != ErrorEstimation::PHYSICAL &&
                             solution_history_.size() >= 2;
        const bool embedded = !predict || tran.error_est == ErrorEstimation::COMBINED;
        const std::uint32_t predictor_degree = error_order(method, solution_history_.size());
        const auto solve_trial = [&](DenseVector& x, Real step, IntegrationMethod formula) {
            std::uint32_t count = 0;
            const auto status = solve_timestep(x, step, count, formula);
            iterations += count;
            return status;
        };

        DenseVector reference;
        const bool double_be = method == IntegrationMethod::BACKWARD_EULER;
        if (embedded) {
            reference = solution;
            auto status = ConvergenceStatus::SUCCESS;
            if (double_be) {
                // Comparing BE with itself would report zero error forever.
                // Compare the requested full step with two disposable halves.
                const Real half = 0.5 * current_dt;
                current_time_ = step_start + half;
                status = solve_trial(reference, half, method);
                if (status == ConvergenceStatus::SUCCESS) {
                    accept_timestep_solution(reference, true);
                    current_time_ = step_start + current_dt;
                    status = solve_trial(reference, half, method);
                }
            } else {
                const auto lower = method == IntegrationMethod::GEAR3
                    ? IntegrationMethod::GEAR2 : IntegrationMethod::BACKWARD_EULER;
                status = solve_trial(reference, current_dt, lower);
            }
            restore_device_states();
            if (retry(status)) continue;  // Also when a disposable half-step failed
            if (status != ConvergenceStatus::SUCCESS)
                return {status, current_dt, current_dt, false};
        }

        DenseVector predicted;
        if (predict) predicted = extrapolate(solution_history_, current_dt, predictor_degree);
        DenseVector solution_high = embedded ? solution : predicted;
        const auto status = solve_trial(solution_high, current_dt, method);
        if (status != ConvergenceStatus::SUCCESS) {
            restore_device_states();
            if (retry(status)) continue;
            return {status, current_dt, current_dt, false};
        }

        if (const auto retry = retry_at_switching(current_dt, first_dt, switching_margin)) {
            if (*retry < current_dt) rejects++;
            current_dt = *retry;
            threshold = {};
            continue;
        }
        if (const auto retry = retry_at_threshold(current_dt, first_dt, longest_step(first_dt), threshold)) {
            rejects++;
            current_dt = *retry;
            continue;
        }

        // Every estimate limits the step
        Real new_dt = tran.max_step;
        const auto within_tolerance = [&](Real estimate, std::uint32_t order) {
            const auto [dt, ok] = adjust_timestep(current_dt, estimate, order);
            new_dt = std::min(new_dt, dt);
            return ok;
        };
        Real lte = 0.0;
        bool accept = true;
        if (embedded) {
            // A comparison with BE measures a difference of order h^2, even
            // when the accepted solution is second order. BDF3 vs BDF2 gives
            // order h^3.
            lte = estimate_lte(reference, solution_high);
            if (double_be) lte *= 2.0;  // leading error of the full step
            accept = within_tolerance(lte, method == IntegrationMethod::GEAR3 ? 2u : 1u);
        }
        bool smooth = true;
        if (predict) {
            const Real estimate = error_factor(method, predictor_degree, current_dt) *
                                  estimate_lte(predicted, solution_high);
            smooth = within_tolerance(estimate, predictor_degree);
            lte = std::max(lte, estimate);
        }
        DenseVector charges = device_charges(solution_high);
        const Real charge_lte = charge_error(charges, current_dt, method);
        smooth = within_tolerance(charge_lte, error_order(method, charge_history_.size())) && smooth;

        // The distance from the points before does not shrink with the step
        // when a node voltage jumps, and that of a charge no faster than its
        // tolerance when its current jumps. Two formulas differ however short
        // the step is while a node settles faster than it, as after the jump
        // of a supply at the start of a UIC run. At the minimum step no
        // estimate refuses the solution: what is left is min_step long.
        accept = (accept && smooth) || current_dt <= tran.min_step;

        if (accept) {
            // Accept high-order solution
            solution = solution_high;

            // Update history count for next timestep
            update_history_count();
            if (tran.adaptive_order) current_order_ = next_order(solution, current_dt);
            // Variable-step BDF2 is zero-stable up to a ratio of steps of
            // 1 + sqrt(2), BDF3 only up to about 1.6: above that ratio its
            // free solutions grow from step to step
            if ((tran.adaptive_order ? method_of_order(current_order_) : tran.method) == IntegrationMethod::GEAR3) {
                new_dt = std::min(new_dt, 1.5 * current_dt);
            }
            charge_history_.push_back(std::move(charges));
            if (charge_history_.size() > 3) charge_history_.erase(charge_history_.begin());

            spdlog::debug("Timestep ACCEPTED: dt={:.3e}, LTE={:.3e}, of charges {:.3e}, next_dt={:.3e}, order={}",
                         current_dt, lte, charge_lte, new_dt, current_order_);
            // CRITICAL FIX: Return both accepted timestep (current_dt) and next timestep (new_dt)
            // This fixes the time management bug where t was incremented by the initial
            // trial timestep instead of the actual accepted timestep after rejections
            return {ConvergenceStatus::SUCCESS, current_dt, new_dt, true};
        } else {
            // Reject and retry with smaller timestep
            restore_device_states();
            reject_count++;
            rejects++;
            current_dt = new_dt;  // shorter, and at least min_step
            threshold = {};

            spdlog::debug("Timestep REJECTED ({}): LTE={:.3e}, of charges {:.3e}, too large, retrying with dt={:.3e}",
                         reject_count, lte, charge_lte, current_dt);
        }
    }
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
        conv_config.check_residual = false;
        if (ConvergenceChecker(mna_.num_nodes).check(x_new, x_old, conv_config, nullptr)) return true;
    }

    // The next step, from the currents at x_new and the factors at hand (the
    // simplified Newton step): it is the distance to the solution
    if (!lin_solver_->solve(residual.sums(), next_step_)) return false;
    for (std::size_t i = 0; i < next_step_.size(); ++i) {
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

std::optional<Real> TransientSolver::first_switching() const {
    std::optional<Real> first;
    for (const auto& device : nonlinear_) {
        if (const auto at = device->switched_at()) first = std::min(*at, first.value_or(*at));
    }
    return first;
}

std::optional<Real> TransientSolver::retry_at_switching(Real dt, Real first_dt, Real& margin) {
    const auto at = first_switching();
    if (!at || dt <= config_.transient.min_step) return std::nullopt;
    const Real early = *at * dt;
    const bool elsewhere = early > 1e-3 * first_dt && onward() != devices::Device::Onward::JUMP;
    if (!elsewhere && history_count_ == 0) return std::nullopt;
    restore_device_states();
    spdlog::debug("A switch turns {:.3e} s into the step of {:.3e} s", early, dt);
    if (elsewhere) {
        const Real before = early * (1.0 - margin);
        margin = std::min(10.0 * margin, 0.5);
        return std::max(config_.transient.min_step, before);
    }
    restart_integration();
    return dt;
}

std::optional<Real> TransientSolver::retry_at_threshold(Real dt, Real first_dt, Real longest,
                                                       ThresholdBracket& between) {
    std::optional<Real> at;
    for (const auto& device : nonlinear_) {
        if (const auto own = device->threshold_at()) at = std::min(*own, at.value_or(*own));
    }
    const bool first_trial = !between.after;
    if (at) between.after = dt;
    else if (between.after) between.before = dt;
    else return std::nullopt;

    const Real allowed = std::max(1e-3 * first_dt, kPointDistance * longest);
    const Real between_them = *between.after - between.before;
    if (at && ((1.0 - *at) * dt <= allowed || between_them <= allowed || dt <= config_.transient.min_step)) {
        return std::nullopt;
    }
    restore_device_states();
    if (between_them <= allowed) return between.after;
    const Real line = at.value_or(0.0) * dt + 0.5 * allowed;
    const Real next = first_trial && line < dt ? line : std::midpoint(between.before, *between.after);
    spdlog::debug("A threshold lies in the step of {:.3e} s; tried again with {:.3e} s", dt, next);
    return std::max(config_.transient.min_step, next);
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
    // Update each device's state
    accept_devices(accepted_vector(solution));
    if (intermediate) return;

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
    multiplier = std::clamp(multiplier, 0.5, 2.0);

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

// ====== Initialization helper methods ======

bool TransientSolver::check_has_dynamic_devices() const {
    // A circuit is dynamic when any device stores charge or flux, as each
    // device declares (Device::is_dynamic): capacitors and inductors, but
    // also MOSFETs, diodes and transistors with their capacitances.
    for (const auto& device : circuit_.get_devices()) {
        if (device->is_dynamic()) {
            return true;
        }
    }
    return false;
}

ConvergenceStatus TransientSolver::solve_initial_point(DenseVector& solution, Real timestep) {
    std::vector<devices::Device::Checkpoint> given;
    for (const auto& device : circuit_.get_devices()) {
        if (auto restore = device->checkpoint()) given.push_back(std::move(restore));
    }
    const auto keep_given = [&] { for (const auto& restore : given) restore(); };

    // Steps too short for a charge or a flux to change. Where the initial
    // conditions contradict each other or a source, one jumps in the first
    // step: a charge with a current, a flux with a voltage, as large as the
    // step is short and gone in the next. So the steps go on until nothing
    // falls from one to the next.
    const Real instant = 1e-6 * timestep;
    constexpr int kMostSteps = 10;
    const auto& tolerance = config_.transient;
    const auto falls = [&](Real from, Real to, Real absolute) {
        return std::abs(from) > (1.0 + tolerance.reltol) * std::abs(to) + absolute;
    };
    DenseVector point = solution, before, currents;
    int step = 0;
    for (bool settled = false; !settled && step < kMostSteps;) {
        before = point;
        const DenseVector currents_before = std::move(currents);
        std::uint32_t iterations = 0;
        const auto status = solve_timestep(point, instant, iterations, IntegrationMethod::BACKWARD_EULER);
        if (status != ConvergenceStatus::SUCCESS) {
            keep_given();
            return status;
        }
        KclResidual kirchhoff(point, mna_.num_nodes, mna_.num_branches);
        for (const auto& device : circuit_.get_devices()) {
            kirchhoff.add_device(*device, [&](MNASystem& mna) {
                device->stamp_transient(mna, point, instant, IntegrationMethod::BACKWARD_EULER);
            });
        }
        currents = kirchhoff.largest_terms();
        accept_devices(accepted_vector(point));
        settled = ++step > 1;
        for (std::size_t i = 0; settled && i < mna_.num_nodes; ++i) {
            settled = !falls(currents_before[i], currents[i], tolerance.abstol) &&
                      !falls(before[i], point[i], tolerance.vntol);
        }
    }
    // Without a jump the state is the given one, to the last digit
    if (step == 2) keep_given();

    // Back along the last two steps, to time 0
    for (std::size_t i = 0; i < point.size(); ++i) {
        solution[i] = point[i] - step * (point[i] - before[i]);
    }
    return ConvergenceStatus::SUCCESS;
}

void TransientSolver::initialize_uic_mode(TransientResult& result, Real t_start,
                                          DenseVector& solution, Real timestep) {
    // UIC mode: Skip DC operating point, start from zero (for step response analysis)
    // If .IC is specified, use those initial conditions instead of zero
    spdlog::debug("UIC mode: initializing voltages and currents");

    // Initialize with zeros first
    std::fill(solution.begin(), solution.end(), 0.0);

    DenseVector initial_voltages(circuit_.num_nodes(), 0.0);

    // Apply .IC initial conditions
    if (!config_.ic.empty()) {
        spdlog::info("Applying .IC initial conditions for {} nodes", config_.ic.size());

        for (const auto& [node_name, voltage] : config_.ic) {
            try {
                NodeId node_id = circuit_.get_node_id(node_name);

                // Skip ground node (node 0)
                if (node_id == NODE_GND) {
                    spdlog::warn(".IC V({})={} ignored (ground node must be 0V)",
                                node_name, voltage);
                    continue;
                }

                // Set initial voltage in full voltage vector (includes GND)
                if (node_id < initial_voltages.size()) {
                    initial_voltages[node_id] = voltage;
                    spdlog::debug(".IC V({})={:.3f}V applied to node {}",
                                 node_name, voltage, node_id);
                }

                // Set in solution vector (excludes GND)
                // MNA system: solution[0..num_nodes-1] are node voltages (excluding GND)
                // NodeId 1 -> solution[0], NodeId 2 -> solution[1], etc.
                std::uint32_t num_nodes = circuit_.num_nodes() - 1;
                if (node_id - 1 < num_nodes) {
                    solution[node_id - 1] = voltage;
                }
            } catch (const std::exception& e) {
                spdlog::warn(".IC V({})={} failed: {}", node_name, voltage, e.what());
            }
        }
    } else {
        spdlog::debug("No .IC specified, using zero initial conditions");
    }
    circuit_.follow_probes(initial_voltages);
    for (NodeId node = 1; node < circuit_.num_nodes(); ++node) solution[node - 1] = initial_voltages[node];

    // Let devices accept initial solution, then take the IC= of capacitors
    // and inductors (SPICE: an element's IC= is used under UIC only)
    accept_devices(initial_voltages);
    for (const auto& device : circuit_.get_devices()) {
        device->apply_initial_condition();
    }

    if (solve_initial_point(solution, timestep) != ConvergenceStatus::SUCCESS) {
        spdlog::warn("UIC: the circuit has no solution at time 0 with its initial conditions; "
                     "the point at time 0 has the voltages of .IC, and 0 elsewhere");
    }
    const DenseVector node_voltages = accepted_vector(solution);
    for (const auto& device : circuit_.get_devices()) device->accept_initial_point(node_voltages);

    // Delays have been at rest until now and read their waves in straight
    // lines from point to point. A voltage that is not 0 at one enters as a
    // jump, so the first step, which brings it in, is as short as two points
    // may lie apart (arrival_before). Both its ends are corners that get a
    // point where they arrive: the edge stays that steep through every
    // reflection.
    const bool jumps = std::ranges::any_of(circuit_.get_devices(), [&](const auto& device) {
        return !device->sent_corners().empty() && std::ranges::any_of(device->nodes(), [&](NodeId node) {
            return node != NODE_GND && std::abs(node_voltages[node]) > config_.transient.vntol;
        });
    });
    if (jumps) arrivals_.insert(kPointDistance * longest_step(timestep));

    // Save initial state (t=t_start)
    result.timepoints.push_back(time_point(t_start, solution));

    if (!config_.ic.empty()) {
        spdlog::debug("Initial conditions (t={}) set from .IC directive", t_start);
    } else {
        spdlog::debug("Initial conditions (t={}) set to zero (UIC mode)", t_start);
    }
}

TimePoint TransientSolver::time_point(Real t, const DenseVector& solution) const {
    const auto branches = solution.begin() + static_cast<std::ptrdiff_t>(mna_.num_nodes);
    return {t, DenseVector(solution.begin(), branches),
            DenseVector(branches, branches + static_cast<std::ptrdiff_t>(mna_.num_branches)),
            circuit_.device_values(solution)};
}

bool TransientSolver::initialize_dc_mode(TransientResult& result, Real t_start,
                                         DenseVector& solution) {
    // Standard mode: Solve DC operating point for initial conditions
    // (Inductors treated as short circuits, capacitors as open circuits)
    spdlog::debug("Solving the DC operating point for the initial conditions");

    // Without UIC, .IC values hold their nodes during this operating point
    // and are released for the transient (SPICE's transient operating point)
    if (!config_.ic.empty()) {
        spdlog::info("Holding {} node(s) at their .IC values for the operating point",
                     config_.ic.size());
        dc_solver_->hold_node_voltages(config_.ic);
    }

    SolverStats dc_stats;
    ConvergenceStatus dc_status = dc_solver_->solve(solution, dc_stats);
    dc_solver_->hold_node_voltages({});

    if (dc_status != ConvergenceStatus::SUCCESS) {
        spdlog::error("Failed to solve DC operating point for initial conditions");
        result.stats.unsettled_rows = std::move(dc_stats.unsettled_rows);
        result.status = dc_status;
        return false;
    }

    result.stats.total_iterations += dc_stats.total_iterations;

    const DenseVector node_voltages = accepted_vector(solution);

    // Initialize device states with DC solution (Device::accept_operating_point)
    for (const auto& device : circuit_.get_devices()) {
        if (device->type() != DeviceType::MUTUAL_INDUCTANCE) {
            device->accept_operating_point(node_voltages);
        }
    }
    for (const auto& device : circuit_.get_devices()) {
        if (device->type() == DeviceType::MUTUAL_INDUCTANCE) {
            device->accept_operating_point(node_voltages);
        }
    }

    // Save initial state (t=t_start) with DC operating point
    result.timepoints.push_back(time_point(t_start, solution));

    spdlog::debug("Initial conditions (t={}) set from DC operating point", t_start);
    return true;
}

void TransientSolver::tell_monitor(const TransientResult& result, std::uint32_t steps) {
    if (!monitor_) return;
    const auto& point = result.timepoints.back();
    point_time_ = point.time;
    point_steps_ = steps;
    monitor_->accepted(point, point.time >= kept_from_, *this);
}

void TransientSolver::set_device_time(std::optional<Real> time) {
    for (auto* device : moving_) {
        device->set_time(time);
    }
}

TransientResult TransientSolver::initialize_simulation(Real t_start, Real timestep) {
    TransientResult result;
    result.status = ConvergenceStatus::SUCCESS;
    result.stats = SolverStats{};

    // A new run has no previous step, including when the same solver is reused.
    linear_stamps_->forget();
    after_event_ = false;
    at_corner_ = true;
    arrivals_.clear();
    after_jump_.reset();
    pending_ = {};
    current_order_ = 1;
    history_count_ = 0;
    timestep_history_.clear();
    solution_history_.clear();
    charge_history_.clear();
    for (const auto& device : circuit_.get_devices()) {
        device->reset_state();
    }

    // The operating point that starts a transient is the circuit at time 0,
    // also after an earlier transient on the same devices (.TEMP)
    current_time_ = 0.0;
    set_device_time(0.0);

    DenseVector solution;
    solution.resize(mna_.size());

    // Without a device that stores charge or flux, no initial condition
    // outlasts time 0, so UIC starts from the operating point too
    if (config_.transient.use_initial_conditions && check_has_dynamic_devices()) {
        initialize_uic_mode(result, t_start, solution, timestep);
    } else {
        initialize_dc_mode(result, t_start, solution);  // sets the status when it fails
    }
    return result;
}

// ============================================================================
// Timestepping loop methods
// ============================================================================

void TransientSolver::run_adaptive_timestepping(TransientResult& result, DenseVector& solution,
                                                Real& t, const SegmentEnd& segment, Real& dt, std::uint32_t& step_count) {
    while (!pending_.any && !segment_finished(t, segment, dt)) {
        // Check ITL5 limit (max timesteps)
        if (step_limit_ > 0 && step_count >= step_limit_) {
            spdlog::error("transient step {} at t={} s: ITL5 limit of {} steps reached", std::uint64_t{step_count} + 1, t,
                          step_limit_);
            result.status = ConvergenceStatus::MAX_ITERATIONS;
            return;
        }

        const Real end = arrival_before(t, segment.time, dt);
        Real dt_attempt = step_toward(t, end, dt);
        if (dt_attempt == 0.0) dt_attempt = end - t;  // a segment as short as that
        std::uint32_t attempt = 0;

        while (true) {
            // The adaptive loop sets the source time for each trial.
            current_time_ = t;

            spdlog::trace("Timestep {} (attempt {}): t={}, dt_attempt={}",
                          step_count + 1, attempt + 1, t, dt_attempt);

            // Adaptive timestep control with LTE estimation
            std::uint32_t iter_count = 0;
            const bool last_attempt = attempt >= 10;
            auto [status, accepted_dt, next_dt, accepted] =
                solve_timestep_adaptive(solution, dt_attempt, iter_count,
                                        result.stats.timestep_rejects, last_attempt);

            result.stats.total_iterations += iter_count;

            if (status != ConvergenceStatus::SUCCESS) {
                // NR failed: try a smaller timestep before bailing out
                if (status == ConvergenceStatus::TIMESTEP_TOO_SMALL ||
                    accepted_dt <= config_.transient.min_step || last_attempt) {
                    spdlog::error("Timestep {} failed (t={}, dt={:.3e}) after {} attempts: status={}{}",
                                 step_count + 1, t, dt_attempt, attempt + 1, static_cast<int>(status),
                                 describe_unsettled_nodes(solution, accepted_dt));
                    if (status == ConvergenceStatus::MAX_ITERATIONS) {
                        result.stats.unsettled_rows = unsettled_nodes_;
                        result.failed_step.emplace(t, accepted_dt);
                    }
                    result.status = status;
                    return;
                }

                // A Newton failure can follow one or more LTE retries.
                // Halve the failing trial, not the original proposal.
                dt_attempt = std::max(config_.transient.min_step, accepted_dt * 0.5);
                attempt++;
                continue;
            }

            if (accepted) {
                // Timestep accepted
                t = advance_time(t, end, accepted_dt);

                // Accept solution (already updated in solve_timestep_adaptive)
                accept_timestep_solution(solution);
                if (!follow_corners(t, accepted_dt)) step_count++;

                // Update timestep history for variable-timestep BDF
                if (timestep_history_.size() >= 3) {
                    timestep_history_.erase(timestep_history_.begin());
                }
                timestep_history_.push_back(accepted_dt);
                spdlog::trace("Timestep history updated: size={}, last={:.3e}",
                             timestep_history_.size(), accepted_dt);

                // Save timepoint
                result.timepoints.push_back(time_point(t, solution));

                // Update timestep for next iteration
                const Real tried_dt = dt;
                dt = std::max(next_dt, std::exchange(after_jump_, std::nullopt).value_or(0.0));
                if (follow_jumps(t, accepted_dt)) after_jump_ = std::max(tried_dt, dt);

                if (step_count % 100 == 0) {
                    spdlog::debug("Completed {} timesteps (t={}, rejects={})",
                                 step_count, t, result.stats.timestep_rejects);
                }
                tell_monitor(result, step_count);
                break; // exit attempt loop
            } else {
                // Rejected based on LTE: continue with updated dt_attempt (=next_dt)
                dt_attempt = std::max(config_.transient.min_step, next_dt);
                attempt++;
            }
        }
    }
}

bool TransientSolver::fixed_segment_finished(Real time, Real segment_end, Real dt) {
    return step_toward(time, segment_end, dt) == 0.0;
}

// Whether only the rounding of the steps is left of a segment. Its steps are no longer
// than the segment itself, so that one far shorter than dt, between the corners of a
// short pulse, is not taken for such a rounding, but gets its step.
bool TransientSolver::segment_finished(Real time, const SegmentEnd& segment, Real dt) {
    return fixed_segment_finished(time, segment.time, std::min(dt, segment.length));
}

void TransientSolver::run_fixed_timestepping(TransientResult& result, DenseVector& solution,
                                             Real& t, const SegmentEnd& segment, Real dt, std::uint32_t& step_count) {
    while (!pending_.any && !segment_finished(t, segment, dt)) {
        const Real end = arrival_before(t, segment.time, dt);
        fixed_step(result, solution, t, end, dt, step_count, end);
        if (result.status != ConvergenceStatus::SUCCESS) return;
        tell_monitor(result, step_count);
    }
}

void TransientSolver::fixed_step(TransientResult& result, DenseVector& solution, Real& t,
                                 Real t_stop, Real dt, std::uint32_t& step_count, Real limit, std::string* failure) {
    auto fail = [&](ConvergenceStatus status, std::string message) {
        result.status = status;
        spdlog::error("{}", message);
        if (failure) *failure = std::move(message);
    };
    const auto step_number = static_cast<std::uint64_t>(step_count) + 1;
    if (step_limit_ > 0 && step_count >= step_limit_) {
        fail(ConvergenceStatus::MAX_ITERATIONS,
             fmt::format("transient step {} at t={} s: ITL5 limit of {} steps reached",
                         step_number, t, step_limit_));
        return;
    }

    // Back onto the grid of dt after a breakpoint between two of its points
    Real dt_grid = dt;
    const Real next_grid = (std::floor(t / dt + 1e-6) + 1.0) * dt;
    // and before the rounding of many steps has put t so far behind its point of
    // the grid that this point itself would be the next one
    if (next_grid - t < dt * (1.0 - 1e-9) || next_grid - t > dt * (1.0 + 5e-7)) {
        dt_grid = next_grid - t;
    }
    Real dt_attempt = step_toward(t, t_stop, dt_grid);
    // An externally inserted point can be within the rounding tolerance
    // of a breakpoint. The short remainder still ends at that breakpoint.
    if (dt_attempt == 0.0) dt_attempt = t_stop - t;
    const Real first_dt = dt_attempt;
    Real switching_margin = kSwitchingMargin;
    ThresholdBracket threshold;
    // A caller's limit can cut a natural step. Preserve the original dt
    // exactly when the limit already lands on that step's rounded endpoint.
    const Real natural_end = advance_time(t, t_stop, dt_attempt);
    // Accumulating the analog steps and multiplying host ticks can round
    // differently. Use the same allowance as the segment grid, and only
    // extend a step to a limit inside the current segment.
    if (natural_end > limit ||
        (natural_end < limit && limit < t_stop && fixed_segment_finished(natural_end, limit, dt_attempt))) {
        t_stop = limit;
        dt_attempt = limit - t;
    }
    std::uint32_t attempt = 0;
    ConvergenceStatus status = ConvergenceStatus::SUCCESS;
    std::uint32_t iter_count = 0;
    bool tried_backwards = false;  // try a lower-order fallback before shrinking dt
    bool from_last_point = solution_history_.size() < 2;  // where the iterations start

    while (true) {
        if (!(advance_time(t, t_stop, dt_attempt) > t)) {
            fail(ConvergenceStatus::TIMESTEP_TOO_SMALL,
                 fmt::format("transient step {} at t={} s: timestep {} s is too small to advance",
                             step_number, t, dt_attempt));
            return;
        }
        // Set current time for this timestep (solving for t + dt_attempt)
        current_time_ = advance_time(t, t_stop, dt_attempt);

        spdlog::trace("Timestep {} (attempt {}): t={}, dt_attempt={}",
                      step_count + 1, attempt + 1, t, dt_attempt);

        // Save device states before attempting this timestep
        save_device_states();

        const IntegrationMethod method = tried_backwards ? IntegrationMethod::BACKWARD_EULER
                                                        : startup_method(config_.transient.method);

        // Solve for this timestep. The iterations start on the parabola through
        // the last three points, after a failure at the last point
        DenseVector next = from_last_point ? solution : extrapolate(solution_history_, dt_attempt, 2);
        status = solve_timestep(next, dt_attempt, iter_count, method);
        result.stats.total_iterations += iter_count;

        if (status == ConvergenceStatus::SUCCESS) {
            auto retry = retry_at_switching(dt_attempt, first_dt, switching_margin);
            if (retry) threshold = {};
            else retry = retry_at_threshold(dt_attempt, first_dt, dt, threshold);
            if (!retry) {  // accept
                solution = std::move(next);
                break;
            }
            dt_attempt = *retry;
            tried_backwards = false;
            continue;
        }

        // Retry with fallback or smaller timestep if allowed
        restore_device_states();

        // First, try a lower-order BACKWARD_EULER solve at the same dt before shrinking
        if (!tried_backwards && method != IntegrationMethod::BACKWARD_EULER) {
            tried_backwards = true;
            from_last_point = true;
            continue;
        }

        if (dt_attempt <= config_.transient.min_step || attempt >= 15) {
            if (status == ConvergenceStatus::MAX_ITERATIONS && retry_failed_trial(dt_attempt)) continue;
            std::string cause;
            if (status == ConvergenceStatus::SINGULAR_MATRIX) {
                cause = "matrix factorization failed: " + factorization_failure(circuit_, *lin_solver_);
            } else if (status == ConvergenceStatus::NUMERICAL_ERROR) {
                cause = "numerical error in linear solve: " + lin_solver_->last_error();
            } else {
                result.stats.unsettled_rows = unsettled_nodes_;
                result.failed_step.emplace(t, dt_attempt);
                cause = fmt::format("Newton iteration limit (ITL4={}) reached{}", config_.transient.max_iterations,
                                    describe_unsettled_nodes(solution, dt_attempt));
            }
            fail(status, fmt::format("transient step {} from t={} s with dt={} s: {}",
                                     step_number, t, dt_attempt, cause));
            return;
        }

        from_last_point = true;
        dt_attempt = std::max(config_.transient.min_step, dt_attempt * 0.5);
        attempt++;
        threshold = {};
        tried_backwards = false; // reset fallback for new smaller dt
    }

    // Accept solution and update device histories
    accept_timestep_solution(solution);

    // Maintain timestep history for variable-step BDF support
    if (timestep_history_.size() >= 3) {
        timestep_history_.erase(timestep_history_.begin());
    }
    timestep_history_.push_back(dt_attempt);

    // Advance time
    t = advance_time(t, t_stop, dt_attempt);
    if (!follow_corners(t, dt)) step_count++;

    // Save timepoint
    result.timepoints.push_back(time_point(t, solution));

    // Track accepted step count for LTE warm-up/order control
    update_history_count();
    follow_jumps(t, dt);

    if (step_count % 100 == 0) {
        spdlog::debug("Completed {} timesteps (t={})", step_count, t);
    }
}

std::vector<TransientSolver::SegmentEnd> TransientSolver::segment_ends(
        Real t_first, Real t_stop, Real timestep) const {
    // The breakpoints of the sources, where the integration starts again.
    // Every period of a source takes a step at least, so ITL5 ends the run
    // before it can pass more periods than it allows steps: a TSTOP far
    // beyond them takes no memory.
    const std::size_t periods = step_limit_ > 0 ? std::size_t{step_limit_} + 1 : std::numeric_limits<std::size_t>::max();
    std::vector<Real> breakpoints;
    for (const auto& device : circuit_.get_devices()) {
        if (const auto* waveform = source_waveform(*device)) waveform->breakpoints(t_stop, periods, breakpoints);
    }
    std::sort(breakpoints.begin(), breakpoints.end());

    // The ends of the parts: the breakpoints, t_first and t_stop. Each
    // breakpoint within the rounding of the steps (step_toward) of t_stop or
    // t_first is taken by them, so that the points on t_first and t_stop are
    // kept. Breakpoints that only the rounding of their own times, or less
    // than the least step, tells apart are one, for which the first stands, or
    // the start of the run; others stay, however short the part between them (segment_finished).
    // An end is a restart when a breakpoint is among those it stands for.
    const Real unreachable = kStepRounding * longest_step(timestep);
    const bool has_first = t_first > 0.0 && t_first < t_stop;
    bool first_restarts = false;
    std::vector<SegmentEnd> segment_ends;
    for (const Real b : breakpoints) {
        if (t_stop - b <= unreachable) {
            continue;
        }
        if (has_first && std::abs(b - t_first) <= unreachable) {
            first_restarts = true;
            continue;
        }
        const Real same = same_instant(b, timestep);
        if (segment_ends.empty() && b <= same) {
            segment_ends.push_back({0.0, true});
        } else if (segment_ends.empty() || b - segment_ends.back().time > same) {
            segment_ends.push_back({b, true});
        }
    }
    if (has_first) {
        segment_ends.push_back({t_first, first_restarts});
    }
    segment_ends.push_back({t_stop, false});
    std::stable_sort(segment_ends.begin(), segment_ends.end(),
                     [](const SegmentEnd& a, const SegmentEnd& b) { return a.time < b.time; });
    Real begin = 0.0;
    for (auto& end : segment_ends) end.length = end.time - std::exchange(begin, end.time);
    return segment_ends;
}

bool TransientSolver::run_timestepping_loop(TransientResult& result, Real t_start) {
    // Get solution from initial timepoint (time 0)
    DenseVector solution(result.timepoints[0].node_voltages.size() +
                        result.timepoints[0].branch_currents.size());
    for (std::size_t i = 0; i < result.timepoints[0].node_voltages.size(); ++i) {
        solution[i] = result.timepoints[0].node_voltages[i];
    }
    for (std::size_t i = 0; i < result.timepoints[0].branch_currents.size(); ++i) {
        solution[result.timepoints[0].node_voltages.size() + i] =
            result.timepoints[0].branch_currents[i];
    }

    // Time-stepping loop initialization: from 0 to t_start, whose points are
    // dropped, and on to t_stop. Each part ends on its end (step_toward), so
    // a point lies on t_start and on every breakpoint of a source: the
    // corners of PULSE and PWL and the delays of SIN and EXP
    // (Waveform::breakpoints), where a fixed step would cut a corner or
    // step over a pulse.
    Real t = 0.0;
    current_time_ = 0.0;
    std::uint32_t step_count = 0;
    const Real t_first = std::min(std::max(t_start, 0.0), config_.transient.end_time);
    kept_from_ = t_first;
    const auto& tran = config_.transient;
    const auto first_step = [&] {
        return tran.use_adaptive_timestep ? std::min(tran.initial_step, tran.max_step) : fixed_step_;
    };
    Real dt = first_step();

    spdlog::info("Time-stepping: {} (dt={})",
                 tran.use_adaptive_timestep ? "adaptive" : "fixed", dt);

    std::vector<SegmentEnd> ends = segment_ends(t_first, tran.end_time, fixed_step_);
    // What the monitor has changed at the present point
    const auto take_up_changes = [&] {
        if (!pending_.any) return;
        const Real before = dt;
        if (pending_.start || !tran.use_adaptive_timestep) dt = first_step();
        else dt = std::min(dt, tran.max_step);
        if (pending_.jump && tran.use_adaptive_timestep) after_jump_ = dt;
        pending_ = {};
        ends = segment_ends(t_first, tran.end_time, fixed_step_);
        std::erase_if(ends, [&](const SegmentEnd& end) { return end.time <= t; });
        spdlog::info("Changed at t={}: {} steps (dt={}, before {})", t, tran.use_adaptive_timestep ? "adaptive" : "fixed", dt, before);
    };
    tell_monitor(result, step_count);
    take_up_changes();

    while (!ends.empty()) {
        const SegmentEnd end = ends.front();
        if (tran.use_adaptive_timestep) {
            run_adaptive_timestepping(result, solution, t, end, dt, step_count);
        } else {
            run_fixed_timestepping(result, solution, t, end, dt, step_count);
        }
        if (result.status != ConvergenceStatus::SUCCESS) {
            return false;
        }
        if (segment_finished(t, end, dt)) {
            // Neither step ratios nor the extrapolator may span a source corner.
            if (end.restart) restart_integration();
            ends.erase(ends.begin());
        }
        take_up_changes();
    }

    if (t_first > 0.0) {
        std::erase_if(result.timepoints,
                      [this](const TimePoint& tp) { return tp.time < kept_from_; });
    }
    return true;
}

// Transient temperature sweep implementation
ConvergenceStatus TransientSolver::solve_temp_sweep(Real t_start, Real t_stop, Real timestep,
                                                      TransientTemperatureSweepResult& result) {
    using namespace std::chrono;
    auto start_time = high_resolution_clock::now();

    // Preserve original temperature to restore after sweep
    const Real original_temp = config_.temperature;

    spdlog::info("Starting Transient Temperature Sweep: {} temperature points, t=[{}, {}], dt={}",
                config_.temp_sweep.temperatures.size(), t_start, t_stop, timestep);

    // Save original temperature to restore after sweep
    const Real original_temperature = config_.temperature;

    // Initialize result
    result.points.clear();
    result.status = ConvergenceStatus::SUCCESS;

    // Temperature sweep loop
    for (std::size_t i = 0; i < config_.temp_sweep.temperatures.size(); ++i) {
        Real temp = config_.temp_sweep.temperatures[i];

        // Create a new configuration with the current temperature
        SimulationConfig temp_config = config_;
        temp_config.temperature = temp;
        // Values of the netlist that read TEMPER are other ones there
        const auto netlist = config_.read_at_temperature ? config_.read_at_temperature(temp) : NetlistReading{};

        spdlog::debug("Temperature Sweep: Point {}/{} T={:.2f}K ({:.2f}°C)",
                     i + 1, config_.temp_sweep.temperatures.size(),
                     temp, temp - 273.15);

        // Create a new TransientSolver for this temperature
        // (This ensures clean state for each temperature point)
        TransientSolver temp_solver(netlist.circuit ? *netlist.circuit : circuit_, temp_config, execution_);

        // Run transient analysis at this temperature
        TransientResult tran_result = temp_solver.solve(t_start, t_stop, timestep);

        // Store results
        TransientTemperatureSweepPoint point;
        point.temperature = temp;
        point.result = std::move(tran_result);

        result.points.push_back(std::move(point));

        // Check convergence
        if (tran_result.status != ConvergenceStatus::SUCCESS) {
            spdlog::warn("Temperature Sweep: Transient analysis failed at T={:.2f}K ({:.2f}°C)",
                        temp, temp - 273.15);
            result.status = tran_result.status;
            // Continue to next temperature (don't fail entire sweep)
        }

        spdlog::debug("Temperature Sweep: Point {}/{} T={:.2f}K completed",
                     i + 1, config_.temp_sweep.temperatures.size(), temp);
    }

    // Restore original temperature to avoid polluting subsequent analyses
    apply_temperature_to_devices(circuit_, original_temperature);
    spdlog::debug("Temperature Sweep: Restored original temperature {:.2f}K ({:.2f}°C)",
                 original_temperature, original_temperature - 273.15);

    auto end_time = high_resolution_clock::now();
    std::chrono::duration<Real> elapsed = end_time - start_time;

    spdlog::info("Transient Temperature Sweep completed: {} points ({:.3f} ms)",
                result.points.size(), elapsed.count() * 1000.0);

    // Restore device temperatures to original value to avoid contaminating subsequent analyses
    apply_temperature_to_devices(circuit_, original_temp);

    return result.all_converged() ? ConvergenceStatus::SUCCESS : result.status;
}

} // namespace kirimaspice::solvers

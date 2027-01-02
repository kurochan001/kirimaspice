// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/solvers/transient_solver.hpp
#pragma once

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/core/types.hpp"
#include "kirimaspice/core/matrix_types.hpp"
#include "kirimaspice/solvers/convergence_checker.hpp"
#include "kirimaspice/solvers/isparse_solver.hpp"
#include "kirimaspice/solvers/solver_factory.hpp"
#include "kirimaspice/solvers/thread_local_mna.hpp"
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace kirimaspice::devices {
class Thyristor;
}

namespace kirimaspice::solvers {

// Forward declaration
class DCSolver;
class KclResidual;
class LinearStamps;
class TransientSolver;

/// Time point result
struct TimePoint {
    Real time;
    DenseVector node_voltages;
    DenseVector branch_currents;
    DenseVector device_values{};  ///< Those that the outputs name (CircuitGraph::device_values)
};

/// Follows a transient point by point, for a program that shows or controls it
/// while it runs. The solver waits for each call and keeps its state meanwhile,
/// so a run has the same points with and without a monitor.
class TransientMonitor {
public:
    virtual ~TransientMonitor() = default;

    /// The initial point, and then the point of each accepted step.
    /// @param kept Whether the results have the point: not before TSTART
    /// @param solver Takes new settings for the rest of the run (TransientSolver::change)
    /// @throws RunStopped to end the run here
    virtual void accepted(const TimePoint& point, bool kept, TransientSolver& solver) = 0;

    /// A failed Newton trial after rollback and automatic retries. Only
    /// Newton limits and tolerances may change here. Return true to repeat
    /// the very same trial, false to report the original failure.
    virtual bool retry(Real, const std::vector<std::string>&, TransientSolver&) { return false; }
};

/// New settings for the rest of a transient (TransientSolver::change)
struct TransientChange {
    /// All of them, as TransientSolver::settings gives them but for the new ones.
    /// Those that can change: the method and the orders, TSTEP, TMAX, TSTOP and
    /// ADAPTIVE_STEP, the estimate of the error and its tolerances, RELTOL,
    /// ABSTOL, VNTOL, ITL4 and ITL5
    SimulationConfig::Transient settings;
    /// Elements and their new values (ElementValue)
    std::vector<std::pair<std::string, Real>> elements{};
};

/// Thrown by a TransientMonitor. No std::exception: nothing has failed, and no
/// handler of errors on the way may take it for one.
struct RunStopped {};

/// Transient analysis results
struct TransientResult {
    std::vector<TimePoint> timepoints;
    SolverStats stats;
    ConvergenceStatus status;
    bool fourier_failed = false;  ///< A .FOUR signal failed after the transient succeeded.
    /// Last accepted time and width of the failed trial, absent for the initial bias.
    std::optional<std::pair<Real, Real>> failed_step{};
    std::optional<Real> fixed_step{};  ///< Of a transient without adaptive steps [s]
    /// Times, in ascending order, at which a transient with fixed steps has a
    /// point of its own for a corner of a source, also one that arrives over a
    /// line, or for the jump of a switch
    std::vector<Real> corners{};
};

/// The Fourier analysis of each signal of .FOUR over the last period of a
/// transient, printed; without .FOUR nothing. TransientSolver::solve does it.
/// @return false when one of them failed
bool run_fourier_analyses(const circuit::CircuitGraph& circuit, const SimulationConfig& config,
                          const TransientResult& result);

/// Transient temperature sweep point
/// Result of transient analysis at a specific temperature
struct TransientTemperatureSweepPoint {
    Real temperature;              ///< Temperature [K]
    TransientResult result;        ///< Transient analysis result at this temperature
};

/// Transient temperature sweep result
/// Collection of transient results at multiple temperatures
struct TransientTemperatureSweepResult {
    std::vector<TransientTemperatureSweepPoint> points;  ///< Results at each temperature
    ConvergenceStatus status = ConvergenceStatus::NUMERICAL_ERROR;

    /// Check if all temperature points converged successfully
    bool all_converged() const {
        return sweep_converged(status, points, [](const auto& point) { return point.result.status; });
    }
};

/// Transient solver using backward Euler integration
class TransientSolver {
public:
    explicit TransientSolver(const circuit::CircuitGraph& circuit,
                            const SimulationConfig& config = SimulationConfig{});
    TransientSolver(const circuit::CircuitGraph& circuit, const SimulationConfig& config,
                    SolverExecution execution);
    ~TransientSolver();

    // Explicit copy/move semantics
    // Non-copyable due to unique_ptr and reference members
    TransientSolver(const TransientSolver&) = delete;
    TransientSolver& operator=(const TransientSolver&) = delete;

    // Move-constructible; the reference members cannot be assigned anew
    TransientSolver(TransientSolver&&) noexcept = default;
    TransientSolver& operator=(TransientSolver&&) = delete;

    /// Run transient analysis from t_start to t_stop
    TransientResult solve(Real t_start, Real t_stop, Real timestep, TransientMonitor* monitor = nullptr);

    /// Run transient temperature sweep
    /// @param t_start Start time [s]
    /// @param t_stop Stop time [s]
    /// @param timestep Time step [s]
    /// @param result Output: temperature sweep result
    /// @return Overall convergence status
    ConvergenceStatus solve_temp_sweep(Real t_start, Real t_stop, Real timestep,
                                       TransientTemperatureSweepResult& result);

    /// The settings of the run in progress. TMAX is no longer than the devices
    /// allow, and TSTOP is that of the run
    const SimulationConfig::Transient& settings() const { return config_.transient; }

    /// The present value of an element that change() can set
    /// @throws std::invalid_argument when there is none of this name, or it is no
    /// such element: a source without a waveform or a resistor (ElementValue)
    Real element(const std::string& name) const;

    /// Changes settings of the run in progress at the point just accepted; only
    /// from TransientMonitor::accepted. All of it applies, or none. The run
    /// goes on from the solution there, and ends with the values that the
    /// elements had before it.
    /// @return whether the integration starts again there, as after a corner of a
    /// source: it does when the change concerns the formula or the steps in use, or
    /// an element. A value equal to the present one changes nothing.
    /// @throws std::invalid_argument with the reason, and nothing has changed
    bool change(const TransientChange& asked);

    /// Get current MNA system
    const MNASystem& get_mna_system() const { return mna_; }

private:
    friend class TransientSession;
    friend class PeriodicSolver;
    // Installed only for an evaluation of the one-period map. Runs after
    // reset, with temperature and source times set, before the first step.
    std::function<void(DenseVector&)> initialize_period_;
    /// The end of a part of the run between two breakpoints, whether the integration
    /// starts again there, and how long the part is
    struct SegmentEnd { Real time; bool restart; Real length = 0.0; };
    std::vector<SegmentEnd> segment_ends(Real first, Real stop, Real dt) const;
    TransientResult begin_run(Real& timestep, Real stop);
    static bool fixed_segment_finished(Real time, Real segment_end, Real dt);
    static bool segment_finished(Real time, const SegmentEnd& segment, Real dt);
    void fixed_step(TransientResult& result, DenseVector& solution, Real& time, Real segment_end,
                    Real dt, std::uint32_t& step_count, Real limit, std::string* failure = nullptr);
    const circuit::CircuitGraph& circuit_;
    SimulationConfig config_;
    SolverExecution execution_;
    std::vector<devices::Thyristor*> thyristors_;
    MNASystem mna_;
    std::unique_ptr<ISparseLinearSolver> lin_solver_;
    std::unique_ptr<KclResidual> residual_;  ///< Of check_convergence
    DenseVector next_step_;                  ///< Of check_convergence
    std::unique_ptr<DCSolver> dc_solver_;

    std::unique_ptr<LinearStamps> linear_stamps_;  ///< Of the linear devices, the first entries of mna_
    std::vector<std::shared_ptr<devices::Device>> nonlinear_;  ///< The other devices
    std::vector<devices::Device*> moving_;  ///< All devices that are not static, couplings last
    bool factors_hold_ = false;             ///< lin_solver_ has the factors of mna_, which stays the same

    // Unified thread-local MNA manager for parallel device stamping
    ThreadLocalMNAManager thread_local_mna_mgr_;  ///< Thread-local MNA systems (reused across timesteps)

    // Adaptive order control state
    std::uint32_t current_order_ = 1;  ///< Current integration order (1=BDF1, 2=BDF2, 3=BDF3)
    std::uint32_t history_count_ = 0;  ///< Number of accumulated history steps
    std::uint32_t step_limit_ = 0;     ///< Most accepted steps of this run (ITL5); 0: no limit

    bool after_event_ = false;  ///< First step after a breakpoint or host drive change

    // The corners of the waves of transmission lines and other delays (Device::sent_corners)
    /// When corners arrive at the ends of lines, after the present time; at
    /// first the end of a jump at time 0 (initialize_uic_mode); also the end of
    /// a jump that follows the present point (follow_jumps)
    std::set<Real> arrivals_;
    bool at_corner_ = true;    ///< The present point is one where slopes jump
    /// The longest step of a run whose fixed steps are timestep
    Real longest_step(Real timestep) const;

    /// How far apart two times about t may lie that are the same instant: the
    /// rounding of a sum, or less than the least step
    Real same_instant(Real t, Real timestep) const;
    /// The end of a step from t towards end: end, or an arrival before it
    Real arrival_before(Real t, Real end, Real dt) const;
    /// After a step of at most dt to t: follow the corners that the lines sent
    /// out at its start. True where one arrives at t: such a point is one more
    /// than the steps that ITL5 counts
    bool follow_corners(Real t, Real dt);

    /// How the devices go on from the last accepted point (Device::goes_on): a
    /// jump when one of them jumps, and else a corner when one has a corner
    devices::Device::Onward onward() const;
    /// Where a device goes on differently from the point just accepted
    /// (Device::goes_on), the integration starts again. Before a jump the next
    /// step is made as short as two points may lie apart; true then.
    bool follow_jumps(Real t, Real dt);

    // Variable-timestep BDF support
    std::vector<Real> timestep_history_;  ///< History of last 3 timesteps for BDF coefficient computation

    // Solution history for predictor-corrector error estimation
    std::vector<DenseVector> solution_history_;  ///< History of last 3 solutions for extrapolation
    std::vector<DenseVector> charge_history_;    ///< device_charges at the same points (adaptive steps)

    TransientMonitor* monitor_ = nullptr;  ///< Of the run in progress
    Real kept_from_ = 0.0;                 ///< Its results hold the points from here on
    /// Hand the point just accepted to the monitor, once the solver is ready for the next step
    void tell_monitor(const TransientResult& result, std::uint32_t steps);

    // Changes of the run in progress (change)
    struct Pending {
        bool any = false;    ///< the loop of the run has to take up new settings
        bool start = false;  ///< with the step that a run starts with
        bool jump = false;   ///< an element has a new value: the next point follows at once
    } pending_;
    Real point_time_ = 0.0;                ///< Of the point that the monitor has
    std::uint32_t point_steps_ = 0;        ///< The steps up to it that ITL5 counts
    Real fixed_step_ = 0.0;                ///< Of fixed steps, no longer than the devices allow
    Real device_limit_ = 0.0;              ///< The longest step that they allow
    Real planned_stop_ = 0.0;              ///< The TSTOP that the sources know
    std::optional<Real> after_jump_;       ///< The adaptive step to go on with after a jump
    std::vector<std::function<void()>> restore_elements_;  ///< Put back what change() has set
    /// The most steps of a run (ITL5)
    std::uint32_t most_steps() const;
    /// Why these settings cannot be those of the rest of the run
    /// @throws std::invalid_argument
    void check_settings(const SimulationConfig::Transient& wanted) const;

    // Current simulation time (for time-varying sources)
    Real current_time_ = 0.0;  ///< Current simulation time in transient analysis

    /// How the devices were stamped for the Newton iteration in progress
    /// (stamp_devices_transient), so that check_convergence stamps them the
    /// same way at the new solution
    IntegrationStep stamped_step_;

    /// The nodes whose voltage still moved by more than the tolerance in the
    /// last iteration of a solve that reached ITL4, the largest change first;
    /// empty after any other solve
    std::vector<std::uint32_t> unsettled_nodes_;

    /// Initialize operating point using DC solver
    bool initialize_dc_operating_point(DenseVector& solution);

    /// Give every device the time of the next stamps, or none after the
    /// transient (Device::set_time)
    void set_device_time(std::optional<Real> time);

    /// Makes mna_ the system of all devices for a step that ends at the current time
    void stamp_devices_transient(const DenseVector& node_voltages, Real timestep,
                                IntegrationMethod method,
                                const BDFCoefficients* bdf_coef = nullptr,
                                const TR_BDF2_Coefficients* tr_bdf2_coef = nullptr);

    /// Invalidate extrapolation and multistep history at a source or host event.
    void restart_integration();

    /// Choose a formula whose history is available at this accepted point.
    IntegrationMethod startup_method(IntegrationMethod requested) const;

    /// How much longer than the last one a step may be: variable-step BDF2 is
    /// zero-stable up to a ratio of 1 + sqrt(2), NDF2 up to about 1.9 and BDF3
    /// up to about 1.6. Above it the free solutions grow from step to step
    static constexpr Real kLargestGrowth = 2.0;
    static constexpr Real kLargestGrowthOfThreeSteps = 1.5;
    /// The formula of a fixed step dt. Adaptive steps grow within the limits;
    /// fixed ones return at once to the whole step after a shortened one. A step
    /// that grows too much for a multistep formula takes one that needs no
    /// earlier step
    IntegrationMethod fixed_step_method(Real dt) const;

    /// Perform one Newton-Raphson step at given timepoint
    ConvergenceStatus solve_timestep(DenseVector& solution, Real timestep,
                                    std::uint32_t& iterations,
                                    IntegrationMethod method,
                                    const BDFCoefficients* bdf_coef = nullptr,
                                    const TR_BDF2_Coefficients* tr_bdf2_coef = nullptr);

    /// Solve one timestep using full TR-BDF2 two-stage method
    /// Stage 1: Trapezoidal rule from t_n to t_n + γΔt (γ = 2 - √2)
    /// Stage 2: BDF2 from t_n, t_n+γΔt to t_n+Δt
    /// After a breakpoint use two SDIRK2 stages without the old derivative.
    ConvergenceStatus solve_timestep_tr_bdf2(DenseVector& solution, Real timestep,
                                            std::uint32_t& iterations);

    /// Solve one timestep with adaptive timestep control
    /// CRITICAL FIX: Returns {status, accepted_dt, next_dt, accepted}
    /// - accepted_dt: actual timestep that was accepted (may differ from current_dt after rejections)
    /// - next_dt: recommended timestep for next iteration
    std::tuple<ConvergenceStatus, Real, Real, bool>
    solve_timestep_adaptive(DenseVector& solution, Real current_dt,
                           std::uint32_t& iterations, std::uint32_t& rejects, bool last_attempt);

    bool retry_failed_trial(Real dt);

    /// The switch that changed its state in the last iteration, or which
    /// nodes kept the last solve from converging, for its error message, and which of them no capacitance holds at the accepted
    /// solution; empty when that solve did not reach ITL4. Call it after
    /// restore_device_states.
    std::string describe_unsettled_nodes(const DenseVector& solution, Real timestep);

    /// Linearizes the circuit at x_new, the solution of the iteration that
    /// started at x_old, into mna_, and tells whether x_new solves the step:
    /// Kirchhoff's current law holds there, and the next step would be within
    /// kNextStep of the tolerance or, once the iterations settle, the last one
    /// was within the tolerance or rounding is all that is left to correct
    /// @param iteration 0 for the first iteration of the solve
    bool check_convergence(const DenseVector& x_new, const DenseVector& x_old, std::uint32_t iteration);
    /// The part of the tolerance that the error of an iterate may take. The
    /// errors of the steps add up in what a circuit stores.
    static constexpr Real kNextStep = 1e-4;
    static constexpr std::uint32_t kSettlingIterations = 2;

    /// Save device states before timestep
    void save_device_states();

    /// Restore device states (for rejected timesteps)
    void restore_device_states();

    /// Pass a stage or endpoint to devices. Only endpoints feed the predictor.
    void accept_timestep_solution(const DenseVector& solution, bool intermediate = false);

    /// Let every device accept node_voltages (index 0 = ground). Mutual
    /// inductances correct the currents their inductors have just stored, so
    /// they accept after every other device, whatever the netlist order.
    void accept_devices(const DenseVector& node_voltages);

    /// A solution as Device::accept_solution takes it: 0 for ground, the node
    /// voltages, then the branch currents
    static DenseVector accepted_vector(const DenseVector& solution);

    /// The first instant at which a switch turned in the solve just made, as
    /// a fraction of it (Device::switched_at); none without one
    std::optional<Real> first_switching() const;

    /// A step has the new position of a switch from its start. So it has to
    /// begin where the switch turns: one that began earlier, by more than a
    /// thousandth of the step tried first, ends just before that instant
    /// instead. The instant is a corner of the waveforms, and the integration
    /// starts again there, as after a breakpoint of a source. Returns the
    /// step to solve again, with the states of the devices restored, or none
    /// when the solution stands.
    ///
    /// The instant is estimated from a straight line between the ends of the
    /// step. Of a control that reaches its threshold and stays there, the line
    /// ends at the end of every step, however short. So each retry of a step
    /// ends earlier than the estimate by ten times the part of the one
    /// before, `margin`, which the caller starts at kSwitchingMargin.
    ///
    /// The short step of a jump (follow_jumps) is not cut: a switch that the jump
    /// turns has its new position from the start of it.
    std::optional<Real> retry_at_switching(Real dt, Real first_dt, Real& margin);
    static constexpr Real kSwitchingMargin = 1e-4;

    /// The part of a step in which a device came to a threshold
    /// (Device::threshold_at): it had not at `before`, and has at `after`
    struct ThresholdBracket {
        Real before = 0.0;
        std::optional<Real> after;
    };
    /// What follows a threshold begins at the next accepted point. So a step in
    /// which a device comes to one ends there instead, later than the threshold by
    /// at most a thousandth of the step tried first, but no less than two points
    /// may lie apart in a run of steps up to `longest`: at the place that a
    /// straight line gives, or else by halves. Returns the step to solve again,
    /// with the states of the devices restored, or none when the solution
    /// stands.
    std::optional<Real> retry_at_threshold(Real dt, Real first_dt, Real longest, ThresholdBracket& between);

    /// The largest difference of two solutions of a node voltage, over
    /// LTE_RELTOL of the voltage and LTE_ABSTOL
    Real estimate_lte(const DenseVector& solution_low_order,
                      const DenseVector& solution_high_order) const;

    /// The line (degree 1) or the parabola (2) through the last accepted
    /// points of solution_history_ or charge_history_, a time dt after the
    /// last one; of a lower degree while there are fewer points
    DenseVector extrapolate(const std::vector<DenseVector>& points, Real dt, std::uint32_t degree) const;
    /// Where the iterations of a fixed step dt start (docs/spec/FIXED_STEPS.md, 1):
    /// on the parabola through the last three points if the line through the
    /// first two of them came nearer to the third than the second lies, by the
    /// largest difference of all nodes, otherwise at the last point
    DenseVector start_of_iterations(Real dt) const;

    /// The charges and fluxes of all devices at a solution that they have
    /// just been stamped for (Device::append_charges)
    DenseVector device_charges(const DenseVector& solution) const;

    /// The order of the formula whose error judges a step of a method, given
    /// the number of accepted points
    static std::uint32_t error_order(IntegrationMethod method, std::size_t points);

    /// The local error of that formula in a step dt over the distance of the
    /// new point from the line (order 1) or the parabola (2) through the
    /// last accepted points: for the node voltages and for the charges
    Real error_factor(IntegrationMethod method, std::uint32_t order, Real dt) const;

    /// The largest local error of a charge or flux in a step of a method over
    /// its tolerance (CHGTOL); 0 until enough points are accepted
    Real charge_error(const DenseVector& charges, Real dt, IntegrationMethod method) const;

    /// Calculate new timestep based on LTE estimation
    /// Returns {new_timestep, accept_current_step}
    std::pair<Real, bool> adjust_timestep(Real current_dt, Real lte_estimate,
                                          std::uint32_t order) const;

    /// The normalized estimate that the next step aims at: 1, or TRTOL when
    /// that is smaller, so that the acceptance test passes it
    Real lte_target() const;

    /// The formula of an order of the automatic selection: BE, then BDF2 (or
    /// the trapezoidal rule with prefer_trapezoidal), then BDF3
    IntegrationMethod method_of_order(std::uint32_t order) const;

    /// The order of the step that follows an accepted one, up to max_order
    /// @param accepted Solution of the accepted step
    /// @param dt Its length
    std::uint32_t next_order(const DenseVector& accepted, Real dt) const;

    /// Update history count after accepting a timestep
    void update_history_count();

    /// Compute variable-timestep BDF2 coefficients
    /// @param dt_n Current timestep
    /// @param dt_prev Previous timestep
    /// @return BDF coefficients for current step
    BDFCoefficients compute_bdf2_coefficients(Real dt_n, Real dt_prev) const;

    /// Compute variable-timestep BDF3 coefficients
    /// @param dt_n Current timestep
    /// @param dt_prev1 Previous timestep (t_n - t_{n-1})
    /// @param dt_prev2 Second previous timestep (t_{n-1} - t_{n-2})
    /// @return BDF coefficients for current step
    BDFCoefficients compute_bdf3_coefficients(Real dt_n, Real dt_prev1, Real dt_prev2) const;

    /// Get BDF coefficients for current method and timestep
    /// @param method Integration method (GEAR2, GEAR3 or NDF2)
    /// @param dt_n Current timestep
    /// @return BDF coefficients (uniform coefficients if not enough history)
    BDFCoefficients get_bdf_coefficients(IntegrationMethod method, Real dt_n) const;

    // ====== Refactored helper methods for solve() decomposition ======

    /// Whether any device stores charge or flux (Device::is_dynamic)
    bool check_has_dynamic_devices() const;

    /// Initialize simulation using UIC (Use Initial Conditions) mode:
    /// the devices start from .IC, zero elsewhere, and their own IC=, and
    /// the first point is the circuit that holds them (solve_initial_point)
    /// @param result Result structure to populate
    /// @param t_start Starting time
    /// @param solution Solution vector to initialize
    /// @param timestep Step of the analysis
    void initialize_uic_mode(TransientResult& result, Real t_start, DenseVector& solution, Real timestep);

    /// The circuit at the start of a transient under UIC, with every charge
    /// and flux where the devices have it: node voltages and branch
    /// currents, as they are just after time 0. The devices keep the state
    /// they have, unless the initial conditions contradict each other or a
    /// source: then theirs is the one after the charges or fluxes jumped.
    /// @param solution Input: the first guess. Output: the solution, or the
    ///        guess when there is none
    /// @return Convergence status
    ConvergenceStatus solve_initial_point(DenseVector& solution, Real timestep);

    /// Initialize simulation using standard DC operating point
    /// Solves DC operating point and uses it as initial conditions
    /// @param result Result structure to populate
    /// @param t_start Starting time
    /// @param solution Solution vector to initialize
    /// @return true if initialization succeeded
    bool initialize_dc_mode(TransientResult& result, Real t_start, DenseVector& solution);

    /// The point of the results at time t: the solution, and what the outputs
    /// read of the devices there
    TimePoint time_point(Real t, const DenseVector& solution) const;

    /// Initialize simulation (DC operating point / UIC mode)
    /// @param t_start Starting time
    /// @param timestep Timestep for solve
    /// @return Initialized TransientResult with initial conditions
    TransientResult initialize_simulation(Real t_start, Real timestep);

    /// Run time-stepping loop with adaptive timestep control
    /// @param result Result structure to populate
    /// @param solution Current solution vector
    /// @param t Current time (will be updated)
    /// @param segment The part of the run, to whose end it steps
    /// @param dt Current timestep (will be updated)
    /// @param step_count Step counter (will be updated)
    void run_adaptive_timestepping(TransientResult& result, DenseVector& solution,
                                    Real& t, const SegmentEnd& segment, Real& dt, std::uint32_t& step_count);

    /// Run time-stepping loop with fixed timestep
    /// @param result Result structure to populate
    /// @param solution Current solution vector
    /// @param t Current time (will be updated)
    /// @param segment The part of the run, to whose end it steps
    /// @param dt Fixed timestep
    /// @param step_count Step counter (will be updated)
    void run_fixed_timestepping(TransientResult& result, DenseVector& solution,
                                 Real& t, const SegmentEnd& segment, Real dt, std::uint32_t& step_count);

    /// Run time-stepping loop (adaptive or fixed)
    /// up to TSTOP, which the monitor may move (change)
    /// @param result Result structure to populate
    /// @param t_start Starting time
    /// @return true if time-stepping succeeded
    bool run_timestepping_loop(TransientResult& result, Real t_start);
};

} // namespace kirimaspice::solvers

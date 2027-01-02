// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/solvers/dc_solver.hpp
#pragma once

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/core/matrix_types.hpp"
#include "kirimaspice/core/types.hpp"
#include "kirimaspice/solvers/convergence_checker.hpp"
#include "kirimaspice/solvers/isparse_solver.hpp"
#include "kirimaspice/solvers/solver_factory.hpp"
#include "kirimaspice/solvers/thread_local_mna.hpp"

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace kirimaspice::devices {
class HeatPath;
class Thyristor;
}

namespace kirimaspice::solvers {

/// DC operating point solver
/// Uses Newton-Raphson iteration to solve nonlinear DC equations
class DCSolver {
public:
    /// Constructor
    /// @param circuit Circuit graph
    /// @param config Simulation configuration
    explicit DCSolver(const circuit::CircuitGraph& circuit,
                      const SimulationConfig& config = SimulationConfig{});

    DCSolver(const circuit::CircuitGraph& circuit, const SimulationConfig& config,
                    SolverExecution execution);
    ~DCSolver();

    // Explicit copy/move semantics
    // Non-copyable due to unique_ptr and reference members
    DCSolver(const DCSolver&) = delete;
    DCSolver& operator=(const DCSolver&) = delete;

    // Move-constructible; the reference members cannot be assigned anew
    DCSolver(DCSolver&&) noexcept = default;
    DCSolver& operator=(DCSolver&&) = delete;

    /// Solve DC operating point
    /// @param solution Output: node voltages and branch currents
    /// @param stats Output: solver statistics
    /// @return Convergence status
    ConvergenceStatus solve(DenseVector& solution, SolverStats& stats);

    /// Solve DC sweep analysis
    /// @param config Sweep configuration
    /// @param result Output: sweep results
    /// @return Overall convergence status
    ConvergenceStatus solve_sweep(const DCSweepConfig& config, DCSweepResult& result);

    /// Solve temperature sweep analysis
    /// @param result Output: temperature sweep results
    /// @return Overall convergence status
    ConvergenceStatus solve_temp_sweep(TemperatureSweepResult& result);

    /// Get MNA system (for debugging)
    const MNASystem& get_mna_system() const { return mna_; }

    /// Get branch current for a device by name
    /// @param device_name Name of device (e.g., "V1", "VCVS1")
    /// @return Branch current [A] if device has branch current, std::nullopt otherwise
    std::optional<Real> get_branch_current(const std::string& device_name) const;

    /// Hold node voltages while solving, as SPICE does with .IC for the
    /// operating point that starts a transient without UIC: each named node
    /// is tied to its value through kHoldConductance, so that the node is
    /// within I / kHoldConductance of the value whatever current I the rest
    /// of the circuit draws. An empty map releases all nodes.
    void hold_node_voltages(const std::map<std::string, Real>& voltages);
    static constexpr Real kHoldConductance = 1e10;  ///< [S]

    /// Stamps one device at an estimate of the solution, as every DC
    /// iteration stamps it: a linear device by stamp_dc_linear, any other by
    /// its GMIN and then its companion model at the estimate.
    static void stamp_device(const devices::Device& device, MNASystem& mna, const DenseVector& x);

    /// What one device adds to G x - b at x: the currents it draws out of its
    /// nodes and the residuals of its branch equations, in the rows of the
    /// solution. At the operating point the sum over the devices is 0; the
    /// sensitivity analysis takes the derivative of one device's part by one
    /// of its parameters from it.
    DenseVector device_residual(const devices::Device& device, const DenseVector& x) const;

private:
    const circuit::CircuitGraph& circuit_;  ///< Circuit reference
    SimulationConfig config_;               ///< Simulation configuration
    SolverExecution execution_;
    std::vector<devices::Thyristor*> thyristors_;
    MNASystem mna_;                         ///< MNA system
    std::unique_ptr<ISparseLinearSolver> lin_solver_;  ///< Linear solver (selectable backend)
    DenseVector last_solution_;             ///< Last solved solution
    bool continue_from_states_ = false;     ///< solve() keeps the states of latches and switches

    // Unified thread-local MNA manager for parallel device stamping
    ThreadLocalMNAManager thread_local_mna_mgr_;  ///< Thread-local MNA systems (reused across iterations)

    /// Build MNA system for current iteration
    /// @param node_voltages Current solution estimate
    void build_mna_system(const DenseVector& node_voltages);

    /// Stamp all devices into MNA system
    void stamp_devices(const DenseVector& node_voltages);

    /// Newton's convergence test: the step from x_old to x_new is below
    /// RELTOL of the values plus VNTOL (ABSTOL for branch currents), no
    /// device limited its junction in the stamps at x_old or at x_new, and
    /// Kirchhoff's current law holds at x_new with the devices' own currents
    /// there (kirchhoff_current_law_holds). extra_gmin is the gmin from each
    /// node to ground that the iteration solved with (gmin stepping, dynamic
    /// gmin), so that KCL is tested on the same circuit.
    bool check_convergence(const DenseVector& x_new, const DenseVector& x_old,
                           Real extra_gmin = 0.0) const;

    /// Refine the linear solve if needed and return the largest absolute residual.
    Real refine_linear_solution(DenseVector& x, SolverStats& stats) const;

    /// Initialize solution vector with reasonable guess
    void initialize_solution(DenseVector& x) const;

    /// Dump MNA system to files for external verification (debugging)
    /// @param x_new Current solution vector
    void dump_mna_system_to_files(const DenseVector& x_new) const;

    /// Extract all branch currents from solution vector
    /// @param solution Full solution vector [node_voltages, branch_currents]
    /// @return Dense vector containing only branch currents (indexed by branch_id)
    DenseVector extract_all_branch_currents(const DenseVector& solution) const;

    // Source Stepping support
    /// Set scale factor for all independent sources (V/I)
    /// @param scale Scale factor (0.0 to 1.0)
    void set_source_scale_factor(Real scale);

    /// Solve DC operating point with source stepping
    /// @param solution Output: node voltages and branch currents
    /// @param stats Output: solver statistics
    /// @return Convergence status
    ConvergenceStatus solve_with_source_stepping(DenseVector& solution, SolverStats& stats);

    // Gmin Stepping support
    /// Add Gmin conductance to all nodes (except GND)
    /// @param gmin Conductance value to add [S]
    void add_gmin_to_nodes(Real gmin);

    /// Solve DC operating point with Gmin stepping
    /// @param solution Output: node voltages and branch currents
    /// @param stats Output: solver statistics
    /// @return Convergence status
    ConvergenceStatus solve_with_gmin_stepping(DenseVector& solution, SolverStats& stats);

    /// Continuation (homotopy) method wrapper
    ConvergenceStatus solve_with_continuation(DenseVector& solution, SolverStats& stats);

    /// From initialize_solution, with a capacitor at every node, in time to
    /// the state of rest: PSEUDO_TRANSIENT=1 and the last aid
    ConvergenceStatus solve_with_pseudo_transient(DenseVector& solution, SolverStats& stats);

    void set_initial_guess_override(const DenseVector& guess);
    void clear_initial_guess_override();
    /// Newton's method from `initial_guess` (without one, from
    /// initialize_solution). No iterate before the min_iterations-th is
    /// accepted.
    ConvergenceStatus solve_standard(DenseVector& solution, SolverStats& stats,
                                     const DenseVector* initial_guess = nullptr,
                                     std::uint32_t min_iterations = 1);

private:
    /// The operating point as the options ask for it, else by
    /// solve_by_newton and, where that fails, solve_with_fallback
    ConvergenceStatus solve_operating_point(DenseVector& solution, SolverStats& stats);
    ConvergenceStatus solve_circuit(DenseVector& solution, SolverStats& stats);

    /// The operating point of a circuit with self-heated devices: that at
    /// which they arrive as they warm up from their start, in steps of time
    /// that grow until nothing changes. So of several points the one is
    /// found that the circuit reaches, and a temperature that never settles
    /// is told as such.
    ConvergenceStatus solve_by_warming(const std::vector<const devices::HeatPath*>& paths, DenseVector& solution,
                                       SolverStats& stats);

    /// The operating point by Newton's method: continuation when it is
    /// asked for, the .NODESET pass, the plain iteration, and the
    /// pseudo-transient when it is asked for
    ConvergenceStatus solve_by_newton(DenseVector& solution, SolverStats& stats);

    /// After solve_by_newton failed with `failed`: Gmin stepping, then
    /// source stepping, then Gmin stepping by decades
    /// (SimulationConfig::DC::op_fallback). The solution and statistics of
    /// the failed solve are kept when all fail.
    ConvergenceStatus solve_with_fallback(DenseVector& solution, SolverStats& stats,
                                          ConvergenceStatus failed);

    /// Gmin stepping from 10 mS (or GMIN_START when it is larger) to
    /// GMIN_END with at least one step per decade
    ConvergenceStatus solve_with_gmin_decades(DenseVector& solution, SolverStats& stats);

    /// One point of a sweep: from the solution of the point before it, and
    /// as solve() where that does not converge or there is none (empty)
    ConvergenceStatus solve_sweep_point(const DenseVector& previous, DenseVector& solution,
                                        SolverStats& stats);

    /// What a sweep steps: the DC value of a voltage or current source, the
    /// resistance of a resistor as written on its line, or TEMP, the
    /// temperature of the circuit [C]
    struct SweptQuantity {
        std::function<void(Real)> set;
        std::function<void()> restore;  ///< puts back what it was
        Real above;                     ///< every value must be larger
    };
    std::optional<SweptQuantity> swept_quantity(const std::string& name);
    void size_for(const SweptQuantity& quantity, const std::vector<Real>& values);

    bool use_initial_guess_override_ = false;
    DenseVector initial_guess_override_;
    /// A node tied to a voltage through a conductance
    struct HeldNode {
        std::uint32_t row;  ///< in the MNA system
        Real voltage;
        Real conductance = kHoldConductance;
    };
    std::vector<HeldNode> held_nodes_;
};

} // namespace kirimaspice::solvers

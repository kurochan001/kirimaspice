// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/solvers/ac_solver.hpp
#pragma once

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/core/matrix_types.hpp"
#include "kirimaspice/core/types.hpp"
#include "kirimaspice/solvers/isparse_solver.hpp"
#include "kirimaspice/util/memory_pool.hpp"
#include <functional>
#include <vector>
#include <memory>

namespace kirimaspice::solvers {

/// The frequencies of an AC sweep (LIN, DEC or OCT) of the given
/// configuration, from start_freq to stop_freq; empty when the
/// configuration is invalid. The AC, noise and S-parameter analyses take
/// their frequencies from here.
///
/// LIN gives num_points points from start to stop. DEC and OCT go up by a
/// fixed ratio from start_freq while the frequency is at most
/// stop_freq + ratio * stop_freq * reltol, as SPICE's AC analysis does:
/// OCT by 2^(1/N); DEC by 10^(1/N) when stop_freq is less than a decade
/// above start_freq, and otherwise by the ratio that reaches stop_freq in
/// floor(N log10(stop/start)) steps (ngspice-47's grids, run 2026-11-21).
/// reltol is the RELTOL of .OPTIONS.
std::vector<Real> ac_frequency_points(const SimulationConfig::AC& ac_config, Real reltol = 1e-3);


/// AC analysis result for a single frequency point
struct ACFrequencyPoint {
    Real frequency;              ///< Frequency [Hz]
    Real omega;                  ///< Angular frequency [rad/s]
    ComplexDenseVector solution; ///< Node voltages (complex phasors)
};

/// AC analysis result
struct ACResult {
    std::vector<ACFrequencyPoint> frequency_points; ///< Results at each frequency
    ConvergenceStatus status;                       ///< Overall convergence status
    SolverStats stats;                              ///< Solver statistics
    DenseVector operating_point;                    ///< Bias used to linearize this sweep; empty for a linear circuit without one
};

/// AC analysis solver
/// Performs small-signal frequency-domain analysis
class ACSolver {
public:
    /// Constructor
    /// @param circuit Circuit graph containing devices
    /// @param config Simulation configuration (including AC settings)
    ACSolver(const circuit::CircuitGraph& circuit, const SimulationConfig& config);

    /// Destructor
    ~ACSolver() = default;

    // Explicit copy/move semantics
    // Non-copyable due to unique_ptr and reference members
    ACSolver(const ACSolver&) = delete;
    ACSolver& operator=(const ACSolver&) = delete;

    // Not movable either: the memory pools cannot be moved, and the
    // reference members cannot be assigned anew
    ACSolver(ACSolver&&) = delete;
    ACSolver& operator=(ACSolver&&) = delete;

    /// Perform AC analysis
    /// @return AC analysis result with frequency response
    ACResult solve();

    /// Run the given frequency sweep with the circuit and operating conditions
    /// supplied to the constructor.
    ACResult solve_sweep(const SimulationConfig::AC& sweep);

    /// Bias at which the most recent solve linearized the devices.
    const DenseVector& operating_point() const { return dc_solution_; }

    /// Compute the operating point and linearize the devices there, unless a
    /// solve has done so. solve_excited() can then run in parallel.
    /// @return false for a nonlinear circuit without an operating point
    bool find_operating_point();

    /// The small-signal solution at angular frequency `omega` for an
    /// excitation of one's own: the operating point is computed (once),
    /// every device is stamped at it as solve() stamps it, and the
    /// right-hand side is then what `excite` puts into the system, the AC
    /// values of the sources left out. The solution holds the node voltages,
    /// then the branch currents; it is empty if the operating point or the
    /// linear solve fails. The transfer function uses it at omega = 0, the
    /// distortion analysis for the currents of its products.
    ComplexDenseVector solve_excited(Real omega, const std::function<void(ComplexMNASystem&)>& excite);

private:
    // ========================================================================
    // Internal methods
    // ========================================================================

    /// Compute DC operating point (prerequisite for AC analysis)
    /// @return DC solution vector
    DenseVector compute_dc_operating_point();

    /// Linearize at dc_solution_. Without one (it is empty) a linear circuit
    /// is linearized at 0, as its small signal is the same at any bias.
    /// @return false for a nonlinear circuit without an operating point
    bool linearize_at_operating_point();

    /// Linearize all devices at DC operating point
    /// Computes small-signal parameters (gm, rπ, Cπ, etc.)
    void linearize_devices();

    /// Solve AC system at a single frequency
    /// @param omega Angular frequency [rad/s]
    /// @return Complex solution vector (phasors)
    ComplexDenseVector solve_at_frequency(Real omega,
                                          const std::function<void(ComplexMNASystem&)>* excite = nullptr);

    /// Convert complex MNA system to real system (real/imag separation)
    /// Y_complex * V_complex = I_complex
    /// becomes:
    /// [Re(Y)  -Im(Y)] [Re(V)]   [Re(I)]
    /// [Im(Y)   Re(Y)] [Im(V)] = [Im(I)]
    ///
    /// @param Y_complex Complex admittance matrix
    /// @param I_complex Complex current source vector
    /// @param Y_real Output: Real-valued system matrix (2N × 2N)
    /// @param I_real Output: Real-valued RHS vector (2N)
    void convert_to_real_system(const ComplexSparseMatrix& Y_complex,
                                const ComplexDenseVector& I_complex,
                                MNASystem& system_real);

    /// Convert real solution back to complex
    /// @param V_real Real solution vector [Re(V); Im(V)]
    /// @param V_complex Output: Complex solution vector
    void convert_to_complex_solution(const DenseVector& V_real,
                                     ComplexDenseVector& V_complex);

    /// Solve real-valued linear system using KLU
    /// @param system MNA system (Ax = b)
    /// @return Solution vector x
    DenseVector solve_linear_system(MNASystem& system);

    // ========================================================================
    // Member variables
    // ========================================================================

    const circuit::CircuitGraph& circuit_; ///< Circuit graph reference
    const SimulationConfig& config_;       ///< Configuration reference
    DenseVector dc_solution_;              ///< DC operating point solution

    // Statistics
    std::uint64_t total_frequency_points_;  ///< Total frequency points evaluated
    std::uint64_t total_linear_solves_;     ///< Total linear system solves

    // Reusable linear solver for frequency sweep
    std::unique_ptr<ISparseLinearSolver> lin_solver_;
    bool first_factor_done_ = false;

    // Memory pools to recycle large working buffers between frequency points
    mutable util::MemoryPool<ComplexMNASystem> complex_system_pool_;
    mutable util::MemoryPool<MNASystem> real_system_pool_;
};

} // namespace kirimaspice::solvers

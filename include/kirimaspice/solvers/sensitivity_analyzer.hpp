// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/solvers/sensitivity_analyzer.hpp
#pragma once

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/core/matrix_types.hpp"
#include "kirimaspice/core/types.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/output_signal.hpp"

namespace kirimaspice::solvers {

/// One complex small-signal derivative at a frequency in Hz.
struct ACSensitivityRow {
    std::string output, device, parameter;
    Real frequency, parameter_value;
    Complex nominal_output, derivative;
};

struct ACSensitivityResult {
    std::vector<ACSensitivityRow> rows;
    std::vector<std::string> not_computed, not_stepped;
    std::string error_message;
    bool success = false;
};

/// DC sensitivity: d(output)/dP at the operating point, for each parameter P
/// that a device exposes (Device::get_perturbable_parameters) and for the
/// value of each independent voltage and current source. An output is
/// v(<node>), v(<n1>,<n2>) or i(<voltage source>), as for .TF
/// (solvers::output_signal).
///
/// At the operating point x the equations of the circuit hold, F(x, P) = 0,
/// so J dx/dP = -dF/dP, where J is the small-signal circuit at omega = 0,
/// the one that .TF solves (ACSolver::solve_excited). dF/dP is the
/// difference of the one device's part of F (DCSolver::device_residual) at
/// two values of P, with x held. No equation of a device is written a
/// second time, and no second operating point is solved: the result is as
/// accurate as the operating point, not the difference of two solutions
/// that each stop at the tolerance of Newton's method.
class SensitivityAnalyzer {
public:
    /// The name under which the value of an independent source is a
    /// parameter in the results
    static constexpr const char* kSourceValue = "DC";

    /// Constructor
    /// @param circuit: Circuit to analyze
    /// @param config: Simulation configuration (contains sensitivity settings)
    SensitivityAnalyzer(const circuit::CircuitGraph& circuit, const SimulationConfig& config);

    /// The sensitivities of every output of the configuration, the
    /// largest normalized sensitivity first. The analysis fails, with a
    /// message, for an output the circuit does not have, a small-signal
    /// solution that fails and a sensitivity that is not finite. Two kinds
    /// of parameter have no row and are named instead: one whose value is 0
    /// has no step relative to its value (`not_computed`), and one of which
    /// the device does not take a stepped value, such as a count of fins or
    /// a parameter the device lists but does not set (`not_stepped`).
    /// @param nominal_solution: The operating point (DCSolver::solve)
    SensitivityAnalysisResult analyze(const DenseVector& nominal_solution);

    /// The same, at the operating point this call solves; it fails when the
    /// operating point does not converge. The program runs .SENS through it.
    SensitivityAnalysisResult analyze();

    /// Complex derivatives of the requested AC outputs over the sweep.
    /// Stepped device and bias parameters include changes of operating point.
    /// ACMAG and ACPHASE use a unit excitation at the nominal bias.
    ACSensitivityResult analyze_ac(const SimulationConfig::AC& sweep,
                                   const std::vector<std::string>& outputs) const;

    /// The difference that gives dF/dP of a device's parameter: central,
    /// (F(P + d) - F(P - d)) / 2d, the default, or forward, (F(P + d) - F(P)) / d
    void set_differentiation_method(bool use_central) { use_central_difference_ = use_central; }

    /// The step d of a device's parameter, as a part of its value
    void set_perturbation(Real delta_relative) { delta_relative_ = delta_relative; }

    /// Get parameter value from device
    /// @param device_name: Device name
    /// @param parameter_name: Parameter name
    /// @return Current parameter value, or nullopt if not found
    std::optional<Real> get_parameter_value(const std::string& device_name,
                                            const std::string& parameter_name) const;

    /// Set parameter value for device
    /// @param device_name: Device name
    /// @param parameter_name: Parameter name
    /// @param value: New parameter value
    /// @return true if parameter was set successfully
    bool set_parameter_value(const std::string& device_name, const std::string& parameter_name, Real value);

    /// The parameters the devices expose, as (device, parameter). The values
    /// of the independent sources, which analyze() adds, are not in it.
    std::vector<std::pair<std::string, std::string>> get_perturbable_parameters() const;

private:
    /// dF/dP at x for a parameter a device exposes, by the difference of the
    /// device's part of F; nothing when the device does not take a stepped
    /// value
    std::optional<DenseVector> parameter_derivative(devices::Device& device, const std::string& parameter,
                                                    Real value, const DenseVector& x) const;

    /// d(solution)/dP from dF/dP: the small-signal circuit with -dF/dP as
    /// its excitation; empty when that solution fails
    DenseVector solve_derivative(const DenseVector& residual_derivative);

    const circuit::CircuitGraph& circuit_;
    const SimulationConfig& config_;
    DCSolver dc_solver_;     ///< for the part of F of one device
    ACSolver small_signal_;  ///< the circuit linearized at the operating point

    bool use_central_difference_ = true;
    Real delta_relative_ = 1e-6;
};

} // namespace kirimaspice::solvers

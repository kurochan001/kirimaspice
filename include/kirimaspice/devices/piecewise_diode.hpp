// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/devices/piecewise_diode.hpp
#pragma once

#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/devices/device.hpp"

#include <optional>

namespace kirimaspice::devices {

/// The parameters of a diode's card with RON, ROFF, VFWD, VREV or RREV
struct PiecewiseDiodeParams {
    Real on_resistance = 1.0;                 ///< RON [ohm]
    std::optional<Real> off_resistance;       ///< ROFF [ohm]; 1 / GMIN without it
    std::optional<Real> reverse_resistance;   ///< RREV [ohm]; RON without it
    Real forward_voltage = 0.0;               ///< VFWD [V]
    std::optional<Real> breakdown_voltage;    ///< VREV [V], a positive number; no breakdown without it
    std::optional<Real> forward_limit;        ///< ILIMIT [A]
    std::optional<Real> reverse_limit;        ///< REVILIMIT [A], a positive number
    Real forward_transition = 0.0;            ///< EPSILON [V]
    Real reverse_transition = 0.0;            ///< REVEPSILON [V]
};

/// The idealized diode of LTspice, which ngspice has as its code model
/// sidiode: three straight lines, for the diode when it is off, when it
/// conducts, and in its breakdown.
///
/// I = V / ROFF + on(V - VFWD) - breakdown(-V - VREV), where on() and
/// breakdown() are 0 up to 0 and then go over to their slope 1/RON - 1/ROFF or
/// 1/RREV - 1/ROFF, over EPSILON or REVEPSILON as a parabola. A limit L bends
/// each of the two as L tanh(i / L). So the current and, with an EPSILON, its
/// slope are continuous. It has no capacitance, no temperature and no noise.
class PiecewiseDiode : public Device {
public:
    PiecewiseDiode(DeviceId id, const std::string& name, NodeId anode, NodeId cathode,
                   const PiecewiseDiodeParams& params);

    const std::vector<NodeId>& nodes() const override { return nodes_; }

    void stamp_dc_linear(MNASystem&, const DenseVector&) const override {}
    void stamp_dc_nonlinear(MNASystem& mna, const DenseVector& x) const override;
    void stamp_transient(MNASystem& mna, const DenseVector& x, Real timestep, IntegrationMethod method,
                         const BDFCoefficients* bdf_coef = nullptr,
                         const TR_BDF2_Coefficients* tr_bdf2_coef = nullptr) const override;
    void stamp_ac(ComplexMNASystem& sys, Real omega, const DenseVector& dc_solution) const override;

    bool rhs_rows_covered_by_matrix() const override { return true; }
    bool is_linear() const override { return false; }
    bool is_dynamic() const override { return false; }

    /// Without ROFF the resistance of the diode when it is off is 1 / GMIN
    void set_junction_gmin(Real gmin) override { gmin_ = gmin; }

    OperatingValues operating_values(const DenseVector& x) const override;

    std::optional<Real> get_parameter(const std::string& name) const override;
    bool set_parameter(const std::string& name, Real value) override;
    Checkpoint parameter_checkpoint(const std::string& parameter) override;
    std::vector<std::string> get_perturbable_parameters() const override { return {"ron", "roff", "vfwd"}; }

    /// The current from the anode to the cathode [A], and its slope [S]
    struct Point {
        Real current, conductance;
    };
    Point at(Real voltage) const;

private:
    Real voltage(const DenseVector& x) const;

    std::vector<NodeId> nodes_;  // anode, cathode
    PiecewiseDiodeParams params_;
    Real gmin_ = core::GMIN_DEFAULT;
};

} // namespace kirimaspice::devices

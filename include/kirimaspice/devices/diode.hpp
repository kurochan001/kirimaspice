// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/devices/diode.hpp
#pragma once

#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/core/dual.hpp"
#include "kirimaspice/devices/device.hpp"

#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace kirimaspice::devices {

/// The card of a diode, at TNOM, for AREA = 1 and PJ = 1. The names and the
/// defaults are those of the ngspice manual (section 7.2). IBVL, NBVL, TBV1,
/// TBV2 and TIKF are PSpice's.
struct DiodeParams {
    static constexpr Real kFromOthers = std::numeric_limits<Real>::quiet_NaN();

    // Currents of the bottom of the junction, by AREA
    Real is = 1e-14;          ///< Saturation current [A]
    Real n = 1.0;             ///< Emission coefficient
    Real isr = 0.0;           ///< Recombination current [A]
    Real nr = 2.0;            ///< Its emission coefficient
    Real ikf = 0.0;           ///< Knee current of the forward current [A]; 0: none
    Real ikr = 0.0;           ///< Knee current of the reverse current [A]; 0: none
    Real jtun = 0.0;          ///< Tunnelling current [A]
    // and of its sidewall, by PJ
    Real jsw = 0.0;           ///< Saturation current [A]
    Real ns = kFromOthers;    ///< Its emission coefficient; NaN: N
    Real ikp = 0.0;           ///< Knee current of the forward current [A]; 0: none
    Real jtunsw = 0.0;        ///< Tunnelling current [A]
    // of both
    Real ntun = 30.0;         ///< Emission coefficient of the tunnelling currents
    // Breakdown
    Real bv = 0.0;            ///< Its voltage [V]; 0: none
    Real ibv = 1e-3;          ///< Current at -BV [A]
    Real nbv = kFromOthers;   ///< Emission coefficient; NaN: N
    Real ibvl = 0.0;          ///< Low-level part of that current [A]
    Real nbvl = 1.0;          ///< Its emission coefficient
    // Series resistances of the bottom and of a separate sidewall [ohm]
    Real rs = 0.0, rsw = 0.0;
    // Charges: the depletion layers of bottom and sidewall, and the transit time
    Real cjo = 0.0, vj = 1.0, m = 0.5, fc = 0.5;
    Real cjp = 0.0, php = 1.0, mjsw = 0.33, fcs = 0.5;
    Real tt = 0.0;
    Real vp = 0.0;            ///< Soft recovery: the delay of the stored charge in TT, 0 (none) to 1
    // Temperature
    Real tnom = 300.15;       ///< [K]
    Real eg = kFromOthers;    ///< Energy gap [eV]; NaN: 1.11, or 1.16 with TLEV = 2
    Real gap1 = 7.02e-4;      ///< Its change with the temperature, with TLEV = 2 [eV/K]
    Real gap2 = 1108.0;       ///< [K]
    Real xti = 3.0;           ///< Exponent of the saturation currents
    Real xtitun = 3.0;        ///< and of the tunnelling currents
    Real keg = 1.0;           ///< Factor of the gap for the tunnelling currents
    Real trs1 = 0.0, trs2 = 0.0;   ///< Of RS and RSW [1/K, 1/K^2]
    Real tm1 = 0.0, tm2 = 0.0;     ///< Of M
    Real ttt1 = 0.0, ttt2 = 0.0;   ///< Of TT
    Real tcv = 0.0;                ///< Of BV: [V/K], or [1/K] with TLEV = 1 or 2; positive lowers BV
    Real tbv1 = 0.0, tbv2 = 0.0;   ///< Of BV [1/K, 1/K^2]; positive raises BV
    Real tikf = 0.0;               ///< Of IKF [1/K]
    Real tlev = 0.0, tlevc = 0.0;  ///< Selectors: 0 to 2, and 0 or 1
    Real cta = 0.0, ctp = 0.0;     ///< Of CJO and CJP with TLEVC = 1 [1/K]
    Real tpb = 0.0, tphp = 0.0;    ///< Of VJ and PHP with TLEVC = 1 [V/K]
    // Flicker noise KF |I|^AF / f
    Real kf = 0.0, af = 1.0;
    // The size of an element whose line gives none
    Real area = 1.0;
    Real pj = 0.0;            ///< Perimeter

    /// What the model cannot take, or null
    const char* error() const;
    /// The parameter of a name in small letters, or null
    static Real DiodeParams::*named(const std::string& name);
    /// The card of the sidewall as a diode of its own, for AREA = PJ
    DiodeParams sidewall() const;
    /// Whether the charge TT I follows the current with a delay, for which the diode needs a node
    bool soft_recovery() const { return vp > 0.0 && tt > 0.0; }
};

/// Diode: a junction from the anode to the cathode. Its current is that of the
/// ideal diode, IS (exp(V / (N Vt)) - 1), with recombination, tunnelling,
/// breakdown and high injection, and its charge that of the depletion layer
/// and TT times the current. The series resistance is an element of its own.
/// With VP the stored charge Q follows the junction's current I(V) with a delay:
///   Q + VP TT dQ/dt = TT I(V),   the diode's current is I(V) + (1 - VP) dQ/dt
/// (K. J. Tseng and S. Pan, Electronics Letters 32 (1996) 404, as ngspice has
/// it). Q / TT is the voltage of a node of its own, 1 V for 1 A.
class Diode : public Device {
public:
    /// A value at a junction voltage with its derivative in it
    using Value = core::Dual<1>;

    /// charge_node: the node of Q / TT, for a card with soft_recovery() and for no other
    Diode(DeviceId id, const std::string& name, NodeId anode, NodeId cathode, const DiodeParams& card,
          NodeId charge_node = NODE_GND);
    Diode(DeviceId id, const std::string& name,
          NodeId anode, NodeId cathode,
          Real is = 1e-14,   // Saturation current [A] at Tnom
          Real n = 1.0,      // Emission coefficient
          Real cj0 = 0.0,    // Zero-bias junction capacitance [F]
          Real vj = 0.7,     // Junction potential [V]
          Real m = 0.5,      // Grading coefficient
          Real xti = 3.0,    // Saturation current temperature exponent
          Real eg = 1.11,    // Energy gap [eV] (default: Silicon)
          Real tnom = 300.15); // Nominal temperature [K] (27°C)

    ~Diode() override = default;

    const std::vector<NodeId>& nodes() const override { return nodes_; }
    /// The node of the charge with VP has a resistance to ground
    std::vector<CurrentPath> current_paths(Flow) const override {
        std::vector<CurrentPath> paths{{nodes_[0], nodes_[1]}};
        if (has_recovery()) paths.push_back({nodes_[2], NODE_GND});
        return paths;
    }

    // DC analysis: Nonlinear device requires Newton-Raphson
    void stamp_dc_linear(MNASystem& mna,
                        const DenseVector& node_voltages) const override {
        // Diode is nonlinear - no linear contribution; its GMIN is in
        // parallel with the junction in stamp_dc_nonlinear
        (void)mna;
        (void)node_voltages;
    }

    void stamp_dc_nonlinear(MNASystem& mna,
                           const DenseVector& node_voltages) const override;

    // Transient analysis: Nonlinear device with junction capacitance
    void stamp_transient(MNASystem& mna,
                        const DenseVector& node_voltages,
                        Real timestep,
                        IntegrationMethod method,
                        const BDFCoefficients* bdf_coef = nullptr,
                        const TR_BDF2_Coefficients* tr_bdf2_coef = nullptr) const override;

    bool is_linear() const override { return false; }
    bool rhs_rows_covered_by_matrix() const override { return true; }
    bool is_dynamic() const override { return has_capacitance(); }

    // AC analysis: Small-signal linearization
    void stamp_ac(ComplexMNASystem& sys, Real omega,
                  const DenseVector& dc_solution) const override;

    /// The card, at TNOM and for AREA = 1 and PJ = 1
    const DiodeParams& params() const { return card_; }

    // Accessors. The first and the three of the capacitance hold at the
    // present temperature and for the whole area.
    Real saturation_current() const { return bottom_.is; }
    Real emission_coefficient() const { return card_.n; }
    Real junction_capacitance() const { return bottom_.cj; }
    Real junction_potential() const { return bottom_.vj; }
    Real grading_coefficient() const { return bottom_.m; }
    Real forward_bias_coefficient() const { return card_.fc; }
    /// BV at the present temperature [V]; 0 for none
    Real breakdown_voltage() const { return bv_; }
    NodeId anode() const { return nodes_[0]; }
    NodeId cathode() const { return nodes_[1]; }

    /// Scale the card from TNOM to this temperature
    void set_temperature(Real temp_kelvin) override;

    /// Get temperature parameters
    Real get_xti() const { return card_.xti; }
    Real get_eg() const;  ///< Energy gap [eV]
    Real get_tnom() const { return card_.tnom; }

    /// AREA of the element line. IS, CJ0 and IBV hold for the area 1; the
    /// currents and charges are those of AREA M of it.
    void set_area(Real area);
    /// PJ of the element line, by which the sidewall's scale
    void set_perimeter(Real perimeter);
    void set_parallel_copies(Real copies) override;

    /// Enable/disable voltage limiting
    void set_voltage_limiting(bool enable) override { enable_voltage_limiting_ = enable; }
    bool voltage_limiting_enabled() const { return enable_voltage_limiting_; }
    bool limited_in_last_stamp() const override { return limited_in_last_stamp_; }

    void set_junction_gmin(Real gmin) override { junction_gmin_ = gmin; }

    /// The junction's current without GMIN, and the conductance
    /// of the junction with its GMIN in parallel, which the DC, transient
    /// and AC stamps take (SPICE's diode)
    Real get_current(Real voltage) const { return current(Value::variable(voltage, 0)).value; }
    Real get_conductance(Real voltage) const { return get_small_signal_conductance(voltage) + junction_gmin_; }

    /// AC small-signal parameters
    /// @param voltage: DC operating point voltage (anode - cathode)
    /// @return gd: small-signal conductance [S]
    Real get_small_signal_conductance(Real voltage) const {
        return current(Value::variable(voltage, 0)).slope[0];
    }

    /// @param voltage: DC operating point voltage (anode - cathode)
    /// @return Cj: junction capacitance [F]
    Real get_junction_capacitance(Real voltage) const {
        return depletion_charge(Value::variable(voltage, 0)).slope[0];
    }

    /// The charge that follows the voltage at once, of which get_capacitance is
    /// the derivative: that of the depletion layer and, without VP, TT times the current
    Real stored_charge(Real voltage) const { return charge(Value::variable(voltage, 0)).value; }
    /// The capacitance the stamps take: the junction's and, without VP, the
    /// diffusion capacitance TT gd of the stored charge TT I (SPICE's diode)
    Real get_capacitance(Real voltage) const { return charge(Value::variable(voltage, 0)).slope[0]; }
    bool has_capacitance() const { return bottom_.cj > 0.0 || sidewall_.cj > 0.0 || card_.tt > 0.0; }

    /// Noise analysis: shot noise 2 q |Id| and flicker noise KF |Id|^AF / f
    OperatingValues operating_values(const DenseVector& x) const override;
    std::vector<NoiseSource> get_noise_sources(const DenseVector& dc_solution,
                                                Real frequency) const override;

    // State management for transient analysis
    Checkpoint checkpoint() override { return checkpoint_fields(*this); }

    void save_state() override;
    void restore_state() override;
    void accept_solution(const DenseVector& node_voltages) override;
    void reset_state() override;

    Real get_charge() const override { return charge_history_.last_voltage(); }  // the accepted charge

    // Physical quantity-based error estimation
    void append_charges(const DenseVector& node_voltages, std::vector<Real>& charges) const override;

    // Sensitivity analysis: Parameter access. The values are the card's,
    // at TNOM and for the area 1, in both; set_parameter scales what it sets to the present
    // temperature
    std::optional<Real> get_parameter(const std::string& param_name) const override;
    bool set_parameter(const std::string& param_name, Real value) override;
    std::vector<std::string> get_perturbable_parameters() const override;

private:
    /// The bottom of the junction or its sidewall, at the present temperature
    /// and for the size of the element
    struct Junction {
        Real is = 0.0, n_vt = 1.0;            ///< Ideal diode [A], [V]
        Real isr = 0.0, nr_vt = 1.0;          ///< Recombination
        Real tunnel = 0.0, tunnel_vt = 1.0;   ///< Tunnelling
        Real knee = 0.0, reverse_knee = 0.0;  ///< High injection [A]; 0: none
        Real cj = 0.0, vj = 1.0, m = 0.5, fc = 0.5;

        /// The current, with that of a breakdown, which counts from the anode too
        Value current(const Value& v, const Value& breakdown) const;
        Value depletion_charge(const Value& v) const;
    };

    Value breakdown_current(const Value& v) const;
    Value current(const Value& v) const;
    Value depletion_charge(const Value& v) const;
    Value charge(const Value& v) const;

    /// Adds I(V) = i.value + i.slope (V - v), without GMIN, to the node of Q / TT,
    /// and the current (1 - VP) dQ/dt that follows from both to the junction
    void stamp_recovery(MNASystem& mna, const Value& i, Real v) const;
    bool has_recovery() const { return nodes_.size() > 2; }

    std::vector<NodeId> nodes_;  // [anode, cathode], and the node of Q / TT with VP
    DiodeParams card_;
    Real area_ = 1.0, perimeter_ = 0.0;  // AREA and PJ

    // At the present temperature, by set_temperature
    Real temp_;                // [K]
    Junction bottom_, sidewall_;
    Real bv_ = 0.0;            // BV [V]; 0: none
    Real ibv_ = 0.0, nbv_vt_ = 1.0, ibvl_ = 0.0, nbvl_vt_ = 1.0;  // for the whole area
    Real tt_ = 0.0;

    Real junction_gmin_ = core::GMIN_DEFAULT;  // GMIN across the junction [S]

    device_utils::CapacitorHistory charge_history_, saved_charge_history_;      // of stored_charge
    device_utils::CapacitorHistory recovery_history_, saved_recovery_history_;  // of VP Q

    // Voltage limiting
    mutable bool enable_voltage_limiting_ = true;  ///< Enable PN junction voltage limiting
    mutable Real v_last_eval_ = 0.0;  ///< Junction voltage of the last Newton evaluation
    mutable bool limited_in_last_stamp_ = false;  ///< The last stamp limited the junction voltage
};

} // namespace kirimaspice::devices

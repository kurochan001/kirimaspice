// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/core/dual.hpp"
#include "kirimaspice/devices/bjt_params.hpp"
#include "kirimaspice/devices/device.hpp"

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace kirimaspice::devices {

/// The epitaxial layer of a bipolar transistor's collector, for its
/// quasi-saturation. A current flows through the layer from the side of the
/// contact, w, to the base-collector junction, c, and a charge lies at each
/// end. The voltages of the intrinsic base against both ends control them:
///   K(v) = sqrt(1 + GAMMA exp(v / Vt))
///   E = Vt (K(vbc) - K(vbw) - ln((1 + K(vbc)) / (1 + K(vbw))))
///   I = (vwc + E) / (RCO (1 + |vwc| / VO)),  vwc = vbc - vbw
///   Q(b,c) = QCO (K(vbc) - 1),  Q(b,w) = QCO (K(vbw) - 1)
/// (G. M. Kull and others, "A unified circuit model for bipolar transistors
/// including quasi-saturation effects", IEEE Trans. Electron Devices ED-32,
/// 1985, in the form of the PSpice Reference Guide.)
class EpitaxialLayer : public Device {
public:
    /// The current and the two charges, with their derivatives in vbc and vbw
    using Value = core::Dual<2>;
    struct State {
        Value current;  ///< From w to c
        Value qbc, qbw;
    };

    EpitaxialLayer(DeviceId id, const std::string& name, NodeId contact_side, NodeId collector, NodeId base,
                   bool pnp, const BJTParams& card);

    const std::vector<NodeId>& nodes() const override { return nodes_; }
    std::vector<CurrentPath> current_paths(Flow flow) const override {
        std::vector<CurrentPath> paths{{nodes_[0], nodes_[1]}};
        if (flow == Flow::CHANGING && is_dynamic()) paths.push_back({nodes_[2], nodes_[1]});
        return paths;
    }

    /// The layer at the voltages of an NPN transistor
    State evaluate(Real vbc, Real vbw) const;

    void stamp_dc_linear(MNASystem&, const DenseVector&) const override {}
    void stamp_dc_nonlinear(MNASystem& mna, const DenseVector& node_voltages) const override;
    void stamp_transient(MNASystem& mna, const DenseVector& node_voltages, Real timestep, IntegrationMethod method,
                         const BDFCoefficients* bdf_coef = nullptr,
                         const TR_BDF2_Coefficients* tr_bdf2_coef = nullptr) const override;
    void stamp_ac(ComplexMNASystem& sys, Real omega, const DenseVector& dc_solution) const override;

    bool is_linear() const override { return false; }
    bool rhs_rows_covered_by_matrix() const override { return true; }
    bool is_dynamic() const override { return p_.qco > 0.0; }

    void set_temperature(Real temp_kelvin) override;
    void set_voltage_limiting(bool enable) override { enable_voltage_limiting_ = enable; }
    bool limited_in_last_stamp() const override { return limited_; }

    Checkpoint checkpoint() override {
        return checkpoint_fields(history_, saved_history_, last_, limited_, enable_voltage_limiting_);
    }
    void save_state() override { saved_history_ = history_; }
    void restore_state() override;
    void reset_state() override;
    void accept_solution(const DenseVector& node_voltages) override;
    Real get_charge() const override { return history_[0].last_voltage() + history_[1].last_voltage(); }
    void append_charges(const DenseVector& node_voltages, std::vector<Real>& charges) const override;

    /// RCO, VO, GAMMA, QCO, VG, CN and D of the card
    std::optional<Real> get_parameter(const std::string& param_name) const override;
    bool set_parameter(const std::string& param_name, Real value) override;
    std::vector<std::string> get_perturbable_parameters() const override { return {"RCO", "VO", "GAMMA"}; }

private:
    /// vbc and vbw of an NPN transistor
    template <class NodeVoltage>
    std::array<Real, 2> control_voltages(NodeVoltage voltage) const {
        const Real b = voltage(nodes_[2]);
        return {polarity_ * (b - voltage(nodes_[1])), polarity_ * (b - voltage(nodes_[0]))};
    }

    std::vector<NodeId> nodes_;  // w, c, b
    Real polarity_;
    BJTParams card_, p_;         // at TNOM, and of the whole element at the present temperature
    Real temp_, vt_;
    std::array<device_utils::CapacitorHistory, 2> history_, saved_history_;  // of the charges at c and w

    bool enable_voltage_limiting_ = true;
    mutable std::array<Real, 2> last_{};  // the voltages of the last evaluation
    mutable bool limited_ = false;
};

}  // namespace kirimaspice::devices

// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/devices/switch.hpp
#pragma once
#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/devices/device.hpp"
#include <optional>

namespace kirimaspice::devices {

/// The parameters of a switch's card, .MODEL SW or CSW
struct SwitchParams {
    Real threshold = 0.0;            ///< VT [V] or IT [A]
    Real hysteresis = 0.0;           ///< VH [V] or IH [A]
    Real on_resistance = 1.0;        ///< RON [ohm]
    std::optional<Real> off_resistance;  ///< ROFF [ohm]; 1 / GMIN without it
    bool initially_on = false;       ///< ON on the element line
};

/// A resistance with two values, chosen by a voltage (S) or by the current of
/// a voltage source (W), as in SPICE.
///
/// Above threshold + |hysteresis| the switch is on, below threshold -
/// |hysteresis| it is off. Between them
/// - with a positive hysteresis it keeps its state;
/// - otherwise it changes as the control enters the band: off when the last
///   accepted point was above, on when it was below.
/// The first solution takes the state of the element line there.
///
/// Newton's iteration starts from a guess, such as the extrapolation of the
/// points before a time step. The first stamp of a solve therefore takes the
/// state of the last accepted point whatever the guess says: one that shoots
/// over a threshold would leave the switch in a state it has no reason for.
class Switch : public Device {
public:
    /// S: controlled by the voltage from ncp to ncn
    Switch(DeviceId id, const std::string& name, NodeId np, NodeId nn, NodeId ncp, NodeId ncn,
           const SwitchParams& params);
    /// W: controlled by the current of a voltage source, whose branch
    /// CircuitGraph::resolve_controlled_source_references sets
    Switch(DeviceId id, const std::string& name, NodeId np, NodeId nn,
           const std::string& control_vsource_name, const SwitchParams& params);

    const std::vector<NodeId>& nodes() const override { return nodes_; }
    std::vector<CurrentPath> current_paths(Flow) const override { return {{nodes_[0], nodes_[1]}}; }

    void stamp_dc_linear(MNASystem&, const DenseVector&) const override {}
    void stamp_dc_nonlinear(MNASystem& mna, const DenseVector& x) const override;
    void stamp_transient(MNASystem& mna, const DenseVector& x, Real timestep, IntegrationMethod method,
                         const BDFCoefficients* bdf_coef = nullptr,
                         const TR_BDF2_Coefficients* tr_bdf2_coef = nullptr) const override;
    void stamp_ac(ComplexMNASystem& sys, Real omega, const DenseVector& dc_solution) const override;
    std::vector<NoiseSource> get_noise_sources(const DenseVector& dc_solution, Real frequency) const override;

    bool rhs_rows_covered_by_matrix() const override { return true; }
    bool is_linear() const override { return false; }
    bool is_dynamic() const override { return false; }

    /// A solution found with the other state is not one yet
    bool limited_in_last_stamp() const override { return changed_; }

    /// Without ROFF the resistance of an open switch is 1 / GMIN
    void set_junction_gmin(Real gmin) override { gmin_ = gmin; }
    /// The circuit's temperature [K], of the thermal noise
    void set_temperature(Real temp_kelvin) override { temperature_ = temp_kelvin; }

    std::optional<Real> switched_at() const override {
        return present_.on == saved_.on ? std::nullopt : std::optional(crossing_);
    }

    void accept_solution(const DenseVector&) override { start_solve_from(present_); }
    Checkpoint checkpoint() override { return checkpoint_fields(present_, accepted_, saved_, guess_); }
    void save_state() override {
        saved_ = present_;
        start_solve_from(saved_);
    }
    void restore_state() override { start_solve_from(saved_); }
    void reset_state() override {
        saved_ = {params_.initially_on, Side::BAND, std::nullopt};
        start_solve_from(saved_);
    }

    void continue_from(const Device& other) override {
        if (const auto* same = dynamic_cast<const Switch*>(&other)) start_solve_from(same->present_);
    }

    std::optional<Real> get_parameter(const std::string& name) const override;
    bool set_parameter(const std::string& name, Real value) override;
    Checkpoint parameter_checkpoint(const std::string& parameter) override;
    std::vector<std::string> get_perturbable_parameters() const override { return {"ron", "roff"}; }

    bool is_on() const { return present_.on; }
    /// The conductance of the present state [S]
    Real conductance() const;

    bool current_controlled() const { return !control_vsource_name_.empty(); }
    const std::string& control_vsource_name() const { return control_vsource_name_; }
    void set_control_branch_id(BranchId id) { control_branch_id_ = id; }

private:
    enum class Side { BELOW, BAND, ABOVE };  ///< Where the control is
    struct State {
        bool on = false;
        Side side = Side::BAND;
        std::optional<Real> control;  ///< [V] or [A]; none before the first solution
    };

    /// The state at a solution x of a system with num_nodes nodes
    State state_at(const DenseVector& x, std::size_t num_nodes) const;
    /// The fraction of the control's way from the point where the step began
    /// to this state, which has the other position, at the threshold between them
    Real crossing_to(const State& state) const;
    void start_solve_from(const State& state) {
        present_ = accepted_ = state;
        guess_ = true;
    }

    std::vector<NodeId> nodes_;  // np, nn, and ncp, ncn of an S
    std::string control_vsource_name_;
    BranchId control_branch_id_ = INVALID_BRANCH;
    SwitchParams params_;
    Real gmin_ = core::GMIN_DEFAULT;
    Real temperature_ = 300.15;

    mutable State present_;        // of the last stamp
    mutable bool changed_ = false; // the last stamp changed it
    mutable bool guess_ = true;    // the next stamp is the first of a solve
    mutable Real crossing_ = 0.0;  // where the control passed the threshold
    State accepted_;               // of the last accepted point
    State saved_;                  // of the point where the step began
};

} // namespace kirimaspice::devices

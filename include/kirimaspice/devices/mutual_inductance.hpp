// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/devices/mutual_inductance.hpp
#pragma once
#include "kirimaspice/devices/device.hpp"
#include <memory>
#include <string>
#include <vector>

namespace kirimaspice::devices {

/// Mutual Inductance (K element): Couples two inductors
/// Netlist syntax: K<name> L<inductor1> L<inductor2> <coupling_coefficient>
/// Example: K1 L1 L2 0.9
///
/// Coupling equations:
///   V1 = L1 * dI1/dt + M * dI2/dt
///   V2 = M * dI1/dt + L2 * dI2/dt
///   where M = k * sqrt(L1 * L2), 0 <= k <= 1
///
/// MNA impact:
///   DC: No additional equations (inductors are short circuits)
///   AC: Adds jωM cross-coupling terms
///   Transient: Adds M * dI/dt cross-coupling terms
class MutualInductance : public Device {
public:
    /// Constructor
    /// \param id Device ID
    /// \param name Device name
    /// \param inductor1_name Name of first inductor
    /// \param inductor2_name Name of second inductor
    /// \param coupling_coefficient Coupling coefficient k (0 <= k <= 1)
    MutualInductance(DeviceId id, const std::string& name,
                     const std::string& inductor1_name,
                     const std::string& inductor2_name,
                     Real coupling_coefficient);

    ~MutualInductance() override = default;

    const std::vector<NodeId>& nodes() const override {
        // Mutual inductance doesn't directly connect nodes
        // It couples two existing inductors
        static std::vector<NodeId> empty_nodes;
        return empty_nodes;
    }

    // DC analysis: No additional stamps (inductors are short circuits)
    void stamp_dc_linear(MNASystem& /*mna*/,
                        const DenseVector& /*node_voltages*/) const override {
        // No additional DC stamps needed
    }

    void stamp_dc_nonlinear(MNASystem& /*mna*/,
                           const DenseVector& /*node_voltages*/) const override {
        // Linear device
    }

    // Transient analysis: Add M * dI/dt cross-coupling
    void stamp_transient(MNASystem& mna,
                        const DenseVector& node_voltages,
                        Real timestep,
                        IntegrationMethod method,
                        const BDFCoefficients* bdf_coef = nullptr,
                       const TR_BDF2_Coefficients* tr_bdf2_coef = nullptr) const override;
    void accept_solution(const DenseVector& node_voltages) override;
    /// A new transient has stamped no step yet
    void reset_state() override { stamped_ = false; }

    /// The coupled inductors take their DC currents themselves; the coupling
    /// integrates nothing at the operating point
    void accept_operating_point(const DenseVector& node_voltages) override {
        (void)node_voltages;
    }

    // AC analysis: Add jωM cross-coupling
    void stamp_ac(ComplexMNASystem& sys,
                  Real omega,
                  const DenseVector& dc_solution) const override;

    bool is_linear() const override { return true; }
    Checkpoint checkpoint() override { return checkpoint_fields(*this); }

    bool is_dynamic() const override { return true; }

    /// Local truncation error of the coupled fluxes Φ1 = L1*I1 + M*I2 and
    /// Φ2 = M*I1 + L2*I2, as Inductor does for its own flux L*I (which it
    /// leaves to this device when coupled).
    void append_charges(const DenseVector& node_voltages, std::vector<Real>& charges) const override;

    // Accessors
    const std::string& inductor1_name() const { return inductor1_name_; }
    const std::string& inductor2_name() const { return inductor2_name_; }
    Real coupling_coefficient() const { return k_; }

    // Set inductor pointers (called after circuit construction)
    void set_inductors(const Device* L1, const Device* L2);

    // Get mutual inductance value M = k * sqrt(L1 * L2)
    Real mutual_inductance() const;

    /// The inverse of the pair's inductance matrix [[L1, M], [M, L2]], and
    /// what this device stamps of it: each inductor stamps 1/L of its own
    /// (times the factor of the analysis), so this device adds the rest of
    /// the diagonal and the off-diagonal. The factor is beta0/alpha0 in a
    /// transient step and 1/(j omega) in AC; both stamps take the inverse
    /// from here, with the determinant kept off zero near k = 1.
    struct InverseInductance {
        Real g11;      ///< L2 / det
        Real g22;      ///< L1 / det
        Real g12;      ///< -M / det
        Real delta11;  ///< g11 - 1/L1
        Real delta22;  ///< g22 - 1/L2
    };
    InverseInductance inverse_inductance() const;

    /// Inductors that two or more K lines couple among themselves form one
    /// group, whose inductance matrix L (L_ii = L_i, L_ij the sum of
    /// k sqrt(L_i L_j) of the K lines between them) is inverted as a whole:
    /// the pair-by-pair sum of 2 x 2 inverses is not the inverse of L, and
    /// two inductors without a K between them couple through the others.
    /// The group's first K (its lead) stamps L^-1 - diag(1/L_i) of the whole
    /// group, as a pair does its own; the group's other K lines stamp
    /// nothing. CircuitGraph::resolve_mutual_inductance_references makes
    /// the groups; a K alone keeps the pair's stamps.
    struct CoupledGroup {
        struct Coupling {
            std::size_t i, j;
            const MutualInductance* k;
        };
        std::vector<const Device*> inductors;
        std::vector<Coupling> couplings;
        /// L, from the inductors' and the K lines' present values
        std::vector<std::vector<Real>> inductance_matrix() const;
        /// L^-1 (Gauss-Jordan with partial pivoting); L's diagonal is
        /// raised by 1e-9 of itself, so that k = 1 stays solvable
        std::vector<std::vector<Real>> inverse() const;
    };
    void set_group(std::shared_ptr<const CoupledGroup> group, bool lead) {
        group_ = std::move(group);
        lead_ = lead;
    }
    void clear_group() {
        group_.reset();
        lead_ = false;
    }

private:
    // Diagnostic limits belong to this device instance.
    mutable bool debug_once_ = true;

    std::shared_ptr<const CoupledGroup> group_;
    bool lead_ = false;
    // The group's companion of the last stamped step, as stamped_g11_ ...
    // for a pair: I = G V + i, and what the lead stamped on top of the
    // inductors' own companions, dG = G - diag(g_L) and di
    mutable std::vector<std::vector<Real>> group_g_, group_dg_;
    mutable std::vector<Real> group_i_, group_di_;

    std::string inductor1_name_;  // Name of L1
    std::string inductor2_name_;  // Name of L2
    Real k_;                      // Coupling coefficient (0 <= k <= 1)

    // Pointers to coupled inductors (set after circuit construction)
    const Device* L1_;
    const Device* L2_;

    // The coupled companion model of the last stamped step:
    // I1 = g11*V1 + g12*V2 + i1, I2 = g12*V1 + g22*V2 + i2, over a step dt.
    mutable bool stamped_ = false;
    mutable Real stamped_g11_ = 0.0;
    mutable Real stamped_g12_ = 0.0;
    mutable Real stamped_g22_ = 0.0;
    mutable Real stamped_i1_ = 0.0;
    mutable Real stamped_i2_ = 0.0;
    mutable Real stamped_dt_ = 0.0;
    // What this device stamped of it, on top of each inductor's own
    // companion: the diagonal conductances g11 - g_L1 and g22 - g_L2, the
    // coupling stamped_g12_ and the history currents i1 - i_L1 and
    // i2 - i_L2. accept_solution adds the current of these to the inductors.
    mutable Real stamped_dg11_ = 0.0;
    mutable Real stamped_dg22_ = 0.0;
    mutable Real stamped_di1_ = 0.0;
    mutable Real stamped_di2_ = 0.0;
};

} // namespace kirimaspice::devices

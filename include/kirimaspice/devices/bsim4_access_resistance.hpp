// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#pragma once

#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/mosfet_bsim4_params.hpp"

#include <memory>

namespace kirimaspice::devices {

/// External source or drain resistance in BSIM4 RDSMOD=1 (5.18–5.19).
/// A branch current lets the constitutive equation also represent R=0.
class BSIM4AccessResistance final : public Device {
public:
    BSIM4AccessResistance(DeviceId id, const std::string& name, NodeId contact, NodeId diffusion,
                          NodeId gate, NodeId bulk, BranchId branch, std::shared_ptr<const BSIM4Params> params,
                          bool source, Real polarity);
    const std::vector<NodeId>& nodes() const override { return nodes_; }
    std::vector<CurrentPath> current_paths(Flow) const override { return {{nodes_[0], nodes_[1]}}; }
    bool is_linear() const override { return false; }
    bool is_dynamic() const override { return false; }
    bool rhs_rows_covered_by_matrix() const override { return true; }

    void set_temperature(Real kelvin) override;
    void stamp_dc_linear(MNASystem& system, const DenseVector& x) const override;
    void stamp_dc_nonlinear(MNASystem& system, const DenseVector& x) const override;
    void stamp_transient(MNASystem& system, const DenseVector& x, Real, IntegrationMethod,
                         const BDFCoefficients*, const TR_BDF2_Coefficients*) const override;
    void stamp_ac(ComplexMNASystem& system, Real, const DenseVector& x) const override;
    std::vector<NoiseSource> get_noise_sources(const DenseVector& x, Real) const override;

private:
    struct Resistance {
        Real value, d_gate, d_bulk;
    };
    Resistance evaluate(const DenseVector& x) const;
    template<class Matrix>
    Real stamp(Matrix& matrix, std::size_t num_nodes, const DenseVector& x) const;

    std::vector<NodeId> nodes_;  // external contact, inner diffusion, gate, bulk
    BranchId branch_;
    std::shared_ptr<const BSIM4Params> params_;
    bool source_;
    Real polarity_, width_factor_, sheet_;
    Real temperature_ = 300.15, minimum_ = 0.0, variable_ = 0.0, flat_band_ = 0.0;
};

}  // namespace kirimaspice::devices

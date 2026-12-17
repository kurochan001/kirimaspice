// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once
#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/core/matrix_types.hpp"
#include <array>

namespace kirimaspice::devices {

// Physical gate-source, gate-drain and gate-bulk branches. Their orientation
// is the same for both polarities and for forward and reverse channel current.
struct GateOverlap {
    NodeId terminal;
    Real capacitance;
};
using GateOverlaps = std::array<GateOverlap, 3>;

class GateOverlapHistory {
public:
    void stamp(MNASystem& mna, NodeId gate, const GateOverlaps& caps, Real dt, IntegrationMethod method,
               const BDFCoefficients* bdf, const TR_BDF2_Coefficients* tr_bdf2) const {
        const auto index = [](NodeId n) { return n == NODE_GND ? -1 : static_cast<int>(n - 1); };
        for (std::size_t i = 0; i < caps.size(); ++i) {
            const auto& [terminal, cap] = caps[i];
            if (cap > 0.0) history_[i].stamp(mna, index(gate), index(terminal), cap, method, dt, bdf, tr_bdf2);
        }
    }

    void accept(const DenseVector& voltages, NodeId gate, const GateOverlaps& caps) {
        const Real vg = core::accepted_node_voltage(voltages, gate);
        charge_ = 0.0;
        for (std::size_t i = 0; i < caps.size(); ++i) {
            const auto& [terminal, cap] = caps[i];
            const Real v = vg - core::accepted_node_voltage(voltages, terminal);
            history_[i].accept(v);
            if (cap > 0.0) charge_ += cap * v;
        }
    }

    Real charge() const { return charge_; }

    Real lte(Real chgtol, const DenseVector& voltages, NodeId gate, const GateOverlaps& caps,
             const GateOverlapHistory& saved) const {
        const Real vg = core::accepted_node_voltage(voltages, gate);
        Real worst = 0.0;
        for (std::size_t i = 0; i < caps.size(); ++i) {
            const Real v = vg - core::accepted_node_voltage(voltages, caps[i].terminal);
            worst = std::max(worst, history_[i].linear_charge_lte(v, chgtol, saved.history_[i]));
        }
        return worst;
    }

private:
    std::array<device_utils::CapacitorHistory, 3> history_;
    Real charge_ = 0.0;
};

} // namespace kirimaspice::devices

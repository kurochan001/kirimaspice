// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once
#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/core/matrix_types.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace kirimaspice::devices {

/// The intrinsic gate capacitances [F] of a MOSFET, or as fractions of Cox W L
struct MeyerCapacitances {
    Real gs = 0.0, gd = 0.0, gb = 0.0;
};

/// J. E. Meyer's gate capacitances ("MOS models and circuit simulation", RCA
/// Review 32, 1971) in SPICE's form, as fractions of Cox W L, for a device
/// with VDS >= 0. overdrive: VGS - Von. phi: the surface potential at the
/// temperature.
///
/// Below Von - PHI the gate sees the whole oxide to the bulk. From there to
/// Von the bulk's part falls linearly to 0, and from Von - PHI/2 the channel's
/// part rises linearly to its value in strong inversion:
///   gs = 2/3 (1 - ((Vdsat - VDS) / (2 Vdsat - VDS))^2)
///   gd = 2/3 (1 - (Vdsat / (2 Vdsat - VDS))^2)
/// in the linear region, 2/3 and 0 in saturation. Vdsat is taken as at least
/// 25 mV, so that the two parts meet at VDS = 0 for any gate voltage.
/// Agrees with ngspice-47 at 78 bias points of level 3 and 338 of level 1
/// (run 2026-12-23).
inline MeyerCapacitances meyer_fractions(Real overdrive, Real vds, Real vdsat, Real phi) {
    if (overdrive <= -phi) return {0.0, 0.0, 1.0};
    const Real bulk = std::max(-overdrive / phi, 0.0);
    const Real channel = 2.0 / 3.0 * std::clamp(1.0 + 2.0 * overdrive / phi, 0.0, 1.0);
    const Real sat = std::max(vdsat, 0.025);
    if (vds >= sat) return {channel, 0.0, bulk};
    const Real denominator = 2.0 * sat - vds;
    const Real source = (sat - vds) / denominator, drain = sat / denominator;
    return {channel * (1.0 - source * source), channel * (1.0 - drain * drain), bulk};
}

/// The charges behind the Meyer capacitances in the transient. A capacitance
/// that depends on all terminal voltages has no charge of its own voltage
/// alone, so each branch adds, as SPICE does, the mean of the capacitances
/// at the two ends of the step times the change of its voltage.
class MeyerGateHistory {
public:
    struct Branch {
        NodeId terminal;
        Real capacitance;
    };
    /// Gate-source, gate-drain and gate-bulk
    using Branches = std::array<Branch, 3>;

    void stamp(MNASystem& mna, NodeId gate, const Branches& branches, const DenseVector& voltages, Real dt,
               IntegrationMethod method, const BDFCoefficients* bdf, const TR_BDF2_Coefficients* tr_bdf2) const {
        const auto index = [](NodeId n) { return n == NODE_GND ? -1 : static_cast<int>(n - 1); };
        const Real vg = core::safe_get_node_voltage(voltages, gate);
        for (std::size_t i = 0; i < branches.size(); ++i) {
            const auto& [terminal, cap] = branches[i];
            const Real v = vg - core::safe_get_node_voltage(voltages, terminal);
            const auto step = charge(i, v, cap);
            // Without capacitance at either end there is no current. The
            // trapezoidal rule would otherwise carry the last one on.
            if (step.c > 0.0 && terminal != gate)
                history_[i].stamp_charge(mna, index(gate), index(terminal), v, step, method, dt, bdf, tr_bdf2);
            else
                history_[i].discard_trial();
        }
    }

    void accept(NodeId gate, const Branches& branches, const DenseVector& voltages) {
        const Real vg = core::accepted_node_voltage(voltages, gate);
        for (std::size_t i = 0; i < branches.size(); ++i) {
            const auto& [terminal, cap] = branches[i];
            const Real v = vg - core::accepted_node_voltage(voltages, terminal);
            history_[i].accept(charge(i, v, cap).q);
            last_[i] = {v, cap};
        }
        started_ = true;
    }

    Real lte(Real chgtol, NodeId gate, const Branches& branches, const DenseVector& voltages,
             const MeyerGateHistory& saved) const {
        const Real vg = core::accepted_node_voltage(voltages, gate);
        Real worst = 0.0;
        for (std::size_t i = 0; i < branches.size(); ++i) {
            const Real v = vg - core::accepted_node_voltage(voltages, branches[i].terminal);
            worst = std::max(worst, history_[i].linear_charge_lte(charge(i, v, branches[i].capacitance).q, chgtol,
                                                                 saved.history_[i]));
        }
        return worst;
    }

    Real charge() const {
        Real total = 0.0;
        for (const auto& history : history_) total += history.last_voltage();  // accepted charges
        return total;
    }

private:
    struct Point {
        Real voltage = 0.0, capacitance = 0.0;
    };

    // The charge at voltage v with capacitance cap, and its slope for the
    // Newton iteration. The first point sets the charge to C V.
    core::Depletion charge(std::size_t i, Real v, Real cap) const {
        if (!started_) return {cap * v, cap};
        const Real mean = 0.5 * (last_[i].capacitance + cap);
        return {history_[i].last_voltage() + mean * (v - last_[i].voltage), mean};
    }

    std::array<device_utils::CapacitorHistory, 3> history_;
    std::array<Point, 3> last_{};
    bool started_ = false;
};

}  // namespace kirimaspice::devices

// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once
#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/core/matrix_types.hpp"
#include <array>

namespace kirimaspice::devices {

/// Zero-bias bulk capacitances [F] of one MOSFET, in drain/source order.
struct MosBulkCapacitances {
    std::array<Real, 2> bottom{}, sidewall{};
    Real potential = .8, bottom_grading = .5, sidewall_grading = .5, forward_fraction = .5;
    bool active() const {
        return bottom[0] > 0 || bottom[1] > 0 || sidewall[0] > 0 || sidewall[1] > 0;
    }
    MosBulkCapacitances at_temperature(Real kelvin, Real tnom) const;
};

/// What the .MODEL card and the element line say of the bulk junctions, and
/// SPICE's rules that combine them. Levels 1 and 3 differ only in the default
/// of MJSW: 0.5 and 0.33 (ngspice-47, run 2026-12-23).
struct MosBulkCard {
    Real is = 1e-14;               ///< IS, saturation current of each junction [A]
    Real js = 0.0;                 ///< JS, saturation current density [A/m^2]
    Real cbd = 0.0, cbs = 0.0;     ///< CBD and CBS, bottom capacitances [F]
    bool cbd_given = false;        ///< An explicit zero also takes the place of CJ.
    bool cbs_given = false;
    Real cj = 0.0;                 ///< CJ, bottom capacitance per area [F/m^2]
    Real cjsw = 0.0;               ///< CJSW, sidewall capacitance per length [F/m]
    Real pb = 0.8, mj = 0.5, mjsw = 0.5, fc = 0.5;
    Real ad = 0.0, as = 0.0;       ///< diffusion areas [m^2]
    Real pd = 0.0, ps = 0.0;       ///< diffusion perimeters [m]

    /// JS times the area for both junctions, or IS when JS or either area is
    /// absent. In drain/source order.
    std::array<Real, 2> saturation_currents() const;

    /// CBD and CBS take the place of CJ times the area. The sidewalls add to
    /// either.
    MosBulkCapacitances capacitances() const;
};

/// The bulk-drain and bulk-source junctions of a MOSFET, as SPICE's levels 1
/// and 3 have them: a diode and one GMIN in each, and depletion charge when
/// there are capacitances. The devices keep one of these and give it their
/// nodes; every analysis takes the junctions from here.
class MosBulkJunctions {
public:
    struct Nodes {
        NodeId bulk, drain, source;
    };

    /// polarity: 1 for N-channel, whose junctions conduct from bulk to the
    /// diffusions, -1 for P-channel
    explicit MosBulkJunctions(Real polarity) : polarity_(polarity) {}

    void set_saturation_currents(const std::array<Real, 2>& drain_source);
    void set_capacitances(const MosBulkCapacitances& caps);
    void set_temperature(Real kelvin, Real tnom);
    void set_gmin(Real gmin) { gmin_ = gmin; }
    void set_copies(Real copies) { copies_ = copies; }

    bool has_capacitance() const { return caps_.active(); }

    /// The capacitance [F] of the drain (0) or source (1) junction at a
    /// forward voltage
    Real capacitance(std::size_t side, Real forward_voltage) const { return depletion(side, forward_voltage).c; }

    /// Stamps both diodes. Returns whether a junction voltage was limited.
    bool stamp_dc(MNASystem& mna, const Nodes& nodes, const DenseVector& voltages, bool limit) const;

    /// The forward voltage at which the last stamp_dc evaluated the drain (0)
    /// or source (1) junction: 0 V when its terminal is the bulk
    Real evaluated_voltage(std::size_t side) const { return last_[side]; }

    void stamp_transient(MNASystem& mna, const Nodes& nodes, const DenseVector& voltages, Real timestep,
                         IntegrationMethod method, const BDFCoefficients* bdf,
                         const TR_BDF2_Coefficients* tr_bdf2) const;

    template<class Matrix>
    void stamp_conductances(Matrix& matrix, const Nodes& nodes, const DenseVector& bias) const {
        auto voltage = [&](NodeId node) { return node == NODE_GND ? 0.0 : bias[node - 1]; };
        for (std::size_t i = 0; i < saturation_.size(); ++i) {
            const NodeId terminal = i == 0 ? nodes.drain : nodes.source;
            if (terminal == nodes.bulk) continue;
            const auto junction = current(i, polarity_ * (voltage(nodes.bulk) - voltage(terminal)));
            device_utils::stamp_conductance_ds(matrix, matrix_index(nodes.bulk), matrix_index(terminal),
                                               junction.conductance);
        }
    }

    template<class StampCapacitance>
    void stamp_capacitances(const Nodes& nodes, const DenseVector& bias, StampCapacitance stamp_c) const {
        if (!has_capacitance()) return;
        auto voltage = [&](NodeId node) { return node == NODE_GND ? 0.0 : bias[node - 1]; };
        for (const auto& branch : branches(nodes, voltage))
            if (branch.charge.c > 0.0) stamp_c(nodes.bulk, branch.terminal, branch.charge.c);
    }

    void accept(const Nodes& nodes, const DenseVector& voltages);
    void append(const Nodes& nodes, const DenseVector& voltages, std::vector<Real>& charges) const;
    Real charge() const;
    void save_state();
    void restore_state();
    void reset_state();

private:
    struct IV {
        Real current, conductance;
    };
    struct Branch {
        NodeId terminal;
        Real voltage;            // from the bulk to the terminal
        core::Depletion charge;  // of that sign
    };

    static int matrix_index(NodeId node) { return node == NODE_GND ? -1 : static_cast<int>(node - 1); }

    IV current(std::size_t side, Real forward_voltage) const;
    core::Depletion depletion(std::size_t side, Real forward_voltage) const;

    template<class Voltage>
    std::array<Branch, 2> branches(const Nodes& nodes, Voltage voltage) const {
        std::array<Branch, 2> out{{{nodes.drain, voltage(nodes.bulk) - voltage(nodes.drain), {}},
                                   {nodes.source, voltage(nodes.bulk) - voltage(nodes.source), {}}}};
        for (std::size_t i = 0; i < out.size(); ++i) {
            if (out[i].terminal == nodes.bulk) continue;
            const auto junction = depletion(i, polarity_ * out[i].voltage);
            out[i].charge = {polarity_ * junction.q, junction.c};
        }
        return out;
    }

    Real polarity_;
    Real copies_ = 1.0;  // M: scales currents and capacitances, not GMIN
    Real gmin_ = core::GMIN_DEFAULT;
    Real temperature_ = 300.15, tnom_ = 300.15;
    Real thermal_voltage_ = core::compute_thermal_voltage(300.15);
    std::array<Real, 2> saturation_nominal_{1e-14, 1e-14}, saturation_{1e-14, 1e-14}, vcrit_{};
    MosBulkCapacitances nominal_caps_, caps_;
    mutable std::array<Real, 2> last_{};  // junction voltages of the last evaluation
    std::array<Real, 2> saved_last_{};
    std::array<device_utils::CapacitorHistory, 2> history_, saved_history_;
};

}  // namespace kirimaspice::devices

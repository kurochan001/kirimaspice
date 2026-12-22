// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "kirimaspice/devices/mosfet_junctions.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kirimaspice::devices {

MosBulkCapacitances MosBulkCapacitances::at_temperature(Real kelvin, Real tnom) const {
    auto scaled = *this;
    if (!active() || kelvin == tnom) return scaled;
    scaled.potential = core::junction_potential_at(potential, kelvin, tnom);
    if (!(scaled.potential > 0.0)) throw std::domain_error("MOSFET bulk junction potential must be positive");
    for (std::size_t i = 0; i < bottom.size(); ++i) {
        scaled.bottom[i] = core::depletion_capacitance_at(bottom[i], potential, scaled.potential,
                                                           bottom_grading, kelvin, tnom);
        scaled.sidewall[i] = core::depletion_capacitance_at(sidewall[i], potential, scaled.potential,
                                                             sidewall_grading, kelvin, tnom);
    }
    return scaled;
}

std::array<Real, 2> MosBulkCard::saturation_currents() const {
    if (js > 0.0 && ad > 0.0 && as > 0.0) return {ad * js, as * js};
    return {is, is};
}

MosBulkCapacitances MosBulkCard::capacitances() const {
    MosBulkCapacitances caps;
    caps.bottom = {cbd_given || cbd != 0.0 ? cbd : cj * ad, cbs_given || cbs != 0.0 ? cbs : cj * as};
    caps.sidewall = {cjsw * pd, cjsw * ps};
    caps.potential = pb;
    caps.bottom_grading = mj;
    caps.sidewall_grading = mjsw;
    caps.forward_fraction = fc;
    return caps;
}

void MosBulkJunctions::set_saturation_currents(const std::array<Real, 2>& drain_source) {
    if (drain_source[0] < 0 || drain_source[1] < 0)
        throw std::domain_error("MOSFET junction saturation current must be nonnegative");
    saturation_nominal_ = drain_source;
    set_temperature(temperature_, tnom_);
}

void MosBulkJunctions::set_capacitances(const MosBulkCapacitances& caps) {
    for (std::size_t i = 0; i < caps.bottom.size(); ++i) {
        if (caps.bottom[i] < 0.0 || caps.sidewall[i] < 0.0)
            throw std::domain_error("MOSFET bulk junction capacitances must be nonnegative");
    }
    if (caps.active() && (!(caps.potential > 0.0) || !(caps.forward_fraction < 1.0)))
        throw std::domain_error("MOSFET bulk junction requires PB > 0 and FC < 1");
    caps_ = caps.at_temperature(temperature_, tnom_);
    nominal_caps_ = caps;
    history_ = {};
    saved_history_ = {};
}

void MosBulkJunctions::set_temperature(Real kelvin, Real tnom) {
    caps_ = nominal_caps_.at_temperature(kelvin, tnom);
    temperature_ = kelvin;
    tnom_ = tnom;
    thermal_voltage_ = core::compute_thermal_voltage(kelvin);
    const Real ratio = std::exp(core::silicon_band_gap(tnom) / core::compute_thermal_voltage(tnom) -
                                core::silicon_band_gap(kelvin) / thermal_voltage_);
    for (std::size_t i = 0; i < saturation_.size(); ++i) {
        saturation_[i] = saturation_nominal_[i] * ratio;
        if (saturation_[i] > 0.0) vcrit_[i] = core::compute_vcrit(thermal_voltage_, saturation_[i]);
    }
}

MosBulkJunctions::IV MosBulkJunctions::current(std::size_t side, Real v) const {
    // The physical junction current scales with M. GMIN is one shunt per junction.
    const Real sat = copies_ * saturation_[side];
    const Real current = core::safe_exp_junction(v, thermal_voltage_, sat, -3.0);
    const Real slope = core::safe_exp_conductance(v, thermal_voltage_, sat / thermal_voltage_, 0.0, -3.0);
    return {current + gmin_ * v, slope + gmin_};
}

core::Depletion MosBulkJunctions::depletion(std::size_t side, Real v) const {
    const auto bottom = core::depletion(v, caps_.bottom[side], caps_.potential, caps_.bottom_grading,
                                        caps_.forward_fraction);
    const auto wall = core::depletion(v, caps_.sidewall[side], caps_.potential, caps_.sidewall_grading,
                                      caps_.forward_fraction);
    return {copies_ * (bottom.q + wall.q), copies_ * (bottom.c + wall.c)};
}

bool MosBulkJunctions::stamp_dc(MNASystem& mna, const Nodes& nodes, const DenseVector& voltages,
                                bool limit) const {
    auto voltage = [&](NodeId node) { return node == NODE_GND ? 0.0 : voltages[node - 1]; };
    bool limited = false;
    for (std::size_t i = 0; i < saturation_.size(); ++i) {
        const NodeId terminal = i == 0 ? nodes.drain : nodes.source;
        if (terminal == nodes.bulk) continue;
        const Real v = polarity_ * (voltage(nodes.bulk) - voltage(terminal));
        Real evaluated = v;
        if (limit && saturation_[i] > 0.0)
            evaluated = core::limit_junction_step(v, last_[i], thermal_voltage_, vcrit_[i]);
        limited |= evaluated != v;
        last_[i] = evaluated;
        const auto [i_junction, slope] = current(i, evaluated);
        const int body_row = matrix_index(nodes.bulk), contact_row = matrix_index(terminal);
        const Real offset = polarity_ * (i_junction - slope * evaluated);
        device_utils::stamp_conductance_ds(mna.G, body_row, contact_row, slope);
        if (body_row >= 0) mna.b[body_row] -= offset;
        if (contact_row >= 0) mna.b[contact_row] += offset;
    }
    return limited;
}

void MosBulkJunctions::stamp_transient(MNASystem& mna, const Nodes& nodes, const DenseVector& voltages,
                                       Real timestep, IntegrationMethod method, const BDFCoefficients* bdf,
                                       const TR_BDF2_Coefficients* tr_bdf2) const {
    if (!has_capacitance()) return;
    const auto junctions = branches(nodes, [&](NodeId n) { return core::safe_get_node_voltage(voltages, n); });
    for (std::size_t i = 0; i < junctions.size(); ++i) {
        const auto& b = junctions[i];
        if (b.charge.c > 0.0)
            history_[i].stamp_charge(mna, matrix_index(nodes.bulk), matrix_index(b.terminal), b.voltage,
                                     b.charge, method, timestep, bdf, tr_bdf2);
    }
}

void MosBulkJunctions::accept(const Nodes& nodes, const DenseVector& voltages) {
    if (!has_capacitance()) return;
    const auto junctions = branches(nodes, [&](NodeId n) { return core::accepted_node_voltage(voltages, n); });
    for (std::size_t i = 0; i < junctions.size(); ++i) history_[i].accept(junctions[i].charge.q);
}

Real MosBulkJunctions::lte(Real chgtol, const Nodes& nodes, const DenseVector& voltages) const {
    if (!has_capacitance()) return 0.0;
    Real worst = 0.0;
    const auto junctions = branches(nodes, [&](NodeId n) { return core::accepted_node_voltage(voltages, n); });
    for (std::size_t i = 0; i < junctions.size(); ++i)
        worst = std::max(worst, history_[i].linear_charge_lte(junctions[i].charge.q, chgtol, saved_history_[i]));
    return worst;
}

Real MosBulkJunctions::charge() const {
    Real total = 0.0;
    if (has_capacitance())
        for (const auto& history : history_) total += history.last_voltage();  // accepted charges
    return total;
}

void MosBulkJunctions::save_state() {
    saved_history_ = history_;
    saved_last_ = last_;
}

void MosBulkJunctions::restore_state() {
    history_ = saved_history_;
    last_ = saved_last_;
}

void MosBulkJunctions::reset_state() {
    history_ = {};
    saved_history_ = {};
    last_ = {};
    saved_last_ = {};
}

}  // namespace kirimaspice::devices

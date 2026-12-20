// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/devices/mosfet_level1.cpp
// Unified MOSFET Level 1 (Shichman-Hodges) template implementation
#include "kirimaspice/devices/mosfet_level1.hpp"
#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/core/device_utils.hpp"
#include <spdlog/spdlog.h>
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

template<Polarity P>
void MOSFET_Level1<P>::set_bulk_diode_currents(Real drain_is, Real source_is) {
    if (drain_is < 0 || source_is < 0)
        throw std::domain_error("MOSFET junction saturation current must be nonnegative");
    saturation_nominal_ = {drain_is, source_is};
    set_temperature(temperature_);
}

template<Polarity P>
typename MOSFET_Level1<P>::JunctionIV MOSFET_Level1<P>::bulk_current(std::size_t side, Real v) const {
    // The physical junction current scales with M. GMIN is one shunt per junction.
    const Real sat = copies_ * saturation_[side];
    const Real current = core::safe_exp_junction(v, thermal_voltage_, sat, -3.0);
    const Real slope = core::safe_exp_conductance(v, thermal_voltage_, sat / thermal_voltage_, 0.0, -3.0);
    return {current + junction_gmin_ * v, slope + junction_gmin_};
}

template<Polarity P>
void MOSFET_Level1<P>::set_bulk_capacitances(const MosBulkCapacitances& caps) {
    for (std::size_t i = 0; i < caps.bottom.size(); ++i) {
        if (caps.bottom[i] < 0.0 || caps.sidewall[i] < 0.0)
            throw std::domain_error("MOSFET bulk junction capacitances must be nonnegative");
    }
    if (caps.active() && (!(caps.potential > 0.0) || !(caps.forward_fraction < 1.0)))
        throw std::domain_error("MOSFET bulk junction requires PB > 0 and FC < 1");
    bulk_caps_ = caps.at_temperature(temperature_, tnom_);
    nominal_bulk_caps_ = caps;
    bulk_history_.resize(caps.active() ? 2 : 0);
    saved_bulk_history_ = bulk_history_;
}

template<Polarity P>
std::array<typename MOSFET_Level1<P>::BulkBranch, 2> MOSFET_Level1<P>::bulk_branches(Real vb, Real vd, Real vs) const {
    const auto& c = bulk_caps_;
    std::array<BulkBranch, 2> branches{{{drain(), vb - vd, {}}, {source(), vb - vs, {}}}};
    for (std::size_t i = 0; i < branches.size(); ++i) {
        auto& branch = branches[i];
        if (branch.terminal == bulk()) continue;
        const Real v = Traits::voltage_sign * branch.voltage;
        const auto bottom = core::depletion(v, c.bottom[i], c.potential, c.bottom_grading, c.forward_fraction);
        const auto side = core::depletion(v, c.sidewall[i], c.potential, c.sidewall_grading, c.forward_fraction);
        branch.charge = {Traits::voltage_sign * copies_ * (bottom.q + side.q), copies_ * (bottom.c + side.c)};
    }
    return branches;
}

template<Polarity P>
MOSFET_Level1<P>::MOSFET_Level1(DeviceId id, const std::string& name,
                                  NodeId drain, NodeId gate, NodeId source,
                                  Real kp, Real w, Real l, Real vth,
                                  Real cgso, Real cgdo, Real cgbo,
                                  Real kf, Real af, Real gamma,
                                  Real kt1, Real kt2, Real ute, Real tnom)
    : MOSFET_Base(id, name, (P == Polarity::N) ? DeviceType::MOSFET_N : DeviceType::MOSFET_P)
    , nodes_{drain, gate, source}
    , bulk_(source)
    , kp_(kp)
    , w_(w)
    , l_(l)
    , vth_(vth)
    , cgso_(cgso)
    , cgdo_(cgdo)
    , cgbo_(cgbo)
    , kf_(kf)
    , af_(af)
    , gamma_(gamma)
    , vth_tnom_(vth)
    , kp_tnom_(kp)
    , beta_(kp * w / l) {
    // Set temperature parameters on base class
    kt1_ = kt1;
    kt2_ = kt2;
    ute_ = ute;
    tnom_ = tnom;
    temperature_ = tnom;

    if (kp <= 0.0) {
        throw std::runtime_error("MOSFET process transconductance must be positive: " + name);
    }
    if (w <= 0.0) {
        throw std::runtime_error("MOSFET channel width must be positive: " + name);
    }
    if (l <= 0.0) {
        throw std::runtime_error("MOSFET channel length must be positive: " + name);
    }
    if (cgso < 0.0 || cgdo < 0.0 || cgbo < 0.0) {
        throw std::runtime_error("MOSFET overlap capacitance must be non-negative: " + name);
    }
    set_temperature(tnom);  // the values at TNOM, which set_temperature derives

    spdlog::debug("Created MOSFET_{} {} (D={}, G={}, S={}, Kp={:.6e}A/V², W={:.6e}m, L={:.6e}m, Vth={:.3f}V, β={:.6e}A/V²)",
                  Traits::type_string, name, drain, gate, source, kp_, w_, l_, vth_, beta_);
}

template<Polarity P>
void MOSFET_Level1<P>::set_threshold_voltage(Real vth) {
    vth_tnom_ = vth;  // VTO at TNOM, as set_parameter("VTO") takes it
    set_temperature(temperature_);
    spdlog::debug("{} set threshold voltage to {:.3f}V", name_, vth_);
}

template<Polarity P>
void MOSFET_Level1<P>::set_temperature(Real temp_kelvin) {
    if (temp_kelvin <= 0.0) {
        throw std::runtime_error("Temperature must be positive: " + name_);
    }
    bulk_caps_ = nominal_bulk_caps_.at_temperature(temp_kelvin, tnom_);
    temperature_ = temp_kelvin;
    thermal_voltage_ = core::compute_thermal_voltage(temp_kelvin);
    const Real ratio_is = std::exp(core::silicon_band_gap(tnom_) / core::compute_thermal_voltage(tnom_) -
                                   core::silicon_band_gap(temp_kelvin) / thermal_voltage_);
    for (std::size_t i = 0; i < saturation_.size(); ++i) {
        saturation_[i] = saturation_nominal_[i] * ratio_is;
        if (saturation_[i] > 0.0) junction_vcrit_[i] = core::compute_vcrit(thermal_voltage_, saturation_[i]);
    }

    // SPICE's level 1, with r = T/TNOM, the band gap
    // Eg(T) = 1.16 - 7.02e-4 T^2 / (T + 1108) and, with the reference
    // temperature 300.15 K, p(T) = -3 Vt(T) ln(T/300.15) + Eg(T) - Eg(300.15) T/300.15:
    //   KP(T)  = KP r^UTE (UTE = -1.5, SPICE's exponent)
    //   PHI(T) = r PHI + p(T) - r p(TNOM)
    //   Vbi(T) = VTO - GAMMA sqrt(PHI) + (PHI(T) - PHI)/2 +- (Eg(TNOM) - Eg(T))/2
    //   VTO(T) = Vbi(T) + GAMMA sqrt(PHI(T))
    // in the device's own terms (+ for N, - for P), the threshold at VBS
    // being Vbi(T) + GAMMA sqrt(PHI(T) - VBS) (threshold()). KT1 and KT2,
    // which only the C++ constructor gives (0 from a netlist), add
    // KT1 dT + KT2 dT^2 to the signed VTO. At T = TNOM each change is 0.
    constexpr Real type = (P == Polarity::N) ? 1.0 : -1.0;
    const Real ratio = temp_kelvin / tnom_;
    const Real dt = temp_kelvin - tnom_;
    const Real dvto_kt = kt1_ * dt + kt2_ * dt * dt;
    const auto threshold = core::mos_threshold_at(vth_tnom_ + dvto_kt, phi_tnom_, gamma_body_,
                                                  type, temp_kelvin, tnom_);
    phi_ = threshold.phi;
    vbi_eff_ = threshold.vbi;
    vth_ = threshold.vto;

    kp_ = kp_tnom_ * std::pow(ratio, ute_);
    beta_ = kp_ * w_ / l_;

    spdlog::debug("{} set temperature to {:.2f}K (VTO={:.4f}V, PHI={:.4f}V, KP={:.6e}A/V²)",
                  name_, temp_kelvin, vth_, phi_, kp_);
}

template<Polarity P>
void MOSFET_Level1<P>::set_parallel_multiplier(Real copies) {
    if (!(copies > 0.0) || !std::isfinite(copies)) {
        spdlog::warn("{}: MOSFET parallel multiplier M must be positive and finite; keeping {}", name_, copies_);
        return;
    }
    copies_ = copies;
}

template<Polarity P>
void MOSFET_Level1<P>::set_body(NodeId bulk, Real gamma, Real phi, Real lambda) {
    if (gamma < 0.0 || phi <= 0.0 || lambda < 0.0) {
        throw std::runtime_error("MOSFET level 1 needs GAMMA >= 0, PHI > 0 and LAMBDA >= 0: " + name_);
    }
    bulk_ = bulk;
    gamma_body_ = gamma;
    phi_tnom_ = phi;
    lambda_ = lambda;
    nodes_.resize(3);
    if (bulk != nodes_[2]) {
        nodes_.push_back(bulk);
    }
    set_temperature(temperature_);  // PHI(T) and VTO(T) with the new body
}

template<Polarity P>
void MOSFET_Level1<P>::set_oxide_thickness(Real tox) {
    if (!(tox > 0.0)) {
        throw std::runtime_error("MOSFET " + name_ + ": TOX must be above 0");
    }
    tox_ = tox;
}

template<Polarity P>
typename MOSFET_Level1<P>::Threshold MOSFET_Level1<P>::threshold(Real v_bs_eff) const {
    // Vbi + GAMMA sqrt(PHI - VBS), which is VTO + GAMMA (sqrt(PHI - VBS) -
    // sqrt(PHI)), at the present temperature (set_temperature); with the
    // body forward biased, the tangent of the square root at VBS = 0, not
    // below 0, as ngspice-47 gives (VTO 0.7 V, GAMMA 0.5, PHI 0.6 V:
    // 4.182331e-4 A at VBS = 0.3 V for the device of
    // tests/unit/test_mosfet_level1_spice.cpp)
    Real sarg = 0.0;
    Real dsarg = 0.0;
    if (v_bs_eff <= 0.0) {
        sarg = std::sqrt(phi_ - v_bs_eff);
        dsarg = -0.5 / sarg;
    } else {
        const Real sqrt_phi = std::sqrt(phi_);
        sarg = sqrt_phi - v_bs_eff / (2.0 * sqrt_phi);
        dsarg = -0.5 / sqrt_phi;
        if (sarg < 0.0) {
            sarg = 0.0;
            dsarg = 0.0;
        }
    }
    return {vbi_eff_ + gamma_body_ * sarg, gamma_body_ * dsarg};
}

template<Polarity P>
typename MOSFET_Level1<P>::ChannelCurrent MOSFET_Level1<P>::forward_current(Real v_gs_eff,
                                                                           Real v_ds_eff,
                                                                           Real v_bs_eff) const {
    // Shichman-Hodges with channel-length modulation (1 + LAMBDA VDS) in
    // both regions, as SPICE's level 1; gmb = -gm dVth/dVBS
    const Threshold th = threshold(v_bs_eff);
    const Real vov = v_gs_eff - th.vth;
    if (vov <= 0.0) {
        return {0.0, copies_ * gmin_default, copies_ * gmin_default, 0.0};  // cutoff
    }
    const Real vds = std::max(v_ds_eff, 0.0);
    const Real clm = 1.0 + lambda_ * vds;
    Real id, gm, gds;
    if (vds < vov) {
        const Real core = vov * vds - 0.5 * vds * vds;
        id = beta_ * core * clm;
        gm = beta_ * vds * clm;
        gds = beta_ * (vov - vds) * clm + beta_ * core * lambda_;
    } else {
        id = 0.5 * beta_ * vov * vov * clm;
        gm = beta_ * vov * clm;
        gds = 0.5 * beta_ * vov * vov * lambda_;
    }
    const Real gmb = -gm * th.dvth_dvbs;
    return {copies_ * id, copies_ * std::max(gm, gmin_default), copies_ * std::max(gds, gmin_default),
            copies_ * gmb};
}

template<Polarity P>
typename MOSFET_Level1<P>::Region MOSFET_Level1<P>::get_region(Real v_gs_eff, Real v_ds_eff) const {
    const Real vth_eff = threshold(0.0).vth;
    if (v_gs_eff < vth_eff) {
        return Region::CUTOFF;
    }
    return (v_ds_eff < v_gs_eff - vth_eff) ? Region::LINEAR : Region::SATURATION;
}

template<Polarity P>
Real MOSFET_Level1<P>::get_drain_current(Real v_gs_eff, Real v_ds_eff) const {
    return forward_current(v_gs_eff, v_ds_eff, 0.0).id;
}

template<Polarity P>
Real MOSFET_Level1<P>::get_transconductance(Real v_gs_eff, Real v_ds_eff) const {
    return forward_current(v_gs_eff, v_ds_eff, 0.0).gm;
}

template<Polarity P>
Real MOSFET_Level1<P>::get_output_conductance(Real v_gs_eff, Real v_ds_eff) const {
    return forward_current(v_gs_eff, v_ds_eff, 0.0).gds;
}

template<Polarity P>
void MOSFET_Level1<P>::stamp_terminal_gmin(MNASystem& mna) const {
    // Add small conductance gmin between each terminal pair for numerical stability
    NodeId nd = nodes_[0];  // Drain
    NodeId ng = nodes_[1];  // Gate
    NodeId ns = nodes_[2];  // Source
    const Real g = copies_ * gmin_default;

    // D-S conductance
    auto nd_idx = (nd == NODE_GND) ? -1 : static_cast<int>(nd - 1);
    auto ns_idx = (ns == NODE_GND) ? -1 : static_cast<int>(ns - 1);

    if (nd_idx >= 0) {
        mna.G.add_entry(nd_idx, nd_idx, g);
        if (ns_idx >= 0) {
            mna.G.add_entry(nd_idx, ns_idx, -g);
        }
    }
    if (ns_idx >= 0) {
        mna.G.add_entry(ns_idx, ns_idx, g);
        if (nd_idx >= 0) {
            mna.G.add_entry(ns_idx, nd_idx, -g);
        }
    }

    // G-S conductance
    auto ng_idx = (ng == NODE_GND) ? -1 : static_cast<int>(ng - 1);

    if (ng_idx >= 0) {
        mna.G.add_entry(ng_idx, ng_idx, g);
        if (ns_idx >= 0) {
            mna.G.add_entry(ng_idx, ns_idx, -g);
        }
    }
    if (ns_idx >= 0) {
        mna.G.add_entry(ns_idx, ns_idx, g);
        if (ng_idx >= 0) {
            mna.G.add_entry(ns_idx, ng_idx, -g);
        }
    }
}

template<Polarity P>
typename MOSFET_Level1<P>::ChannelCurrent MOSFET_Level1<P>::channel_current(Real v_gs_eff,
                                                                           Real v_ds_eff,
                                                                           Real v_bs_eff) const {
    if (v_ds_eff >= 0.0) {
        return forward_current(v_gs_eff, v_ds_eff, v_bs_eff);
    }
    // Reverse mode: the source acts as the drain. With VGD = VGS - VDS,
    // VSD = -VDS and VBD = VBS - VDS, id = -Id(VGD, VSD, VBD), so
    // d id/d VGS = -gm', d id/d VBS = -gmb' and d id/d VDS = gm' + gds' + gmb'.
    const ChannelCurrent r = forward_current(v_gs_eff - v_ds_eff, -v_ds_eff, v_bs_eff - v_ds_eff);
    return {-r.id, -r.gm, r.gm + r.gds + r.gmb, -r.gmb};
}

template<Polarity P>
void MOSFET_Level1<P>::stamp_dc_nonlinear(MNASystem& mna,
                                           const DenseVector& node_voltages) const {
    NodeId nd = nodes_[0];  // Drain
    NodeId ng = nodes_[1];  // Gate
    NodeId ns = nodes_[2];  // Source

    const NodeId nb = bulk_;

    // Get terminal voltages
    Real vd = (nd == NODE_GND) ? 0.0 : node_voltages[nd - 1];
    Real vg = (ng == NODE_GND) ? 0.0 : node_voltages[ng - 1];
    Real vs = (ns == NODE_GND) ? 0.0 : node_voltages[ns - 1];
    Real vb = (nb == NODE_GND) ? 0.0 : node_voltages[nb - 1];

    // Compute effective voltages based on polarity
    Real v_gs_eff, v_ds_eff;
    compute_effective_voltages(vd, vg, vs, v_gs_eff, v_ds_eff);
    const Real v_bs_eff = effective_vbs(vb, vs);

    // Limit the steps from the last evaluation as SPICE's level 1 does: VGS
    // in forward mode, VGD in reverse mode (core::limit_fet_gate_step), and
    // VDS (core::limit_fet_drain_step); the device is evaluated and
    // linearized at the limited voltages, which equal the iterate at
    // convergence
    if (enable_voltage_limiting_) {
        const Real vth = threshold(v_bs_eff).vth;
        const Real vgs_in = v_gs_eff, vds_in = v_ds_eff;
        // A voltage is derived again only where a limit moved it, so that an
        // unlimited iterate keeps its exact value
        if (vds_last_eval_ >= 0.0) {
            const Real vgs = core::limit_fet_gate_step(vgs_in, vgs_last_eval_, vth);
            const Real vds = (vgs != vgs_in) ? vgs - (vgs_in - vds_in) : vds_in;
            v_gs_eff = vgs;
            v_ds_eff = core::limit_fet_drain_step(vds, vds_last_eval_);
        } else {
            const Real vgd_in = vgs_in - vds_in;
            const Real vgd = core::limit_fet_gate_step(vgd_in, vgs_last_eval_ - vds_last_eval_, vth);
            const Real vds = (vgd != vgd_in) ? vgs_in - vgd : vds_in;
            v_ds_eff = core::limit_fet_drain_step(vds, vds_last_eval_);
            v_gs_eff = (vgd != vgd_in || v_ds_eff != vds_in) ? vgd + v_ds_eff : vgs_in;
        }
        limited_in_last_stamp_ = (v_gs_eff != vgs_in || v_ds_eff != vds_in);
    } else {
        limited_in_last_stamp_ = false;
    }
    vgs_last_eval_ = v_gs_eff;
    vds_last_eval_ = v_ds_eff;

    // Calculate drain current and small-signal parameters (physical values)
    const ChannelCurrent cc = channel_current(v_gs_eff, v_ds_eff, v_bs_eff);
    Real id_physical = cc.id;
    Real gm = cc.gm;
    Real gds = cc.gds;
    Real gmb = cc.gmb;

    // Convert to MNA convention
    // For N-channel: id_mna = id_physical (drain to source is positive)
    // For P-channel: id_mna = -id_physical (current direction reversal for MNA)
    Real id = Traits::current_sign * id_physical;

    // Equivalent current source (for Newton-Raphson)
    // The linearization uses effective voltages, but MNA stamps use terminal voltages
    // For N-channel: Id = gm × (Vg - Vs) + gds × (Vd - Vs) + id_eq
    // For P-channel: -Id = gm × (Vs - Vg) + gds × (Vs - Vd) + id_eq
    //                Id = -gm × (Vs - Vg) - gds × (Vs - Vd) - id_eq
    //                   = gm × (Vg - Vs) + gds × (Vd - Vs) - id_eq
    // So we can use the same stamping pattern with adjusted id_eq

    Real id_eq;
    if constexpr (P == Polarity::N) {
        id_eq = id - gm * v_gs_eff - gds * v_ds_eff - gmb * v_bs_eff;
    } else {
        // For P-channel: id_mna = -id_physical
        // The equivalent current is computed from physical current and effective voltages
        // id_eq = id_mna - gm × (Vg - Vs) - gds × (Vd - Vs)
        //       = -id_physical - gm × (-(Vs - Vg)) - gds × (-(Vs - Vd))
        //       = -id_physical + gm × v_gs_eff + gds × v_ds_eff
        id_eq = id + gm * v_gs_eff + gds * v_ds_eff + gmb * v_bs_eff;
    }

    Region region = get_region(v_gs_eff, v_ds_eff);
    const char* region_str = (region == Region::CUTOFF) ? "CUTOFF" :
                             (region == Region::LINEAR) ? "LINEAR" : "SATURATION";

    spdlog::trace("{} stamp_nonlinear: V_gs_eff={:.6f}V, V_ds_eff={:.6f}V, Id={:.6e}A, gm={:.6e}S, gds={:.6e}S, region={}",
                 name_, v_gs_eff, v_ds_eff, id, gm, gds, region_str);

    stamp_channel_jacobian(mna.G, cc);
    const int nd_idx = matrix_index(nd), ns_idx = matrix_index(ns);
    // Stamp RHS (equivalent current source)
    if (nd_idx >= 0) {
        mna.b[nd_idx] -= id_eq;
    }
    if (ns_idx >= 0) {
        mna.b[ns_idx] += id_eq;
    }
    for (std::size_t i = 0; i < saturation_.size(); ++i) {
        const NodeId terminal = i == 0 ? nd : ns;
        if (terminal == nb) continue;
        const Real v = Traits::voltage_sign * (vb - (i == 0 ? vd : vs));
        Real evaluated = v;
        if (enable_voltage_limiting_ && saturation_[i] > 0.0) {
            evaluated = core::limit_junction_step(v, junction_last_[i], thermal_voltage_, junction_vcrit_[i]);
        }
        limited_in_last_stamp_ |= evaluated != v;
        junction_last_[i] = evaluated;
        const auto [current, slope] = bulk_current(i, evaluated);
        const int body_row = matrix_index(nb), contact_row = matrix_index(terminal);
        const Real offset = Traits::voltage_sign * (current - slope * evaluated);
        device_utils::stamp_conductance_ds(mna.G, body_row, contact_row, slope);
        if (body_row >= 0) mna.b[body_row] -= offset;
        if (contact_row >= 0) mna.b[contact_row] += offset;
    }
}

template<Polarity P>
void MOSFET_Level1<P>::stamp_transient(MNASystem& mna,
                                        const DenseVector& node_voltages,
                                        Real timestep,
                                        IntegrationMethod method,
                                        const BDFCoefficients* bdf_coef,
                                        const TR_BDF2_Coefficients* tr_bdf2_coef) const {
    stamp_dc_nonlinear(mna, node_voltages);
    overlap_history_.stamp(mna, gate(), overlaps(), timestep, method, bdf_coef, tr_bdf2_coef);
    if (!bulk_caps_.active()) return;
    auto voltage = [&](NodeId n) { return core::safe_get_node_voltage(node_voltages, n); };
    const auto branches = bulk_branches(voltage(bulk()), voltage(drain()), voltage(source()));
    for (std::size_t i = 0; i < branches.size(); ++i) {
        const auto& b = branches[i];
        if (b.charge.c > 0.0)
            bulk_history_[i].stamp_charge(mna, matrix_index(bulk()), matrix_index(b.terminal), b.voltage,
                                          b.charge, method, timestep, bdf_coef, tr_bdf2_coef);
    }
}

template<Polarity P>
Real MOSFET_Level1<P>::get_gate_source_capacitance(Real /*v_gs_eff*/, Real /*v_ds_eff*/) const {
    return overlaps()[0].capacitance;
}

template<Polarity P>
Real MOSFET_Level1<P>::get_gate_drain_capacitance(Real /*v_gs_eff*/, Real /*v_ds_eff*/) const {
    return overlaps()[1].capacitance;
}

template<Polarity P>
void MOSFET_Level1<P>::stamp_ac(ComplexMNASystem& sys, Real omega,
                                 const DenseVector& dc_solution) const {
    stamp_small_signal(sys.Y, dc_solution, [&](NodeId a, NodeId b, Real capacitance) {
        device_utils::stamp_complex_conductance_ds(sys.Y, matrix_index(a), matrix_index(b),
                                                  Complex(0, omega * capacitance));
    });
}

template<Polarity P>
std::vector<NoiseSource> MOSFET_Level1<P>::get_noise_sources(const DenseVector& dc_solution,
                                                               Real frequency) const {
    std::vector<NoiseSource> sources;

    NodeId drain_node = nodes_[0];
    NodeId gate_node = nodes_[1];
    NodeId source_node = nodes_[2];

    Real V_d = (drain_node == NODE_GND) ? 0.0 : dc_solution[drain_node - 1];
    Real V_g = (gate_node == NODE_GND) ? 0.0 : dc_solution[gate_node - 1];
    Real V_s = (source_node == NODE_GND) ? 0.0 : dc_solution[source_node - 1];

    const Real V_b = (bulk_ == NODE_GND) ? 0.0 : dc_solution[bulk_ - 1];

    Real v_gs_eff, v_ds_eff;
    compute_effective_voltages(V_d, V_g, V_s, v_gs_eff, v_ds_eff);

    const ChannelCurrent cc = channel_current(v_gs_eff, v_ds_eff, effective_vbs(V_b, V_s));
    // Independent copies add in noise power. Evaluate the unit model first.
    const Real I_d = std::abs(cc.id) / copies_;
    const Real g_m = std::abs(cc.gm) / copies_;

    constexpr Real gm_threshold = 1e-15;

    // Channel thermal noise, 4kT gamma gm at the device's temperature
    // (set_temperature), as SPICE takes the circuit's
    if (g_m > gm_threshold) {
        Real I_n_th_squared = 4.0 * k_boltzmann * temperature_ * gamma_ * g_m;

        NoiseSource thermal;
        thermal.name = name_ + "_thermal";
        thermal.node_p = drain_node;
        thermal.node_n = source_node;
        thermal.spectral_density = copies_ * I_n_th_squared;
        thermal.is_current = true;

        sources.push_back(thermal);
    }

    // Flicker noise, SPICE's level 1 as ngspice-45.2 has it by default (its
    // NLEV 2 and 3): KF gm^2 / (Cox W L f^AF), Cox = 3.9 eps0 / TOX
    // (set_oxide_thickness), none where no current flows
    constexpr Real I_threshold = 1e-15;

    if (kf_ > 0.0 && std::abs(I_d) > I_threshold && frequency > 0.0) {
        const Real cox = core::OXIDE_PERMITTIVITY / tox_;
        Real I_n_f_squared = kf_ * g_m * g_m / (cox * w_ * l_ * std::pow(frequency, af_));

        NoiseSource flicker;
        flicker.name = name_ + "_flicker";
        flicker.node_p = drain_node;
        flicker.node_n = source_node;
        flicker.spectral_density = copies_ * I_n_f_squared;
        flicker.is_current = true;

        sources.push_back(flicker);
    }

    return sources;
}

template<Polarity P>
void MOSFET_Level1<P>::save_state() {
    saved_overlap_history_ = overlap_history_;
    saved_bulk_history_ = bulk_history_;
    saved_junction_last_ = junction_last_;
    vgs_last_eval_saved_ = vgs_last_eval_;
    vds_last_eval_saved_ = vds_last_eval_;
}

template<Polarity P>
void MOSFET_Level1<P>::restore_state() {
    overlap_history_ = saved_overlap_history_;
    bulk_history_ = saved_bulk_history_;
    junction_last_ = saved_junction_last_;
    vgs_last_eval_ = vgs_last_eval_saved_;
    vds_last_eval_ = vds_last_eval_saved_;
}

template<Polarity P>
void MOSFET_Level1<P>::reset_state() {
    overlap_history_ = {};
    saved_overlap_history_ = {};
    for (auto& h : bulk_history_) h.reset();
    saved_bulk_history_ = bulk_history_;
    junction_last_ = {};
    saved_junction_last_ = {};
    vgs_last_eval_ = vds_last_eval_ = 0.0;
    vgs_last_eval_saved_ = vds_last_eval_saved_ = 0.0;
    limited_in_last_stamp_ = false;
}

template<Polarity P>
void MOSFET_Level1<P>::accept_solution(const DenseVector& node_voltages) {
    overlap_history_.accept(node_voltages, gate(), overlaps());
    if (!bulk_caps_.active()) return;
    auto voltage = [&](NodeId n) { return core::accepted_node_voltage(node_voltages, n); };
    const auto branches = bulk_branches(voltage(bulk()), voltage(drain()), voltage(source()));
    for (std::size_t i = 0; i < branches.size(); ++i) bulk_history_[i].accept(branches[i].charge.q);
}

template<Polarity P>
Real MOSFET_Level1<P>::get_physical_lte(Real chgtol, const DenseVector& node_voltages) const {
    Real worst = overlap_history_.lte(chgtol, node_voltages, gate(), overlaps(), saved_overlap_history_);
    if (!bulk_caps_.active()) return worst;
    auto voltage = [&](NodeId n) { return core::accepted_node_voltage(node_voltages, n); };
    const auto branches = bulk_branches(voltage(bulk()), voltage(drain()), voltage(source()));
    for (std::size_t i = 0; i < branches.size(); ++i)
        worst = std::max(worst, bulk_history_[i].linear_charge_lte(branches[i].charge.q, chgtol, saved_bulk_history_[i]));
    return worst;
}

template<Polarity P>
std::optional<Real> MOSFET_Level1<P>::get_parameter(const std::string& param_name) const {
    if (param_name == "KP" || param_name == "kp") {
        return kp_tnom_;
    } else if (param_name == "VTO" || param_name == "vto" ||
               param_name == "VTH" || param_name == "vth") {
        return vth_tnom_;
    } else if (param_name == "W" || param_name == "w") {
        return w_;
    } else if (param_name == "L" || param_name == "l") {
        return l_;
    }

    return std::nullopt;
}

template<Polarity P>
bool MOSFET_Level1<P>::set_parameter(const std::string& param_name, Real value) {
    if (param_name == "KP" || param_name == "kp") {
        if (value <= 0.0) {
            spdlog::warn("MOSFET_{} {}: KP must be positive (got {}), not updated",
                        Traits::type_string, name_, value);
            return false;
        }
        kp_tnom_ = value;
        set_temperature(temperature_);  // KP(T) and beta
        spdlog::trace("MOSFET_{} {}: set KP = {} A/V², beta = {} A/V²",
                     Traits::type_string, name_, kp_tnom_, beta_);
        return true;
    } else if (param_name == "VTO" || param_name == "vto" ||
               param_name == "VTH" || param_name == "vth") {
        vth_tnom_ = value;
        set_temperature(temperature_);  // VTO(T)
        spdlog::trace("MOSFET_{} {}: set VTO = {} V", Traits::type_string, name_, vth_tnom_);
        return true;
    } else if (param_name == "W" || param_name == "w") {
        if (value <= 0.0) {
            spdlog::warn("MOSFET_{} {}: W must be positive (got {}), not updated",
                        Traits::type_string, name_, value);
            return false;
        }
        w_ = value;
        beta_ = kp_ * w_ / l_;
        return true;
    } else if (param_name == "L" || param_name == "l") {
        if (value <= 0.0) {
            spdlog::warn("MOSFET_{} {}: L must be positive (got {}), not updated",
                        Traits::type_string, name_, value);
            return false;
        }
        l_ = value;
        beta_ = kp_ * w_ / l_;
        return true;
    }

    return false;
}

template<Polarity P>
std::vector<std::string> MOSFET_Level1<P>::get_perturbable_parameters() const {
    return {"KP", "VTO", "W", "L"};
}

// Explicit template instantiations
template class MOSFET_Level1<Polarity::N>;
template class MOSFET_Level1<Polarity::P>;

} // namespace kirimaspice::devices

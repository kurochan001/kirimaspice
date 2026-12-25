// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/devices/mosfet_level3.cpp
// Unified MOSFET Level 3 template implementation
#include "kirimaspice/devices/mosfet_level3.hpp"
#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/devices/mosfet_noise.hpp"
#include <spdlog/spdlog.h>
#include <cmath>
#include <algorithm>

namespace kirimaspice::devices {

template<Polarity P>
MOSFET_Level3<P>::MOSFET_Level3(DeviceId id, const std::string& name,
                                 NodeId drain, NodeId gate, NodeId source, NodeId bulk,
                                 const MOSFETLevel3Params& params)
    : Device(id, name, device_type)
    , nodes_{drain, gate, source, bulk}
    , params_(params)
    , temperature_(params.tnom)
    , cox_(0.0)
    , beta_(0.0)
    , fs_(0.0)
{
    // Validate parameters
    if (!params_.validate()) {
        throw std::runtime_error("MOSFET_Level3: Invalid parameters for " + name);
    }

    // Calculate derived parameters
    Real leff = params_.get_leff();
    Real weff = params_.get_weff();

    // Oxide capacitance per unit area: Cox = εox / tox [F/m^2]
    cox_ = eps_ox / params_.tox;

    // Surface potential coefficient (for body effect)
    // fs = sqrt(2 × q × εsi × Nsub) / Cox
    if (params_.nsub > 0.0) {
        Real nsub_si = params_.nsub * 1e6;  // cm^-3 → m^-3
        fs_ = std::sqrt(2.0 * q_electron * eps_si * nsub_si) / cox_;
    } else {
        fs_ = 0.0;
    }

    // PHI, GAMMA and VTO that the card does not give follow from NSUB (and
    // TPG, NSS): PHI = 2 Vt ln(NSUB / ni) with ni = 1.45e10 cm^-3, GAMMA =
    // sqrt(2 q epsSi NSUB) / Cox, VTO = VFB + TYPE (GAMMA sqrt(PHI) + PHI)
    // with VFB = PHIms - q NSS / Cox
    const Real vt_nom = k_boltzmann * params_.tnom / q_electron;
    const Real nsub_si = params_.nsub * 1e6;
    phi_tnom_ = params_.phi;
    if (!params_.phi_given && nsub_si > 1.45e16) {
        phi_tnom_ = std::max(0.1, 2.0 * vt_nom * std::log(nsub_si / 1.45e16));
    }
    gamma_ = params_.gamma;
    if (!params_.gamma_given && nsub_si > 0.0) {
        gamma_ = std::sqrt(2.0 * eps_si * q_electron * nsub_si) / cox_;
    }
    xd_ = (nsub_si > 0.0) ? std::sqrt(2.0 * eps_si / (q_electron * nsub_si)) : 0.0;
    junctions_.set_copies(params_.copies);
    junctions_.set_saturation_currents(params_.saturation_currents());
    junctions_.set_capacitances(params_.capacitances());
    set_temperature(params_.tnom);
    sigma_ = params_.eta * 8.15e-22 / (cox_ * leff * leff * leff);
    narrow_factor_ = params_.delta * 0.5 * 3.14159265358979323846 * eps_si / cox_;

    spdlog::debug("Created MOSFET_Level3 {} ({}-channel) (D={}, G={}, S={}, B={}, "
                 "W={:.3e}m, L={:.3e}m, Leff={:.3e}m, Weff={:.3e}m, "
                 "Cox={:.3e}F/m^2, β={:.3e}A/V^2)",
                 name, Traits::type_string, drain, gate, source, bulk,
                 params_.w, params_.l, leff, weff, cox_, beta_);
}

template<Polarity P>
Real MOSFET_Level3<P>::nominal_threshold() const {
    if (params_.vto_given || params_.nsub <= 0.0) return params_.vto;
    constexpr Real type = (P == Polarity::N) ? 1.0 : -1.0;
    const Real tnom = params_.tnom;
    const Real egfet = 1.16 - 7.02e-4 * tnom * tnom / (tnom + 1108.0);
    // The gate work function is 3.2 V for aluminium (TPG = 0), and for
    // silicon 3.25 V plus Eg when its type is the substrate's opposite.
    const Real wkfng = (params_.tpg == 0.0) ? 3.2 : 3.25 + 0.5 * egfet * (1.0 - type * params_.tpg);
    const Real phims = wkfng - (3.25 + 0.5 * egfet + type * 0.5 * phi_tnom_);
    const Real vfb = phims - q_electron * params_.nss * 1e4 / cox_;
    return vfb + type * (gamma_ * std::sqrt(phi_tnom_) + phi_tnom_);
}

template<Polarity P>
Real MOSFET_Level3<P>::process_transconductance() const {
    // KP when the card gives it, as in SPICE, and UO Cox otherwise (UO in
    // cm^2/Vs)
    return (params_.kp > 0.0) ? params_.kp : params_.uo * 1e-4 * cox_;
}

template<Polarity P>
void MOSFET_Level3<P>::set_temperature(Real temp_kelvin) {
    if (!(temp_kelvin > 0.0) || !(params_.tnom > 0.0))
        throw std::runtime_error("MOSFET temperature must be above absolute zero: " + name_);
    temperature_ = temp_kelvin;
    const Real mobility_scale = std::pow(temp_kelvin / params_.tnom, -1.5);
    mobility_ = params_.uo * 1e-4 * mobility_scale;
    beta_ = process_transconductance() * (params_.get_weff() / params_.get_leff()) * mobility_scale;
    constexpr Real type = P == Polarity::N ? 1.0 : -1.0;
    const auto threshold = core::mos_threshold_at(nominal_threshold(), phi_tnom_, gamma_, type,
                                                  temp_kelvin, params_.tnom);
    phi_ = threshold.phi;
    vbi_ = threshold.vbi;
    junctions_.set_temperature(temp_kelvin, params_.tnom);
}

// The SPICE level 3 MOSFET, written from its published equations (A.
// Vladimirescu and S. Liu, "The Simulation of MOS Integrated Circuits Using
// SPICE2", UCB/ERL M80/7, 1980) in the N-channel form; a P-channel device
// takes VSG, VSD and VSB and TYPE VTO.

template<Polarity P>
template<typename T>
void MOSFET_Level3<P>::body_potential(const T& vbs, T& sqphbs, T& phibs) const {
    using std::sqrt;
    if (vbs <= 0.0) {
        phibs = phi_ - vbs;
        sqphbs = sqrt(phibs);
    } else {
        // forward bias: sqrt(PHI) / (1 + VBS / (2 PHI)), which keeps PHI - VBS positive
        sqphbs = std::sqrt(phi_) / (1.0 + vbs / (phi_ + phi_));
        phibs = sqphbs * sqphbs;
    }
}

template<Polarity P>
template<typename T>
T MOSFET_Level3<P>::short_channel_factor(const T& sqphbs) const {
    using std::sqrt;
    // Fs = 1 - XJ / Leff ((LD + Wc) / XJ sqrt(1 - (Wp / (XJ + Wp))^2) - LD / XJ),
    // with Wp = Xd sqrt(PHI - VBS) and Wc / XJ a quadratic in Wp / XJ
    if (params_.xj <= 0.0 || xd_ <= 0.0) {
        return 1.0;
    }
    const T wponxj = xd_ * sqphbs / params_.xj;
    const Real djonxj = params_.ld / params_.xj;
    const T wconxj = 0.0631353 + 0.8013292 * wponxj - 0.01110777 * wponxj * wponxj;
    const T argc = wponxj / (1.0 + wponxj);
    return 1.0 - params_.xj / params_.get_leff() *
                     ((wconxj + djonxj) * sqrt(1.0 - argc * argc) - djonxj);
}

template<Polarity P>
template<typename T>
typename MOSFET_Level3<P>::template PointOf<T> MOSFET_Level3<P>::evaluate_forward(const T& vgs, const T& vds,
                                                                                  const T& vbs) const {
    using std::exp;
    using std::max;
    using std::min;
    using std::sqrt;
    PointOf<T> out;
    const Real leff = params_.get_leff();
    const Real weff = params_.get_weff();
    const Real vt = k_boltzmann * temperature_ / q_electron;

    // Threshold: Vbi - SIGMA VDS + GAMMA Fs sqrt(PHI - VBS) + Fn (PHI - VBS)
    T sqphbs = 0.0, phibs = 0.0;
    body_potential(vbs, sqphbs, phibs);
    const T gammas = gamma_ * short_channel_factor(sqphbs);
    const Real fnarrow = narrow_factor_ / weff;
    const T fbody = 0.25 * gammas / sqphbs + fnarrow;  // Fb
    out.vth = vbi_ - sigma_ * vds + gammas * sqphbs + fnarrow * phibs;

    // Weak inversion (NFS > 0): below von = Vth + n Vt the current falls as
    // exp((VGS - von) / (n Vt)), n = 1 + q NFS / Cox + Cd / Cox
    T vgsx = vgs;
    T xn = 1.0;
    out.von = out.vth;
    if (params_.nfs > 0.0) {
        xn = 1.0 + q_electron * params_.nfs * 1e4 / cox_ +
             (gammas * sqphbs + fnarrow * phibs) / (phibs + phibs);
        out.von = out.vth + vt * xn;
        vgsx = max(vgs, out.von);
    } else if (vgs <= out.vth) {
        return out;
    }

    // Mobility THETA degrades, and the saturation voltage, with VMAX
    const T vov = vgsx - out.vth;
    const T fgate = 1.0 / (1.0 + params_.theta * vov);
    const T us = mobility_ * fgate;
    const T vsat = vov / (1.0 + fbody);
    T vdsc = 0.0;
    if (params_.vmax > 0.0) {
        vdsc = leff * params_.vmax / us;
        out.vdsat = vsat + vdsc - sqrt(vsat * vsat + vdsc * vdsc);
    } else {
        out.vdsat = vsat;
    }

    const bool modulates_length = params_.kappa > 0.0 && xd_ > 0.0;
    out.beyond_vdsat = modulates_length ? vds - out.vdsat : T(0.0);

    // Current at min(VDS, Vdsat): beta (Vov - (1 + Fb) VDS / 2) VDS, divided
    // by 1 + VDS / Vdsc with VMAX
    const T vdsx = min(vds, out.vdsat);
    const T fdrain = (params_.vmax > 0.0) ? 1.0 / (1.0 + vdsx / vdsc) : T(1.0);
    const T beta = beta_ * fgate;
    T ids = beta * fdrain * (vov - 0.5 * (1.0 + fbody) * vdsx) * vdsx;

    // Channel-length modulation above Vdsat: Ids / (1 - dL / Leff), with
    // dL = Xd sqrt(KAPPA (VDS - Vdsat)), or with VMAX
    // dL = sqrt((Ep Xd^2 / 2)^2 + KAPPA Xd^2 (VDS - Vdsat)) - Ep Xd^2 / 2,
    // Ep = Idsat / (Gdsat Leff); dL above Leff / 2 is limited to
    // Leff - Leff^2 / (4 dL)
    if (modulates_length && vds > out.vdsat) {
        const Real alpha = xd_ * xd_;
        T delxl = 0.0;
        if (params_.vmax > 0.0) {
            const T gdsat = max(ids * (1.0 - fdrain) / vdsc, T(1e-12));
            const T emax = ids / (leff * gdsat);
            const T a = 0.5 * emax * alpha;
            delxl = sqrt(a * a + params_.kappa * alpha * (vds - out.vdsat)) - a;
        } else {
            delxl = sqrt(params_.kappa * (vds - out.vdsat) * alpha);
        }
        if (delxl > 0.5 * leff) {
            delxl = leff - leff * leff / (4.0 * delxl);
        }
        ids = ids / (1.0 - delxl / leff);
    }

    if (params_.nfs > 0.0 && vgs < out.von) {
        ids *= exp((vgs - out.von) / (vt * xn));
    }
    out.ids = ids;
    return out;
}

template<Polarity P>
Real MOSFET_Level3<P>::get_threshold_voltage(Real v_bs_eff) const {
    Real sqphbs = 0.0, phibs = 0.0;
    body_potential(v_bs_eff, sqphbs, phibs);
    const Real gammas = gamma_ * short_channel_factor(sqphbs);
    return vbi_ + gammas * sqphbs + narrow_factor_ / params_.get_weff() * phibs;
}

template<Polarity P>
typename MOSFET_Level3<P>::Region MOSFET_Level3<P>::get_region(Real v_gs_eff, Real v_ds_eff, Real v_bs_eff) const {
    if (v_ds_eff < 0.0) {
        return get_region(v_gs_eff - v_ds_eff, -v_ds_eff, v_bs_eff - v_ds_eff);
    }
    const Point point = evaluate_forward(v_gs_eff, v_ds_eff, v_bs_eff);
    if (v_gs_eff < point.vth) {
        return Region::CUTOFF;
    }
    return (v_ds_eff < point.vdsat) ? Region::LINEAR : Region::SATURATION;
}

template<Polarity P>
template<typename T>
typename MOSFET_Level3<P>::template PointOf<T> MOSFET_Level3<P>::evaluate_channel(const T& v_gs_eff, const T& v_ds_eff,
                                                                                  const T& v_bs_eff) const {
    // For VDS < 0 drain and source swap roles: the device sees VGD, VSD and VBD
    PointOf<T> point = (v_ds_eff >= 0.0)
        ? evaluate_forward(v_gs_eff, v_ds_eff, v_bs_eff)
        : evaluate_forward(v_gs_eff - v_ds_eff, -v_ds_eff, v_bs_eff - v_ds_eff);
    point.ids *= (v_ds_eff >= 0.0) ? params_.copies : -params_.copies;
    return point;
}

template<Polarity P>
Real MOSFET_Level3<P>::get_drain_current(Real v_gs_eff, Real v_ds_eff, Real v_bs_eff) const {
    return evaluate_channel(v_gs_eff, v_ds_eff, v_bs_eff).ids;
}

template<Polarity P>
typename MOSFET_Level3<P>::Linearization MOSFET_Level3<P>::linearize(Real v_gs_eff, Real v_ds_eff,
                                                                     Real v_bs_eff) const {
    using Dual = core::Dual<3>;
    return evaluate_channel(Dual::variable(v_gs_eff, 0), Dual::variable(v_ds_eff, 1), Dual::variable(v_bs_eff, 2));
}

template<Polarity P>
Real MOSFET_Level3<P>::get_transconductance(Real v_gs_eff, Real v_ds_eff, Real v_bs_eff) const {
    return linearize(v_gs_eff, v_ds_eff, v_bs_eff).ids.slope[0];
}

template<Polarity P>
Real MOSFET_Level3<P>::get_output_conductance(Real v_gs_eff, Real v_ds_eff, Real v_bs_eff) const {
    return linearize(v_gs_eff, v_ds_eff, v_bs_eff).ids.slope[1];
}

template<Polarity P>
Real MOSFET_Level3<P>::get_bulk_transconductance(Real v_gs_eff, Real v_ds_eff, Real v_bs_eff) const {
    return linearize(v_gs_eff, v_ds_eff, v_bs_eff).ids.slope[2];
}

template<Polarity P>
void MOSFET_Level3<P>::stamp_dc_linear(MNASystem& mna, const DenseVector& /*node_voltages*/) const {
    // Nonlinear device: only stamp Gmin in linear phase
    stamp_terminal_gmin(mna);
}

namespace {

std::uint32_t row_of(NodeId node) {
    return (node == NODE_GND) ? NODE_INVALID : static_cast<std::uint32_t>(node - 1);
}

}  // namespace

template<Polarity P>
void MOSFET_Level3<P>::terminal_voltages(const DenseVector& v, Real& vd, Real& vg, Real& vs,
                                         Real& vb) const {
    // node k at element k - 1, as the stamps receive the iterate
    vd = (nodes_[0] == NODE_GND) ? 0.0 : v[nodes_[0] - 1];
    vg = (nodes_[1] == NODE_GND) ? 0.0 : v[nodes_[1] - 1];
    vs = (nodes_[2] == NODE_GND) ? 0.0 : v[nodes_[2] - 1];
    vb = (nodes_[3] == NODE_GND) ? 0.0 : v[nodes_[3] - 1];
}

template<Polarity P>
void MOSFET_Level3<P>::stamp_dc_nonlinear(MNASystem& mna, const DenseVector& node_voltages) const {
    Real vd = 0.0, vg = 0.0, vs = 0.0, vb = 0.0;
    terminal_voltages(node_voltages, vd, vg, vs, vb);
    Real v_gs_eff, v_ds_eff, v_bs_eff;
    compute_effective_voltages(vd, vg, vs, vb, v_gs_eff, v_ds_eff, v_bs_eff);

    // The channel is evaluated and linearized at voltages whose steps from
    // the last evaluation are limited; they equal the iterate at convergence
    const core::FetVoltages iterate{v_gs_eff, v_ds_eff};
    core::FetVoltages at = iterate;
    if (enable_voltage_limiting_ && last_evaluation_) {
        at = core::limit_fet_steps(iterate, last_evaluation_->voltages, last_evaluation_->vth);
    }
    limited_in_last_stamp_ = at != iterate;
    limited_in_last_stamp_ |= junctions_.stamp_dc(mna, junction_nodes(), node_voltages, enable_voltage_limiting_);
    if (limited_in_last_stamp_) {
        v_gs_eff = at.vgs;
        v_ds_eff = at.vds;
        // The channel takes VBS, or VBD in reverse mode, from its junction
        v_bs_eff = (at.vds >= 0.0) ? junctions_.evaluated_voltage(1)
                                   : junctions_.evaluated_voltage(0) + at.vds;
    }

    Linearization point = linearize(v_gs_eff, v_ds_eff, v_bs_eff);
    const bool reverse = v_ds_eff < 0.0;
    if (enable_voltage_limiting_ && last_evaluation_ && reverse == (last_evaluation_->voltages.vds < 0.0)) {
        const Real beyond = point.beyond_vdsat.value;
        const Real limited = limit_saturation_step(beyond, last_evaluation_->beyond_vdsat);
        if (limited != beyond) {
            // VDS moves; in reverse mode the gate and the bulk keep their
            // voltages to the drain
            const Real shift = reverse ? beyond - limited : limited - beyond;
            v_ds_eff += shift;
            if (reverse) {
                v_gs_eff += shift;
                v_bs_eff += shift;
            }
            point = linearize(v_gs_eff, v_ds_eff, v_bs_eff);
            limited_in_last_stamp_ = true;
        }
    }
    last_evaluation_.reset();
    if (std::isfinite(point.von.value)) {
        last_evaluation_ = Evaluation{{{v_gs_eff, v_ds_eff}, point.von.value}, point.beyond_vdsat.value};
    }
    const Real ids = point.ids.value;
    const auto [gm, gds, gmb] = point.ids.slope;

    // Ids flows from drain to source for N and from source to drain for P
    constexpr Real sign = (P == Polarity::N) ? 1.0 : -1.0;
    const Real i_eq = sign * (ids - gm * v_gs_eff - gds * v_ds_eff - gmb * v_bs_eff);

    const std::uint32_t d = row_of(nodes_[0]);
    const std::uint32_t s = row_of(nodes_[2]);
    stamp_channel(mna.G, gm, gds, gmb);
    if (d != NODE_INVALID) mna.b[d] -= i_eq;
    if (s != NODE_INVALID) mna.b[s] += i_eq;
}

template<Polarity P>
void MOSFET_Level3<P>::stamp_terminal_gmin(MNASystem& mna) const {
    std::uint32_t d = (nodes_[0] == NODE_GND) ? NODE_INVALID : (nodes_[0] - 1);
    std::uint32_t g = (nodes_[1] == NODE_GND) ? NODE_INVALID : (nodes_[1] - 1);
    std::uint32_t s = (nodes_[2] == NODE_GND) ? NODE_INVALID : (nodes_[2] - 1);
    std::uint32_t b = (nodes_[3] == NODE_GND) ? NODE_INVALID : (nodes_[3] - 1);

    std::vector<std::pair<std::uint32_t, std::uint32_t>> pairs = {
        {d, s}, {d, g}, {s, g}, {g, b}  // the bulk junctions have GMIN of their own
    };

    for (const auto& [n1, n2] : pairs) {
        if (n1 != NODE_INVALID && n2 != NODE_INVALID) {
            mna.G.add_entry(n1, n1, gmin_default);
            mna.G.add_entry(n1, n2, -gmin_default);
            mna.G.add_entry(n2, n1, -gmin_default);
            mna.G.add_entry(n2, n2, gmin_default);
        }
    }
}

template<Polarity P>
void MOSFET_Level3<P>::stamp_transient(MNASystem& mna,
                                        const DenseVector& node_voltages,
                                        Real timestep,
                                        IntegrationMethod method,
                                        const BDFCoefficients* bdf_coef,
                                        const TR_BDF2_Coefficients* tr_bdf2_coef) const {
    stamp_dc_nonlinear(mna, node_voltages);
    history_.stamp(mna, gate(), overlaps(), timestep, method, bdf_coef, tr_bdf2_coef);
    const auto gate_caps = gate_branches([&](NodeId n) { return core::safe_get_node_voltage(node_voltages, n); });
    gate_history_.stamp(mna, gate(), gate_caps, node_voltages, timestep, method, bdf_coef, tr_bdf2_coef);
    junctions_.stamp_transient(mna, junction_nodes(), node_voltages, timestep, method, bdf_coef, tr_bdf2_coef);
}

template<Polarity P>
void MOSFET_Level3<P>::stamp_ac(ComplexMNASystem& sys, Real omega,
                                 const DenseVector& dc_solution) const {
    stamp_small_signal(sys.Y, dc_solution, [&](NodeId a, NodeId b, Real cap) {
        const int i = a == NODE_GND ? -1 : static_cast<int>(a - 1);
        const int j = b == NODE_GND ? -1 : static_cast<int>(b - 1);
        device_utils::stamp_complex_capacitor(sys.Y, i, j, Complex(0, omega * cap), 1.0);
    });
}

template<Polarity P>
std::vector<NoiseSource> MOSFET_Level3<P>::get_noise_sources(const DenseVector& dc_solution,
                                                               Real frequency) const {
    NodeId drain_node = nodes_[0];
    NodeId gate_node = nodes_[1];
    NodeId source_node = nodes_[2];
    NodeId bulk_node = nodes_[3];

    Real vd = (drain_node == NODE_GND) ? 0.0 : dc_solution[drain_node - 1];
    Real vg = (gate_node == NODE_GND) ? 0.0 : dc_solution[gate_node - 1];
    Real vs = (source_node == NODE_GND) ? 0.0 : dc_solution[source_node - 1];
    Real vb = (bulk_node == NODE_GND) ? 0.0 : dc_solution[bulk_node - 1];

    Real v_gs_eff, v_ds_eff, v_bs_eff;
    compute_effective_voltages(vd, vg, vs, vb, v_gs_eff, v_ds_eff, v_bs_eff);

    // In reverse mode gm, dIds/dVgs at fixed Vds, is the negative of the
    // reversed device's; the noise takes its magnitude
    MosChannelNoise noise;
    noise.gm = get_transconductance(v_gs_eff, v_ds_eff, v_bs_eff);
    noise.id = get_drain_current(v_gs_eff, v_ds_eff, v_bs_eff);
    noise.copies = params_.copies;
    noise.temperature = temperature_;
    noise.kf = params_.kf;
    noise.af = params_.af;
    noise.oxide = cox_ * params_.get_weff() * params_.get_leff();
    return mos_channel_noise(name_, drain_node, source_node, noise, frequency);
}

template<Polarity P>
void MOSFET_Level3<P>::save_state() {
    saved_history_ = history_;
    saved_gate_history_ = gate_history_;
    junctions_.save_state();
    saved_last_evaluation_ = last_evaluation_;
}

template<Polarity P>
void MOSFET_Level3<P>::restore_state() {
    history_ = saved_history_;
    gate_history_ = saved_gate_history_;
    junctions_.restore_state();
    last_evaluation_ = saved_last_evaluation_;
}

template<Polarity P>
void MOSFET_Level3<P>::reset_state() {
    history_ = {};
    saved_history_ = {};
    gate_history_ = {};
    saved_gate_history_ = {};
    junctions_.reset_state();
    last_evaluation_.reset();
    saved_last_evaluation_.reset();
    limited_in_last_stamp_ = false;
}

template<Polarity P>
void MOSFET_Level3<P>::accept_solution(const DenseVector& node_voltages) {
    history_.accept(node_voltages, gate(), overlaps());
    gate_history_.accept(gate(), accepted_gate_branches(node_voltages), node_voltages);
    junctions_.accept(junction_nodes(), node_voltages);
}

template<Polarity P>
void MOSFET_Level3<P>::append_charges(const DenseVector& node_voltages, std::vector<Real>& charges) const {
    GateOverlapHistory::append(node_voltages, gate(), overlaps(), charges);
    gate_history_.append(gate(), accepted_gate_branches(node_voltages), node_voltages, charges);
    junctions_.append(junction_nodes(), node_voltages, charges);
}

template<Polarity P>
std::optional<Real> MOSFET_Level3<P>::get_parameter(const std::string& param_name) const {
    if (param_name == "VTO" || param_name == "vto" || param_name == "VTH" || param_name == "vth") {
        return params_.vto;
    } else if (param_name == "UO" || param_name == "uo") {
        return params_.uo;
    } else if (param_name == "THETA" || param_name == "theta") {
        return params_.theta;
    } else if (param_name == "GAMMA" || param_name == "gamma") {
        return params_.gamma;
    } else if (param_name == "W" || param_name == "w") {
        return params_.w;
    } else if (param_name == "L" || param_name == "l") {
        return params_.l;
    }
    return std::nullopt;
}

template<Polarity P>
bool MOSFET_Level3<P>::set_parameter(const std::string& param_name, Real value) {
    if (!std::isfinite(value)) return false;
    if (param_name == "VTO" || param_name == "vto" || param_name == "VTH" || param_name == "vth") {
        params_.vto = value;
        params_.vto_given = true;
    } else if (param_name == "THETA" || param_name == "theta") {
        params_.theta = value;
    } else if (param_name == "GAMMA" || param_name == "gamma") {
        params_.gamma = gamma_ = value;
        params_.gamma_given = true;
    } else if (param_name == "UO" || param_name == "uo") {
        if (value <= 0.0) {
            spdlog::warn("{}: UO must be positive (got {}), not updated", name_, value);
            return false;
        }
        params_.uo = value;
    } else if (param_name == "W" || param_name == "w") {
        if (value <= 0.0 || value <= 2.0 * params_.wd) {
            spdlog::warn("{}: W and its effective value must be positive (got {}), not updated", name_, value);
            return false;
        }
        params_.w = value;
    } else if (param_name == "L" || param_name == "l") {
        if (value <= 0.0 || value <= 2.0 * params_.ld) {
            spdlog::warn("{}: L and its effective value must be positive (got {}), not updated", name_, value);
            return false;
        }
        params_.l = value;
        const Real leff = params_.get_leff();
        sigma_ = params_.eta * 8.15e-22 / (cox_ * leff * leff * leff);
    } else {
        return false;
    }
    set_temperature(temperature_);
    spdlog::trace("{}: set {} = {} (beta = {:.3e} A/V²)", name_, param_name, value, beta_);
    return true;
}

template<Polarity P>
std::vector<std::string> MOSFET_Level3<P>::get_perturbable_parameters() const {
    return {"VTO", "UO", "W", "L", "GAMMA", "THETA"};
}

template<Polarity P>
MeyerCapacitances MOSFET_Level3<P>::get_intrinsic_gate_capacitances(Real v_gs_eff, Real v_ds_eff,
                                                                    Real v_bs_eff) const {
    if (v_ds_eff < 0.0) {
        // Drain and source swap roles
        auto c = get_intrinsic_gate_capacitances(v_gs_eff - v_ds_eff, -v_ds_eff, v_bs_eff - v_ds_eff);
        std::swap(c.gs, c.gd);
        return c;
    }
    const Point point = evaluate_forward(v_gs_eff, v_ds_eff, v_bs_eff);
    const auto fraction = meyer_fractions(v_gs_eff - point.von, v_ds_eff, point.vdsat, phi_);
    const Real oxide = params_.copies * cox_ * params_.get_weff() * params_.get_leff();
    return {oxide * fraction.gs, oxide * fraction.gd, oxide * fraction.gb};
}

template<Polarity P>
Real MOSFET_Level3<P>::get_gate_source_capacitance(Real v_gs_eff, Real v_ds_eff, Real v_bs_eff) const {
    return get_intrinsic_gate_capacitances(v_gs_eff, v_ds_eff, v_bs_eff).gs + overlaps()[0].capacitance;
}

template<Polarity P>
Real MOSFET_Level3<P>::get_gate_drain_capacitance(Real v_gs_eff, Real v_ds_eff, Real v_bs_eff) const {
    return get_intrinsic_gate_capacitances(v_gs_eff, v_ds_eff, v_bs_eff).gd + overlaps()[1].capacitance;
}

template<Polarity P>
Real MOSFET_Level3<P>::get_gate_bulk_capacitance(Real v_gs_eff, Real v_ds_eff, Real v_bs_eff) const {
    return get_intrinsic_gate_capacitances(v_gs_eff, v_ds_eff, v_bs_eff).gb + overlaps()[2].capacitance;
}

template<Polarity P>
OperatingValues MOSFET_Level3<P>::operating_values(const DenseVector& x) const {
    Real vd, vg, vs, vb, vgs, vds, vbs;
    terminal_voltages(x, vd, vg, vs, vb);
    compute_effective_voltages(vd, vg, vs, vb, vgs, vds, vbs);
    const auto channel = linearize(vgs, vds, vbs);
    return FetOperatingPoint{.id = channel.ids.value, .vgs = vgs, .vds = vds, .vbs = vbs,
                             .vth = channel.vth.value, .vdsat = channel.vdsat.value,
                             .gm = channel.ids.slope[0], .gds = channel.ids.slope[1], .gmb = channel.ids.slope[2],
                             .cgs = get_gate_source_capacitance(vgs, vds, vbs),
                             .cgd = get_gate_drain_capacitance(vgs, vds, vbs),
                             .cgb = get_gate_bulk_capacitance(vgs, vds, vbs)}
        .values(Traits::voltage_sign);
}

// Explicit template instantiations
template class MOSFET_Level3<Polarity::N>;
template class MOSFET_Level3<Polarity::P>;

} // namespace kirimaspice::devices

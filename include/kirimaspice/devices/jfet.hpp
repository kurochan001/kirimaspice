// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/devices/jfet.hpp
#pragma once
#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/core/device_utils.hpp"
#include <spdlog/spdlog.h>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <utility>

namespace kirimaspice::devices {

/// Polarity for JFET devices
enum class JFETPolarity { N, P };

/// JFET: the junction field-effect transistor of SPICE (ngspice's level 1,
/// Shichman and Hodges), for both polarities.
///
/// With the polarity t (+1 for N, -1 for P), the device works on
/// vgs = t (Vg - Vs), vgd = t (Vg - Vd) and vds = vgs - vgd. For vds >= 0 the
/// channel current vanishes below threshold. Above threshold let u = vgs - VTO,
/// w = max(u - vds, 0) and F(u) = B u² + D u³. The current is
/// BETA (1 + LAMBDA vds) [F(u) - F(w)], with D = (1 - B)/(PB - VTO)
/// from the nominal model parameters. B = 1 recovers the square law,
/// and for vds < 0 drain and source change places (vgd for vgs, -vds for
/// vds, the current reversed). The terminal current is t times it. Each of
/// the gate-source and gate-drain junctions carries IS (exp(v/(N Vt)) - 1)
/// with GMIN in parallel, and a depletion capacitance C0/sqrt(1 - v/PB),
/// continued linearly above FC PB (CGS and CGD for C0).
///
/// With the temperature T and dT = T - TNOM (set_temperature): IS is
/// IS exp((T/TNOM - 1) EG/(N Vt)); VTO moves by its coefficient times dT
/// (VTOTC, or -TCV); BETA is BETA 1.01^(BETATCE dT), or BETA (T/TNOM)^BEX
/// without BETATCE; PB, CGS and CGD follow SPICE's junction law
/// (core::junction_potential_at, core::depletion_capacitance_at with
/// M = 0.5). ngspice-45.2 gives these values (run 2026-11-28;
/// tests/unit/test_jfet.cpp). RD and RS are resistors that the parser puts
/// in series with the drain and the source.
template<JFETPolarity Pol>
class JFET : public Device {
public:
    /// Polarity sign: +1 for N-channel, -1 for P-channel
    static constexpr Real polarity_sign = (Pol == JFETPolarity::N) ? 1.0 : -1.0;

    /// Device type based on polarity
    static constexpr DeviceType device_type =
        (Pol == JFETPolarity::N) ? DeviceType::JFET_N : DeviceType::JFET_P;

    /// Type name string
    static constexpr const char* type_name =
        (Pol == JFETPolarity::N) ? "JFET_N" : "JFET_P";

    /// The channel current from drain to source, in the device's polarity,
    /// and its derivatives with respect to vgs and vds
    struct Channel {
        Real id = 0.0, gm = 0.0, gds = 0.0;
    };

    enum class Region { CUTOFF, LINEAR, SATURATION };

    JFET(DeviceId id, const std::string& name, NodeId drain, NodeId gate, NodeId source,
         Real beta = 1e-4,   // BETA [A/V²]
         Real vto = -2.0,    // VTO [V]
         Real lambda = 0.0,  // LAMBDA [1/V]
         Real is = 1e-14,    // IS of each gate junction [A]
         Real n = 1.0,       // N of the gate junctions
         Real cgs = 0.0,     // CGS, zero-bias G-S capacitance [F]
         Real cgd = 0.0,     // CGD, zero-bias G-D capacitance [F]
         Real pb = 1.0,      // PB, gate junction potential [V]
         Real fc = 0.5,      // FC, forward-bias capacitance coefficient
         Real doping_tail = 1.0) // B, Parker–Skellern doping-tail parameter
        : Device(id, name, device_type),
          nodes_{drain, gate, source},
          beta_(beta),
          vto_(vto),
          lambda_(lambda),
          is_(is),
          n_(n),
          cgs_(cgs),
          cgd_(cgd),
          pb_(pb),
          fc_(fc),
          is_tnom_(is),
          beta_tnom_(beta),
          vto_tnom_(vto),
          pb_tnom_(pb),
          cgs_tnom_(cgs),
          cgd_tnom_(cgd),
          doping_tail_(doping_tail),
          cubic_tail_(cubic_tail_for(vto)) {
        if (beta <= 0.0) {
            throw std::runtime_error("JFET transconductance parameter must be positive: " + name);
        }
        if (vto >= 0.0) {
            spdlog::warn("{} {} has positive Vto={:.3f}V (should be negative)", type_name, name, vto);
        }
        if (lambda < 0.0) {
            throw std::runtime_error("JFET channel modulation parameter must be non-negative: " + name);
        }
        if (is <= 0.0) {
            throw std::runtime_error("JFET gate saturation current must be positive: " + name);
        }
        if (n <= 0.0) {
            throw std::runtime_error("JFET emission coefficient must be positive: " + name);
        }
        if (cgs < 0.0 || cgd < 0.0) {
            throw std::runtime_error("JFET capacitance must be non-negative: " + name);
        }
        if (pb <= 0.0) {
            throw std::runtime_error("JFET junction potential PB must be positive: " + name);
        }
        if (fc < 0.0 || fc >= 1.0) {
            throw std::runtime_error("JFET FC must be from 0 to below 1: " + name);
        }
        spdlog::debug("Created {} {} (D={}, G={}, S={}, BETA={:.6e}A/V², Vto={:.3f}V, LAMBDA={:.6e}1/V)",
                      type_name, name, drain, gate, source, beta_, vto_, lambda_);
    }

    ~JFET() override = default;

    const std::vector<NodeId>& nodes() const override { return nodes_; }
    bool is_linear() const override { return false; }
    bool is_dynamic() const override { return cgs_ > 0.0 || cgd_ > 0.0; }
    // Channel, gate-junction and capacitor-companion currents all have
    // conductance entries on their non-ground terminal rows.
    bool rhs_rows_covered_by_matrix() const override { return true; }

    void stamp_dc_linear(MNASystem&, const DenseVector&) const override {}

    void stamp_dc_nonlinear(MNASystem& mna, const DenseVector& node_voltages) const override {
        stamp_currents(mna, node_voltages, enable_voltage_limiting_);
    }

    void stamp_transient(MNASystem& mna, const DenseVector& node_voltages, Real timestep,
                         IntegrationMethod method, const BDFCoefficients* bdf_coef = nullptr,
                         const TR_BDF2_Coefficients* tr_bdf2_coef = nullptr) const override {
        stamp_currents(mna, node_voltages, enable_voltage_limiting_);
        if (!is_dynamic()) {
            return;
        }
        const Real vg = voltage(node_voltages, gate());
        auto stamp = [&](NodeId other, Real c0, const device_utils::CapacitorHistory& history) {
            if (c0 <= 0.0 || other == gate()) return;
            const Real v = vg - voltage(node_voltages, other);
            history.stamp_charge(mna, index(gate()), index(other), v, junction_charge(c0, v),
                                 method, timestep, bdf_coef, tr_bdf2_coef);
        };
        stamp(source(), cgs_, gs_history_);
        stamp(drain(), cgd_, gd_history_);
    }

    void stamp_ac(ComplexMNASystem& sys, Real omega, const DenseVector& dc_solution) const override {
        stamp_small_signal(sys.Y, dc_solution, [omega](NodeId, NodeId, Real g, Real c) {
            return Complex(g, omega * c);
        });
    }

    /// Linearize the channel and both gate junctions at the DC operating
    /// point. AC uses g+jωC for each junction. Pole-zero analysis places g
    /// in its conductance matrix and collects C on the same terminal pair.
    template<class Matrix, class JunctionAdmittance>
    void stamp_small_signal(Matrix& matrix, const DenseVector& dc_solution,
                            JunctionAdmittance admittance) const {
        const auto [vgs, vgd] = gate_voltages(dc_solution);
        const Channel ch = channel(vgs, vgs - vgd);
        const int d = index(nodes_[0]), g = index(nodes_[1]), s = index(nodes_[2]);
        auto add = [&](int r, int c, auto v) {
            if (r >= 0 && c >= 0) matrix.add_entry(r, c, v);
        };
        // Drain-to-source current gm (Vg - Vs) + gds (Vd - Vs)
        add(d, g, ch.gm);
        add(d, s, -ch.gm - ch.gds);
        add(d, d, ch.gds);
        add(s, g, -ch.gm);
        add(s, s, ch.gm + ch.gds);
        add(s, d, -ch.gds);
        // Each gate junction: its conductance with GMIN, and its capacitance
        auto branch = [&](int a, int b, auto y) {
            add(a, a, y);
            add(b, b, y);
            add(a, b, -y);
            add(b, a, -y);
        };
        branch(g, s, admittance(nodes_[1], nodes_[2], junction_conductance(vgs) + junction_gmin_,
                                capacitance(cgs_, vgs)));
        branch(g, d, admittance(nodes_[1], nodes_[0], junction_conductance(vgd) + junction_gmin_,
                                capacitance(cgd_, vgd)));
    }

    std::vector<NoiseSource> get_noise_sources(const DenseVector& bias, Real frequency) const override {
        const auto [vgs, vgd] = gate_voltages(bias);
        const auto ch = channel(vgs, vgs - vgd);
        std::vector<NoiseSource> sources;
        if (ch.gm != 0.0) {
            const Real thermal = core::thermal_noise_current_sq(std::abs(ch.gm), 2.0 / 3.0, temperature_);
            sources.push_back({name_ + "_thermal", drain(), source(), thermal, true});
        }
        if (kf_ > 0.0 && frequency > 0.0) {
            // The drain contact carries the channel current less the current
            // entering from the gate. ngspice-47's KF law at zero bias uses
            // a current floor of 1e-38 A, including for fractional AF.
            const Real id = ch.id - gate_branch_current(vgd);
            const Real flicker = core::flicker_noise_simple_sq(std::max(std::abs(id), 1e-38),
                                                               kf_, af_, 1.0, frequency);
            sources.push_back({name_ + "_flicker", drain(), source(), flicker, true});
        }
        return sources;
    }

    OperatingValues operating_values(const DenseVector& x) const override {
        const auto [vgs, vgd] = gate_voltages(x);
        const Channel ch = channel(vgs, vgs - vgd);
        return FetOperatingPoint{.id = ch.id, .vgs = vgs, .vds = vgs - vgd, .vth = vto_, .gm = ch.gm, .gds = ch.gds,
                                 .cgs = capacitance(cgs_, vgs), .cgd = capacitance(cgd_, vgd)}
            .values(polarity_sign);
    }

    void set_flicker_noise(Real kf, Real af) {
        kf_ = kf;
        af_ = af;
    }

    bool limited_in_last_stamp() const override { return limited_; }
    /// .OPTIONS VOLTAGE_LIMITING=0 turns the gate junctions' limiting off
    /// (solvers::apply_voltage_limiting_option)
    void set_voltage_limiting(bool enable) override { enable_voltage_limiting_ = enable; }
    void set_junction_gmin(Real gmin) override { junction_gmin_ = gmin; }
    bool voltage_limiting_enabled() const { return enable_voltage_limiting_; }

    Checkpoint checkpoint() override { return checkpoint_fields(*this); }

    void save_state() override {
        saved_gs_ = gs_history_;
        saved_gd_ = gd_history_;
    }

    void restore_state() override {
        gs_history_ = saved_gs_;
        gd_history_ = saved_gd_;
    }

    void reset_state() override {
        gs_history_.reset();
        gd_history_.reset();
        saved_gs_.reset();
        saved_gd_.reset();
        vgs_last_.reset();
        vgd_last_.reset();
        limited_ = false;
    }

    void accept_solution(const DenseVector& node_voltages) override {
        if (!is_dynamic()) return;
        const auto [qgs, qgd] = gate_charges_at_point(node_voltages);
        gs_history_.accept(qgs);
        gd_history_.accept(qgd);
    }

    void append_charges(const DenseVector& node_voltages, std::vector<Real>& charges) const override {
        if (!is_dynamic()) return;
        const auto [qgs, qgd] = gate_charges_at_point(node_voltages);
        charges.insert(charges.end(), {qgs, qgd});
    }

    // Accessors
    Real transconductance_parameter() const { return beta_; }
    Real pinchoff_voltage() const { return vto_; }
    Real channel_modulation() const { return lambda_; }
    Real gate_saturation_current() const { return is_; }
    NodeId drain() const { return nodes_[0]; }
    NodeId gate() const { return nodes_[1]; }
    NodeId source() const { return nodes_[2]; }

    /// VTO at TNOM, the card's value; the device takes it at its temperature
    void set_pinchoff_voltage(Real vto) {
        cubic_tail_ = cubic_tail_for(vto);
        vto_tnom_ = vto;
        set_temperature(temperature_);
    }

    /// TNOM [K], at which the card's values hold, and EG [eV] of IS(T)
    void set_nominal_temperature(Real tnom_kelvin) { tnom_ = tnom_kelvin; }
    void set_energy_gap(Real eg) { eg_ = eg; }

    /// How VTO and BETA follow the temperature: dVTO/dT [V/K] (the card's
    /// VTOTC, or -TCV), the exponent BEX of BETA (T/TNOM)^BEX, and BETATCE
    /// [%/K] of BETA 1.01^(BETATCE (T - TNOM)), which is taken in place of
    /// BEX when the card gives it, also as 0, as in ngspice-45.2
    void set_temperature_coefficients(Real vto_per_kelvin, Real bex, std::optional<Real> betatce) {
        vto_tc_ = vto_per_kelvin;
        bex_ = bex;
        betatce_ = betatce;
    }

    /// The operating temperature [K]: every value that follows it is taken
    /// anew from the card's value at TNOM, as ngspice-45.2 has it (the class
    /// comment gives the laws)
    void set_temperature(Real temp_kelvin) override {
        if (temp_kelvin <= 0.0) {
            throw std::runtime_error("Temperature must be positive: " + name_);
        }
        temperature_ = temp_kelvin;
        const Real vt = thermal_voltage();
        const Real dt = temp_kelvin - tnom_;
        is_ = is_tnom_ * std::exp((temp_kelvin / tnom_ - 1.0) * eg_ / (n_ * vt));
        vto_ = vto_tnom_ + vto_tc_ * dt;
        beta_ = beta_tnom_ *
                (betatce_ ? std::pow(1.01, *betatce_ * dt) : std::pow(temp_kelvin / tnom_, bex_));
        pb_ = core::junction_potential_at(pb_tnom_, temp_kelvin, tnom_);
        cgs_ = core::depletion_capacitance_at(cgs_tnom_, pb_tnom_, pb_, 0.5, temp_kelvin, tnom_);
        cgd_ = core::depletion_capacitance_at(cgd_tnom_, pb_tnom_, pb_, 0.5, temp_kelvin, tnom_);
    }

    /// The region at vgs and vds of the device's polarity (vds >= 0)
    Region get_region(Real vgs, Real vds) const {
        const Real vgst = vgs - vto_;
        if (vgst <= 0.0) return Region::CUTOFF;
        return (vds < vgst) ? Region::LINEAR : Region::SATURATION;
    }

    Real get_drain_current(Real vgs, Real vds) const { return channel(vgs, vds).id; }
    Real get_transconductance(Real vgs, Real vds) const { return channel(vgs, vds).gm; }
    Real get_output_conductance(Real vgs, Real vds) const { return channel(vgs, vds).gds; }
    /// A gate junction's own current and conductance at v, without GMIN
    Real get_gate_current(Real v) const { return junction_current(v); }
    Real get_gate_conductance(Real v) const { return junction_conductance(v); }

    /// The channel at vgs and vds of the device's polarity, in either mode
    Channel channel(Real vgs, Real vds) const {
        if (vds >= 0.0) {
            return forward(vgs - vto_, vds);
        }
        // Inverse mode: the drain is the source, Id = -f(vgd - VTO, -vds)
        const Channel f = forward(vgs - vds - vto_, -vds);
        return {-f.id, -f.gm, f.gm + f.gds};
    }

private:
    static int index(NodeId node) { return node == NODE_GND ? -1 : static_cast<int>(node - 1); }
    static Real voltage(const DenseVector& x, NodeId node) {
        return node == NODE_GND ? 0.0 : x[node - 1];
    }

    std::pair<Real, Real> gate_voltages(const DenseVector& x) const {
        const Real vg = voltage(x, gate());
        return {polarity_sign * (vg - voltage(x, source())), polarity_sign * (vg - voltage(x, drain()))};
    }

    Real thermal_voltage() const { return core::compute_thermal_voltage(temperature_); }

    Real cubic_tail_for(Real nominal_vto) const {
        if (doping_tail_ == 1.0) return 0.0;
        if (nominal_vto == pb_tnom_) {
            throw std::runtime_error("JFET PB and VTO must differ for B other than 1: " + name_);
        }
        return (1.0 - doping_tail_) / (pb_tnom_ - nominal_vto);
    }

    /// The channel for vds >= 0: f(vgst, vds) and its derivatives
    Channel forward(Real vgst, Real vds) const {
        if (vgst <= 0.0) {
            return {};
        }
        const Real clm = 1.0 + lambda_ * vds;
        const Real drop = std::min(vds, vgst);
        const Real end = vgst - drop;
        // Factor out the channel voltage drop so small Vds retains precision.
        const Real base = beta_ * drop * (doping_tail_ * (vgst + end)
                              + cubic_tail_ * (vgst * vgst + end * (vgst + end)));
        const Real gm = beta_ * clm * drop * (2.0 * doping_tail_ + 3.0 * cubic_tail_ * (vgst + end));
        const Real gds = lambda_ * base + beta_ * clm * end * (2.0 * doping_tail_ + 3.0 * cubic_tail_ * end);
        return {base * clm, gm, gds};
    }

    Real junction_current(Real v) const {
        const Real nvt = n_ * thermal_voltage();
        return is_ * (std::exp(std::min(v / nvt, core::EXP_OVERFLOW_LIMIT)) - 1.0);
    }

    Real gate_branch_current(Real v) const { return junction_current(v) + junction_gmin_ * v; }

    Real junction_conductance(Real v) const {
        const Real nvt = n_ * thermal_voltage();
        return is_ / nvt * std::exp(std::min(v / nvt, core::EXP_OVERFLOW_LIMIT));
    }

    /// The depletion capacitance of zero-bias value c0 at v
    /// (core::depletion with the grading coefficient 0.5)
    Real capacitance(Real c0, Real v) const { return core::depletion(v, c0, pb_, 0.5, fc_).c; }

    /// Physical charge on the gate and its derivative with respect to Vg - Vterminal.
    core::Depletion junction_charge(Real c0, Real voltage) const {
        const auto sample = core::depletion(polarity_sign * voltage, c0, pb_, 0.5, fc_);
        return {polarity_sign * sample.q, sample.c};
    }

    std::pair<Real, Real> gate_charges_at_point(const DenseVector& node_voltages) const {
        const Real vg = core::accepted_node_voltage(node_voltages, gate());
        return {junction_charge(cgs_, vg - core::accepted_node_voltage(node_voltages, source())).q,
                junction_charge(cgd_, vg - core::accepted_node_voltage(node_voltages, drain())).q};
    }

    /// The DC currents linearized at the present iterate: the channel and
    /// the two gate junctions with their GMIN. With `limit`, each junction
    /// voltage moves from its last value by SPICE's rules for a JFET
    /// (core::limit_jfet_gate_step).
    void stamp_currents(MNASystem& mna, const DenseVector& x, bool limit) const {
        const Real t = polarity_sign;
        auto [vgs, vgd] = gate_voltages(x);
        limited_ = false;
        if (limit) {
            const Real nvt = n_ * thermal_voltage();
            const Real vcrit = core::compute_vcrit(nvt, is_);
            auto step = [&](Real v, std::optional<Real>& last) {
                const Real limited = last ? core::limit_jfet_gate_step(v, *last, nvt, vcrit, vto_) : v;
                limited_ = limited_ || limited != v;
                last = limited;
                return limited;
            };
            vgs = step(vgs, vgs_last_);
            vgd = step(vgd, vgd_last_);
        }
        const Real vds = vgs - vgd;
        const Channel ch = channel(vgs, vds);
        const int d = index(nodes_[0]), g = index(nodes_[1]), s = index(nodes_[2]);
        auto add = [&](int r, int c, Real v) {
            if (r >= 0 && c >= 0) mna.G.add_entry(r, c, v);
        };
        auto inject = [&](int r, Real i) {
            if (r >= 0) mna.b[static_cast<std::size_t>(r)] += i;
        };
        // The terminal current from drain to source, t id, and its
        // derivatives with respect to the terminal voltages, gm and gds (t^2
        // is 1), at the terminal voltages t vgs and t vds
        const Real ieq = t * ch.id - ch.gm * (t * vgs) - ch.gds * (t * vds);
        add(d, g, ch.gm);
        add(d, s, -ch.gm - ch.gds);
        add(d, d, ch.gds);
        add(s, g, -ch.gm);
        add(s, s, ch.gm + ch.gds);
        add(s, d, -ch.gds);
        inject(d, -ieq);
        inject(s, ieq);
        // Each gate junction from the gate to a terminal, with GMIN
        auto junction = [&](int other, Real v) {
            const Real gj = junction_conductance(v) + junction_gmin_;
            const Real ij = t * gate_branch_current(v);
            const Real ieq_j = ij - gj * (t * v);
            add(g, g, gj);
            add(other, other, gj);
            add(g, other, -gj);
            add(other, g, -gj);
            inject(g, -ieq_j);
            inject(other, ieq_j);
        };
        junction(s, vgs);
        junction(d, vgd);
    }

    std::vector<NodeId> nodes_;
    Real junction_gmin_ = core::GMIN_DEFAULT;  // GMIN across each gate junction [S]
    Real beta_, vto_, lambda_, is_, n_, cgs_, cgd_, pb_, fc_;              // at the temperature
    Real is_tnom_, beta_tnom_, vto_tnom_, pb_tnom_, cgs_tnom_, cgd_tnom_;  // the card's, at TNOM
    Real doping_tail_, cubic_tail_;
    Real vto_tc_ = 0.0;                                                    // dVTO/dT [V/K]
    Real bex_ = 0.0;                                                       // BEX
    std::optional<Real> betatce_;  // BETATCE [%/K], when the card gives it
    Real tnom_ = 300.15;         // TNOM [K]
    Real eg_ = 1.11;             // EG [eV]
    Real kf_ = 0.0, af_ = 1.0;  // flicker-noise coefficient and current exponent
    Real temperature_ = 300.15;  // operating temperature [K]

    mutable device_utils::CapacitorHistory gs_history_, gd_history_;
    device_utils::CapacitorHistory saved_gs_, saved_gd_;
    mutable std::optional<Real> vgs_last_, vgd_last_;  // the junction voltages last evaluated
    bool enable_voltage_limiting_ = true;  // limit the gate junctions' steps (stamp_currents)
    mutable bool limited_ = false;
};

// Type aliases for backward compatibility
using JFET_N = JFET<JFETPolarity::N>;
using JFET_P = JFET<JFETPolarity::P>;

} // namespace kirimaspice::devices

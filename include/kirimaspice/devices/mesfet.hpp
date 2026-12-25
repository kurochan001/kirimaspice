// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/devices/mesfet.hpp
// Unified MESFET N/P-channel template
#pragma once
#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/core/matrix_types.hpp"
#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/devices/mesfet_defaults.hpp"
#include <spdlog/spdlog.h>
#include <array>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <algorithm>
#include <utility>

namespace kirimaspice::devices {

/// MESFET polarity for template parameter
enum class MESFETPolarity { N, P };

/// MESFET model type
enum class MESFETModel {
    CURTICE = 1,  ///< Level 1: Curtice model (basic)
    STATZ = 2     ///< Level 2: Statz model (higher accuracy)
};

/// Unified MESFET template (GaAs Metal-Semiconductor FET)
/// Used in GaAs high-frequency amplifiers and microwave circuits
///
/// Two models supported:
/// 1. Curtice model (Level 1): Id = beta(Vgs-Vto)^2(1+lambda*Vds)tanh(alpha*Vds)
/// 2. Statz model (Level 2), as Statz et al. (IEEE Trans. Electron Devices
///    ED-34, 1987) and ngspice-47's MESFET give it:
///    Id = beta(Vgs-Vto)^2/(1+B(Vgs-Vto)) (1+lambda*Vds) (1-(1-alpha*Vds/3)^3)
///    below Vds = 3/alpha, and without the last factor above it. The gate
///    charge of the same paper stands behind CGS and CGD (gate_charge);
///    Curtice's model takes them as constant.
/// VP is kept for the API and used by neither.
///
/// @tparam Pol MESFETPolarity::N for N-channel, MESFETPolarity::P for P-channel
template<MESFETPolarity Pol>
class MESFET : public Device {
public:
    static constexpr Real polarity_sign = (Pol == MESFETPolarity::N) ? 1.0 : -1.0;
    static constexpr DeviceType device_type =
        (Pol == MESFETPolarity::N) ? DeviceType::MESFET_N : DeviceType::MESFET_P;
    static constexpr Real default_vto = (Pol == MESFETPolarity::N) ? -2.0 : 2.0;

    MESFET(DeviceId id, const std::string& name,
           NodeId drain, NodeId gate, NodeId source,
           MESFETModel model = MESFETModel::CURTICE,
           Real beta = kDefaultMesfetBeta,
           Real vto = default_vto,
           Real lambda = kDefaultMesfetLambda,
           Real alpha = 2.0,
           Real b = 0.3,
           Real vp = 3.0,
           Real cgs = kDefaultMesfetCgs,
           Real cgd = kDefaultMesfetCgd,
           Real cds = kDefaultMesfetCds,
           Real kf = 0.0,
           Real af = 1.0,
           Real ef = 1.0,
           Real tnom = 300.15)
        : Device(id, name, device_type),
          nodes_{drain, gate, source},
          model_(model),
          beta_(beta), vto_(vto), lambda_(lambda), alpha_(alpha), b_(b), vp_(vp),
          cgs_(cgs), cgd_(cgd), cds_(cds),
          kf_(kf), af_(af), ef_(ef),
          tnom_(tnom), temperature_(tnom) {

        // Parameter validation
        if (beta_ <= 0.0) {
            spdlog::warn("MESFET_{} {}: BETA must be positive, using default 0.1 A/V^2",
                         polarity_char(), name);
            beta_ = 0.1;
        }
        if (lambda_ < 0.0) {
            spdlog::warn("MESFET_{} {}: LAMBDA must be non-negative, using default 0.05",
                         polarity_char(), name);
            lambda_ = 0.05;
        }
        if (alpha_ <= 0.0) {
            spdlog::warn("MESFET_{} {}: ALPHA must be positive, using default 2.0",
                         polarity_char(), name);
            alpha_ = 2.0;
        }
        if (b_ < 0.0) {
            spdlog::warn("MESFET_{} {}: B must be non-negative, using default 0.3 1/V",
                         polarity_char(), name);
            b_ = 0.3;
        }

        std::string model_str = (model_ == MESFETModel::CURTICE) ? "Curtice" : "Statz";
        spdlog::trace("MESFET_{} {} created: D={}, G={}, S={}, model={}, BETA={}A/V^2, VTO={}V, LAMBDA={}",
                      polarity_char(), name, drain, gate, source, model_str, beta_, vto_, lambda_);
    }

    ~MESFET() override = default;

    const std::vector<NodeId>& nodes() const override { return nodes_; }

    // DC analysis
    void stamp_dc_linear(MNASystem& mna, const DenseVector& node_voltages) const override {
        (void)mna; (void)node_voltages;
    }

    void stamp_dc_nonlinear(MNASystem& mna, const DenseVector& node_voltages) const override {
        // Newton's linearization of the channel current, each entry on its
        // own: a grounded terminal drops its row and column, nothing else;
        // the controlling voltages limited from their last evaluation
        const Channel ch = channel_at(node_voltages, true);
        stamp_channel(mna.G, ch);
        if (ch.from >= 0) mna.b[ch.from] -= ch.i_eq;
        if (ch.to >= 0) mna.b[ch.to] += ch.i_eq;
        stamp_gate_junctions(mna.G, node_voltages, &mna.b);

        spdlog::trace("MESFET_{} {}: DC stamp: Id={:.3f}mA, dI/dVd={:.6f}S, dI/dVg={:.6f}S, dI/dVs={:.6f}S",
                      polarity_char(), this->name(), ch.id * 1000, ch.dd, ch.dg, ch.ds);
    }

    void stamp_transient(MNASystem& mna,
                        const DenseVector& node_voltages,
                        Real timestep,
                        IntegrationMethod method,
                        const BDFCoefficients* bdf_coef = nullptr,
                        const TR_BDF2_Coefficients* tr_bdf2_coef = nullptr) const override {
        stamp_dc_nonlinear(mna, node_voltages);

        const NodeId d = nodes_[0];
        const NodeId g = nodes_[1];
        const NodeId s = nodes_[2];

        // The charges of the gate-source and gate-drain branches and of CDS,
        // integrated by the transient's method (device_utils::CapacitorHistory),
        // from the first node to the second; for the P-channel device the
        // voltages are S-G, D-G and S-D (branch_voltages)
        const int di = (d > 0) ? static_cast<int>(d - 1) : -1;
        const int gi = (g > 0) ? static_cast<int>(g - 1) : -1;
        const int si = (s > 0) ? static_cast<int>(s - 1) : -1;
        const BranchVoltages v = branch_voltages(core::safe_get_node_voltage(node_voltages, d),
                                                 core::safe_get_node_voltage(node_voltages, g),
                                                 core::safe_get_node_voltage(node_voltages, s));
        auto stamp = [&](const device_utils::CapacitorHistory& h, int n1, int n2, Real voltage,
                         const core::Depletion& charge) {
            if constexpr (Pol == MESFETPolarity::P) std::swap(n1, n2);
            h.stamp_charge(mna, n1, n2, voltage, charge, method, timestep, bdf_coef, tr_bdf2_coef);
        };
        if (cgs_ > 0.0 || cgd_ > 0.0) {
            const auto [source, drain] = gate_branches(v);
            stamp(cgs_hist_, gi, si, v.gs, source);
            stamp(cgd_hist_, gi, di, v.gd, drain);
        }
        const Real cds = area_copies_ * cds_;
        if (cds > 0.0) stamp(cds_hist_, di, si, v.ds, {cds * v.ds, cds});
    }

    bool is_linear() const override { return false; }
    bool is_dynamic() const override { return true; }
    // Both channel endpoints have Jacobian rows. The capacitor companions
    // also stamp a diagonal wherever they inject a history current.
    bool rhs_rows_covered_by_matrix() const override { return true; }

    void stamp_ac(ComplexMNASystem& sys, Real omega,
                  const DenseVector& dc_solution) const override {
        stamp_small_signal(sys.Y, dc_solution, [&](NodeId a, NodeId b, Real cap) {
            const int i = a == NODE_GND ? -1 : static_cast<int>(a - 1);
            const int j = b == NODE_GND ? -1 : static_cast<int>(b - 1);
            device_utils::stamp_complex_capacitor(sys.Y, i, j, Complex(0, omega * cap), 1.0);
        });
    }

    // Linearize the same channel as DC, then place the capacitances at the
    // bias on their terminal pairs for AC or pole-zero analysis.
    template<class Matrix, class StampCapacitance>
    void stamp_small_signal(Matrix& matrix, const DenseVector& bias, StampCapacitance stamp_c) const {
        const Channel ch = channel_at(bias);
        stamp_channel(matrix, ch);
        stamp_gate_junctions(matrix, bias, nullptr);
        const BranchVoltages v = branch_voltages(core::safe_get_node_voltage(bias, nodes_[0]),
                                                 core::safe_get_node_voltage(bias, nodes_[1]),
                                                 core::safe_get_node_voltage(bias, nodes_[2]));
        const auto [gate, cgs, cgd] = gate_charge(v.gs, v.gd);
        stamp_c(nodes_[1], nodes_[2], cgs);
        stamp_c(nodes_[1], nodes_[0], cgd);
        stamp_c(nodes_[0], nodes_[2], area_copies_ * cds_);
        const Real gm = std::abs(ch.dg);
        const Real gds = std::abs(ch.dd);

        spdlog::trace("MESFET_{} {}: small-signal stamp: gm={:.6f}S, gds={:.6f}S, Cgs={:.3e}F, Cgd={:.3e}F",
                      polarity_char(), this->name(), gm, gds, cgs, cgd);
    }

    std::vector<NoiseSource> get_noise_sources(const DenseVector& dc_solution,
                                               Real frequency) const override {
        std::vector<NoiseSource> noise_sources;

        const NodeId d = nodes_[0];
        const NodeId g = nodes_[1];
        const NodeId s = nodes_[2];

        const Real vd = (d > 0) ? dc_solution[d - 1] : 0.0;
        const Real vg = (g > 0) ? dc_solution[g - 1] : 0.0;
        const Real vs = (s > 0) ? dc_solution[s - 1] : 0.0;

        Real v_ctrl, v_ds;
        compute_effective_voltages(vd, vg, vs, v_ctrl, v_ds);

        // The channel's noise in either direction
        if (copies_ == 0.0) return noise_sources;
        const Real id_per_copy = std::abs(compute_drain_current(v_ctrl, v_ds)) / copies_;

        if (id_per_copy < 1e-15) {
            return noise_sources;
        }

        const Real k_boltzmann = 1.380649e-23;
        const Real T = temperature_;
        const Real gm = std::abs(compute_transconductance(v_ctrl, v_ds));

        NoiseSource thermal_noise;
        thermal_noise.name = this->name() + "_thermal";
        if constexpr (Pol == MESFETPolarity::N) {
            thermal_noise.node_p = d;
            thermal_noise.node_n = s;
        } else {
            thermal_noise.node_p = s;
            thermal_noise.node_n = d;
        }
        thermal_noise.spectral_density = 4.0 * k_boltzmann * T * (2.0 / 3.0) * gm;
        thermal_noise.is_current = true;
        noise_sources.push_back(thermal_noise);

        if (kf_ > 0.0 && frequency > 0.0) {
            NoiseSource flicker_noise;
            flicker_noise.name = this->name() + "_flicker";
            if constexpr (Pol == MESFETPolarity::N) {
                flicker_noise.node_p = d;
                flicker_noise.node_n = s;
            } else {
                flicker_noise.node_p = s;
                flicker_noise.node_n = d;
            }
            flicker_noise.spectral_density = copies_ * kf_ * std::pow(id_per_copy, af_) / std::pow(frequency, ef_);
            flicker_noise.is_current = true;
            noise_sources.push_back(flicker_noise);
        }

        return noise_sources;
    }

    OperatingValues operating_values(const DenseVector& x) const override {
        const auto voltage = [&](NodeId node) { return node == NODE_GND ? 0.0 : x[node - 1]; };
        Real vgs, vds;
        compute_effective_voltages(voltage(nodes_[0]), voltage(nodes_[1]), voltage(nodes_[2]), vgs, vds);
        const GateCharge gate = gate_charge(vgs, vgs - vds);
        return FetOperatingPoint{.id = compute_drain_current(vgs, vds), .vgs = vgs, .vds = vds, .vth = threshold(),
                                 .gm = compute_transconductance(vgs, vds), .gds = compute_output_conductance(vgs, vds),
                                 .cgs = gate.gs, .cgd = gate.gd}
            .values(polarity_sign);
    }

    void append_charges(const DenseVector& node_voltages, std::vector<Real>& charges) const override {
        const BranchVoltages v = accepted_branch_voltages(node_voltages);
        const auto [source, drain] = gate_branches(v);
        charges.insert(charges.end(), {source.q, drain.q, area_copies_ * cds_ * v.ds});
    }

    void reset_state() override {
        cgs_hist_.reset();
        cgd_hist_.reset();
        cds_hist_.reset();
        last_ = {};
        // The step limiting starts from 0 V again, as for a new device
        ctrl_last_eval_ = ds_last_eval_ = 0.0;
        ctrl_last_eval_saved_ = ds_last_eval_saved_ = 0.0;
        junction_bias_ = saved_junction_bias_ = {};
        limited_in_last_stamp_ = false;
        spdlog::trace("MESFET_{} {}: State reset", polarity_char(), this->name());
    }

    // The state accept_solution leaves, kept for a step that is given up
    // (Device::save_state, Device::restore_state). The voltages of the last
    // evaluation, from which the step limiting starts, go with it.
    Checkpoint checkpoint() override { return checkpoint_fields(*this); }

    void save_state() override {
        saved_junction_bias_ = junction_bias_;
        ctrl_last_eval_saved_ = ctrl_last_eval_;
        ds_last_eval_saved_ = ds_last_eval_;
        saved_.last = last_;
        saved_.cgs = cgs_hist_;
        saved_.cgd = cgd_hist_;
        saved_.cds = cds_hist_;
    }

    void restore_state() override {
        junction_bias_ = saved_junction_bias_;
        ctrl_last_eval_ = ctrl_last_eval_saved_;
        ds_last_eval_ = ds_last_eval_saved_;
        last_ = saved_.last;
        cgs_hist_ = saved_.cgs;
        cgd_hist_ = saved_.cgd;
        cds_hist_ = saved_.cds;
    }

    void accept_solution(const DenseVector& node_voltages) override {
        const BranchVoltages v = accepted_branch_voltages(node_voltages);
        const auto [source, drain] = gate_branches(v);
        cgs_hist_.accept(source.q);
        cgd_hist_.accept(drain.q);
        cds_hist_.accept(area_copies_ * cds_ * v.ds);
        last_ = v;
    }

    std::optional<Real> get_parameter(const std::string& param_name) const override {
        std::string name_upper = param_name;
        std::transform(name_upper.begin(), name_upper.end(), name_upper.begin(), ::toupper);

        if (name_upper == "BETA") return beta_;
        if (name_upper == "VTO") return vto_;
        if (name_upper == "LAMBDA") return lambda_;
        if (name_upper == "ALPHA") return alpha_;
        if (name_upper == "B") return b_;
        if (name_upper == "VP") return vp_;
        if (name_upper == "CGS") return cgs_;
        if (name_upper == "CGD") return cgd_;
        if (name_upper == "CDS") return cds_;
        if (name_upper == "PB") return pb_;
        if (name_upper == "KF") return kf_;
        if (name_upper == "AF") return af_;
        if (name_upper == "EF") return ef_;
        if (name_upper == "TNOM") return tnom_;

        return std::nullopt;
    }

    bool set_parameter(const std::string& param_name, Real value) override {
        std::string name_upper = param_name;
        std::transform(name_upper.begin(), name_upper.end(), name_upper.begin(), ::toupper);

        if (name_upper == "BETA") {
            if (value <= 0.0) {
                spdlog::warn("MESFET_{} {}: BETA must be positive", polarity_char(), this->name());
                return false;
            }
            beta_ = value;
            return true;
        }
        if (name_upper == "VTO") { vto_ = value; return true; }
        if (name_upper == "LAMBDA") {
            if (value < 0.0) {
                spdlog::warn("MESFET_{} {}: LAMBDA must be non-negative", polarity_char(), this->name());
                return false;
            }
            lambda_ = value;
            return true;
        }
        if (name_upper == "ALPHA") {
            if (value <= 0.0) {
                spdlog::warn("MESFET_{} {}: ALPHA must be positive", polarity_char(), this->name());
                return false;
            }
            alpha_ = value;
            return true;
        }
        if (name_upper == "VP") {
            if (value <= 0.0) {
                spdlog::warn("MESFET_{} {}: VP must be positive", polarity_char(), this->name());
                return false;
            }
            vp_ = value;
            return true;
        }
        if (name_upper == "CGS" || name_upper == "CGD" || name_upper == "CDS") {
            if (value < 0.0) {
                spdlog::warn("MESFET_{} {}: {} must be non-negative", polarity_char(), this->name(), name_upper);
                return false;
            }
            if (name_upper == "CGS") cgs_ = value;
            else if (name_upper == "CGD") cgd_ = value;
            else cds_ = value;
            return true;
        }

        return false;
    }

    std::vector<std::string> get_perturbable_parameters() const override {
        return {"BETA", "VTO", "LAMBDA", "ALPHA", "VP", "CGS", "CGD", "CDS"};
    }

    // Accessors
    NodeId drain() const { return nodes_[0]; }
    NodeId gate() const { return nodes_[1]; }
    NodeId source() const { return nodes_[2]; }
    MESFETModel model() const { return model_; }
    Real beta() const { return beta_; }
    Real vto() const { return polarity_sign * threshold(); }

    // Keep the card value available for parameter sweeps and sensitivities.
    // The C++ constructor and instance overrides accept a signed Vgs instead.
    void set_model_threshold(Real value) {
        vto_ = value;
        threshold_in_model_frame_ = true;
    }

    /// AREA scales a single device. M copies share their terminal voltages
    /// and contribute independent noise powers.
    void set_instance_scale(Real area, Real copies) {
        const Real scale = area * copies;
        if (!(area >= 0.0 && copies >= 0.0 && std::isfinite(scale)))
            throw std::invalid_argument("MESFET AREA and M must be nonnegative with a finite product");
        if (!std::isfinite(saturation_current_ * scale))
            throw std::invalid_argument("MESFET scaled IS must be finite");
        area_copies_ = scale;
        copies_ = copies;
    }

    void set_gate_saturation_current(Real saturation_current) {
        if (!(saturation_current >= 0.0) || !std::isfinite(saturation_current * area_copies_))
            throw std::invalid_argument("Statz MESFET IS must be finite and nonnegative");
        saturation_current_ = saturation_current;
    }

    /// PB [V], the built-in potential of the gate charge. Statz's charge goes
    /// on linearly from kGateChargeLimit, which PB must therefore exceed.
    void set_gate_potential(Real pb) {
        if (!(pb > kGateChargeLimit) || !std::isfinite(pb))
            throw std::invalid_argument("Statz MESFET PB must be finite and above 0.5 V");
        pb_ = pb;
    }

    void set_junction_gmin(Real conductance) override { junction_gmin_ = conductance; }

    void set_voltage_limiting(bool enable) override { enable_voltage_limiting_ = enable; }

    /// The circuit's temperature [K], which the noise sources take (SPICE's
    /// 4kT). The device's currents do not change with it.
    void set_temperature(Real temp_kelvin) override { temperature_ = temp_kelvin; }
    bool limited_in_last_stamp() const override { return limited_in_last_stamp_; }
    Real lambda() const { return lambda_; }

private:
    static constexpr char polarity_char() { return (Pol == MESFETPolarity::N) ? 'N' : 'P'; }

    // The voltages of the three charges in the N-channel frame: gate-source,
    // gate-drain and drain-source, the other way round for the P channel
    struct BranchVoltages {
        Real gs = 0.0, gd = 0.0, ds = 0.0;
    };

    static BranchVoltages branch_voltages(Real vd, Real vg, Real vs) {
        return {polarity_sign * (vg - vs), polarity_sign * (vg - vd), polarity_sign * (vd - vs)};
    }

    BranchVoltages accepted_branch_voltages(const DenseVector& voltages) const {
        return branch_voltages(core::accepted_node_voltage(voltages, nodes_[0]),
                               core::accepted_node_voltage(voltages, nodes_[1]),
                               core::accepted_node_voltage(voltages, nodes_[2]));
    }

    // Statz's delta and VMAX, as SPICE has them [V]: the width of the change
    // to the pinched-off channel, and the gate voltage from which the charge
    // goes on linearly
    static constexpr Real kGateChargeWidth = 0.2;
    static constexpr Real kGateChargeLimit = 0.5;

    // The charge of the gate and its derivatives by the two gate voltages
    struct GateCharge {
        Real q, gs, gd;
    };

    // Statz et al.: CGS belongs to the junction with the higher voltage, CGD
    // to the other, and the two change places smoothly over 1/ALPHA around
    // VDS = 0. The depletion charge of CGS ends at VTO, where the channel is
    // pinched off. The derivatives agree with the capacitances of ngspice-47's
    // AC analysis within 3e-12 at eight biases (run 2026-12-24).
    GateCharge gate_charge(Real v_gs, Real v_gd) const {
        const Real cgs = area_copies_ * cgs_, cgd = area_copies_ * cgd_;
        if (model_ == MESFETModel::CURTICE) return {cgs * v_gs + cgd * v_gd, cgs, cgd};
        const Real v_ds = v_gs - v_gd;
        const Real spread = std::hypot(v_ds, 1.0 / alpha_);
        const Real higher = 0.5 * (v_gs + v_gd + spread), lower = higher - spread;
        const Real over = higher - threshold();
        const Real width = std::hypot(over, kGateChargeWidth);
        const Real v = 0.5 * (higher + threshold() + width);  // higher, but not below VTO
        const Real depleted = std::min(v, kGateChargeLimit);
        const Real root = std::sqrt(1.0 - depleted / pb_);
        const Real slope = 0.5 * cgs / root * (1.0 + over / width);
        const Real share = 0.5 * (1.0 + v_ds / spread), rest = 1.0 - share;
        return {cgs * (2.0 * depleted / (1.0 + root) + (v - depleted) / root) + cgd * lower,
                slope * share + cgd * rest, slope * rest + cgd * share};
    }

    // The gate charge is one function of two voltages. Its change since the
    // last accepted point, from 0 at 0 V, goes to the gate-source and the
    // gate-drain branch as in SPICE: each takes the change along its own
    // voltage, the mean of the two paths, so that their sum is the change of
    // the gate charge. The slope for the Newton iteration is that of the
    // branch's own voltage.
    std::array<core::Depletion, 2> gate_branches(const BranchVoltages& v) const {
        const GateCharge now = gate_charge(v.gs, v.gd), last = gate_charge(last_.gs, last_.gd);
        const GateCharge source = gate_charge(v.gs, last_.gd), drain = gate_charge(last_.gs, v.gd);
        return {{{cgs_hist_.last_voltage() + 0.5 * (now.q - drain.q + source.q - last.q), 0.5 * (now.gs + source.gs)},
                 {cgd_hist_.last_voltage() + 0.5 * (now.q - source.q + drain.q - last.q), 0.5 * (now.gd + drain.gd)}}};
    }

    // Statz uses the thermal voltage at 27 C for both Schottky junctions.
    // Below -3 VT the inverse-cubic tail joins the exponential with the
    // same current and slope. GMIN is one shunt per parallel copy.
    template<class Matrix>
    void stamp_gate_junctions(Matrix& matrix, const DenseVector& bias, DenseVector* rhs) const {
        if (model_ != MESFETModel::STATZ) return;
        const Real vt = core::compute_thermal_voltage(core::kSpiceReferenceTemperature);
        const Real sat = saturation_current_ * area_copies_;
        const Real shunt = junction_gmin_ * copies_;
        const Real vg = core::safe_get_node_voltage(bias, gate());
        const int gate_row = static_cast<int>(gate()) - 1;
        const std::array<NodeId, 2> contacts{drain(), source()};
        for (std::size_t i = 0; i < contacts.size(); ++i) {
            if (contacts[i] == gate()) continue;
            const int row = static_cast<int>(contacts[i]) - 1;
            Real v = polarity_sign * (vg - core::safe_get_node_voltage(bias, contacts[i]));
            // The high-forward continuation is linear. Once there, the
            // full step within that segment has the same Norton stamp.
            const Real linear_limit = vt * core::EXP_OVERFLOW_LIMIT;
            if (rhs) {
                if (enable_voltage_limiting_ && sat > 0.0 &&
                    (v < linear_limit || junction_bias_[i] < linear_limit)) {
                    const Real vcrit = core::compute_vcrit(vt, sat / copies_);
                    const Real limited = core::limit_junction_step(v, junction_bias_[i], vt, vcrit);
                    limited_in_last_stamp_ |= limited != v;
                    v = limited;
                }
                junction_bias_[i] = v;
            }

            const Real x = v / vt;
            Real current, slope;
            if (x < -3.0) {
                const Real ratio = -3.0 / (std::numbers::e * x);
                const Real tail = ratio * ratio * ratio;
                current = sat * (tail - 1.0);
                slope = -3.0 * sat * tail / v;
            } else {
                current = core::safe_exp_junction(v, vt, sat);
                slope = core::safe_exp_conductance(v, vt, sat / vt, 0.0);
            }
            device_utils::stamp_conductance_ds(matrix, gate_row, row, slope + shunt);
            if (rhs) {
                const Real offset = polarity_sign * (current - slope * v);
                if (gate_row >= 0) (*rhs)[gate_row] -= offset;
                if (row >= 0) (*rhs)[row] += offset;
            }
        }
    }

    // The channel current I = id(v_ctrl, v_ds), from the row `from` to the
    // row `to` (drain to source for N, source to drain for P; -1 is
    // ground), its derivatives by the voltages of drain, gate and source,
    // and the Norton current I - dd V(d) - dg V(g) - ds V(s) of Newton's
    // linearization. The DC, transient and AC stamps all take it from here.
    struct Channel {
        int from, to;
        int d, g, s;
        Real id;
        Real dd, dg, ds;
        Real i_eq;
    };

    template<class Matrix>
    static void stamp_channel(Matrix& matrix, const Channel& ch) {
        const int cols[3] = {ch.d, ch.g, ch.s};
        const Real derivs[3] = {ch.dd, ch.dg, ch.ds};
        for (int k = 0; k < 3; ++k) {
            if (cols[k] < 0) {
                continue;
            }
            if (ch.from >= 0) matrix.add_entry(ch.from, cols[k], derivs[k]);
            if (ch.to >= 0) matrix.add_entry(ch.to, cols[k], -derivs[k]);
        }
    }

    // With limit, the steps of v_ctrl (core::limit_fet_gate_step) and v_ds
    // (core::limit_fet_drain_step) from their last evaluation are limited, as
    // SPICE limits a FET's, and the channel is evaluated and linearized at
    // the limited voltages, which equal the iterate at convergence
    Channel channel_at(const DenseVector& node_voltages, bool limit = false) const {
        auto row = [](NodeId n) { return (n > 0) ? static_cast<int>(n - 1) : -1; };
        Channel ch;
        ch.d = row(nodes_[0]);
        ch.g = row(nodes_[1]);
        ch.s = row(nodes_[2]);
        const Real vd = (ch.d >= 0) ? node_voltages[ch.d] : 0.0;
        const Real vg = (ch.g >= 0) ? node_voltages[ch.g] : 0.0;
        const Real vs = (ch.s >= 0) ? node_voltages[ch.s] : 0.0;

        Real v_ctrl, v_ds;
        compute_effective_voltages(vd, vg, vs, v_ctrl, v_ds);
        Real vd_lin = vd, vg_lin = vg;
        if (limit) {
            const Real ctrl_in = v_ctrl, ds_in = v_ds;
            if (enable_voltage_limiting_) {
                v_ctrl = core::limit_fet_gate_step(v_ctrl, ctrl_last_eval_, threshold());
                v_ds = core::limit_fet_drain_step(v_ds, ds_last_eval_);
            }
            limited_in_last_stamp_ = (v_ctrl != ctrl_in || v_ds != ds_in);
            ctrl_last_eval_ = v_ctrl;
            ds_last_eval_ = v_ds;
            // The terminal voltages of the limited point, the source kept
            if (v_ctrl != ctrl_in) vg_lin = vs + polarity_sign * v_ctrl;
            if (v_ds != ds_in) vd_lin = vs + polarity_sign * v_ds;
        }
        ch.id = compute_drain_current(v_ctrl, v_ds);
        const Real gm = compute_transconductance(v_ctrl, v_ds);
        const Real gds = compute_output_conductance(v_ctrl, v_ds);

        if constexpr (Pol == MESFETPolarity::N) {
            // v_ctrl = Vg - Vs, v_ds = Vd - Vs
            ch.from = ch.d;
            ch.to = ch.s;
            ch.dd = gds;
            ch.dg = gm;
            ch.ds = -gm - gds;
        } else {
            // v_ctrl = Vs - Vg, v_ds = Vs - Vd
            ch.from = ch.s;
            ch.to = ch.d;
            ch.dd = -gds;
            ch.dg = -gm;
            ch.ds = gm + gds;
        }
        ch.i_eq = ch.id - ch.dd * vd_lin - ch.dg * vg_lin - ch.ds * vs;
        return ch;
    }

    void compute_effective_voltages(Real vd, Real vg, Real vs, Real& v_ctrl, Real& v_ds) const {
        if constexpr (Pol == MESFETPolarity::N) {
            v_ctrl = vg - vs;  // Vgs
            v_ds = vd - vs;    // Vds
        } else {
            v_ctrl = vs - vg;  // Vsg
            v_ds = vs - vd;    // Vsd
        }
    }

    Real threshold() const { return threshold_in_model_frame_ ? vto_ : polarity_sign * vto_; }

    // The channel is symmetric, as SPICE's MESFET is: for v_ds < 0 the
    // source acts as the drain, and the same current of the gate against the
    // drain and of -v_ds flows from source to drain. gm and gds are taken
    // from this function, so they follow in either direction.
    Real compute_drain_current(Real v_ctrl, Real v_ds) const {
        if (v_ds < 0.0) {
            return -compute_forward_drain_current(v_ctrl - v_ds, -v_ds);
        }
        return compute_forward_drain_current(v_ctrl, v_ds);
    }

    Real compute_forward_drain_current(Real v_ctrl, Real v_ds) const {
        const Real unit_current = (model_ == MESFETModel::CURTICE) ?
               compute_drain_current_curtice(v_ctrl, v_ds) :
               compute_drain_current_statz(v_ctrl, v_ds);
        return area_copies_ * unit_current;
    }

    Real compute_drain_current_curtice(Real v_ctrl, Real v_ds) const {
        if (v_ctrl < threshold()) {
            return 0.0;
        }

        const Real vov = v_ctrl - threshold();
        const Real clm_factor = 1.0 + lambda_ * std::max(0.0, v_ds);
        const Real sat_factor = std::tanh(alpha_ * std::max(0.0, v_ds));
        const Real id = beta_ * vov * vov * clm_factor * sat_factor;

        return std::max(0.0, id);
    }

    Real compute_drain_current_statz(Real v_ctrl, Real v_ds) const {
        if (v_ctrl < threshold()) {
            return 0.0;
        }

        // Statz: the square law with its doping-tail term B, the cubic
        // approach to saturation at Vds = 3/alpha, and lambda (see the class
        // comment)
        const Real vov = v_ctrl - threshold();
        const Real v_ds_pos = std::max(0.0, v_ds);
        const Real clm_factor = 1.0 + lambda_ * v_ds_pos;
        const Real r = 1.0 - alpha_ * v_ds_pos / 3.0;
        const Real sat_factor = (r > 0.0) ? 1.0 - r * r * r : 1.0;
        const Real id = beta_ * vov * vov / (1.0 + b_ * vov) * clm_factor * sat_factor;

        return std::max(0.0, id);
    }

    Real compute_transconductance(Real v_ctrl, Real v_ds, Real delta = 1e-6) const {
        const Real id_plus = compute_drain_current(v_ctrl + delta, v_ds);
        const Real id_minus = compute_drain_current(v_ctrl - delta, v_ds);
        return (id_plus - id_minus) / (2.0 * delta);
    }

    Real compute_output_conductance(Real v_ctrl, Real v_ds, Real delta = 1e-6) const {
        const Real id_plus = compute_drain_current(v_ctrl, v_ds + delta);
        const Real id_minus = compute_drain_current(v_ctrl, v_ds - delta);
        return (id_plus - id_minus) / (2.0 * delta);
    }

    std::vector<NodeId> nodes_;

    MESFETModel model_;
    Real beta_, vto_, lambda_, alpha_, b_, vp_;
    bool threshold_in_model_frame_ = false;
    Real cgs_, cgd_, cds_, pb_ = kDefaultMesfetPb;
    Real kf_, af_, ef_;
    Real area_copies_ = 1.0, copies_ = 1.0;
    Real saturation_current_ = kDefaultMesfetIs, junction_gmin_ = core::GMIN_DEFAULT;
    mutable std::array<Real, 2> junction_bias_{};
    std::array<Real, 2> saved_junction_bias_{};
    Real tnom_;
    Real temperature_;  // the circuit's, for the noise sources [K]

    // State variables (unified naming)
    bool enable_voltage_limiting_ = true;
    mutable Real ctrl_last_eval_ = 0.0;  // v_ctrl of the last Newton evaluation
    mutable Real ds_last_eval_ = 0.0;    // v_ds of the last Newton evaluation
    Real ctrl_last_eval_saved_ = 0.0;    // the two at save_state
    Real ds_last_eval_saved_ = 0.0;
    mutable bool limited_in_last_stamp_ = false;
    // The accepted charges, and the voltages of the point they belong to
    device_utils::CapacitorHistory cgs_hist_, cgd_hist_, cds_hist_;
    BranchVoltages last_;
    // The accepted state above at save_state
    struct Accepted {
        BranchVoltages last;
        device_utils::CapacitorHistory cgs, cgd, cds;
    } saved_;
};

// Type aliases for backward compatibility
using MESFET_N = MESFET<MESFETPolarity::N>;
using MESFET_P = MESFET<MESFETPolarity::P>;

} // namespace kirimaspice::devices

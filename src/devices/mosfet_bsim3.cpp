// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "kirimaspice/devices/mosfet_bsim3.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <stdexcept>
#include <tuple>

namespace kirimaspice::devices {
namespace {

const BSIM3Params& checked(const BSIM3Params& params, const std::string& name) {
    if (const char* error = params.error()) throw std::invalid_argument("MOSFET " + name + " (BSIM3): " + error);
    return params;
}

std::string lower(std::string name) {
    std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return name;
}

/// The parameter of the card or of the element line with this name
Real BSIM3Params::* parameter_named(const std::string& name) {
    const std::string key = lower(name);
    if (key == "m") return &BSIM3Params::m;
    return bsim3_card_parameter(key == "width" ? "w" : key == "length" ? "l" : key);
}

/// The derivative in the voltage of each terminal, in the order of
/// BSIM3Terminal, from those in VGS, VDS and VBS. The polarity cancels: it
/// turns the signs of the current and of the voltages.
std::array<Real, 4> terminal_slopes(const BSIM3Value& value) {
    const auto& [g, d, b] = value.slope;
    return {g, d, -(g + d + b), b};
}

/// The voltages in the device's own polarity
template <Polarity P>
BSIM3Voltages voltages_of(Real vg, Real vd, Real vs, Real vb) {
    constexpr Real sign = PolarityTraits<P>::voltage_sign;
    return {sign * (vg - vs), sign * (vd - vs), sign * (vb - vs)};
}

/// The voltages at a solution whose element k - 1 is node k
template <Polarity P>
BSIM3Voltages voltages_at(const DenseVector& solution, const MOSFET_BSIM3<P>& device) {
    const auto v = [&](NodeId node) { return core::safe_get_node_voltage(solution, node); };
    return voltages_of<P>(v(device.gate()), v(device.drain()), v(device.source()), v(device.bulk()));
}

/// The voltages at an accepted solution, whose element k is node k
template <Polarity P>
BSIM3Voltages accepted_voltages(const DenseVector& solution, const MOSFET_BSIM3<P>& device) {
    const auto v = [&](NodeId node) { return core::accepted_node_voltage(solution, node); };
    return voltages_of<P>(v(device.gate()), v(device.drain()), v(device.source()), v(device.bulk()));
}

/// The value at v on the tangent at the voltages of the evaluation
Real on_tangent(const BSIM3Value& evaluated, const BSIM3Voltages& at, const BSIM3Voltages& v) {
    const auto& [dg, dd, db] = evaluated.slope;
    return evaluated.value + dg * (v.vgs - at.vgs) + dd * (v.vds - at.vds) + db * (v.vbs - at.vbs);
}

}  // namespace

template <Polarity P>
MOSFET_BSIM3<P>::MOSFET_BSIM3(DeviceId id, const std::string& name, NodeId drain, NodeId gate, NodeId source,
                              NodeId bulk, const BSIM3Params& params)
    : Device(id, name, device_type), nodes_{drain, gate, source, bulk}, card_(checked(params, name)),
      core_(card_, P == Polarity::P) {}

template <Polarity P>
void MOSFET_BSIM3<P>::set_temperature(Real temperature) {
    if (!(temperature > 0.0)) throw std::runtime_error("Temperature must be positive (in Kelvin)");
    core_.set_temperature(temperature);
    forget_last_results();
}

template <Polarity P>
BSIM3Voltages MOSFET_BSIM3<P>::evaluation_point(const BSIM3Voltages& v) const {
    if (!evaluated_at_) return v;
    // The channel below threshold grows at most by the factor e in a thermal
    // voltage, and the current of a junction in NJ of them
    const Real steepest = core::compute_thermal_voltage(core_.temperature()) * std::min(core_.params().nj, 1.0);
    const Real reach = tangent_reach_.step(steepest);
    const auto near = [&](Real BSIM3Voltages::* part) { return std::abs(v.*part - (*evaluated_at_).*part) <= reach; };
    return near(&BSIM3Voltages::vgs) && near(&BSIM3Voltages::vds) && near(&BSIM3Voltages::vbs) ? *evaluated_at_ : v;
}

template <Polarity P>
BSIM3Charges MOSFET_BSIM3<P>::charges(const BSIM3Voltages& v) const {
    const BSIM3Voltages at = evaluation_point(v);
    BSIM3Charges q = last_charges_.at(at, [&] { return core_.charges(at, last_point_.known(at)); });
    if (at != v) {
        for (auto& charge : q) charge.value = on_tangent(charge, at, v);
    }
    return q;
}

template <Polarity P>
void MOSFET_BSIM3<P>::forget_last_results() {
    last_point_.reset();
    last_charges_.reset();
    last_junctions_.reset();
    evaluated_at_.reset();
}

template <Polarity P>
void MOSFET_BSIM3<P>::add_gmin(System& system) const {
    const Real g = junction_gmin_ * card_.m;
    device_utils::stamp_conductance_ds(system.G, kBsim3Bulk, kBsim3Drain, g);
    device_utils::stamp_conductance_ds(system.G, kBsim3Bulk, kBsim3Source, g);
}

template <Polarity P>
void MOSFET_BSIM3<P>::stamp_gmin(MNASystem& mna, const DenseVector& /*node_voltages*/) const {
    System system;
    add_gmin(system);
    system.stamp(mna, terminals());
}

template <Polarity P>
void MOSFET_BSIM3<P>::stamp_dc_linear(MNASystem& mna, const DenseVector& node_voltages) const {
    stamp_gmin(mna, node_voltages);
}

template <Polarity P>
void MOSFET_BSIM3<P>::stamp_dc_nonlinear(MNASystem& mna, const DenseVector& node_voltages) const {
    System system;
    add_currents(system, node_voltages, Analysis::DC);
    system.stamp(mna, terminals());
}

template <Polarity P>
void MOSFET_BSIM3<P>::add_currents(System& system, const DenseVector& node_voltages, Analysis analysis) const {
    const auto iterate = voltages_at(node_voltages, *this);

    // The channel is linearized at voltages whose steps from the last
    // evaluation are limited; at convergence they equal the iterate, or are
    // so near that its tangent holds there (evaluation_point)
    const core::FetVoltages wanted{iterate.vgs, iterate.vds};
    core::FetVoltages at = wanted;
    if (enable_voltage_limiting_ && last_evaluation_) {
        at = core::limit_fet_steps(wanted, last_evaluation_->voltages, last_evaluation_->vth);
    }
    limited_in_last_stamp_ = at != wanted;
    BSIM3Voltages bias{at.vgs, at.vds, iterate.vbs};
    if (analysis == Analysis::TRANSIENT && !limited_in_last_stamp_) bias = evaluation_point(bias);
    evaluated_at_ = bias;
    const auto& op = last_point_.at(bias, [&] { return core_.evaluate(bias); });
    last_evaluation_ = std::isfinite(op.vth) ? std::optional(core::FetEvaluation{at, op.vth}) : std::nullopt;

    // A current of the device from one terminal to another, linearized at v
    const auto stamp = [&](BSIM3Terminal from, BSIM3Terminal to, const BSIM3Value& current, const BSIM3Voltages& v) {
        const auto slopes = terminal_slopes(current);
        for (std::size_t j = 0; j < kTerminals; ++j) {
            if (slopes[j] == 0.0) continue;
            system.G.add_entry(from, j, slopes[j]);
            system.G.add_entry(to, j, -slopes[j]);
        }
        const Real offset = Traits::current_sign * (current.value - current.slope[0] * v.vgs -
                                                    current.slope[1] * v.vds - current.slope[2] * v.vbs);
        system.b[from] -= offset;
        system.b[to] += offset;
    };
    stamp(kBsim3Drain, kBsim3Source, op.ids, bias);
    if (op.drain_substrate.value != 0.0) stamp(kBsim3Drain, kBsim3Bulk, op.drain_substrate, bias);
    if (op.source_substrate.value != 0.0) stamp(kBsim3Source, kBsim3Bulk, op.source_substrate, bias);
    // The steps of the junctions are not limited
    const BSIM3Voltages& junction = limited_in_last_stamp_ ? iterate : bias;
    const auto& currents = last_junctions_.at(junction, [&] {
        return std::array{core_.junction(false, junction), core_.junction(true, junction)};
    });
    stamp(kBsim3Bulk, kBsim3Drain, currents[0], junction);
    stamp(kBsim3Bulk, kBsim3Source, currents[1], junction);
}

template <Polarity P>
void MOSFET_BSIM3<P>::stamp_transient(MNASystem& mna, const DenseVector& node_voltages, Real timestep,
                                      IntegrationMethod method, const BDFCoefficients* bdf_coef,
                                      const TR_BDF2_Coefficients* tr_bdf2_coef) const {
    System system;
    add_gmin(system);
    add_currents(system, node_voltages, Analysis::TRANSIENT);

    cap_dt_ = timestep;
    cap_method_ = method;
    cap_bdf_ = bdf_coef ? std::optional(*bdf_coef) : std::nullopt;
    cap_tr_bdf2_ = tr_bdf2_coef ? std::optional(*tr_bdf2_coef) : std::nullopt;

    // The integration rule applies to the charge of each terminal
    const auto v = voltages_at(node_voltages, *this);
    const auto& q = charges(v);
    for (std::size_t i = 0; i < kTerminals; ++i) {
        const auto rule = history_.charge[i].companion(method, 1.0, timestep, history_.current[i], bdf_coef,
                                                       tr_bdf2_coef);
        const auto slopes = terminal_slopes(q[i]);
        for (std::size_t j = 0; j < kTerminals; ++j) system.G.add_entry(i, j, rule.g * slopes[j]);
        const Real offset = q[i].value - q[i].slope[0] * v.vgs - q[i].slope[1] * v.vds - q[i].slope[2] * v.vbs;
        system.b[i] -= rule.g * Traits::current_sign * offset + rule.i_eq;
    }
    system.stamp(mna, terminals());
}

template <Polarity P>
device_utils::TerminalAdmittance<MOSFET_BSIM3<P>::kTerminals> MOSFET_BSIM3<P>::terminal_admittance(
    Real omega, const DenseVector& solution) const {
    device_utils::TerminalAdmittance<kTerminals> y{};
    const auto v = voltages_at(solution, *this);
    const auto current = [&](BSIM3Terminal from, BSIM3Terminal to, const BSIM3Value& i) {
        const auto slopes = terminal_slopes(i);
        for (std::size_t j = 0; j < kTerminals; ++j) {
            y[from][j] += slopes[j];
            y[to][j] -= slopes[j];
        }
    };
    const auto op = core_.evaluate(v);
    current(kBsim3Drain, kBsim3Source, op.ids);
    current(kBsim3Drain, kBsim3Bulk, op.drain_substrate);
    current(kBsim3Source, kBsim3Bulk, op.source_substrate);
    for (const bool source : {false, true}) {
        auto junction = core_.junction(source, v);
        const Real gmin = junction_gmin_ * card_.m;
        junction.slope[2] += gmin;
        if (!source) junction.slope[1] -= gmin;
        current(kBsim3Bulk, source ? kBsim3Source : kBsim3Drain, junction);
    }
    const auto q = core_.charges(v);
    for (std::size_t i = 0; i < kTerminals; ++i) {
        const auto slopes = terminal_slopes(q[i]);
        for (std::size_t j = 0; j < kTerminals; ++j) y[i][j] += Complex{0.0, omega * slopes[j]};
    }
    return y;
}

template <Polarity P>
void MOSFET_BSIM3<P>::stamp_ac(ComplexMNASystem& mna, Real omega, const DenseVector& dc_solution) const {
    const auto y = terminal_admittance(omega, dc_solution);
    const Terminals node = terminals();
    for (std::size_t i = 0; i < kTerminals; ++i) {
        for (std::size_t j = 0; j < kTerminals; ++j) {
            if (node[i] != NODE_GND && node[j] != NODE_GND) mna.Y.add_entry(node[i] - 1, node[j] - 1, y[i][j]);
        }
    }
}

template <Polarity P>
void MOSFET_BSIM3<P>::accept_solution(const DenseVector& node_voltages) {
    const auto& q = charges(accepted_voltages(node_voltages, *this));
    for (std::size_t i = 0; i < kTerminals; ++i) {
        const Real charge = Traits::current_sign * q[i].value;
        if (cap_dt_ > 0.0) {
            history_.charge[i].accept_step(charge, 1.0, history_.current[i], cap_method_, cap_dt_,
                                           cap_bdf_ ? &*cap_bdf_ : nullptr, cap_tr_bdf2_ ? &*cap_tr_bdf2_ : nullptr);
        } else {
            history_.charge[i].initialize(charge);
            history_.current[i] = 0.0;
        }
    }
    cap_dt_ = 0.0;
}

template <Polarity P>
void MOSFET_BSIM3<P>::reset_state() {
    history_ = {};
    saved_history_ = {};
    last_evaluation_.reset();
    saved_last_evaluation_.reset();
    evaluated_at_.reset();
    saved_evaluated_at_.reset();
    limited_in_last_stamp_ = false;
    cap_dt_ = 0.0;
    cap_method_ = IntegrationMethod::BACKWARD_EULER;
    cap_bdf_.reset();
    cap_tr_bdf2_.reset();
}

template <Polarity P>
void MOSFET_BSIM3<P>::append_charges(const DenseVector& node_voltages, std::vector<Real>& charges) const {
    for (const auto& q : this->charges(accepted_voltages(node_voltages, *this))) {
        charges.push_back(Traits::current_sign * q.value);
    }
}

template <Polarity P>
std::optional<Real> MOSFET_BSIM3<P>::get_parameter(const std::string& name) const {
    const auto parameter = parameter_named(name);
    if (!parameter) return std::nullopt;
    // A parameter that the card leaves to others has the value the core gives it
    const Real given = card_.*parameter;
    return std::isnan(given) ? core_.params().*parameter : given;
}

template <Polarity P>
bool MOSFET_BSIM3<P>::set_parameter(const std::string& name, Real value) {
    const auto parameter = parameter_named(name);
    if (!parameter) return false;
    BSIM3Params changed = card_;
    changed.*parameter = value;
    if (changed.error()) return false;
    try {
        core_ = BSIM3Core(changed, P == Polarity::P, core_.temperature());
    } catch (const std::exception&) {  // BSIM3Core refuses the values
        return false;
    }
    card_ = std::move(changed);
    last_evaluation_.reset();
    forget_last_results();
    return true;
}

template <Polarity P>
typename MOSFET_BSIM3<P>::Region MOSFET_BSIM3<P>::get_region(Real vgs, Real vds, Real vbs) const {
    const auto op = core_.evaluate({vgs, vds, vbs});
    if (vgs <= op.vth) return Region::CUTOFF;
    return vds < op.vdsat ? Region::LINEAR : Region::SATURATION;
}

template <Polarity P>
void MOSFET_BSIM3<P>::get_gate_capacitances(Real vgs, Real vds, Real vbs, Real& cgs, Real& cgd, Real& cgb) const {
    const auto slopes = terminal_slopes(core_.gate_charges({vgs, vds, vbs})[kBsim3Gate]);
    cgs = -slopes[kBsim3Source];
    cgd = -slopes[kBsim3Drain];
    cgb = -slopes[kBsim3Bulk];
}

template <Polarity P>
void MOSFET_BSIM3<P>::get_junction_capacitances(Real vbd, Real vbs, Real& cbd, Real& cbs) const {
    cbd = core_.junction_charge(false, vbd).second;
    cbs = core_.junction_charge(true, vbs).second;
}

template <Polarity P>
std::vector<NoiseSource> MOSFET_BSIM3<P>::get_noise_sources(const DenseVector& dc_solution, Real frequency) const {
    const auto noise = core_.noise(voltages_at(dc_solution, *this));
    std::vector<NoiseSource> sources;
    sources.push_back({name_ + "_thermal", drain(), source(),
                       core::thermal_noise_current_sq(noise.thermal_conductance, 1.0, core_.temperature()), true});
    if (noise.flicker_power > 0.0 && frequency > 0.0) {
        sources.push_back({name_ + "_flicker", drain(), source(),
                           noise.flicker_power / std::pow(frequency, card_.ef), true});
    }
    return sources;
}

template <Polarity P>
OperatingValues MOSFET_BSIM3<P>::operating_values(const DenseVector& x) const {
    const BSIM3Voltages v = voltages_at(x, *this);
    const auto channel = core_.evaluate(v);
    Real cgs, cgd, cgb;
    get_gate_capacitances(v.vgs, v.vds, v.vbs, cgs, cgd, cgb);
    return FetOperatingPoint{.id = channel.ids.value, .vgs = v.vgs, .vds = v.vds, .vbs = v.vbs,
                             .vth = channel.vth, .vdsat = channel.vdsat,
                             .gm = channel.ids.slope[0], .gds = channel.ids.slope[1], .gmb = channel.ids.slope[2],
                             .cgs = cgs, .cgd = cgd, .cgb = cgb}
        .values(PolarityTraits<P>::voltage_sign);
}

template class MOSFET_BSIM3<Polarity::N>;
template class MOSFET_BSIM3<Polarity::P>;

}  // namespace kirimaspice::devices

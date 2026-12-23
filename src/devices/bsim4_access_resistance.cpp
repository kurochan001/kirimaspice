// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "kirimaspice/devices/bsim4_access_resistance.hpp"
#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/core/device_utils.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace kirimaspice::devices {

BSIM4AccessResistance::BSIM4AccessResistance(DeviceId id, const std::string& name, NodeId contact,
        NodeId diffusion, NodeId gate, NodeId bulk, BranchId branch, std::shared_ptr<const BSIM4Params> params,
        bool source, Real polarity)
    : Device(id, name, DeviceType::BSIM4_ACCESS_RESISTANCE), nodes_{contact, diffusion, gate, bulk},
      branch_(branch), params_(std::move(params)), source_(source), polarity_(polarity),
      width_factor_(std::pow(params_->junction_width() * 1e6, params_->wr) * params_->nf *
                    params_->parallel_copies() * params_->channel_current_factor()),
      sheet_(params_->diffusion_resistance(source)) {
    set_temperature(temperature_);
}

void BSIM4AccessResistance::set_temperature(Real kelvin) {
    temperature_ = kelvin;
    auto scaled = [&](Real nominal) {
        return std::max(0.0, params_->transport_parameter(nominal, params_->prt, kelvin)) / width_factor_;
    };
    minimum_ = scaled(source_ ? params_->rswmin : params_->rdwmin);
    variable_ = scaled(source_ ? params_->rsw : params_->rdw);
    // The flat-band voltage between gate and diffusion, as the BSIM4 4.8.3
    // code has it (vfbsd in b4temp.c): the thermal voltage is that of TNOM,
    // and VFBSDOFF acts on the gate tunnelling current only. The manual
    // (4.18 and 13.5) takes the operating temperature and adds VFBSDOFF.
    flat_band_ = 0.0;
    if (params_->ngate > 0.0 && params_->nsd > 0.0) {
        flat_band_ = bsim4_thermal_voltage(params_->tnom) * std::log(params_->ngate / params_->nsd);
    }
}

BSIM4AccessResistance::Resistance BSIM4AccessResistance::evaluate(const DenseVector& x) const {
    const Real vi = core::safe_get_node_voltage(x, nodes_[1]);
    const Real vg = polarity_ * (core::safe_get_node_voltage(x, nodes_[2]) - vi) - flat_band_;
    const Real vb = polarity_ * (core::safe_get_node_voltage(x, nodes_[3]) - vi);
    const Real gate_radius = std::hypot(vg, 0.01);
    const Real overdrive = vg >= 0.0 ? 0.5 * (gate_radius + vg) : 0.00005 / (gate_radius - vg);
    const Real inv = 1.0 / (1.0 + params_->prwg * overdrive);
    const Real bias = inv - params_->prwb * vb;
    const Real radius = std::hypot(bias, 0.1);
    const Real shape = bias >= 0.0 ? 0.5 * (radius + bias) : 0.005 / (radius - bias);
    const Real slope = polarity_ * variable_ * shape / radius;
    return {sheet_ + minimum_ + variable_ * shape,
            -slope * inv * inv * params_->prwg * overdrive / gate_radius,
            -slope * params_->prwb};
}

template<class Matrix>
Real BSIM4AccessResistance::stamp(Matrix& matrix, std::size_t num_nodes, const DenseVector& x) const {
    const auto br = num_nodes + branch_;
    const Real current = x.at(br);
    const auto [r, dg, db] = evaluate(x);
    // Newton row for Vcontact - Vdiffusion - R(Vg-Vdiffusion,Vb-Vdiffusion)*I.
    if (nodes_[0] != NODE_GND) {
        matrix.add_entry(nodes_[0] - 1, br, 1.0);
        matrix.add_entry(br, nodes_[0] - 1, 1.0);
    }
    if (nodes_[1] != NODE_GND) {
        matrix.add_entry(nodes_[1] - 1, br, -1.0);
        matrix.add_entry(br, nodes_[1] - 1, -1.0 + current * (dg + db));
    }
    if (nodes_[2] != NODE_GND) matrix.add_entry(br, nodes_[2] - 1, -current * dg);
    if (nodes_[3] != NODE_GND) matrix.add_entry(br, nodes_[3] - 1, -current * db);
    matrix.add_entry(br, br, -r);
    const Real vi = core::safe_get_node_voltage(x, nodes_[1]);
    return -current * (dg * (core::safe_get_node_voltage(x, nodes_[2]) - vi)
                     + db * (core::safe_get_node_voltage(x, nodes_[3]) - vi));
}

void BSIM4AccessResistance::stamp_dc_nonlinear(MNASystem& system, const DenseVector& x) const {
    system.b[system.num_nodes + branch_] += stamp(system.G, system.num_nodes, x);
}

void BSIM4AccessResistance::stamp_dc_linear(MNASystem& system, const DenseVector& x) const {
    stamp_dc_nonlinear(system, x);
}

void BSIM4AccessResistance::stamp_transient(MNASystem& system, const DenseVector& x, Real, IntegrationMethod,
        const BDFCoefficients*, const TR_BDF2_Coefficients*) const {
    stamp_dc_nonlinear(system, x);
}

void BSIM4AccessResistance::stamp_ac(ComplexMNASystem& system, Real, const DenseVector& x) const {
    stamp(system.Y, system.num_nodes, x);
}

std::vector<NoiseSource> BSIM4AccessResistance::get_noise_sources(const DenseVector& x, Real) const {
    const Real r = evaluate(x).value;
    if (!(r > 0.0)) return {};
    return {{name() + "_thermal", nodes_[0], nodes_[1],
             core::thermal_noise_current_sq(1.0 / r, 1.0, temperature_), true}};
}

}  // namespace kirimaspice::devices

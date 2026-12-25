// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "kirimaspice/devices/self_heating.hpp"

#include "kirimaspice/devices/device_evaluation_error.hpp"
#include "kirimaspice/util/string_utils.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace kirimaspice::devices {

namespace {

/// The step of the temperature for the slopes, as a fraction of it: the
/// equations change by a few percent per kelvin at most, so that both the
/// curvature over the step and the rounding stay far below the slope
constexpr Real kTemperatureStep = 1e-5;

/// The step of the charges for AC [s]. A charge divided by it is a current of
/// the size of the conducted ones, from which it is told apart
constexpr Real kChargeStep = 1e-9;

}  // namespace

HeatedElement::HeatedElement(std::shared_ptr<Device> element, NodeId junction, JunctionScale scale)
    : Device(element->id(), element->name(), DeviceType::HEATED_ELEMENT),
      element_(std::move(element)),
      junction_(junction),
      scale_(scale),
      // The third node of a diode with VP holds a charge
      terminals_(element_->type() == DeviceType::DIODE ? 2 : element_->nodes().size()),
      nodes_(element_->nodes()),
      ambient_(300.15),
      last_(ambient_) {
    Device::set_parallel_copies(element_->parallel_copies());
    scratch_.resize(*std::ranges::max_element(nodes_), 0);
    nodes_.push_back(junction_);
}

void HeatedElement::set_temperature(Real temp_kelvin) {
    element_->set_temperature(temp_kelvin);
    ambient_ = last_ = temp_kelvin;
}

void HeatedElement::set_parallel_copies(Real copies) {
    Device::set_parallel_copies(copies);
    element_->set_parallel_copies(copies);
}

void HeatedElement::reset_state() {
    element_->reset_state();
    last_ = ambient_;
    limited_ = false;
}

Device::Checkpoint HeatedElement::checkpoint() {
    return [this, element = element_->checkpoint(), last = last_, limited = limited_] {
        if (element) element();
        last_ = last;
        limited_ = limited;
    };
}

// ---------------------------------------------------------------------- the stamps

template <class Stamp>
void HeatedElement::sample(Sample& result, Real temp, const Checkpoint& start, const DenseVector& node_voltages,
                           const Stamp& stamp) const {
    // From the same state each time, so that the limiting of the voltages,
    // which goes on from the last evaluation, gives the same ones
    if (start) start();
    element_->set_temperature(temp);
    scratch_.G.clear();
    const auto& nodes = element_->nodes();
    for (const NodeId node : nodes) {
        if (node != NODE_GND) scratch_.b[node - 1] = 0.0;
    }
    stamp(scratch_);

    std::swap(result.g, scratch_.G);
    result.b.assign(nodes.size(), 0.0);
    result.current.assign(nodes.size(), 0.0);
    for (std::size_t k = 0; k < nodes.size(); ++k) {
        if (nodes[k] == NODE_GND || std::ranges::find(nodes, nodes[k]) != nodes.begin() + k) continue;
        result.b[k] = scratch_.b[nodes[k] - 1];
        result.current[k] = -result.b[k];
        for (std::size_t e = 0; e < result.g.nnz(); ++e) {
            if (result.g.rows[e] != nodes[k] - 1) continue;
            result.current[k] += result.g.values[e] * core::safe_get_node_voltage(node_voltages, result.g.cols[e] + 1);
        }
    }
}

void HeatedElement::add(const Sample& sample, MNASystem& mna) const {
    for (std::size_t e = 0; e < sample.g.nnz(); ++e) {
        mna.G.add_entry(sample.g.rows[e], sample.g.cols[e], sample.g.values[e]);
    }
    const auto& nodes = element_->nodes();
    for (std::size_t k = 0; k < nodes.size(); ++k) {
        if (nodes[k] != NODE_GND) mna.b[nodes[k] - 1] += sample.b[k];
    }
}

template <class Transient>
void HeatedElement::stamp_at(MNASystem& mna, const DenseVector& node_voltages, const Transient* transient) const {
    const auto& nodes = element_->nodes();
    const auto voltage = [&](std::size_t k) { return core::safe_get_node_voltage(node_voltages, nodes[k]); };
    const auto dc = [&](MNASystem& system) {
        element_->stamp_dc_linear(system, node_voltages);
        element_->stamp_dc_nonlinear(system, node_voltages);
    };
    const Checkpoint start = element_->checkpoint();
    if (held_) {
        if (transient) {
            sample(samples_[0], *held_, start, node_voltages, *transient);
        } else {
            sample(samples_[0], *held_, start, node_voltages, dc);
        }
        add(samples_[0], mna);
        limited_ = false;
        last_ = *held_;
        return;
    }
    const Real junction = junction_voltage(node_voltages), wanted = kelvin(junction);
    // The iterate may lie far from any temperature: a step of a quarter at
    // most, and no temperature at which the element has no parameters
    Real temp = std::clamp(wanted, 0.8 * last_, 1.25 * last_);
    auto& [warm, cold, warm_dc, cold_dc, unused] = samples_;
    const auto evaluate = [&] {
        const Real above = temp * (1.0 + kTemperatureStep);
        sample(warm_dc, above, start, node_voltages, dc);
        sample(cold_dc, temp, start, node_voltages, dc);
        if (!transient) return;
        sample(warm, above, start, node_voltages, *transient);
        sample(cold, temp, start, node_voltages, *transient);
    };
    for (int halvings = 0;; ++halvings) {
        try {
            evaluate();
            break;
        } catch (const DeviceEvaluationError&) {
            if (temp == last_) throw;
            temp = halvings < 20 ? 0.5 * (temp + last_) : last_;
        }
    }
    limited_ = temp != wanted;
    last_ = temp;

    // The currents, with their slopes in the temperature from where they were taken
    const Real at = junction + (temp - wanted), step = temp * kTemperatureStep;
    const Sample& electric = transient ? cold : cold_dc;
    const Sample& electric_warm = transient ? warm : warm_dc;
    add(electric, mna);
    for (std::size_t k = 0; k < nodes.size(); ++k) {
        if (nodes[k] == NODE_GND) continue;
        const Real slope = (electric_warm.current[k] - electric.current[k]) / step;
        if (junction_ != NODE_GND) mna.G.add_entry(nodes[k] - 1, junction_ - 1, slope);
        mna.b[nodes[k] - 1] += slope * at;
    }
    if (junction_ == NODE_GND) return;

    // The power P = sum of V I flows into the junction
    Real slope = 0.0, constant = 0.0;
    for (std::size_t k = 0; k < terminals_; ++k) {
        if (nodes[k] == NODE_GND) continue;
        const Real v = voltage(k);
        slope += v * (warm_dc.current[k] - cold_dc.current[k]) / step;
        constant -= v * (cold_dc.current[k] + cold_dc.b[k]);
        mna.G.add_entry(junction_ - 1, nodes[k] - 1, -cold_dc.current[k]);
        for (std::size_t e = 0; e < cold_dc.g.nnz(); ++e) {
            if (cold_dc.g.rows[e] == nodes[k] - 1) {
                mna.G.add_entry(junction_ - 1, cold_dc.g.cols[e], -v * cold_dc.g.values[e]);
            }
        }
    }
    mna.G.add_entry(junction_ - 1, junction_ - 1, -slope);
    mna.b[junction_ - 1] += constant - slope * at;
}

void HeatedElement::stamp_dc_nonlinear(MNASystem& mna, const DenseVector& node_voltages) const {
    stamp_at<void (*)(MNASystem&)>(mna, node_voltages, nullptr);
}

void HeatedElement::stamp_transient(MNASystem& mna, const DenseVector& node_voltages, Real timestep,
                                    IntegrationMethod method, const BDFCoefficients* bdf_coef,
                                    const TR_BDF2_Coefficients* tr_bdf2_coef) const {
    const auto transient = [&](MNASystem& system) {
        element_->stamp_transient(system, node_voltages, timestep, method, bdf_coef, tr_bdf2_coef);
    };
    stamp_at(mna, node_voltages, &transient);
}

void HeatedElement::stamp_ac(ComplexMNASystem& sys, Real omega, const DenseVector& dc_solution) const {
    const std::scoped_lock lock(small_signal_);
    const auto& nodes = element_->nodes();
    const Real temp = kelvin(junction_voltage(dc_solution)), step = temp * kTemperatureStep;
    const Checkpoint start = element_->checkpoint();
    const auto dc = [&](MNASystem& system) {
        element_->set_voltage_limiting(false);
        element_->stamp_dc_linear(system, dc_solution);
        element_->stamp_dc_nonlinear(system, dc_solution);
    };
    const auto charging = [&](MNASystem& system) {
        element_->set_voltage_limiting(false);
        element_->stamp_transient(system, dc_solution, kChargeStep, IntegrationMethod::BACKWARD_EULER);
    };
    auto& [warm, cold, warm_charging, cold_charging, bias] = samples_;
    sample(warm, temp + step, start, dc_solution, dc);
    sample(cold, temp - step, start, dc_solution, dc);
    sample(warm_charging, temp + step, start, dc_solution, charging);
    sample(cold_charging, temp - step, start, dc_solution, charging);
    sample(bias, temp, start, dc_solution, dc);
    if (start) start();
    element_->set_temperature(temp);
    element_->stamp_ac(sys, omega, dc_solution);
    if (junction_ == NODE_GND) return;

    Real power_slope = 0.0;
    for (std::size_t k = 0; k < nodes.size(); ++k) {
        if (nodes[k] == NODE_GND) continue;
        const Real current = (warm.current[k] - cold.current[k]) / (2.0 * step);
        const Real charging_current = (warm_charging.current[k] - cold_charging.current[k]) / (2.0 * step);
        const Real charge = (charging_current - current) * kChargeStep;
        sys.Y.add_entry(nodes[k] - 1, junction_ - 1, Complex(current, omega * charge));
        if (k >= terminals_) continue;
        const Real v = core::safe_get_node_voltage(dc_solution, nodes[k]);
        power_slope += v * current;
        sys.Y.add_entry(junction_ - 1, nodes[k] - 1, Complex(-bias.current[k]));
        for (std::size_t e = 0; e < bias.g.nnz(); ++e) {
            if (bias.g.rows[e] == nodes[k] - 1) {
                sys.Y.add_entry(junction_ - 1, bias.g.cols[e], Complex(-v * bias.g.values[e]));
            }
        }
    }
    sys.Y.add_entry(junction_ - 1, junction_ - 1, Complex(-power_slope));
}

std::vector<NoiseSource> HeatedElement::get_noise_sources(const DenseVector& dc_solution, Real frequency) const {
    const std::scoped_lock lock(small_signal_);
    element_->set_temperature(kelvin(junction_voltage(dc_solution)));
    return element_->get_noise_sources(dc_solution, frequency);
}

void HeatedElement::accept_solution(const DenseVector& node_voltages) {
    element_->set_temperature(kelvin(core::accepted_node_voltage(node_voltages, junction_)));
    element_->accept_solution(node_voltages);
}

void HeatedElement::append_charges(const DenseVector& node_voltages, std::vector<Real>& charges) const {
    element_->set_temperature(kelvin(core::accepted_node_voltage(node_voltages, junction_)));
    element_->append_charges(node_voltages, charges);
}

// ---------------------------------------------------------------------- the way of the heat

const char* HeatPathCard::error() const {
    if (!(resistance > 0.0) || !std::isfinite(resistance)) return "the thermal resistance must be positive";
    if (!(capacitance >= 0.0) || !std::isfinite(capacitance)) return "the heat capacity must not be negative";
    if (!(case_resistance >= 0.0) || !std::isfinite(case_resistance)) return "RTHCA must be positive";
    return nullptr;
}

HeatPath::HeatPath(DeviceId id, const std::string& name, NodeId junction, std::optional<NodeId> case_node,
                   const HeatPathCard& card)
    : Device(id, name, DeviceType::HEAT_PATH), nodes_{junction}, card_(card) {
    if (case_node) nodes_.push_back(*case_node);
    const char* error = card_.error();
    if (!error && has_case() != (card_.case_resistance > 0.0)) error = "RTHCA goes with a case";
    if (error) throw std::runtime_error(name + ": " + error);
}

template <class Matrix>
void HeatPath::stamp_conductances(Matrix& matrix) const {
    using Value = typename std::remove_cvref_t<decltype(matrix.values)>::value_type;
    const Real inner = parallel_copies() / card_.resistance;
    const NodeId junction = nodes_[0], outer = has_case() ? nodes_[1] : NODE_GND;
    if (junction != NODE_GND) matrix.add_entry(junction - 1, junction - 1, Value(inner));
    if (outer == NODE_GND) return;
    matrix.add_entry(outer - 1, outer - 1, Value(inner + parallel_copies() / card_.case_resistance));
    if (junction == NODE_GND) return;
    matrix.add_entry(junction - 1, outer - 1, Value(-inner));
    matrix.add_entry(outer - 1, junction - 1, Value(-inner));
}

void HeatPath::stamp_dc_linear(MNASystem& mna, const DenseVector&) const {
    stamp_conductances(mna.G);
    if (has_case() && nodes_[1] != NODE_GND) {
        mna.b[nodes_[1] - 1] += parallel_copies() / card_.case_resistance * (ambient_ - 273.15);
    }
}

void HeatPath::stamp_transient(MNASystem& mna, const DenseVector& node_voltages, Real timestep,
                               IntegrationMethod method, const BDFCoefficients* bdf_coef,
                               const TR_BDF2_Coefficients* tr_bdf2_coef) const {
    stamp_dc_linear(mna, node_voltages);
    if (!is_dynamic() || nodes_[0] == NODE_GND) return;
    history_.stamp(mna, static_cast<int>(nodes_[0] - 1), -1, parallel_copies() * card_.capacitance, method, timestep,
                   bdf_coef, tr_bdf2_coef);
}

void HeatPath::stamp_ac(ComplexMNASystem& sys, Real omega, const DenseVector&) const {
    stamp_conductances(sys.Y);
    if (nodes_[0] == NODE_GND) return;
    sys.Y.add_entry(nodes_[0] - 1, nodes_[0] - 1, Complex(0.0, omega * parallel_copies() * card_.capacitance));
}

void HeatPath::accept_solution(const DenseVector& node_voltages) {
    history_.accept(core::accepted_node_voltage(node_voltages, nodes_[0]));
}

void HeatPath::restore_state() {
    history_ = saved_history_;
    history_.discard_trial();
}

void HeatPath::reset_state() {
    history_ = {};
    saved_history_ = {};
}

Real HeatPathCard::* HeatPath::parameter_of(const std::string& name) const {
    if (util::equals_icase(name, has_case() ? "RTHJC" : "RTH0")) return &HeatPathCard::resistance;
    if (util::equals_icase(name, has_case() ? "CTHJ" : "CTH0")) return &HeatPathCard::capacitance;
    if (has_case() && util::equals_icase(name, "RTHCA")) return &HeatPathCard::case_resistance;
    return nullptr;
}

std::optional<Real> HeatPath::get_parameter(const std::string& name) const {
    const auto parameter = parameter_of(name);
    return parameter ? std::optional(card_.*parameter) : std::nullopt;
}

bool HeatPath::set_parameter(const std::string& name, Real value) {
    const auto parameter = parameter_of(name);
    if (!parameter) return false;
    HeatPathCard changed = card_;
    changed.*parameter = value;
    if (changed.error() || has_case() != (changed.case_resistance > 0.0)) return false;
    card_ = changed;
    return true;
}

std::vector<std::string> HeatPath::get_perturbable_parameters() const {
    if (has_case()) return {"RTHJC", "CTHJ", "RTHCA"};
    return {"RTH0", "CTH0"};
}

}  // namespace kirimaspice::devices

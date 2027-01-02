// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The self-heating of a power device (THERMAL on its element line, as in
// ngspice). The temperature of the junction is the voltage of a node, 1 V for
// 1 K, and the current into that node is the dissipated power, 1 A for 1 W.
// Each electrical element of the device is wrapped in a HeatedElement, which
// evaluates it at that temperature and sends its power to the node, and a
// HeatPath carries the heat from there to the ambient.

#pragma once

#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/devices/device.hpp"

#include <memory>
#include <array>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace kirimaspice::devices {

/// What the voltage of the junction's node means
enum class JunctionScale {
    CELSIUS,   ///< its temperature in degrees Celsius (the tj of a VDMOS)
    RISE,      ///< its temperature above that of the device (the tj of a diode)
};

/// An element at the temperature of a node, to which it sends its power.
///
/// The element keeps its equations: it is stamped at that temperature T as at
/// any other, and once more a little above it, whose difference gives the
/// slopes in T. The power is the sum of V I over the terminals, with the
/// currents of the DC stamp, as nothing of the current of a capacitance
/// becomes heat.
class HeatedElement : public Device {
public:
    /// junction: the node of the temperature
    HeatedElement(std::shared_ptr<Device> element, NodeId junction, JunctionScale scale);

    const Device& element() const { return *element_; }

    NodeId junction() const { return junction_; }
    /// Evaluates the element at the temperature that this voltage of the
    /// junction means, whatever the node has, and leaves its power out; without
    /// a value, at that of the node again
    void hold_junction(std::optional<Real> voltage) {
        held_ = voltage ? std::optional(kelvin(*voltage)) : std::nullopt;
    }

    /// Those of the element, then the junction
    const std::vector<NodeId>& nodes() const override { return nodes_; }
    /// The power enters the junction from nowhere, so that no law of the
    /// currents is left for the nodes there
    std::vector<CurrentPath> current_paths(Flow flow) const override {
        auto paths = element_->current_paths(flow);
        paths.push_back({junction_, NODE_GND});
        return paths;
    }

    void stamp_dc_linear(MNASystem&, const DenseVector&) const override {}
    void stamp_dc_nonlinear(MNASystem& mna, const DenseVector& node_voltages) const override;
    void stamp_transient(MNASystem& mna, const DenseVector& node_voltages, Real timestep, IntegrationMethod method,
                         const BDFCoefficients* bdf_coef = nullptr,
                         const TR_BDF2_Coefficients* tr_bdf2_coef = nullptr) const override;
    void stamp_ac(ComplexMNASystem& sys, Real omega, const DenseVector& dc_solution) const override;
    std::vector<NoiseSource> get_noise_sources(const DenseVector& dc_solution, Real frequency) const override;

    bool is_linear() const override { return false; }
    bool is_dynamic() const override { return element_->is_dynamic(); }
    bool rhs_rows_covered_by_matrix() const override { return true; }

    /// The temperature of the device without its own heat
    void set_temperature(Real temp_kelvin) override;
    void set_junction_gmin(Real gmin) override { element_->set_junction_gmin(gmin); }
    void set_parallel_copies(Real copies) override;
    void set_voltage_limiting(bool enable) override { element_->set_voltage_limiting(enable); }
    void set_transient_tolerance(Real reltol) override { element_->set_transient_tolerance(reltol); }
    bool limited_in_last_stamp() const override { return limited_ || element_->limited_in_last_stamp(); }

    Checkpoint checkpoint() override;
    void save_state() override { element_->save_state(); }
    void restore_state() override { element_->restore_state(); }
    void reset_state() override;
    void accept_solution(const DenseVector& node_voltages) override;
    Real get_charge() const override { return element_->get_charge(); }
    void append_charges(const DenseVector& node_voltages, std::vector<Real>& charges) const override;

    std::optional<Real> get_parameter(const std::string& name) const override { return element_->get_parameter(name); }
    bool set_parameter(const std::string& name, Real value) override { return element_->set_parameter(name, value); }
    std::vector<std::string> get_perturbable_parameters() const override {
        return element_->get_perturbable_parameters();
    }

private:
    /// The entries of one stamp of the element and the currents, at the given
    /// voltages, that it draws from its nodes
    struct Sample {
        SparseMatrix g;
        std::vector<Real> b, current;  // for each node of the element
    };

    Real junction_voltage(const DenseVector& node_voltages) const {
        return core::safe_get_node_voltage(node_voltages, junction_);
    }
    Real kelvin(Real junction_voltage) const {
        return junction_voltage + (scale_ == JunctionScale::CELSIUS ? 273.15 : ambient_);
    }
    /// Stamps the element at a temperature
    template <class Stamp>
    void sample(Sample& result, Real temp, const Checkpoint& start, const DenseVector& node_voltages,
                const Stamp& stamp) const;
    void add(const Sample& sample, MNASystem& mna) const;
    /// Stamps the element, as transient(mna) does or, without it, at DC, and its power
    template <class Transient>
    void stamp_at(MNASystem& mna, const DenseVector& node_voltages, const Transient* transient) const;

    std::shared_ptr<Device> element_;
    NodeId junction_;
    JunctionScale scale_;
    std::size_t terminals_;       // the nodes of the element that carry a current, the first ones
    std::vector<NodeId> nodes_;
    Real ambient_;                // [K]
    mutable Real last_;           // the temperature of the last evaluation [K]
    mutable bool limited_ = false;
    std::optional<Real> held_;    // the temperature of hold_junction [K]
    mutable MNASystem scratch_;
    mutable std::array<Sample, 5> samples_;  // of one stamp, kept for their memory
    // AC and noise solve their frequencies in parallel, and an evaluation sets
    // the temperature of the element
    mutable std::mutex small_signal_;
};

/// The way of the heat from the junction to the ambient, for one device
struct HeatPathCard {
    Real resistance = 0.0;        ///< From the junction to the case, or to the ambient without one [K/W]
    Real capacitance = 0.0;       ///< Of the junction [J/K]
    Real case_resistance = 0.0;   ///< From the case to the ambient [K/W]; only with a case
    /// What the model cannot take, or null
    const char* error() const;
};

/// The thermal resistances and the heat capacity of a power device: from the
/// junction to the case and from there to the ambient, whose temperature is
/// that of the device without its own heat (VDMOS), or from the junction to
/// the ambient, from which the node of the junction counts (diode).
class HeatPath : public Device {
public:
    HeatPath(DeviceId id, const std::string& name, NodeId junction, std::optional<NodeId> case_node,
             const HeatPathCard& card);

    const std::vector<NodeId>& nodes() const override { return nodes_; }
    std::vector<CurrentPath> current_paths(Flow) const override { return {{nodes_[0], NODE_GND}, {nodes_.back(), NODE_GND}}; }

    void stamp_dc_linear(MNASystem& mna, const DenseVector&) const override;
    void stamp_dc_nonlinear(MNASystem&, const DenseVector&) const override {}
    void stamp_transient(MNASystem& mna, const DenseVector& node_voltages, Real timestep, IntegrationMethod method,
                         const BDFCoefficients* bdf_coef = nullptr,
                         const TR_BDF2_Coefficients* tr_bdf2_coef = nullptr) const override;
    void stamp_ac(ComplexMNASystem& sys, Real omega, const DenseVector&) const override;

    bool is_linear() const override { return true; }
    bool is_dynamic() const override { return card_.capacitance > 0.0; }
    void set_temperature(Real temp_kelvin) override { ambient_ = temp_kelvin; }

    /// The voltage of the junction's node without any heat
    Real idle_voltage() const { return has_case() ? ambient_ - 273.15 : 0.0; }
    /// The temperature [K] of a voltage of that node
    Real kelvin(Real junction_voltage) const { return ambient_ + (junction_voltage - idle_voltage()); }
    /// From the junction to the ambient [W/K]
    Real conductance() const { return parallel_copies() / (card_.resistance + card_.case_resistance); }

    Checkpoint checkpoint() override { return checkpoint_fields(history_, saved_history_); }
    void save_state() override { saved_history_ = history_; }
    void restore_state() override;
    void reset_state() override;
    void accept_solution(const DenseVector& node_voltages) override;

    /// RTHJC, CTHJ and RTHCA of a VDMOS, RTH0 and CTH0 of a diode
    std::optional<Real> get_parameter(const std::string& name) const override;
    bool set_parameter(const std::string& name, Real value) override;
    std::vector<std::string> get_perturbable_parameters() const override;

private:
    /// Adds the conductances of all copies
    template <class Matrix>
    void stamp_conductances(Matrix& matrix) const;
    Real HeatPathCard::* parameter_of(const std::string& name) const;
    bool has_case() const { return nodes_.size() > 1; }

    std::vector<NodeId> nodes_;  // the junction, and the case where there is one
    HeatPathCard card_;
    Real ambient_ = 300.15;      // [K]
    device_utils::CapacitorHistory history_, saved_history_;  // of the junction's temperature
};

}  // namespace kirimaspice::devices

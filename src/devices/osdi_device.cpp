// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/device_evaluation_error.hpp"
#include "kirimaspice/devices/osdi_device.hpp"
#include "kirimaspice/osdi/instance.hpp"

#include <numeric>
#include <stdexcept>
#include <utility>

namespace kirimaspice::devices {
namespace {

// Merge the local node pairs requested at setup. One extra set represents
// global ground. Connect external nodes first, then create at most one
// private circuit node per remaining set.
std::vector<NodeId> connect(circuit::CircuitGraph& circuit, const std::string& name,
                            const osdi::Instance& instance, const std::vector<std::string>& pins) {
    const auto count = instance.node_count();
    std::vector<std::size_t> parent(count + 1);
    std::iota(parent.begin(), parent.end(), 0);
    auto root = [&](std::size_t i) {
        while (parent[i] != i) {
            parent[i] = parent[parent[i]];
            i = parent[i];
        }
        return i;
    };
    for (const auto& pair : instance.collapsed()) {
        parent[root(pair.first)] = root(pair.second ? *pair.second : count);
    }
    std::vector<std::optional<NodeId>> mapped(count + 1);
    mapped[root(count)] = NODE_GND;
    for (std::size_t i = 0; i < pins.size(); ++i) {
        auto& node = mapped[root(i)];
        const auto external = circuit.add_node(pins[i]);
        if (node && *node != external) {
            throw std::invalid_argument("OSDI collapse would short distinct external nodes");
        }
        node = external;
    }
    std::vector<NodeId> nodes(count);
    for (std::size_t i = 0; i < count; ++i) {
        auto& node = mapped[root(i)];
        if (!node) {
            const auto internal = name + "#osdi" + std::to_string(i);
            if (circuit.has_node(internal)) throw std::invalid_argument("OSDI node collision " + internal);
            node = circuit.add_node(internal);
        }
        nodes[i] = *node;
    }
    return nodes;
}

class OsdiDevice final : public Device {
public:
    OsdiDevice(DeviceId id, const std::string& name, const osdi::Catalog& catalog,
               const std::string& module, const std::vector<osdi::Setting>& settings,
               Real kelvin, circuit::CircuitGraph& circuit, const std::vector<std::string>& pins)
        : Device(id, name, DeviceType::OSDI), catalog_(catalog), module_(module), settings_(settings),
          temperature_(kelvin), instance_(catalog_, module_, temperature_, settings_),
          nodes_(connect(circuit, name, instance_, pins)), potentials_(nodes_.size()),
          state_(nodes_.size()), saved_(nodes_.size()), charge_offset_(nodes_.size()) {}

    const std::vector<NodeId>& nodes() const override { return nodes_; }
    bool is_linear() const override { return false; }
    bool is_dynamic() const override { return true; }
    bool limited_in_last_stamp() const override { return state_.limited; }

    void set_temperature(Real kelvin) override {
        if (kelvin == temperature_) return;
        osdi::Instance next(catalog_, module_, kelvin, settings_);
        if (next.collapsed() != instance_.collapsed()) {
            throw std::domain_error("OSDI node collapse changed with temperature");
        }
        instance_ = std::move(next);
        temperature_ = kelvin;
        small_signal_.reset();
    }

    void stamp_dc_linear(MNASystem&, const DenseVector&) const override {}

    void stamp_dc_nonlinear(MNASystem& mna, const DenseVector& x) const override {
        stamp(mna, evaluate(x), 0.0);
    }

    void check_request(const DenseVector& solution) const {
        check_stop(evaluate(solution));
    }

    void set_time(std::optional<Real> time) override { state_.time = time.value_or(0.0); }

    void stamp_transient(MNASystem& mna, const DenseVector& x, Real dt, IntegrationMethod method,
                         const BDFCoefficients* bdf, const TR_BDF2_Coefficients* tr) const override {
        const auto& point = evaluate(x, osdi::Analysis::transient);
        // Every equation uses the same stage coefficient a. Its source h
        // depends on the accepted charge and current of that equation only.
        Real a = 0.0;
        for (std::size_t i = 0; i < nodes_.size(); ++i) {
            const auto step = state_.history[i].begin_step(method, dt, bdf, tr);
            if (nodes_[i] != NODE_GND) mna.b[nodes_[i] - 1] -= step.i_eq;
            a = step.g;
        }
        stamp(mna, point, a);
    }

    void accept_operating_point(const DenseVector& x) override {
        const auto& initial = evaluate(accepted(x), osdi::Analysis::dc);
        for (std::size_t i = 0; i < state_.history.size(); ++i) state_.history[i].start(initial.charges[i], 0.0);
    }

    void accept_solution(const DenseVector& x) override { advance(x, true); }
    void accept_intermediate(const DenseVector& x) override { advance(x, false); }

    void append_charges(const DenseVector& x, std::vector<Real>& charges) const override {
        const auto& point = evaluate(accepted(x), osdi::Analysis::transient);
        charges.insert(charges.end(), point.charges.begin(), point.charges.end());
    }

    void save_state() override { saved_ = state_; }
    void restore_state() override { state_ = saved_; }
    void reset_state() override {
        state_ = State(nodes_.size());
        saved_ = state_;
    }

    Checkpoint checkpoint() override {
        return [this, state = state_, saved = saved_] {
            state_ = state;
            saved_ = saved;
        };
    }

    void linearize_at(const DenseVector& dc_solution) override {
        small_signal_.reset();
        const auto& point = evaluate(dc_solution, osdi::Analysis::ac);
        if (point.limited) throw DeviceEvaluationError(name() + ": limited OSDI small-signal bias");
        check_stop(point);
        // Frequency workers must never mutate the instance or share its scratch space.
        small_signal_ = point.jacobian;
    }

    std::vector<NoiseSource> get_noise_sources(const DenseVector& bias, Real frequency) const override {
        const auto& point = evaluate(bias, osdi::Analysis::ac, frequency);
        if (point.limited) throw DeviceEvaluationError(name() + ": limited OSDI noise bias");
        check_stop(point);
        std::vector<NoiseSource> sources;
        sources.reserve(point.noise.size());
        // Labels are optional and can repeat. Keep a unique part per local source.
        for (const auto& s : point.noise) {
            const NodeId negative = s.negative ? nodes_[*s.negative] : NODE_GND;
            sources.push_back({name() + "#osdi" + std::to_string(sources.size()),
                               nodes_[s.positive], negative, s.power, true});
        }
        return sources;
    }

    void stamp_ac(ComplexMNASystem& sys, Real omega, const DenseVector&) const override {
        if (!small_signal_) throw std::logic_error(name() + ": missing OSDI linearization");
        for (const auto& entry : *small_signal_) {
            const auto row = nodes_[entry.row], column = nodes_[entry.column];
            if (row == NODE_GND || column == NODE_GND) continue;
            sys.Y.add_entry(row - 1, column - 1, Complex(entry.conductance, omega * entry.capacitance));
        }
    }

private:
    void advance(const DenseVector& x, bool endpoint) {
        const auto& point = evaluate(accepted(x), osdi::Analysis::transient);
        if (endpoint) check_stop(point);
        for (std::size_t i = 0; i < state_.history.size(); ++i) state_.history[i].accept(point.charges[i]);
    }

    static std::span<const Real> accepted(const DenseVector& x) {
        // Accepted vectors contain ground, while a Newton vector omits it.
        return std::span<const Real>(x).subspan(1);
    }

    void stamp(MNASystem& mna, const osdi::Evaluation& values, Real a) const {
        // (G + a C) v_next = G v - I + a (C v - Q) - h. Group the
        // charge difference before scaling it, especially for small steps.
        for (std::size_t i = 0; i < nodes_.size(); ++i) {
            if (nodes_[i] != NODE_GND) mna.b[nodes_[i] - 1] -= values.currents[i];
            charge_offset_[i] = -values.charges[i];
        }
        for (const auto& entry : values.jacobian) {
            const auto row = nodes_[entry.row], column = nodes_[entry.column];
            if (row == NODE_GND || column == NODE_GND) continue;
            // Collapsed entries accumulate in their representative's row.
            mna.G.add_entry(row - 1, column - 1, entry.conductance + a * entry.capacitance);
            mna.b[row - 1] += entry.conductance * potentials_[entry.column];
            charge_offset_[entry.row] += entry.capacitance * potentials_[entry.column];
        }
        if (a != 0.0) {
            for (std::size_t i = 0; i < nodes_.size(); ++i) {
                if (nodes_[i] != NODE_GND) mna.b[nodes_[i] - 1] += a * charge_offset_[i];
            }
        }
    }

    void check_stop(const osdi::Evaluation& result) const {
        if (!result.limited && (result.finish_requested || result.stop_requested)) {
            throw ModelRequestedStop(name() + (result.finish_requested ? " requested $finish" : " requested $stop"));
        }
    }

    const osdi::Evaluation& evaluate(std::span<const Real> x, osdi::Analysis analysis = osdi::Analysis::dc,
                                     std::optional<Real> frequency = {}) const {
        for (std::size_t i = 0; i < nodes_.size(); ++i) {
            potentials_[i] = core::safe_get_node_voltage(x.data(), nodes_[i], x.size());
        }
        try {
            const double time = analysis == osdi::Analysis::transient ? state_.time : 0.0;
            const auto& values = frequency ? instance_.evaluate_noise(potentials_, *frequency)
                                           : instance_.evaluate(potentials_, analysis, time);
            state_.limited = values.limited;
            return values;
        } catch (const std::runtime_error& error) {
            throw DeviceEvaluationError(name() + ": " + error.what());
        }
    }

    osdi::Catalog catalog_;
    std::string module_;
    std::vector<osdi::Setting> settings_;
    Real temperature_;
    mutable osdi::Instance instance_;
    std::vector<NodeId> nodes_;
    mutable DenseVector potentials_;
    struct State {
        explicit State(std::size_t size) : history(size) {}
        std::vector<device_utils::CapacitorHistory> history;
        Real time = 0.0;
        mutable bool limited = false;
    };
    State state_, saved_;
    mutable DenseVector charge_offset_;
    std::optional<std::vector<osdi::Derivative>> small_signal_;
};

}  // namespace

void check_osdi_requests(const circuit::CircuitGraph& circuit, const DenseVector& solution) {
    for (const auto& device : circuit.get_devices()) {
        if (const auto* model = dynamic_cast<const OsdiDevice*>(device.get())) model->check_request(solution);
    }
}

}  // namespace kirimaspice::devices

namespace kirimaspice::circuit {

void CircuitGraph::add_osdi(const std::string& name, const osdi::Catalog& catalog, const std::string& module,
                            const std::vector<std::string>& terminals, const std::vector<osdi::Setting>& settings,
                            Real kelvin) {
    if (terminals.size() != catalog.find(module).terminals.size()) {
        throw std::invalid_argument("Incorrect terminal count for OSDI module " + module);
    }
    const auto id = next_device_id_++;
    auto device = std::make_shared<devices::OsdiDevice>(id, name, catalog, module, settings, kelvin, *this, terminals);
    register_device(name, device);
    const auto& nodes = device->nodes();
    for (std::size_t i = 1; i < nodes.size(); ++i) {
        if (nodes.front() == nodes[i]) continue;
        auto [edge, inserted] = boost::add_edge(nodes.front(), nodes[i], graph_);
        if (inserted) graph_[edge].device_id = id;
    }
}

}  // namespace kirimaspice::circuit

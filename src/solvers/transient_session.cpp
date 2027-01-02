// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#include "kirimaspice/solvers/transient_session.hpp"
#include "kirimaspice/parser/control_alterations.hpp"

#include "kirimaspice/util/string_utils.hpp"

#include <cmath>
#include <numeric>
#include <ranges>
#include <stdexcept>
#include <utility>

namespace kirimaspice::solvers {

struct TransientSession::Impl {
    struct Position {
        TimePoint point;
        DenseVector solution;
        std::vector<DigitalSample> outputs;
        std::vector<Real> ramp_ends;  // Pending D/A breakpoints by channel, zero once consumed.
        std::uint32_t steps = 0;
        std::size_t segment = 0;
    };
    struct Checkpoint {
        Position position;
        std::uint32_t history_count;
        bool after_event;
        std::vector<Real> timesteps;
        std::vector<DenseVector> solutions;
        std::set<Real> arrivals;
        bool at_corner;
        std::vector<devices::Device::Checkpoint> devices;
    };

    parser::NetlistParseResult owned;
    Real stop;
    std::unique_ptr<TransientSolver> solver;
    Real dt;
    std::vector<TransientSolver::SegmentEnd> ends;
    std::vector<std::string> nodes, branches, inputs, outputs;
    std::vector<devices::DacBridge*> dac;
    std::vector<const devices::AdcBridge*> adc;
    struct DrivenSource {
        devices::VoltageSource* source;
        devices::VoltageSource::DcSetting original;
    };
    std::vector<DrivenSource> voltage_sources;
    Real tolerance = std::numeric_limits<Real>::infinity();
    Position current;
    ConvergenceStatus status = ConvergenceStatus::SUCCESS;
    std::string step_error;
    std::optional<Checkpoint> final;

    ~Impl() {
        if (solver) solver->set_device_time(std::nullopt);
        for (auto& entry : voltage_sources) entry.source->restore_dc_setting(entry.original);
    }

    Real voltage(NodeId node) const {
        return node == NODE_GND ? 0.0 : current.point.node_voltages.at(node - 1);
    }

    void apply_drive(std::string_view signal, devices::Logic value, bool initial) {
        bool found = false;
        std::vector<std::pair<std::size_t, devices::DacBridge::Ramp>> changes;
        for (std::size_t i = 0; i < dac.size(); ++i) {
            auto* port = dac[i];
            if (!util::equals_icase(port->signal, signal)) continue;
            found = true;
            if (initial || value != port->value()) {
                auto ramp = port->next_ramp(value, initial ? 0.0 : current.point.time,
                                            initial ? 0.0 : voltage(port->np()), initial);
                changes.emplace_back(i, ramp);
            }
        }
        if (!found) throw std::invalid_argument("unknown D/A input: " + std::string(signal));
        for (const auto& [i, ramp] : changes) {
            dac[i]->apply_ramp(ramp);
            current.ramp_ends[i] = ramp.end > ramp.start ? ramp.end : 0.0;
        }
        if (!initial && !changes.empty()) solver->restart_integration();
    }

    void bind_ports(const circuit::CircuitGraph& circuit, std::span<const DigitalDrive> drives,
                    const InitialInputReader& read_input) {
        for (const auto& dev : circuit.get_devices()) {
            if (auto* port = dynamic_cast<devices::DacBridge*>(dev.get())) {
                if (std::ranges::find(inputs, port->signal) == inputs.end()) inputs.push_back(port->signal);
                dac.push_back(port);
                port->apply_ramp(port->next_ramp(devices::Logic::x, 0.0, 0.0, true));
            } else if (auto* port = dynamic_cast<devices::AdcBridge*>(dev.get())) {
                if (std::ranges::find(outputs, port->signal) != outputs.end()) {
                    throw std::invalid_argument("multiple A/D drivers for " + port->signal);
                }
                outputs.push_back(port->signal);
                adc.push_back(port);
                tolerance = std::min(tolerance, port->crossing_tolerance);
            }
        }
        current.ramp_ends.resize(dac.size());
        if (read_input) {
            for (const auto& name : inputs) apply_drive(name, read_input(name), true);
        }
        for (const auto& drive : drives) apply_drive(drive.signal, drive.value, true);
    }

    void apply_voltage(std::string_view name, Real volts) {
        if (!std::isfinite(volts)) throw std::invalid_argument("source voltage must be finite");
        for (const auto& entry : voltage_sources) {
            auto* source = entry.source;
            if (!util::equals_icase(source->name(), name)) continue;
            if (source->dc_value() != volts) {
                source->set_dc_value(volts);
                if (solver) solver->restart_integration();
            }
            return;
        }
        throw std::invalid_argument("a constant independent voltage source is required: " + std::string(name));
    }

    void begin(const circuit::CircuitGraph& circuit, const SimulationConfig& config,
               Real first, Real end, Real timestep, std::span<const DigitalDrive> drives,
               const InitialInputReader& read_input, std::span<const SourceVoltage> voltages) {
        if (config.transient.use_adaptive_timestep) {
            throw std::invalid_argument("a session requires fixed-step integration");
        }
        if (!std::isfinite(timestep) || timestep <= 0.0 || !std::isfinite(end) || end <= 0.0 ||
            !std::isfinite(first) || first < 0.0 || first > end) {
            throw std::invalid_argument("invalid transient time interval or step");
        }
        stop = end;
        dt = timestep;
        nodes = circuit.get_node_names();
        nodes.erase(nodes.begin());  // MNA omits ground
        branches = circuit.branch_names();
        for (const auto& device : circuit.get_voltage_sources()) {
            auto* source = dynamic_cast<devices::VoltageSource*>(device.get());
            if (source && !source->waveform() && !dynamic_cast<devices::DacBridge*>(source))
                voltage_sources.push_back({source, source->dc_setting()});
        }
        for (const auto& drive : voltages) apply_voltage(drive.source, drive.volts);

        bind_ports(circuit, drives, read_input);
        solver = std::make_unique<TransientSolver>(circuit, config, SolverExecution{});
        auto initial = solver->begin_run(dt, stop);
        if (initial.status != ConvergenceStatus::SUCCESS) throw TransientInitializationError(initial.status);
        ends = solver->segment_ends(first, stop, dt);
        current.point = std::move(initial.timepoints.front());
        current.solution = current.point.node_voltages;
        const auto& currents = current.point.branch_currents;
        current.solution.insert(current.solution.end(), currents.begin(), currents.end());
        current.solution.resize(circuit.num_unknowns(), 0.0);  // those that no output has
        for (auto* port : adc) {
            current.outputs.push_back({port->read(voltage(port->nodes().front()), devices::Logic::x), 0.0, 0.0});
        }
    }

    Checkpoint capture() const {
        Checkpoint saved{current, solver->history_count_, solver->after_event_,
                         solver->timestep_history_, solver->solution_history_,
                         solver->arrivals_, solver->at_corner_, {}};
        for (const auto& device : solver->circuit_.get_devices()) {
            if (auto restore = device->checkpoint()) saved.devices.push_back(std::move(restore));
        }
        return saved;
    }

    ConvergenceStatus step(Real limit) {
        // What only the rounding of the steps leaves of a segment is skipped, as by
        // the one-shot loop. An explicit limit inside it is still reachable.
        while (ends[current.segment].time <= current.point.time ||
               (ends[current.segment].time < limit &&
                solver->segment_finished(current.point.time, ends[current.segment], dt))) {
            if (ends[current.segment].restart) solver->restart_integration();
            ++current.segment;
        }
        TransientResult step{};
        Real time = current.point.time;
        Real end = ends[current.segment].time;
        const Real arrival = solver->arrival_before(time, end, dt);
        if (arrival < end) {
            // As for the end of a ramp below
            end = arrival < limit && solver->fixed_segment_finished(arrival, limit, std::min(dt, arrival - time))
                      ? limit : arrival;
        }
        for (Real ramp_end : current.ramp_ends) {
            if (ramp_end <= time) continue;
            // A host tick just beyond the end of a ramp represents the same
            // boundary. Keep a genuinely short ramp by scaling to its remainder.
            if (ramp_end < limit && solver->fixed_segment_finished(ramp_end, limit, std::min(dt, ramp_end - time))) {
                ramp_end = limit;
            }
            end = std::min(end, ramp_end);
        }
        solver->fixed_step(step, current.solution, time, end, dt, current.steps, limit, &step_error);
        if (step.status == ConvergenceStatus::SUCCESS) {
            const Real taken = time - current.point.time;
            current.point = std::move(step.timepoints.back());
            bool restart = false;
            for (Real& ramp_end : current.ramp_ends) {
                if (ramp_end > 0.0 && solver->fixed_segment_finished(time, ramp_end, taken)) {
                    ramp_end = 0.0;
                    restart = true;
                }
            }
            if (restart) solver->restart_integration();
        }
        return step.status;
    }

    void restore(const Checkpoint& saved) {
        for (const auto& restore_device : saved.devices) restore_device();
        current = saved.position;
        solver->history_count_ = saved.history_count;
        solver->after_event_ = saved.after_event;
        solver->timestep_history_ = saved.timesteps;
        solver->solution_history_ = saved.solutions;
        solver->arrivals_ = saved.arrivals;
        solver->at_corner_ = saved.at_corner;
        solver->current_time_ = current.point.time;
        solver->set_device_time(current.point.time);
    }

    bool changed_outputs() const {
        for (std::size_t i = 0; i < adc.size(); ++i) {
            const auto previous = current.outputs[i].value;
            if (adc[i]->read(voltage(adc[i]->nodes().front()), previous) != previous) return true;
        }
        return false;
    }

    void sample_outputs() {
        using devices::Logic;
        for (std::size_t i = 0; i < adc.size(); ++i) {
            auto& sample = current.outputs[i];
            const auto* port = adc[i];
            const auto next = port->read(voltage(port->nodes().front()), sample.value);
            if (next == sample.value) continue;
            const bool rising = next == Logic::one || (next == Logic::x && sample.value == Logic::zero);
            sample = {next, current.point.time, rising ? port->rise_delay : port->fall_delay};
        }
    }

    ConvergenceStatus locate_crossing(const Checkpoint& start) {
        Real lo = start.position.point.time, hi = current.point.time;
        while (hi - lo > tolerance) {
            const Real mid = std::midpoint(lo, hi);
            if (mid == lo || mid == hi) break;
            restore(start);
            const auto status = step(mid);
            if (status != ConvergenceStatus::SUCCESS) return status;
            if (changed_outputs()) {
                hi = current.point.time;
            } else if (current.point.time < mid) {
                // Newton accepted a shorter step. Return it and search the next interval.
                return ConvergenceStatus::SUCCESS;
            } else {
                lo = mid;
            }
        }
        if (current.point.time == hi) return ConvergenceStatus::SUCCESS;
        restore(start);
        return step(hi);
    }

    ConvergenceStatus advance(Real limit) {
        if (!std::isfinite(limit) || limit < current.point.time || limit > stop) {
            throw std::invalid_argument("advance limit is outside the remaining interval");
        }
        if (limit == current.point.time || status != ConvergenceStatus::SUCCESS) return status;
        if (!final) final.emplace(capture());
        std::optional<Checkpoint> previous;
        if (!adc.empty() && current.point.time != final->position.point.time) previous.emplace(capture());
        // A partial trial cannot be committed, even if a device throws.
        status = ConvergenceStatus::NUMERICAL_ERROR;
        try {
            auto result = step(limit);
            if (result == ConvergenceStatus::SUCCESS && changed_outputs()) {
                result = locate_crossing(previous ? *previous : *final);
                if (result == ConvergenceStatus::SUCCESS) sample_outputs();
            }
            return status = result;
        } catch (const std::exception& e) {
            step_error = e.what();
            throw;
        }
    }

    void rollback() {
        if (!final) return;
        status = ConvergenceStatus::NUMERICAL_ERROR;
        restore(*final);
        status = ConvergenceStatus::SUCCESS;
        step_error.clear();
        final.reset();
    }
};

TransientSession::TransientSession(parser::NetlistParseResult input, std::span<const DigitalDrive> drives,
                                   const InitialInputReader& read_input)
    : TransientSession(std::move(input), drives, read_input, {}) {}
TransientSession::TransientSession(parser::NetlistParseResult input, std::span<const DigitalDrive> drives,
                                   const InitialInputReader& read_input, std::span<const SourceVoltage> voltages)
    : impl_(std::make_unique<Impl>()) {
    impl_->owned = std::move(input);
    // The host runs config.transient, the last selected tran. A later
    // ALTER or RESET must not change the circuit for that request.
    const auto runs_transient = [](const AnalysisRequest& request) {
        return request.kind == AnalysisRequest::Kind::TRAN && !request.derived;
    };
    const auto has_tran = [&](const SimulationConfig& read) {
        return std::ranges::any_of(read.control_sweeps.order, runs_transient);
    };
    auto* chosen_circuit = impl_->owned.circuit.get();
    auto* chosen = &impl_->owned.config;
    if (!has_tran(*chosen)) {
        for (const auto& reading : chosen->control_sweeps.before_reset | std::views::reverse) {
            if (!has_tran(*reading.config)) continue;
            chosen_circuit = reading.circuit.get();
            chosen = reading.config.get();
            break;
        }
    }
    auto* const circuit = chosen_circuit;
    auto& config = *chosen;
    if (!circuit || !config.tran_requested || !config.step_configs.empty() ||
        config.temp_sweep.temperatures.size() > 1) {
        throw std::invalid_argument("a session requires one .TRAN without a sweep");
    }
    if (!config.temp_sweep.temperatures.empty()) config.temperature = config.temp_sweep.temperatures.front();
    const auto& tran = config.transient;
    if (!std::isfinite(tran.initial_step) || !std::isfinite(tran.max_step)) {
        throw std::invalid_argument("invalid transient step");
    }
    if (auto& edits = config.control_sweeps.alterations) {
        for (const auto& request : config.control_sweeps.order | std::views::reverse) {
            if (!runs_transient(request)) continue;
            edits->select(request);
            break;
        }
    }
    circuit->set_simulation_config(&config);
    circuit->expand_all_subcircuits();
    impl_->begin(*circuit, config, tran.start_time, tran.end_time,
                 std::min(tran.initial_step, tran.max_step), drives, read_input, voltages);
}

TransientSession::TransientSession(const circuit::CircuitGraph& circuit, const SimulationConfig& config,
                                   Real first, Real stop, Real timestep, std::span<const DigitalDrive> drives)
    : TransientSession(circuit, config, first, stop, timestep, drives, {}) {}
TransientSession::TransientSession(const circuit::CircuitGraph& circuit, const SimulationConfig& config,
                                   Real first, Real stop, Real timestep, std::span<const DigitalDrive> drives,
                                   std::span<const SourceVoltage> voltages)
    : impl_(std::make_unique<Impl>()) {
    impl_->begin(circuit, config, first, stop, timestep, drives, {}, voltages);
}
TransientSession::~TransientSession() = default;

ConvergenceStatus TransientSession::advance(Real limit) { return impl_->advance(limit); }
const std::string& TransientSession::step_error() const { return impl_->step_error; }
void TransientSession::commit() {
    if (impl_->status != ConvergenceStatus::SUCCESS) throw std::logic_error("cannot commit a failed step");
    impl_->final.reset();
}
void TransientSession::rollback() { impl_->rollback(); }
void TransientSession::drive(std::string_view signal, devices::Logic value) {
    if (impl_->final) throw std::logic_error("commit or roll back the analog point before driving an input");
    impl_->apply_drive(signal, value, false);
}
void TransientSession::drive_voltage(std::string_view source, Real volts) {
    if (impl_->final) throw std::logic_error("commit or roll back the analog point before driving a source");
    impl_->apply_voltage(source, volts);
}
const std::vector<std::string>& TransientSession::input_names() const { return impl_->inputs; }
const std::vector<std::string>& TransientSession::output_names() const { return impl_->outputs; }
const DigitalSample& TransientSession::sample(std::size_t output) const { return impl_->current.outputs.at(output); }
Real TransientSession::stop_time() const { return impl_->stop; }
const TimePoint& TransientSession::point() const { return impl_->current.point; }
const std::vector<std::string>& TransientSession::node_names() const { return impl_->nodes; }
const std::vector<std::string>& TransientSession::branch_names() const { return impl_->branches; }

} // namespace kirimaspice::solvers

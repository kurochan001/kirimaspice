// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "kirimaspice/solvers/periodic_solver.hpp"
#include "kirimaspice/circuit/floating_nodes.hpp"
#include "kirimaspice/devices/current_source.hpp"
#include "kirimaspice/devices/ground_path.hpp"
#include "kirimaspice/devices/inductor.hpp"
#include "kirimaspice/devices/self_heating.hpp"
#include "kirimaspice/devices/voltage_source.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <ranges>
#include <set>
#include <utility>

namespace kirimaspice::solvers {
namespace {

using Inductors = std::vector<devices::Inductor*>;

bool positive(Real value) {
    return value > 0.0 && std::isfinite(value);
}

// Only histories reconstructible from the terminal voltages and the
// currents of uncoupled inductors are admissible for this period map.
bool supported(const devices::Device& device) {
    using enum DeviceType;
    switch (device.type()) {
        case RESISTOR:
        case CAPACITOR:
        case INDUCTOR:
        case VSOURCE:
        case ISOURCE:
        case DIODE:
        case POWER_MOSFET_N:
        case POWER_MOSFET_P:
        case DRIFT_RESISTANCE:
        case HEAT_PATH:
        case GROUND_PATH:
            return true;
        case HEATED_ELEMENT: {
            const auto& part = dynamic_cast<const devices::HeatedElement&>(device).element();
            return part.type() != INDUCTOR && supported(part);
        }
        default: return false;
    }
}

// Nodes that capacitors connect to others and no direct current reaches keep
// the charge they begin with, and each charge has a periodic solution of its own
std::vector<NodeId> nodes_with_kept_charge(const circuit::CircuitGraph& circuit) {
    circuit.prepare();
    std::vector<NodeId> nodes;
    const auto* path = circuit.ground_path();
    if (!path) return nodes;
    std::set<NodeId> without_capacitors;
    for (const auto& group : path->groups(devices::Device::Flow::CHANGING)) without_capacitors.insert(group.node);
    for (const auto& group : path->groups(devices::Device::Flow::STEADY)) {
        if (!without_capacitors.contains(group.node)) nodes.insert(nodes.end(), group.nodes.begin(), group.nodes.end());
    }
    return nodes;
}

// Resolve omitted timing arguments under the requested period and step
// before inspecting a source. Never validate with a previous .TRAN's times.
bool checks_drive(devices::Device& device, const PeriodicOptions& o, std::uint64_t seed, bool& driven) {
    if (device.type() != DeviceType::VSOURCE && device.type() != DeviceType::ISOURCE) return true;
    struct End {
        devices::Device& device;
        ~End() { device.set_time(std::nullopt); }
    } on_exit{device};
    device.set_transient_times(o.step, o.period, seed);
    const devices::Waveform* waveform = nullptr;
    if (auto* v = dynamic_cast<const devices::VoltageSource*>(&device)) waveform = v->waveform();
    if (auto* i = dynamic_cast<const devices::CurrentSource*>(&device)) waveform = i->waveform();
    if (!waveform) return true;
    const auto cycle = waveform->steady_period();
    if (!cycle || !positive(*cycle)) return false;
    const Real cycles = o.period / *cycle;
    const Real count = std::round(cycles);
    if (!std::isfinite(cycles) || count < 1 ||
        std::abs(cycles - count) > 32 * std::numeric_limits<Real>::epsilon() * count) return false;
    driven = true;
    return true;
}

// Branch currents in the MNA solution exclude the inductor companions.
DenseVector state_at(const TimePoint& point, const Inductors& coils) {
    DenseVector state = point.node_voltages;
    state.insert(state.end(), point.branch_currents.begin(), point.branch_currents.end());
    for (auto* coil : coils) state.push_back(coil->current_prev());
    return state;
}

class CoilMonitor final : public TransientMonitor {
public:
    explicit CoilMonitor(const Inductors& coils) : coils_(coils) {}
    void accepted(const TimePoint&, bool kept, TransientSolver&) override {
        if (!kept) return;
        auto& row = samples.emplace_back();
        for (auto* coil : coils_) row.push_back(coil->current_prev());
    }
    std::vector<DenseVector> samples;
private:
    const Inductors& coils_;
};

Real discrepancy(const DenseVector& x, const DenseVector& end, std::size_t nodes, const PeriodicOptions& o) {
    Real worst = 0;
    for (std::size_t i = 0; i < x.size(); ++i) {
        const Real absolute = i < nodes ? o.voltage_tolerance : o.current_tolerance;
        const Real scale = absolute + o.relative * std::max(std::abs(x[i]), std::abs(end[i]));
        worst = std::max(worst, std::abs(x[i] - end[i]) / scale);
    }
    return worst;
}

bool finite_state(const DenseVector& values) {
    return std::ranges::all_of(values, [](Real x) { return std::isfinite(x); });
}

// F(x) is one complete transient from phase zero. Solve (I - F') dx = F(x) - x.
// A singular shooting matrix need not preclude a direct fixed-point update.
template<class Advance>
std::optional<DenseVector> correction(const DenseVector& x, const DenseVector& end,
                                      std::size_t nodes, Advance& advance) {
    SparseMatrix matrix;
    DenseVector right(x.size());
    const Real scale = std::cbrt(std::numeric_limits<Real>::epsilon());
    for (std::size_t j = 0; j < x.size(); ++j) {
        DenseVector shifted = x;
        shifted[j] += scale * std::max(std::abs(x[j]), j < nodes ? 1.0 : 1e-3);
        const Real delta = shifted[j] - x[j];
        if (!positive(delta)) return std::nullopt;
        const auto next = advance(&shifted);
        if (!next) return std::nullopt;
        for (std::size_t i = 0; i < x.size(); ++i) {
            const Real value = (i == j ? 1.0 : 0.0) - ((*next)[i] - end[i]) / delta;
            if (!std::isfinite(value)) return std::nullopt;
            if (value != 0.0 || i == j)
                matrix.add_entry(static_cast<std::uint32_t>(i), static_cast<std::uint32_t>(j), value);
        }
        right[j] = end[j] - x[j];
    }
    auto solver = make_solver(SolverBackend::KLU);
    DenseVector change;
    if (!solver->analyze_and_factorize(matrix) || !solver->solve(right, change) || !finite_state(change))
        return std::nullopt;
    return change;
}

}  // namespace

PeriodicResult PeriodicSolver::solve(const PeriodicOptions& o) const {
    const auto start = std::chrono::steady_clock::now();
    PeriodicResult result;
    auto finish = [&](PeriodicStatus status, std::string message = {}) {
        result.status = status;
        result.diagnostic = std::move(message);
        result.elapsed_seconds = std::chrono::duration<Real>(std::chrono::steady_clock::now() - start).count();
        return std::move(result);
    };
    if (!positive(o.period) || !positive(o.step) || o.step >= o.period ||
        o.period / o.step > std::numeric_limits<std::uint32_t>::max())
        return finish(PeriodicStatus::invalid_input, "PSS requires a finite period and a smaller positive step");
    if (!positive(o.voltage_tolerance) || !positive(o.current_tolerance) ||
        !std::isfinite(o.relative) || o.relative < 0)
        return finish(PeriodicStatus::invalid_input, "Invalid PSS tolerances");

    Inductors coils;
    bool driven = false;
    for (const auto& device : circuit_.get_devices()) {
        if (!supported(*device))
            return finish(PeriodicStatus::unsupported, "Unsupported PSS device " + device->name());
        if (!checks_drive(*device, o, config_.seed, driven))
            return finish(PeriodicStatus::unsupported, "Source does not repeat over the PSS period: " + device->name());
        if (auto* coil = dynamic_cast<devices::Inductor*>(device.get())) coils.push_back(coil);
    }
    if (!driven) return finish(PeriodicStatus::unsupported, "PSS needs a periodic drive");
    if (const auto nodes = nodes_with_kept_charge(circuit_); !nodes.empty())
        return finish(PeriodicStatus::unsupported, "The steady state depends on the charge of " + circuit::names_of(circuit_, nodes) +
                      ", from where no DC path leads to ground; a resistor gives one");

    // A failed trial, including a finite difference, must not leave the
    // caller's charge, flux or limiter history at a different phase.
    struct Restore {
        std::vector<devices::Device::Checkpoint> saved;
        ~Restore() {
            for (const auto& restore : saved | std::views::reverse) restore();
        }
    } restore;
    for (const auto& device : circuit_.get_devices()) {
        if (auto checkpoint = device->checkpoint()) restore.saved.push_back(std::move(checkpoint));
    }

    auto config = config_;
    config.tran_requested = true;
    config.fourier = {};
    auto& settings = config.transient;
    settings.start_time = 0;
    settings.end_time = o.period;
    settings.initial_step = settings.max_step = o.step;
    settings.use_adaptive_timestep = false;
    settings.method = IntegrationMethod::BACKWARD_EULER;

    const auto nodes = circuit_.num_nodes() - 1;
    // Those of a time point, without the currents that no output has
    const auto unknowns = nodes + circuit_.get_voltage_sources().size();
    auto advance = [&](const DenseVector* initial, TransientResult* record = nullptr,
                       CoilMonitor* monitor = nullptr) -> std::optional<DenseVector> {
        TransientSolver solver(circuit_, config, SolverExecution{});
        if (initial) {
            if (!finite_state(*initial)) return std::nullopt;
            solver.initialize_period_ = [&](DenseVector& solution) {
                std::copy_n(initial->begin(), unknowns, solution.begin());
                solver.accept_devices(TransientSolver::accepted_vector(solution));
                // Reset and acceptance have left the coils at zero. The
                // current increment also sets the matching flux.
                for (std::size_t i = 0; i < coils.size(); ++i)
                    coils[i]->add_current_delta((*initial)[unknowns + i]);
            };
        }
        ++result.period_evaluations;
        auto run = solver.solve(0, o.period, o.step, monitor);
        result.transient_iterations += run.stats.total_iterations;
        if (!run.timepoints.empty()) result.accepted_steps += run.timepoints.size() - 1;
        if (run.status != ConvergenceStatus::SUCCESS || run.timepoints.empty() ||
            run.timepoints.back().time != o.period) return std::nullopt;
        auto end = state_at(run.timepoints.back(), coils);
        if (end.size() != unknowns + coils.size() || !finite_state(end)) return std::nullopt;
        if (record) *record = std::move(run);
        return end;
    };

    auto x = advance(nullptr);
    if (!x) return finish(PeriodicStatus::transient_failure, "Initial PSS transient failed");
    auto end = advance(&*x);
    while (end) {
        result.residual_ratio = discrepancy(*x, *end, nodes, o);
        if (result.residual_ratio <= 1) {
            TransientResult verified;
            CoilMonitor monitor(coils);
            auto next = advance(&*end, &verified, &monitor);
            if (!next || monitor.samples.size() != verified.timepoints.size())
                return finish(PeriodicStatus::transient_failure, "PSS verification transient failed");
            result.residual_ratio = discrepancy(*end, *next, nodes, o);
            if (result.residual_ratio <= 1) {
                result.timepoints = std::move(verified.timepoints);
                for (const auto* coil : coils) result.inductor_names.push_back(coil->name());
                result.inductor_currents = std::move(monitor.samples);
                return finish(PeriodicStatus::success);
            }
            x = std::move(end);
            end = std::move(next);
        }
        if (result.corrections == o.max_corrections)
            return finish(PeriodicStatus::correction_limit, "PSS shooting correction limit reached");
        ++result.corrections;
        bool improved = false;
        if (auto change = correction(*x, *end, nodes, advance)) {
            for (Real damping = 1; damping >= 1.0 / 16; damping *= 0.5) {
                DenseVector trial = *x;
                for (std::size_t i = 0; i < trial.size(); ++i) trial[i] += damping * (*change)[i];
                auto next = advance(&trial);
                if (next && discrepancy(trial, *next, nodes, o) < result.residual_ratio) {
                    x = std::move(trial);
                    end = std::move(next);
                    improved = true;
                    break;
                }
            }
        }
        if (!improved) {
            x = std::move(end);
            end = advance(&*x);
        }
    }
    return finish(PeriodicStatus::transient_failure, "PSS period integration failed");
}

}  // namespace kirimaspice::solvers

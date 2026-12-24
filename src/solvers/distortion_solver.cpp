// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/solvers/distortion_solver.cpp
#include "kirimaspice/solvers/distortion_solver.hpp"

#include "kirimaspice/devices/current_source.hpp"
#include "kirimaspice/devices/voltage_source.hpp"
#include "kirimaspice/solvers/device_curvature.hpp"

#include <fmt/format.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <exception>
#include <memory>
#include <numbers>
#include <optional>

namespace kirimaspice::solvers {

namespace {

// Calls use(source, input) for each source with an input at the tone
template <class Use>
void for_each_input(const circuit::CircuitGraph& circuit, std::size_t tone, Use use) {
    const auto look = [&](const auto* source) {
        if (source && source->distortion_inputs()[tone]) use(*source, *source->distortion_inputs()[tone]);
    };
    for (const auto& device : circuit.get_devices()) {
        look(dynamic_cast<const devices::VoltageSource*>(device.get()));
        look(dynamic_cast<const devices::CurrentSource*>(device.get()));
    }
}

bool has_input(const circuit::CircuitGraph& circuit, std::size_t tone) {
    bool found = false;
    for_each_input(circuit, tone, [&](const auto&, const auto&) { found = true; });
    return found;
}

// The curvature of every nonlinear device
std::vector<DeviceCurvature> curvatures(const circuit::CircuitGraph& circuit, const DenseVector& bias) {
    std::vector<const devices::Device*> nonlinear;
    for (const auto& device : circuit.get_devices()) {
        if (!device->is_linear()) nonlinear.push_back(device.get());
    }
    const std::uint32_t nodes = circuit.num_nodes() - 1;
    const auto branches = static_cast<std::uint32_t>(circuit.get_voltage_sources().size());
    std::vector<std::optional<DeviceCurvature>> found(nonlinear.size());
    std::vector<std::exception_ptr> errors(nonlinear.size());
    #pragma omp parallel if (nonlinear.size() > 1)
    {
        CurvatureWorkspace workspace(bias, nodes, branches);
        #pragma omp for schedule(dynamic)
        for (std::size_t k = 0; k < nonlinear.size(); ++k) {
            try {
                if (!nonlinear[k]->ac_stamps_tell_all(bias, nodes)) {
                    throw std::runtime_error(fmt::format(
                        "{}: .DISTO needs an expression that is linear in its ddt(), without a product of two or one inside "
                        "another",
                        nonlinear[k]->name()));
                }
                found[k].emplace(*nonlinear[k], workspace);
            } catch (...) {
                errors[k] = std::current_exception();
            }
        }
    }
    std::vector<DeviceCurvature> result;
    for (std::size_t k = 0; k < nonlinear.size(); ++k) {
        if (errors[k]) std::rethrow_exception(errors[k]);
        if (!found[k]->finite()) {
            throw std::runtime_error(fmt::format(
                "{}: the slopes of its currents have no finite derivatives at the operating point",
                nonlinear[k]->name()));
        }
        if (!found[k]->settled()) {
            spdlog::warn("{}: the operating point lies on a corner of its equations, where they have no series; "
                         "the distortion is not reliable", nonlinear[k]->name());
        }
        result.push_back(std::move(*found[k]));
    }
    return result;
}

// The products at one frequency
class Mixer {
public:
    Mixer(ACSolver& ac, const std::vector<DeviceCurvature>& devices, std::size_t size)
        : ac_(ac), devices_(devices), size_(size) {}

    // The product of the second order at the sum of the frequencies of a and
    // b. A product of Re(A e^(j wa t)) and Re(B e^(j wb t)) has the phasor
    // A B / 2 there.
    SmallSignal second(const SmallSignal& a, const SmallSignal& b) const {
        auto current = drawn_by_two(a, b);
        return response(a.omega + b.omega, current);
    }

    // The second harmonic of a: a goes with itself once
    SmallSignal squared(const SmallSignal& a) const {
        auto current = drawn_by_two(a, a);
        for (auto& i : current) i *= 0.5;
        return response(2.0 * a.omega, current);
    }

    // The product of the third order at 2 wa + wb, from a_a, the second
    // harmonic of a, and a_b, the product of a and b
    SmallSignal third(const SmallSignal& a, const SmallSignal& b, const SmallSignal& a_a,
                      const SmallSignal& a_b) const {
        auto current = drawn_by_two(a, a_b);
        add_two(current, b, a_a);
        add_three(current, a, a, b);
        add_three(current, a, b, a);
        add_three(current, b, a, a);
        return response(2.0 * a.omega + b.omega, current);
    }

    // The third harmonic of a, from its second one
    SmallSignal cubed(const SmallSignal& a, const SmallSignal& a_a) const {
        auto current = drawn_by_two(a, a_a);
        add_three(current, a, a, a);
        return response(3.0 * a.omega, current);
    }

private:
    ComplexDenseVector drawn_by_two(const SmallSignal& a, const SmallSignal& b) const {
        ComplexDenseVector current(size_);
        add_two(current, a, b);
        return current;
    }
    void add_two(ComplexDenseVector& current, const SmallSignal& a, const SmallSignal& b) const {
        for (const auto& device : devices_) {
            device.add_second(current, 0.5, a, b);
            device.add_second(current, 0.5, b, a);
        }
    }
    // One order of three signals, whose product has a quarter of the phasors'
    void add_three(ComplexDenseVector& current, const SmallSignal& a, const SmallSignal& b,
                   const SmallSignal& c) const {
        for (const auto& device : devices_) device.add_third(current, 0.25, a, b, c);
    }

    // The voltages at which the linear circuit takes up the current that the
    // devices draw
    SmallSignal response(Real omega, const ComplexDenseVector& drawn) const {
        SmallSignal signal{omega, ac_.solve_excited(omega, [&](ComplexMNASystem& system) {
            for (std::size_t k = 0; k < drawn.size(); ++k) system.I[k] -= drawn[k];
        })};
        if (signal.x.empty()) throw std::runtime_error("the linear system has no solution");
        return signal;
    }

    ACSolver& ac_;
    const std::vector<DeviceCurvature>& devices_;
    std::size_t size_;
};

}  // namespace

DistortionSolver::DistortionSolver(const circuit::CircuitGraph& circuit, const SimulationConfig& config)
    : circuit_(circuit), config_(config), ac_(circuit, config) {}

DistortionResult DistortionSolver::solve(const SimulationConfig::Distortion& request) {
    DistortionResult result;
    const auto fail = [&](std::string message) {
        result.error_message = std::move(message);
        return result;
    };
    if (!has_input(circuit_, 0)) return fail("no source has DISTOF1");
    const bool two_tones = request.f2_over_f1.has_value();
    if (two_tones && !has_input(circuit_, 1)) return fail("F2OVERF1 is given, but no source has DISTOF2");
    result.frequencies = ac_frequency_points(request.sweep, config_.dc.reltol);
    if (result.frequencies.empty()) return fail("the frequency sweep has no points");
    if (!ac_.find_operating_point()) return fail("the operating point has no solution");

    const auto tone = [&](std::size_t input, Real frequency) {
        const Real omega = 2.0 * std::numbers::pi * frequency;
        SmallSignal signal{omega, ac_.solve_excited(omega, [&](ComplexMNASystem& system) {
            for_each_input(circuit_, input, [&](const auto& source, const util::AcInput& value) {
                source.stamp_ac_excitation(system,
                                           std::polar(value.magnitude, value.phase * std::numbers::pi / 180.0));
            });
        })};
        if (signal.x.empty()) throw std::runtime_error("the linear system has no solution");
        return signal;
    };

    const std::size_t points = result.frequencies.size();
    if (two_tones) {
        result.products = {{"f1+f2", "IM2", 1, 1, {}}, {"f1-f2", "IM2", 1, -1, {}}, {"2f1-f2", "IM3", 2, -1, {}}};
        result.second_frequency = *request.f2_over_f1 * request.sweep.start_freq;
    } else {
        result.products = {{"2f1", "HD2", 2, 0, {}}, {"3f1", "HD3", 3, 0, {}}};
    }
    result.fundamental.resize(points);
    for (auto& product : result.products) product.phasors.resize(points);

    std::vector<std::exception_ptr> errors(points);
    try {
        const auto devices = curvatures(circuit_, ac_.operating_point());
        const Mixer mixer(ac_, devices, ac_.operating_point().size());
        const auto minus_f2 = two_tones ? tone(1, result.second_frequency).conjugate() : SmallSignal{};

        #pragma omp parallel for schedule(dynamic)
        for (std::size_t k = 0; k < points; ++k) {
            try {
                const auto f1 = tone(0, result.frequencies[k]);
                const auto doubled = mixer.squared(f1);
                result.fundamental[k] = f1.x;
                if (two_tones) {
                    const auto difference = mixer.second(f1, minus_f2);
                    result.products[0].phasors[k] = mixer.second(f1, minus_f2.conjugate()).x;
                    result.products[1].phasors[k] = difference.x;
                    result.products[2].phasors[k] = mixer.third(f1, minus_f2, doubled, difference).x;
                } else {
                    result.products[0].phasors[k] = doubled.x;
                    result.products[1].phasors[k] = mixer.cubed(f1, doubled).x;
                }
            } catch (...) {
                errors[k] = std::current_exception();  // no exception leaves an OpenMP worker
            }
        }
        for (const auto& error : errors) {
            if (error) std::rethrow_exception(error);
        }
    } catch (const std::runtime_error& e) {
        return fail(e.what());
    }
    for (const auto& product : result.products) {
        for (const auto& x : product.phasors) {
            if (!std::all_of(x.begin(), x.end(), [](const Complex& v) {
                    return std::isfinite(v.real()) && std::isfinite(v.imag());
                })) {
                return fail(fmt::format("the product {} is not finite", product.name));
            }
        }
    }
    result.status = ConvergenceStatus::SUCCESS;
    return result;
}

}  // namespace kirimaspice::solvers

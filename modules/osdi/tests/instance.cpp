// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "kirimaspice/osdi/instance.hpp"

#include <array>
#include <iostream>
#include <limits>

namespace {
using namespace kirimaspice::osdi;

void verify(bool ok) {
    if (!ok) throw std::runtime_error("Unexpected instance result");
}

void reject(auto operation, std::string_view message) {
    try {
        operation();
    } catch (const std::exception& error) {
        if (std::string_view(error.what()).contains(message)) return;
        throw;
    }
    throw std::runtime_error("Expected failure containing " + std::string(message));
}

void check(Instance& device, double gain, double temperature) {
    verify(device.node_count() == 2);
    const auto& value = device.evaluate(std::array{2.0, 1.0});
    verify(value.limited && !value.finish_requested && !value.stop_requested);
    verify(value.currents[0] == gain && value.currents[1] == 0.0);
    verify(value.charges[0] == 0.0 && value.charges[1] == -temperature);
    verify(value.jacobian.size() == 1);
    const auto& entry = value.jacobian.front();
    verify(entry.row == 0 && entry.column == 1);
    verify(entry.conductance == gain && entry.capacitance == temperature);
    const auto& flags = device.evaluate(std::array{12.0, 0.0});
    verify(!flags.limited && flags.finish_requested && flags.stop_requested);
    verify(flags.currents[0] == 12 * gain);
}
}  // namespace

int main(int argc, char** argv) try {
    using namespace kirimaspice::osdi;
    if (argc != 3) return 2;
    const auto thermal = Catalog::open_trusted(argv[2]);
    const std::array bias{0.0, 0.0};
    Instance grounded(thermal, "grounded", 300, {{"kf", 1e-20}});
    const auto& spectra = grounded.evaluate_noise(bias, 10).noise;
    verify(spectra.size() == 2 && !spectra[0].negative && spectra[1].positive == 1);
    verify(spectra[0].power > 0 && spectra[1].power == 1e-20 / 10);
    verify(grounded.evaluate(bias).noise.empty());
    verify(Instance(thermal, "k_resistor", 300).evaluate_noise(bias, 10).noise.empty());
    reject([&] { (void)grounded.evaluate_noise(bias, 0); }, "frequency");
    reject([&] { (void)grounded.evaluate_noise(bias, std::numeric_limits<double>::infinity()); }, "frequency");
    const auto sample = [&](const char* model, double kf = 0.0) {
        Instance test(thermal, model, 300, {{"kf", kf}});
        (void)test.evaluate_noise(bias, 10);
    };
    reject([&] { sample("no_callback"); }, "callback");
    reject([&] { sample("bad_index"); }, "terminal");
    reject([&] { sample("unwritten"); }, "density");
    reject([&] { sample("k_thermal", -1); }, "density");

    const auto catalog = Catalog::open_trusted(argv[1]);
    constexpr auto scope = Scope::instance;
    Instance original(Catalog::open_trusted(argv[1]), "Sample", 281, {{"K", 3, scope}});
    Instance a(std::move(original));
    Instance b(catalog, "sample", 310, {{"gain", 5, scope}});
    check(a, 3, 281);
    check(b, 5, 310);
    check(a, 3, 281);
    constexpr auto nan = std::numeric_limits<double>::quiet_NaN();
    reject([&] { (void)a.evaluate(std::array{2.0, 0.0}); }, "Fatal");
    reject([&] { (void)a.evaluate(std::array{nan, 0.0}); }, "Nonfinite");
    reject([&] { (void)a.evaluate(std::array{1.0}); }, "count");
    reject([&] { Instance d(catalog, "sample", nan); }, "temperature");
    reject([&] { Instance d(catalog, "sample", 300, {{"k", -1, scope}}); }, "setup failed");
    reject([&] { Instance d(catalog, "sample", 300, {{"k", nan, scope}}); }, "Invalid");
    reject([&] { Instance d(catalog, "sample", 300, {{"k", 1, Scope::model}}); }, "Invalid");
    reject([&] { Instance d(catalog, "sample", 300, {{"absent", 1, scope}}); }, "Unknown");
    reject([&] { Instance d(catalog, "sample", 300, {{"k", 1, scope}, {"gain", 2, scope}}); },
           "Duplicate");
    check(b, 5, 310);
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

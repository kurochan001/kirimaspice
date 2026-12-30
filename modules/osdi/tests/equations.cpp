// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Manual test for an explicitly trusted compiler output from devices.va.
#include "kirimaspice/osdi/instance.hpp"

#include <array>
#include <cmath>
#include <iostream>

namespace {
using namespace kirimaspice::osdi;

void near(double actual, double reference, double absolute, const char* label) {
    if (!(std::abs(actual - reference) <= absolute + 1e-9 * std::abs(reference))) {
        std::cerr << label << " expected " << reference << ", got " << actual << '\n';
        throw std::runtime_error("OSDI equation mismatch");
    }
}

void check(Instance& device, double voltage, double current, double charge,
           double conductance, double capacitance) {
    const std::array potentials{voltage + 0.125, 0.125};
    const auto& result = device.evaluate(potentials);
    if (result.limited || result.stop_requested || result.finish_requested) {
        throw std::runtime_error("Unexpected execution flag");
    }
    double g[2][2]{}, c[2][2]{};
    for (const auto& entry : result.jacobian) {
        g[entry.row][entry.column] += entry.conductance;
        c[entry.row][entry.column] += entry.capacitance;
    }
    for (int row = 0; row < 2; ++row) {
        const double direction = row == 0 ? 1.0 : -1.0;
        near(result.currents[row], direction * current, 1e-15, "current (A)");
        near(result.charges[row], direction * charge, 1e-20, "charge (C)");
        for (int col = 0; col < 2; ++col) {
            const double sign = row == col ? 1.0 : -1.0;
            near(g[row][col], sign * conductance, 1e-15, "conductance (S)");
            near(c[row][col], sign * capacitance, 1e-20, "capacitance (F)");
        }
    }
}

void verify(const Catalog& catalog) {
    if (catalog.models().size() != 3) throw std::runtime_error("Expected three models");
    for (const auto& model : catalog.models()) {
        if (model.terminals != std::vector<std::string>{"p", "n"}) {
            throw std::runtime_error("Unexpected terminals on " + model.name);
        }
    }
    Instance r1(catalog, "K_RESISTOR", 300);
    Instance r2(catalog, "k_resistor", 300, {{"R", 500, Scope::model}, {"scale", 3, Scope::instance}});
    Instance cap(catalog, "k_capacitor", 300, {{"c", 2.2e-9, Scope::model}});
    constexpr double saturation = 2.5e-13;
    for (double temperature : {250.0, 300.0, 373.15}) {
        Instance diode(catalog, "k_diode", temperature, {{"saturation", saturation, Scope::model}});
        const double vt = 1.380649e-23 * temperature / 1.602176634e-19;
        for (double v : {-1.5, -0.05, 0.0, 0.01, 0.3, 0.57, 0.7}) {
            check(r1, v, v / 1000, 0, 1.0 / 1000, 0);
            check(r2, -v, -v / 1500, 0, 1.0 / 1500, 0);
            check(cap, v, 0, v * 2.2e-9, 0, 2.2e-9);
            check(diode, v, saturation * std::expm1(v / vt), 0,
                  saturation * std::exp(v / vt) / vt, 0);
            check(r1, -v, -v / 1000, 0, 1.0 / 1000, 0);
        }
    }
    for (Scope scope : {Scope::model, Scope::instance}) {
        try {
            Instance invalid(catalog, "k_resistor", 300,
                             {{scope == Scope::model ? "r" : "scale", -1, scope}});
        } catch (const std::runtime_error& e) {
            if (!std::string_view(e.what()).contains("setup failed")) throw;
            continue;
        }
        throw std::runtime_error("Parameter outside the Verilog-A range was accepted");
    }
}
}  // namespace

int main(int argc, char** argv) try {
    if (argc != 2) {
        std::cerr << "Pass the absolute path to the trusted output compiled from devices.va\n";
        return 2;
    }
    verify(Catalog::open_trusted(argv[1]));
    std::cout << "OSDI resistor, capacitor and diode equations passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

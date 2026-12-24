// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/unit/test_bsim4_temperature_validation.cpp
// BSIM4 Temperature Dependence Validation with ngspice
#include <gtest/gtest.h>
#include "kirimaspice/devices/bsim4_core.hpp"
#include "kirimaspice/devices/mosfet_bsim4.hpp"
#include "kirimaspice/devices/mosfet_bsim4_params.hpp"
#include <fstream>
#include <nlohmann/json.hpp>
#include <cmath>
#include "source_path.hpp"

using namespace kirimaspice::devices;
using json = nlohmann::json;
using Real = kirimaspice::Real;

// Helper function to load temperature reference data
json load_temperature_refs(const std::string& filepath) {
    std::ifstream f(filepath);
    if (!f.is_open()) {
        throw std::runtime_error("Failed to open temperature reference file: " + filepath);
    }
    json j;
    f >> j;
    return j;
}

// Test fixture for BSIM4 temperature validation
class BSIM4TemperatureValidationTest : public ::testing::Test {
protected:
    void SetUp() override {
        // Initialize BSIM4 parameters matching the ngspice reference generation script
        // (from scripts/bench/generate_bsim4_temperature_refs.py)
        params_.w = 1e-6;
        params_.l = 50e-9;
        // params_.toxe = 4.5e-9;  // REMOVED: Use BSIM4 default (3.0e-9) to match ngspice

        // Threshold voltage parameters
        params_.vth0 = 0.5;
        params_.k1 = 0.5;
        params_.k2 = 0.0;
        params_.k3 = 80.0;
        params_.k3b = 0.0;
        params_.w0 = 2.5e-6;

        // Short-channel effect parameters
        params_.dvt0 = 2.2;
        params_.dvt1 = 0.53;
        params_.dvt2 = -0.032;
        params_.dvt0w = 0.0;
        params_.dvt1w = 5.3e6;
        params_.dvt2w = -0.032;

        // DIBL parameters
        params_.dsub = 0.56;
        params_.minv = 0.05;
        params_.voff = 0.0;
        params_.dvtp0 = 0.0;
        params_.dvtp1 = 0.0;
        params_.lpe0 = 0.0;
        params_.lpeb = 0.0;

        // Process parameters
        params_.xj = 1.5e-7;
        params_.ngate = 2e20;
        params_.ndep = 1.7e17;

        // Subthreshold parameters
        params_.nfactor = 2.0;
        params_.cdsc = 0.00024;
        params_.cdscb = 0.0;
        params_.cdscd = 0.0;
        params_.cit = 0.0;

        // Offset parameters
        params_.voff = -0.08;  // IMPORTANT: ngspice uses voff=-0.08, not 0!

        // Mobility parameters
        params_.u0 = 0.067;
        params_.ua = 1e-9;
        params_.ub = 1e-18;
        params_.uc = -1e-10;

        // Temperature coefficients (KT1/KT2/UTE)
        params_.kt1 = -0.11;   // Vth temperature coefficient [V/K]
        params_.kt2 = 0.022;   // Vth second-order temp coeff
        params_.ute = -1.5;    // Mobility temperature exponent
        params_.ua1 = 1e-9;    // Mobility degradation temp coeff
        params_.ub1 = -3.5e-18;
        params_.uc1 = 0.0;
        params_.at = 3.3e4;    // Saturation velocity temp coeff [m/s]

        // Saturation parameters
        params_.vsat = 8e4;    // Saturation velocity [m/s]
        params_.a0 = 1.0;
        params_.ags = 0.0;
        params_.a1 = 0.0;
        params_.a2 = 1.0;
        params_.b0 = 0.0;
        params_.b1 = 0.0;

        // Channel length modulation
        params_.keta = -0.047;
        params_.dwg = 0.0;
        params_.dwb = 0.0;
        params_.pclm = 1.3;

        // DIBL detailed parameters
        params_.pdiblc1 = 0.39;
        params_.pdiblc2 = 0.0086;
        params_.pdiblcb = 0.0;

        // Output resistance parameters
        params_.eta0 = 0.08;
        params_.etab = -0.07;
        params_.drout = 0.56;

        // Temperature
        params_.tnom = 300.15;  // 27°C nominal temperature

        // CRITICAL: Compute derived parameters (Xdep0, factor1, phi, etc.) for theta0vb0 calculation
        params_.compute_derived_params();
    }

    /// The operating point with the source at 0 V, as every analysis computes it
    BSIM4OperatingPoint operate(Real vgs, Real vds, Real vbs, Real temperature) const {
        const MOSFET_BSIM4_N device(0, "M1", 1, 2, 0, 0, params_);
        return BSIM4Core(params_, false)
            .evaluate(vgs, vds, 0.0, vbs, temperature, device.get_theta0vb0_for_testing());
    }

    BSIM4Params params_;
};

// Test 12: Temperature Dependence Validation with ngspice References
// Validates BSIM4 temperature model (KT1/KT2/UTE) against the reference in
// tests/validation/bsim4_temperature_refs.json, generated with ngspice-45.2
// (BSIM4.8.3) by scripts/bench/generate_bsim4_temperature_refs.py.
TEST_F(BSIM4TemperatureValidationTest, TemperatureSweepValidation) {
    const json refs = load_temperature_refs(
        kirimaspice::test::source_path("tests/validation/bsim4_temperature_refs.json").string());

    int count = 0;
    for (const auto& [key, data] : refs.items()) {
        if (key.starts_with("_")) {
            continue;  // provenance, not a data point
        }
        const auto op = operate(data["bias"]["vgs"], data["bias"]["vds"], data["bias"]["vbs"],
                                data["temperature_k"]);
        const auto expect_agreement = [&](Real value, const char* name) {
            const Real reference = data["ngspice"][name];  // seven digits
            EXPECT_NEAR(value, reference, 1e-6 * std::abs(reference)) << key << ": " << name;
        };
        expect_agreement(op.vth, "vth");
        expect_agreement(op.vdsat, "vdsat");
        expect_agreement(op.ids, "ids");
        expect_agreement(op.gm, "gm");
        expect_agreement(op.gds, "gds");
        ++count;
    }
    EXPECT_EQ(count, 15);  // three bias points at five temperatures
}

// Test 13: Temperature Coefficient Linearity Check
// Verifies that Vth changes linearly with temperature (KT1 coefficient)
TEST_F(BSIM4TemperatureValidationTest, VthTemperatureCoefficient) {
    // BSIM4.8.3: Vth(T) = Vth(TNOM) + (KT1 + KT1L / Leff + KT2 Vbseff) (T / TNOM - 1).
    // Here KT1L = 0, and Vbseff = 0 within the smoothing of its limit.
    const Real nominal = operate(1.5, 1.0, 0.0, params_.tnom).vth;
    for (const Real temperature : {273.15, 350.15, 398.15}) {
        const Real slope = (operate(1.5, 1.0, 0.0, temperature).vth - nominal) / (temperature - params_.tnom);
        EXPECT_NEAR(slope, params_.kt1 / params_.tnom, 1e-5 * std::abs(params_.kt1 / params_.tnom))
            << temperature << " K";
    }
}

// What the equations take from the card and the temperature is computed once,
// for the temperature of prepare(). It must change no result, whether an
// evaluation asks for that temperature or for another one.
TEST_F(BSIM4TemperatureValidationTest, PreparedConstantsChangeNoResult) {
    // Terms that take such constants: the pocket implant, the mobility's
    // length factor, gate tunnelling, and the models of the loops below
    params_.dvtp0 = 1e-8;
    params_.dvtp1 = 0.1;
    params_.up = 0.2;
    params_.igcmod = 2;
    params_.igbmod = 1;
    params_.cgsl = params_.cgdl = 1e-10;
    const auto same = [](const auto& a, const auto& b, const char* name) {
        EXPECT_EQ(a, b) << name;
    };
    for (const int tempmod : {0, 1, 2, 3}) {
        for (const int mobmod : {0, 3}) {
            for (const int variant : {0, 1, 2}) {
                params_.tempmod = tempmod;
                params_.at = tempmod ? 1e-3 : 3.3e4;  // per kelvin with TEMPMOD 1 to 3
                params_.mobmod = mobmod;
                params_.capmod = params_.tnoimod = variant;
                params_.cvchargemod = variant == 1;
                const BSIM4Core fresh(params_, false);
                BSIM4Core prepared(params_, false);
                prepared.prepare(350.0);
                for (const Real temperature : {350.0, 300.15, 250.0}) {
                    SCOPED_TRACE(testing::Message() << "TEMPMOD " << tempmod << ", MOBMOD " << mobmod
                                                    << ", variant " << variant << ", " << temperature << " K");
                    const auto a = fresh.evaluate(1.0, 0.8, 0.0, -0.3, temperature, 0.1);
                    const auto b = prepared.evaluate(1.0, 0.8, 0.0, -0.3, temperature, 0.1);
                    EXPECT_GT(a.ids, 0.0);
                    same(a.ids, b.ids, "ids");
                    same(a.gm, b.gm, "gm");
                    same(a.vth, b.vth, "vth");
                    same(a.vdsat, b.vdsat, "vdsat");
                    same(a.gate_source.current, b.gate_source.current, "gate to source");
                    same(a.gate_bulk.current, b.gate_bulk.current, "gate to bulk");
                    const auto na = fresh.evaluate_noise(1.0, 0.8, 0.0, -0.3, temperature, 0.1);
                    const auto nb = prepared.evaluate_noise(1.0, 0.8, 0.0, -0.3, temperature, 0.1);
                    EXPECT_GT(na.thermal_conductance, 0.0);
                    same(na.thermal_conductance, nb.thermal_conductance, "thermal noise");
                    same(na.unified_flicker_power, nb.unified_flicker_power, "flicker noise");
                    BSIM4ChargeJacobian da, db;
                    const BSIM4Terminals at{1.0, 0.8, 0.0, -0.3};
                    same(fresh.intrinsic_charges(at, temperature, 0.1, &da),
                         prepared.intrinsic_charges(at, temperature, 0.1, &db), "charges");
                    same(da, db, "capacitances");
                }
            }
        }
    }
}

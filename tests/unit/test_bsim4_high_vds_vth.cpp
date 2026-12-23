// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <gtest/gtest.h>
#include <cmath>
#include "kirimaspice/devices/bsim4_core.hpp"
#include "kirimaspice/devices/mosfet_bsim4.hpp"
#include "kirimaspice/devices/mosfet_bsim4_params.hpp"

using namespace kirimaspice::devices;
using Real = kirimaspice::Real;

class BSIM4HighVdsVthTest : public ::testing::Test {
protected:
    void SetUp() override {
        // Initialize BSIM4 parameters (matching typical 45nm process)
        params_.w = 10e-6;
        params_.l = 45e-9;
        params_.vth0 = 0.4;
        params_.k1 = 0.5;
        params_.k2 = 0.01;
        params_.dvt0 = 0.1;
        params_.dvt1 = 0.1;
        params_.eta0 = 0.01;
        params_.dsub = 0.56;
        params_.kt1 = -0.11;
        params_.kt2 = 0.022;
        params_.ute = -1.5;
        params_.tnom = 300.15;
        
        params_.compute_derived_params(params_.tnom);
    }
    
    /// Compares with ngspice-47 (run 2026-12-24) at VGS = 2 V, VBS = 0
    void expect_operating_point(Real vds, Real celsius, Real ids, Real vth, Real vdsat) const {
        const MOSFET_BSIM4_N device(0, "M1", 1, 2, 0, 0, params_);
        const auto op = BSIM4Core(params_, false)
            .evaluate(2.0, vds, 0.0, 0.0, celsius + 273.15, device.get_theta0vb0_for_testing());
        EXPECT_NEAR(op.ids, ids, 1e-6 * ids) << vds << " V, " << celsius;
        EXPECT_NEAR(op.vth, vth, 1e-6 * vth) << vds << " V, " << celsius;
        EXPECT_NEAR(op.vdsat, vdsat, 1e-6 * vdsat) << vds << " V, " << celsius;
    }

    BSIM4Params params_;
};

// Test Vth at high VDS and high temperature
TEST_F(BSIM4HighVdsVthTest, VthAtHighVdsHighTemp) {
    expect_operating_point(2.0, 125.0, 2.72144549e-2, 0.253930113, 0.361862744);
}

// Temperature sweep test
TEST_F(BSIM4HighVdsVthTest, VthTemperatureSweep) {
    expect_operating_point(2.0, 27.0, 3.11524055e-2, 0.289845489, 0.333007415);
    expect_operating_point(2.0, 50.0, 3.02689643e-2, 0.281416370, 0.340406900);
    expect_operating_point(2.0, 75.0, 2.92711295e-2, 0.272254284, 0.348064519);
    expect_operating_point(2.0, 100.0, 2.82490031e-2, 0.263092198, 0.355242410);
    expect_operating_point(2.0, 125.0, 2.72144549e-2, 0.253930113, 0.361862744);
    expect_operating_point(2.0, 150.0, 2.61765431e-2, 0.244768027, 0.367849119);
}

// VDS sweep test at high temperature
TEST_F(BSIM4HighVdsVthTest, VthVdsSweepAt125C) {
    // DIBL lowers the threshold with VDS
    expect_operating_point(0.1, 125.0, 4.47013057e-3, 0.273694792, 0.361009188);
    expect_operating_point(0.5, 125.0, 1.25410497e-2, 0.269533807, 0.361190779);
    expect_operating_point(1.0, 125.0, 1.79079033e-2, 0.264332576, 0.361416343);
    expect_operating_point(1.5, 125.0, 2.23465412e-2, 0.259131344, 0.361640329);
    expect_operating_point(2.0, 125.0, 2.72144549e-2, 0.253930113, 0.361862744);
    expect_operating_point(2.5, 125.0, 4.05226827e-2, 0.248728881, 0.362083596);
    expect_operating_point(3.0, 125.0, 8.98218290e-2, 0.243527650, 0.362302892);
}


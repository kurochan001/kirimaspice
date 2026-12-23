// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/unit/test_bsim4_ngspice_compare.cpp
// BSIM4 currents and thresholds against ngspice-47 (run 2026-12-24)
#include <gtest/gtest.h>
#include "kirimaspice/devices/bsim4_core.hpp"
#include "kirimaspice/devices/mosfet_bsim4.hpp"
#include "kirimaspice/devices/mosfet_bsim4_params.hpp"

using namespace kirimaspice::devices;
using Real = kirimaspice::Real;

namespace {

/// The operating point with the source and the bulk at 0 V, as every
/// analysis computes it: with the DIBL coefficient of the device
BSIM4OperatingPoint operate(const BSIM4Params& params, Real vgs, Real vds, Real temperature) {
    const MOSFET_BSIM4_N device(0, "M1", 1, 2, 0, 0, params);
    return BSIM4Core(params, false)
        .evaluate(vgs, vds, 0.0, 0.0, temperature, device.get_theta0vb0_for_testing());
}

constexpr Real kRelative = 1e-5;

}  // namespace

// The card "level=14 version=4.8.3 toxe=3e-9 toxp=3e-9 vth0=0.5 u0=0.067
// vsat=8e4 pclm=1.3": the other parameters have BSIM4's defaults. ngspice's
// values are @m1[id] and @m1[vth] at VDS = 1 V.
class BSIM4NgspiceCompareTest : public ::testing::Test {
protected:
    void SetUp() override {
        params_.w = 1e-6;
        params_.l = 50e-9;
        params_.toxe = 3e-9;
        params_.toxp = 3e-9;
        params_.vth0 = 0.5;
        params_.u0 = 0.067;
        params_.vsat = 8e4;
        params_.tnom = 300.15;  // 27°C
        params_.pclm = 1.3;
        // As in a card without them: K1 and K2 follow from the doping
        params_.k1_given = false;
        params_.k2_given = false;
        params_.compute_derived_params(params_.tnom);
    }

    BSIM4Params params_;
};

// Test: Compare Ids vs ngspice at T=27°C
TEST_F(BSIM4NgspiceCompareTest, IdsVsNgspice_T27C) {
    struct RefPoint {
        Real vgs;
        Real ids;
    };
    constexpr RefPoint refs[] = {
        {0.0, 1.38926773e-11}, {0.1, 4.20545499e-10}, {0.2, 1.26590044e-08}, {0.3, 3.69485063e-07},
        {0.4, 9.14096759e-06}, {0.5, 1.09662687e-04}, {0.6, 3.35995715e-04}, {0.7, 5.00276280e-04},
        {0.8, 6.17887868e-04}, {0.9, 7.19389708e-04}, {1.0, 8.15225853e-04}, {1.1, 9.08951792e-04},
        {1.2, 1.00190651e-03}, {1.3, 1.09464121e-03}, {1.4, 1.18739076e-03}, {1.5, 1.28024840e-03},
    };
    for (const auto& ref : refs) {
        EXPECT_NEAR(operate(params_, ref.vgs, 1.0, 300.15).ids, ref.ids, kRelative * ref.ids)
            << "VGS = " << ref.vgs;
    }
}

// Test: Check Vth calculation
TEST_F(BSIM4NgspiceCompareTest, VthCalculation) {
    // VTH0 lowered by short-channel effect and DIBL, raised by the narrow width
    EXPECT_NEAR(operate(params_, 0.5, 1.0, 300.15).vth, 0.494228595, 1e-7);
}

// Test: Temperature dependence
TEST_F(BSIM4NgspiceCompareTest, TemperatureDependence) {
    struct RefPoint {
        Real celsius;
        Real ids;
        Real vth;
    };
    constexpr RefPoint refs[] = {
        {-40.0, 9.079995084e-4, 0.5187829839}, {0.0, 8.531653467e-4, 0.5041236469},
        {27.0, 8.152258529e-4, 0.4942285945},  {85.0, 7.351523294e-4, 0.4729725558},
        {125.0, 6.826284403e-4, 0.4583132188},
    };
    for (const auto& ref : refs) {
        const auto op = operate(params_, 1.0, 1.0, ref.celsius + 273.15);
        EXPECT_NEAR(op.ids, ref.ids, kRelative * ref.ids) << ref.celsius;
        EXPECT_NEAR(op.vth, ref.vth, 1e-7) << ref.celsius;
    }
}

// ============================================================================
// Exact comparison test with W=10um, L=45nm
// ngspice-47 at Vgs=1.0V, Vds=0.5V, Vbs=0V, T=27°C
// ============================================================================
class BSIM4ExactCompareTest : public ::testing::Test {
protected:
    void SetUp() override {
        params_.w = 10e-6;   // W=10um
        params_.l = 45e-9;   // L=45nm
        params_.toxe = 1.25e-9;
        params_.toxp = 1.25e-9;

        // Threshold voltage parameters
        params_.vth0 = 0.45;
        params_.k1 = 0.53;
        params_.k2 = 0.02;

        // SCE parameters (enabled for this test)
        params_.dvt0 = 2.2;
        params_.dvt1 = 0.53;
        params_.dvt2 = -0.032;

        // Mobility parameters
        params_.u0 = 0.045;
        params_.ua = 1e-9;
        params_.ub = 1e-18;
        params_.uc = -1e-10;

        // Saturation velocity
        params_.vsat = 8.5e4;

        // CLM
        params_.pclm = 1.3;

        // Channel doping
        params_.ndep = 1.7e17;
        params_.xj = 1.5e-7;

        // LPE (disabled)
        params_.lpe0 = 0.0;
        params_.lpeb = 0.0;

        // Subthreshold parameters
        params_.nfactor = 1.5;
        params_.cdsc = 0.00024;
        params_.voff = -0.08;

        // Temperature coefficients
        params_.kt1 = -0.11;
        params_.kt2 = 0.022;
        params_.ute = -1.5;

        // DIBL parameters
        params_.eta0 = 0.08;
        params_.etab = -0.07;
        params_.dsub = 0.56;
        params_.drout = 0.56;
        params_.pdiblc1 = 0.39;
        params_.pdiblc2 = 0.0086;

        // Nominal temperature
        params_.tnom = 300.15;  // 27°C

        // Compute derived parameters
        params_.compute_derived_params(params_.tnom);
    }

    BSIM4Params params_;
};

TEST_F(BSIM4ExactCompareTest, W10um_L45nm_Vgs1V_Vds0p5V) {
    const auto op = operate(params_, 1.0, 0.5, 300.15);
    EXPECT_NEAR(op.vth, 0.2588432355, 1e-7);
    EXPECT_NEAR(op.vdsat, 0.3950335151, 1e-7);
    EXPECT_NEAR(op.gm, 9.487115436e-3, kRelative * 9.487115436e-3);
    EXPECT_NEAR(op.gds, 9.395329658e-3, kRelative * 9.395329658e-3);
    EXPECT_NEAR(op.ids, 8.939742847e-3, kRelative * 8.939742847e-3);
}

// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/unit/test_mosfet_level3_capacitance.cpp
// Meyer gate capacitance model tests

#include <gtest/gtest.h>
#include "kirimaspice/devices/mosfet_level3.hpp"  // Unified template
#include <cmath>

using namespace kirimaspice;
using namespace kirimaspice::devices;

//==============================================================================
// Helper: Create standard MOSFETLevel3Params with capacitances
//==============================================================================
MOSFETLevel3Params create_capacitance_params() {
    MOSFETLevel3Params params;

    // Process parameters
    params.tox = 20e-9;      // 20nm oxide thickness
    params.nsub = 1e17;      // 10^17 cm^-3 substrate doping
    params.nss = 0.0;
    params.tpg = 1;

    // Threshold voltage
    params.vto = 0.7;
    params.phi = 0.7;
    params.gamma = 0.5;

    // Mobility
    params.uo = 600.0;
    params.theta = 0.1;
    params.vmax = 1e5;

    // Short-channel effects
    params.eta = 0.0;
    params.kappa = 0.0;
    params.delta = 0.0;

    // Geometry
    params.w = 10e-6;        // 10µm width
    params.l = 1e-6;         // 1µm length
    params.ld = 0.0;
    params.wd = 0.0;

    // Overlap capacitances (per unit width/length)
    params.cgso = 1e-10;     // 0.1 fF/µm
    params.cgdo = 1e-10;     // 0.1 fF/µm
    params.cgbo = 1e-11;     // 0.01 fF/µm

    // Junction capacitances
    params.cbs = 1e-15;      // 1 fF
    params.cbd = 1e-15;      // 1 fF
    params.cj = 5e-4;        // 0.5 mF/m^2
    params.mj = 0.5;         // Grading coefficient
    params.pb = 0.8;         // Built-in potential [V]

    return params;
}

//==============================================================================
// MOSFET_Level3_N - Gate Capacitance Tests (Meyer Model)
//==============================================================================

TEST(MOSFET_Level3_N_Capacitance, Cutoff_CgbMaximum) {
    auto params = create_capacitance_params();
    MOSFET_Level3_N mosfet(1, "M1", 1, 2, 0, 0, params);

    // Cutoff, below Vth - PHI = 0 V, where the channel is not depleted
    Real vgs = -0.5;
    Real vds = 1.0;
    Real vbs = 0.0;

    Real cgs = mosfet.get_gate_source_capacitance(vgs, vds, vbs);
    Real cgd = mosfet.get_gate_drain_capacitance(vgs, vds, vbs);
    Real cgb = mosfet.get_gate_bulk_capacitance(vgs, vds, vbs);

    // In cutoff: Cgs = Cgso*W, Cgd = Cgdo*W, Cgb = Cox*W*L + Cgbo*L
    Real expected_cgs = params.cgso * params.get_weff();
    Real expected_cgd = params.cgdo * params.get_weff();

    // Cox = eps_ox / tox
    Real eps_ox = 3.45e-11;  // F/m
    Real cox = eps_ox / params.tox;
    Real expected_cgb = cox * params.get_weff() * params.get_leff() +
                        params.cgbo * params.get_leff();

    EXPECT_NEAR(cgs, expected_cgs, 1e-16);
    EXPECT_NEAR(cgd, expected_cgd, 1e-16);
    EXPECT_NEAR(cgb, expected_cgb, 1e-16);

    // Cgb should be dominant in cutoff
    EXPECT_GT(cgb, cgs);
    EXPECT_GT(cgb, cgd);
}

TEST(MOSFET_Level3_N_Capacitance, Linear_SymmetricDistribution) {
    auto params = create_capacitance_params();
    MOSFET_Level3_N mosfet(1, "M1", 1, 2, 0, 0, params);

    // Linear region at Vds = 0, where source and drain are alike
    Real vgs = 2.0;
    Real vds = 0.0;
    Real vbs = 0.0;

    Real cgs = mosfet.get_gate_source_capacitance(vgs, vds, vbs);
    Real cgd = mosfet.get_gate_drain_capacitance(vgs, vds, vbs);
    Real cgb = mosfet.get_gate_bulk_capacitance(vgs, vds, vbs);

    // Cgs = Cgd = (1/2)*Cox*W*L + Cgso/Cgdo*W: the two share the oxide
    Real eps_ox = 3.45e-11;
    Real cox = eps_ox / params.tox;
    Real cox_wl = cox * params.get_weff() * params.get_leff();
    Real expected_cgs = 0.5 * cox_wl + params.cgso * params.get_weff();
    Real expected_cgd = 0.5 * cox_wl + params.cgdo * params.get_weff();
    Real expected_cgb = params.cgbo * params.get_leff();  // Side overlap only

    EXPECT_NEAR(cgs, expected_cgs, 1e-16);
    EXPECT_NEAR(cgd, expected_cgd, 1e-16);
    EXPECT_NEAR(cgb, expected_cgb, 1e-16);

    // Cgs and Cgd are equal at Vds = 0
    EXPECT_NEAR(cgs, cgd, 1e-15);
}

TEST(MOSFET_Level3_N_Capacitance, Saturation_CgdMinimum) {
    auto params = create_capacitance_params();
    MOSFET_Level3_N mosfet(1, "M1", 1, 2, 0, 0, params);

    // Saturation region: Vgs > Vth, Vds >= Vgs - Vth
    Real vgs = 2.0;
    Real vds = 2.0;  // >= Vgs - Vth = 2.0 - 0.7 = 1.3
    Real vbs = 0.0;

    Real cgs = mosfet.get_gate_source_capacitance(vgs, vds, vbs);
    Real cgd = mosfet.get_gate_drain_capacitance(vgs, vds, vbs);
    Real cgb = mosfet.get_gate_bulk_capacitance(vgs, vds, vbs);

    // In saturation: Cgs = (2/3)*Cox*W*L + Cgso*W, Cgd = Cgdo*W (overlap only)
    Real eps_ox = 3.45e-11;
    Real cox = eps_ox / params.tox;
    Real cox_wl = cox * params.get_weff() * params.get_leff();
    Real expected_cgs = (2.0 / 3.0) * cox_wl + params.cgso * params.get_weff();
    Real expected_cgd = params.cgdo * params.get_weff();  // Overlap only
    Real expected_cgb = params.cgbo * params.get_leff();

    EXPECT_NEAR(cgs, expected_cgs, 1e-16);
    EXPECT_NEAR(cgd, expected_cgd, 1e-16);
    EXPECT_NEAR(cgb, expected_cgb, 1e-16);

    // Cgd should be much smaller than Cgs in saturation (no channel capacitance)
    EXPECT_LT(cgd, cgs * 0.1);
}

TEST(MOSFET_Level3_N_Capacitance, RegionTransition_ContinuousChange) {
    auto params = create_capacitance_params();
    MOSFET_Level3_N mosfet(1, "M1", 1, 2, 0, 0, params);

    Real vgs = 2.0;
    Real vbs = 0.0;
    const Real cox_wl = 3.45e-11 / params.tox * params.get_weff() * params.get_leff();
    const Real overlap = params.cgso * params.get_weff();

    // From Vds = 0 to 3 V, across Vdsat, Cgs rises from 1/2 to 2/3 of
    // Cox*W*L and Cgd falls from 1/2 to 0, without a jump
    Real cgs = mosfet.get_gate_source_capacitance(vgs, 0.0, vbs);
    Real cgd = mosfet.get_gate_drain_capacitance(vgs, 0.0, vbs);
    EXPECT_NEAR(cgs, 0.5 * cox_wl + overlap, 1e-16);
    for (int mv = 1; mv <= 3000; ++mv) {
        const Real next_cgs = mosfet.get_gate_source_capacitance(vgs, mv * 1e-3, vbs);
        const Real next_cgd = mosfet.get_gate_drain_capacitance(vgs, mv * 1e-3, vbs);
        ASSERT_GE(next_cgs, cgs) << mv;
        ASSERT_LE(next_cgd, cgd) << mv;
        ASSERT_LT(next_cgs - cgs, 2e-3 * cox_wl) << mv;
        ASSERT_LT(cgd - next_cgd, 2e-3 * cox_wl) << mv;
        cgs = next_cgs;
        cgd = next_cgd;
    }
    EXPECT_NEAR(cgs, 2.0 / 3.0 * cox_wl + overlap, 1e-16);
    EXPECT_NEAR(cgd, overlap, 1e-16);
}

//==============================================================================
// Junction Capacitance Tests (Voltage Dependence)
//==============================================================================

TEST(MOSFET_Level3_N_Capacitance, JunctionCap_ReverseBias) {
    auto params = create_capacitance_params();
    MOSFET_Level3_N mosfet(1, "M1", 1, 2, 0, 0, params);

    // Reverse bias: Vbs < 0
    Real vbs_0 = 0.0;
    Real vbs_1 = -1.0;
    Real vbs_2 = -2.0;

    Real cbs_0 = mosfet.get_bulk_source_capacitance(vbs_0);
    Real cbs_1 = mosfet.get_bulk_source_capacitance(vbs_1);
    Real cbs_2 = mosfet.get_bulk_source_capacitance(vbs_2);

    // Capacitance should decrease with increasing reverse bias
    EXPECT_GT(cbs_0, cbs_1);
    EXPECT_GT(cbs_1, cbs_2);

    // Verify formula: C(V) = Cj0 / (1 - V/Vj)^M
    Real cj0 = params.cbs;
    Real vj = params.pb;
    Real m = params.mj;

    Real expected_cbs_1 = cj0 / std::pow(1.0 - vbs_1 / vj, m);
    Real expected_cbs_2 = cj0 / std::pow(1.0 - vbs_2 / vj, m);

    EXPECT_NEAR(cbs_1, expected_cbs_1, 1e-18);
    EXPECT_NEAR(cbs_2, expected_cbs_2, 1e-18);
}

TEST(MOSFET_Level3_N_Capacitance, JunctionCap_ForwardBias) {
    auto params = create_capacitance_params();
    MOSFET_Level3_N mosfet(1, "M1", 1, 2, 0, 0, params);

    // Forward bias: 0 < Vbs < FC*PB = 0.4 V
    Real vbs = 0.2;

    Real cbs = mosfet.get_bulk_source_capacitance(vbs);

    // The formula of the reverse bias holds up to FC*PB
    Real cj0 = params.cbs;
    Real vj = params.pb;
    Real m = params.mj;

    Real expected_cbs = cj0 / std::pow(1.0 - vbs / vj, m);

    EXPECT_NEAR(cbs, expected_cbs, 1e-18);
}

//==============================================================================
// MOSFET_Level3_P - Capacitance Tests
//==============================================================================

TEST(MOSFET_Level3_P_Capacitance, Cutoff_CgbMaximum) {
    auto params = create_capacitance_params();
    params.vto = -0.7;  // P-channel has negative Vto

    MOSFET_Level3_P mosfet(1, "M1", 0, 2, 3, 3, params);

    // Cutoff, below |Vth| - PHI = 0 V, where the channel is not depleted
    Real vsg = -0.5;
    Real vsd = 1.0;
    Real vsb = 0.0;

    Real cgs = mosfet.get_gate_source_capacitance(vsg, vsd, vsb);
    Real cgd = mosfet.get_gate_drain_capacitance(vsg, vsd, vsb);
    Real cgb = mosfet.get_gate_bulk_capacitance(vsg, vsd, vsb);

    Real expected_cgs = params.cgso * params.get_weff();
    Real expected_cgd = params.cgdo * params.get_weff();

    Real eps_ox = 3.45e-11;
    Real cox = eps_ox / params.tox;
    Real expected_cgb = cox * params.get_weff() * params.get_leff() +
                        params.cgbo * params.get_leff();

    EXPECT_NEAR(cgs, expected_cgs, 1e-16);
    EXPECT_NEAR(cgd, expected_cgd, 1e-16);
    EXPECT_NEAR(cgb, expected_cgb, 1e-16);

    // Cgb should be dominant in cutoff
    EXPECT_GT(cgb, cgs);
    EXPECT_GT(cgb, cgd);
}

TEST(MOSFET_Level3_P_Capacitance, Saturation_CgdMinimum) {
    auto params = create_capacitance_params();
    params.vto = -0.7;

    MOSFET_Level3_P mosfet(1, "M1", 0, 2, 3, 3, params);

    // Saturation region: Vsg > |Vth|, Vsd >= Vsg - |Vth|
    Real vsg = 2.0;
    Real vsd = 2.0;
    Real vsb = 0.0;

    Real cgs = mosfet.get_gate_source_capacitance(vsg, vsd, vsb);
    Real cgd = mosfet.get_gate_drain_capacitance(vsg, vsd, vsb);

    // In saturation: Cgd should be minimal (overlap only)
    Real expected_cgd = params.cgdo * params.get_weff();

    EXPECT_NEAR(cgd, expected_cgd, 1e-16);

    // Cgd should be much smaller than Cgs
    EXPECT_LT(cgd, cgs * 0.1);
}

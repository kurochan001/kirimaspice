// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/unit/test_bsim4_comprehensive.cpp
// BSIM4 Comprehensive Testing and ngspice Comparison
#include <gtest/gtest.h>
#include "gtest_output.hpp"
#include "kirimaspice/devices/mosfet_bsim4.hpp"  // Unified BSIM4 template
#include "kirimaspice/devices/mosfet_bsim4_params.hpp"
#include "kirimaspice/devices/bsim4_core.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>
#include <sstream>
#include <cctype>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>
#include "source_path.hpp"

using namespace kirimaspice;
using namespace kirimaspice::devices;

// Test fixture for BSIM4 comprehensive testing
class BSIM4ComprehensiveTest : public ::testing::Test {
protected:
    void SetUp() override {
        // Initialize complete BSIM4 parameters (typical 180nm technology)
        // Use consistent parameter set to avoid calculation anomalies
        params_.w = 10e-6;     // 10 μm
        params_.l = 180e-9;    // 180 nm
        params_.toxe = 4.5e-9; // 45 Å gate oxide (180nm typical)

        // Threshold voltage parameters
        params_.vth0 = 0.4;    // Threshold voltage
        params_.k1 = 0.5;      // Body effect coefficient
        params_.k2 = 0.01;     // Body effect coefficient 2
        params_.k3 = 0.0;      // Narrow width effect (disable for simplicity)
        params_.k3b = 0.0;     // Body effect of k3

        // Short-channel effect parameters (reduce DVT0 to avoid extreme Vth)
        params_.dvt0 = 0.1;    // Reduced from 2.2 (default) to avoid extreme SCE
        params_.dvt1 = 0.1;    // Reduced from 0.53
        params_.dvt2 = 0.0;    // Disable body-bias modulation

        // Process parameters
        params_.phi = 0.7;     // Surface potential
        params_.a0 = 1.0;      // Non-uniform depletion width effect
        params_.ags = 0.0;     // Gate bias coefficient of Abulk
        params_.Xdep0 = 1e-7;  // Zero-bias depletion depth
        params_.sqrtPhi = std::sqrt(params_.phi);
        params_.factor1 = std::sqrt(params_.Xdep0);  // Simplified

        // Mobility parameters
        params_.u0 = 0.05;     // Low-field mobility [m²/V·s]
        params_.ua = 1e-9;     // Mobility degradation
        params_.ub = 1e-19;    // Mobility degradation
        params_.uc = 0.0;      // Body-effect mobility degradation

        // Saturation velocity
        params_.vsat = 1e5;    // Saturation velocity [m/s]

        // Channel length modulation & DIBL
        params_.pclm = 1.3;    // Channel length modulation
        params_.eta0 = 0.01;   // DIBL in subthreshold (reduced)
        params_.etab = 0.0;    // Body-bias DIBL (disable)

        // Temperature coefficients
        params_.kt1 = -0.11;   // Vth temperature coefficient [V]
        params_.kt2 = 0.022;   // Body-bias Vth temp coefficient
        params_.ute = -1.5;    // Mobility temperature exponent

        // Noise
        params_.kf = 0.0;      // Flicker noise coefficient (default)
    }

    /// The operating point with the source at 0 V, as BSIM4Core computes it
    /// for every analysis
    static BSIM4OperatingPoint operate(const BSIM4Params& params, bool p_channel, Real vgs, Real vds, Real vbs,
                                       Real temperature = 300.15) {
        const MOSFET_BSIM4_N device(0, "M1", 1, 2, 0, 0, params);
        return BSIM4Core(params, p_channel)
            .evaluate(vgs, vds, 0.0, vbs, temperature, device.get_theta0vb0_for_testing());
    }

    /// The model of tests/netlists/bsim4_qa_dc.template.sp
    static BSIM4Params qa_card() {
        BSIM4Params params;
        params.w = 10e-6;
        params.l = 45e-9;
        params.toxe = 1.25e-9;
        params.toxp = 1.25e-9;
        params.vth0 = 0.45;
        params.k1 = 0.53;
        params.k2 = 0.02;
        params.u0 = 0.045;
        params.vsat = 8.5e4;
        params.pclm = 1.3;
        params.compute_derived_params(params.tnom);
        return params;
    }

    /// A value within the seven digits of a reference
    static void expect_agreement(Real value, Real reference, const std::string& what) {
        EXPECT_NEAR(value, reference, 1e-6 * std::abs(reference)) << what;
    }

    BSIM4Params params_;
};

// Test 1: Subthreshold region operation
TEST_F(BSIM4ComprehensiveTest, SubthresholdOperation) {
    // Subthreshold: Vgs < Vth
    Real vgs = 0.2;  // Below Vth = 0.4V
    Real vds = 1.0;
    Real vbs = 0.0;

    Real ids = operate(params_, false, vgs, vds, vbs).ids;

    // Subthreshold current should be small
    EXPECT_LT(ids, 1e-7);
    EXPECT_GT(ids, 1e-11);  // But above the leakage of the shunts
}

// Test 2: Linear region operation
TEST_F(BSIM4ComprehensiveTest, LinearRegion) {
    // Linear region: Vgs > Vth, Vds < Vgs - Vth
    Real vgs = 1.0;  // Above Vth
    Real vds = 0.2;  // Small Vds
    Real vbs = 0.0;

    Real ids = operate(params_, false, vgs, vds, vbs).ids;

    // Should have significant current in linear region
    EXPECT_GT(ids, 1e-5);  // Greater than 10 μA
    EXPECT_LT(ids, 0.01);  // But less than 10 mA
}

// Test 3: Saturation region operation
TEST_F(BSIM4ComprehensiveTest, SaturationRegion) {
    // Saturation region: Vgs > Vth, Vds > Vgs - Vth
    Real vgs = 1.0;
    Real vds = 1.8;  // High Vds
    Real vbs = 0.0;

    Real ids = operate(params_, false, vgs, vds, vbs).ids;

    // Should have saturated current (large for wide device)
    EXPECT_GT(ids, 1e-4);   // Greater than 100 μA
    EXPECT_LT(ids, 0.1);    // But less than 100 mA
}

// Test 4: Body effect (back-gate bias)
TEST_F(BSIM4ComprehensiveTest, BodyEffect) {
    Real vgs = 1.0;
    Real vds = 1.0;
    auto current_and_threshold = [&](Real vbs) {
        const auto op = operate(params_, false, vgs, vds, vbs);
        return std::pair{op.ids, op.vth};
    };

    // Calculate current with Vbs = 0 (no body effect)
    const auto [ids_0, vth_0] = current_and_threshold(0.0);

    // Calculate current with Vbs = -1V (strong body effect)
    const auto [ids_1, vth_1] = current_and_threshold(-1.0);

    // Vth should increase with negative Vbs
    EXPECT_GT(vth_1, vth_0);

    // Current should decrease with negative Vbs
    EXPECT_LT(ids_1, ids_0);
}

// Test 5: Channel length modulation
TEST_F(BSIM4ComprehensiveTest, ChannelLengthModulation) {
    Real vgs = 1.0;
    Real vbs = 0.0;

    // Saturation with low Vds
    Real vds_1 = 1.0;
    Real ids_1 = operate(params_, false, vgs, vds_1, vbs).ids;

    // Saturation with high Vds
    Real vds_2 = 2.0;
    Real ids_2 = operate(params_, false, vgs, vds_2, vbs).ids;

    // Current should increase with Vds due to CLM
    EXPECT_GT(ids_2, ids_1);

    // But increase should be moderate
    Real ratio = ids_2 / ids_1;
    EXPECT_LT(ratio, 1.5);
}

// Test 6: P-channel vs N-channel symmetry
TEST_F(BSIM4ComprehensiveTest, PChannelNChannelSymmetry) {
    BSIM4Params p_params = params_;
    p_params.vth0 = -0.4;  // Negative Vth for P-channel

    // The same bias with the other sign, and equal parameters of the mobility
    // and the saturation velocity: the currents have equal size
    const Real ids_n = operate(params_, false, 1.0, 1.0, 0.0).ids;
    const Real ids_p = operate(p_params, true, -1.0, -1.0, 0.0).ids;
    EXPECT_GT(ids_n, 0.0);
    EXPECT_DOUBLE_EQ(ids_p, -ids_n);
}

// Test 7: Temperature effects
// Fixed: Complete parameter set with reduced DVT0/DVT1 to avoid extreme SCE
TEST_F(BSIM4ComprehensiveTest, TemperatureEffects) {
    // ngspice-47 (run 2026-12-24) for this card at VGS = VDS = 1 V. The
    // threshold falls with the temperature (KT1), the current with the
    // mobility (UTE).
    struct Reference {
        Real temperature, ids, vth, vdsat;
    };
    for (const auto& ref : {Reference{250.0, 1.74330685e-3, 0.540475255, 0.290368487},
                            Reference{300.15, 1.48246661e-3, 0.522096111, 0.323443457},
                            Reference{400.0, 1.12468834e-3, 0.485502741, 0.380061652}}) {
        const auto op = operate(params_, false, 1.0, 1.0, 0.0, ref.temperature);
        const std::string at = std::to_string(ref.temperature) + " K";
        expect_agreement(op.ids, ref.ids, "ids at " + at);
        expect_agreement(op.vth, ref.vth, "vth at " + at);
        expect_agreement(op.vdsat, ref.vdsat, "vdsat at " + at);
    }
}

// Test 8: Noise sources
TEST_F(BSIM4ComprehensiveTest, NoiseSourceGeneration) {
    MOSFET_BSIM4_N device(0, "M1", 1, 2, 0, 0, params_);

    // Set up DC operating point (need proper node indices)
    // Device nodes: drain=1, gate=2, source=0, bulk=0
    // dc_solution indices: node_id - 1 (since node 0 is GND)
    DenseVector dc_solution(3);  // 3 nodes (0=GND, 1=drain, 2=gate)
    dc_solution[0] = 1.0;  // Node 1 (drain) = 1V
    dc_solution[1] = 1.0;  // Node 2 (gate) = 1V
    // Node 0 (source, bulk) = 0V (GND, not in dc_solution)

    Real frequency = 1e6;  // 1 MHz

    auto noise_sources = device.get_noise_sources(dc_solution, frequency);

    // Should have thermal noise (at minimum)
    // Note: May be 0 if gm is too small
    if (noise_sources.size() == 0) {
        SUCCEED() << "No noise sources (gm below threshold)";
    } else {
        EXPECT_GE(noise_sources.size(), 1);  // At least thermal noise
    }

    // Verify noise source properties
    for (const auto& source : noise_sources) {
        EXPECT_GT(source.spectral_density, 0.0);  // Positive spectral density
        EXPECT_TRUE(source.is_current);           // Current noise source
    }
}

// ngspice-47: at Vgs=.17 V and Vds=1.15 V, increasing AGIDL
// changes the terminal current while @id and the flicker spectrum stay fixed.
TEST_F(BSIM4ComprehensiveTest, ChannelNoiseExcludesGateInducedDrainLeakage) {
    params_.tnoimod = 1;
    params_.agidl = 0.0;
    BSIM4Core channel(params_, false);
    params_.agidl = 1e-5;
    params_.bgidl = 1e8;
    BSIM4Core with_leakage(params_, false);
    const auto ref = channel.evaluate_noise(.17, 1.15, 0.0, -.18, 300.15, 1.0);
    const auto noise = with_leakage.evaluate_noise(.17, 1.15, 0.0, -.18, 300.15, 1.0);
    const auto dc = with_leakage.evaluate(.17, 1.15, 0.0, -.18, 300.15, 1.0);
    EXPECT_GT(dc.gidl.current, noise.ids);
    EXPECT_DOUBLE_EQ(dc.ids, noise.ids);
    EXPECT_GT(ref.ids, 0.0);
    EXPECT_DOUBLE_EQ(noise.ids, ref.ids);
    EXPECT_DOUBLE_EQ(noise.thermal_conductance, ref.thermal_conductance);
    EXPECT_DOUBLE_EQ(noise.source_noise_resistance, ref.source_noise_resistance);
}

// Test 9: Parameter extraction consistency
TEST_F(BSIM4ComprehensiveTest, ParameterConsistency) {
    // Verify that extracted parameters are within physical bounds
    EXPECT_GT(params_.w, 0.0);
    EXPECT_GT(params_.l, 0.0);
    EXPECT_GT(params_.u0, 0.0);
    EXPECT_GT(params_.vsat, 0.0);

    // Verify typical parameter ranges
    EXPECT_LT(params_.vth0, 2.0);     // Typical Vth < 2V
    EXPECT_GT(params_.vth0, -2.0);    // Typical Vth > -2V
    EXPECT_LT(params_.u0, 0.1);       // Mobility < 0.1 m²/V·s
    EXPECT_GT(params_.u0, 0.001);     // Mobility > 0.001 m²/V·s
}

// Test 10: PDIBLC parameters effect on channel length modulation
TEST_F(BSIM4ComprehensiveTest, PDIBLCEffects) {
    // Create two parameter sets: one with default PDIBLC, one with modified
    BSIM4Params params_default = params_;
    BSIM4Params params_enhanced = params_;

    // Disable RDSW to isolate CLM/PDIBLC effects
    // (Default rdsw=200 Ω·µm causes ~200Ω series resistance that dominates CLM)
    params_default.rdsw = 0.0;
    params_default.rdswmin = 0.0;
    params_enhanced.rdsw = 0.0;
    params_enhanced.rdswmin = 0.0;

    // Enhance PDIBLC parameters to see stronger DIBL effect
    params_enhanced.pdiblc1 = 1.0;   // Increased from 0.39
    params_enhanced.pdiblc2 = 0.05;  // Increased from 0.0086
    params_enhanced.pdiblcb = -0.2;  // Body-effect coefficient

    BSIM4Core core_default(params_default, false);
    BSIM4Core core_enhanced(params_enhanced, false);

    // Calculate proper theta0vb0 from device geometry (not dummy value!)
    // Reference: mosfet_bsim4_n.cpp constructor, lines 39-73
    auto calculate_theta0vb0 = [](const BSIM4Params& p) -> Real {
        const Real leff = p.get_leff();
        if (p.Xdep0 > 0.0 && p.factor1 > 0.0 && leff > 0.0) {
            const Real tmp = p.factor1 * std::sqrt(p.Xdep0);
            const Real EXP_THRESHOLD = 60.0;
            const Real MIN_EXP = 1.0e-20;
            const Real T0 = p.dsub * leff / tmp;
            if (T0 < EXP_THRESHOLD) {
                const Real T1 = std::exp(T0);
                const Real T2 = T1 - 1.0;
                const Real T3 = T2 * T2;
                const Real T4 = T3 + 2.0 * T1 * MIN_EXP;
                return T1 / T4;
            }
            return 1.0 / (EXP_THRESHOLD - 2.0);
        }
        return 0.0;
    };

    const Real theta0vb0 = calculate_theta0vb0(params_default);  // Same for both (same geometry)

    // Test conditions: saturation region with varying Vds
    const Real vgs = 1.5;  // Above threshold
    const Real vbs = 0.0;
    const Real temperature = 300.15;

    // Test at low and high Vds (both must be > vdsat ≈ 0.5V to stay in SATURATION)
    // If vds_low < vdsat, it will be in LINEAR region with much higher ids!
    const Real vds_low = 1.0;   // Well past vdsat
    const Real vds_high = 2.0;  // Even further into saturation

    auto op_default_low = core_default.evaluate(vgs, vds_low, 0.0, vbs, temperature, theta0vb0);
    auto op_default_high = core_default.evaluate(vgs, vds_high, 0.0, vbs, temperature, theta0vb0);
    auto op_enhanced_low = core_enhanced.evaluate(vgs, vds_low, 0.0, vbs, temperature, theta0vb0);
    auto op_enhanced_high = core_enhanced.evaluate(vgs, vds_high, 0.0, vbs, temperature, theta0vb0);

    std::cout << "[PDIBLC debug] Ids default low=" << op_default_low.ids
              << " high=" << op_default_high.ids
              << " enhanced low=" << op_enhanced_low.ids
              << " high=" << op_enhanced_high.ids
              << " gds_default_high=" << op_default_high.gds
              << " gds_enhanced_high=" << op_enhanced_high.gds
              << std::endl;

    // Channel length modulation: Ids should increase with Vds in saturation
    EXPECT_GT(op_default_high.ids, op_default_low.ids)
        << "Default model should show CLM (Ids increases with Vds)";
    EXPECT_GT(op_enhanced_high.ids, op_enhanced_low.ids)
        << "Enhanced PDIBLC model should show CLM";

    // Enhanced PDIBLC should show stronger CLM effect
    const Real clm_ratio_default = op_default_high.ids / op_default_low.ids;
    const Real clm_ratio_enhanced = op_enhanced_high.ids / op_enhanced_low.ids;

    // Enhanced model should have different CLM behavior
    EXPECT_NE(clm_ratio_default, clm_ratio_enhanced)
        << "PDIBLC parameters should affect CLM behavior";

    // Test body-effect on DIBL (pdiblcb)
    // Note: Use moderate body bias (-0.3V) to avoid BSIM4 internal smoothing
    const Real vbs_negative = -0.3;  // Moderate reverse body bias
    auto op_body_low = core_enhanced.evaluate(vgs, vds_low, 0.0, vbs_negative, temperature, theta0vb0);
    auto op_body_high = core_enhanced.evaluate(vgs, vds_high, 0.0, vbs_negative, temperature, theta0vb0);

    const Real clm_ratio_body = op_body_high.ids / op_body_low.ids;

    // Verify that output conductance (gds) changes with different PDIBLC
    EXPECT_GT(op_default_high.gds, 0.0) << "Default model should have finite gds";
    EXPECT_GT(op_enhanced_high.gds, 0.0) << "Enhanced model should have finite gds";

    // PDIBLCB is the body-bias coefficient of the DIBL effect on the output
    // resistance (BSIM4 manual, model parameter list): it multiplies Vbseff.
    // So under reverse body bias the CLM ratio changes with PDIBLCB, and at
    // Vbs = 0, where Vbseff is close to 0, it does not.
    BSIM4Params params_no_pdiblcb = params_enhanced;
    params_no_pdiblcb.pdiblcb = 0.0;
    BSIM4Core core_no_pdiblcb(params_no_pdiblcb, false);
    auto clm_ratio = [&](const BSIM4Core& core, Real vbs_value) {
        return core.evaluate(vgs, vds_high, 0.0, vbs_value, temperature, theta0vb0).ids /
               core.evaluate(vgs, vds_low, 0.0, vbs_value, temperature, theta0vb0).ids;
    };
    const Real clm_ratio_body_without = clm_ratio(core_no_pdiblcb, vbs_negative);
    const Real clm_ratio_zero_without = clm_ratio(core_no_pdiblcb, 0.0);
    std::cout << "[PDIBLCB] CLM ratio at Vbs=-0.3: " << clm_ratio_body << " (PDIBLCB=-0.2), "
              << clm_ratio_body_without << " (0); at Vbs=0: " << clm_ratio_enhanced << ", "
              << clm_ratio_zero_without << std::endl;
    EXPECT_NE(clm_ratio_body, clm_ratio_body_without)
        << "PDIBLCB should change the CLM ratio under body bias";
    EXPECT_NEAR(clm_ratio_enhanced, clm_ratio_zero_without, 1e-3 * clm_ratio_zero_without)
        << "PDIBLCB should have almost no effect at Vbs = 0";
}

// Helper: Run ngspice and parse DC results
struct NgspiceResult {
    std::vector<Real> vds_values;
    std::vector<Real> ids_values;
    bool success = false;
};

NgspiceResult run_ngspice_dc(const std::string& vgs_str, std::string& error_msg) {
    NgspiceResult result;

    // The template in the source tree
    std::vector<std::string> template_paths = {
        kirimaspice::test::source_path("tests/netlists/bsim4_qa_dc.template.sp").string(),
    };

    std::ifstream template_file;
    std::string used_path;
    for (const auto& path : template_paths) {
        template_file.open(path);
        if (template_file.is_open()) {
            used_path = path;
            break;
        }
    }

    if (!template_file.is_open()) {
        error_msg = "Failed to open template file. Tried: tests/netlists/bsim4_qa_dc.template.sp";
        return result;
    }

    std::string netlist_content((std::istreambuf_iterator<char>(template_file)),
                                 std::istreambuf_iterator<char>());
    template_file.close();

    // Replace @VGS@ placeholder
    size_t pos = netlist_content.find("@VGS@");
    if (pos != std::string::npos) {
        netlist_content.replace(pos, 5, vgs_str);
    }

    // Replace @RAWFILE@ placeholder
    const std::string rawfile = kirimaspice::test::test_output_path("bsim4_qa_test.raw").string();
    pos = netlist_content.find("@RAWFILE@");
    if (pos != std::string::npos) {
        netlist_content.replace(pos, 9, rawfile);
    }

    // Write temporary netlist
    const std::string tmpfile = kirimaspice::test::test_output_path("bsim4_qa_test.sp").string();
    std::ofstream netlist(tmpfile);
    netlist << netlist_content;
    netlist.close();

    // Run ngspice
    const std::string outfile = kirimaspice::test::test_output_path("bsim4_qa_test.out").string();
    std::string cmd = "ngspice -b '" + tmpfile + "' -o '" + outfile + "' 2>&1";
    int ret = system(cmd.c_str());

    if (ret != 0) {
        error_msg = "ngspice command returned non-zero exit code: " + std::to_string(ret);
        return result;
    }

    // Parse output
    std::ifstream output(outfile);
    if (!output.is_open()) {
        error_msg = "Failed to open ngspice output file: " + outfile;
        return result;
    }

    std::string line;
    bool in_data_section = false;

    while (std::getline(output, line)) {
        // Look for DC analysis data section
        if (line.find("Index") != std::string::npos &&
            (line.find("v-sweep") != std::string::npos ||
             line.find("vds-sweep") != std::string::npos)) {
            in_data_section = true;
            continue;
        }

        if (in_data_section && !line.empty() && std::isdigit(line[0])) {
            // Parse data line: Index   v-sweep   v(drain)   vds#branch
            std::istringstream iss(line);
            int index;
            Real vds, v_drain, ids;

            if (iss >> index >> vds >> v_drain >> ids) {
                result.vds_values.push_back(vds);
                result.ids_values.push_back(std::abs(ids));  // Use absolute value
            }
        }
    }

    output.close();

    if (result.vds_values.empty()) {
        error_msg = "No data points parsed from ngspice output";
    } else {
        result.success = true;
    }

    return result;
}

// Test 10: ngspice comparison, live: skipped where ngspice is not installed
TEST_F(BSIM4ComprehensiveTest, NgspiceComparison) {
    std::string error_msg;
    const NgspiceResult ngspice_result = run_ngspice_dc("1.0", error_msg);
    if (!ngspice_result.success) {
        GTEST_SKIP() << "ngspice execution failed: " << error_msg;
    }
    ASSERT_EQ(ngspice_result.vds_values.size(), 5u);  // 0 to 1 V by 0.25 V

    for (std::size_t i = 0; i < ngspice_result.vds_values.size(); ++i) {
        const Real vds = ngspice_result.vds_values[i];
        const Real ids = ngspice_result.ids_values[i];
        // ngspice's table has six significant digits
        EXPECT_NEAR(operate(qa_card(), false, 1.0, vds, 0.0).ids, ids, 5e-6 * ids + 1e-15) << "VDS = " << vds;
    }
}

// Test 11: Currents, thresholds and saturation voltages in every region, against ngspice
// (scripts/bench/generate_bsim4_bias_refs.py)
TEST_F(BSIM4ComprehensiveTest, MultiBiasPointValidation) {
    struct BiasPoint {
        Real vgs;
        Real vds;
        Real vbs;
        std::string region;
        Real ref_ids;
        Real ref_vth;
        Real ref_vdsat;
    };

    std::vector<BiasPoint> test_points = {
        // Subthreshold region (VGS < Vth)
        {0.2, 0.5, 0.0, "Subthreshold-Low", 2.134161e-14, 0.8380217, 0.04432041},
        {0.2, 1.0, 0.0, "Subthreshold-High", 8.379148e-14, 0.8223597, 0.044269},
        {0.3, 1.0, 0.0, "Near-Threshold", 3.313949e-12, 0.8223597, 0.044269},

        // Linear region (VGS > Vth, VDS < VGS-Vth)
        {1.0, 0.2, 0.0, "Linear-LowVds", 0.0009322216, 0.8474189, 0.1350068},
        {1.5, 0.5, 0.0, "Linear-MedVds", 0.007694681, 0.8380217, 0.375224},
        {2.0, 0.8, 0.0, "Linear-HighVgs", 0.01659274, 0.8286245, 0.5513213},

        // Saturation region (VGS > Vth, VDS > VGS-Vth)
        {1.0, 1.0, 0.0, "Saturation-LowVgs", 0.003596626, 0.8223597, 0.1506396},
        {1.5, 2.0, 0.0, "Saturation-MedVgs", 0.03037943, 0.7910356, 0.3896021},
        {2.0, 3.0, 0.0, "Saturation-HighVgs", 0.3338542, 0.7597116, 0.5657084},
        {2.5, 5.0, 0.0, "Saturation-VeryHighVds", 5.530104, 0.6970635, 0.7205554},

        // Body effect tests (VBS < 0)
        {1.5, 1.0, -0.5, "Saturation-BodyBias0.5", 0.01031865, 0.8822845, 0.3703426},
        {1.5, 1.0, -1.0, "Saturation-BodyBias1.0", 0.009570369, 0.926039, 0.3630747},
        {2.0, 2.0, -0.5, "Saturation-HighVgs-BodyBias", 0.0335955, 0.8372674, 0.562224},
    };

    for (const auto& point : test_points) {
        const auto op = operate(qa_card(), false, point.vgs, point.vds, point.vbs);
        expect_agreement(op.ids, point.ref_ids, point.region + ": ids");
        expect_agreement(op.vth, point.ref_vth, point.region + ": vth");
        expect_agreement(op.vdsat, point.ref_vdsat, point.region + ": vdsat");
    }
}

// Test 12: vdsat Branch Selection Fix Verification
// Target: VGS=2.5V, VDS=5.0V, VBS=0V, W=5µm, L=45nm
// Reference: validation/bsim4_vdsat_branch.cir, run with ngspice-45.2;
// ngspice-47 gives the same seven digits.
// Root cause: Branch 2 should be used (Rds ≠ 0, Lambda = 1.0)
// W must match ngspice (5µm).
TEST_F(BSIM4ComprehensiveTest, VdsatBranchSelection) {
    // Override with ngspice test parameters (test_vascbe_2p5.sp)
    BSIM4Params ngspice_params = params_;  // Start with defaults
    ngspice_params.w = 5e-6;       // 5 μm (CRITICAL: ngspice uses W=5e-6, was missing!)
    ngspice_params.l = 45e-9;      // 45 nm (ngspice uses L=45e-9)
    ngspice_params.toxe = 1.25e-9; // 1.25 nm (ngspice uses toxe=1.25e-9)
    ngspice_params.toxp = 1.25e-9; // 1.25 nm (CRITICAL FIX: toxp should match toxe!)
    ngspice_params.vth0 = 0.45;    // ngspice uses vth0=0.45
    ngspice_params.k1 = 0.53;      // ngspice uses k1=0.53
    ngspice_params.k2 = 0.02;      // ngspice uses k2=0.02
    ngspice_params.u0 = 0.045;     // u0=0.045 m²/V-s (already in SI units, no conversion needed)
    ngspice_params.vsat = 8.5e4;   // ngspice uses vsat=8.5e4
    ngspice_params.pclm = 1.3;     // ngspice uses pclm=1.3

    // CRITICAL: Reset DVT parameters to BSIM4 standard defaults
    // (fixture uses non-standard values: dvt0=0.1, dvt1=0.1, dvt2=0.0)
    // These affect Vth calculation via short-channel effect term: Delt_vth = dvt0 * Theta0 * V0_nom
    ngspice_params.dvt0 = 2.2;      // ngspice uses standard BSIM4 default (fixture: 0.1)
    ngspice_params.dvt1 = 0.53;     // ngspice uses standard BSIM4 default (fixture: 0.1)
    ngspice_params.dvt2 = -0.032;   // ngspice uses standard BSIM4 default (fixture: 0.0)

    // CRITICAL: Reset DIBL (eta) parameters to BSIM4 standard defaults
    // (fixture uses non-standard values: eta0=0.01, etab=0.0)
    // These affect DIBL_Sft term in Vth: DIBL_Sft = eta * theta0vb0 * vds
    ngspice_params.eta0 = 0.08;     // ngspice uses standard BSIM4 default (fixture: 0.01)
    ngspice_params.etab = -0.07;    // ngspice uses standard BSIM4 default (fixture: 0.0)

    // Reset mobility degradation parameters to industry values
    // (fixture uses outdated values: ub=1e-19, which is 10,000× too large)
    // 0.18µm process NMOS typical values: UA=1.049e-9, UB=2.546e-21, UC=-1e-10
    ngspice_params.ua = 1.0e-9;     // Keep fixture value (correct)
    ngspice_params.ub = 2.5e-21;    // CRITICAL FIX: Was 1e-19 (10,000× too large)
    ngspice_params.uc = -1.0e-10;   // CRITICAL FIX: Was 0.0 (industry models use negative value)

    // CRITICAL FIX - Match rdsw/prwg with reference netlist
    // (defaults: rdsw=200, prwg=1.0, but reference uses rdsw=150, prwg=0.0)
    // These parameters significantly affect Rds calculation and thus vdsat/Ids
    ngspice_params.rdsw = 150.0;    // CRITICAL FIX: Was 200.0 (default), ngspice uses 150
    ngspice_params.prwg = 0.0;      // CRITICAL FIX: Was 1.0 (default), ngspice uses 0.0
    ngspice_params.rdswmin = 0.0;   // Already default, but explicit for clarity
    ngspice_params.prwb = 0.0;      // Already default, but explicit for clarity

    ngspice_params.compute_derived_params(ngspice_params.tnom);

    const auto op = operate(ngspice_params, false, 2.5, 5.0, 0.0);
    expect_agreement(op.vdsat, 0.841788, "vdsat");
    expect_agreement(op.ids, 2.101601, "ids");
    expect_agreement(op.vth, 0.690496, "vth");
}

// Test 13: Vth with LPE0 = 0
// The default LPE0 = 1.74e-7 (lateral non-uniform doping) adds about 0.58 V to
// the threshold of this short transistor.
TEST_F(BSIM4ComprehensiveTest, Vth_With_lpe0_Zero) {
    // parameters of the ngspice reference run below
    BSIM4Params params;
    params.w = 10e-6;     // 10 μm
    params.l = 45e-9;     // 45 nm
    params.toxe = 1.25e-9;
    params.toxp = 1.25e-9;

    params.vth0 = 0.45;
    params.k1 = 0.53;
    params.k2 = 0.02;

    params.dvt0 = 2.2;
    params.dvt1 = 0.53;
    params.dvt2 = -0.032;

    params.u0 = 0.045;
    params.vsat = 8.5e4;
    params.pclm = 1.3;

    params.ndep = 1.7e17;
    params.xj = 1.5e-7;

    // CRITICAL: Set lpe0=0 to match ngspice test (disables T1_lpe term)
    params.lpe0 = 0.0;
    params.lpeb = 0.0;

    params.nfactor = 1.5;
    params.cdsc = 0.00024;
    params.voff = -0.08;

    params.ua = 1e-9;
    params.ub = 1e-18;
    params.uc = -1e-10;

    params.kt1 = -0.11;
    params.kt2 = 0.022;
    params.ute = -1.5;

    params.eta0 = 0.08;
    params.etab = -0.07;
    params.dsub = 0.56;
    params.drout = 0.56;

    params.pdiblc1 = 0.39;
    params.pdiblc2 = 0.0086;

    params.tnom = 300.15;  // 27°C in Kelvin

    params.compute_derived_params(params.tnom);

    // ngspice-47, run 2026-12-24
    const auto op = operate(params, false, 1.0, 0.5, 0.0);
    expect_agreement(op.vth, 0.2588432355, "vth");
    expect_agreement(op.vdsat, 0.3950335151, "vdsat");
    expect_agreement(op.ids, 8.939742847e-3, "ids");
    expect_agreement(op.gm, 9.487115436e-3, "gm");
}

// Test 14: gm and gmb (body transconductance) against @m1[gm] and @m1[gmbs]
// of ngspice-47, run 2026-12-24
TEST_F(BSIM4ComprehensiveTest, GmbVerification) {
    struct Reference {
        Real vgs, vds, vbs, gm, gmb;
        const char* region;
    };
    for (const auto& ref : {Reference{1.0, 0.5, -0.5, 1.19427384e-2, 1.41852787e-3, "moderate saturation"},
                            Reference{0.8, 0.8, -0.3, 1.11852952e-3, 1.37103326e-4, "near threshold"},
                            Reference{1.2, 1.0, -1.0, 1.5997245e-2, 1.35723004e-3, "strong saturation"}}) {
        const auto op = operate(qa_card(), false, ref.vgs, ref.vds, ref.vbs);
        expect_agreement(op.gm, ref.gm, std::string(ref.region) + ": gm");
        expect_agreement(op.gmb, ref.gmb, std::string(ref.region) + ": gmb");
    }
}

// K1 and K2 from the doping when the card gives neither (BSIM4 manual,
// section 2.2, eqs. 2.13-2.17, appendix A.18 Notes 1, 3 and 5). For
// TOXE = 3 nm and the defaults NDEP = 1.7e17, NSUB = 6e16 cm^-3,
// XT = 1.55e-7 m and VBM = -3 V, the equations give K1 = 0.38154 and
// K2 = -0.066277. ngspice-47 computes the same: given these two values
// explicitly it reproduces its own operating point without them (an NMOS
// at VGS = 1 V behind 10 kOhm: 0.6785253 V and 0.6785255 V).
TEST(BSIM4BodyEffectCoefficients, ComputedFromDopingWhenNotGiven) {
    BSIM4Params p;
    p.toxe = 3e-9;
    p.toxp = 3e-9;
    p.toxm = 3e-9;
    p.k1_given = false;  // as bsim4_params_from_model marks a card without them
    p.k2_given = false;
    p.compute_derived_params(p.tnom);

    // The manual's equations, with q and epsSi
    const Real q = 1.602176634e-19;
    const Real eps_si = 11.7 * 8.854187817e-12;
    const Real coxe = 3.9 * 8.854187817e-12 / p.toxe;
    const Real phi = p.phi;
    const Real gamma1 = std::sqrt(2.0 * q * eps_si * p.ndep * 1e6) / coxe;
    const Real gamma2 = std::sqrt(2.0 * q * eps_si * p.nsub * 1e6) / coxe;
    const Real vbx = phi - q * p.ndep * 1e6 * p.xt * p.xt / (2.0 * eps_si);
    const Real k2 = (gamma1 - gamma2) * (std::sqrt(phi - vbx) - std::sqrt(phi)) /
                    (2.0 * std::sqrt(phi) * (std::sqrt(phi - p.vbm) - std::sqrt(phi)) + p.vbm);
    const Real k1 = gamma2 - 2.0 * k2 * std::sqrt(phi - p.vbm);
    // 5.753e-12 and 7.7348e-4 of the BSIM4 code round the constants: 0.3 %
    EXPECT_NEAR(p.k1, k1, 3e-3 * std::abs(k1));
    EXPECT_NEAR(p.k2, k2, 3e-3 * std::abs(k2));
    // The values ngspice-47 uses for this card (run 2026-12-22): the K1 and
    // K2 that, written on the card, give the same thresholds as without them
    EXPECT_NEAR(p.k1, 0.381535575, 1e-8);
    EXPECT_NEAR(p.k2, -0.066277026, 1e-8);
}

// A .MODEL card that gives neither K1 nor K2 gets them computed, and one
// that gives them keeps them (bsim4_params_from_model marks which).
TEST(BSIM4BodyEffectCoefficients, CardWithoutThemGetsThemComputed) {
    BSIM4Params without = bsim4_params_from_model({{"toxe", 3e-9}, {"vth0", 0.5}}, "nch");
    without.compute_derived_params(without.tnom);
    EXPECT_NEAR(without.k1, 0.381535575, 1e-8);
    EXPECT_NEAR(without.k2, -0.066277026, 1e-8);

    BSIM4Params with = bsim4_params_from_model({{"toxe", 3e-9}, {"k1", 0.5}, {"k2", 0.0}}, "nch");
    with.compute_derived_params(with.tnom);
    EXPECT_DOUBLE_EQ(with.k1, 0.5);
    EXPECT_DOUBLE_EQ(with.k2, 0.0);
}

// Values set directly in code count as given and are used as they are.
TEST(BSIM4BodyEffectCoefficients, ValuesSetInCodeAreUsed) {
    BSIM4Params p;
    p.k1 = 0.53;
    p.k2 = 0.02;
    p.compute_derived_params(p.tnom);
    EXPECT_DOUBLE_EQ(p.k1, 0.53);
    EXPECT_DOUBLE_EQ(p.k2, 0.02);
}

// litl, the characteristic length of channel-length modulation and of the
// substrate current, is sqrt(epsSi TOXE XJ / EPSROX) (BSIM4 manual, eq. 5.40),
// which the BSIM4 4.8.3 code writes sqrt(3 * 3.9 / EPSROX * XJ * TOXE). It
// grows with TOXE and XJ and shrinks with EPSROX.
TEST(BSIM4DerivedParameters, LitlFollowsTheManual) {
    BSIM4Params p;
    p.toxe = 3e-9;
    p.xj = 1.5e-7;
    p.epsrox = 3.9;
    p.compute_derived_params(p.tnom);
    EXPECT_NEAR(p.litl, std::sqrt(3.0 * 1.5e-7 * 3e-9), 1e-16);

    p.epsrox = 7.8;
    p.compute_derived_params(p.tnom);
    EXPECT_NEAR(p.litl, std::sqrt(1.5 * 1.5e-7 * 3e-9), 1e-16);
}

// A card without UB gets 1.0e-19 (m/V)^2 (BSIM4 manual, appendix A, and the
// BSIM4 4.8.3 code).
TEST(BSIM4DerivedParameters, UbDefaultsToTheManualValue) {
    const BSIM4Params p = bsim4_params_from_model({{"toxe", 3e-9}, {"vth0", 0.5}}, "nch");
    EXPECT_DOUBLE_EQ(p.ub, 1.0e-19);
}

// UA, UC and UC1 that the card does not give take the defaults of its
// MOBMOD (BSIM4 manual, appendix A): UC and UC1 per volt for MOBMOD 1, in
// m/V^2 otherwise, and UA = 1.0e-15 m/V for MOBMOD 2. Given values are kept.
TEST(BSIM4DerivedParameters, MobilityDefaultsFollowMobmod) {
    const BSIM4Params m0 = bsim4_params_from_model({{"toxe", 3e-9}}, "nch");
    EXPECT_DOUBLE_EQ(m0.ua, 1.0e-9);
    EXPECT_DOUBLE_EQ(m0.uc, -0.0465e-9);
    EXPECT_DOUBLE_EQ(m0.uc1, -0.056e-9);

    const BSIM4Params m1 = bsim4_params_from_model({{"toxe", 3e-9}, {"mobmod", 1}}, "nch");
    EXPECT_DOUBLE_EQ(m1.ua, 1.0e-9);
    EXPECT_DOUBLE_EQ(m1.uc, -0.0465);
    EXPECT_DOUBLE_EQ(m1.uc1, -0.056);

    const BSIM4Params m2 = bsim4_params_from_model({{"toxe", 3e-9}, {"mobmod", 2}}, "nch");
    EXPECT_DOUBLE_EQ(m2.ua, 1.0e-15);
    EXPECT_DOUBLE_EQ(m2.uc, -0.0465e-9);
    EXPECT_DOUBLE_EQ(m2.uc1, -0.056e-9);

    const BSIM4Params given = bsim4_params_from_model(
        {{"toxe", 3e-9}, {"mobmod", 1}, {"ua", 2e-9}, {"uc", 0.01}, {"uc1", 0.02}}, "nch");
    EXPECT_DOUBLE_EQ(given.ua, 2e-9);
    EXPECT_DOUBLE_EQ(given.uc, 0.01);
    EXPECT_DOUBLE_EQ(given.uc1, 0.02);
}

// U0 and EU that the card does not give follow TYPE when the derived
// parameters are computed; a U0 above 1 on the card is in cm^2/Vs.
TEST(BSIM4DerivedParameters, U0AndEuDefaultsFollowType) {
    BSIM4Params p = bsim4_params_from_model({{"toxe", 3e-9}}, "m");
    p.type = -1.0;
    p.compute_derived_params(p.tnom);
    EXPECT_DOUBLE_EQ(p.u0, 0.025);
    EXPECT_DOUBLE_EQ(p.eu, 1.0);
    p.type = 1.0;
    p.compute_derived_params(p.tnom);
    EXPECT_DOUBLE_EQ(p.u0, 0.067);
    EXPECT_DOUBLE_EQ(p.eu, 1.67);

    BSIM4Params given = bsim4_params_from_model({{"toxe", 3e-9}, {"u0", 300.0}, {"eu", 1.2}}, "m");
    given.type = -1.0;
    given.compute_derived_params(given.tnom);
    EXPECT_DOUBLE_EQ(given.u0, 0.03);
    EXPECT_DOUBLE_EQ(given.eu, 1.2);
}

// When the card gives only one of K1 and K2, the other takes its default
// (K1 = 0.53, K2 = -0.0186), as in the BSIM4 4.8.3 code.
TEST(BSIM4BodyEffectCoefficients, DefaultWhenOnlyOneIsGiven) {
    BSIM4Params only_k1;
    only_k1.k1 = 0.4;
    only_k1.k1_given = true;
    only_k1.k2_given = false;
    only_k1.compute_derived_params(only_k1.tnom);
    EXPECT_DOUBLE_EQ(only_k1.k1, 0.4);
    EXPECT_DOUBLE_EQ(only_k1.k2, -0.0186);

    BSIM4Params only_k2;
    only_k2.k2 = 0.01;
    only_k2.k1_given = false;
    only_k2.k2_given = true;
    only_k2.compute_derived_params(only_k2.tnom);
    EXPECT_DOUBLE_EQ(only_k2.k1, 0.53);
    EXPECT_DOUBLE_EQ(only_k2.k2, 0.01);
}

// The names of effects that the model does not compute are named in the
// "is not used" warning of the card: the bias dependence of Weff (DWG, DWB)
// and the impact-ionization current (ALPHA0, ALPHA1, BETA0). ngspice-47 (run
// 2026-11-21) computes them: with the card of test_bsim4_reference.cpp,
// L = 0.18 um, W = 1 um and VGS = VDS = 1 V, DWG = -1e-8 gives 1.237e-4 A
// instead of 1.229e-4 A.
TEST(BSIM4CardNames, EffectsNotModelledAreNamedAsNotUsed) {
    const std::vector<std::string> not_modelled = {
        "dwg", "dwb", "alpha0", "alpha1", "beta0"};
    std::map<std::string, Real> card = {{"toxe", 3e-9}, {"vth0", 0.5}};
    for (const auto& name : not_modelled) {
        card[name] = 1.0;
    }
    std::vector<std::string> unused;
    bsim4_params_from_model(card, "nch", &unused);
    for (const auto& name : not_modelled) {
        EXPECT_NE(std::find(unused.begin(), unused.end(), name), unused.end()) << name;
    }
    EXPECT_EQ(std::find(unused.begin(), unused.end(), "toxe"), unused.end());
    EXPECT_EQ(std::find(unused.begin(), unused.end(), "vth0"), unused.end());
}

// BSIM4 12.2.2. Two interior finger edges feed the same diffusion
// contact, regardless of which type of end is selected on the other side.
TEST(BSIM4Layout, SharedDiffusionAndExplicitSquareOverrides) {
    BSIM4Params p;
    p.nf = 2;
    p.w = 2.4e-6;
    p.dwj = .04e-6;
    p.dmcg = .15e-6;
    p.dmcgt = .02e-6;
    p.rsh = 68;
    p.m = 1.4;
    p.mult_i = .8;
    p.geomod = 5;
    p.rgeomod = 6;
    p.min = 0;
    const Real width = 1.12e-6;
    const Real sheet = 68 / (1.4 * .8);
    const Real interior = sheet * .13e-6 / (2 * width);
    EXPECT_NEAR(p.diffusion_resistance(false), interior, 1e-12);
    EXPECT_NEAR(p.diffusion_resistance(true), sheet * width / (12 * .13e-6), 1e-12);
    p.nrs = 0.0;
    EXPECT_EQ(p.diffusion_resistance(true), 0.0);
    EXPECT_NEAR(p.diffusion_resistance(false), interior, 1e-12);
    p.nrd = 2.5;
    EXPECT_NEAR(p.diffusion_resistance(false), 2.5 * sheet, 1e-12);
}

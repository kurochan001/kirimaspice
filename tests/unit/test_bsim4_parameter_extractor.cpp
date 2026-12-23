// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/unit/test_bsim4_parameter_extractor.cpp
#include <gtest/gtest.h>
#include "kirimaspice/analysis/bsim4_parameter_extractor.hpp"
#include "kirimaspice/devices/mosfet_bsim4.hpp"  // Unified BSIM4 template
#include "kirimaspice/devices/mosfet_bsim4_params.hpp"
#include "kirimaspice/util/string_utils.hpp"
#include <map>
#include <string>
#include <vector>
#include <cmath>

using namespace kirimaspice;
using namespace kirimaspice::analysis;
using namespace kirimaspice::devices;

// Test fixture
class BSIM4ParameterExtractorTest : public ::testing::Test {
protected:
    void SetUp() override {
        // Setup default BSIM4 parameters
        params_.w = 1e-5;    // 10 μm
        params_.l = 1e-6;    // 1 μm
        params_.vth0 = 0.7;
        params_.u0 = 0.067;
        params_.k1 = 0.5;
        params_.vsat = 1e5;
        params_.pclm = 1.3;
    }

    BSIM4Params params_;
};

// Test 1: Basic measurement data structure
TEST_F(BSIM4ParameterExtractorTest, MeasurementDataStructure) {
    BSIM4MeasurementData data;
    data.device_name = "M1";
    data.is_nmos = true;

    // Add sample measurement points
    BSIM4MeasurementPoint pt1;
    pt1.vgs = 1.0;
    pt1.vds = 1.0;
    pt1.vbs = 0.0;
    pt1.ids_measured = 1e-3;
    data.iv_data.push_back(pt1);

    EXPECT_EQ(data.iv_data.size(), 1);
    EXPECT_DOUBLE_EQ(data.iv_data[0].vgs, 1.0);
    EXPECT_DOUBLE_EQ(data.iv_data[0].ids_measured, 1e-3);
}

// Test 2: Generate synthetic measurement data using BSIM4_N
TEST_F(BSIM4ParameterExtractorTest, GenerateSyntheticData) {
    // Create BSIM4_N device with known parameters
    MOSFET_BSIM4_N device(0, "M1", 1, 2, 0, 0, params_);

    BSIM4MeasurementData data;
    data.device_name = "M1";
    data.is_nmos = true;

    // Generate I-V sweep data
    for (Real vgs = 0.5; vgs <= 2.0; vgs += 0.5) {
        for (Real vds = 0.2; vds <= 2.0; vds += 0.4) {
            BSIM4MeasurementPoint pt;
            pt.vgs = vgs;
            pt.vds = vds;
            pt.vbs = 0.0;

            // Compute "measured" current using known parameters
            Real vth = device.compute_threshold_voltage(vds, 0.0);
            pt.ids_measured = device.compute_drain_current(vgs, vds, 0.0, vth);

            data.iv_data.push_back(pt);
        }
    }

    EXPECT_GT(data.iv_data.size(), 0);
    EXPECT_GT(data.iv_data[0].ids_measured, 0.0);  // Should have positive current
}

// Test 3: Parameter extraction - perfect recovery (VTH0 only)
TEST_F(BSIM4ParameterExtractorTest, ExtractVTH0_PerfectRecovery) {
    // Generate synthetic data with known VTH0 = 0.7
    MOSFET_BSIM4_N device(0, "M1", 1, 2, 0, 0, params_);

    BSIM4MeasurementData data;
    data.device_name = "M1";
    data.is_nmos = true;

    // Generate measurement data
    for (Real vgs = 0.5; vgs <= 2.0; vgs += 0.5) {
        for (Real vds = 0.5; vds <= 2.0; vds += 0.5) {
            BSIM4MeasurementPoint pt;
            pt.vgs = vgs;
            pt.vds = vds;
            pt.vbs = 0.0;
            Real vth = device.compute_threshold_voltage(vds, 0.0);
            pt.ids_measured = device.compute_drain_current(vgs, vds, 0.0, vth);
            data.iv_data.push_back(pt);
        }
    }

    // Start with wrong initial guess
    BSIM4Params initial_params = params_;
    initial_params.vth0 = 0.5;  // Wrong initial guess

    // Extract VTH0
    BSIM4ParameterExtractor extractor(data, initial_params);
    auto result = extractor.extract({"VTH0"});

    // Should converge successfully
    EXPECT_TRUE(result.success);
    EXPECT_GT(result.num_evaluations, 0);

    // Should recover VTH0 = 0.7 (within tolerance)
    EXPECT_TRUE(result.extracted_params.count("VTH0") > 0);
    Real extracted_vth0 = result.extracted_params.at("VTH0");
    EXPECT_NEAR(extracted_vth0, 0.7, 0.1);  // ±0.1 V tolerance

    // RMS error should be reasonable (optimization convergence tolerance)
    EXPECT_LT(result.rms_error, 0.01);  // 10 mA tolerance for realistic optimization
}

// Test 4: Multi-parameter extraction (VTH0 + U0)
TEST_F(BSIM4ParameterExtractorTest, ExtractMultipleParameters) {
    // Generate synthetic data with known VTH0 = 0.7, U0 = 0.067
    MOSFET_BSIM4_N device(0, "M1", 1, 2, 0, 0, params_);

    BSIM4MeasurementData data;
    data.device_name = "M1";
    data.is_nmos = true;

    // More extensive sweep for multi-parameter extraction
    for (Real vgs = 0.8; vgs <= 2.0; vgs += 0.3) {
        for (Real vds = 0.2; vds <= 2.0; vds += 0.3) {
            BSIM4MeasurementPoint pt;
            pt.vgs = vgs;
            pt.vds = vds;
            pt.vbs = 0.0;
            Real vth = device.compute_threshold_voltage(vds, 0.0);
            pt.ids_measured = device.compute_drain_current(vgs, vds, 0.0, vth);
            data.iv_data.push_back(pt);
        }
    }

    // Wrong initial guesses
    BSIM4Params initial_params = params_;
    initial_params.vth0 = 0.5;
    initial_params.u0 = 0.05;

    // Extract both VTH0 and U0
    BSIM4ParameterExtractor extractor(data, initial_params);
    auto result = extractor.extract({"VTH0", "U0"});

    // Should converge
    EXPECT_TRUE(result.success);
    EXPECT_TRUE(result.extracted_params.count("VTH0") > 0);
    EXPECT_TRUE(result.extracted_params.count("U0") > 0);

    // Check recovered values (looser tolerance for 2-parameter extraction)
    Real extracted_vth0 = result.extracted_params.at("VTH0");
    Real extracted_u0 = result.extracted_params.at("U0");
    EXPECT_NEAR(extracted_vth0, 0.7, 0.15);
    EXPECT_NEAR(extracted_u0, 0.067, 0.02);
}

// Test 5: Extraction with noisy data
TEST_F(BSIM4ParameterExtractorTest, ExtractWithNoisyData) {
    // Generate synthetic data with 5% noise
    MOSFET_BSIM4_N device(0, "M1", 1, 2, 0, 0, params_);

    BSIM4MeasurementData data;
    data.device_name = "M1";
    data.is_nmos = true;

    std::srand(42);  // Fixed seed for reproducibility
    for (Real vgs = 0.8; vgs <= 2.0; vgs += 0.4) {
        for (Real vds = 0.5; vds <= 2.0; vds += 0.5) {
            BSIM4MeasurementPoint pt;
            pt.vgs = vgs;
            pt.vds = vds;
            pt.vbs = 0.0;
            Real vth = device.compute_threshold_voltage(vds, 0.0);
            Real ids_ideal = device.compute_drain_current(vgs, vds, 0.0, vth);

            // Add 5% Gaussian noise
            Real noise = (std::rand() / (Real)RAND_MAX - 0.5) * 0.1 * ids_ideal;
            pt.ids_measured = ids_ideal + noise;

            data.iv_data.push_back(pt);
        }
    }

    BSIM4Params initial_params = params_;
    initial_params.vth0 = 0.6;

    BSIM4ParameterExtractor extractor(data, initial_params);
    auto result = extractor.extract({"VTH0"});

    // Should still converge with noisy data
    EXPECT_TRUE(result.success);

    // Extracted value should be reasonable (within 0.2 V due to noise)
    Real extracted_vth0 = result.extracted_params.at("VTH0");
    EXPECT_NEAR(extracted_vth0, 0.7, 0.2);

    // RMS error should be non-zero but reasonable (with 5% noise)
    EXPECT_GT(result.rms_error, 1e-6);  // Not perfect fit due to noise
    EXPECT_LT(result.rms_error, 100.0);  // Reasonable for noisy data
}

// ngspice-47 (run 2026-12-24, reltol=1e-9): the drain current at 27 C, for
// VBS = 0 and -0.6 V, VGS = 0.6, 1.05 and 1.5 V and, along a line, VDS = 0.1,
// 0.6 and 1.5 V. The P-channel device has these voltages with the other sign.
struct ReferenceTransistor {
    bool n_channel;
    std::map<std::string, Real> card;
    Real width, length;
    std::vector<Real> currents;
};

const ReferenceTransistor kNChannel{
    true,
    {{"vth0", .45}, {"u0", .05}, {"toxe", 3e-9}, {"k1", .5}, {"k2", 0}, {"vsat", 9e4}, {"ndep", 3e17}},
    1e-6, .18e-6,
    {1.21129629e-07, 1.95173171e-07, 3.12479692e-07, 4.81035159e-05, 1.05896368e-04, 1.30475172e-04,
     1.03254754e-04, 3.18433298e-04, 3.92858281e-04, 1.35832954e-09, 2.22157740e-09, 3.67184430e-09,
     2.73593441e-05, 5.20069371e-05, 6.57391360e-05, 8.33766959e-05, 2.46980916e-04, 3.04802833e-04}};

// With bias-dependent resistances at source and drain
const ReferenceTransistor kPChannel{
    false,
    {{"vth0", -.45}, {"u0", .012}, {"toxe", 3e-9}, {"k1", .5}, {"k2", 0}, {"vsat", 9e4}, {"ndep", 3e17},
     {"rdsmod", 1}, {"rdw", 100}, {"rsw", 100}},
    2e-6, .25e-6,
    {1.90027365e-07, 2.40075235e-07, 3.22385568e-07, 2.27027831e-05, 5.38317603e-05, 6.07226613e-05,
     4.61362107e-05, 1.72270652e-04, 1.99998921e-04, 2.40023896e-09, 3.09318839e-09, 4.28656998e-09,
     1.36297861e-05, 2.65400142e-05, 3.02225367e-05, 3.69174747e-05, 1.30600617e-04, 1.48992072e-04}};

BSIM4Params reference_params(const ReferenceTransistor& transistor) {
    auto params = bsim4_params_from_model(transistor.card, "reference");
    params.w = transistor.width;
    params.l = transistor.length;
    return params;
}

BSIM4MeasurementData reference_data(const ReferenceTransistor& transistor) {
    BSIM4MeasurementData data;
    data.is_nmos = transistor.n_channel;
    const Real sign = data.is_nmos ? 1.0 : -1.0;
    auto current = transistor.currents.begin();
    for (const Real vbs : {0.0, -.6}) {
        for (const Real vgs : {.6, 1.05, 1.5}) {
            for (const Real vds : {.1, .6, 1.5}) {
                data.iv_data.push_back({sign * vgs, sign * vds, sign * vbs, *current++});
            }
        }
    }
    return data;
}

TEST(BSIM4ExtractionAgainstNgspice, RecoversTheParametersOfTheCard) {
    struct Case {
        const ReferenceTransistor& transistor;
        std::vector<std::string> names;
    };
    for (const auto& [transistor, names] :
         {Case{kNChannel, {"VTH0"}}, Case{kNChannel, {"vth0", "u0"}},
          Case{kNChannel, {"VTH0", "U0", "K1", "VSAT", "PCLM"}}, Case{kPChannel, {"VTH0", "U0"}},
          Case{kPChannel, {"VTH0", "U0", "K1", "VSAT", "PCLM"}}}) {
        SCOPED_TRACE(std::string(transistor.n_channel ? "N" : "P") + std::to_string(names.size()));
        const auto data = reference_data(transistor);
        const BSIM4Params card = reference_params(transistor);
        const std::map<std::string, Real> expected = {
            {"VTH0", card.vth0}, {"U0", card.u0}, {"K1", card.k1}, {"VSAT", card.vsat}, {"PCLM", card.pclm}};
        // Start from other values of the parameters to extract
        BSIM4Params start = card;
        for (const auto& given : names) {
            const auto name = util::to_upper_copy(given);
            if (name == "VTH0") start.vth0 += transistor.n_channel ? -.2 : .2;
            if (name == "U0") start.u0 *= .5;
            if (name == "K1") start.k1 *= 2.0;
            if (name == "VSAT") start.vsat *= .5;
            if (name == "PCLM") start.pclm *= 2.0;
        }
        const auto result = BSIM4ParameterExtractor(data, start).extract(names);
        ASSERT_TRUE(result.success) << result.message;
        EXPECT_EQ(result.message, "converged");
        ASSERT_EQ(result.extracted_params.size(), names.size());
        for (const auto& [given, value] : result.extracted_params) {
            EXPECT_NEAR(value / expected.at(util::to_upper_copy(given)), 1.0, 1e-4) << given;
        }
        EXPECT_LT(result.rms_error, 1e-10);
        EXPECT_LT(result.max_error, 3e-10);
    }
}

TEST(BSIM4Extraction, NamesAParameterAtItsLimit) {
    // Three times the current needs a mobility of 0.15, above the limit
    auto data = reference_data(kNChannel);
    for (auto& point : data.iv_data) point.ids_measured *= 3.0;
    const auto result = BSIM4ParameterExtractor(data, reference_params(kNChannel)).extract({"U0"});
    EXPECT_TRUE(result.success);
    EXPECT_EQ(result.message, "converged; U0 is at its upper limit 0.1");
    EXPECT_DOUBLE_EQ(result.extracted_params.at("U0"), 0.1);
}

TEST(BSIM4Extraction, SaysWhyItCannotStart) {
    const auto data = reference_data(kNChannel);
    const BSIM4MeasurementData none;
    BSIM4Params params = reference_params(kNChannel);
    auto message = [&params](const BSIM4MeasurementData& d, const std::vector<std::string>& names) {
        const auto result = BSIM4ParameterExtractor(d, params).extract(names);
        EXPECT_FALSE(result.success);
        EXPECT_TRUE(result.extracted_params.empty());
        return result.message;
    };
    EXPECT_EQ(message(data, {"VTH0", "TOXE"}), "TOXE cannot be extracted; VTH0, U0, K1, VSAT and PCLM can");
    EXPECT_EQ(message(data, {"VTH0", "vth0"}), "vth0 is given twice");
    EXPECT_EQ(message(data, {}), "no parameter to extract");
    EXPECT_EQ(message(none, {"VTH0"}), "no measurements");
    params.vsat = 5e3;
    EXPECT_EQ(message(data, {"VSAT"}), "the start value 5000 of VSAT is outside 10000 to 200000");
}

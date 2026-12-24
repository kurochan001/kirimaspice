// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/unit/test_output_evaluator.cpp
// Worst-case analysis and optimization of a circuit in memory: the outputs of
// every analysis, the parameters it is left with, and constraints. The runs
// of a netlist are tested through the program (tests/scripts/test_cli_analyses.py).
//
// The circuit is a low-pass of R1 = 1k and C1 = 1u that a source of 1 V DC
// and 1 V AC drives: v(out) = 1 V at the operating point,
// 1 / sqrt(1 + (2 pi f R C)^2) in AC, and i(V1) = -(1 - v(out)) / R1.

#include <gtest/gtest.h>
#include "kirimaspice/analysis/circuit_optimizer.hpp"
#include "kirimaspice/analysis/netlist_run.hpp"
#include "kirimaspice/analysis/wcase_analyzer.hpp"
#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"

#include <cmath>
#include <numbers>
#include <stdexcept>

using namespace kirimaspice;
using namespace kirimaspice::analysis;

namespace {

parser::NetlistParseResult parse(const std::string& lines) {
    return parser::NetlistParser().parse_string("low-pass\n"
                                                "V1 in 0 PULSE(0 1 0 1n 1n 1 2) AC 1\n"
                                                "R1 in out 1k\n"
                                                "C1 out 0 1u\n" + lines + "\n.end\n");
}

Real magnitude(Real f, Real r, Real c) { return 1.0 / std::hypot(1.0, 2.0 * std::numbers::pi * f * r * c); }

}  // namespace

TEST(OutputEvaluator, GivesTheOutputsOfEachAnalysis) {
    auto parsed = parse(".ac lin 3 100 300\n.tran 1u 1m\n.options reltol=1e-6\n"
                        ".measure ac middle find vm(out) at=200\n.measure tran quarter when v(out)=0.25");
    const OutputEvaluator evaluate(*parsed.circuit, parsed.config);
    const OutputEvaluator::Values values{{"R1.resistance", 2000.0}};

    // A v() or i() is that of the analysis asked for, a measure that of its own
    const auto ac = evaluate(values, SimMode::AC, {"v(out)", "middle", "vdb(out)", "quarter"});
    EXPECT_NEAR(ac[0], magnitude(300.0, 2e3, 1e-6), 1e-9);
    EXPECT_NEAR(ac[1], magnitude(200.0, 2e3, 1e-6), 1e-9);
    EXPECT_NEAR(ac[2], 20.0 * std::log10(magnitude(300.0, 2e3, 1e-6)), 1e-8);
    EXPECT_NEAR(ac[3], 2e-3 * std::log(4.0 / 3.0), 1e-6);
    const auto tran = evaluate(values, SimMode::TRANSIENT, {"v(out)", "i(V1)"});
    EXPECT_NEAR(tran[0], 1.0 - std::exp(-0.5), 1e-4);
    EXPECT_NEAR(tran[1], -std::exp(-0.5) / 2e3, 1e-7);

    EXPECT_DOUBLE_EQ(evaluate.values_of({"R1.resistance"}).at("R1.resistance"), 2000.0);
}

TEST(OutputEvaluator, NamesWhatTheCircuitDoesNotHave) {
    auto parsed = parse(".param r=1k\n.op");
    const OutputEvaluator evaluate(*parsed.circuit, parsed.config);
    for (const char* name : {"R2.resistance", "R1.nix", "r"}) {  // a .PARAM needs the netlist
        EXPECT_THROW(evaluate.values_of({name}), std::invalid_argument) << name;
    }
    EXPECT_THROW(evaluate({}, SimMode::DC, {"v(nix)"}), std::invalid_argument);
    EXPECT_THROW(evaluate({}, SimMode::DC, {"nix"}), std::invalid_argument);
    EXPECT_THROW(evaluate({}, SimMode::AC, {"v(out)"}), std::invalid_argument);
}

TEST(OutputEvaluator, WorstCaseOfAcLeavesTheCircuitAsItWas) {
    auto parsed = parse(".ac lin 1 100 100\n.wcase AC v(out) MIN VAR=R1.resistance:10%,C1.capacitance:20%");
    const auto result = WCaseAnalyzer(*parsed.circuit, parsed.config).analyze();
    ASSERT_TRUE(result.success);
    EXPECT_EQ(result.all_cases.size(), 9u);
    EXPECT_NEAR(result.nominal_value, magnitude(100.0, 1e3, 1e-6), 1e-9);
    EXPECT_NEAR(result.worst_value, magnitude(100.0, 1.1e3, 1.2e-6), 1e-9);
    EXPECT_NEAR(result.best_value, magnitude(100.0, 0.9e3, 0.8e-6), 1e-9);
    EXPECT_DOUBLE_EQ(*parsed.circuit->get_device("R1")->get_parameter("resistance"), 1e3);
    EXPECT_DOUBLE_EQ(*parsed.circuit->get_device("C1")->get_parameter("capacitance"), 1e-6);
}

TEST(OutputEvaluator, WorstCaseTakesAbsoluteLimitsAndTenParametersAtMost) {
    auto parsed = parse(".ac lin 1 100 100\n.wcase AC v(out) MAX VAR=R1.resistance:10%");
    auto& variations = parsed.config.wcase.variations;
    variations[0].use_absolute_limits = true;
    variations[0].min_value = 500.0;
    variations[0].max_value = 4000.0;
    const auto result = WCaseAnalyzer(*parsed.circuit, parsed.config).analyze();
    EXPECT_NEAR(result.worst_value, magnitude(100.0, 500.0, 1e-6), 1e-9);
    EXPECT_NEAR(result.best_value, magnitude(100.0, 4000.0, 1e-6), 1e-9);

    variations.resize(WCaseAnalyzer::kMaxParameters + 1, variations[0]);
    EXPECT_THROW(WCaseAnalyzer(*parsed.circuit, parsed.config).analyze(), std::invalid_argument);
}

// The most resistance for which |H| at 100 Hz is still 0.8, 2 pi f R C = 3/4:
// with C1 = 1u, R1 = 1193.66 ohm. The circuit keeps the optimum.
TEST(OutputEvaluator, OptimizationWithAConstraintLeavesTheOptimum) {
    for (const auto algorithm : {OptimizerConfig::Algorithm::COBYLA, OptimizerConfig::Algorithm::SLSQP}) {
        auto parsed = parse(".ac lin 1 100 100\n.measure ac h find vm(out) at=100\n.op\n"
                            ".optimize cobyla OBJECTIVE=h MIN PARAM=R1.resistance:500:100:10k CONSTRAINT=h:0.8:");
        parsed.config.optimizer.algorithm = algorithm;
        const auto result = CircuitOptimizer(*parsed.circuit, parsed.config).optimize();
        ASSERT_TRUE(result.success) << result.message;
        const Real expected = 0.75 / (2.0 * std::numbers::pi * 100.0 * 1e-6);
        const Real r1 = result.optimal_parameters.at("R1.resistance");
        EXPECT_NEAR(r1, expected, 1e-3 * expected);
        EXPECT_NEAR(result.objective_value, 0.8, 1e-4);
        ASSERT_EQ(result.constraint_values.size(), 1u);
        EXPECT_NEAR(result.constraint_values[0], 0.8, 1e-4);
        EXPECT_DOUBLE_EQ(*parsed.circuit->get_device("R1")->get_parameter("resistance"), r1);
    }
}

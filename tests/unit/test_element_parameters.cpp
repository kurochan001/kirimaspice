// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// AREA and M of an element line scale what the element does in the circuit;
// its parameters by name (.SENS, ALTER, .WCASE) stay those of the card and of
// the line. What M, AREA, TEMP and DTEMP do in each analysis is tested in
// tests/scripts/test_element_parameters.py.

#include <gtest/gtest.h>

#include <string>

#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"

using namespace kirimaspice;

namespace {

/// -I(V1) at the operating point; I(V1) is the last unknown
double source_current(const parser::NetlistParseResult& parsed) {
    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    DenseVector x;
    SolverStats stats;
    EXPECT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
    return x.empty() ? 0.0 : -x.back();
}

struct Element {
    const char* line;
    const char* name;
    double written;  ///< the value on the card or the line
};

}  // namespace

TEST(ElementParameters, ParametersByNameAreThoseOfOneElement) {
    for (const auto& [line, name, written] :
         {Element{"R1 a 0 1k M=3", "R", 1e3}, Element{"C1 a 0 2p M=3", "C", 2e-12},
          Element{"L1 a 0 1u M=4", "L", 1e-6}, Element{"D1 a 0 DM 2 M=3", "is", 1e-14},
          Element{"D1 a 0 DM 2 M=3", "cj0", 1e-12}, Element{"D1 a 0 DM 2 M=3", "ibv", 1e-6},
          Element{"Q1 a a 0 QM 2 M=3", "is", 1e-15}, Element{"Q1 a a 0 QM 2 M=3", "ikf", 1e-2},
          Element{"Q1 a a 0 QM 2 M=3", "ikr", 2e-2}, Element{"Q1 a a 0 QM 2 M=3", "ise", 1e-14},
          Element{"Q1 a a 0 QM 2 M=3", "isc", 2e-14}, Element{"Q1 a a 0 QM 2 M=3", "cje", 1e-12},
          Element{"Q1 a a 0 QM 2 M=3", "cjc", 2e-12}, Element{"I1 a 0 1m M=3", "dc", 1e-3}}) {
        SCOPED_TRACE(std::string(line) + " " + name);
        parser::NetlistParser parser;
        const auto parsed = parser.parse_string(std::string("t\nV1 a 0 0.6\n") + line +
                                                "\n.model DM D IS=1e-14 CJO=1p BV=5 IBV=1u\n"
                                                ".model QM NPN IS=1e-15 IKF=10m IKR=20m ISE=1e-14 ISC=2e-14 CJE=1p CJC=2p\n.end\n");
        const std::string element(line, std::string(line).find(' '));
        const auto device = parsed.circuit->get_device(element);
        ASSERT_NE(device, nullptr);
        const auto value = device->get_parameter(name);
        ASSERT_TRUE(value.has_value());
        EXPECT_NEAR(*value / written, 1.0, 1e-12);
        const double before = source_current(parsed);
        // What was read, written back, is no change; twice it is read as twice
        ASSERT_TRUE(device->set_parameter(name, *value));
        EXPECT_NEAR(source_current(parsed), before, 1e-9 * std::abs(before));
        ASSERT_TRUE(device->set_parameter(name, 2.0 * written));
        EXPECT_NEAR(*device->get_parameter(name) / written, 2.0, 1e-12);
    }
}

TEST(ElementParameters, AParameterSetByNameIsScaledByAreaAndM) {
    for (const auto& [line, name, factor] : {Element{"R1 a 0 1k M=3", "R", 0.5}, Element{"D1 a 0 DM 2 M=3", "is", 2.0},
                                             Element{"Q1 a a 0 QM 2 M=3", "is", 2.0}, Element{"I1 a 0 1m M=3", "dc", 2.0}}) {
        SCOPED_TRACE(line);
        parser::NetlistParser parser;
        const auto parsed = parser.parse_string(std::string("t\nV1 a 0 0.6\n") + line +
                                                "\n.model DM D IS=1e-14\n.model QM NPN IS=1e-15\n.end\n");
        const auto device = parsed.circuit->get_device(std::string(line, std::string(line).find(' ')));
        const double before = source_current(parsed);
        ASSERT_TRUE(device->set_parameter(name, 2.0 * *device->get_parameter(name)));
        EXPECT_NEAR(source_current(parsed) / before, factor, 1e-6);
    }
}

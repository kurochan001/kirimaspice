// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// A .MODEL in a .SUBCKT is local to its body, where it hides a global model
// of its name, as in ngspice-47 (run 2026-11-21): with dm IS = 1e-14 at the
// top level and IS = 1e-10 in the subcircuit, a diode at 0.6 V draws
// 1.18720e-4 A outside and 1.18720 A inside; a model defined only in a
// subcircuit is not found outside it ("could not find a valid modelname").
//
// A card whose name is a type keyword (NPN, NMOS, NMF) is the model of the
// element lines that say that word, before or after them, as in
// ngspice-45.2 (run 2026-11-29).

#include <gtest/gtest.h>

#include <memory>
#include <string>

#include "kirimaspice/devices/diode.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/util/string_utils.hpp"

using namespace kirimaspice;

namespace {

double saturation_current(const parser::NetlistParseResult& parsed, const std::string& name) {
    for (const auto& device : parsed.circuit->get_devices()) {
        if (util::equals_icase(device->name(), name)) {
            const auto diode = std::dynamic_pointer_cast<devices::Diode>(device);
            if (diode) {
                return diode->saturation_current();
            }
        }
    }
    ADD_FAILURE() << "no diode " << name;
    return 0.0;
}

// The current into the positive terminal of the voltage source `source` at
// the operating point of the netlist
double source_current(const std::string& netlist, const std::string& source) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(netlist);
    parsed.circuit->expand_all_subcircuits();
    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    DenseVector x;
    SolverStats stats;
    EXPECT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS) << netlist;
    for (std::uint32_t i = 0; i < x.size(); ++i) {
        if (parsed.circuit->unknown_name(i) == "I(" + source + ")") {
            return x[i];
        }
    }
    ADD_FAILURE() << "no current of " << source;
    return 0.0;
}

}  // namespace

TEST(ModelScope, ModelOfASubcircuitHidesTheGlobalOne) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(
        "t\n.model dm D IS=1e-14\n.subckt sub a\n.model dm D IS=1e-10\nD1 a 0 dm\n.ends\n"
        "V1 a 0 0.6\nD2 a 0 dm\nX1 b sub\nV2 b 0 0.6\n.end\n");
    parsed.circuit->expand_all_subcircuits();
    EXPECT_DOUBLE_EQ(saturation_current(parsed, "D2"), 1e-14);
    EXPECT_DOUBLE_EQ(saturation_current(parsed, "X1.D1"), 1e-10);
    EXPECT_EQ(parsed.config.models.size(), 1u);
}

TEST(ModelScope, EachSubcircuitKeepsItsOwnModel) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(
        "t\n.subckt s1 a\n.model dm D IS=1e-14\nD1 a 0 dm\n.ends\n"
        ".subckt s2 a\n.model DM D IS=1e-10\nD1 a 0 dm\n.ends\n"
        "V1 a 0 0.6\nX1 a s1\nV2 b 0 0.6\nX2 b s2\n.end\n");
    parsed.circuit->expand_all_subcircuits();
    EXPECT_DOUBLE_EQ(saturation_current(parsed, "X1.D1"), 1e-14);
    EXPECT_DOUBLE_EQ(saturation_current(parsed, "X2.D1"), 1e-10);
}

TEST(ModelScope, ModelOfASubcircuitIsNotFoundOutsideIt) {
    parser::NetlistParser parser;
    EXPECT_ANY_THROW(parser.parse_string(
        "t\n.subckt sub a\n.model dl D IS=1e-10\nD1 a 0 dl\n.ends\nV1 a 0 0.6\nD2 a 0 dl\n.end\n"));
}

TEST(ModelScope, CardNamedAsATypeKeywordIsTheModel) {
    // ngspice-45.2 (run 2026-11-29): Q1 c b 0 NPN with
    // .model NPN NPN(IS=1e-15 BF=50) at VBE = 0.6 V, VCE = 1 V gives
    // i(vc) = -1.18720e-05 A and i(vb) = -2.37439e-07 A. Before, the line
    // took the defaults of the keyword whatever the card said (IS 1e-14,
    // 1.18719e-04 A). The card counts before and after the line.
    const std::string bias = "t\nVB b 0 0.6\nVC c 0 1\n";
    const std::string card = ".model NPN NPN(IS=1e-15 BF=50)\n";
    for (const std::string& netlist :
         {bias + card + "Q1 c b 0 NPN\n.end\n", bias + "Q1 c b 0 NPN\n" + card + ".end\n",
          bias + "Q1 c b 0 npn\n.model npn NPN(IS=1e-15 BF=50)\n.end\n"}) {
        SCOPED_TRACE(netlist);
        EXPECT_NEAR(source_current(netlist, "VC"), -1.18720e-05, 2e-5 * 1.18720e-05);
        EXPECT_NEAR(source_current(netlist, "VB"), -2.37439e-07, 2e-5 * 2.37439e-07);
    }
}

TEST(ModelScope, CardNamedNmosOrNmfIsTheModelBeforeAndAfterTheLine) {
    // Level 1 with KP=100u VTO=0.5, 10 um by 1 um at VGS = 2 V in
    // saturation: 0.5 x 100u x 10 x 1.5^2 = 1.125 mA, and ngspice-45.2 gives
    // i(vd) = -1.12500e-03 A with the card after the line (run 2026-11-29).
    // Before, a card that followed the line was not seen, and the line took
    // the keyword's defaults (KP 2e-5, VTH 0.7 V: 0.169 mA).
    const std::string mos = "t\nVG g 0 2\nVD d 0 3\n";
    const std::string mos_card = ".model NMOS NMOS(LEVEL=1 KP=100u VTO=0.5)\n";
    const std::string m1 = "M1 d g 0 0 NMOS W=10u L=1u\n";
    EXPECT_NEAR(source_current(mos + mos_card + m1 + ".end\n", "VD"), -1.125e-3, 1e-9);
    EXPECT_NEAR(source_current(mos + m1 + mos_card + ".end\n", "VD"), -1.125e-3, 1e-9);
    // A card of that name in a subcircuit is the model of the lines in it
    EXPECT_NEAR(
        source_current(mos + ".subckt s d g\n" + mos_card + m1 + ".ends\nX1 d g s\n.end\n", "VD"),
        -1.125e-3, 1e-9);

    // Statz's MESFET with BETA=0.01 VTO=-2 LAMBDA=0 (B 0.3) at VGS = -1 V,
    // VDS = 3 V: 0.01 x 1 / 1.3 = 7.692308 mA, and ngspice-45.2 gives
    // -7.69231e-03 A with the card after the line. Before, the Z line took the
    // defaults of NMF whatever the card said.
    const std::string mes = "t\nVG g 0 -1\nVD d 0 3\n";
    const std::string mes_card = ".model NMF NMF(BETA=0.01 VTO=-2 LAMBDA=0)\n";
    EXPECT_NEAR(source_current(mes + mes_card + "Z1 d g 0 NMF\n.end\n", "VD"), -0.01 / 1.3, 1e-9);
    EXPECT_NEAR(source_current(mes + "Z1 d g 0 NMF\n" + mes_card + ".end\n", "VD"), -0.01 / 1.3,
                1e-9);
}

TEST(ModelScope, TypeKeywordWithoutACardKeepsItsDefaults) {
    // No card of the name: the keyword stands for the type with its
    // defaults, here level 1's KP 2e-5 and VTH 0.7 V,
    // 0.5 x 2e-5 x 10 x 1.3^2 = 0.169 mA
    const std::string mos = "t\nVG g 0 2\nVD d 0 3\nM1 d g 0 0 NMOS W=10u L=1u\n";
    EXPECT_NEAR(source_current(mos + ".end\n", "VD"), -1.69e-4, 1e-10);
    // A card of the name that is local to a subcircuit is not the model of
    // a line outside it
    EXPECT_NEAR(source_current(mos + ".subckt s a\n.model NMOS NMOS(LEVEL=1 KP=100u VTO=0.5)\n"
                                     "R1 a 0 1k\n.ends\nX1 d s\n.end\n",
                               "VD"),
                -1.69e-4 - 3.0 / 1e3, 1e-10);
}

// .model new AKO:base [type] (...) has the type and the parameters of the
// base, but for its own (PSpice's "a kind of").
TEST(ModelScope, ACardLikeAnotherOne) {
    const std::string netlist =
        "t\nV1 a 0 0.6\nD1 a 0 d1\nD2 a 0 d2\nD3 a 0 d3\nX1 a s\n"
        ".model d1 ako:d0 d(is={2*i0})\n"       // before its base, whose IS it replaces
        ".model D0 d(is=1e-14 n=2 area=1)\n"
        ".model d2 AKO: d1\n"                   // the same as d1
        ".model d3 AKO:D2 n = 1\n"              // without parentheses and type
        ".param i0=1e-14\n"
        ".subckt s p\nDa p 0 da\nDb p 0 d1\n"
        ".model da ako:db (is={3*local})\n.model db ako:d3 d\n.param local=1e-14\n"  // through the body to the top level
        ".ends\n.end\n";
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(netlist);
    parsed.circuit->expand_all_subcircuits();
    for (const auto& [name, expected] : {std::pair{"D1", 2e-14}, std::pair{"D2", 2e-14}, std::pair{"D3", 2e-14},
                                         std::pair{"X1.Da", 3e-14}, std::pair{"X1.Db", 2e-14}}) {
        EXPECT_DOUBLE_EQ(saturation_current(parsed, name), expected) << name;
    }
    for (const auto& [name, expected] : {std::pair{"D1", 2.0}, std::pair{"D2", 2.0}, std::pair{"D3", 1.0},
                                         std::pair{"X1.Da", 1.0}, std::pair{"X1.Db", 2.0}}) {
        EXPECT_EQ(parsed.circuit->get_device(name)->get_parameter("n"), expected) << name;
    }
}

TEST(ModelScope, ACardLikeNoOtherIsAnError) {
    const auto error_of = [](const std::string& card) {
        parser::NetlistParser parser;
        try {
            parser.parse_string("t\nR1 a 0 1\n.model d0 d\n" + card + "\n.end\n");
        } catch (const parser::ParseError& e) {
            return std::to_string(e.line()) + ": " + e.what();
        }
        return std::string("none");
    };
    EXPECT_EQ(error_of(".model q1 ako:d0"), "none");
    EXPECT_EQ(error_of(".model q1 ako:d9 d"), "4: .MODEL q1: no .MODEL D9 for AKO:");
    EXPECT_EQ(error_of(".model q1 ako:d0 npn(bf=2)"), "4: .MODEL q1: the type npn is not d, that of D0");
    EXPECT_EQ(error_of(".model q1 ako:q2 d\n.model q2 ako:q1 d"), "4: .MODEL q1: the AKO: cards refer to each other in a circle");
    EXPECT_EQ(error_of(".model q1 ako:q1 d"), "4: .MODEL q1: the AKO: cards refer to each other in a circle");
    EXPECT_EQ(error_of(".model q1 ako:"), "4: .MODEL q1: AKO: needs the name of a model");
    // A card of a subcircuit is not seen outside it
    EXPECT_EQ(error_of(".model q1 ako:di d\n.subckt s a\nD1 a 0 di\n.model di d\n.ends"), "4: .MODEL q1: no .MODEL DI for AKO:");
}

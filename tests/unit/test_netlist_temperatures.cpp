// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// A netlist gives TNOM in degrees Celsius, as SPICE does, on a model card and
// on an element line, like .TEMP and .OPTIONS TEMP; the devices hold it in
// kelvin (core::celsius_to_kelvin). The default TNOM of the devices is 27 C,
// so a card with TNOM = 27 means the same as one without it.

#include <gtest/gtest.h>

#include <cmath>
#include <string>

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/devices/diode.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/temperature_utils.hpp"

using namespace kirimaspice;
using namespace kirimaspice::solvers;

namespace {

// The current through VD for the elements at .OPTIONS TEMP = celsius;
// "{t}" in the elements is replaced by tnom_text.
Real drain_current(std::string elements, const std::string& tnom_text, Real vd, Real vg,
                   Real celsius) {
    elements.replace(elements.find("{t}"), 3, tnom_text);
    parser::NetlistParser parser;
    auto parsed = parser.parse_string("tnom\nVD d 0 DC " + std::to_string(vd) + "\nVG g 0 DC " +
                                      std::to_string(vg) + "\n" + elements + ".options temp=" +
                                      std::to_string(celsius) + "\n.end\n");
    EXPECT_NE(parsed.circuit, nullptr);
    DCSolver solver(*parsed.circuit, parsed.config);
    DenseVector solution;
    SolverStats stats;
    EXPECT_EQ(solver.solve(solution, stats), ConvergenceStatus::SUCCESS) << elements;
    return solver.get_branch_current("VD").value();
}

}  // namespace

// For each device whose current depends on T - TNOM: at 100 C a card with
// TNOM = 27 gives the current of a card without TNOM, and that current differs
// from the one at 27 C (so TNOM acts at all).
TEST(NetlistTemperatures, TnomOnACardIsInCelsius) {
    struct Case {
        const char* what;
        const char* elements;
        Real vd, vg;
    };
    const Case cases[] = {
        {"BSIM3",
         "M1 d g 0 0 m L=0.18u W=1u\n"
         ".model m nmos level=8 tox=3e-9 vth0=0.5 u0=0.067 vsat=8e4{t}\n",
         1.0, 1.0},
        {"SiC MOSFET", "M1 d g 0 m\n.model m nmos level=10{t}\n", 5.0, 15.0},
        {"GaN HEMT", "M1 d g 0 m\n.model m nmos level=11{t}\n", 5.0, 2.0},
        {"FinFET", "M1 d g 0 m\n.model m nmos level=12{t}\n", 0.8, 0.8},
        {"BSIM4",
         "M1 d g 0 0 m L=0.18u W=1u\n"
         ".model m nmos level=14 version=4.8.3 toxe=3e-9 vth0=0.5 u0=0.067 vsat=8e4{t}\n",
         1.0, 1.0},
        {"VDMOS", "M1 d g 0 m\n.model m nmos level=20{t}\n", 1.0, 4.5},
        {"IGBT", "M1 d g 0 m\n.model m nmos level=21{t}\n", 5.0, 15.0},
    };
    for (const auto& c : cases) {
        const Real without = drain_current(c.elements, "", c.vd, c.vg, 100.0);
        const Real at_27c = drain_current(c.elements, " tnom=27", c.vd, c.vg, 100.0);
        EXPECT_NEAR(at_27c, without, 1e-9 * std::abs(without)) << c.what;
        const Real at_tnom = drain_current(c.elements, "", c.vd, c.vg, 27.0);
        EXPECT_GT(std::abs(without - at_tnom), 1e-3 * std::abs(at_tnom)) << c.what;
    }
}

// At T = TNOM the card's KP and VTO apply directly. With W/L = 1 and
// |VDS| = 1 V the level-1 triode current is 1 mA for both polarities.
TEST(NetlistTemperatures, Level1UsesTheNominalTemperatureOnItsCard) {
    for (const bool pmos : {false, true}) {
        const Real sign = pmos ? -1.0 : 1.0;
        const std::string model = pmos ? "pmos vto=-0.5" : "nmos vto=0.5";
        const std::string elements = "M1 d g 0 0 m W=1u L=1u\n.model m " + model +
                                     " level=1 kp=1m lambda=0{t}\n";
        EXPECT_NEAR(drain_current(elements, " tnom=60", sign, 2 * sign, 60),
                    -sign * 1e-3, 2e-10);
    }
}

// TNOM = 27 on a MESFET card, and on the element line of an SCR and a TRIAC
// (which take parameters only there), is 300.15 K in the device.
TEST(NetlistTemperatures, TnomOnAnElementLineIsInCelsius) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(
        "tnom\nV1 a 0 DC 1\n"
        "Z1 a g 0 mz\n.model mz NMF tnom=27\n"
        "S1 a 0 g tnom=27\n"
        "Y1 a 0 g tnom=27\n.end\n");
    ASSERT_NE(parsed.circuit, nullptr);
    for (const char* name : {"Z1", "S1", "Y1"}) {
        auto device = parsed.circuit->get_device(name);
        ASSERT_NE(device, nullptr) << name;
        auto tnom = device->get_parameter("tnom");
        ASSERT_TRUE(tnom.has_value()) << name;
        EXPECT_DOUBLE_EQ(*tnom, 300.15) << name;
    }
}

// The SiC MOSFET's threshold follows VTO(T) = VTO + KT1 (T - TNOM) +
// KT2 (T - TNOM)^2, for the P-channel device on |VTO|: with KP = 1 mA/V^2,
// W = L, VTO = 2 V (-2 V for P), KT1 = -5 mV/K and KT2 = 1e-5 V/K^2, at 127 C
// the threshold is 2 - 0.5 + 0.1 = 1.6 V, and at VGS = 4 V, VDS = 1 V the
// linear-region current is KP ((VGS - Vth) VDS - VDS^2 / 2) = 1.9 mA.
TEST(NetlistTemperatures, SicThresholdFollowsKt1AndKt2) {
    for (const char* type : {"nmos", "pmos"}) {
        const bool n = std::string(type) == "nmos";
        const std::string card = std::string(".model m ") + type +
                                 " level=10 kp=1e-3 vto=" + (n ? "2" : "-2") +
                                 " theta=0 rdrift=0 w=1 l=1 kt1=-5e-3 kt2=1e-5 ute=0\n";
        const Real sign = n ? 1.0 : -1.0;
        const Real i_vd =
            drain_current("M1 d g 0 m\n" + card + "{t}", "", sign * 1.0, sign * 4.0, 127.0);
        EXPECT_NEAR(-sign * i_vd, 1e-3 * ((4.0 - 1.6) * 1.0 - 0.5), 1e-9) << type;
    }
}

// At TEMP = TNOM = 60 C the diode uses its specified IS at the applied
// 0.6 V. ngspice-47 gives -11.9288 uA through the source; a 27 C card at
// the same operating temperature gives -1.14463 mA.
TEST(NetlistTemperatures, GlobalTnomAppliesInEitherOrderAndTheCardWins) {
    const std::string card = ".model md D(IS=1e-14 N=1{t})\n";
    const std::string diode = "D1 d 0 md\n";
    for (const auto& deck : {".options tnom=60\n" + card + diode,
                             card + diode + ".option TnOm = 60\n",
                             diode + card + ".options tnom=27\n.options tnom={ref}\n.param ref=60\n",
                             card + diode + ".option tnom=60 tnom=27\n"}) {
        EXPECT_NEAR(drain_current(deck, "", 0.6, 0.0, 60), -11.9288e-6, 2e-10) << deck;
        EXPECT_NEAR(drain_current(deck, " tnom=27", 0.6, 0.0, 60), -1.14463e-3, 2e-8) << deck;
    }
}

TEST(NetlistTemperatures, GlobalTnomReachesLocalModelsAndCardlessElements) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(
        "tnom\n.model md d(tnom=15)\n"
        ".subckt pair a b\n.model md d\nDlocal a 0 md\nDbare b 0\n.ends\n"
        "X1 a b pair\nDglobal c 0 md\nS1 a 0 b tnom=40\nY1 a 0 b\n"
        ".model bridge adc_bridge\n.options tnom=60\n.end\n");
    parsed.circuit->expand_all_subcircuits();
    for (const auto& [name, kelvin] : {
             std::pair{"X1.Dlocal", 333.15}, {"X1.Dbare", 333.15}, {"Dglobal", 288.15}}) {
        const auto diode = std::dynamic_pointer_cast<devices::Diode>(parsed.circuit->get_device(name));
        ASSERT_NE(diode, nullptr) << name;
        EXPECT_DOUBLE_EQ(diode->get_tnom(), kelvin) << name;
    }
    for (const auto& [name, kelvin] : {std::pair{"S1", 313.15}, {"Y1", 333.15}}) {
        const auto dev = parsed.circuit->get_device(name);
        ASSERT_NE(dev, nullptr) << name;
        EXPECT_EQ(dev->get_parameter("tnom"), kelvin) << name;
    }
    ASSERT_NE(parsed.config.find_model("bridge"), nullptr);
    EXPECT_FALSE(parsed.config.find_model("bridge")->params.contains("tnom"));
}

TEST(NetlistTemperatures, TnomLeavesTheOperatingTemperatureIndependent) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(
        ".options tnom=90\nR1 a 0 1k\n* .options tnom=90\n"
        ".options tnom=40 ; tnom=90\n.if (0)\n.options tnom=90\n.endif\n"
        ".options tnom=nonsense\n.end\n");
    EXPECT_EQ(parsed.config.nominal_temperature_celsius, 40);
    EXPECT_DOUBLE_EQ(parsed.config.temperature, 300.15);
    EXPECT_FALSE(parsed.config.temperature_explicitly_set);
    EXPECT_THROW(parser.parse_string("t\n.options tnom=-273.15\n.end\n"), parser::ParseError);
}

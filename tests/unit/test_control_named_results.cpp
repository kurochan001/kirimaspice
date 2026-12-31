// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The commands of a .CONTROL block read the results of noise, tf, pz, sens, sp
// and disto (solvers::named_results), over the scale of setscale. The names and the plots are those of
// ngspice-47 (run 2026-12-27); the values are those of dividers, RC circuits
// and two-ports, computed here.

#include <fmt/format.h>
#include <gtest/gtest.h>

#include <cmath>
#include <complex>
#include <memory>
#include <numbers>
#include <sstream>
#include <string>
#include <vector>

#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#include "kirimaspice/parser/netlist_parser.hpp"

using namespace kirimaspice;

namespace {

using Values = std::vector<Complex>;

// v(b) is half of v(a), and 500 ohms stand behind it
const std::string kDivider = "t\nV1 a 0 DC 1 AC 1\nR1 a b 1k\nR2 b 0 1k\n";
// One pole at -1e4 per second
const std::string kLowPass = "t\nV1 a 0 DC 1 AC 1\nR1 a b 1k\nC1 b 0 100n\n";
const std::string kTwoPort = "t\nV1 a 0 AC 1 portnum 1 z0 50\nV2 b 0 portnum 2 z0 75\nR1 a b 100\nC1 b 0 10p\n";

struct Commands {
    Commands(const std::string& circuit, const std::string& commands) {
        std::ostringstream log;
        const auto before = spdlog::default_logger();
        auto logger = std::make_shared<spdlog::logger>("test", std::make_shared<spdlog::sinks::ostream_sink_st>(log));
        logger->set_pattern("%v");
        logger->set_level(spdlog::level::warn);
        spdlog::set_default_logger(logger);
        try {
            parsed = parser::NetlistParser().parse_string(circuit + ".control\n" + commands + "\n.endc\n.end\n");
        } catch (...) {
            spdlog::set_default_logger(before);
            throw;
        }
        spdlog::set_default_logger(before);
        messages = log.str();
    }

    std::string text() const {
        std::string all = parsed.config.control_sweeps.first_text;
        for (const auto& request : parsed.config.control_sweeps.order) all += request.text;
        return all;
    }

    Real number(const std::string& name) const { return parsed.config.control_block->variables.at(name); }

    parser::NetlistParseResult parsed;
    std::string messages;
};

// The number that the commands give the variable x
Real x_of(const std::string& circuit, const std::string& commands) {
    const Commands run(circuit, commands);
    EXPECT_EQ(run.messages, "") << commands;
    return run.number("x");
}

// 4kTR in V^2/Hz at 27 degrees C
Real thermal(Real ohms) { return 4.0 * 1.380649e-23 * 300.15 * ohms; }

void expect_relative(Real value, Real exact, Real tolerance = 1e-6) { EXPECT_NEAR(value / exact, 1.0, tolerance) << value << " " << exact; }

}  // namespace

// The noise of the divider is that of 500 ohms at every frequency
TEST(ControlNamedResults, Noise) {
    const std::string noise = "noise v(b) V1 lin 3 1k 3k\n";
    const Real density = std::sqrt(thermal(500.0));
    const Real total = density * std::sqrt(2e3);
    expect_relative(x_of(kDivider, noise + "let x = onoise_total"), total);
    expect_relative(x_of(kDivider, noise + "let x = noise2.inoise_total"), 2.0 * total);
    // The densities are a plot of their own, whose names are found from the totals too
    expect_relative(x_of(kDivider, noise + "let x = onoise_spectrum[1]"), density);
    expect_relative(x_of(kDivider, noise + "setplot noise1\nlet x = mean(inoise_spectrum/onoise_spectrum)"), 2.0);
    expect_relative(x_of(kDivider, noise + "let x = noise1.frequency[2]"), 3e3);
    EXPECT_EQ(Commands(kDivider, noise + "echo $curplot\nif onoise_total > 1e-7\necho loud\nend").text(), "noise2\nloud\n");
}

// The squares of the parts of the elements have the sum of the whole
TEST(ControlNamedResults, PartsOfANoise) {
    const std::string noise = "noise v(b) V1 lin 2 1k 2k 1\n";
    const Real total = std::sqrt(thermal(500.0) * 1e3);
    for (const std::string element : {"r1", "r2", "R1", "r1_thermal"}) {
        expect_relative(x_of(kDivider, noise + "let x = onoise_total_" + element), total / std::sqrt(2.0));
        expect_relative(x_of(kDivider, noise + "let x = inoise_total_" + element), total * std::sqrt(2.0));
        expect_relative(x_of(kDivider, noise + "let x = onoise_" + element + "[1]"), std::sqrt(thermal(500.0) / 2.0));
    }
    // They are listed only with the last number of the command, as in ngspice-47
    EXPECT_NE(Commands(kDivider, noise + "display").text().find("onoise_total_r1_thermal"), std::string::npos);
    EXPECT_EQ(Commands(kDivider, "noise v(b) V1 lin 2 1k 2k\ndisplay").text().find("onoise_total_r1"), std::string::npos);
    expect_relative(x_of(kDivider, "noise v(b) V1 lin 2 1k 2k\nlet x = onoise_total_r1"), total / std::sqrt(2.0));
}

// The names of the parts of a diode, a bipolar and a MOS transistor
TEST(ControlNamedResults, NamesOfTheParts) {
    const Commands run("t\nV1 a 0 0.7 AC 1\nR1 a b 1k\nD1 b 0 dm\nQ1 c b 0 qm\nRc vdd c 1k\nM1 d a 0 0 mm W=10u L=1u\nRd vdd d 1k\nVdd vdd 0 3\n"
                       "Rs c o 1k\nRt d o 1k\n.model dm D RS=10 KF=1e-16 AF=1\n.model qm NPN RB=10 RC=1 RE=1 KF=1e-16 AF=1\n"
                       ".model mm NMOS VTO=0.5 KP=1e-4 KF=1e-25 AF=1 RD=10 RS=10\n",
                       "noise v(o) V1 lin 1 1k 1k 1\nsetplot noise1\ndisplay");
    EXPECT_EQ(run.messages, "");
    for (const std::string name : {"d1", "d1_id", "d1_1overf", "d1_rs", "q1", "q1_ic", "q1_ib", "q1_1overf", "q1_rb", "q1_rc", "q1_re",
                                   "m1", "m1_id", "m1_1overf", "m1_rd", "m1_rs", "r1_thermal"}) {
        EXPECT_NE(run.text().find("    onoise_" + name + " "), std::string::npos) << name << run.text();
    }
}

TEST(ControlNamedResults, ElementsOfASubcircuit) {
    const std::string circuit = "t\nV1 a 0 1 AC 1\nX1 a b half\n.subckt half p q\nR1 p q 1k\nR2 q 0 1k\n.ends\n";
    const Real part = std::sqrt(thermal(500.0) * 1e3 / 2.0);
    // The name of this program, and that of ngspice-47
    for (const std::string name : {"x1.r1", "r.x1.r1"}) {
        expect_relative(x_of(circuit, "noise v(b) V1 lin 2 1k 2k\nlet x = onoise_total_" + name), part);
        expect_relative(x_of(circuit, "sens v(b)\nlet x = " + name), -0.25e-3);
        expect_relative(x_of(circuit, "sens v(b)\nop\nlet x = sens1." + name + "*2"), -0.5e-3);
    }
}

TEST(ControlNamedResults, TransferFunction) {
    const std::string tf = "tf v(b) V1\n";
    const Commands run(kDivider, tf + "print all\nprint transfer_function*4 v1#input_impedance/1k\nlet x = output_impedance_at_v(b) + 1\n"
                                      "echo $&transfer_function $&V1#Input_Impedance $&x\nop\nprint tf1.output_impedance_at_v(b)");
    EXPECT_EQ(run.messages, "");
    EXPECT_EQ(run.text(), "transfer_function = 0.5\noutput_impedance_at_v(b) = 500\nv1#input_impedance = 2000\n"
                          "transfer_function*4 = 2\nv1#input_impedance/1k = 2\n0.5 2000 501\ntf1.output_impedance_at_v(b) = 500\n");
    // The output between two nodes, and the current of a source
    EXPECT_EQ(Commands(kDivider, "tf v(a,b) V1\nprint output_impedance_at_v(a,b)").text(), "output_impedance_at_v(a,b) = 500\n");
    EXPECT_EQ(Commands(kDivider, "tf i(V1) V1\nprint transfer_function").text(), "transfer_function = -0.0005\n");
}

// A pole at -1/(RC), and with a resistor in series with C a zero as well
TEST(ControlNamedResults, PolesAndZeros) {
    const std::string pz = "pz a 0 b 0 vol pz\n";
    const Commands run(kLowPass, pz + "let x = -real(pole(1))\nlet p = pole(1)\nprint p mag(pole(1))\nif real(pole(1)) < -5000\necho fast\nend\nprint zero(1)");
    expect_relative(run.number("x"), 1e4);
    EXPECT_EQ(run.text(), "p = -10000,0\nmag(pole(1)) = 10000\nfast\n");
    EXPECT_EQ(run.messages, "print zero(1): zero(1) is not in pz1, which has pole(1); left out\n");
    const std::string lead = "t\nV1 a 0 1 AC 1\nR1 a b 1k\nR2 b c 1k\nC1 c 0 100n\n";
    expect_relative(x_of(lead, pz + "let x = -real(pole(1))"), 5e3);
    expect_relative(x_of(lead, pz + "let x = -real(zero(1))"), 1e4);
}

TEST(ControlNamedResults, Sensitivity) {
    const Commands run(kDivider, "sens v(b)\nprint r1 v1 r1/r2\nlet x = r1*1k");
    EXPECT_EQ(run.messages, "");
    expect_relative(run.number("x"), -0.25);
    EXPECT_NE(run.text().find("v1 = 0.5\n"), std::string::npos) << run.text();
    // Over the frequencies, with v1_acmag for the amplitude: v(b) = 1/(1+jwRC)
    const Complex exact = 1.0 / Complex(1.0, 2.0 * std::numbers::pi * 0.1);
    const std::string sens = "sens v(b) ac lin 2 1k 2k\n";
    EXPECT_NEAR(x_of(kLowPass, sens + "let x = real(v1_acmag)[0]"), exact.real(), 1e-6);
    EXPECT_NEAR(x_of(kLowPass, sens + "let x = imag(v1_acmag[0])"), exact.imag(), 1e-6);
    // dv/dR = -jwC v^2
    const Complex slope = -Complex(0.0, 2.0 * std::numbers::pi * 1e-4) * exact * exact;
    expect_relative(x_of(kLowPass, sens + "let x = mag(r1)[0]"), std::abs(slope), 1e-5);
}

// The parameters of a model stand behind a colon, which joins no names in x>1?a:b
TEST(ControlNamedResults, ParametersOfModels) {
    const std::string circuit = "t\nV1 d 0 2\nV2 g 0 1.5\nM1 e g 0 0 mm W=10u L=1u\nR1 d e 100\n.model mm NMOS LEVEL=1 VTO=0.5 KP=1e-4\n";
    // Id = KP/2 W/L (vgs-VTO)^2 = 0.5 mA, and v(e) = 2 V - 100 ohms * Id
    expect_relative(x_of(circuit, "sens v(e)\nlet x = m1:vto"), 100.0 * 1e-4 * 10.0 * 1.0, 1e-4);
    expect_relative(x_of(circuit, "sens v(e)\nlet x = 2*m1:vto"), 0.2, 1e-4);
    expect_relative(x_of(circuit, "op\nlet y = 1\nlet z = 7\nlet x = y>0?z:0"), 7.0);
}

// R = 100 between the ports and C behind it
TEST(ControlNamedResults, ScatteringParameters) {
    const std::string sp = "sp lin 2 100Meg 200Meg\n";
    const Complex y_c(0.0, 2.0 * std::numbers::pi * 1e8 * 10e-12);
    const Complex y11 = 0.01, y12 = -0.01, y22 = 0.01 + y_c;
    const Real g1 = 1.0 / 50.0, g2 = 1.0 / 75.0;
    const Complex all = (g1 + y11) * (g2 + y22) - y12 * y12;
    const Complex s11 = ((g1 - y11) * (g2 + y22) + y12 * y12) / all;
    const Complex s21 = -2.0 * y12 * std::sqrt(g1 * g2) / all;
    const auto expect_complex = [&](const std::string& name, Complex exact) {
        const Real tolerance = 1e-9 * std::abs(exact);
        EXPECT_NEAR(x_of(kTwoPort, sp + "let x = real(" + name + ")[0]"), exact.real(), tolerance) << name;
        EXPECT_NEAR(x_of(kTwoPort, sp + "let x = imag(" + name + ")[0]"), exact.imag(), tolerance) << name;
    };
    expect_complex("S_1_1", s11);
    expect_complex("s_2_1", s21);
    expect_complex("Y_2_2", y22);
    expect_complex("Z_2_1", 1.0 / y_c);
    expect_complex("Z_1_1", 100.0 + 1.0 / y_c);
    EXPECT_NEAR(x_of(kTwoPort, sp + "let x = vdb(S_2_1)[0]"), 20.0 * std::log10(std::abs(s21)), 1e-9);
    EXPECT_NEAR(x_of(kTwoPort, sp + "let x = db(S_2_1[0])"), 20.0 * std::log10(std::abs(s21)), 1e-9);

    // A resistor alone has no Z, and one to ground no Y
    const std::string series = "t\nV1 a 0 portnum 1 z0 50\nV2 b 0 portnum 2 z0 50\nR1 a b 100\n";
    EXPECT_EQ(Commands(series, sp + "print Y_1_1[0] Z_1_1[0]").text(), "Y_1_1[0] = 0.01,0\n");
}

// Each sp has its own result and its own lines behind it
TEST(ControlNamedResults, EverySweepOfThePorts) {
    const Commands run(kTwoPort, "sp lin 1 1Meg 1Meg\necho one\nsp lin 1 100Meg 100Meg\necho two\nprint sp1.frequency[0] sp2.frequency[0]");
    ASSERT_EQ(run.parsed.config.control_sweeps.order.size(), 2u);
    EXPECT_EQ(run.parsed.config.control_sweeps.order[0].text, "one\n");
    EXPECT_EQ(run.parsed.config.control_sweeps.order[1].text, "two\nsp1.frequency[0] = 1e+06\nsp2.frequency[0] = 1e+08\n");
    EXPECT_EQ(run.messages, "");
}

// The first tone alone gives two products, and both tones three
TEST(ControlNamedResults, ProductsOfADistortion) {
    // i = 1m v + 1m v^2: the second harmonic of 1 V behind it is half of 1 V
    const std::string circuit = "t\nV1 a 0 0 DISTOF1 0.01 DISTOF2 0.01\nB1 0 b I=1m*v(a)+1m*v(a)^2\nR1 b 0 1k\n";
    const std::string text = Commands(circuit, "disto lin 1 1k 1k\nsetplot\ndisto lin 1 1k 1k 0.9\nsetplot").text();
    for (const std::string title : {"disto1\tt (DISTORTION - 2nd harmonic)", "disto2\tt (DISTORTION - 3rd harmonic)",
                                    "disto3\tt (DISTORTION - IM: f1+f2)", "disto4\tt (DISTORTION - IM: f1-f2)",
                                    "disto5\tt (DISTORTION - IM: 2f1-f2)"}) {
        EXPECT_NE(text.find(title), std::string::npos) << title << text;
    }
    expect_relative(x_of(circuit, "disto lin 1 1k 1k\nsetplot disto1\nlet x = vm(b)[0]"), 0.5e-4, 1e-6);
    EXPECT_NEAR(x_of(circuit, "disto lin 1 1k 1k\nlet x = vm(b)[0]"), 0.0, 1e-15);
    expect_relative(x_of(circuit, "disto lin 1 1k 1k 0.9\nlet x = mag(disto1.v(b))[0]"), 1e-4, 1e-6);
}

// A parameter of the same name stands before a result in an expression, as before a node
TEST(ControlNamedResults, AParameterOfTheSameName) {
    const Commands run(kDivider + ".param r1=5\n", "sens v(b)\nprint r1\nlet x = r1\nlet y = sens1.r1");
    EXPECT_EQ(run.text(), "r1 = -0.00025\n");
    EXPECT_EQ(run.number("x"), 5.0);
    expect_relative(run.number("y"), -0.25e-3);
    EXPECT_EQ(run.messages, "r1 is a parameter and a result of sens1: r1 takes the parameter; write sens1.r1 for the result\n");
}

TEST(ControlNamedResults, NamesThatAreNotThere) {
    const auto message = [](const std::string& circuit, const std::string& commands) { return Commands(circuit, commands).messages; };
    EXPECT_EQ(message(kDivider, "noise v(b) V1 lin 2 1k 2k\nprint onoise_r9"), "print onoise_r9: onoise_r9 is not in noise2, which has onoise_total, inoise_total; left out\n");
    EXPECT_EQ(message(kDivider, "tf v(b) V1\nprint v(b)"),
              "print v(b): v(b) is not in tf1, which has transfer_function, output_impedance_at_v(b), v1#input_impedance; left out\n");
    EXPECT_EQ(message(kDivider, "sens v(b)\nprint r3"), "print r3: r3 is not in sens1, which has v1, r1, r2; left out\n");
    EXPECT_EQ(message(kTwoPort, "sp lin 2 1Meg 2Meg\necho $&S_2_1"),
              "$&S_2_1 is a waveform of 2 points: take one of them, let x=S_2_1[0], or its vecmax()\n");
}

// meas sp has the rules of meas ac: a signal alone is its real part
TEST(ControlNamedResults, MeasuresOfAFrequencyRange) {
    // |S21| = 0.5/sqrt(1 + (f/fc)^2) with 25 ohms before C: 3.0103 dB less at fc
    const std::string circuit = "t\nV1 a 0 AC 1 portnum 1 z0 50\nV2 b 0 portnum 2 z0 50\nR1 a b 100\nR2 b 0 50\nC1 b 0 10p\n";
    const Real behind = 1.0 / (1.0 / 150.0 + 2.0 / 50.0);
    const Real fc = 1.0 / (2.0 * std::numbers::pi * behind * 10e-12);
    const Real at_dc = 2.0 * behind / 150.0;
    const auto s21 = [&](Real f) { return at_dc / Complex(1.0, f / fc); };
    const auto measured = [&](const std::string& measure) {
        return x_of(circuit, "sp lin 801 1Meg 1601Meg\nlet g = mag(S_2_1)\nmeas sp low find vm(S_2_1) at=1Meg\nmeas sp m " + measure + "\nlet x = m");
    };
    expect_relative(measured("find vm(S_2_1) at=1Meg"), std::abs(s21(1e6)), 1e-9);
    expect_relative(measured("find S_2_1 at=101Meg"), s21(101e6).real(), 1e-6);
    expect_relative(measured("when vdb(S_2_1)='20*log10(" + fmt::format("{:.6f}", at_dc) + "/sqrt(2))'"), fc, 2e-5);
    expect_relative(measured("max g"), std::abs(s21(1e6)), 1e-9);
    EXPECT_EQ(measured("max_at 2*g"), 1e6);
    expect_relative(measured("param='low*2'"), 2.0 * std::abs(s21(1e6)), 1e-9);

    // The spectrum of 40 points of a sine of 1 V, one period each 10 lines
    const std::string sine = "t\nV1 a 0 SIN(0 1 1k)\nR1 a 0 1k\n";
    const std::string fft = "tran 25u 3.975m\nset specwindow=none\nfft v(a)\n";
    expect_relative(x_of(sine, fft + "meas sp m max vm(a)\nlet x = m"), 1.0, 1e-6);
    expect_relative(x_of(sine, fft + "meas sp m max_at mag(v(a))\nlet x = m"), 1e3, 1e-6);
}

TEST(ControlNamedResults, WhatMeasSpRefuses) {
    const auto message = [](const std::string& commands) { return Commands(kTwoPort, commands).messages; };
    const std::string sp = "sp lin 2 1Meg 2Meg\n";
    EXPECT_EQ(message("op\nmeas sp m max S_2_1"), "meas sp m max S_2_1: there is no sp or fft before it; left out\n");
    EXPECT_EQ(message(sp + "let c = S_2_1*2\nmeas sp m max c"),
              "meas m: c is complex, and a measure takes real numbers: let x=mag(c) or db(c) before it; left out\n");
    EXPECT_NE(message(sp + "meas sp m max S_9_9").find("S_9_9 is not in sp1, which has S_1_1"), std::string::npos);
    // The line of a netlist has no such analysis, and noise none in either program
    EXPECT_NE(message("noise v(b) V1 lin 1 1k 1k\nmeas noise m max onoise_spectrum").find("only .MEASURE TRAN, DC and AC are evaluated"),
              std::string::npos);
}

// -d phase / d omega of 1/(1 + jwRC) is RC/(1 + (wRC)^2), whatever the unit of phases
TEST(ControlNamedResults, GroupDelay) {
    const auto exact = [](Real f) {
        const Real x = 2.0 * std::numbers::pi * f * 1e-4;
        return 1e-4 / (1.0 + x * x);
    };
    const std::string ac = "ac lin 991 100 10k\n";
    expect_relative(x_of(kLowPass, ac + "let x = group_delay(v(b))[90]"), exact(1e3), 1e-4);
    expect_relative(x_of(kLowPass, ac + "set units=degrees\nlet x = group_delay(v(b))[90]"), exact(1e3), 1e-4);
    // Behind an inverter the phase jumps by 2 pi on its way, which is no delay
    expect_relative(x_of(kLowPass, ac + "let x = vecmin(group_delay(-v(b)^3))"), 3.0 * exact(1e4), 1e-3);
    // The values of ngspice-47 (run 2026-12-27)
    expect_relative(x_of(kLowPass, "ac dec 5 100 1Meg\nlet x = group_delay(v(b))[3]"), 9.382113e-05);
    expect_relative(x_of(kLowPass, "ac dec 5 100 1Meg\nlet x = group_delay(v(b))[20]"), 2.931305e-11);
    EXPECT_EQ(Commands(kLowPass, "op\nprint group_delay(v(b))").messages,
              "print group_delay(v(b)): group_delay() takes a complex signal over the frequency, as v(b) of ac, and not v(b); left out\n");
}

// setscale: a signal stands in place of the swept values, the times or the frequencies,
// in every command that reads them
TEST(ControlNamedResults, SetScale) {
    const std::string dc = "dc V1 0 4 1\nlet q = 2*v(b)\nsetscale v(b)\n";  // v(b) = 0, 0.5, ... 2
    expect_relative(x_of(kDivider, dc + "let x = deriv(q)[2]"), 2.0);
    expect_relative(x_of(kDivider, dc + "let x = integ(q)[4]"), 4.0);
    expect_relative(x_of(kDivider, dc + "let x = length(v(a)[[0.4,1.1]])"), 2.0);
    expect_relative(x_of(kDivider, dc + "setscale v-sweep\nlet x = deriv(q)[2]"), 1.0);
    // meas reads it, a rising one and a falling one, and measures from before stay
    expect_relative(x_of(kDivider, dc + "meas dc m when v(a)=2.5\nlet x = m"), 1.25);
    expect_relative(x_of(kDivider, dc + "meas dc m find v(a) at=0.75\nlet x = m"), 1.5);
    expect_relative(x_of(kDivider, "dc V1 0 4 1\nlet n = 1-v(b)\nsetscale n\nmeas dc m find v(a) at=0.25\nlet x = m"), 1.5);
    expect_relative(x_of(kDivider, "dc V1 0 4 1\nmeas dc m0 max v(a)\nsetscale v(b)\nmeas dc m1 when v(a)=3\n"
                                   "meas dc m param='m0+m1'\nlet x = m"), 5.5);
    // Each is over the scale at its command, and one may name those over another
    expect_relative(x_of(kDivider, dc + "meas dc m1 when v(a)=3\nsetscale v-sweep\nmeas dc m2 when v(a)=3\nlet x = m2+m1"), 4.5);
    expect_relative(x_of(kDivider, dc + "meas dc m1 when v(a)=3\nsetscale v-sweep\nmeas dc m param='2*m1'\nlet x = m"), 3.0);
    // Results with names of their own, and the variables of a plot of setplot new
    expect_relative(x_of(kTwoPort, "sp dec 1 1k 100k\nlet lf = log10(frequency)\nsetscale lf\nmeas sp m find lf at=4.5\nlet x = m"), 4.5);
    expect_relative(x_of(kDivider, "setplot new\nlet a = 2*vector(4)\nlet y = a^2\nsetscale a\nlet x = deriv(y)[2]"), 8.0);

    EXPECT_EQ(Commands(kDivider, "dc V1 0 2 1\nsetscale v(b)\nprint v(a)\nsetscale\nsetscale v-sweep\nsetscale").text(),
              "\n=== DC transfer characteristic ===\nv(b)\tv(a)\n0\t0\n0.5\t1\n1\t2\nThe scale of dc1 is v(b)\nThe scale of dc1 is v-sweep\n");
    EXPECT_EQ(Commands(kLowPass, "setscale v(b)\nac lin 3 1 3\nsetscale v(b)\nsetscale 3\nsetscale nosuch\nlet w = 2*v(b)[0,1]\nsetscale w").messages,
              "setscale v(b): there is no plot before it; left out\n"
              "setscale v(b): v(b) is complex, and a scale has real numbers: let x=mag(v(b)) before it; left out\n"
              "setscale 3: 3 is one number; left out\n"
              "setscale nosuch: Expression parse error: nosuch: ERR239 - Undefined symbol: 'nosuch'; left out\n"
              "setscale w: w is complex, and a scale has real numbers: let x=mag(w) before it; left out\n");
    EXPECT_EQ(Commands(kDivider, "dc V1 0 4 1\nlet w = v(b)[0,1]\nsetscale w").messages, "setscale w: w has 2 points, and dc1 has 5; left out\n");
}

TEST(ControlNamedResults, SetType) {
    EXPECT_EQ(Commands(kDivider, "dc V1 0 2 1\nlet p = v(a)*i(V1)\nsettype POWER p\nsettype current v(b) v(a)\nsetscale v(b)\ndisplay").text(),
              "Here are the vectors currently active:\nTitle: t\nName: dc1 (DC transfer characteristic)\n"
              "    v-sweep             : voltage, real, 3 long\n"
              "    v(a)                : current, real, 3 long\n"
              "    v(b)                : current, real, 3 long [default scale]\n"
              "    i(V1)               : current, real, 3 long\n"
              "    p                   : power, real, 3 long\n");
    const auto messages = Commands(kDivider, "settype power v(a)\nop\nsettype power\nsettype foo v(a)").messages;
    EXPECT_NE(messages.find("settype power v(a): there is no plot before it; left out\n"), std::string::npos) << messages;
    EXPECT_NE(messages.find("settype power: settype takes a quantity and signals, as in settype power p; left out\n"), std::string::npos);
    EXPECT_NE(messages.find("settype foo v(a): no quantity foo: there are admittance, capacitance, "), std::string::npos);
}

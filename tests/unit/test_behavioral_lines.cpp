// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/unit/test_behavioral_lines.cpp
// The text of the lines that hold an expression of the solution, before
// anything is compiled (circuit::behavioral_line).
#include "kirimaspice/circuit/behavioral_lines.hpp"
#include "kirimaspice/util/string_utils.hpp"

#include <gtest/gtest.h>

#include <string>
#include <utility>
#include <vector>

namespace {

using Pairs = std::vector<std::pair<std::string, std::string>>;

TEST(BehavioralLines, TakeOneForm) {
    // A line that is not given by an expression of the solution, or is not
    // complete, stays as it is
    const Pairs pairs = {
        {"B1 x 0 V=V(a) + 1", "B1 x 0 V={V(a) + 1}"},
        {"B1 x 0 V = {k}*V(a)+{k*2}", "B1 x 0 V={(k)*V(a)+(k*2)}"},
        {"B1 x 0 I={V(a)*2} m=2 tc1 = 0.01", "B1 x 0 m=2 tc1=0.01 I={V(a)*2}"},
        {"B1 x 0 tc1=1 v=V(a)", "B1 x 0 tc1=1 V={V(a)}"},
        {"B1 x 0 V=V(a) m={k*2}", "B1 x 0 m={k*2} V={V(a)}"},
        {"B1 x 0", "B1 x 0"},
        {"B1 x 0 5", "B1 x 0 5"},
        {"B1 x 0 V=V(a)>=0.7", "B1 x 0 V={V(a)>=0.7}"},
        {"B1 x 0 V=V(a)==m", "B1 x 0 V={V(a)==m}"},
        {"E1 x 0 a 0 2", "E1 x 0 a 0 2"},
        {"E1 (x,0) (a,0) 2", "E1 x 0 a 0 2"},
        {"G1 x 0 (a , b) 2m m=2", "G1 x 0 a b 2m m=2"},
        {"E1 (x 0) a 0 2", "E1 x 0 a 0 2"},
        {"E1 (x,0) VALUE={V(a)}", "E1 x 0 V={V(a)}"},
        {"E1 x 0 POLY(1) (a,0) 0 2", "E1 x 0 POLY(1) (a,0) 0 2"},
        {"E1 (x,0) POLY(1) (a,0) 0 2", "E1 x 0 POLY(1) (a,0) 0 2"},
        {"E1 x 0 VALUE={V(a)*k}", "E1 x 0 V={V(a)*k}"},
        {"E1 x 0 VALUE = { V(a)*V(c) }", "E1 x 0 V={V(a)*V(c)}"},
        {"E1 x 0 value {V(a)}", "E1 x 0 V={V(a)}"},
        {"E1 x 0 vol={V(a)*2+1}", "E1 x 0 V={V(a)*2+1}"},
        {"e1 x 0 value 0 2", "e1 x 0 value 0 2"},
        {"G1 0 x cur={V(a)*1m} m=2", "G1 0 x m=2 I={V(a)*1m}"},
        {"E1 x 0 cur={V(a)*1m}", "E1 x 0 cur={V(a)*1m}"},
        {"E1 x 0 TABLE {V(a)} = (0,0) (0.5,1) (1,5)", "E1 x 0 V={table(V(a), 0, 0, 0.5, 1, 1, 5)}"},
        {"E1 x 0 TABLE={V(a)}=(0,0)(-5mV,{k})", "E1 x 0 V={table(V(a), 0, 0, -5mV, (k))}"},
        {"G1 0 x a 0 TABLE = (0,0,0.5,1m) m=2", "G1 0 x m=2 I={table(V(a,0), 0, 0, 0.5, 1m)}"},
        {"E1 x 0 table 0 2", "E1 x 0 table 0 2"},
        {"E1 x 0 LAPLACE {V(a)*S} {1/(1+s*1u)}", "E1 x 0 V={laplace(V(a)*S, 1/(1+laplace_s*1u))}"},
        {"G1 0 x laplace {V(a)} = {k/(S+{k})} m=2", "G1 0 x m=2 I={laplace(V(a), k/(laplace_s+(k)))}"},
        {"B1 x 0 V=s+laplace(laplace(V(s),s),1/s)", "B1 x 0 V={s+laplace(laplace(V(s),laplace_s),1/laplace_s)}"},
        {"E1 x 0 LAPLACE {V(a)}", "E1 x 0 LAPLACE {V(a)}"},
        {"E1 x 0 FREQ {V(a)*2} = (0,0,0) (5kHz -3, -45)", "E1 x 0 V={frequency__table((V(a)*2), 0, 0, 0, 0, 0, 5kHz, -3, -45)}"},
        {"G1 0 x freq {V(a)}= rad mag(0,{k},0) m=2 delay = {td}", "G1 0 x m=2 I={frequency__table((V(a)), 3, (td), 0, (k), 0)}"},
        {"E1 x 0 FREQ {V(a)} R_I 0 1 0 DELAY=1n", "E1 x 0 V={frequency__table((V(a)), 4, 1n, 0, 1, 0)}"},
        {"E1 x 0 FREQ {V(a)} (0,0,0) (1,2)", "E1 x 0 FREQ {V(a)} (0,0,0) (1,2)"},
        {"E1 x 0 freq 0 2", "E1 x 0 freq 0 2"},
        {"E1 x 0 laplace 0 2", "E1 x 0 laplace 0 2"},
        {"E1 x 0 TABLE {V(a)} = (0,0) (1)", "E1 x 0 TABLE {V(a)} = (0,0) (1)"},
        {"R1 a x 1k", "R1 a x 1k"},
        {"R1 a x {k*1k}", "R1 a x {k*1k}"},
        {"R1 a x R={1k*(1+V(c))} tc1=1m", "R1 a x tc1=1m R={1k*(1+V(c))}"},
        {"R1 a x {1k*V(c)}", "R1 a x R={1k*V(c)}"},
        {"R1 a x R=V(c)*1k", "R1 a x R={V(c)*1k}"},
        {"R1 a x r={timer*2}", "R1 a x r={timer*2}"},
        {"R1 a x r={div(2)}", "R1 a x r={div(2)}"},
        {"R1 a b rmod R={V(a)}", "R1 a b rmod R={V(a)}"},
        {"R1 a x 1k tc1={k}", "R1 a x 1k tc1={k}"},
        {"C1 x 0 C={1n*V(c)} m=2", "C1 x 0 m=2 C={1n*V(c)}"},
        {"C1 x 0 q = {1n*V(x)}", "C1 x 0 Q={1n*V(x)}"},
        {"C1 x 0 1n ic=2", "C1 x 0 1n ic=2"},
        {"C1 x 0 c={cv}", "C1 x 0 c={cv}"},
        {"L1 a x {i(Vm) < (It) ? 1 : 2}", "L1 a x L={i(Vm) < (It) ? 1 : 2}"},
        {"D1 a 0 dd", "D1 a 0 dd"},
        {"* B1 x 0 V={k}*2", "* B1 x 0 V={k}*2"},
        {"", ""},
        {"R1 a x R={V(c)*1k", "R1 a x R={V(c)*1k"},
        {"R1 a x tc1=0.1 R={V(c)}", "R1 a x tc1=0.1 R={V(c)}"},
    };
    for (const auto& [written, expected] : pairs) {
        const std::string line = kirimaspice::circuit::behavioral_line(written);
        EXPECT_EQ(line, expected) << written;
        EXPECT_EQ(kirimaspice::circuit::behavioral_line(line), expected) << written;
    }
}

// A call of a function that reads the solution is written out, its arguments
// too; the others stay calls, which are compiled. A name in V() is a node,
// not the argument n, as in ngspice-47 (run 2026-12-24).
TEST(BehavioralLines, WriteOutTheFunctionsThatReadTheSolution) {
    const std::string functions = "t\n.func plain(x) {x*k}\n.func at(n) {V(n)*{n}}\n.func rate(x) {ddt(plain(x))}\n"
                                  ".func both(x,y) {rate(x)+AT(y)}\n.func now() {time}\n"
                                  ".func loop(x) {loop(x)+V(a)}\n.func odd(x) {odd(x)}\n";
    const std::vector<std::pair<std::string, std::string>> lines = {
        {"B1 a 0 I=plain(V(a))", "B1 a 0 I={plain(V(a))}"},
        {"B1 a 0 I=at(2)", "B1 a 0 I={(V(n)*((2)))}"},
        {"B1 a 0 I={Both(V(a,b), 1+k)}", "B1 a 0 I={((ddt(plain(((V(a,b))))))+(V(n)*(((1+k)))))}"},
        {"B1 a 0 V=now()", "B1 a 0 V={(time)}"},
        {"R1 a 0 {plain(2)}", "R1 a 0 {plain(2)}"},
        {"R1 a 0 {at(1)}", "R1 a 0 R={(V(n)*((1)))}"},
        {"B1 a 0 I=at(1,2)+odd(3)", "B1 a 0 I={at(1,2)+odd(3)}"},
    };
    for (const auto& [line, form] : lines) {
        EXPECT_EQ(kirimaspice::circuit::behavioral_lines(functions + line + "\n"), functions + form + "\n");
    }
    try {
        (void)kirimaspice::circuit::behavioral_lines(functions + "R1 a 0 1\nB1 a 0 I=2*loop(1)\n");
        ADD_FAILURE() << "no error";
    } catch (const kirimaspice::circuit::LineError& e) {
        EXPECT_EQ(e.line, 10U);
        EXPECT_NE(std::string(e.what()).find("loop calls itself"), std::string::npos) << e.what();
    }
}

// Each call of an integral or a delay has a history of its own too, but a
// function of the netlist that has the name of one is an ordinary function
TEST(BehavioralLines, WriteOutTheFunctionsOverTheTime) {
    const std::string own = "t\n.func sum(x) {sdt(x)}\n.func late(x) {2*AbsDelay(x,1n)}\n";
    EXPECT_EQ(kirimaspice::circuit::behavioral_lines(own + "B1 a 0 V=sum(2)+late(3)\n"),
              own + "B1 a 0 V={(sdt((2)))+(2*AbsDelay((3),1n))}\n");
    const std::string same_name = "t\n.func delay(x) {2*x}\n.func late(x) {delay(x)}\n";
    EXPECT_EQ(kirimaspice::circuit::behavioral_lines(same_name + "B1 a 0 V=late(3)\n"),
              same_name + "B1 a 0 V={late(3)}\n");
}

TEST(BehavioralLines, KeepTheNumberOfEveryLine) {
    const std::string netlist = "B1 x 0 V=1*2\n.control\nR1 a b {V(a)}\n.endc\n* B1 x 0 V={k}*2\n\nB1 x 0 V=V(a)\n";
    EXPECT_EQ(kirimaspice::circuit::behavioral_lines(netlist),
              "B1 x 0 V=1*2\n.control\nR1 a b {V(a)}\n.endc\n* B1 x 0 V={k}*2\n\nB1 x 0 V={V(a)}\n");
}

TEST(BehavioralLines, FormOfALine) {
    using kirimaspice::circuit::behavioral_form;
    const auto form = [](const std::string& line, char letter) {
        const auto found = behavioral_form(kirimaspice::util::split_netlist_line(line), letter);
        return found ? std::string(1, found->kind) + found->expression : std::string();
    };
    EXPECT_EQ(form("X1.B1 x 0 m=2 V={V(a) + 1}", 'B'), "VV(a) + 1");
    EXPECT_EQ(form("X1.C1 x 0 Q={1n}", 'C'), "Q1n");
    EXPECT_EQ(form("R1 x 0 R={2*TIME}", 'R'), "R2*TIME");
    EXPECT_EQ(form("R1 x 0 R={2*timer}", 'R'), "");
    EXPECT_EQ(form("D1 x 0 I={V(a)}", 'D'), "");
    EXPECT_EQ(form("B1 x 0", 'B'), "");
}

}  // namespace

// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The language of a .CONTROL block: the variables of set (src/parser/control_words.cpp),
// the commands that change the order of the others, and altermod
// (src/parser/model_alterations.cpp). The rules are those of
// ngspice-47 (run 2026-12-27); where kirimaspice differs, the test says so.

#include <gtest/gtest.h>

#include <string>

#include "control_commands.hpp"

using kirimaspice::test::Commands;
using kirimaspice::test::printed;

// ---- set

TEST(ControlWords, NumbersTextAndLists) {
    EXPECT_EQ(printed("set x = 5\necho $x x$x {$x}a\nset l\necho $l"), "5 x5 5a\nTRUE\n");
    EXPECT_EQ(printed("set v = ( 1k 2k 5k )\necho $v / $#v\nset w = (a \"b c\")\necho $w[2] $#w"), "1000 2000 5000 / 3\nb c 2\n");
    EXPECT_EQ(printed("set a = 5 b = 6 c\necho $a $b $c"), "5 6 TRUE\n");
    EXPECT_EQ(printed("set Case = 3\necho $case $CASE"), "3 3\n");
    // A number with a scale factor and a unit has its value; 1k5 and the name of a model are text
    EXPECT_EQ(printed("set b = 2k c = 1.5u d = 5V e = -.5 f = 1k5 g = 2N2222 h = nan\necho $b $c $d $e $f $g $h"),
              "2000 1.5e-06 5 -0.5 1k5 2N2222 nan\n");
}

// Six digits in echo, as in ngspice-47, which has no more of them anywhere
TEST(ControlWords, AllDigitsInCalculations) {
    EXPECT_EQ(printed("set p = 3.14159265358979\necho $p\nlet d = ($p-3.14159265)*1e9\nprint d"), "3.14159\nd = 3.58979\n");
}

TEST(ControlWords, WordsOfAList) {
    const std::string list = "set v = ( a b c d )\nset n = 2\nlet m = 3\n";
    EXPECT_EQ(printed(list + "echo $v[2] $v[2-3] $v[3-] $v[-2] $v[$n] $v[$&m]"), "b b c c d a b b c\n");
    EXPECT_EQ(printed(list + "echo $v[4-9]"), "d\n");
    const Commands outside(list + "echo $v[5]e\necho $v[0]e\necho $v[x]e");
    EXPECT_EQ(outside.text, "e\ne\ne\n");
    EXPECT_EQ(outside.messages, "$v[5]: the list has 4 words, from 1 on\n$v[0]: the list has 4 words, from 1 on\n"
                                "$v[x]: the words of a list have the numbers 2, 2-3, 2- or -3\n");
    // Behind one word the brackets are those of a waveform
    EXPECT_EQ(printed("dc V1 0 4 1\nforeach s v(a) v(b)\nprint $s[2]\nend"), "v(a)[2] = 2\nv(b)[2] = 1\n");
}

TEST(ControlWords, WhatIsSet) {
    EXPECT_EQ(printed("echo $?x\nset x = 0\necho $?x\nif $?x\necho set\nend\nunset x\necho $?x\nunset x"), "0\n1\nset\n0\n");
    const Commands unknown("echo a$x b\nlet y = $x");
    EXPECT_EQ(unknown.text, "a b\n");
    EXPECT_EQ(unknown.messages, "No such control variable: $x\nNo such control variable: $x\n");
}

TEST(ControlWords, InTheCommands) {
    // Each word of a list is a word of foreach and an argument of print
    EXPECT_EQ(printed("set v = ( 1k 3k )\nforeach r $v 7k\nalter R1 = $r\nop\nlet y = v(b)\necho $r $&y\nend"),
              "1000 0.5\n3000 0.25\n7k 0.125\n");
    EXPECT_EQ(printed("dc V1 0 2 1\nset s = ( v(a)[2] v(b)[2] )\nprint $s"), "v(a)[2] = 2\nv(b)[2] = 1\n");
    EXPECT_EQ(printed("set v = ( 1 2 )\nset w = ( $v 3 )\necho $#w $w[3]"), "3 3\n");
    // As the values of an analysis and in the name of a variable
    EXPECT_EQ(printed("set stop = 4\ndc V1 0 $stop 1\nset k = 2\nlet p{$k} = v(b)[$k]\nprint p2 length(v(b))"), "p2 = 1\nlength(v(b)) = 5\n");
}

TEST(ControlWords, Plots) {
    EXPECT_EQ(printed("echo $curplot $plots"), "const const\n");
    EXPECT_EQ(printed("op\nset first = $curplot\nalter R1 = 3k\nop\necho $curplot, $curplotname, $curplottitle, $plots\nlet d = {$first}.v(b)-v(b)\nprint d"),
              "op2, Operating Point, t, const op1 op2\nd = 0.25\n");
    EXPECT_EQ(printed("dc V1 0 1 1\necho $curplotname\nac lin 1 1k 1k\necho $curplotname\ntran 1u 2u\necho $curplotname\nlinearize\necho $curplotname"),
              "DC transfer characteristic\nAC Analysis\nTransient Analysis\nTransient Analysis (linearized)\n");
    // set curplot is setplot
    EXPECT_EQ(printed("op\nset first = $curplot\nalter R1 = 3k\nop\nset curplot = $first\nlet y = v(b)\necho $&y\nsetplot op2\nlet z = v(b)\necho $&z"),
              "0.5\n0.25\n");
    EXPECT_EQ(printed("op\nset curplotname = x"), "[messages] set curplotname = x: curplotname can only be read; left out\n");
}

// Those of the options too
TEST(ControlWords, Options) {
    EXPECT_EQ(printed("set temp = 50 wr_singlescale\noption gmin = 1p\necho $temp $wr_singlescale $gmin $?batchmode"), "50 TRUE 1e-12 1\n");
}

// ---- continue, goto and label

TEST(ControlFlow, Continue) {
    EXPECT_EQ(printed("foreach x 1 2 3\nif $x = 2\ncontinue\nend\necho $x\nend"), "1\n3\n");
    EXPECT_EQ(printed("let k = 0\nrepeat 3\nlet k = k+1\nif k = 2\ncontinue\nend\necho $&k\nend"), "1\n3\n");
    // The test comes first, also at the end of dowhile
    EXPECT_EQ(printed("let k = 0\nwhile k < 3\nlet k = k+1\nif k = 2\ncontinue\nend\necho $&k\nend"), "1\n3\n");
    EXPECT_EQ(printed("let k = 0\ndowhile k < 2\nlet k = k+1\nif k = 2\ncontinue\nend\necho $&k\nend\necho end"), "1\nend\n");
}

TEST(ControlFlow, ContinueAnOuterLoop) {
    const std::string loops = "foreach x 1 2\nforeach y 1 2 3\nif $y = 2\ncontinue {}\nend\necho $x $y\nend\necho a $x\nend\necho end";
    const auto with = [&](const std::string& levels) { return std::string(loops).replace(loops.find("{}"), 2, levels); };
    EXPECT_EQ(printed(with("2")), "1 1\n2 1\nend\n");
    // The innermost loop. Here ngspice-47 goes on with the outer one, as after
    // continue 2, when the command stands in an if of an inner loop; without the
    // if, and with break, it takes the innermost
    EXPECT_EQ(printed(with("")), "1 1\n1 3\na 1\n2 1\n2 3\na 2\nend\n");
    EXPECT_EQ(printed(with("3")), "1 1\nend\n[messages] CONTINUE requests 3 levels at loop depth 2\n");
    EXPECT_EQ(printed("foreach x 1 2\ncontinue 0\necho $x\nend"),
              "1\n2\n[messages] CONTINUE with zero levels has no effect\nCONTINUE with zero levels has no effect\n");
    EXPECT_EQ(printed("continue\necho end"), "end\n[messages] CONTINUE requests 1 levels at loop depth 0\n");
}

TEST(ControlFlow, Goto) {
    EXPECT_EQ(printed("goto Behind\necho no\nlabel behind\necho end"), "end\n");
    EXPECT_EQ(printed("let k = 0\nlabel again\nlet k = k+1\necho $&k\nif k < 3\ngoto again\nend\necho end"), "1\n2\n3\nend\n");
    EXPECT_EQ(printed("set where = there\ngoto $where\necho no\nlabel there"), "");
    // Out of the loops, to a label behind or before them
    EXPECT_EQ(printed("foreach x 1 2\nrepeat 2\necho $x\ngoto out\nend\nend\necho no\nlabel out\necho end"), "1\nend\n");
    EXPECT_EQ(printed("let k = 0\nlabel again\nlet k = k+1\nforeach x 1 2\nif k = 1\ngoto again\nend\necho $&k $x\nend"), "2 1\n2 2\n");
    // To the innermost label with the name
    EXPECT_EQ(printed("foreach x 1 2\ngoto on\necho no\nlabel on\necho $x\nend\nlabel on\necho end"), "1\n2\nend\n");
}

TEST(ControlFlow, GotoWithoutItsLabel) {
    EXPECT_EQ(printed("goto nowhere\necho end"), "end\n[messages] goto nowhere: there is no label nowhere outside of the blocks\n");
    // Not into a block, and not into the other branch of an if
    EXPECT_EQ(printed("goto in\nif 1\nlabel in\necho in\nend"), "in\n[messages] goto in: there is no label in outside of the blocks\n");
    EXPECT_EQ(printed("if 1\ngoto in\necho no\nelse\nlabel in\necho no\nend\necho end"),
              "end\n[messages] goto in: there is no label in in the blocks around it, which end here\n");
    EXPECT_EQ(printed("foreach x 1 2\nif 1\ngoto nowhere\nend\necho no\nend\necho end"),
              "end\n[messages] goto nowhere: there is no label nowhere in the blocks around it, which end here\n");
    EXPECT_EQ(printed("goto\nlabel\necho end"), "end\n[messages] goto: goto takes the name of one label\nlabel: a label needs a name\n");
}

// ngspice-47 goes on for ever
TEST(ControlFlow, EndlessGoto) {
    EXPECT_EQ(printed("let k = 0\nlabel a\nlet k = k+1\ngoto a\necho $&k"), "10001\n[messages] goto a exceeded maximum iterations (10000)\n");
}

// ---- altermod

namespace {

// R2, a square of the sheet resistance of its card, is 1 kOhm: v(b) is 1/2, and
// R2 / (1k + R2) after altermod
const std::string kSheet = "t\nV1 a 0 1\nR1 a b 1k\nR2 b 0 rm w=1u l=1u\n.model rm r(rsh=1k)\n";
const std::string kPrintB = "\nop\nlet y = v(b)\necho $&y\n";

// The lower resistors of X1, 1k and 3k, and those of X1 in XT; the card of `inner`
// has an expression, and that of `outer` a number
const std::string kNested =
    "t\nV1 a 0 1\nX1 a b inner\nX2 a c inner sheet=3k\nXT a d e outer\n"
    ".subckt inner in out sheet=1k\nR1 in out 1k\nR2 out 0 rl w=1u l=1u\n.model rl r(rsh={sheet})\n.ends\n"
    ".subckt outer in out mid\nXi in mid inner sheet=1k\nR1 in out 1k\nR2 out 0 rl w=1u l=1u\n.model rl r(rsh=1k)\n.ends\n";
const std::string kPrintNested = "\nop\nlet p = v(b)\nlet q = v(c)\nlet r = v(d)\nlet s = v(e)\necho $&p $&q $&r $&s\n";

}  // namespace

TEST(ControlModels, Forms) {
    EXPECT_EQ(printed(kPrintB + "altermod rm rsh = 3k" + kPrintB + "altermod @RM[Rsh]=7k" + kPrintB + "altermod rm rsh 4k" + kPrintB, kSheet),
              "0.5\n0.75\n0.875\n0.8\n");
    EXPECT_EQ(printed("let k = 3\nset m = rm\naltermod $m rsh = k*1000 + {0}" + kPrintB + "altermod rm rsh=$&k" + kPrintB, kSheet), "0.75\n0.00299103\n");
    // Up to the next reset, also behind an alter and an option, which stay too
    EXPECT_EQ(printed("alter R1 = 2k\naltermod rm rsh=2k\noption gmin=1e-13" + kPrintB + "altermod rm rsh=6k" + kPrintB + "reset" + kPrintB, kSheet),
              "0.5\n0.75\n0.5\n");
}

// ngspice-47 changes the first one and drops the others without a message
TEST(ControlModels, SeveralParameters) {
    EXPECT_EQ(printed("altermod rm rsh=3k tc1 = 1/100 tc2=0\noption temp=127" + kPrintB, kSheet), "0.857143\n");
}

TEST(ControlModels, CardsOfSubcircuits) {
    EXPECT_EQ(printed(kPrintNested, kNested), "0.5 0.75 0.5 0.5\n");
    EXPECT_EQ(printed("altermod x1:rl rsh=3k" + kPrintNested, kNested), "0.75 0.75 0.5 0.5\n");
    EXPECT_EQ(printed("altermod xt.xi:rl rsh=7k" + kPrintNested + "altermod @xt:rl[rsh]=4k" + kPrintNested, kNested),
              "0.5 0.75 0.5 0.875\n0.5 0.75 0.8 0.875\n");
}

// The program reads the netlist again for the values of a parameter and for a temperature
TEST(ControlModels, InTheReadingsOfAnAnalysis) {
    const std::string circuit = kSheet + ".param k=1\nR3 b 0 {k*3k}\n";
    EXPECT_EQ(printed("altermod rm rsh=3k\ndc param k 1 2 1\nlet y = v(b)[0]\nlet z = v(b)[1]\necho $&y $&z", circuit), "0.6 0.666667\n");
}

// vto and vth0 name one parameter: the new value counts, whichever the card has
TEST(ControlModels, NamesOfOneParameter) {
    const std::string circuit = "t\nVd d 0 5\nVg g 0 2\nM1 d g 0 0 nm w=1u l=1u\n.model nm nmos(level=3 vto=1 kp=2m)\n";
    const std::string print = "\nop\nlet y = -i(Vd)*1000\necho $&y\n";
    EXPECT_EQ(printed("altermod nm vto=0" + print, circuit), printed("altermod nm vth0=0" + print, circuit));
    EXPECT_NE(printed("altermod nm vto=0" + print, circuit), printed(print, circuit));
    const std::string diode = "t\nI1 0 a 1m\nD1 a 0 dm\n.model dm d(js=1f)\n";
    const std::string print_diode = "\nop\nlet y = v(a)\necho $&y\n";
    EXPECT_EQ(printed("altermod dm is=1p" + print_diode, diode), printed("altermod dm js=1p" + print_diode, diode));
    EXPECT_NE(printed("altermod dm is=1p" + print_diode, diode), printed(print_diode, diode));
}

TEST(ControlModels, WhatIsRefused) {
    const auto message = [](const std::string& command, const std::string& circuit = kSheet) {
        const Commands run(command + kPrintB, circuit);
        EXPECT_EQ(run.text, "0.5\n") << command;
        return run.messages;
    };
    EXPECT_EQ(message("altermod no rsh=2"), "altermod no rsh=2: the netlist has no .MODEL no; that of a subcircuit is named with its instance, x1:no\n");
    EXPECT_EQ(message("altermod rl rsh=2", kNested),
              "altermod rl rsh=2: the netlist has no .MODEL rl; that of a subcircuit is named with its instance, x1:rl\n");
    EXPECT_EQ(message("altermod x9:rl rsh=2", kNested), "altermod x9:rl rsh=2: the netlist has no .MODEL x9:rl\n");
    EXPECT_EQ(message("altermod rm level=2"), "altermod rm level=2: level cannot be altered: it selects the equations\n");
    EXPECT_EQ(message("altermod rm rsh"), "altermod rm rsh: expected altermod <model> <parameter>=<value> ...\n");
    EXPECT_EQ(message("altermod rm rm2 file = x.txt"), "altermod rm rm2 file = x.txt: the cards of another file are not read by it\n");
    EXPECT_EQ(message("altermod rm rsh=1/0"), "altermod rm rsh=1/0: rsh is inf\n");
    // The device tells what it does not use, as of the card
    EXPECT_EQ(message("altermod rm foo=1"), "altermod rm foo=1: Resistor model RM: foo is not used\n");
}

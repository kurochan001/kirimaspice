// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The language of a .CONTROL block: the variables of set (src/parser/control_words.cpp),
// the commands that change the order of the others, the functions of define and
// the numbers of compose and sgauss() (src/parser/control_functions.cpp), and altermod
// (src/parser/model_alterations.cpp). The rules are those of
// ngspice-47 (run 2026-12-27); where kirimaspice differs, the test says so.

#include <gtest/gtest.h>

#include <cmath>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "control_commands.hpp"

using kirimaspice::test::Commands;
using kirimaspice::test::kDivider;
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
    EXPECT_EQ(printed("op\nset plots = x"), "[messages] set plots = x: plots can only be read; left out\n");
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

// ---- define, random numbers, the unit of angles and constants

TEST(ControlFunctions, Define) {
    EXPECT_EQ(printed("define f(a,b) a+2*b\nprint f(1,2) f(1+1,3)*2\nlet y = f(2,f(1,1))\necho $&y"), "f(1,2) = 5\nf(1+1,3)*2 = 16\n8\n");
    // Its arguments are whole operands, and so is its value
    EXPECT_EQ(printed("define s(x) x^2\ndefine d(x) x-1\nprint s(1+2) 2*d(3)"), "s(1+2) = 9\n2*d(3) = 4\n");
    // One for each number of arguments; a function in the text is that of the moment
    EXPECT_EQ(printed("define f(a) a*2\ndefine f(a b) a+b\ndefine g(x) f(x)+1\ndefine F(a) a*100\nprint f(3) f(3,4) g(3)"),
              "f(3) = 300\nf(3,4) = 7\ng(3) = 7\n");
    // In place of min and max, of the functions of the netlist, but not of those of the program
    EXPECT_EQ(printed("define max(a,b) a+b\ndefine twice(x) x*20\nprint max(1,2) twice(1)", kDivider + ".func twice(x) {2*x}\n"),
              "max(1,2) = 3\ntwice(1) = 20\n");
    EXPECT_EQ(printed("define sin(x) x\nprint sin(0)"), "sin(0) = 0\n[messages] define sin(x) x: sin is a function of the program; left out\n");
    EXPECT_EQ(printed("define f(x) = x\ndefine g(a,b) f(a)+b\ndefine\ndefine g\nundefine f\nundefine h\ndefine"),
              "f(x) = x\ng(a, b) = ((a))+b\ng(a, b) = ((a))+b\ng(a, b) = ((a))+b\n[messages] undefine h: there is no such function of define\n");
}

TEST(ControlFunctions, DefineOfWaveforms) {
    // Also with the name of a node, v(x), and in every command
    EXPECT_EQ(printed("define g(x) v(x)*4\ndc V1 0 2 1\nlet y = g(b)[2]\nmeas dc top max g(b)\nlet z = top\necho $&y $&z\n"
                      "if g(a)[1] = 4\necho yes\nend\nlet k = 0\nwhile g(b)[k] < 4\nlet k = k+1\nend\necho $&k"),
              "4 4\nyes\n2\n");
    // 1 / |2 + jwRC|
    EXPECT_EQ(printed("define gain(o,i) mag(o/i)\nac lin 2 1k 2k\nlet q = gain(v(b),v(a))\nlet r = q[1]*1000\necho $&r"), "499.99\n");
    // The column keeps the name of the call
    const Commands table("define twice(x) 2*x\nop\nprint twice(v(b))\ndc V1 0 1 1\nprint twice(v(b))");
    EXPECT_EQ(table.text, "twice(v(b)) = 1\n");
    EXPECT_EQ(table.order().back().waveforms.back()->title, "twice(v(b))");
}

namespace {

/// The mean and the standard deviation of 4000 numbers of a function
std::pair<double, double> statistics(const std::string& function) {
    const Commands run("let x = " + function + "\nlet m = mean(x)\nlet s = stddev(x)");
    EXPECT_EQ(run.messages, "");
    const auto& values = run.parsed.config.control_block->variables;
    return {values.at("m"), values.at("s")};
}

}  // namespace

// The numbers of 4000 draws lie within 4 standard errors of the distribution
TEST(ControlFunctions, RandomNumbers) {
    const double root = std::sqrt(4000.0);
    const auto near = [&](const std::string& function, double mean, double deviation) {
        const auto [m, s] = statistics(function);
        EXPECT_NEAR(m, mean, 4.0 * deviation / root) << function;
        EXPECT_NEAR(s, deviation, 0.08 * deviation) << function;
    };
    near("sgauss(vector(4000))", 0.0, 1.0);
    near("sunif(vector(4000))", 0.0, 1.0 / std::sqrt(3.0));
    near("rnd(10*unitvec(4000))", 4.5, std::sqrt(99.0 / 12.0));
    near("poisson(3*unitvec(4000))", 3.0, std::sqrt(3.0));
    near("exponential(3*unitvec(4000))", 3.0, 3.0);
    // Whole numbers below 10, from 0 on
    EXPECT_EQ(printed("let r = rnd(10*unitvec(4000))\nlet a = vecmin(r)\nlet b = vecmax(r)\nlet c = vecmax(r-floor(r))\necho $&a $&b $&c"), "0 9 0\n");
    EXPECT_EQ(printed("let r = sunif(vector(4000))\nlet a = vecmin(r) > -1 and vecmin(r) < -0.99 and vecmax(r) < 1 and vecmax(r) > 0.99\necho $&a"), "1\n");
}

TEST(ControlFunctions, SeedOfTheRandomNumbers) {
    const auto draw = [](const std::string& before) { return printed(before + "\nlet x = sgauss(0)*1e6\necho $&x"); };
    EXPECT_EQ(draw(""), draw(""));
    EXPECT_EQ(draw("setseed 5"), draw("let y = sunif(0)\nset n = 5\nsetseed $n"));
    EXPECT_EQ(draw("setseed 5"), draw("set rndseed = 5\nsetseed"));
    EXPECT_EQ(draw("setseed 5\nlet y = rnd(3)\nsetseed"), draw(""));
    EXPECT_NE(draw("setseed 5"), draw("setseed 6"));
    EXPECT_NE(draw("setseed 5"), draw("setseed 5\nlet y = sunif(0)"));
    EXPECT_TRUE(draw("setseed 0").ends_with("[messages] setseed 0: the seed is a whole number from 1 on; left out\n"));
}

// As the functions of the netlist are written for ngspice, with a loop of analyses
TEST(ControlFunctions, MonteCarlo) {
    EXPECT_EQ(printed("define unif(nom, var) (nom + (nom*var) * sunif(0))\ndefine limit(nom, avar) (nom + ((sgauss(0) >= 0) ? avar : -avar))\n"
                      "let bad = 0\nlet other = 0\nrepeat 20\nalter R1 = unif(1k, 0.1)\nop\n"
                      "if v(b) < 1/2.1 or v(b) > 1/1.9\nlet bad = bad+1\nend\nif abs(v(b)-0.5) > 1e-6\nlet other = other+1\nend\n"
                      "let l = limit(5, 1)\nif l ne 4 and l ne 6\nlet bad = bad+1\nend\nend\necho $&bad $&other"), "0 20\n");
}

// sinh() too, as in ngspice-47, and not exp()
TEST(ControlFunctions, Degrees) {
    EXPECT_EQ(printed("set units=degrees\nprint sin(90) cos(60) tan(45) atan(1) asin(1) sinh(180) exp(1)\nprint ph((0,1)) ph((-1,0))\n"
                      "set units=radians\nprint sin(pi/2) atan(1)\nset units=d\nprint atan(1)\nset units\nprint atan(1)\nunset units\nprint atan(1)"),
              "sin(90) = 1\ncos(60) = 0.5\ntan(45) = 1\natan(1) = 45\nasin(1) = 90\nsinh(180) = 11.5487\nexp(1) = 2.71828\n"
              "ph((0,1)) = 90\nph((-1,0)) = 180\nsin(pi/2) = 1\natan(1) = 0.785398\natan(1) = 45\natan(1) = 45\natan(1) = 0.785398\n");
    EXPECT_EQ(printed("set units=degrees\nlet a = sin(30*vector(4))\nlet b = a[1] + a[3]\necho $&b\nif cos(90) < 1e-9\necho yes\nend"), "1.5\nyes\n");
}

// R1 = 1k and 1 F/(2 pi) at 1 mHz: the corner, where the phase is -45 degrees
TEST(ControlFunctions, DegreesOfAnalyses) {
    const std::string corner = "t\nV1 a 0 ac 1\nR1 a b 1k\nC1 b 0 {1/(2*pi)}\n";
    EXPECT_EQ(printed("set units=degrees\nac lin 2 1m 1\nlet p = vp(b)\nlet x = p[0]\nlet y = ph(v(b))[0]\nlet z = cph(v(b))[0]\n"
                      "meas ac m find vp(b) at=1m\nlet w = m\necho $&x $&y $&z $&w\nunset units\nlet q = vp(b)[0]\necho $&q $&x", corner),
              "-45 -45 -45 -45\n-0.785398 -45\n");
    const Commands table("set units=degrees\nac lin 2 1m 1\nprint vp(b)", corner);
    const auto& waveform = *table.order().back().waveforms.back();
    EXPECT_EQ(waveform.title, "vp(b)");
    EXPECT_NEAR(waveform.values.front().real(), -45.0, 1e-9);
    // The lines of the netlist have their unit
    const Commands lines("set units=degrees\nac lin 2 1m 1", corner + ".print ac vp(b)\n");
    EXPECT_EQ(lines.messages, "set units=degrees: it is for the commands; the lines .PRINT and .MEASURE of the netlist have vp() and ip() in radians\n");
}

TEST(ControlFunctions, Constants) {
    EXPECT_EQ(printed("print pi 2*pi\nprint c kelvin yes no\nprint planck*c/echarge\nop\nprint boltz/echarge"),
              "pi = 3.14159\n2*pi = 6.28319\nc = 2.99792e+08\nkelvin = -273.15\nyes = 1\nno = 0\nplanck*c/echarge = 1.23984e-06\n"
              "boltz/echarge = 8.61733e-05\n");
    // A variable, a parameter and a node of that name stand before them
    EXPECT_EQ(printed("let c = 3\nprint c yes", kDivider + ".param yes=5\n"), "c = 3\nyes = 5\n");
    EXPECT_EQ(printed("op\nlet y = c\necho $&y", "t\nV1 c 0 2\nR1 c 0 1\n"), "2\n");
    EXPECT_EQ(printed("print 2*3 sin(0)+1 k", kDivider + ".param k=7\n"), "2*3 = 6\nsin(0)+1 = 1\nk = 7\n");
}

// ---- setplot new, let on other plots, unlet and destroy

TEST(ControlPlots, PlotOfVariables) {
    EXPECT_EQ(printed("op\nsetplot new\necho $curplot, $curplotname, $curplottitle\nlet a = 3\nlet w = op1.v(b)*2\nprint a w\nsetplot op1\n"
                      "print unknown1.a\nlet a = 4\nprint a unknown1.a"),
              "unknown1, unknown, Anonymous\na = 3\nw = 1\nunknown1.a = 3\na = 4\nunknown1.a = 3\n");
    // It is no analysis
    EXPECT_EQ(printed("op\nsetplot new\nprint v(b)"), "[messages] print v(b): unknown1 has variables only, and no signals of the circuit; left out\n");
    // Before the first analysis too, and a name from before it stays a constant
    EXPECT_EQ(printed("let run = 1\nsetplot new\nlet run = run+1\nlet x = 5\nop\nprint run\nprint unknown1.x"), "run = 2\nunknown1.x = 5\n");
    EXPECT_EQ(printed("set curplot = new\nset curplottitle = \"All runs\"\nset curplotname = mine\necho $curplottitle, $curplotname\nlet a = 1\nsetplot"),
              "All runs, mine\nList of plots available:\nCurrent\tunknown1\tAll runs (mine)\n\tconst\tConstant values (constants)\n");
}

// The loop of a Monte Carlo analysis: each run gives a waveform to one plot
TEST(ControlPlots, WaveformsOfSeveralRuns) {
    const std::string loop = "setplot new\nset all = $curplot\nset k = 1\nforeach r 1k 3k\nalter R1 = $r\ndc V1 0 4 2\nset one = $curplot\n"
                             "setplot $all\nlet v{$k} = {$one}.v(b)\nlet n = $k + 1\nset k = $&n\ndestroy $one\nend\n";
    EXPECT_EQ(printed(loop + "print v1 v2\nlet d = v1-v2\nprint d[2] vecmax(v1)\necho $plots"),
              "\n=== Anonymous ===\nV1\tv1\tv2\n0\t0\t0\n2\t1\t0.5\n4\t2\t1\nd[2] = 1\nvecmax(v1) = 2\nconst unknown1\n");
    // all: every variable, from another plot too
    EXPECT_EQ(printed(loop + "unlet v2\nprint all\nop\nprint {$all}.all"),
              "n = 3\n\n=== Anonymous ===\nV1\tv1\n0\t0\n2\t1\n4\t2\n"
              "unknown1.n = 3\n\n=== Anonymous ===\nV1\tunknown1.v1\n0\t0\n2\t1\n4\t2\n");
    // Of plots with the same points, and with others
    EXPECT_EQ(printed("dc V1 0 1 1\nalter R1 = 3k\ndc V1 0 1 1\ndc V1 0 2 1\nsetplot new\nlet d = dc1.v(b)-dc2.v(b)\nprint d[1]\nlet e = dc1.v(b)-dc3.v(b)"),
              "d[1] = 0.25\n[messages] LET command failed for 'e': dc1.v(b) has 2 points and dc3.v(b) has 3\n");
}

TEST(ControlPlots, LetOnAnotherPlot) {
    EXPECT_EQ(printed("setplot new\nlet r = vector(3)\nset p = $curplot\nop\nlet x = 1\nlet {$p}.r[1] = 7\nlet {$p}.x = v(b)*4\n"
                      "print {$p}.r[1] {$p}.x x\nlet const.g = 4\nop\nprint g const.g const.pi"),
              "unknown1.r[1] = 7\nunknown1.x = 2\nx = 1\ng = 4\nconst.g = 4\nconst.pi = 3.14159\n");
    EXPECT_EQ(printed("op\nlet foo.x = 3\nprint op1.y"), "[messages] LET command failed for 'foo.x': no analysis before the command has the plot foo (op1)\n"
                                                         "print op1.y: op1 has no variable y; left out\n");
}

// const stands before the first analysis
TEST(ControlPlots, PreviousAndNext) {
    EXPECT_EQ(printed("op\nac lin 1 1k 1k\nsetplot previous\necho $curplot\nsetplot previous\necho $curplot\nsetplot previous\nsetplot next\necho $curplot\n"
                      "setplot const\necho $curplot $curplotname\nlet y = 2\nop\nprint y"),
              "op1\nconst\nop1\nconst constants\ny = 2\n[messages] setplot previous: there is none, and const stays\n");
    EXPECT_EQ(printed("op\nsetplot next"), "[messages] setplot next: there is none, and op1 stays\n");
}

TEST(ControlPlots, Unlet) {
    EXPECT_EQ(printed("let k = 2\nop\nlet a1 = 1\nlet b1 = (1,2)\nunlet a1 b1\nlet x = a1\nlet y = b1\nlet z = k\necho $&z"),
              "2\n[messages] LET command failed for 'x': Expression parse error: a1: ERR239 - Undefined symbol: 'a1'\n"
              "LET command failed for 'y': Expression parse error: b1: ERR239 - Undefined symbol: 'b1'\n");
    // A parameter has its name again, and the results stay
    EXPECT_EQ(printed("op\nlet p = 1\nunlet p\nprint p*1\nunlet v(b) x\nlet y = v(b)\necho $&y", kDivider + ".param p=8\n"),
              "0.5\n[messages] unlet v(b): op1 has no variable v(b) of let\nunlet x: op1 has no variable x of let\n");
    EXPECT_EQ(printed("setplot new\nlet a = 1\nop\nunlet unknown1.a\nprint unknown1.a\nlet c1 = 3\nsetplot const\nlet d1 = 4\nunlet d1\necho $&d1"),
              "\n[messages] print unknown1.a: unknown1 has no variable a; left out\nNo such control variable: $&d1\n");
}

TEST(ControlPlots, Destroy) {
    // The numbers go on, and begin at 1 again behind all
    EXPECT_EQ(printed("op\ntran 1u 2u\ntran 1u 3u\ndestroy tran1\necho $plots\ndestroy\necho $curplot\nop\necho $curplot\ndestroy all\necho $curplot $plots\n"
                      "ac lin 1 1 1\necho $curplot"),
              "const op1 tran2\nop1\nop2\nconst const\nac1\n");
    EXPECT_EQ(printed("op\ndestroy const nosuch\ndestroy op1\nprint op1.v(b)\ndestroy"),
              "[messages] destroy const nosuch: the plot of the constants stays\n"
              "destroy const nosuch: no analysis before the command has the plot nosuch (op1)\n"
              "print op1.v(b): no analysis before the command has the plot op1 (); left out\n"
              "destroy: the plot of the constants stays\n");
    // A variable from there keeps its points, beside a new plot of the same name
    EXPECT_EQ(printed("let p = 0\ndc V1 0 2 1\nlet p = v(b)\ndestroy all\ndc V1 0 4 4\nlet q = p[2]\necho $curplot $&q\nprint p"),
              "dc1 1\n\n=== Selected Points ===\nV1\tp\n0\t0\n1\t0.5\n2\t1\n");
    // The analysis itself is run, and its files are written
    const Commands gone("op\nwrdata f v(b)\ndestroy all");
    ASSERT_EQ(gone.order().size(), 1u);
    EXPECT_EQ(gone.order().front().data_files.size(), 1u);
}

// Its numbers go too: the bare name is that of the node or the parameter again. One that
// another plot or the constants have stays, and so does that of let on another plot
TEST(ControlPlots, DestroyForgetsNumbers) {
    EXPECT_EQ(printed("op\nlet b = 7\nlet p = (1,2)\ndestroy op1\nop\nlet x = b*1\nlet y = p\necho $&x $&y", kDivider + ".param p=8\n"), "0.5 8\n");
    EXPECT_EQ(printed("let c1 = 1\nop\nlet a1 = 2\nop\nlet a1 = 3\nlet c1 = 4\ndestroy op2\nprint a1 c1"), "a1 = 2\nc1 = 4\n");
    EXPECT_EQ(printed("op\nlet a1 = 2\nop\nlet b1 = 5\nlet op1.b1 = 6\ndestroy op1\nprint b1\nlet y = a1"),
              "b1 = 5\n[messages] LET command failed for 'y': Expression parse error: a1: ERR239 - Undefined symbol: 'a1'\n");
}

// meas takes the variables of the analysis that it measures, whichever is the current one
// and whatever print has read there before
TEST(ControlPlots, MeasureBehindAnotherAnalysis) {
    const std::string sweep = "dc V1 0 2 1\nlet p = 3*v(b)\nlet q = 2*v(b)\n", rest = "meas dc m max q\nsetplot dc1\necho $&m";
    EXPECT_EQ(printed(sweep + rest), "2\n");
    EXPECT_EQ(printed(sweep + "print p\ntran 1u 2u\n" + rest), "2\n");
    EXPECT_EQ(printed(sweep + "print p\ntran 1u 2u\nlet q = 9*v(b)\n" + rest), "2\n");
    EXPECT_EQ(printed(sweep + "print p\nsetplot new\nlet q = vector(3)\n" + rest), "2\n");
}

// With the files of the last analysis, and each scale as a plot of its own
TEST(ControlPlots, FilesOfVariables) {
    const Commands files("op\nsetplot new\nset curplottitle = Two\nlet a = vector(3)\nlet b = 2*a\nlet c = 5\nwrite f.raw\nwrdata g a b");
    EXPECT_EQ(files.messages, "");
    const auto& requests = files.order().back().data_files;
    ASSERT_EQ(requests.size(), 3u);
    EXPECT_EQ(requests[0].signals.size(), 2u);
    EXPECT_EQ(requests[1].signals.size(), 1u);
    EXPECT_EQ(requests[2].signals.size(), 2u);
    EXPECT_EQ(requests[0].file, requests[1].file);
    EXPECT_TRUE(requests[0].of_variables);
    EXPECT_EQ(requests[0].plot_title, "Two");
    EXPECT_EQ(requests[0].plot_name, "unknown");
    EXPECT_EQ(printed("setplot new\nlet a = 1\nwrdata g a"),
              "[messages] wrdata g is not written: a: there is no op, dc, tran, ac or noise before it, with which the program writes files\n");
}

// ---- compose and strcmp

TEST(ControlRows, ComposeValues) {
    EXPECT_EQ(printed("let k = 2\ncompose a values 1 (2+3) {k*4} 1k $&k\nprint line a\ncompose z values (1,2) 3\nprint line z\n"
                      "compose n values 5\nlet m = n+1\necho $&m"), "a = ( 1 5 8 1000 2 )\nz = ( 1,2 3,0 )\n6\n");
    EXPECT_EQ(printed("op\ncompose p values v(a) 2*v(b)\nlet p[1] = 7\nprint line p"), "p = ( 1 7 )\n");
    EXPECT_EQ(printed("compose a values vector(3)\ncompose a\ncompose a foo"),
              "[messages] compose a values vector(3): vector(3) is a waveform, and one number is needed; left out\n"
              "compose a: expected compose <variable> values <value> ... or <parameter>=<value> ...; left out\n"
              "compose a foo: foo has no value; left out\n");
}

TEST(ControlRows, ComposeRanges) {
    const auto row = [](const std::string& parameters) { return printed("compose r " + parameters + "\nprint line r"); };
    EXPECT_EQ(row("start=0 stop=1 step=0.25"), "r = ( 0 0.25 0.5 0.75 1 )\n");
    EXPECT_EQ(row("start=0 stop=1 step=0.1"), "r = ( 0 0.1 0.2 0.3 0.4 0.5 0.6 0.7 0.8 0.9 1 )\n");
    EXPECT_EQ(row("start = 0 stop = 1 step = 0.35"), "r = ( 0 0.35 0.7 )\n");
    EXPECT_EQ(row("start=10 step=-2 stop=3"), "r = ( 10 8 6 4 )\n");
    EXPECT_EQ(row("start=5 stop=1 lin=3"), "r = ( 5 3 1 )\n");
    EXPECT_EQ(row("center=5 span=4 lin=3"), "r = ( 3 5 7 )\n");
    EXPECT_EQ(row("center=3 stop=4 lin=3"), "r = ( 2 3 4 )\n");
    EXPECT_EQ(row("start=1 step=2 lin=4"), "r = ( 1 3 5 7 )\n");
    EXPECT_EQ(row("stop=9 step=2 lin=3"), "r = ( 5 7 9 )\n");
    EXPECT_EQ(row("start=1 stop=100 log=3"), "r = ( 1 10 100 )\n");
    EXPECT_EQ(row("start=100 stop=1 log=3"), "r = ( 100 10 1 )\n");
    EXPECT_EQ(row("start=1 stop=100 dec=2"), "r = ( 1 3.16228 10 31.6228 100 )\n");
    // The nearest number of points that ends at stop: 80^(k/4) and 5^(k/2)
    EXPECT_EQ(row("start=1 stop=80 dec=2"), "r = ( 1 2.9907 8.94427 26.7496 80 )\n");
    EXPECT_EQ(row("start=1 stop=5 oct=1"), "r = ( 1 2.23607 5 )\n");
}

TEST(ControlRows, ComposeRandomNumbers) {
    EXPECT_EQ(printed("compose u unif=4000 mean=5 span=2\nlet a = vecmin(u) >= 4 and vecmin(u) < 4.01 and vecmax(u) <= 6 and vecmax(u) > 5.99\necho $&a\n"
                      "compose u unif=4000 start=2 stop=5\nlet a = vecmin(u) >= 2 and vecmin(u) < 2.01 and vecmax(u) <= 5 and vecmax(u) > 4.99\necho $&a\n"
                      "compose u unif=4000\nlet a = vecmin(u) >= 0 and vecmin(u) < 0.01 and vecmax(u) <= 1 and vecmax(u) > 0.99\necho $&a"), "1\n1\n1\n");
    // Within 4 standard errors, 2/sqrt(4000)
    EXPECT_EQ(printed("compose g gauss=4000 mean=5 sd=2\nlet a = abs(mean(g)-5) < 0.127 and abs(stddev(g)-2) < 0.1\necho $&a"), "1\n");
    EXPECT_EQ(printed("setseed 4\ncompose g gauss=2\nsetseed 4\nlet x = sgauss(vector(2))-g\nprint line x"), "x = ( 0 0 )\n");
}

TEST(ControlRows, ComposeRefuses) {
    const auto reason = [](const std::string& parameters) {
        const auto message = Commands("compose r " + parameters).messages;
        const std::string begin = "compose r " + parameters + ": ", end = "; left out\n";
        EXPECT_TRUE(message.starts_with(begin) && message.ends_with(end)) << message;
        return message.substr(begin.size(), message.size() - begin.size() - end.size());
    };
    EXPECT_EQ(reason("start=1 stop=2"), "expected start, stop and step, or one of lin, log, dec, oct, unif and gauss");
    EXPECT_EQ(reason("start=1 stop=8 step=0"), "step is not 0");
    EXPECT_EQ(reason("start=-1 stop=8 log=3"), "start and stop are greater than 0 with log");
    EXPECT_EQ(reason("start=1 stop=8 lin=2.5"), "lin is a whole number");
    EXPECT_EQ(reason("start=1 stop=8 lin=0"), "the number of points is from 1 to 100000000");
    EXPECT_EQ(reason("start=1 stop=8 lin=2 dec=3"), "dec and lin do not go together");
    EXPECT_EQ(reason("start=1 span=8 lin=2"), "span goes with center");
    EXPECT_EQ(reason("start=1 stop=9 step=1 lin=3"), "three of start, stop, step and lin give the numbers");
    EXPECT_EQ(reason("gauss=3 start=1"), "start has no place beside gauss");
    EXPECT_EQ(reason("random=4"), "there is no parameter random: it takes center, mean, sd, span, start, step, stop and one of dec, gauss, lin, log, oct, unif");
}

// Only the sign is that of ngspice, whose number is the difference of two letters
TEST(ControlRows, Strcmp) {
    EXPECT_EQ(printed("strcmp r abc abd\necho $r\nif $r < 0\necho less\nend\nstrcmp r b a\necho $r\nset s = abc\nstrcmp r $s abc\necho $r"),
              "-1\nless\n1\n0\n");
    EXPECT_EQ(printed("op\nstrcmp r \"$curplot\" \"op1\"\necho $r\nstrcmp r {$curplot}x op1x\necho $r\nset a = \"x y\"\nstrcmp r \"$a\" \"x y\"\necho $r\n"
                      "strcmp r Abc abc\necho $r\nstrcmp r a"),
              "0\n0\n0\n-1\n[messages] strcmp r a: strcmp takes the name of a variable and two texts; left out\n");
}

// ---- display, print line and print col, > and >>

TEST(ControlOutput, Display) {
    EXPECT_EQ(printed("op\nlet x = 3\nlet y = vector(4)\nlet z = (1,2)\ndisplay"),
              "Here are the vectors currently active:\nTitle: t\nName: op1 (Operating Point)\n"
              "    v(a)                : voltage, real, 1 long\n    v(b)                : voltage, real, 1 long\n"
              "    i(V1)               : current, real, 1 long\n    x                   : notype, real, 1 long\n"
              "    y                   : notype, real, 4 long\n    z                   : notype, complex, 1 long\n");
    EXPECT_EQ(printed("dc V1 0 2 1\nac lin 2 1 2\ndisplay\ndisplay dc1.v(b) v(b) dc1.v-sweep nosuch"),
              "Here are the vectors currently active:\nTitle: t\nName: ac1 (AC Analysis)\n"
              "    frequency           : frequency, real, 2 long [default scale]\n    v(a)                : voltage, complex, 2 long\n"
              "    v(b)                : voltage, complex, 2 long\n    i(V1)               : current, complex, 2 long\n"
              "    dc1.v(b)            : voltage, real, 3 long\n    v(b)                : voltage, complex, 2 long\n"
              "[messages] display dc1.v-sweep: dc1 has no variable v\ndisplay nosuch: Expression parse error: nosuch: ERR239 - Undefined symbol: 'nosuch'\n");
    EXPECT_EQ(printed("setplot new\ndisplay"), "There are no vectors currently active.\n");
    const auto constants = printed("let k = 1\ndisplay");
    EXPECT_TRUE(constants.starts_with("Here are the vectors currently active:\nTitle: Constant values\nName: const (constants)\n"
                                      "    k                   : notype, real, 1 long\n    boltz               : notype, real, 1 long\n")) << constants;
}

TEST(ControlOutput, PrintLineAndColumns) {
    EXPECT_EQ(printed("dc V1 0 2 1\nlet x = 3\nprint line v(b) x v(b)[1]\nprint line all"),
              "v(b) = ( 0 0.5 1 )\nx = 3\nv(b)[1] = 0.5\nv(a) = ( 0 1 2 )\nv(b) = ( 0 0.5 1 )\ni(V1) = ( 0 -0.0005 -0.001 )\n");
    EXPECT_EQ(printed("dc V1 0 1 1\nop\nlet x = 3\nprint col x dc1.v(b)\nprint line dc1.v(b)\nlet line = 4\nprint line*2 line"),
              "\n=== Values by Index ===\nIndex\tx\n0\t3\n\n=== DC transfer characteristic ===\nV1\tdc1.v(b)\n0\t0\n1\t0.5\n"
              "dc1.v(b) = ( 0 0.5 )\nline*2 = 8\nline = 4\n");
    EXPECT_EQ(printed("op\nac lin 1 1 1\nprint line op1.v(b) v(q)"), "op1.v(b) = 0.5\n[messages] print v(q): no such node, element or value; left out\n");
}

// A comparison of signals has a column too, in brackets where a name behind > is no file
TEST(ControlOutput, PrintOfAComparison) {
    EXPECT_EQ(printed("let x = 3\nlet y = 2\nprint x > 2 (x > y) x>=y x <4\necho x > 1.5k"), "x>2 = 1\n(x > y) = 1\nx>=y = 1\nx<4 = 1\nx > 1.5k\n");
    const Commands commands("dc V1 0 2 1\nprint (v(b) > 0.4) v(b)>=1");
    EXPECT_EQ(commands.messages, "");
    const auto& waveforms = commands.order().back().waveforms;
    ASSERT_EQ(waveforms.size(), 2u);
    EXPECT_EQ(waveforms[0]->values, (std::vector<kirimaspice::Complex>{0.0, 1.0, 1.0}));
    EXPECT_EQ(waveforms[1]->values, (std::vector<kirimaspice::Complex>{0.0, 0.0, 1.0}));
}

// A number behind > may have a scale factor and a unit, as on the lines of the netlist;
// ngspice-47 writes files of these names. Other letters behind the digits make a name.
TEST(ControlOutput, NumberWithUnitIsNoFile) {
    for (const std::string number : {"500mV", "0.5k", "4k7", "1e-3Volt", "2megohm", "1farad", "1amp", "-1", "+.5u"}) {
        const Commands commands("dc V1 0 2 1\nprint v(b)>" + number);
        EXPECT_TRUE(commands.order().back().data_files.empty()) << number;
        ASSERT_EQ(commands.order().back().waveforms.size(), 1u) << number;
    }
    for (const std::string file : {"500mV.txt", "3foo", "1x", "2nd", "0x1", "1_a", "e3"}) {
        const Commands commands("dc V1 0 2 1\nprint v(b)>" + file);
        ASSERT_EQ(commands.order().back().data_files.size(), 1u) << file;
        EXPECT_EQ(commands.order().back().data_files[0].path, file);
    }
    const Commands half("dc V1 0 2 1\nprint v(b)>500mV");
    EXPECT_EQ(half.order().back().waveforms[0]->values, (std::vector<kirimaspice::Complex>{0.0, 0.0, 1.0}));
}

TEST(ControlOutput, Files) {
    const Commands commands("echo first > a{$curplot}.txt\nop\necho x>b.txt y\necho \"p > q\" [r > s] t >= u\nprint v(b) >> b.txt\nprint 2*3 > \"c d\"\ntf v(b) V1\ndisplay v(b) > e");
    EXPECT_EQ(commands.text, "p > q [r > s] t >= u\n");
    const auto& first = commands.parsed.config.control_sweeps.first_files;
    ASSERT_EQ(first.size(), 1u);
    EXPECT_EQ(first[0].path, "aconst.txt");
    EXPECT_EQ(first[0].text, "first\n");
    ASSERT_EQ(commands.order().size(), 2u);
    const auto& files = commands.order()[0].data_files;
    ASSERT_EQ(files.size(), 3u);
    EXPECT_EQ(files[0].path, "b.txt");
    EXPECT_EQ(files[0].text, "x y\n");
    EXPECT_FALSE(files[0].append);
    EXPECT_EQ(files[1].text, "v(b) = 0.5\n");
    EXPECT_TRUE(files[1].append);
    EXPECT_EQ(files[1].file, files[0].file);
    EXPECT_EQ(files[2].path, "c d");
    EXPECT_EQ(files[2].text, "2*3 = 6\n");
    EXPECT_EQ(commands.order()[1].data_files.size(), 1u);
    // Without a name behind it a > is text
    EXPECT_EQ(printed("echo --->\necho <x>"), "--->\n<x>\n");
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

// The names of the threshold are those that the model of the card takes. Another one is
// reported, and leaves the value that the card gives
TEST(ControlModels, NamesOfTheThreshold) {
    const std::string print = "\nop\nlet y = -i(Vd)*1e6\necho $&y\n";
    const std::vector<std::pair<int, std::set<std::string>>> levels = {
        {1, {"vto", "vth"}}, {3, {"vto", "vth0"}}, {8, {"vto", "vth0", "vtho"}}, {14, {"vto", "vth0", "vtho"}},
        {10, {"vto", "vth"}}, {11, {"vto", "vth"}}, {12, {"vto", "vth", "vth0"}}};
    for (const auto& [level, taken] : levels) {
        const std::string circuit = "t\nVd d 0 3\nVg g 0 2\nM1 d g 0 0 nm\n.model nm nmos(level=" + std::to_string(level) + " vto=1)\n";
        const auto before = printed(print, circuit);
        auto lower = circuit;
        lower.replace(lower.find("vto=1"), 5, "vto=0.5");
        const auto after = printed(print, lower);
        EXPECT_NE(before, after) << level;
        for (const std::string name : {"vto", "vth", "vth0", "vtho", "vt0"}) {
            const Commands run("altermod nm " + name + "=0.5" + print, circuit);
            const bool used = taken.contains(name);
            EXPECT_EQ(run.text, used ? after : before) << level << " " << name;
            EXPECT_EQ(run.messages.find(name + " is not used") == std::string::npos, used) << level << " " << name << ": " << run.messages;
        }
    }
}

// The same of the JFET, whose level 1 takes VTO and PB, and level 2 VT0 and VBI too
TEST(ControlModels, NamesOfTheJfet) {
    const std::string print = "\nop\nlet y = -i(Vd)*1e6\necho $&y\n";
    for (const int level : {1, 2}) {
        const std::string circuit = "t\nVd d 0 3\nJ1 d 0 0 nj\n.model nj njf(level=" + std::to_string(level) + " vto=-1)\n";
        const auto before = printed(print, circuit), after = printed("altermod nj vto=-2" + print, circuit);
        EXPECT_NE(before, after) << level;
        EXPECT_EQ(Commands("altermod nj vt0=-2" + print, circuit).text, level == 2 ? after : before) << level;
    }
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

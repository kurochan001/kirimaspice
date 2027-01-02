// Copyright (c) 2027 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// What model libraries of process design kits are written with
// (docs/spec/MODEL_LIBRARIES.md). Most netlists here are resistors from a to
// 0, whose resistance tells how a line was read: a current of 1 A makes it
// V(a). ngspice-47 gives the same values (run 2027-01-02) unless a test says
// otherwise. Rule 1, files, is in test_library_paths.cpp.

#include <gtest/gtest.h>

#include <cmath>
#include <random>
#include <string>

#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"

using namespace kirimaspice;

namespace {

/// The voltages of a netlist's operating point
class Solved {
public:
    explicit Solved(const std::string& lines, const RandomNumbers& random = {}) {
        parser::NetlistParser parser;
        parsed_ = parser.parse_string("t\n" + lines + "\n.end\n", {}, random);
        parsed_.circuit->set_simulation_config(&parsed_.config);
        parsed_.circuit->expand_all_subcircuits();
        solvers::DCSolver solver(*parsed_.circuit, parsed_.config);
        SolverStats stats;
        EXPECT_EQ(solver.solve(x_, stats), ConvergenceStatus::SUCCESS) << lines;
    }

    Real operator()(const std::string& node) const { return x_.at(parsed_.circuit->get_node_id(node) - 1); }

private:
    parser::NetlistParseResult parsed_;
    DenseVector x_;
};

/// The resistance from a to 0 of what the lines hold
Real resistance(const std::string& lines, const RandomNumbers& random = {}) {
    return Solved("I1 0 a 1\n" + lines, random)("a");
}

/// The message of a netlist that is refused, behind its line
std::string error_of(const std::string& lines) {
    try {
        (void)resistance(lines);
    } catch (const parser::ParseError& e) {
        return std::to_string(e.line()) + ": " + e.what();
    }
    return {};
}

}  // namespace

// Rule 2: each instance decides the .IF blocks of its body

TEST(ModelLibraries, EachInstanceDecidesTheConditionsOfItsBody) {
    const std::string body = ".subckt s p k=1\n.if (k==1)\nR1 p 0 1k\n.elseif (k==2 && k>1)\nR1 p 0 2k\n"
                             ".else\n.if (k>3)\nR1 p 0 4k\n.else\nR1 p 0 3k\n.endif\n.endif\n.ends\n";
    EXPECT_NEAR(resistance(body + "X1 a s"), 1000.0, 1e-9);
    EXPECT_NEAR(resistance(body + "X1 a s k=2"), 2000.0, 1e-9);
    EXPECT_NEAR(resistance(body + "X1 a s k=3"), 3000.0, 1e-9);
    EXPECT_NEAR(resistance(body + "X1 a s k=4"), 4000.0, 1e-9);
    EXPECT_NEAR(resistance(body + "X1 a s k=3\nX2 a s k=3 m=2"), 1000.0, 1e-9);
    const Solved both(body + "I1 0 a 1\nX1 a s\nI2 0 b 1\nX2 b s k=2\nI3 0 c 1\nX3 c s");
    EXPECT_NEAR(both("a"), 1000.0, 1e-9);
    EXPECT_NEAR(both("b"), 2000.0, 1e-9);
    EXPECT_NEAR(both("c"), 1000.0, 1e-9);
}

// The body's own names count before the global ones. Before, the global k chose
// the branch here, without a message.
TEST(ModelLibraries, AConditionSeesTheNamesOfTheBody) {
    EXPECT_NEAR(resistance(".param k=5\n.subckt s p k=1\n.if (k==5)\nR1 p 0 5k\n.else\nR1 p 0 1k\n.endif\n.ends\nX1 a s"), 1000.0, 1e-9);
    EXPECT_NEAR(resistance(".param g=1\n.subckt s p\n.param g=4\n.if (g==4)\nR1 p 0 4k\n.else\nR1 p 0 1k\n.endif\n.ends\nX1 a s"), 4000.0, 1e-9);
    // Also a .PARAM behind it, one computed from the instance's, and a .FUNC
    EXPECT_NEAR(resistance(".func f(x) {x+1}\n.subckt s p w=1\n.if (f(z)==4)\nR1 p 0 3k\n.else\nR1 p 0 1k\n.endif\n.param z={w+1}\n.ends\nX1 a s w=2"),
                3000.0, 1e-9);
    // Without a name of the body the global one counts
    EXPECT_NEAR(resistance(".param g=1\n.subckt s p\n.if (g==1)\nR1 p 0 4k\n.endif\n.ends\nX1 a s"), 4000.0, 1e-9);
}

// A .PARAM in a branch counts only where the branch is taken, which is a rule
// of this program: ngspice-47 takes those of all branches, its manual has none
// there. With the last branch taken both agree.
TEST(ModelLibraries, ParametersInABranch) {
    const std::string body = ".subckt s p k=1\n.param y={2*z}\n.if (k==1)\n.param z=3k\n.else\n.param z=1k\n.endif\n"
                             ".if (z==3k)\nR1 p 0 {y}\n.else\nR1 p 0 {10*y}\n.endif\n.ends\n";
    EXPECT_NEAR(resistance(body + "X1 a s"), 6000.0, 1e-9);
    EXPECT_NEAR(resistance(body + "X1 a s k=2"), 20000.0, 1e-9);
    // It is the last definition of its name; the value of the X line stands
    const std::string again = ".subckt s p k=1\n.param z=1k\n.if (k==1)\n.param z=3k\n.endif\nR1 p 0 {z}\n.ends\n";
    EXPECT_NEAR(resistance(again + "X1 a s"), 3000.0, 1e-9);
    EXPECT_NEAR(resistance(again + "X1 a s k=0"), 1000.0, 1e-9);
    EXPECT_NEAR(resistance(again + "X1 a s z=5k"), 5000.0, 1e-9);
}

// A condition and the lines behind it see one value, though the .PARAM of the
// branch has the parameters solved once more
TEST(ModelLibraries, ARandomParameterHasOneValueInAnInstance) {
    std::mt19937 engine(7);
    std::normal_distribution<Real> normal;
    RandomNumbers random;
    random.normal = [&] { return normal(engine); };
    int high = 0;
    for (int run = 0; run < 40; ++run) {
        const Solved solved("I1 0 a 1\nX1 a b s\n.subckt s p q\n.param r={agauss(1k,300,1)} v={r+0}\n"
                            ".if (v>1k)\n.param add=1k\n.else\n.param add=0\n.endif\nR1 p q {v}\nR2 q 0 {1k+add}\n.ends", random);
        const bool is_high = solved("a") - solved("b") > 1000.0;
        EXPECT_NEAR(solved("b"), is_high ? 2000.0 : 1000.0, 1e-9);
        high += is_high;
    }
    EXPECT_GT(high, 5);
    EXPECT_LT(high, 35);
}

// Of two cards of one name the first counts that the instance takes, and it is
// not the card of the next instance
TEST(ModelLibraries, ModelsInABranch) {
    const std::string body = ".subckt s p k=1\n.if (k==1)\n.model rm r r=2k\n.elseif (k==2)\n.model rm r r=3k\n.endif\n"
                             "R1 p 0 rm\n.ends\n";
    const Solved solved(body + ".model rm r r=5k\nI1 0 a 1\nX1 a s\nI2 0 b 1\nX2 b s k=2\nI3 0 c 1\nX3 c s k=3\nI4 0 d 1\nX4 d s");
    EXPECT_NEAR(solved("a"), 2000.0, 1e-9);
    EXPECT_NEAR(solved("b"), 3000.0, 1e-9);
    EXPECT_NEAR(solved("c"), 5000.0, 1e-9);  // ngspice-47 refuses this line
    EXPECT_NEAR(solved("d"), 2000.0, 1e-9);
    const std::string card = ".model rm r r=1k\n", branch = ".if (k==1)\n.model rm r r=2k\n.endif\n";
    EXPECT_NEAR(resistance(".subckt s p k=1\n" + card + branch + "R1 p 0 rm\n.ends\nX1 a s"), 1000.0, 1e-9);
    EXPECT_NEAR(resistance(".subckt s p k=1\n" + branch + card + "R1 p 0 rm\n.ends\nX1 a s"), 2000.0, 1e-9);
    EXPECT_NEAR(resistance(".subckt s p k=1\n" + branch + card + "R1 p 0 rm\n.ends\nX1 a s k=0"), 1000.0, 1e-9);
}

TEST(ModelLibraries, ConditionsThatNobodyAsks) {
    const std::string broken = ".subckt s p k=1\n.if (k==2)\n.if (nothing==1)\nR1 p 0 1\n.endif\n.else\nR1 p 0 1k\n.endif\n.ends\n";
    EXPECT_NEAR(resistance(broken + "X1 a s"), 1000.0, 1e-9);  // ngspice-47 refuses it
    EXPECT_NEAR(resistance(broken + "R9 a 0 3k"), 3000.0, 1e-9);
    EXPECT_EQ(error_of(broken + "X1 a s k=2").substr(0, 50), "5: Failed to evaluate .IF condition '(nothing==1)'");
}

// The .IF blocks around a .SUBCKT, and around its first line alone, are those
// of the netlist; an order that does not fit is an error without an instance
TEST(ModelLibraries, BlocksAroundAndInsideOfADefinition) {
    EXPECT_NEAR(resistance(".param k=2\n.if (k==1)\n.subckt s p\nR1 p 0 1k\n.ends\n.else\n.subckt s p j=1\n.if (j==1)\nR1 p 0 2k\n"
                           ".else\nR1 p 0 3k\n.endif\n.ends\n.endif\nX1 a s"), 2000.0, 1e-9);
    EXPECT_NEAR(resistance(".param k=2\n.if (k==1)\n.subckt s p r=1k\n.else\n.subckt s p r=4k\n.endif\nR1 p 0 {r}\n.ends\nX1 a s"), 4000.0, 1e-9);
    EXPECT_EQ(error_of(".subckt s p\n.if (1)\nR1 p 0 1k\n.ends\n.endif\nR1 a 0 1"), "6: an .IF of the .SUBCKT has no .ENDIF before .ENDS");
    EXPECT_EQ(error_of(".subckt s p\n.if (1)\n.else\n.else\n.endif\n.ends\nR1 a 0 1"), "6: Multiple .ELSE in same conditional block");
    EXPECT_EQ(error_of(".subckt s p\n.else\n.ends\nR1 a 0 1"), "4: .ELSE without matching .IF");
}

// Rule 3: the parameters of subcircuits

TEST(ModelLibraries, ValuesOfSubcircuitsAreExpressionsWithoutBraces) {
    const auto with_default = [](const std::string& text, const std::string& values = "") {
        return resistance(".subckt s p w=2 r=" + text + "\nR1 p 0 {r}\n.ends\nX1 a s " + values);
    };
    EXPECT_NEAR(with_default("w*1k"), 2000.0, 1e-9);
    EXPECT_NEAR(with_default("w*1k", "w=3"), 3000.0, 1e-9);
    EXPECT_NEAR(with_default("(w+1)*1k"), 3000.0, 1e-9);
    EXPECT_NEAR(with_default("max(w,3)*1k"), 3000.0, 1e-9);
    EXPECT_NEAR(with_default("w>1?2k:1k"), 2000.0, 1e-9);
    EXPECT_NEAR(with_default("2*1k"), 2000.0, 1e-9);
    EXPECT_NEAR(with_default("1e+3"), 1000.0, 1e-9);
    EXPECT_NEAR(with_default("1e+3*w"), 2000.0, 1e-9);
    EXPECT_NEAR(with_default("-w+4k"), 3998.0, 1e-9);
    EXPECT_NEAR(with_default("w", "w=4k"), 4000.0, 1e-9);
    // The values of an X line, at the top level and in a body
    EXPECT_NEAR(with_default("1", "r=2*1k+1"), 2001.0, 1e-9);
    EXPECT_NEAR(resistance(".param g=2\n.subckt t p r=1k\nR1 p 0 {r}\n.ends\n.subckt s p w=1\nX2 p t r=w*g*1k\n.ends\nX1 a s w=3"), 6000.0, 1e-9);
    EXPECT_NEAR(resistance(".subckt t p w=1\nR1 p 0 {w}\n.ends\n.subckt s p w=1\nX2 p t w=w*2\n.ends\nX1 a s w=2k"), 4000.0, 1e-9);
}

// The names in a value of an X line are those around the line: w is the global
// one here. ngspice-47 takes that of the subcircuit s, and gives 2000.
TEST(ModelLibraries, AValueOfAnInstanceSeesWhatIsAroundIt) {
    EXPECT_NEAR(resistance(".param w=3\n.subckt s p r=1 w=2\nR1 p 0 {r}\n.ends\nX1 a s r=w*1k"), 3000.0, 1e-9);
}

TEST(ModelLibraries, ADefaultIsEvaluatedWhenTheInstanceGivesNoValue) {
    const std::string body = ".subckt s p r=nothing\nR1 p 0 {r}\n.ends\n";
    EXPECT_NEAR(resistance(body + "X1 a s r=2k"), 2000.0, 1e-9);
    EXPECT_NEAR(resistance(body + "R1 a 0 3k"), 3000.0, 1e-9);
    EXPECT_EQ(error_of(body + "X1 a s").substr(0, 52), "3: Error evaluating .PARAM R in subcircuit 's': Fail");
}

// Before, the global value of rr was taken, or none
TEST(ModelLibraries, ANameIsLookedUpInTheInstancesAround) {
    const std::string outer = ".param rr=5k\n.subckt s p rr=1k\nX2 p u\n.ends\n.subckt u p\nX3 p t\n.ends\nX1 a s rr=3k\n.subckt t p\n";
    EXPECT_NEAR(resistance(outer + "R1 p 0 {rr}\n.ends"), 3000.0, 1e-9);
    EXPECT_NEAR(resistance(outer + ".if (rr==3k)\nR1 p 0 4k\n.else\nR1 p 0 1k\n.endif\n.ends"), 4000.0, 1e-9);
    EXPECT_NEAR(resistance(outer + "B1 p 0 i=v(p)/rr\n.ends"), 3000.0, 1e-6);
    EXPECT_NEAR(resistance(outer + ".model rm r r={rr}\nR1 p 0 rm\n.ends"), 3000.0, 1e-9);
    EXPECT_NEAR(resistance(outer + ".param q={rr+1}\nR1 p 0 {q}\n.ends"), 3001.0, 1e-9);
    // Its own name counts first, and the nearest instance around before the others
    EXPECT_NEAR(resistance(outer + ".param rr=7k\nR1 p 0 {rr}\n.ends"), 7000.0, 1e-9);
    EXPECT_NEAR(resistance(".subckt t p\nR1 p 0 {rr}\n.ends\n.subckt u p rr=2k\nX3 p t\n.ends\n.subckt s p rr=1k\nX2 p u\n.ends\nX1 a s"), 2000.0, 1e-9);
    // One subcircuit in two places
    const Solved both(".param rr=5k\n.subckt t p\nR1 p 0 {rr}\n.ends\n.subckt s p\n.param rr=3k\nX2 p t\n.ends\nI1 0 a 1\nX1 a s\nI2 0 b 1\nX2 b t");
    EXPECT_NEAR(both("a"), 3000.0, 1e-9);
    EXPECT_NEAR(both("b"), 5000.0, 1e-9);
}

// A name of an instance around hides the random definition of the global one:
// it is one number, not a new one for each use
TEST(ModelLibraries, ANameOfAnInstanceAroundIsNotDrawnAgain) {
    Real next = 0.0;
    RandomNumbers random;
    random.normal = [&] { return next += 1.0; };
    const Solved solved(".param rr={agauss(1k,1,1)}\n.subckt t p q\nR1 p q {rr}\nR2 q 0 {rr}\n.ends\n"
                        ".subckt s p q rr=2k\nX2 p q t\n.ends\nI1 0 a 1\nX1 a b s\nI2 0 c 1\nX2 c d t", random);
    EXPECT_NEAR(solved("a"), 4000.0, 1e-9);
    EXPECT_NEAR(solved("b"), 2000.0, 1e-9);
    EXPECT_GT(std::abs(solved("c") - 2.0 * solved("d")), 0.5);
}

TEST(ModelLibraries, ParamsIsAnotherSpellingOfParam) {
    EXPECT_NEAR(resistance(".params g=2k\n.subckt s p\n  .Params h={g*2}\nR1 p 0 {h}\n.ends\nX1 a s"), 4000.0, 1e-9);
    EXPECT_NEAR(resistance(".params f(x)='2*x'\nR1 a 0 {f(1k)}"), 2000.0, 1e-9);
}

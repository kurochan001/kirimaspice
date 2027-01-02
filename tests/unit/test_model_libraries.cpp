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
#include <vector>

#include "control_commands.hpp"
#include "kirimaspice/devices/capacitor.hpp"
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

// Rule 4: a .SUBCKT in the body of another

TEST(ModelLibraries, ADefinitionInsideASubcircuit) {
    const std::string inner = ".subckt t p\nR1 p 0 1k\n.ends t\n";
    EXPECT_NEAR(resistance(".subckt s p\n" + inner + "X2 p t\n.ends s\nX1 a s"), 1000.0, 1e-9);
    EXPECT_NEAR(resistance(".subckt s p\nX2 p T\n" + inner + ".ends\nX1 a s"), 1000.0, 1e-9);
    // It hides an outer one, in this body alone
    const std::string outer = ".subckt t p\nR1 p 0 3k\n.ends\n";
    EXPECT_NEAR(resistance(outer + ".subckt s p\n" + inner + "X2 p t\n.ends\nX1 a s"), 1000.0, 1e-9);
    EXPECT_NEAR(resistance(outer + ".subckt s p\n" + inner + "X2 p t\n.ends\nX1 a t"), 3000.0, 1e-9);
    EXPECT_NEAR(resistance(".subckt s p\n" + inner + "X2 p t\n.ends\n.subckt u p\n" + outer + "X2 p t\n.ends\nX1 a u"), 3000.0, 1e-9);
    // Also one of its own name, and one whose name a node has
    EXPECT_NEAR(resistance(".subckt s p\n.subckt s p\nR1 p 0 2k\n.ends\nX2 p s\n.ends\nX1 a s"), 2000.0, 1e-9);
    EXPECT_NEAR(resistance(".subckt s p\n.subckt t p t\nR1 p t 2k\n.ends\nX2 p t t t={1}\nR2 t 0 1k\n.ends\nX1 a s"), 3000.0, 1e-9);
    // The definitions beside it and those around it are known in it
    EXPECT_NEAR(resistance(".subckt s p\n.subckt v p\n.subckt w p\nX4 p t\n.ends\nX3 p w\n.ends\n" + inner + "X2 p v\n.ends\nX1 a s"), 1000.0, 1e-9);
}

TEST(ModelLibraries, ADefinitionInsideSeesParametersAndModelsButNoNodes) {
    EXPECT_NEAR(resistance(".subckt s p w=1k\n.param q={w+1}\n.subckt t p r=w\nR1 p n {r}\nR2 n 0 q\n.ends\nX2 p t\n.ends\nX1 a s w=3k"), 6001.0, 1e-9);
    // A parameter of the inner one is none of the outer one
    EXPECT_NEAR(resistance(".param q=1k\n.subckt s p\n.subckt t p\n.param q=3k\nR1 p 0 {q}\n.ends\nX2 p t\nR1 p 0 {3*q}\n.ends\nX1 a s"), 1500.0, 1e-9);
    const auto with_cards = [](const std::string& outer, const std::string& inner, const std::string& lines) {
        return Solved(".model rm r r=9k\n.subckt s p k=1\n" + outer + ".subckt t p k=5\n" + inner + "R1 p 0 rm\n.ends\nX2 p t\n.ends\n" + lines);
    };
    const std::string two = "I1 0 a 1\nX1 a s\nI2 0 b 1\nX2 b s k=3";
    EXPECT_NEAR(with_cards(".model rm r r=2k\n", "", two)("a"), 2000.0, 1e-9);
    // A card with the parameters of the outer instance, or in a branch of it
    const Solved each = with_cards(".model rm r r={k*1k}\n", "", two);
    EXPECT_NEAR(each("a"), 1000.0, 1e-9);
    EXPECT_NEAR(each("b"), 3000.0, 1e-9);
    const Solved branch = with_cards(".if (k==3)\n.model rm r r=4k\n.endif\n", "", two);
    EXPECT_NEAR(branch("a"), 9000.0, 1e-9);
    EXPECT_NEAR(branch("b"), 4000.0, 1e-9);
    // The inner card hides it, whether each of them is one of the instance or not
    for (const std::string outer : {".model rm r r=2k\n", ".model rm r r={k*1k}\n"}) {
        EXPECT_NEAR(with_cards(outer, ".model rm r r=7k\n", two)("b"), 7000.0, 1e-9) << outer;
        EXPECT_NEAR(with_cards(outer, ".model rm r r={k*1k}\n", two)("b"), 5000.0, 1e-9) << outer;
    }
    // The base of an AKO card, which ngspice-47 reads in its PSpice mode only
    EXPECT_NEAR(resistance(".subckt s p\n.model base r tc1=0 r=2k\n.subckt t p\n.model rm AKO:base r=6k\nR1 p 0 rm\n.ends\nX2 p t\n.ends\nX1 a s"),
                6000.0, 1e-9);
    // A node of the outer body is another one
    const Solved nodes("I1 0 a 1\nX1 a s\n.subckt s p\nR1 p n 1k\nR2 n 0 1k\n.subckt t p\nR1 p n 1k\nR2 n 0 3k\n.ends\nX2 n t\n.ends");
    EXPECT_NEAR(nodes("x1.n"), 800.0, 1e-9);
    EXPECT_NEAR(nodes("x1.x2.n"), 600.0, 1e-9);
}

// The instances inside go by their paths, as all do
TEST(ModelLibraries, CommandsReachIntoADefinitionInside) {
    const std::string circuit = "t\nV1 a 0 6\nX1 a s\nX2 a s\n.subckt s p\n.model rm r rsh=1k\n.subckt t p\nR1 p 0 rm l=1 w=1\n.ends\nX3 p t\n.ends\n";
    EXPECT_EQ(test::printed("op\nlet y = i(x1.x3.r1)\necho $&y", circuit), "0.006\n");
    // The card belongs to the instance of the outer one
    EXPECT_EQ(test::printed("altermod x1:rm rsh=3k\nop\nlet y = i(x1.x3.r1)\nlet z = i(x2.x3.r1)\necho $&y $&z", circuit), "0.002 0.006\n");
}

TEST(ModelLibraries, DefinitionsInsideThatAreRefused) {
    const std::string inner = ".subckt t p\nR1 p 0 1k\n.ends\n";
    EXPECT_EQ(error_of(".subckt s p\n" + inner + "X2 p t\n.ends\nX1 a t"),
              "9: Error parsing device 'X1': Subcircuit instance 'X1' references undefined subcircuit type 't'");
    EXPECT_EQ(error_of(".subckt s p\n.if (1)\n" + inner + ".endif\nX2 p t\n.ends\nX1 a s").substr(0, 53),
              "5: .SUBCKT t stands in an .IF block of the body of s:");
    EXPECT_EQ(error_of(".subckt s p\n" + inner + inner + "X2 p t\n.ends\nX1 a s"), "7: Subcircuit 's.t' is already defined");
    EXPECT_EQ(error_of(".subckt s p\n" + inner + "X1 a s"), "3: .SUBCKT s has no .ENDS");
    EXPECT_EQ(error_of(".subckt s p\n.subckt t p\nX3 p s\n.ends\nX2 p t\n.ends\nX1 a s").substr(0, 2), "5:");
}

// Rule 5: the spelling of values

TEST(ModelLibraries, QuotesInBraces) {
    const std::string q = ".param q=1k\n";
    EXPECT_NEAR(resistance(q + "R1 a 0 {\"q*2\"}"), 2000.0, 1e-9);
    EXPECT_NEAR(resistance(q + "R1 a 0 { 'q * 3' }"), 3000.0, 1e-9);
    EXPECT_NEAR(resistance(q + "R1 a 0 r={\"q*2\"} tc1={'0'}"), 2000.0, 1e-9);
    EXPECT_NEAR(resistance(q + ".model rm r r={\"q*2\"}\nR1 a 0 rm"), 2000.0, 1e-9);
    EXPECT_NEAR(resistance(q + ".subckt s p r={'q*2'}\nR1 p 0 {\"r+1\"}\n.ends\nX1 a s r={\"q*4\"}"), 4001.0, 1e-9);
    EXPECT_NEAR(resistance(".param q={\"1k*2\"}\nR1 a 0 {q}"), 2000.0, 1e-9);  // ngspice-47 refuses it here
    EXPECT_EQ(error_of(q + "R1 a 0 r=\"q*2\""), "4: Error parsing device 'R1': Invalid number format: '\"q*2\"' has no digits");
}

TEST(ModelLibraries, CommasBetweenValues) {
    const std::string line = "\nR1 a 0 rm l=2u w=1u";
    EXPECT_NEAR(resistance(".model rm r rsh=1k, narrow=0, tnom=27" + line), 2000.0, 1e-9);
    EXPECT_NEAR(resistance(".model rm r rsh=1k,narrow=0,tnom=27," + line), 2000.0, 1e-9);
    EXPECT_NEAR(resistance(".model rm r (rsh=1k, narrow=0, tnom=27, )" + line), 2000.0, 1e-9);
    EXPECT_NEAR(resistance(".model rm r(\n+ rsh={max(1k, 2)},\n+ narrow=0,\n+)" + line), 2000.0, 1e-9);
    EXPECT_NEAR(resistance(".model rm r rsh=1k, ; a comment" + line), 2000.0, 1e-9);
    EXPECT_NEAR(resistance(".model rm r rsh=1k\nR1 a 0 rm l=2u, w=1u,"), 2000.0, 1e-9);
    EXPECT_NEAR(resistance("R1 a 0 1k, tc1=0, m=2"), 500.0, 1e-9);
    EXPECT_NEAR(resistance(".param q=max(1k,2), w=3,\nR1 a 0 {q*w}"), 3000.0, 1e-9);
    EXPECT_NEAR(resistance(".param f(x,y)='x*y'\nR1 a 0 {f(1k, 2)}"), 2000.0, 1e-9);
    EXPECT_NEAR(resistance(".param q={1>0 ? max(1k, 2) : 3}, w=2\nR1 a 0 {q*w}"), 2000.0, 1e-9);
    // Behind a list the next word is no name; on .SUBCKT and X lines a comma stays an error
    EXPECT_EQ(error_of("R1 a 0 1k,2").substr(0, 59), "3: Error parsing device 'R1': Invalid number format: '1k,2'");
    EXPECT_EQ(error_of(".subckt s p r=1 w=1\nR1 p 0 {r*w}\n.ends\nX1 a s r=1k, w=2").substr(0, 29), "6: Error parsing device 'X1':");
}

// As outside of a Monte Carlo run, though this one has random numbers
TEST(ModelLibraries, ASigmaOfZeroIsNoVariation) {
    RandomNumbers random;
    random.normal = random.uniform = [] { return 0.75; };
    EXPECT_NEAR(resistance("R1 a 0 {agauss(1k,100,0)}", random), 1000.0, 1e-9);
    EXPECT_NEAR(resistance("R1 a 0 {gauss(1k,0.1,0)}", random), 1000.0, 1e-9);
    EXPECT_NEAR(resistance("R1 a 0 {agauss(1k,100,1)}", random), 1075.0, 1e-9);
    EXPECT_EQ(error_of("R1 a 0 {agauss(1k,100,-1)}"), "3: Error parsing device 'R1': agauss: sigma must be positive");
}

TEST(ModelLibraries, TheKindOfAControlledSource) {
    const std::string rest = "\nR2 b 0 1k\nI1 0 a 1m\nR1 a 0 1k\n";
    EXPECT_NEAR(Solved("E1 b 0 VCVS a 0 2" + rest)("b"), 2.0, 1e-9);
    EXPECT_NEAR(Solved("E1 b 0 vcvs value={3*v(a)}" + rest)("b"), 3.0, 1e-9);
    EXPECT_NEAR(Solved("G1 0 b vccs a 0 2m" + rest)("b"), 2.0, 1e-9);
    EXPECT_NEAR(Solved("G1 0 b VCCS cur='3m*v(a)'" + rest)("b"), 3.0, 1e-9);
    EXPECT_NEAR(Solved("V1 a c 0\nR3 c 0 1k\nF1 0 b cccs V1 2" + rest)("b"), 1.0, 1e-9);
    EXPECT_NEAR(Solved("V1 a c 0\nR3 c 0 1k\nH1 b 0 ccvs V1 2k" + rest)("b"), 1.0, 1e-9);
    // A node of that name, where the line needs the word
    EXPECT_NEAR(Solved("E1 b 0 vcvs 0 2\nR3 a vcvs 1\nR4 vcvs 0 1meg" + rest)("b"), 2.0, 3e-3);
}

// Rule 6: .OPTIONS SCALE

namespace {

const std::string kLevel1 = ".model nm nmos level=1 vto=0.3 kp=1e-4 cj=1e-3 is=1e-9 js=1e3 rsh=10\n";
const std::string kBsim4 = ".model nm nmos level=54 version=4.8 vth0=0.3 toxe=2n jss=1e3 jsd=1e3\n";

/// The current into a at v volts
Real current(const std::string& lines, const std::string& v = "1") {
    return -Solved("V1 a 0 " + v + "\nH1 sense 0 V1 1\n" + lines)("sense");
}

}  // namespace

TEST(ModelLibraries, ScaleOfTheSizesOfATransistor) {
    const std::string scale = ".options scale=1e-6\n", line = "M1 a a 0 0 nm w=2 l=1 ad=3 as=4 pd=5 ps=6 nrd=7 nrs=3\n";
    EXPECT_NEAR(current(scale + kLevel1 + line), 4.87983e-5, 1e-10);
    EXPECT_NEAR(current(scale + ".model nm nmos level=3 vto=0.3 kp=1e-4 js=1e3 rsh=10\n" + line), 4.87983e-5, 1e-10);
    EXPECT_NEAR(current(scale + ".model nm nmos level=8 version=3.3 vth0=0.3 tox=4n js=1e3\n" + line), 9.22140e-5, 1e-9);
    EXPECT_NEAR(current(scale + kBsim4 + line), 2.33743e-4, 1e-9);
    // The areas by the square: the junction of the drain, forward
    EXPECT_NEAR(current(scale + kLevel1 + "M1 a 0 0 0 nm w=2 l=1 ad=300 as=4", "-0.3"), -4.905486e-3, 1e-8);
    // The sizes that the line omits are in metres
    EXPECT_NEAR(current(".options scale=0.5\n" + kLevel1 + "M1 a a 0 0 nm"), 2.44839e-5, 1e-10);
    EXPECT_NEAR(current(".options scale=0.5\n" + kBsim4 + "M1 a a 0 0 nm"), 1.38747e-4, 1e-9);
    // The limits of cards for sizes are in metres too
    const std::string cards = ".model nm.1 nmos level=54 version=4.8 vth0=0.3 toxe=2n lmin=0.5u lmax=2u wmin=1u wmax=3u\n"
                              ".model nm.2 nmos level=54 version=4.8 vth0=0.6 toxe=2n lmin=2u lmax=20u wmin=1u wmax=3u\n";
    EXPECT_NEAR(current(scale + cards + "M1 a a 0 0 nm w=2 l=1"), 2.33740e-4, 1e-9);
}

TEST(ModelLibraries, ScaleOfResistorsAndCapacitors) {
    const std::string scale = ".options scale=1e-6\n", card = ".model rm r rsh=100 defw=4u\n";
    EXPECT_NEAR(resistance(scale + card + "R1 a 0 rm w=2 l=10"), 500.0, 1e-9);
    EXPECT_NEAR(resistance(scale + card + "R1 a 0 rm l=10"), 250.0, 1e-9);  // DEFW is in metres
    EXPECT_NEAR(resistance(scale + card + ".subckt s p w=1\nR1 p 0 rm w={w} l=10\n.ends\nX1 a s w=2"), 500.0, 1e-9);
    parser::NetlistParser parser;
    const auto parsed = parser.parse_string("t\n" + scale + ".model cm c cj=1e-3 cjsw=1e-9\nC1 a 0 cm w=2 l=10\nR1 a 0 1k\n.end\n");
    EXPECT_NEAR(std::dynamic_pointer_cast<devices::Capacitor>(parsed.circuit->get_device("C1"))->capacitance(), 4.4e-14, 1e-24);
}

TEST(ModelLibraries, TheOptionScale) {
    const std::string line = ".model rm r rsh=100 defw=4u\nR1 a 0 rm l=10\n";
    EXPECT_NEAR(resistance(line + ".options scale=1e-6"), 250.0, 1e-9);
    EXPECT_NEAR(resistance(".param u=1e-6\n" + line + ".options reltol=1e-4 scale={u}"), 250.0, 1e-9);
    // The last one counts, as of every option; ngspice-47 uses the first SCALE
    EXPECT_NEAR(resistance(".options scale=1e-3\n.options scale=1e-6\n" + line), 250.0, 1e-9);
    EXPECT_EQ(test::Commands("echo", "t\nV1 a 0 1\n.options scale=1e-3\n.options scale=1e-6\n" + line).messages,
              "Line 4: .OPTIONS SCALE is given again: 1e-6 is used in place of 0.001\n");
    EXPECT_EQ(error_of(line + ".options scale=0"), "5: .OPTIONS SCALE must be positive");
    EXPECT_EQ(error_of(line + ".options scale=-1"), "5: .OPTIONS SCALE must be positive");
}

TEST(ModelLibraries, ScaleOfADiodeOfSize) {
    const std::string line = "\nD1 a 0 dx w=2 l=3";
    EXPECT_NEAR(current(".options scale=1e-6\n.model dx d level=3 is=1e3 n=2 rs=1e-9 jsw=1e-3 xw=0.5" + line), 3.32536e-3, 1e-8);
    EXPECT_NEAR(current(".options scale=0.5\n.model dx d level=3 is=1e-9 n=2 rs=100 xw=1" + line), 7.20094e-3, 1e-8);
}

// Rule 7: cards

TEST(ModelLibraries, ResistorCard) {
    const auto of = [](const std::string& card, const std::string& line = "") {
        return resistance(".options temp=77\n.model rm r rsh=100 " + card + "\nR1 a 0 rm w=2u l=10u " + line);
    };
    EXPECT_NEAR(of("dw=0.05u"), 100.0 * 10.0 / 1.9, 1e-9);
    EXPECT_NEAR(of("dlr=0.1u"), 100.0 * 9.8 / 2.0, 1e-9);
    // NARROW and SHORT once, as in ngspice's manual; the program takes them for DW and DLR
    EXPECT_NEAR(of("dw=0.05u dlr=0.1u narrow=0.1u short=0.3u"), 100.0 * 9.5 / 1.8, 1e-9);
    EXPECT_NEAR(of("tc1r=1e-3 tc2r=2e-6"), 500.0 * 1.055, 1e-9);
    EXPECT_NEAR(of("tc1r=1e-3 tc2r=2e-6", "tc1=2e-3"), 500.0 * 1.105, 1e-9);
    EXPECT_EQ(test::Commands("echo", "t\nV1 a 0 1\n.model rm r rsh=100 tref=77\nR1 a 0 rm w=1u l=1u\n").messages,
              "Resistor model RM: tref is not used\n");
}

TEST(ModelLibraries, CapacitorCard) {
    const auto of = [](const std::string& card) {
        parser::NetlistParser parser;
        const auto parsed = parser.parse_string("t\nR1 a 0 1k\nC1 a 0 cm l=10u w=2u\n.model cm c " + card + "\n.end\n");
        return std::dynamic_pointer_cast<devices::Capacitor>(parsed.circuit->get_device("C1"))->capacitance();
    };
    EXPECT_NEAR(of("cox=1e-3"), 2e-14, 1e-24);
    EXPECT_NEAR(of("cox=1e-3 capsw=1e-9"), 4.4e-14, 1e-24);
}

// The type of a compact model that is not loaded
TEST(ModelLibraries, ACardOfAnUnknownTypeInABody) {
    const std::string body = "R9 a 0 1k\n.subckt s p\n.model mx some_cmc\nR1 p 0 1k\n.ends\n";
    EXPECT_NEAR(resistance(body), 1000.0, 1e-9);
    EXPECT_EQ(error_of(body + "X1 a s").substr(0, 38), "5: Unknown .MODEL device type: SOME_CM");
    EXPECT_EQ(error_of("R9 a 0 1k\n.model mx some_cmc").substr(0, 38), "4: Unknown .MODEL device type: SOME_CM");
}

// Rule 3, on the lines of elements and .MODEL cards
TEST(ModelLibraries, ExpressionsOfParametersWithoutBraces) {
    const auto of = [](const std::string& line, const std::string& card = "rsh=100") {
        return resistance(".model rm r " + card + "\n.subckt s p w=2 l=10\n.param sf=2\n" + line + "\n.ends\nX1 a s");
    };
    EXPECT_NEAR(of("R1 p 0 rm l=l/sf w=w"), 250.0, 1e-9);
    EXPECT_NEAR(of("R1 p 0 rm l=(l+2)*2 w=w"), 1200.0, 1e-9);
    EXPECT_NEAR(of("R1 p 0 rm l=max(l,3) w=-w*-1"), 500.0, 1e-9);
    EXPECT_NEAR(of("R1 p 0 r=l/sf"), 5.0, 1e-9);
    EXPECT_NEAR(of("R1 p 0 1k m=w*2"), 250.0, 1e-9);
    EXPECT_NEAR(resistance(".param q=50\n.model rm r(rsh=q*2 tc1=0)\nR1 a 0 rm l=5 w=2"), 250.0, 1e-9);
    EXPECT_NEAR(resistance(".param q=50\n.model rm r(tc1=0 rsh=max(q*2,1))\nR1 a 0 rm l=5 w=2"), 250.0, 1e-9);
    // Without a parameter, or with a name that is none, the text stays
    EXPECT_EQ(error_of("R1 a 0 r=20/4").substr(0, 60), "3: Error parsing device 'R1': Invalid number format: '20/4' ");
    EXPECT_EQ(error_of(".param q=1\nR1 a 0 r=q*z").substr(0, 59), "4: Error parsing device 'R1': Invalid number format: 'q*z' ");
    const auto messages = [](const std::string& lines) { return test::Commands("echo", "t\nV1 a 0 1\n" + lines).messages; };
    EXPECT_EQ(messages(".param on=1\n.model dx d rs=1 mfg=ON-Semi\nD1 a 0 dx\n"), "");
}

// R = 1k (1 + V) in series with 1k at 1 V: V = (sqrt(5) - 1)/2 at 27 C. The card
// and the sizes change nothing, wherever they stand.
TEST(ModelLibraries, AResistorByAnExpressionMayNameACard) {
    const std::string rest = "\nV1 a 0 1\nR2 a b 1k\n.options temp=77\n.model rm r rsh=100 tc1=5e-3 kf=1e-20\n";
    const std::string value = "r='1k*(1+v(b,0))'";
    const Real v = (std::sqrt(5.0) - 1.0) / 2.0;
    const std::vector<std::string> lines = {"rm l=1u w=2u " + value, value + " rm l=1u w=2u", "rm " + value,
                                            "rm l = 1u w = {1u + 1u} r = {1k*(1+v(b))}", "rm l=1u w=2u\n+ " + value,
                                            "l=1u w=2u rm\n+ " + value + " tc2=0"};
    for (const auto& line : lines) {
        EXPECT_NEAR(Solved("R1 b 0 " + line + rest)("b"), v, 1e-7) << line;
        EXPECT_EQ(test::Commands("echo", "t\nR1 b 0 " + line + rest).messages, "") << line;
    }
    // TC1 of the line, not that of the card: 1.05 (1 - V^2) = V, 3.68600e-4 A in ngspice-47
    EXPECT_NEAR(Solved(rest + "R1 b 0 rm l=1u w=2u " + value + " tc1=1e-3")("b"), (std::sqrt(5.41) - 1.0) / 2.1, 1e-7);
    EXPECT_NEAR(Solved("X1 b s w=3u" + rest + ".subckt s p w=1u\n.model rl r rsh=1\nR1 p 0 rl w={w} l=2u r='1k*(1+v(p))'\n.ends")("b"), v, 1e-7);
    // An expression of numbers is the value as on any line
    EXPECT_NEAR(resistance(".model rm r rsh=100 tc1=0\n.param q=2k\nR1 a 0 rm l=1u w=2u r='q*2'"), 4000.0, 1e-9);
    EXPECT_EQ(test::Commands("echo", "t\nR1 b 0 other " + value + rest).messages, "Line 2: R1: 'other' is not used\n");
}

TEST(ModelLibraries, DiodeOfLevel3) {
    const auto of = [](const std::string& card, const std::string& line) {
        return current(".model dx d is=1e-9 n=2 rs=100 " + card + "\nD1 a 0 dx " + line);
    };
    EXPECT_NEAR(of("level=3", "w=2 l=3"), 1.44019e-2, 1e-7);
    EXPECT_NEAR(of("level=3 jsw=1e-9 xw=0.5", "w=2 l=3"), 2.42588e-2, 1e-7);
    EXPECT_DOUBLE_EQ(of("level=3 jsw=1e-9 xw=0.5", "w=2 l=3 area=9 pj=50"), of("jsw=1e-9", "area=8.75 pj=12"));
    // Without W and L the diode of level 1. M counts once; ngspice-47 applies it twice to W and L.
    EXPECT_DOUBLE_EQ(of("level=3 jsw=1e-9", "area=2 pj=3"), of("level=1 jsw=1e-9", "area=2 pj=3"));
    EXPECT_NEAR(of("level=3", "w=2 l=3 m=2"), 2.0 * of("level=3", "w=2 l=3"), 1e-9);
    const auto messages = [](const std::string& card, const std::string& line) {
        return test::Commands("echo", "t\nV1 a 0 1\n.model dx d " + card + "\nD1 a 0 dx " + line + "\n").messages;
    };
    EXPECT_EQ(messages("level=3 xw=0.1 rs=1", "w=2 l=3"), "");
    EXPECT_EQ(messages("level=3 rs=1 xom=1 lm=1", "w=2 l=3"), "Diode model DX: lm is not used\nDiode model DX: xom is not used\n");
    EXPECT_EQ(messages("level=3 rs=1", "w=2"), "Line 4: D1: 'W without L' is not used\n");
    EXPECT_EQ(error_of(".model dx d level=3 xw=-3\nD1 a 0 dx w=2 l=3").substr(0, 39), "4: Error parsing device 'D1': D1: W and");
}

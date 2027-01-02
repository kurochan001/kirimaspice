// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The choice among the cards nch.1, nch.2, ... of a process by the size of the
// transistor. Which card a size takes agrees with runs of ngspice-47
// (2026-12-25), except where a test says so.

#include <gtest/gtest.h>

#include <string>

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/devices/mosfet_bsim3.hpp"
#include "kirimaspice/devices/mosfet_bsim4.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"

using namespace kirimaspice;

namespace {

std::string card(const std::string& name, const std::string& limits, double vth0, int level = 14) {
    return ".model " + name + " nmos level=" + std::to_string(level) + " " + limits +
           " vth0=" + std::to_string(vth0) + "\n";
}

// Two lengths, and a wide transistor of any length
const std::string kCards = card("nch.1", "lmin=1u lmax=2u wmin=1u wmax=10u", 0.31) +
                           card("nch.2", "lmin=2u lmax=4u wmin=1u wmax=10u", 0.32) +
                           card("nch.3", "lmin=1u lmax=4u wmin=10u wmax=100u", 0.33);

// VTH0 of the transistor, which says which card it took
double vth0(const std::string& body, const std::string& device = "M1") {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string("t\nVD d 0 1\nVG g 0 1\n" + body + ".op\n.end\n");
    parsed.circuit->expand_all_subcircuits();
    const auto found = parsed.circuit->get_device(device);
    if (const auto* m = dynamic_cast<const devices::MOSFET_BSIM4_N*>(found.get())) return m->params().vth0;
    if (const auto* m = dynamic_cast<const devices::MOSFET_BSIM3_N*>(found.get())) return m->params().vth0;
    throw std::runtime_error("no BSIM transistor " + device);
}

double of_size(const std::string& size, const std::string& cards = kCards) {
    return vth0("M1 d g 0 0 nch " + size + "\n" + cards);
}

std::string message(const std::string& body) {
    try {
        vth0(body);
    } catch (const std::exception& e) {
        return e.what();
    }
    return {};
}

}  // namespace

TEST(BinnedModels, TheSizeChoosesTheCard) {
    EXPECT_DOUBLE_EQ(of_size("L=1.5u W=5u"), 0.31);
    EXPECT_DOUBLE_EQ(of_size("L=3u W=5u"), 0.32);
    EXPECT_DOUBLE_EQ(of_size("L=3u W=50u"), 0.33);
    EXPECT_DOUBLE_EQ(of_size("L={1.5u*2} W={2u+1u}"), 0.32);
    EXPECT_DOUBLE_EQ(of_size("L=3u W=5u M=4"), 0.32);  // M does not count
}

// A size on a common limit takes the card that starts there. ngspice-47 takes
// the card that the netlist gives last, which is the same card in the usual
// order; here the order makes no difference.
TEST(BinnedModels, LimitsBelongToTheCardThatStartsThere) {
    EXPECT_DOUBLE_EQ(of_size("L=1u W=1u"), 0.31);
    EXPECT_DOUBLE_EQ(of_size("L=2u W=5u"), 0.32);
    EXPECT_DOUBLE_EQ(of_size("L=1.5u W=10u"), 0.33);
    EXPECT_DOUBLE_EQ(of_size("L=4u W=5u"), 0.32);
    const std::string reversed = card("nch.2", "lmin=2u lmax=4u wmin=1u wmax=10u", 0.32) +
                                 card("nch.1", "lmin=1u lmax=2u wmin=1u wmax=10u", 0.31);
    EXPECT_DOUBLE_EQ(of_size("L=2u W=5u", reversed), 0.32);
    // Ranges that overlap a little, as rounded limits do
    const std::string overlapping = card("nch.1", "lmin=1u lmax=2.01u wmin=1u wmax=10u", 0.31) +
                                    card("nch.2", "lmin=1.99u lmax=4u wmin=1u wmax=10u", 0.32);
    EXPECT_DOUBLE_EQ(of_size("L=2u W=5u", overlapping), 0.32);
    EXPECT_DOUBLE_EQ(of_size("L=1.98u W=5u", overlapping), 0.31);
}

// Of several cards that hold a size the last one of the netlist counts, whatever
// their numbers, as in ngspice-47 (run 2027-01-02)
TEST(BinnedModels, TheLastCardOfTheNetlistCounts) {
    const std::string narrow_short = "lmin=1u lmax=2u wmin=1u wmax=5u", narrow_long = "lmin=2u lmax=4u wmin=1u wmax=5u",
                      wide_short = "lmin=1u lmax=2u wmin=5u wmax=10u", wide_long = "lmin=2u lmax=4u wmin=5u wmax=10u";
    const std::string down = card("nch.1", wide_long, 0.34) + card("nch.2", wide_short, 0.33) +
                             card("nch.3", narrow_long, 0.32) + card("nch.4", narrow_short, 0.31);
    EXPECT_DOUBLE_EQ(of_size("L=2u W=5u", down), 0.31);
    EXPECT_DOUBLE_EQ(of_size("L=2u W=7u", down), 0.33);
    EXPECT_DOUBLE_EQ(of_size("L=3u W=5u", down), 0.32);
    const std::string mixed = card("nch.10", narrow_long, 0.32) + card("nch.9", wide_long, 0.34) +
                              card("nch.2", narrow_short, 0.31) + card("nch.1", wide_short, 0.33);
    EXPECT_DOUBLE_EQ(of_size("L=2u W=5u", mixed), 0.33);
    EXPECT_DOUBLE_EQ(of_size("L=2u W=3u", mixed), 0.31);
    EXPECT_DOUBLE_EQ(of_size("L=3u W=5u", mixed), 0.34);
    // The limits reach 1 nm further
    EXPECT_DOUBLE_EQ(of_size("L=2.0009u W=3u", mixed), 0.31);
    EXPECT_DOUBLE_EQ(of_size("L=2.0011u W=3u", mixed), 0.32);
}

// The order is that of the lines, also where each instance reads some of the
// cards with its own parameters
TEST(BinnedModels, OrderOfCardsInASubcircuit) {
    const auto inside = [](const std::string& cards) {
        return vth0("X0 0 0 cell k=0.01\nX1 d g cell\n.subckt cell d g k=0\nM1 d g 0 0 nch L=2u W=5u\n" + cards + ".ends\n",
                    "X1.M1");
    };
    const std::string first = card("nch.1", "lmin=1u lmax=2u wmin=1u wmax=10u", 0.31);
    const std::string second = card("nch.2", "lmin=2u lmax=4u wmin=1u wmax=10u", 0.32);
    const std::string own_first = ".model nch.1 nmos level=14 lmin=1u lmax=2u wmin=1u wmax=10u vth0={0.31+k}\n";
    const std::string own_second = ".model nch.2 nmos level=14 lmin=2u lmax=4u wmin=1u wmax=10u vth0={0.32+k}\n";
    EXPECT_DOUBLE_EQ(inside(own_first + second), 0.32);
    EXPECT_DOUBLE_EQ(inside(first + own_second), 0.32);
    EXPECT_DOUBLE_EQ(inside(own_second + first), 0.31);
    EXPECT_DOUBLE_EQ(inside(second + own_first), 0.31);
}

TEST(BinnedModels, ANanometreOutsideIsAccepted) {
    EXPECT_DOUBLE_EQ(of_size("L=0.9995u W=5u"), 0.31);
    EXPECT_DOUBLE_EQ(of_size("L=4.0005u W=5u"), 0.32);
    // Within the first card, and within a nanometre of the second
    EXPECT_DOUBLE_EQ(of_size("L=1.9995u W=5u"), 0.31);
    const std::string body = "M1 d g 0 0 nch L=0.998u W=5u\n" + kCards;
    EXPECT_NE(message(body).find("none of its cards (nch.1, nch.2, nch.3) is for L=9.98e-07 and W=5e-06"),
              std::string::npos) << message(body);
}

TEST(BinnedModels, WidthOfOneFinger) {
    // W is the width of all fingers, and WNFLAG=1 divides it by NF
    EXPECT_DOUBLE_EQ(of_size("L=1.5u W=20u NF=4"), 0.33);
    EXPECT_DOUBLE_EQ(of_size("L=1.5u W=20u NF=4", kCards + ".options wnflag=0\n"), 0.33);
    EXPECT_DOUBLE_EQ(of_size("L=1.5u W=20u NF=4", kCards + ".options wnflag=1\n"), 0.31);
}

TEST(BinnedModels, NamesOfCards) {
    // A card of just that name goes first, whatever its limits
    EXPECT_DOUBLE_EQ(of_size("L=1.5u W=5u", kCards + card("nch", "", 0.4)), 0.4);
    // and a card named with its number is taken for any size
    EXPECT_DOUBLE_EQ(vth0("M1 d g 0 0 nch.2 L=1.5u W=5u\n" + kCards), 0.32);
    // Only a number after the last dot counts; case does not
    EXPECT_DOUBLE_EQ(vth0("M1 d g 0 0 Nch L=3u W=5u\n" + card("NCH.02", "lmin=1u lmax=4u wmin=1u wmax=9u", 0.5) +
                          card("nch.a", "lmin=1u lmax=4u wmin=1u wmax=9u", 0.6) +
                          card("nch.2x", "lmin=1u lmax=4u wmin=1u wmax=9u", 0.7)), 0.5);
    EXPECT_DOUBLE_EQ(vth0("M1 d g 0 0 a.b L=3u W=5u\n" + card("a.b.1", "lmin=1u lmax=4u wmin=1u wmax=9u", 0.5)), 0.5);
}

TEST(BinnedModels, Bsim3AndThreeTerminals) {
    const std::string cards = card("nch.1", "lmin=1u lmax=2u wmin=1u wmax=10u", 0.31, 8) +
                              card("nch.2", "lmin=2u lmax=4u wmin=1u wmax=10u", 0.32, 49);
    EXPECT_DOUBLE_EQ(of_size("L=1.5u W=5u", cards), 0.31);
    EXPECT_DOUBLE_EQ(of_size("L=3u W=5u", cards), 0.32);
    EXPECT_DOUBLE_EQ(vth0("M1 d g 0 nch L=3u W=5u\n" + cards), 0.32);  // the bulk is the source
}

TEST(BinnedModels, Errors) {
    EXPECT_NE(message("M1 d g 0 0 nch W=5u\n" + kCards).find("needs L and W"), std::string::npos);
    EXPECT_NE(message("M1 d g 0 0 nch L=2u\n" + kCards).find("needs L and W"), std::string::npos);
    // A card without all four limits is for no size
    EXPECT_NE(message("M1 d g 0 0 nch L=2u W=2u\n" + card("nch.1", "lmin=1u lmax=9u wmin=1u", 0.3))
                  .find("LMIN, LMAX, WMIN and WMAX"), std::string::npos);
}

// The cards of a .SUBCKT, by size or not, hide those of the netlist
TEST(BinnedModels, CardsOfASubcircuit) {
    const auto inside = [](const std::string& global, const std::string& local, const std::string& size) {
        return "X1 d g cell\n" + global + ".subckt cell d g\nM1 d g 0 0 nch " + size + "\n" + local + ".ends\n";
    };
    const std::string one = card("nch", "", 0.4);
    const std::string own = card("nch.1", "lmin=1u lmax=2u wmin=1u wmax=10u", 0.51);
    EXPECT_DOUBLE_EQ(vth0(inside(kCards, "", "L=3u W=5u"), "X1.M1"), 0.32);
    EXPECT_DOUBLE_EQ(vth0(inside(kCards, one, "L=1.5u W=5u"), "X1.M1"), 0.4);
    EXPECT_DOUBLE_EQ(vth0(inside(one, own, "L=1.5u W=5u"), "X1.M1"), 0.51);
    EXPECT_DOUBLE_EQ(vth0(inside(kCards, own, "L=1.5u W=5u"), "X1.M1"), 0.51);
    EXPECT_NE(message(inside(kCards, own, "L=3u W=5u")).find("none of its cards (nch.1)"), std::string::npos);
    EXPECT_NE(message(inside(one, own, "L=3u W=5u")).find("none of its cards (nch.1)"), std::string::npos);
}

TEST(BinnedModels, SizeFromTheInstance) {
    const std::string body = "X1 d g cell ll=1.5u v=0.61\nX2 d g cell ll=3u v=0.62\n"
                             ".subckt cell d g ll=1u v=0.1\nM1 d g 0 0 nch L={ll} W=5u\n"
                             ".model nch.1 nmos level=14 lmin=1u lmax=2u wmin=1u wmax=10u vth0={v}\n"
                             ".model nch.2 nmos level=14 lmin=2u lmax=4u wmin=1u wmax=10u vth0={v+0.1}\n.ends\n";
    EXPECT_DOUBLE_EQ(vth0(body, "X1.M1"), 0.61);
    EXPECT_DOUBLE_EQ(vth0(body, "X2.M1"), 0.72);
}

// The names of cards are found without regard to case, and a card that the
// netlist defines again keeps its first definition
TEST(BinnedModels, TableOfCardsIgnoresCase) {
    parser::NetlistParser parser;
    const auto parsed = parser.parse_string("t\nR1 a 0 1\n" + card("Nch.1", "", 0.3) + card("NCH.1", "", 0.4) +
                                            ".op\n.end\n");
    EXPECT_EQ(parsed.config.models.size(), 1u);
    ASSERT_NE(parsed.config.find_model("nCH.1"), nullptr);
    EXPECT_DOUBLE_EQ(parsed.config.find_model("nCH.1")->params.at("vth0"), 0.3);
}

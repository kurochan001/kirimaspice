// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/unit/test_temperature_values.cpp
// TEMPER, the temperature of the circuit in degrees Celsius, in the values
// of a netlist: .PARAM, elements, .MODEL, the arguments of X, .FUNC and .IF.
// The values belong to the temperature at which the netlist is read, and
// SimulationConfig::read_at_temperature reads it for another one.
#include <gtest/gtest.h>

#include "kirimaspice/circuit/behavioral_lines.hpp"
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/devices/resistor.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace kirimaspice;

namespace {

parser::NetlistParseResult read(const std::string& body, const std::unordered_map<std::string, Real>& given = {},
                                const RandomNumbers& random = {}) {
    auto parsed = parser::NetlistParser().parse_string("temperature\n" + body + "\n.end\n", given, random);
    parsed.circuit->set_simulation_config(&parsed.config);
    parsed.circuit->expand_all_subcircuits();
    return parsed;
}

Real voltage(const circuit::CircuitGraph& circuit, const SimulationConfig& config, const std::string& node = "a") {
    DenseVector solution;
    SolverStats stats;
    EXPECT_EQ(solvers::DCSolver(circuit, config).solve(solution, stats), ConvergenceStatus::SUCCESS);
    return solution.at(circuit.get_node_id(node) - 1);
}

/// v(a) over the points of the netlist's .DC line
std::vector<Real> sweep(const std::string& body) {
    auto parsed = read(body);
    DCSweepResult result;
    EXPECT_EQ(solvers::DCSolver(*parsed.circuit, parsed.config).solve_sweep(parsed.config.dc_sweep, result),
              ConvergenceStatus::SUCCESS);
    std::vector<Real> values;
    for (const auto& point : result.points) {
        values.push_back(point.node_voltages.at(parsed.circuit->get_node_id("a") - 1));
    }
    return values;
}

void expect_near(const std::vector<Real>& values, const std::vector<Real>& expected, const std::string& body) {
    ASSERT_EQ(values.size(), expected.size()) << body;
    for (std::size_t k = 0; k < values.size(); ++k) {
        EXPECT_NEAR(values[k], expected[k], 1e-6 * std::abs(expected[k])) << body << "\npoint " << k;
    }
}

// 1 mA through a resistance, or a source: v(a) at 27, 77 and 127 C
const std::vector<std::pair<std::string, std::vector<Real>>> kValues = {
    {".param rt='1k*(1+0.01*(temper-27))'\nI1 0 a 1m\nR1 a 0 {rt}", {1.0, 1.5, 2.0}},
    {".param r2={rt*2} rt={1k*(1+0.01*(Temper-27))}\nI1 0 a 1m\nR1 a 0 {r2}", {2.0, 3.0, 4.0}},
    {"I1 0 a 1m\nR1 a 0 {TEMPER*100}", {2.7, 7.7, 12.7}},
    {"I1 0 a 1m\nR1 a 0 r='temper*100'", {2.7, 7.7, 12.7}},
    {"V1 a 0 {temper/100}\nR1 a 0 1k", {0.27, 0.77, 1.27}},
    {"I1 0 a DC {temper*1u}\nR1 a 0 1k", {0.027, 0.077, 0.127}},
    {".func ft(x) {x*temper}\nI1 0 a 1m\nR1 a 0 {ft(10)}", {0.27, 0.77, 1.27}},
    {".subckt s p q r=1\nR1 p q {r}\n.ends\nI1 0 a 1m\nX1 a 0 s r={temper*10}", {0.27, 0.77, 1.27}},
    {".subckt s p q\n.param r={temper*k}\nR1 p q {r}\n.ends\n.param k=10\nI1 0 a 1m\nX1 a 0 s", {0.27, 0.77, 1.27}},
    {"I1 0 a 1m\n.if (temper > 100)\nR1 a 0 1k\n.else\nR1 a 0 2k\n.endif", {2.0, 2.0, 1.0}},
    {"I1 0 a 1m\nR1 a 0 1k\n.if (temper > 100)\nR2 a 0 1k\n.endif", {1.0, 1.0, 0.5}},
    // TC1 acts beside it, from TNOM = 27 C
    {"I1 0 a 1m\nR1 a 0 {temper*100} tc1=0.01", {2.7, 11.55, 25.4}},
    // An expression that reads the solution takes the parameter and TEMPER
    {".param k={temper/27}\nV1 b 0 1\nB1 a 0 V=k*V(b)+temper/100", {1.27, 77 / 27.0 + 0.77, 127 / 27.0 + 1.27}},
    // ngspice-47 (run 2026-12-24) for 77 and 127 C
    {".model dm D(IS='1e-14*(1+0.1*(temper-27))' N=1)\nI1 0 a 1m\nD1 a 0 dm", {0.6551190, 0.5113309, 0.3911350}},
};

}  // namespace

TEST(TemperatureValues, EveryValueReadsTheTemperatureOfTheCircuit) {
    constexpr Real kCelsius[] = {27.0, 77.0, 127.0};
    for (const auto& [body, expected] : kValues) {
        std::vector<Real> by_option, by_temp, again;
        const auto first = read(body);
        ASSERT_TRUE(first.config.read_at_temperature) << body;
        for (const Real celsius : kCelsius) {
            // The line with the temperature stands after the values
            const auto option = read(body + "\n.options temp=" + std::to_string(celsius));
            by_option.push_back(voltage(*option.circuit, option.config));
            auto temp = read(body + "\n.temp " + std::to_string(celsius) + " 0");
            temp.config.temperature = temp.config.temp_sweep.temperatures.front();
            by_temp.push_back(voltage(*temp.circuit, temp.config));
            const auto other = first.config.read_at_temperature(core::celsius_to_kelvin(celsius));
            again.push_back(voltage(*other.circuit, *other.config));
        }
        expect_near(by_option, expected, body);
        expect_near(by_temp, expected, body);
        expect_near(again, expected, body);
        expect_near(sweep(body + "\n.dc temp 27 127 50"), expected, body);
    }
}

// The sweep of TEMP inside and outside that of a source
TEST(TemperatureValues, NestedSweeps) {
    const std::string body = "V1 b 0 1\nR1 b a 1k\nR2 a 0 {10*temper}\n";
    const auto exact = [](Real volts, Real celsius) { return volts * celsius / (100 + celsius); };
    expect_near(sweep(body + ".dc V1 1 2 1 temp 25 100 75"),
                {exact(1, 25), exact(2, 25), exact(1, 100), exact(2, 100)}, "V1 inside");
    expect_near(sweep(body + ".dc temp 25 100 75 V1 1 2 1"),
                {exact(1, 25), exact(1, 100), exact(2, 25), exact(2, 100)}, "TEMP inside");
}

// A thermostat: between its thresholds a switch keeps the state that it had
// at the temperature before, as in ngspice-47 with such a control voltage
TEST(TemperatureValues, ASweepKeepsTheStateOfASwitch) {
    const std::string body = "Vc c 0 {temper/100}\nV1 b 0 1\nR1 b a 1k\nS1 a 0 c 0 sw %s\n"
                             ".model sw SW(VT=0.5 VH=0.2 RON=1k ROFF=1g)\n.dc temp %s";
    const auto swept = [&](const std::string& state, const std::string& range) {
        std::string text = body;
        text.replace(text.find("%s"), 2, state);
        text.replace(text.find("%s"), 2, range);
        return sweep(text);
    };
    const Real off = 1e9 / (1e9 + 1e3);
    expect_near(swept("off", "20 80 20"), {off, off, off, 0.5}, "warmer");
    expect_near(swept("off", "80 20 -20"), {0.5, 0.5, 0.5, off}, "colder");
    expect_near(swept("on", "40 60 20"), {0.5, 0.5}, "between the thresholds");
    // Each inner sweep starts in the state of the line
    expect_near(swept("off", "40 80 20 V1 1 2 1"), {off, off, 0.5, 2 * off, 2 * off, 1.0}, "inner sweep");
}

// A sweep has one set of nodes
TEST(TemperatureValues, ASweepCannotChangeTheNodes) {
    auto parsed = read("V1 a 0 1\n.if (temper > 50)\nR1 a b 1k\nR2 b 0 1k\n.else\nR1 a 0 1k\n.endif\n.dc temp 0 100 100");
    DCSweepResult result;
    EXPECT_EQ(solvers::DCSolver(*parsed.circuit, parsed.config).solve_sweep(parsed.config.dc_sweep, result),
              ConvergenceStatus::NUMERICAL_ERROR);
}

// The library's sweep over a list of temperatures: that of the transient
// reads the netlist for each, that of the operating point names the other way
TEST(TemperatureValues, ListsOfTemperatures) {
    const auto parsed = read("I1 0 a 1m\nR1 a 0 {temper*100}\nC1 a 0 1p\n.temp 27 77 127");
    solvers::TransientTemperatureSweepResult transient;
    ASSERT_EQ(solvers::TransientSolver(*parsed.circuit, parsed.config).solve_temp_sweep(0.0, 1e-9, 1e-10, transient),
              ConvergenceStatus::SUCCESS);
    std::vector<Real> last;
    for (const auto& point : transient.points) {
        last.push_back(point.result.timepoints.back().node_voltages.at(parsed.circuit->get_node_id("a") - 1));
    }
    expect_near(last, {2.7, 7.7, 12.7}, "transient");
    TemperatureSweepResult points;
    EXPECT_EQ(solvers::DCSolver(*parsed.circuit, parsed.config).solve_temp_sweep(points),
              ConvergenceStatus::NUMERICAL_ERROR);
}

// A resistance of the temperature alone is a resistor, with its noise and
// its sensitivity, not a source given by an expression
TEST(TemperatureValues, AResistorStaysAResistor) {
    const auto parsed = read(".options temp=50\nR1 a 0 R='10*temper'\nV1 a 0 1");
    const auto resistor = std::dynamic_pointer_cast<devices::Resistor>(parsed.circuit->get_device("R1"));
    ASSERT_NE(resistor, nullptr);
    EXPECT_EQ(resistor->get_parameter("resistance"), 500.0);
}

// Only values need the netlist read again: expressions that read the
// solution follow the temperature by themselves
TEST(TemperatureValues, WhichNetlistsAreReadAgain) {
    const auto reads = [](const std::string& body) {
        return circuit::values_read_temperature(circuit::behavioral_lines("title temper\n" + body + "\n"));
    };
    for (const auto* body : {"R1 a 0 1k", "* temper\nR1 a 0 1k", "B1 a 0 V=temper*V(b)", "R1 a 0 R={temper*V(b)}",
                             "V1 a 0 1\nB1 b 0 V=V(temper)", "E1 a 0 LAPLACE {V(b)*temper} {1/(1+s)}",
                             "E1 a 0 FREQ {V(b)*temper} (0,0,0)", "R1 a 0 {temperature}"}) {
        EXPECT_FALSE(reads(body)) << body;
    }
    for (const auto* body : {"R1 a 0 {temper}", ".param k=TEMPER", "B1 a 0 V=V(b) tc1={temper/1k}", "E1 a 0 LAPLACE {V(b)} {1/(1+s*temper)}",
                             "E1 a 0 FREQ {V(b)} (0,{temper/10},0)", ".model dm D(IS={1f*temper})", ".if (temper>20)", ".func f(x) {x*temper}"}) {
        EXPECT_TRUE(reads(body)) << body;
    }
    EXPECT_FALSE(read("B1 a 0 V=temper\nR1 a 0 1k").config.read_at_temperature);
}

// The name is that of the temperature: ngspice-47 gives the temperature too
// where a .PARAM line defines it (run 2026-12-24). Given from outside, as by
// .STEP PARAM TEMPER, it sets the temperature of the circuit.
TEST(TemperatureValues, TheNameIsTaken) {
    const auto defined = read(".param temper=5\nI1 0 a 1m\nR1 a 0 {temper*100}\n.options temp=50");
    EXPECT_NEAR(voltage(*defined.circuit, defined.config), 5.0, 1e-6);
    for (const auto* body : {"I1 0 a 1m\nR1 a 0 {temper*100}\n.temp 27", "I1 0 a 1m\nB1 a 0 I=V(a)/temper/100"}) {
        const auto given = read(body, {{"temper", 50.0}});
        EXPECT_NEAR(given.config.temperature, 323.15, 1e-9);
        EXPECT_NEAR(voltage(*given.circuit, given.config), 5.0, 1e-6) << body;
    }
}

// One run of a Monte Carlo analysis has the same parts at every temperature
TEST(TemperatureValues, RandomNumbersAreThoseOfTheFirstReading) {
    int drawn = 0;
    RandomNumbers random;
    random.normal = [&] { return static_cast<Real>(++drawn); };
    random.uniform = [&] { return 0.1 * ++drawn; };
    const auto first = read(".param r=agauss(100,1,1)\n.subckt s p q\nR2 p q {agauss(temper,1,1)}\n.ends\n"
                            "V1 a 0 1\nR1 a 0 {r}\nX1 a 0 s", {}, random);
    const auto value = [](const circuit::CircuitGraph& circuit, const std::string& name) {
        return circuit.get_device(name)->get_parameter("resistance").value();
    };
    const int numbers = drawn;
    ASSERT_GE(numbers, 2);
    const auto warm = first.config.read_at_temperature(core::celsius_to_kelvin(77.0));
    EXPECT_EQ(drawn, numbers);
    EXPECT_EQ(value(*warm.circuit, "R1"), value(*first.circuit, "R1"));
    EXPECT_NEAR(value(*warm.circuit, "X1.R2") - value(*first.circuit, "X1.R2"), 50.0, 1e-9);
}

// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/unit/test_mutual_inductance.cpp
#include <gtest/gtest.h>
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/inductor.hpp"
#include "kirimaspice/devices/mutual_inductance.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/core/types.hpp"
#include <fstream>
#include <sstream>
#include <cmath>
#include <algorithm>
#include <vector>
#include "source_path.hpp"

using namespace kirimaspice;
using namespace kirimaspice::parser;
using namespace kirimaspice::solvers;

// ========================================
// Test 1: MutualInductance Construction
// ========================================
TEST(MutualInductanceTest, Construction) {
    std::string netlist = R"(Mutual Inductance Construction Test
L1 1 0 1mH
L2 2 0 4mH
K1 L1 L2 0.9
Vin 1 0 DC 1.0
R1 2 0 1k
.end
)";

    NetlistParser parser;
    auto result = parser.parse_string(netlist);
    auto& circuit = result.circuit;

    EXPECT_EQ(circuit->num_devices(), 5);  // L1, L2, K1, Vin, R1 = 5 devices

    // Check that mutual inductance was added
    auto mutual = circuit->get_device("K1");
    EXPECT_NE(mutual, nullptr);
    EXPECT_EQ(mutual->type(), DeviceType::MUTUAL_INDUCTANCE);
}

TEST(MutualInductanceTransient, CoupledStepDoesNotCrash) {
    // Simple coupled inductors driven by a step, should run with mutual term enabled.
    std::string netlist = R"(* Coupled inductors transient smoke test
V1 in 0 DC 0 PULSE(0 1 0 1n 1n 5n 10n)
L1 in n1 1e-6
L2 out 0 1e-6
K1 L1 L2 0.9
Rload out 0 1k
.TRAN 0.5n 20n
.END
)";

    parser::NetlistParser parser;
    auto parsed = parser.parse_string(netlist);
    auto& circuit = parsed.circuit;

    SimulationConfig cfg = parsed.config;
    cfg.transient.use_adaptive_timestep = false;
    cfg.transient.initial_step = 0.5e-9;
    cfg.transient.max_step = 0.5e-9;

    solvers::TransientSolver solver(*circuit, cfg);
    auto result = solver.solve(0.0, 20e-9, 0.5e-9);

    EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS);
    EXPECT_GT(result.timepoints.size(), 10u);
}

TEST(MutualInductanceTransient, CrossConductanceMatchesBEModel) {
    // Verify that transient stamp adds off-diagonal conductance ±M/det and adjusts self terms.
    std::string netlist = R"(Mutual stamp check
L1 n1 0 1u
L2 n2 0 2u
K1 L1 L2 0.8
.end
)";

    parser::NetlistParser parser_local;
    auto parsed = parser_local.parse_string(netlist);
    auto& circuit = parsed.circuit;

    auto mut = circuit->get_device("K1");
    auto ind1 = circuit->get_device("L1");
    auto ind2 = circuit->get_device("L2");
    ASSERT_NE(mut, nullptr);
    ASSERT_NE(ind1, nullptr);
    ASSERT_NE(ind2, nullptr);

    Real L1 = dynamic_cast<devices::Inductor*>(ind1.get())->inductance();
    Real L2 = dynamic_cast<devices::Inductor*>(ind2.get())->inductance();
    Real M = dynamic_cast<devices::MutualInductance*>(mut.get())->mutual_inductance();

    Real dt = 1e-9;
    Real det = L1 * L2 - M * M;
    Real g11_target = dt * L2 / det;
    Real g22_target = dt * L1 / det;
    Real g12_target = -dt * M / det;

    MNASystem mna;
    mna.resize(circuit->num_nodes(), circuit->get_voltage_sources().size());
    DenseVector zeros(mna.num_nodes, 0.0);

    // Stamp inductors then mutual term
    ind1->stamp_transient(mna, zeros, dt, IntegrationMethod::BACKWARD_EULER, nullptr, nullptr);
    ind2->stamp_transient(mna, zeros, dt, IntegrationMethod::BACKWARD_EULER, nullptr, nullptr);
    mut->stamp_transient(mna, zeros, dt, IntegrationMethod::BACKWARD_EULER, nullptr, nullptr);

    auto get_g = [&](int r, int c) {
        Real sum = 0.0;
        for (std::size_t i = 0; i < mna.G.rows.size(); ++i) {
            if (static_cast<int>(mna.G.rows[i]) == r && static_cast<int>(mna.G.cols[i]) == c) {
                sum += mna.G.values[i];
            }
        }
        return sum;
    };

    int n1 = static_cast<int>(circuit->get_node_id("n1") - 1);
    int n2 = static_cast<int>(circuit->get_node_id("n2") - 1);

    // Self conductances should match coupled model
    EXPECT_NEAR(get_g(n1, n1), g11_target, 1e-9);
    EXPECT_NEAR(get_g(n2, n2), g22_target, 1e-9);

    // Cross VCCS terms
    EXPECT_NEAR(get_g(n1, n2), g12_target, 1e-9);
    EXPECT_NEAR(get_g(n2, n1), g12_target, 1e-9);
}

namespace {
struct RefPoint { Real t; Real v; };

std::vector<RefPoint> load_reference(const std::string& path) {
    std::ifstream ifs(kirimaspice::test::source_path(path));
    if (!ifs) return {};
    std::vector<RefPoint> out;
    std::string line;
    while (std::getline(ifs, line)) {
        std::istringstream iss(line);
        Real t, v;
        if (iss >> t >> v) out.push_back({t, v});
    }
    return out;
}

Real interp_ref(const std::vector<RefPoint>& pts, Real t) {
    if (pts.empty()) return 0.0;
    if (t <= pts.front().t) return pts.front().v;
    if (t >= pts.back().t) return pts.back().v;
    auto it = std::lower_bound(pts.begin(), pts.end(), t,
        [](const RefPoint& p, Real tv){ return p.t < tv; });
    const auto& p1 = *(it - 1);
    const auto& p2 = *it;
    Real a = (t - p1.t) / (p2.t - p1.t);
    return p1.v + a * (p2.v - p1.v);
}

// The step of the simulations below: a tenth of the source's rise time, and
// about 1/40 of the time constant of the leakage inductance with the load. (With a
// step of the whole rise time the first, backward Euler step alone is 84 mV off.)
constexpr Real kTransformerStep = 1e-11;

// The output reaches 0.97 V. The stored references are up to 5.5 mV from the
// exact solution of the circuit, and the simulations up to 5.3 mV from them.
constexpr Real kTolerance = 0.01;

std::vector<Real> simulate_method(IntegrationMethod method) {
    std::string netlist = R"(Mutual transformer step (validation)
V1 in 0 DC 0 PULSE(0 1 0 0.1n 0.1n 5n 10n)
L1 in n1 1u
Rpri n1 0 1
L2 out 0 1u
K1 L1 L2 0.99
Rload out 0 50
.TRAN 0.1n 20n
.END
)";

    NetlistParser parser;
    auto parsed = parser.parse_string(netlist);
    auto& circuit = parsed.circuit;

    SimulationConfig cfg = parsed.config;
    cfg.transient.use_adaptive_timestep = false;
    cfg.transient.initial_step = kTransformerStep;
    cfg.transient.max_step = kTransformerStep;
    cfg.transient.min_step = kTransformerStep;
    cfg.transient.method = method;
    cfg.transient.adaptive_order = false;

    TransientSolver solver(*circuit, cfg);
    auto result = solver.solve(0.0, 20e-9, kTransformerStep);
    EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS);
    EXPECT_EQ(result.timepoints.size(), 2001u);
    NodeId n_out = circuit->get_node_id("out");
    std::vector<Real> vout;
    vout.reserve(result.timepoints.size());
    for (const auto& tp : result.timepoints) {
        vout.push_back(tp.node_voltages[n_out - 1]);
    }
    return vout;
}
} // namespace

TEST(MutualInductanceTransient, MatchesNgspiceGear3Reference) {
    auto ref = load_reference("validation/xfmr_step_gear3_ref.txt");
    if (ref.empty()) {
        FAIL() << "reference file validation/xfmr_step_gear3_ref.txt missing";
    }

    auto compare = [&](IntegrationMethod method, Real tol){
        auto sim = simulate_method(method);
        Real dt = kTransformerStep;
        Real max_err = 0.0;
        for (std::size_t i = 0; i < sim.size(); ++i) {
            Real t = dt * static_cast<Real>(i);
            Real vref = interp_ref(ref, t);
            max_err = std::max(max_err, std::abs(sim[i] - vref));
        }
        std::cout << "[MutualInductanceTransient] method=" << static_cast<int>(method)
                  << " max_err=" << max_err << std::endl;
        SCOPED_TRACE(::testing::Message() << "method=" << static_cast<int>(method)
                                          << " max_err=" << max_err);
        EXPECT_LT(max_err, tol);
    };

    // Reference data is from ngspice Gear3; compare BDF methods only.
    // TR_BDF2 has known numerical issues with mutual inductance coupling.
    compare(IntegrationMethod::GEAR2, kTolerance);
    compare(IntegrationMethod::GEAR3, kTolerance);
}

TEST(MutualInductanceTransient, MatchesNgspiceGear2Reference) {
    auto ref = load_reference("validation/xfmr_step_gear2_ref.txt");
    if (ref.empty()) {
        FAIL() << "reference file validation/xfmr_step_gear2_ref.txt missing";
    }

    auto compare = [&](IntegrationMethod method, Real tol){
        auto sim = simulate_method(method);
        Real dt = kTransformerStep;
        Real max_err = 0.0;
        for (std::size_t i = 0; i < sim.size(); ++i) {
            Real t = dt * static_cast<Real>(i);
            Real vref = interp_ref(ref, t);
            max_err = std::max(max_err, std::abs(sim[i] - vref));
        }
        std::cout << "[MutualInductanceTransient] gear2ref method=" << static_cast<int>(method)
                  << " max_err=" << max_err << std::endl;
        EXPECT_LT(max_err, tol);
    };

    // Reference data is from ngspice Gear2; compare BDF methods only.
    compare(IntegrationMethod::GEAR2, kTolerance);
    compare(IntegrationMethod::GEAR3, kTolerance);
}

TEST(MutualInductanceTransient, MatchesNgspiceGear2AdaptiveReference) {
    auto ref = load_reference("validation/xfmr_step_gear2_adapt_ref.txt");
    if (ref.empty()) {
        FAIL() << "reference file validation/xfmr_step_gear2_adapt_ref.txt missing";
    }

    auto compare = [&](IntegrationMethod method, Real tol){
        auto sim = simulate_method(method);
        Real dt = kTransformerStep;
        Real max_err = 0.0;
        for (std::size_t i = 0; i < sim.size(); ++i) {
            Real t = dt * static_cast<Real>(i);
            Real vref = interp_ref(ref, t);
            max_err = std::max(max_err, std::abs(sim[i] - vref));
        }
        std::cout << "[MutualInductanceTransient] gear2adapt method=" << static_cast<int>(method)
                  << " max_err=" << max_err << std::endl;
        EXPECT_LT(max_err, tol);
    };

    // Reference data is from ngspice Gear2 adaptive; compare BDF methods only.
    compare(IntegrationMethod::GEAR2, kTolerance);
    compare(IntegrationMethod::GEAR3, kTolerance);
}

// Adaptive-step reference (ngspice Gear3, maxstep=0.2ns, tran step=0.05ns)
TEST(MutualInductanceTransient, MatchesNgspiceGear3AdaptiveReference) {
    auto ref = load_reference("validation/xfmr_step_gear3_adapt_ref.txt");
    if (ref.empty()) {
        FAIL() << "reference file validation/xfmr_step_gear3_adapt_ref.txt missing";
    }

    auto compare = [&](IntegrationMethod method, Real tol){
        auto sim = simulate_method(method);
        Real dt = kTransformerStep;
        Real max_err = 0.0;
        for (std::size_t i = 0; i < sim.size(); ++i) {
            Real t = dt * static_cast<Real>(i);
            Real vref = interp_ref(ref, t);
            max_err = std::max(max_err, std::abs(sim[i] - vref));
        }
        std::cout << "[MutualInductanceTransient] adaptive method=" << static_cast<int>(method)
                  << " max_err=" << max_err << std::endl;
        EXPECT_LT(max_err, tol);
    };

    // Reference data is from ngspice Gear3 adaptive; compare BDF methods only.
    compare(IntegrationMethod::GEAR2, kTolerance);
    compare(IntegrationMethod::GEAR3, kTolerance);
}

// ========================================
// Sanity: k=1 ideal coupling should mirror input
// ========================================
TEST(MutualInductanceTransient, IdealCouplingUnityGain) {
    std::string netlist = R"(Ideal xfmr
V1 in 0 DC 0 PULSE(0 1 0 0.1n 0.1n 5n 10n)
L1 in n1 1u
Rpri n1 0 1
L2 out 0 1u
K1 L1 L2 1.0
Rload out 0 50
.TRAN 0.1n 20n
.END
)";
    NetlistParser parser;
    auto parsed = parser.parse_string(netlist);
    auto& circuit = parsed.circuit;

    SimulationConfig cfg = parsed.config;
    cfg.transient.use_adaptive_timestep = false;
    cfg.transient.initial_step = 1e-10;
    cfg.transient.max_step = 1e-10;
    cfg.transient.min_step = 1e-10;
    cfg.transient.method = IntegrationMethod::TR_BDF2;
    cfg.transient.adaptive_order = false;

    TransientSolver solver(*circuit, cfg);
    auto result = solver.solve(0.0, 20e-9, 1e-10);
    NodeId n_out = circuit->get_node_id("out");
    Real vmax = -1e9;
    for (const auto& tp : result.timepoints) {
        vmax = std::max(vmax, tp.node_voltages[n_out - 1]);
    }
    // Ideal 1:1 xfmr → a peak of about 1 V is expected (a little less is allowed, for the
    // numerical stabilization)
    EXPECT_GT(vmax, 0.5);
    EXPECT_LT(vmax, 1.1);
}

// k=1, Rload removed (unloaded secondary) should still mirror primary voltage
TEST(MutualInductanceTransient, IdealCouplingUnloadedSecondary) {
    std::string netlist = R"(Ideal xfmr unloaded
V1 in 0 DC 0 PULSE(0 1 0 0.1n 0.1n 5n 10n)
L1 in n1 1u
Rpri n1 0 1
L2 out 0 1u
K1 L1 L2 1.0
.TRAN 0.1n 20n
.END
)";
    NetlistParser parser;
    auto parsed = parser.parse_string(netlist);
    auto& circuit = parsed.circuit;

    SimulationConfig cfg = parsed.config;
    cfg.transient.use_adaptive_timestep = false;
    cfg.transient.initial_step = 1e-10;
    cfg.transient.max_step = 1e-10;
    cfg.transient.min_step = 1e-10;
    cfg.transient.method = IntegrationMethod::TR_BDF2;
    cfg.transient.adaptive_order = false;

    TransientSolver solver(*circuit, cfg);
    auto result = solver.solve(0.0, 20e-9, 1e-10);
    NodeId n_out = circuit->get_node_id("out");
    Real vmax = -1e9;
    for (const auto& tp : result.timepoints) {
        vmax = std::max(vmax, tp.node_voltages[n_out - 1]);
    }
    // Even without a load a peak near the 1:1 ratio is expected (0.5 V or more is enough)
    EXPECT_GT(vmax, 0.5);
}

// ========================================
// Test 2: Coupling Coefficient Validation
// ========================================
TEST(MutualInductanceTest, CouplingCoefficientValidation) {
    // Valid: k = 0.0
    {
        std::string netlist = R"(Test k=0
L1 1 0 1mH
L2 2 0 1mH
K1 L1 L2 0.0
Vin 1 0 DC 1.0
.end
)";
        NetlistParser parser;
        EXPECT_NO_THROW(parser.parse_string(netlist));
    }

    // Valid: k = 1.0
    {
        std::string netlist = R"(Test k=1
L1 1 0 1mH
L2 2 0 1mH
K1 L1 L2 1.0
Vin 1 0 DC 1.0
.end
)";
        NetlistParser parser;
        EXPECT_NO_THROW(parser.parse_string(netlist));
    }

    // Invalid: k < 0
    {
        std::string netlist = R"(Test k<0
L1 1 0 1mH
L2 2 0 1mH
K1 L1 L2 -0.1
Vin 1 0 DC 1.0
.end
)";
        NetlistParser parser;
        EXPECT_THROW(parser.parse_string(netlist), ParseError);
    }

    // Invalid: k > 1
    {
        std::string netlist = R"(Test k>1
L1 1 0 1mH
L2 2 0 1mH
K1 L1 L2 1.1
Vin 1 0 DC 1.0
.end
)";
        NetlistParser parser;
        EXPECT_THROW(parser.parse_string(netlist), ParseError);
    }
}

// ========================================
// Test 3: DC Short Circuit Behavior
// ========================================
TEST(MutualInductanceTest, DCShortCircuitBehavior) {
    // In DC analysis, inductors (and mutual inductance) should act as short circuits
    std::string netlist = R"(DC Short Circuit Test
Vin 1 0 DC 10.0
R1 1 2 100
L1 2 3 1mH
R2 3 0 100
Vin2 4 0 DC 5.0
R3 4 5 200
L2 5 6 4mH
R4 6 0 200
K1 L1 L2 0.9
.end
)";

    NetlistParser parser;
    auto result = parser.parse_string(netlist);
    auto& circuit = result.circuit;

    // Run DC solver
    DCSolver dc_solver(*circuit, result.config);
    DenseVector solution;
    SolverStats stats;
    ConvergenceStatus status = dc_solver.solve(solution, stats);

    EXPECT_EQ(status, ConvergenceStatus::SUCCESS);

    // With inductors as short circuits:
    // Vin = 10V → R1 (100Ω) → L1 (short) → R2 (100Ω) → GND
    // I1 = 10V / 200Ω = 0.05A
    // Node 2 = 10V - 0.05A * 100Ω = 5V
    // Node 3 = 5V (L1 is short)

    NodeId n2 = circuit->get_node_id("2");
    NodeId n3 = circuit->get_node_id("3");

    EXPECT_NEAR(solution[n2 - 1], 5.0, 1e-6);
    EXPECT_NEAR(solution[n3 - 1], 5.0, 1e-6);
}

// ========================================
// Test 4: AC Impedance Calculation
// ========================================
TEST(MutualInductanceTest, ACImpedanceCalculation) {
    // Test AC behavior with coupled inductors
    // L1 = 1mH, L2 = 4mH, k = 0.9
    // M = k * sqrt(L1 * L2) = 0.9 * sqrt(1e-3 * 4e-3) = 0.9 * 2e-3 = 1.8mH

    std::string netlist = R"(AC Impedance Test
Vin 1 0 DC 0 AC 1.0
L1 1 2 1mH
L2 3 4 4mH
K1 L1 L2 0.9
R1 2 0 1k
R2 3 0 1k
R3 4 0 1k
.ac dec 10 100 10k
.end
)";

    NetlistParser parser;
    auto result = parser.parse_string(netlist);
    auto& circuit = result.circuit;

    // Run AC solver
    ACSolver ac_solver(*circuit, result.config);
    auto ac_result = ac_solver.solve();

    EXPECT_EQ(ac_result.status, ConvergenceStatus::SUCCESS);
    EXPECT_GT(ac_result.frequency_points.size(), 0);

    // At 1 kHz, check that coupling affects the response
    // (Detailed verification would require ngspice comparison)
}

// ========================================
// Test 5: Transformer Circuit 1:2 Ratio - DC
// ========================================
TEST(MutualInductanceTest, Transformer1to2_DC) {
    // Ideal transformer 1:2 with k ≈ 1.0
    // N1 : N2 = 1 : 2
    // L1 : L2 = 1 : 4
    std::string netlist = R"(Transformer 1:2 DC Test
Vin 1 0 DC 10.0
R1 1 2 100
L1 2 3 1mH
R2 3 0 100
R3 4 5 200
L2 5 6 4mH
R4 6 0 200
K1 L1 L2 0.99
.end
)";

    NetlistParser parser;
    auto result = parser.parse_string(netlist);
    auto& circuit = result.circuit;

    DCSolver dc_solver(*circuit, result.config);
    DenseVector solution;
    SolverStats stats;
    ConvergenceStatus status = dc_solver.solve(solution, stats);

    EXPECT_EQ(status, ConvergenceStatus::SUCCESS);

    // In DC, inductors are short circuits
    // So transformer coupling doesn't matter for DC voltages
    NodeId n2 = circuit->get_node_id("2");
    NodeId n3 = circuit->get_node_id("3");

    // Vin = 10V → R1 (100Ω) → L1 (short) → R2 (100Ω) → GND
    // I = 10V / 200Ω = 0.05A
    // Node 2 = 10V - 0.05A * 100Ω = 5V
    EXPECT_NEAR(solution[n2 - 1], 5.0, 1e-6);
    EXPECT_NEAR(solution[n3 - 1], 5.0, 1e-6);
}

// ========================================
// Test 6: Transformer Circuit 1:2 Ratio - AC
// ========================================
TEST(MutualInductanceTest, Transformer1to2_AC) {
    // Transformer with 1:2 turns ratio (L1 = 1mH, L2 = 4mH, k = 0.99)
    std::string netlist = R"(Transformer 1:2 AC Test
Vin 1 0 DC 0 AC 1.0
L1 1 2 1mH
L2 3 0 4mH
K1 L1 L2 0.99
R1 2 0 1k
R2 3 0 1k
.ac dec 10 100 10k
.end
)";

    NetlistParser parser;
    auto result = parser.parse_string(netlist);
    auto& circuit = result.circuit;

    ACSolver ac_solver(*circuit, result.config);
    auto ac_result = ac_solver.solve();

    EXPECT_EQ(ac_result.status, ConvergenceStatus::SUCCESS);
    EXPECT_GT(ac_result.frequency_points.size(), 0);

    // At mid-frequencies, secondary voltage should be roughly 2x primary
    // (with high k and proper loading)
}

// ========================================
// Test 7: Transformer Circuit 1:10 Ratio
// ========================================
TEST(MutualInductanceTest, Transformer1to10) {
    // Transformer with 1:10 turns ratio
    // N1 : N2 = 1 : 10
    // L1 : L2 = 1 : 100
    std::string netlist = R"(Transformer 1:10 Test
Vin 1 0 DC 0 AC 1.0
L1 1 2 1mH
L2 3 0 100mH
K1 L1 L2 0.95
R1 2 0 100
R2 3 0 10k
.ac dec 10 100 10k
.end
)";

    NetlistParser parser;
    auto result = parser.parse_string(netlist);
    auto& circuit = result.circuit;

    ACSolver ac_solver(*circuit, result.config);
    auto ac_result = ac_solver.solve();

    EXPECT_EQ(ac_result.status, ConvergenceStatus::SUCCESS);
    EXPECT_GT(ac_result.frequency_points.size(), 0);

    // At mid-frequencies, impedance transformation should be visible
}

// ========================================
// Test 8: Coupled Filter AC Response
// ========================================
TEST(MutualInductanceTest, CoupledFilterACResponse) {
    // Band-pass filter using coupled inductors
    std::string netlist = R"(Coupled Filter Test
Vin 1 0 DC 0 AC 1.0
R1 1 2 50
L1 2 0 10uH
C1 2 0 100pF
L2 3 0 10uH
C2 3 0 100pF
K1 L1 L2 0.7
R2 3 4 50
Rload 4 0 50
.ac dec 100 1Meg 100Meg
.end
)";

    NetlistParser parser;
    auto result = parser.parse_string(netlist);
    auto& circuit = result.circuit;

    ACSolver ac_solver(*circuit, result.config);
    auto ac_result = ac_solver.solve();

    EXPECT_EQ(ac_result.status, ConvergenceStatus::SUCCESS);
    EXPECT_GT(ac_result.frequency_points.size(), 0);

    // Filter should have resonance around f0 = 1/(2π√(LC)) ≈ 15.9 MHz
    // Coupling should create split resonance peaks
}

namespace {

// Exact V(b) for a 1 V step through R1 into L1 (a-0), with L2 (b-0) loaded by
// R2 and coupled by k, starting from rest. With i = (i1, i2) the inductor
// currents, L di/dt = e - R i, L = [[L1, M], [M, L2]], R = diag(R1, R2),
// e = (1, 0). So i(t) = i_ss - exp(A t) i_ss with A = -L^-1 R and
// i_ss = (1/R1, 0), and for a 2x2 matrix with distinct eigenvalues l1, l2
//   exp(A t) = (l1 e^{l2 t} - l2 e^{l1 t}) / (l1 - l2) I + (e^{l1 t} - e^{l2 t}) / (l1 - l2) A.
// V(b) = -R2 i2.
Real coupled_step_vb(Real R1, Real R2, Real L1, Real L2, Real k, Real t) {
    const Real M = k * std::sqrt(L1 * L2);
    const Real det = L1 * L2 - M * M;
    const Real a11 = -L2 * R1 / det;
    const Real a12 = M * R2 / det;
    const Real a21 = M * R1 / det;
    const Real a22 = -L1 * R2 / det;
    const Real trace = a11 + a22;
    const Real disc = std::sqrt(trace * trace - 4.0 * (a11 * a22 - a12 * a21));
    const Real l1 = (trace + disc) / 2.0;
    const Real l2 = (trace - disc) / 2.0;
    const Real c1 = (std::exp(l1 * t) - std::exp(l2 * t)) / (l1 - l2);
    const Real i2 = -c1 * a21 / R1;
    return -R2 * i2;
}

// The same circuit in kirimaspice, with K before or after the inductors.
std::vector<std::pair<Real, Real>> simulate_coupled_step(IntegrationMethod method, bool k_first) {
    const std::string k_line = "K1 L1 L2 0.9\n";
    const std::string netlist = std::string("Coupled inductors step\n") +
        "V1 in 0 DC 0 PULSE(0 1 0 1p 1p 1 2)\n" + (k_first ? k_line : "") +
        "R1 in a 10\n"
        "L1 a 0 1m\n"
        "L2 b 0 1m\n" + (k_first ? "" : k_line) +
        "R2 b 0 1k\n"
        ".END\n";
    NetlistParser parser;
    auto parsed = parser.parse_string(netlist);
    SimulationConfig cfg = parsed.config;
    const Real dt = 1e-8;
    cfg.transient.use_adaptive_timestep = false;
    cfg.transient.initial_step = dt;
    cfg.transient.max_step = dt;
    cfg.transient.min_step = dt;
    cfg.transient.method = method;
    cfg.transient.adaptive_order = false;
    TransientSolver solver(*parsed.circuit, cfg);
    auto result = solver.solve(0.0, 20e-6, dt);
    EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS);

    const NodeId b = parsed.circuit->get_node_id("b");
    std::vector<std::pair<Real, Real>> probes;
    for (const Real t : {5e-6, 10e-6, 20e-6}) {
        for (const auto& tp : result.timepoints) {
            if (std::abs(tp.time - t) < dt / 2) {
                probes.emplace_back(t, tp.node_voltages[b - 1]);
                break;
            }
        }
    }
    EXPECT_EQ(probes.size(), 3u);
    return probes;
}

}  // namespace

// Coupled inductors follow the exact solution with every integration method,
// whether K comes before or after the inductors in the netlist.
TEST(MutualInductanceTransient, CoupledStepMatchesExactSolution) {
    for (const auto method : {IntegrationMethod::TRAPEZOIDAL, IntegrationMethod::BACKWARD_EULER,
                              IntegrationMethod::GEAR2}) {
        for (const bool k_first : {false, true}) {
            SCOPED_TRACE(::testing::Message() << "method=" << static_cast<int>(method)
                                              << " k_first=" << k_first);
            for (const auto& [t, vb] : simulate_coupled_step(method, k_first)) {
                EXPECT_NEAR(vb, coupled_step_vb(10.0, 1000.0, 1e-3, 1e-3, 0.9, t), 2e-4) << "t=" << t;
            }
        }
    }
}

// With adaptive steps the coupled circuit above still follows its exact
// solution: the truncation error of the coupled fluxes limits the step.
TEST(MutualInductanceTransient, AdaptiveCoupledStepMatchesExactSolution) {
    const std::string netlist =
        "Coupled inductors step, adaptive\n"
        "V1 in 0 DC 0 PULSE(0 1 0 1p 1p 1 2)\n"
        "R1 in a 10\n"
        "L1 a 0 1m\n"
        "L2 b 0 1m\n"
        "K1 L1 L2 0.9\n"
        "R2 b 0 1k\n"
        ".END\n";
    for (const auto method : {IntegrationMethod::GEAR2, IntegrationMethod::TRAPEZOIDAL}) {
        SCOPED_TRACE(static_cast<int>(method));
        NetlistParser parser;
        auto parsed = parser.parse_string(netlist);
        SimulationConfig cfg = parsed.config;
        cfg.transient.use_adaptive_timestep = true;
        cfg.transient.method = method;
        cfg.transient.adaptive_order = false;
        cfg.transient.initial_step = 1e-9;
        cfg.transient.max_step = 1e-6;
        cfg.transient.min_step = 1e-15;
        TransientSolver solver(*parsed.circuit, cfg);
        auto result = solver.solve(0.0, 100e-6, 1e-9);
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);

        const NodeId b = parsed.circuit->get_node_id("b");
        Real max_err = 0.0;
        for (const auto& tp : result.timepoints) {
            if (tp.time < 1e-6) continue;  // the fast mode (0.19 us) is not resolved by design
            max_err = std::max(max_err, std::abs(tp.node_voltages[b - 1] -
                                                 coupled_step_vb(10.0, 1000.0, 1e-3, 1e-3, 0.9, tp.time)));
        }
        std::cout << "[AdaptiveCoupled] method=" << static_cast<int>(method) << " points="
                  << result.timepoints.size() << " max_err=" << max_err << std::endl;
        EXPECT_LT(max_err, 1e-2);
    }
}

// The truncation error of coupled inductors is that of their fluxes
// Phi1 = L1*I1 + M*I2 and Phi2 = M*I1 + L2*I2, with dPhi/dt = V. Two backward
// Euler steps from rest with V = (1, 2) and then V = (1.5, 2): the fluxes after
// the first step are dt*V, the flux predicted for the second step is
// dt*(V_old + V_old) and the new one dt*(V_old + V_new). So the error of Phi1
// is dt*0.5 against a scale of dt*2.5, an LTE of 0.2, and Phi2 has none.
TEST(MutualInductanceTransient, PhysicalLteIsTheErrorOfTheCoupledFluxes) {
    NetlistParser parser;
    auto parsed = parser.parse_string(R"(Coupled inductors across two nodes
L1 a 0 1m
L2 b 0 1m
K1 L1 L2 0.9
.END
)");
    auto& circuit = *parsed.circuit;
    auto l1 = circuit.get_device("L1");
    auto l2 = circuit.get_device("L2");
    auto k1 = circuit.get_device("K1");
    ASSERT_TRUE(l1 && l2 && k1);
    const NodeId a = circuit.get_node_id("a");
    const NodeId b = circuit.get_node_id("b");

    const Real dt = 1e-6;
    auto step = [&](Real va, Real vb, bool accept) {
        DenseVector v(3, 0.0);  // indexed by node id, 0 = ground
        v[a] = va;
        v[b] = vb;
        MNASystem mna;
        mna.resize(2, 0);
        mna.zero();
        for (const auto& dev : {l1, l2, k1}) {
            dev->stamp_transient(mna, v, dt, IntegrationMethod::BACKWARD_EULER, nullptr, nullptr);
        }
        if (accept) {
            for (const auto& dev : {l1, l2, k1}) {  // mutual inductance last
                dev->accept_solution(v);
            }
        }
        return v;
    };

    step(1.0, 2.0, true);
    const DenseVector v2 = step(1.5, 2.0, false);
    // Backward Euler adds dt times the new voltage to each flux
    std::vector<Real> fluxes;
    k1->append_charges(v2, fluxes);
    ASSERT_EQ(fluxes.size(), 2u);
    EXPECT_NEAR(fluxes[0], 2.5 * dt, 1e-9 * dt);
    EXPECT_NEAR(fluxes[1], 4.0 * dt, 1e-9 * dt);
    // A coupled inductor leaves its flux to the mutual inductance
    fluxes.clear();
    l1->append_charges(v2, fluxes);
    EXPECT_TRUE(fluxes.empty());
}

// In AC the coupled pair has the admittance L^-1 / (j omega), L = [[L1, M],
// [M, L2]] (MutualInductance::stamp_ac, as stamp_transient with its factor).
// With 1 V across L1 and R across L2, v1 = j w L1 i1 + j w M i2,
// v2 = j w M i1 + j w L2 i2 and i2 = -v2 / R give
// v2 = 1 / (L1/M + j w (L1 L2 - M^2) / (M R)); ngspice-47 gives
// |V(out)| = 1.797951 and a phase of -0.0477160 rad for this netlist.
TEST(MutualInductanceTest, AcTransferMatchesTheCoupledEquations) {
    const std::string netlist =
        "k ac\nV1 in 0 DC 0 AC 1\nL1 in 0 1m\nL2 out 0 4m\nK1 L1 L2 0.9\nR1 out 0 100\n"
        ".ac lin 1 1k 1k\n.end\n";
    NetlistParser parser;
    auto result = parser.parse_string(netlist);
    ACSolver ac_solver(*result.circuit, result.config);
    const auto ac_result = ac_solver.solve();
    ASSERT_EQ(ac_result.status, ConvergenceStatus::SUCCESS);
    ASSERT_EQ(ac_result.frequency_points.size(), 1u);

    const Real L1 = 1e-3, L2 = 4e-3, R = 100.0;
    const Real M = 0.9 * std::sqrt(L1 * L2);
    const Real w = 2.0 * M_PI * 1e3;
    const Complex expected =
        1.0 / Complex(L1 / M, w * (L1 * L2 - M * M) / (M * R));
    const Complex v2 =
        ac_result.frequency_points[0].solution[result.circuit->get_node_id("out") - 1];
    EXPECT_NEAR(std::abs(v2 - expected), 0.0, 1e-9 * std::abs(expected));
}

namespace {

// V(p) and V(s) for a 1 V step at t0 through R into L1 (p-0), with L2 (s-0)
// loaded by R and coupled by k, L1 = L2 = L, from rest. With
// i = p (1, 1) + q (1, -1) the two modes decouple: L di/dt = e - R i gives
// dp/dt = -a p + 1/(2 L (1 + k)) and dq/dt = -b q + 1/(2 L (1 - k)) with
// a = R / (L (1 + k)) and b = R / (L (1 - k)), so with tau = t - t0
//   V(p) = 1 - R i1 = (exp(-a tau) + exp(-b tau)) / 2,
//   V(s) = -R i2 = (exp(-a tau) - exp(-b tau)) / 2.
std::pair<Real, Real> symmetric_step(Real R, Real L, Real k, Real tau) {
    if (tau <= 0.0) {
        return {0.0, 0.0};
    }
    const Real ea = std::exp(-R / (L * (1.0 + k)) * tau);
    const Real eb = std::exp(-R / (L * (1.0 - k)) * tau);
    return {(ea + eb) / 2.0, (ea - eb) / 2.0};
}

// The largest error of V(p) and V(s) against symmetric_step after a step at
// 10 us (the middle of its 1 ns rise), 10 ohm on both sides, k = 0.9
Real worst_symmetric_step_error(const std::string& method) {
    const std::string netlist =
        "k step\nV1 in 0 PULSE(0 1 10u 1n 1n 1 2)\nR1 in p 10\nL1 p 0 1m\nL2 s 0 1m\n"
        "K1 L1 L2 0.9\nR2 s 0 10\n.options method=" + method + "\n.end\n";
    NetlistParser parser;
    auto parsed = parser.parse_string(netlist);
    TransientSolver solver(*parsed.circuit, parsed.config);
    const auto result = solver.solve(0.0, 60e-6, 0.5e-6);
    EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS) << method;
    if (result.status != ConvergenceStatus::SUCCESS) {
        return std::numeric_limits<Real>::infinity();
    }
    const NodeId p = parsed.circuit->get_node_id("p");
    const NodeId s = parsed.circuit->get_node_id("s");
    Real worst = 0.0;
    for (const auto& tp : result.timepoints) {
        const auto [vp, vs] = symmetric_step(10.0, 1e-3, 0.9, tp.time - 10.0005e-6);
        worst = std::max({worst, std::abs(tp.node_voltages[p - 1] - vp),
                          std::abs(tp.node_voltages[s - 1] - vs)});
    }
    std::cout << "[symmetric step] " << method << " worst=" << worst << std::endl;
    return worst;
}

}  // namespace

// The inductors accept the currents of the coupled companion that was
// stamped (MutualInductance::accept_solution adds what it stamped to each
// inductor's own), for every method, for both stages of TR-BDF2, and on the
// backward-Euler step after the corner of the source. L1 = L2 = 1 mH,
// k = 0.9 and 10 ohm on both sides give a = 5263 /s and b = 1e5 /s, so a
// step of 0.5 us is b h = 0.05; the backward-Euler step after the corner
// errs by about (b h)^2 / 2 of 0.5 V, 6e-4 V, and backward Euler
// throughout by about b h / 2 of 0.5 V.
TEST(MutualInductanceTransient, AcceptsTheStampedCompanionWithEveryMethod) {
    for (const std::string method : {"trap", "gear", "gear3", "tr_bdf2"}) {
        EXPECT_LT(worst_symmetric_step_error(method), 2e-3) << method;
    }
    EXPECT_LT(worst_symmetric_step_error("euler"), 2e-2);
}

// With k = 1 the pair is an ideal transformer of ratio n = sqrt(L2/L1) with
// the magnetizing inductance L1 across its primary: the flux L1 i1 + M i2 is
// L1 i_m with i_m = i1 + n i2, v1 = L1 di_m/dt and v2 = n v1. Driven by e
// through R1, with R2 across the secondary (i2 = -v2/R2):
//   v1 = (e - R1 i_m) / c,  c = 1 + R1 n^2 / R2,  di_m/dt = (e - R1 i_m) / (c L1).
// Here L1 = 1 mH, L2 = 4 mH (n = 2), R1 = 10 ohm, R2 = 40 ohm, so c = 2.
// In AC, V(p) = 1 / (c + R1 / (j w L1)). For e = sin(w t) from rest,
// i_m = (alpha sin(w t) - w cos(w t) + w exp(-alpha t)) / ((alpha^2 + w^2) c L1)
// with alpha = R1 / (c L1). ngspice-47 follows this solution to 2e-8 V for
// the transient below (with a step limit of 20 ns; run 2026-11-21).
namespace {
const std::string kIdealCoupling =
    "k1\nV1 in 0 DC 0 AC 1 SIN(0 1 10k)\nR1 in p 10\nL1 p 0 1m\nL2 s 0 4m\nK1 L1 L2 1\n"
    "R2 s 0 40\n";
}  // namespace

TEST(MutualInductanceTransient, IdealCouplingKeepsTheMagnetizingInductance) {
    const Real L1 = 1e-3, R1 = 10.0, c = 2.0, w = 2.0 * M_PI * 1e4;
    const Real alpha = R1 / (c * L1);
    auto v_primary = [&](Real t) {
        const Real i_m = (alpha * std::sin(w * t) - w * std::cos(w * t) + w * std::exp(-alpha * t)) /
                         ((alpha * alpha + w * w) * c * L1);
        return (std::sin(w * t) - R1 * i_m) / c;
    };
    for (const std::string method : {"trap", "gear", "tr_bdf2"}) {
        SCOPED_TRACE(method);
        NetlistParser parser;
        auto parsed = parser.parse_string(kIdealCoupling + ".options method=" + method + "\n.end\n");
        TransientSolver solver(*parsed.circuit, parsed.config);
        const auto result = solver.solve(0.0, 200e-6, 0.5e-6);
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
        const NodeId p = parsed.circuit->get_node_id("p");
        const NodeId s = parsed.circuit->get_node_id("s");
        Real worst = 0.0;
        for (const auto& tp : result.timepoints) {
            const Real v1 = v_primary(tp.time);
            worst = std::max({worst, std::abs(tp.node_voltages[p - 1] - v1),
                              std::abs(tp.node_voltages[s - 1] - 2.0 * v1)});
        }
        std::cout << "[ideal coupling] " << method << " worst=" << worst << std::endl;
        EXPECT_LT(worst, 1e-3);
    }
}

TEST(MutualInductanceTest, IdealCouplingKeepsTheMagnetizingInductanceInAc) {
    NetlistParser parser;
    auto parsed = parser.parse_string(kIdealCoupling + ".ac lin 1 1k 1k\n.end\n");
    ACSolver ac_solver(*parsed.circuit, parsed.config);
    const auto ac_result = ac_solver.solve();
    ASSERT_EQ(ac_result.status, ConvergenceStatus::SUCCESS);
    ASSERT_EQ(ac_result.frequency_points.size(), 1u);
    const Complex expected = 1.0 / Complex(2.0, -10.0 / (2.0 * M_PI * 1e3 * 1e-3));
    const auto& solution = ac_result.frequency_points[0].solution;
    const Complex vp = solution[parsed.circuit->get_node_id("p") - 1];
    const Complex vs = solution[parsed.circuit->get_node_id("s") - 1];
    // The determinant kept off zero (inverse_inductance) makes the coupling's
    // admittance about 1e12 times the magnetizing one; the rounding of that
    // leaves some 1e-5 of the result
    EXPECT_LT(std::abs(vp - expected), 1e-4 * std::abs(expected));
    EXPECT_LT(std::abs(vs - 2.0 * expected), 1e-4 * std::abs(expected));
}

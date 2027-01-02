// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/core/types.hpp
#pragma once

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "kirimaspice/util/string_utils.hpp"

namespace kirimaspice {

namespace osdi { class Catalog; struct Setting; }
namespace circuit { class CircuitGraph; }
namespace parser { class ControlAlterations; }
namespace solvers { struct RequestedAnalysis; }

// Basic type definitions
using Real = double;                 ///< Real number type (default: double)
using Complex = std::complex<Real>;  ///< Complex number type
using NodeId = std::uint32_t;        ///< Node ID (0 = GND)
using DeviceId = std::uint32_t;      ///< Device ID
using BranchId = std::uint32_t;      ///< Branch ID (for voltage sources)
using ScopeId = std::uint32_t;       ///< Scope ID

/// Special node ID values
constexpr NodeId NODE_GND = 0;               ///< Ground node
/// Name of the ground node NODE_GND. At the top level no other name is ground;
/// output that leaves ground out tests for this name only.
inline constexpr std::string_view NODE_GND_NAME = "0";
/// True if a node name in a netlist means ground: "0", or "gnd" in any case,
/// at the top level as inside subcircuits (docs/spec/NETLIST_CONVENTIONS.md,
/// rule 5). Such a node is NODE_GND, named NODE_GND_NAME.
inline bool is_ground_name(std::string_view name) {
    return name == NODE_GND_NAME || util::equals_icase(name, "gnd");
}
constexpr NodeId NODE_INVALID = UINT32_MAX; ///< Invalid node
constexpr BranchId INVALID_BRANCH = UINT32_MAX; ///< Invalid branch

/// Simulation mode
enum class SimMode {
    DC,        ///< DC operating point analysis
    TRANSIENT, ///< Transient analysis
    AC,        ///< AC analysis (+)
    NOISE,     ///< Noise analysis (+)
};

/// Device type (extensible)
enum class DeviceType {
    RESISTOR,
    CAPACITOR,
    INDUCTOR,
    VSOURCE,   ///< Voltage source
    ISOURCE,   ///< Current source
    DIODE,     ///<
    BJT_NPN,   ///< (Ebers-Moll model)
    BJT_PNP,   ///< (Ebers-Moll model)
    BJT_GP_NPN, ///< N-channel BJT Gummel-Poon
    BJT_GP_PNP, ///< P-channel BJT Gummel-Poon
    MOSFET_N,  ///< (Level 1)
    MOSFET_P,  ///< (Level 1)
    MOSFET_LEVEL3_N, ///< N-channel MOSFET Level 3
    MOSFET_LEVEL3_P, ///< P-channel MOSFET Level 3
    JFET_N,    ///< N-channel JFET
    JFET_P,    ///< P-channel JFET
    JFET_LEVEL2_N, ///< N-channel JFET Level 2 (Parker-Skellern)
    JFET_LEVEL2_P, ///< P-channel JFET Level 2 (Parker-Skellern)
    VCVS,      ///< Voltage-controlled voltage source
    CCCS,      ///< Current-controlled current source
    VCCS,      ///< Voltage-controlled current source
    CCVS,      ///< Current-controlled voltage source
    MUTUAL_INDUCTANCE, ///< Mutual inductance
    MOSFET_BSIM3_N, ///< N-channel MOSFET BSIM3v3
    MOSFET_BSIM3_P, ///< P-channel MOSFET BSIM3v3
    TLINE_LOSSLESS, ///< Lossless transmission line
    TLINE_LOSSY,    ///< Lossy transmission line (O-element)
    MOSFET_BSIM4_N, ///< N-channel MOSFET BSIM4.8
    MOSFET_BSIM4_P, ///< P-channel MOSFET BSIM4.8
    BEHAVIORAL_SOURCE, ///< Behavioral voltage/current source
    MOSFET_SIC_N, ///< N-channel SiC MOSFET
    MOSFET_SIC_P, ///< P-channel SiC MOSFET
    GAN_HEMT_N, ///< N-channel GaN HEMT
    GAN_HEMT_P, ///< P-channel GaN HEMT
    FINFET_N,   ///< N-channel FinFET
    FINFET_P,   ///< P-channel FinFET
    VDMOS_N,    ///< N-channel VDMOS (Vertical DMOS)
    VDMOS_P,    ///< P-channel VDMOS (Vertical DMOS)
    IGBT_N,     ///< N-channel IGBT (Insulated Gate Bipolar Transistor)
    IGBT_P,     ///< P-channel IGBT (Insulated Gate Bipolar Transistor)
    SCR_N,      ///< N-type SCR (Silicon Controlled Rectifier / Thyristor)
    SCR_P,      ///< P-type SCR (Silicon Controlled Rectifier / Thyristor)
    MESFET_N,   ///< N-channel MESFET (Metal-Semiconductor FET)
    MESFET_P,   ///< P-channel MESFET (Metal-Semiconductor FET)
    TRIAC,      ///< TRIAC (Triode for Alternating Current) - bidirectional thyristor
    VSWITCH,    ///< Switch controlled by a voltage (S, .MODEL SW)
    ISWITCH,    ///< Switch controlled by a current (W, .MODEL CSW)
    DAC_BRIDGE, ADC_BRIDGE, ///< XSPICE digital/voltage boundary models
    FREQUENCY_RESPONSE, ///< Transfer function of an E or G with FREQ
    BSIM4_ACCESS_RESISTANCE, ///< External LDD and sheet resistance in RDSMOD=1
    EPITAXIAL_LAYER,   ///< Collector of a bipolar transistor in quasi-saturation
    POWER_MOSFET_N, POWER_MOSFET_P, ///< Channel of a card of type VDMOS
    DRIFT_RESISTANCE,  ///< Its drain resistance with quasi-saturation
    HEATED_ELEMENT,    ///< An element of a device with THERMAL, at the temperature of its junction
    HEAT_PATH,         ///< The thermal resistances and the heat capacity of such a device
    OSDI,              ///< An explicitly authorized external device model
    GROUND_PATH,       ///< What holds the nodes that no element connects to ground
};

/// Numerical integration method
enum class IntegrationMethod {
    BACKWARD_EULER, ///< Backward Euler (1st order)
    TRAPEZOIDAL,    ///< Trapezoidal rule (2nd order)
    GEAR2,          ///< 2nd order Gear
    GEAR3,          ///< 3rd order Gear
    TR_BDF2,        ///< TR-BDF2 (2nd order)
    NDF2,           ///< 2nd order numerical differentiation formula
};

/// Variable-timestep BDF coefficients
/// Used for accurate integration with non-uniform timesteps in BDF2, BDF3 and NDF2
struct BDFCoefficients {
    Real alpha0;  ///< Coefficient for V_{n+1}
    Real alpha1;  ///< Coefficient for V_n
    Real alpha2;  ///< Coefficient for V_{n-1}
    Real alpha3;  ///< Coefficient for V_{n-2} (BDF3 and NDF2)
    Real beta0;   ///< Effective timestep denominator

    static constexpr BDFCoefficients uniform_ndf2(Real h) {
        // BDF2 plus the third backward difference divided by 6h.
        return {10.0 / 6.0, -15.0 / 6.0, 1.0, -1.0 / 6.0, h};
    }

    bool operator==(const BDFCoefficients&) const = default;
};

/// TR-BDF2 two-stage coefficients
/// Used for accurate TR-BDF2 integration with proper stage handling
struct TR_BDF2_Coefficients {
    int stage;           ///< Current stage: 1 (Trapezoidal) or 2 (Modified BDF2)
    Real gamma;          ///< Stage splitting parameter (2 - √2 ≈ 0.585786)
    Real stage_dt;       ///< Stage timestep: γΔt (stage 1) or (1-γ)Δt (stage 2)
    Real full_dt;        ///< Full timestep Δt

    // Stage 2 modified BDF2 coefficients (using V_n and V_{n+γ} as history)
    Real alpha0;  ///< Coefficient for V_{n+1}
    Real alpha1;  ///< Coefficient for V_{n+γ}
    Real alpha2;  ///< Coefficient for V_n
    Real beta0;   ///< Effective timestep denominator
    bool restart = false;  ///< SDIRK2 stages after a change of drive

    bool operator==(const TR_BDF2_Coefficients&) const = default;
};

/// A step of a transient, or a stage of one, as the devices take it for their
/// stamps
struct IntegrationStep {
    Real length = 0.0;
    IntegrationMethod method = IntegrationMethod::BACKWARD_EULER;
    std::optional<BDFCoefficients> bdf;
    std::optional<TR_BDF2_Coefficients> tr_bdf2;

    bool operator==(const IntegrationStep&) const = default;
};

/// How adaptive steps estimate the error of the node voltages. The charges
/// and fluxes are judged beside them by the error of the formula in use.
enum class ErrorEstimation {
    PHYSICAL,            ///< The difference from a second solution of the step, by a lower order
    PREDICTOR_CORRECTOR, ///< The error of the formula in use, from the distance to the extrapolated points
    COMBINED,            ///< The larger of both
};

/// Device model definition (.MODEL directive)
/// Stores parameters for BJT, MOSFET, Diode models
struct ModelDefinition {
    std::string name;                      ///< Model name (e.g., "2N3904", "1N4148")
    DeviceType device_type;                ///< Device type (BJT_NPN, BJT_PNP, DIODE, MOSFET_N, MOSFET_P)
    std::map<std::string, Real> params;    ///< Model parameters (e.g., "is", "bf", "vaf")
    /// VERSION as the card writes it, text such as "4.8.3" (not a number,
    /// so it is not in params); empty when the card has none
    std::string version;
    /// Whether the card is one of a .SUBCKT, in the configuration that the
    /// bodies of the subcircuit are read with
    bool of_subcircuit = false;
    /// The line of the netlist with the card, counted with the files that it
    /// includes: of several cards for one size the last is used
    std::size_t line = 0;
};

/// Cards by name, ignoring case as SPICE does
using ModelTable = std::map<std::string, ModelDefinition, util::LessIcase>;

/// Measure type
/// Defines the type of measurement to perform on simulation results
enum class MeasureType {
    TRIG_TARG,  ///< Trigger-to-target delay measurement
    FIND,       ///< Find signal value at specific time/frequency
    WHEN,       ///< Find time/frequency when signal meets condition
    MAX,        ///< Maximum value
    MIN,        ///< Minimum value
    MAX_AT,     ///< The time, frequency or swept value of the maximum
    MIN_AT,     ///< That of the minimum
    AVG,        ///< Average value
    RMS,        ///< Root-mean-square value
    PP,         ///< Peak-to-peak value (MAX - MIN)
    INTEG,      ///< Integral (area under curve)
    DERIV,      ///< Derivative at specific point
    PARAM,      ///< An expression of other measures and of parameters
};

/// Edge detection type for TRIG/TARG/WHEN measurements
enum class MeasureEdge {
    CROSS,  ///< Any crossing of threshold (default)
    RISE,   ///< Rising edge only (signal crosses threshold upward)
    FALL,   ///< Falling edge only (signal crosses threshold downward)
};

/// Measure configuration
/// Defines a .measure statement for automatic waveform measurement
/// Examples:
///   .measure tran delay TRIG v(in) VAL=2.5 RISE=1 TARG v(out) VAL=2.5 RISE=1
///   .measure ac gain FIND vdb(out) AT=1kHz
///   .measure dc vmax MAX v(out) FROM=0 TO=5
struct WaveformScale;
struct MeasureConfig {
    std::string name;        ///< Measurement name (e.g., "delay", "gain")
    SimMode analysis_type;   ///< Analysis type (DC/TRAN/AC)
    MeasureType type;        ///< Measurement type

    // Signal specification
    std::string signal;           ///< Signal to measure (e.g., "v(out)", "i(V1)")
    bool is_db = false;           ///< Convert to dB (for AC analysis)
    bool is_phase = false;        ///< Convert to phase (for AC analysis)

    // Trigger specification (for TRIG_TARG, WHEN)
    std::string trig_signal;      ///< Trigger signal (for TRIG_TARG)
    Real trig_value = 0.0;        ///< Trigger threshold value
    MeasureEdge trig_edge = MeasureEdge::CROSS; ///< Trigger edge type
    int trig_occurrence = 1;      ///< Which occurrence (1=first, 2=second, etc.)

    // Target specification (for TRIG_TARG)
    std::string targ_signal;      ///< Target signal
    Real targ_value = 0.0;        ///< Target threshold value
    MeasureEdge targ_edge = MeasureEdge::CROSS; ///< Target edge type
    int targ_occurrence = 1;      ///< Which occurrence

    // Condition specification (for WHEN)
    Real when_value = 0.0;        ///< Threshold value for WHEN measurement
    MeasureEdge when_edge = MeasureEdge::CROSS; ///< Edge type for WHEN
    int when_occurrence = 1;      ///< Which occurrence

    /// The signal of WHEN <signal>=<value>. With FIND <signal> WHEN ..., the
    /// crossing of this signal gives the x at which `signal` is read; empty,
    /// the crossing is that of `signal`.
    std::string when_signal;

    /// The signal on the right of WHEN <signal>=<signal>: the two cross
    /// where their difference, the left one less this one, crosses
    /// when_value, which is 0 for such a line, and RISE and FALL are those
    /// of the difference. Empty for WHEN <signal>=<value>.
    std::string when_against;

    /// An occurrence of this value is the last crossing (RISE=LAST)
    static constexpr int kLastOccurrence = -1;

    /// TRIG AT=<x> and TARG AT=<x>: the point is this x, not a crossing
    std::optional<Real> trig_at;
    std::optional<Real> targ_at;

    /// TD=<x> of TRIG, TARG and WHEN: crossings are counted from this x on.
    /// Without it they are counted from the first point of the analysis,
    /// which for a DC sweep may lie below 0.
    std::optional<Real> trig_td;
    std::optional<Real> targ_td;
    std::optional<Real> when_td;

    // Range specification (optional)
    std::optional<Real> from; ///< Start of measurement range (time/frequency)
    std::optional<Real> to;   ///< End of measurement range (time/frequency)

    // AT specification (for FIND)
    std::optional<Real> at;   ///< Specific time/frequency for FIND measurement

    // Default values (for FIND when signal is not found)
    std::optional<Real> default_val; ///< Default value if measurement fails

    /// PARAM=<expression>: the expression, without its quotes or braces. It
    /// may name other measures, the global parameters and the functions of
    /// the netlist.
    /// Also holds the body of par(...) on the right of WHEN.
    std::string expression;

    /// A value of this measure that names measures before it in the netlist,
    /// WHEN vm(out)=top/sqrt(2): its expression, and where the value belongs
    struct Computed {
        std::string expression;
        std::function<void(MeasureConfig&, Real)> set;
    };
    std::vector<Computed> computed;

    /// A PARAM that names a measure of another analysis, or a PARAM that
    /// does: evaluated after all analyses (measure::mark_combined_measures)
    bool combined = false;

    /// Of a command (measure::command_measures): what its x is, the frequency of
    /// meas sp, or the scale that setscale has given the plot
    std::shared_ptr<const WaveformScale> over = {};
};

/// Number of points of a linear sweep from start to stop by step, as in a
/// SPICE .DC or .STEP: both ends are included when stop lies on the grid
/// start + k*step. The quotient |stop - start| / |step| is rounded down
/// after allowing 1e-9 of its size for floating-point rounding, so that
/// 0 to 0.3 by 0.1 (a quotient of 2.9999999999999996) has four points.
inline std::size_t linear_sweep_point_count(Real start, Real stop, Real step) {
    if (!std::isfinite(start) || !std::isfinite(stop) || !std::isfinite(step)) return 0;
    if (step == 0.0) {
        return 1;
    }
    const Real quotient = std::abs((stop - start) / step);
    const Real intervals = std::floor(quotient * (1.0 + 1e-9));
    if (!(intervals < static_cast<Real>(std::vector<Real>().max_size()))) {
        throw std::length_error("a sweep has too many linear points");
    }
    return static_cast<std::size_t>(intervals) + 1;
}

/// Parameter sweep type
enum class StepType {
    LIN,    ///< Linear sweep: .step param R 1k 10k 1k
    DEC,    ///< Decade logarithmic sweep: .step dec param C 1p 1u 10
    OCT,    ///< Octave logarithmic sweep: .step oct param L 1n 1m 5
    LIST    ///< Explicit value list: .step param R list 1k 2k 5k 10k
};

/// Parameter sweep configuration
/// Describes a parameter sweep where a global parameter is varied
/// Examples:
///   .step param R 1k 10k 1k          (LIN: R=1k, 2k, ..., 10k)
///   .step dec param C 1p 1u 10       (DEC: 10 points per decade)
///   .step oct param L 1n 1m 5        (OCT: 5 points per octave)
///   .step param R list 1k 2k 5k 10k  (LIST: explicit values)
struct StepConfig {
    std::string param_name;     ///< Parameter to sweep (e.g., "R_value", "tau")
    StepType sweep_type;        ///< Sweep type (LIN/DEC/OCT/LIST)

    // For LIN/DEC/OCT sweeps
    Real start_value;           ///< Starting value
    Real stop_value;            ///< Ending value
    Real step_value;            ///< Step size (LIN) or points per decade/octave (DEC/OCT)

    // For LIST sweep
    std::vector<Real> list_values;  ///< Explicit list of values

    /// Generate sweep points based on sweep type
    std::vector<Real> generate_points() const {
        std::vector<Real> points;

        if (sweep_type == StepType::LIST) {
            if (std::ranges::any_of(list_values, [](Real value) { return !std::isfinite(value); })) return {};
            return list_values;
        }

        if (sweep_type == StepType::LIN) {
            // Calculate number of points first, then divide equally
            // This avoids floating-point accumulation errors
            const auto num = linear_sweep_point_count(start_value, stop_value, step_value);
            if (step_value == 0.0 && num == 1) return {start_value};
            for (std::size_t i = 0; i < num; ++i) {
                // The count is right already, so a value past the stop value is
                // past it by rounding only: the stop value, as in a DC sweep
                const Real value = start_value + step_value * static_cast<Real>(i);
                const bool past_stop = step_value > 0 ? value > stop_value : value < stop_value;
                points.push_back(past_stop ? stop_value : value);
            }
            return points;
        }

        if (sweep_type == StepType::DEC || sweep_type == StepType::OCT) {
            if (!std::isfinite(start_value) || !std::isfinite(stop_value) || !std::isfinite(step_value)) return {};
            const bool decades = sweep_type == StepType::DEC;
            const Real log_start = decades ? std::log10(start_value) : std::log2(start_value);
            const Real log_stop = decades ? std::log10(stop_value) : std::log2(stop_value);
            const Real density = std::max(1.0, std::trunc(step_value));
            const Real intervals = std::floor(std::abs(log_stop - log_start) * density);
            if (!(intervals < static_cast<Real>(points.max_size()))) {
                throw std::length_error("a sweep has too many logarithmic points");
            }
            const auto count = static_cast<std::size_t>(intervals);
            points.reserve(count + 1);
            points.push_back(start_value);
            for (std::size_t i = 1; i < count; ++i) {
                const Real log_value = log_start + (log_stop - log_start) * i / count;
                points.push_back(std::pow(decades ? 10.0 : 2.0, log_value));
            }
            if (count > 0) {
                points.push_back(stop_value);
            }
        }

        return points;
    }

    /// Number of points in this sweep
    std::size_t num_points() const {
        return generate_points().size();
    }
};

/// Temperature sweep configuration
/// Enables running analysis at multiple temperature points
/// Syntax: .TEMP temp1 temp2 temp3 ... (temperatures in Celsius)
/// Example: .TEMP -40 0 27 85 125
struct TemperatureSweep {
    std::vector<Real> temperatures;  ///< Temperature points [K] (converted from Celsius in parser)
    bool enabled = false;            ///< Whether temperature sweep is enabled
};

// ============================================================================
// Advanced analysis configurations (defined before SimulationConfig)
// ============================================================================

/// Sensitivity analysis configuration
/// Describes sensitivity analysis for DC operating point
/// Calculates d(output)/dP for each device parameter P
struct SensitivityConfig {
    /// The outputs of .SENS as the netlist writes them: v(<node>),
    /// v(<n1>,<n2>) or i(<voltage source>) (solvers::output_signal)
    std::vector<std::string> outputs;
    Real delta_relative = 1e-6;             ///< Step of a parameter, as a part of its value
    bool calculate_normalized = true;       ///< Calculate normalized sensitivity (dV/V)/(dP/P)
};

/// Monte Carlo distribution type
enum class DistributionType {
    UNIFORM,    ///< Uniform distribution [min, max]
    GAUSSIAN,   ///< Gaussian (normal) distribution N(μ, σ)
    LOGNORMAL,  ///< Log-normal distribution
};

/// Monte Carlo parameter variation
/// Describes statistical variation of a device parameter
struct MonteCarloVariation {
    std::string device_name;        ///< Device name (e.g., "R1", "*" for all resistors)
    std::string parameter_name;     ///< Parameter name (e.g., "resistance", "IS")
    DistributionType distribution;  ///< Distribution type
    Real nominal_value;             ///< Nominal value
    Real tolerance;                 ///< Tolerance (e.g., 0.05 for ±5%)
    Real sigma;                     ///< Standard deviation (for Gaussian)
    Real min_value;                 ///< Minimum value (for Uniform)
    Real max_value;                 ///< Maximum value (for Uniform)
};

/// Monte Carlo analysis configuration (.MC)
struct MonteCarloConfig {
    /// The analyses that the runs repeat: DC (the operating point and the
    /// sweep), AC and TRANSIENT
    std::set<SimMode> analyses;
    std::vector<MonteCarloVariation> variations;  ///< Parameter variations
    std::uint32_t num_runs = 1000;                ///< Number of Monte Carlo runs
    std::uint32_t seed = 0;                       ///< Random seed (0 = use time)
    std::vector<std::string> output_nodes;        ///< Nodes to track (e.g., {"out"})
    bool calculate_yield = true;                  ///< Calculate yield (% passing spec)
    Real spec_min = -std::numeric_limits<Real>::infinity();  ///< Spec minimum
    Real spec_max = std::numeric_limits<Real>::infinity();   ///< Spec maximum
};

/// The random numbers that gauss, agauss, unif, aunif and limit of an
/// expression draw (util::RandomFunction)
struct RandomNumbers {
    /// Uniform in [0, 1), and normal with mean 0 and standard deviation 1.
    /// Without them, as outside a Monte Carlo run, the functions give their
    /// nominal values.
    std::function<Real()> uniform;
    std::function<Real()> normal;
    /// The parameters whose definitions call a random function themselves, by
    /// their names in upper case: each use of one draws a new number from
    /// this definition, as in ngspice-47 (run 2026-12-24)
    std::map<std::string, std::string> redrawn;
};

/// Control command types
/// Defines the types of commands that can appear in .CONTROL/.ENDC blocks
enum class ControlCommandType {
    // Interactive commands
    RUN,        ///< Run simulation (execute current analysis)
    PLOT,       ///< Plot waveform (graphical output)
    PRINT,      ///< Print data to file or console
    SET,        ///< Set variable or option
    LET,        ///< Compute expression and assign to variable
    ECHO,       ///< Print message to console
    QUIT,       ///< Quit/exit simulation
    IF,         ///< Conditional branch (if-else-end)
    ELSE,       ///< Else branch
    END,        ///< End of if or foreach block
    FOREACH,    ///< Loop over values (foreach-end)
    WHILE,      ///< While loop (while-end)
    REPEAT,     ///< Repeat loop (repeat-end)
    SOURCE,     ///< Source external script file
    // Analysis commands
    DC,         ///< dc <source> <start> <stop> <step>
    AC,         ///< ac <type> <npoints> <fstart> <fstop>
    TRAN,       ///< tran <tstep> <tstop> [<tstart>] [<tmax>]
    OP,         ///< op, the operating point
    MEAS,       ///< meas <analysis> <name> <type> <signal> ...
    ALTER,      ///< alter <device> <param>=<value>
    ALTERMOD,   ///< altermod <model> <parameter>=<value> ..., up to the next reset
    ALTERPARAM, ///< alterparam [<subcircuit>] <name>=<value>, from the next reset on
    RESET,      ///< reset, which reads the netlist again
    UNKNOWN,    ///< Unknown command (for future extension)
    SENS,       ///< sens <output> [dc|ac ...]
    PZ,         ///< pz <input and output ports> <analysis type>
    SP,         ///< sp <dec|oct|lin> <npoints> <fstart> <fstop>
    NOISE,      ///< noise <output> <source> <frequency sweep>
    TF,         ///< tf <output> <source>
    BREAK,      ///< break [number of enclosing loops]
    CONTINUE,   ///< continue [number of enclosing loops], the next pass of a loop
    GOTO,       ///< goto <label>
    LABEL,      ///< label <name>
    DOWHILE,    ///< dowhile <condition>, tested after the body
    DISTO,      ///< disto <dec|oct|lin> <npoints> <fstart> <fstop> [<f2overf1>]
    WRDATA,     ///< wrdata <file> <signal> ...
    WRITE,      ///< write [<file>] [<signal> ...]
    SETPLOT,    ///< setplot <plot>, such as tran1
    UNSET,      ///< unset <variable>
    OPTION,     ///< option <name>[=<value>] ..., the options of the analyses from here on
    COMPOSE,    ///< compose <variable> values <value> ... or <parameter>=<value> ...
    STRCMP,     ///< strcmp <variable> <text> <text>
    DISPLAY,    ///< display [<signal> ...]
    DESTROY,    ///< destroy [<plot> ... | all]
    UNLET,      ///< unlet <variable> ...
    DEFINE,     ///< define <function>(<argument>, ...) <expression>
    UNDEFINE,   ///< undefine <function> ..., or * for all
    SETSEED,    ///< setseed [<number>], of sgauss() and its like
    SAVE,       ///< save <signal> ..., with those of .SAVE for the analyses from here on
    LINEARIZE,  ///< linearize [<signal> ...], a transient at even times
    FFT,        ///< fft <signal> ..., the spectra of a transient
    PSD,        ///< psd <points> <signal> ..., their power densities
    SPEC,       ///< spec <start> <stop> <step> <signal> ..., the spectra at these frequencies
    SETSCALE,   ///< setscale [<signal>], in place of the time or the frequency
    SETTYPE,    ///< settype <quantity> <signal> ...
    LOAD,       ///< load <raw file> ...
    WRS2P,      ///< wrs2p [<file>], the S-parameters of sp
    FOURIER     ///< fourier <frequency> <signal> ..., the table of .FOUR
};

/// Single control command
/// Represents a single command within a .CONTROL/.ENDC block
/// Example: "run", "plot v(out)", "print v(out) > output.txt"
struct ControlCommand {
    ControlCommandType type;          ///< Command type
    std::string raw_command;          ///< Raw command string (for parsing/debugging)
    std::vector<std::string> args;    ///< Command arguments (tokenized)
    std::size_t line_number = 0;      ///< Its line in the netlist file

    /// Of print, echo and display: the file behind > or >>, as written
    std::optional<std::string> output_file;
    bool append_output = false;       ///< it was >>

    /// Optional: Condition for IF command (e.g., "v(out) > 2.5")
    std::optional<std::string> condition;

    /// Optional: Nested commands for IF/FOREACH blocks
    std::vector<ControlCommand> nested_commands;
};

/// Control block (.CONTROL/.ENDC) (extended)
/// Represents a complete .CONTROL/.ENDC block with all its commands
/// Example:
///   .CONTROL
///     run
///     plot v(out)
///     print v(out) > output.txt
///   .ENDC
struct ControlBlock {
    std::vector<ControlCommand> commands;  ///< All commands in the block
    bool enabled = true;                   ///< Enable/disable block execution

    /// Variables defined in control block (let statements)
    std::map<std::string, Real> variables;

    /// Check if block is empty
    bool empty() const { return commands.empty(); }

    /// Get number of commands
    std::size_t size() const { return commands.size(); }
};

//=============================================================================
// S-parameter Analysis
//=============================================================================

/// Behavioral source type
enum class BehavioralSourceType {
    VOLTAGE,  ///< V={expression}
    CURRENT,  ///< I={expression}
};

/// Behavioral source parameters
struct BehavioralSourceParams {
    BehavioralSourceType type;
    std::string expression;  ///< Expression to evaluate (e.g., "V(in)*2", "sin(2*pi*1000*TIME)")
};

/// Port definition for S-parameter analysis
/// Defines a port with characteristic impedance for RF/microwave circuits
struct PortDefinition {
    std::uint32_t port_number = 0;  ///< Port number (1-indexed)
    std::string node_positive;      ///< Positive terminal node name
    std::string node_negative = "0"; ///< Negative terminal node name (default: GND)
    Real impedance = 50.0;          ///< Characteristic impedance [Ω] (default: 50Ω)
    std::string source;             ///< The voltage source that is this port, vport<n> for a .PORT line
};

/// S-parameter analysis configuration
struct SParameterConfig {
    std::vector<PortDefinition> ports;  ///< Port definitions
    Real start_freq = 1e6;              ///< Start frequency [Hz]
    Real stop_freq = 10e9;              ///< Stop frequency [Hz]
    std::uint32_t num_points = 100;     ///< Number of frequency points
    std::string sweep_type = "DEC";     ///< Sweep type: LIN/DEC/OCT
    bool enabled = false;               ///< Whether S-parameter analysis is enabled
};

/// S-parameter data at a single frequency point
struct SParameterPoint {
    Real frequency = 0.0;               ///< Frequency [Hz]
    std::vector<std::vector<Complex>> S_matrix;  ///< S-parameter matrix S[i][j]
};

/// S-parameter analysis result
/// Contains S-parameters across a frequency range
struct SParameterResult {
    std::vector<SParameterPoint> frequency_points;  ///< S-parameters at each frequency
    std::vector<PortDefinition> ports;  ///< Port definitions used
    bool success = false;               ///< Whether analysis completed successfully
};

// ============================================================================
// Worst-Case Analysis
// ============================================================================

/// Worst-case analysis configuration
/// Analyzes circuit performance across parameter variations to find worst-case scenarios
struct WorstCaseConfig {
    /// Analysis type for worst-case evaluation
    enum class AnalysisType {
        DC,     ///< DC operating point analysis
        TRAN,   ///< Transient analysis
        AC      ///< AC frequency response analysis
    };

    /// Objective function (maximize or minimize)
    enum class Objective {
        MAXIMIZE,  ///< Find maximum value of output variable
        MINIMIZE   ///< Find minimum value of output variable
    };

    /// Parameter variation type
    enum class VariationType {
        DEV,   ///< Device variation (process variation)
        LOT,   ///< Lot-to-lot variation
        BOTH   ///< Both device and lot variations
    };

    /// Corner case type
    enum class CornerCase {
        TYP,    ///< Typical case (nominal values)
        WORST,  ///< Worst-case corner
        BEST,   ///< Best-case corner
        ALL     ///< All corner combinations
    };

    /// Parameter variation specification
    struct ParameterVariation {
        std::string parameter_name;       ///< e.g., "R1.resistance", "Q1.BF"
        VariationType type = VariationType::DEV;
        Real deviation_percent = 10.0;    ///< ±X% variation from nominal
        Real min_value = 0.0;             ///< Minimum value (optional, overrides deviation)
        Real max_value = 0.0;             ///< Maximum value (optional, overrides deviation)
        bool use_absolute_limits = false; ///< Use min/max instead of deviation_percent
    };

    AnalysisType analysis_type = AnalysisType::DC;
    Objective objective = Objective::MAXIMIZE;
    std::string output_variable;          ///< e.g., "v(out)", "i(vload)"
    CornerCase corner_case = CornerCase::ALL;
    std::vector<ParameterVariation> variations;
    bool enabled = false;                 ///< Whether worst-case analysis is enabled
};

/// Worst-case analysis result for a single case
struct WorstCaseCaseResult {
    std::string case_name;                      ///< e.g., "R1.resistance=900,R2.resistance=1000"
    std::map<std::string, Real> parameter_values;  ///< Actual parameter values used
    Real output_value = 0.0;                    ///< Value of output variable
    bool success = false;                       ///< Whether this case gave the output
    std::string error;                          ///< Why not
};

/// Worst-case analysis result
/// Contains results for all corner cases and identifies worst/best cases.
/// "Worst" is the end that the objective asks for: the largest output for
/// MAX, the smallest for MIN.
struct WorstCaseResult {
    std::vector<WorstCaseCaseResult> all_cases;  ///< Results for all corner combinations, the nominal one first
    std::string worst_case_name;                 ///< Name of worst case
    Real worst_value = 0.0;                      ///< Worst-case output value
    std::map<std::string, Real> worst_parameter_values;  ///< Parameter values at worst case
    std::string best_case_name;                  ///< Name of best case
    Real best_value = 0.0;                       ///< Best-case output value
    std::map<std::string, Real> best_parameter_values;   ///< Parameter values at best case
    Real nominal_value = 0.0;                    ///< Nominal (typical) case value
    bool success = false;                        ///< Whether analysis completed successfully
};

// ============================================================================
// Circuit Optimization
// ============================================================================

/// Circuit optimization configuration
/// Uses numerical optimization to find optimal circuit parameter values
struct OptimizerConfig {
    /// Optimization algorithm
    enum class Algorithm {
        COBYLA,      ///< Constrained Optimization BY Linear Approximation (derivative-free)
        BOBYQA,      ///< Bound Optimization BY Quadratic Approximation (derivative-free)
        SLSQP,       ///< Sequential Least Squares Programming (gradient-based)
        NELDERMEAD   ///< Nelder-Mead simplex (derivative-free)
    };

    /// What to do with the objective
    enum class Objective {
        MINIMIZE,  ///< Minimize objective function
        MAXIMIZE,  ///< Maximize objective function
        TARGET     ///< Bring it to the value of `target`
    };

    /// Analysis type for optimization
    enum class AnalysisType {
        DC,    ///< DC operating point analysis
        TRAN,  ///< Transient analysis
        AC     ///< AC small-signal analysis
    };

    /// Parameter specification for optimization
    struct OptimizationParameter {
        std::string parameter_name;  ///< e.g., "R1.resistance", "C1.capacitance"
        Real initial_value = 1.0;    ///< Initial guess
        Real lower_bound = 0.0;      ///< Lower bound (box constraint)
        Real upper_bound = 1e6;      ///< Upper bound (box constraint)
    };

    /// Constraint specification
    struct Constraint {
        std::string measure_name;    ///< .MEASURE name, v(<node>) or i(<source>)
        Real lower_bound = -std::numeric_limits<Real>::infinity();  ///< Lower bound
        Real upper_bound = std::numeric_limits<Real>::infinity();   ///< Upper bound
    };

    /// NLopt-compatible tolerance specification
    struct Tolerances {
        Real xtol_rel = 1e-4;  ///< Relative tolerance on optimization parameters
        Real xtol_abs = 0.0;   ///< Absolute tolerance on optimization parameters (0 = not used)
        Real ftol_rel = 1e-4;  ///< Relative tolerance on objective function
        Real ftol_abs = 0.0;   ///< Absolute tolerance on objective function (0 = not used)
    };

    Algorithm algorithm = Algorithm::COBYLA;
    Objective objective = Objective::MINIMIZE;
    std::string objective_measure;               ///< .MEASURE name, v(<node>) or i(<source>) to optimize
    Real target = 0.0;                           ///< The objective's value for Objective::TARGET
    std::vector<OptimizationParameter> parameters;
    std::vector<Constraint> constraints;

    // Stopping criteria (NLopt-compatible)
    std::uint32_t max_evaluations = 1000;       ///< Maximum function evaluations
    Real max_time = 0.0;                        ///< Maximum optimization time [seconds] (0 = no limit)
    Tolerances tolerances;                       ///< NLopt-compatible tolerance settings

    // Which analysis gives an objective or a constraint v() or i(): the
    // operating point, the end of the transient, or the magnitude at the
    // last frequency
    AnalysisType analysis_type = AnalysisType::DC;

    // The transient of a circuit in memory (when analysis_type == TRAN)
    Real tran_start = 0.0;      ///< Start time [s]
    Real tran_stop = 1e-3;      ///< Stop time [s]
    Real tran_step = 1e-6;      ///< Time step [s]

    // The AC analysis of a circuit in memory (when analysis_type == AC)
    Real ac_start_freq = 1.0;   ///< Start frequency [Hz]
    Real ac_stop_freq = 1e6;    ///< Stop frequency [Hz]
    std::uint32_t ac_points_per_decade = 10;  ///< Points per decade (for DEC sweep)

    bool enabled = false;                       ///< Whether optimization is enabled
};

/// Circuit optimization result
struct OptimizerResult {
    std::map<std::string, Real> optimal_parameters;  ///< Optimal parameter values
    Real optimal_value = 0.0;                        ///< Minimized value: the objective, negated for MAX, or (objective - target)^2
    Real objective_value = 0.0;                      ///< The objective at the optimum
    std::vector<Real> constraint_values;             ///< Of OptimizerConfig::constraints, at the optimum
    std::uint32_t num_evaluations = 0;               ///< Number of function evaluations
    std::uint32_t num_iterations = 0;                ///< Number of iterations
    bool success = false;                            ///< Whether the optimum meets the constraints
    std::string message;                             ///< Status message
};

/// DC sweep configuration
/// Describes a DC sweep analysis where a source, a resistor, the temperature or a
/// parameter of the netlist is varied
/// Note: DCSweepPoint and DCSweepResult are defined in matrix_types.hpp due to DenseVector dependency
struct DCSweepConfig {
    std::string source_name = "";  ///< Voltage or current source, resistor, TEMP, or the parameter to sweep
    Real start_value = 0.0;         ///< Starting value [V, A, ohm or C]
    Real stop_value = 0.0;          ///< Ending value
    Real step_value = 1.0;          ///< Step size (LIN), or points per decade or octave (DEC, OCT)

    /// Optional nested sweep (for 2D sweeps)
    /// Example: .dc V1 0 5 0.5 V2 0 3 1
    std::shared_ptr<DCSweepConfig> nested_sweep = nullptr;

    /// source_name is a global parameter of the netlist, which is read again
    /// for each value (SimulationConfig::read_with_parameters)
    bool parameter = false;
    StepType sweep_type = StepType::LIN;
    std::vector<Real> list_values{};  ///< those of a LIST

    /// The swept values in their order
    std::vector<Real> values() const {
        // A linear sweep goes from start to stop, whatever the sign of its step
        const Real size = std::abs(step_value);
        const Real step = sweep_type == StepType::LIN && stop_value < start_value ? -size : size;
        return StepConfig{source_name, sweep_type, start_value, stop_value, step, list_values}.generate_points();
    }

    /// The name of its scale in the files of wrdata, as ngspice-47 has it
    std::string scale_name() const { return parameter ? source_name : "v-sweep"; }

    /// Number of points in this sweep
    std::size_t num_points() const {
        return sweep_type == StepType::LIN ? linear_sweep_point_count(start_value, stop_value, step_value)
                                           : values().size();
    }
};

/// One of several sweeps of an analysis. Of those selected by control
/// commands, the output commands before the first sweep apply to every plot,
/// and subsequent ones belong to the preceding sweep of their analysis. Of
/// several analysis lines, every output line applies to each.
template<class Sweep>
struct ControlWaveformSweep {
    Sweep sweep;
    std::size_t first_print;
    std::size_t first_measure;
};

/// A file that the wrdata or the write command of a .CONTROL block writes
/// (output::write_data_table, output::write_raw_plot)
struct DataFileRequest {
    enum class Form {
        TABLE,  ///< of wrdata: columns of numbers
        RAW,    ///< of write: a plot of a SPICE3 raw file
        TEXT,   ///< of print, echo and display with > or >>: `text`
        TOUCHSTONE  ///< of wrs2p: the S-parameters of sp
    };
    Form form = Form::TABLE;
    std::string path;                  ///< as written, from the folder where the program was started
    std::vector<std::string> signals;  ///< of the analysis, or expressions of them
    bool one_scale = false;            ///< set wr_singlescale
    bool with_names = false;           ///< set wr_vecnames
    bool append = false;               ///< set appendwrite
    int digits = 8;                    ///< behind the point, in a table: set numdgt
    bool ascii = false;                ///< a raw file as text: set filetype=ascii
    /// The commands that write one file, from one without appendwrite on, have
    /// one number: that whose analysis runs first begins the file, the others follow in
    /// it, and a lower number no longer writes it. 0: it adds to a file from before
    std::size_t file = 0;
    /// Of a raw file, when it is not that of the analysis: set curplotname and
    /// curplottitle, and the plots of setplot new
    std::optional<std::string> plot_name = {}, plot_title = {};
    std::string text = {};
    bool of_variables = false;         ///< from setplot new: its waveforms have scales of their own
    std::size_t part = 0;              ///< of which plot of the analysis: 0 the densities of a noise, 1 its totals
};

/// What the points of a waveform stand for: the times of a transient, the
/// frequencies of AC, the values of a DC sweep, or their own numbers
struct WaveformScale {
    std::string plot;              ///< whose points they are, tran1; empty for numbers
    std::string name;              ///< time, frequency, v-sweep, index: in the files of wrdata
    std::string title;             ///< Time (s), Frequency (Hz), the swept source, Index: in the tables of print
    std::vector<Real> x;
    std::string outer_title = {};  ///< the outer source of a nested DC sweep
    std::vector<Real> outer = {};  ///< its value at each point, or none
    bool whole = false;            ///< these are all points of the plot, in their order
    std::string quantity = {};  ///< of settype, for a raw file

    /// Whether a waveform with this scale stands in the tables of a plot
    bool is_that_of(const std::string& other) const { return whole && plot == other; }

    bool operator==(const WaveformScale&) const = default;
};

/// A waveform that the commands of a .CONTROL block have computed from the
/// results of an analysis: let p=v(a)*i(V1), or print db(v(b)/v(a)) in AC. It
/// has a value for each point of the analysis, or for those of its own scale:
/// a range, v(b)[2,4], and a row, vector(5).
struct ComputedWaveform {
    std::string title;            ///< the variable, or the expression as written
    std::vector<Complex> values;
    bool complex = false;         ///< whether the imaginary parts count
    std::shared_ptr<const WaveformScale> scale = {};
    std::string quantity = {};    ///< voltage, impedance, notype: when the title does not tell it
};

/// Those of one analysis. Where a line names a signal, v(@#<k>) is the one at
/// the place k (solvers::computed_waveform).
using ComputedWaveforms = std::vector<std::shared_ptr<const ComputedWaveform>>;

/// One analysis that the program runs: by its kind, the place of its request in
/// the lists of the SimulationConfig, and the settings of the devices for it
struct AnalysisRequest {
    enum class Kind {
        DC,       ///< control_sweeps.dc[index]
        OP,       ///< output.print_op_signals from index on, up to the next OP
        PZ,       ///< earlier_pz[index], or pz after them
        TF,       ///< earlier_tf[index], or tf
        SENS,     ///< sensitivity.outputs, `count` of them from index on
        AC_SENS,  ///< ac_sensitivity[index]
        TRAN,     ///< control_sweeps.tran[index]
        AC,       ///< control_sweeps.ac[index]
        SP,       ///< control_sweeps.sp[index], between the ports of sparam
        DISTO,    ///< control_sweeps.disto[index]
        NOISE,    ///< earlier_noise[index], or noise
        SPECTRUM, ///< of the commands fft, psd and spec
        LOADED    ///< a plot of a raw file, of the command load
    };
    static constexpr std::size_t kAllAlterations = static_cast<std::size_t>(-1);
    static constexpr std::size_t kAllSaved = static_cast<std::size_t>(-1);

    Kind kind;
    std::size_t index = 0;
    std::size_t count = 1;
    /// How many alterations of the .CONTROL block come before it
    /// (parser::ControlAlterations)
    std::size_t alterations = kAllAlterations;
    /// The files that hold signals of its result
    std::vector<DataFileRequest> data_files = {};
    /// The lines that the commands print and echo of the .CONTROL block write
    /// behind its output
    std::string text = {};
    /// The result, when a command behind it has read it while the netlist was
    /// parsed; else the program computes it (solvers::run_requested_analysis)
    std::shared_ptr<solvers::RequestedAnalysis> result = {};
    /// Those that its tables, files and measures name
    ComputedWaveforms waveforms = {};
    /// Those of the command meas with an x of their own (MeasureConfig::over). The others
    /// are among SimulationConfig::measures.
    std::vector<MeasureConfig> measures = {};
    /// A command has given the result, from that of another request or from a file:
    /// linearize (TRAN), fft (SPECTRUM) or load (LOADED). The lines of the netlist and the output files of
    /// the program are for that one.
    bool derived = false;
    /// How many of output.saved_signals its files keep: the command save adds
    /// to them for the analyses behind it
    std::size_t saved = kAllSaved;
};

namespace solvers {

struct PeriodicOptions {
    Real period;  ///< Known drive period, seconds
    Real step;    ///< Fixed backward Euler step, seconds
    Real relative = 1e-6;
    Real voltage_tolerance = 1e-7;
    Real current_tolerance = 1e-9;
    std::uint32_t max_corrections = 12;
};

}  // namespace solvers

struct SimulationConfig;

/// The circuit of a netlist that was read more than once, for another
/// temperature or by a reset, and the configuration that it refers to
struct NetlistReading {
    std::shared_ptr<circuit::CircuitGraph> circuit;
    std::shared_ptr<SimulationConfig> config;
};

/// Simulation configuration
struct SimulationConfig {
    // Common settings
    Real temperature = 300.15; ///< Temperature [K] (27°C)
    bool temperature_explicitly_set = false; ///< True if temperature was set via .TEMP or .OPTIONS TEMP
    /// The command option temp= of a .CONTROL block has set it, in place of the netlist's lines
    bool temperature_by_command = false;
    Real gmin = 1e-12;         ///< Minimum conductance [S]
    /// .OPTIONS WNFLAG: W over NF, not W, chooses among the cards nch.1,
    /// nch.2, ... of a BSIM4 transistor
    bool bins_by_finger_width = false;
    /// SCALE of .OPTIONS: the sizes on the lines of M, R, C and D elements
    /// are in units of so many metres (docs/spec/MODEL_LIBRARIES.md, rule 6)
    Real size_scale = 1.0;
    Real cshunt = 0.0;         ///< Capacitance from each node of the netlist to ground [F] (.OPTIONS CSHUNT), 0 for none
    std::uint64_t seed = 1;    ///< That of the random waveforms of sources, TRNOISE and TRRANDOM (.OPTIONS SEED)

    // Initial conditions
    std::map<std::string, Real> nodeset;  ///< .NODESET V(node)=value (DC initial guess)
    std::map<std::string, Real> ic;       ///< .IC V(node)=value (Transient initial condition)

    // Global parameters and functions
    std::map<std::string, Real> global_params;  ///< .PARAM name=value (Global parameters)
    std::map<std::string, std::string> global_funcs;  ///< .FUNC name(args) {expr} (Global functions)
    RandomNumbers random;  ///< What the random functions of the expressions draw from

    // Global nodes
    std::set<std::string> global_nodes;  ///< .GLOBAL node1 node2 ... (Global nodes accessible across subcircuits)

    // Parameter sweeps
    std::vector<StepConfig> step_configs;  ///< .STEP parameter sweep configurations

    // Temperature sweep
    TemperatureSweep temp_sweep;  ///< .TEMP temperature sweep configuration

    /// Reads the netlist again for a temperature [K]. Set where values of
    /// the netlist (parameters, elements, models, .IF) read TEMPER, whose
    /// value is that of the temperature at which the netlist was read: an
    /// analysis at another one needs the circuit from here, whose subcircuits
    /// are expanded.
    std::function<NetlistReading(Real)> read_at_temperature;

    /// Reads the netlist again with other values of global parameters, by
    /// their names, at a temperature [K]: a DC sweep of a parameter takes each
    /// of its circuits from here. The random numbers are the same ones, the
    /// subcircuits are expanded, and the alterations in force in the circuit
    /// of this configuration (ControlSweeps::alterations) are made. Set in
    /// every netlist that the parser has read.
    std::function<NetlistReading(const std::map<std::string, Real>&, Real)> read_with_parameters;

    // DC sweep
    DCSweepConfig dc_sweep;   ///< .DC sweep configuration (supports nested/2D sweeps)
    bool dc_sweep_enabled = false;  ///< Whether DC sweep is requested

    // The analyses the netlist asks for, as the parser read them: a .OP, a
    // complete .TRAN and a .AC (or the ac command of a .control block); a DC
    // sweep is dc_sweep_enabled. The program runs these (main.cpp), and the
    // operating point when the netlist asks for none.
    bool op_requested = false;
    bool tran_requested = false;
    bool ac_requested = false;
    std::optional<solvers::PeriodicOptions> periodic;  ///< One standalone .PSS

    /// Whether the netlist asks for no analysis: it then runs the operating
    /// point as if it had .OP
    bool asks_for_no_analysis() const {
        return !periodic && !op_requested && !dc_sweep_enabled && !tran_requested && !ac_requested && !tf.enabled &&
               sensitivity.outputs.empty() && ac_sensitivity.empty() && !noise.enabled && !pz.enabled &&
               !sparam.enabled && !distortion.enabled;
    }

    // Every directive the parser read, by its name in upper case (.TRAN,
    // .SENS, ...), so that a program can say which of them it does not run
    std::set<std::string> directives_read;

    // Device models
    ModelTable models;  ///< .MODEL definitions (model_name -> ModelDefinition)
    /// The .MODEL lines inside each .SUBCKT, by the subcircuit's name: they
    /// are local to its body, where they hide a global model of their name,
    /// as in ngspice-47 (the parser's BodyLineReader)
    std::map<std::string, ModelTable> subcircuit_models;
    /// The .SUBCKT whose body holds the definition of another, by the name of
    /// that one, which is <outer>.<inner>: its models are visible there too
    std::map<std::string, std::string> subcircuit_around;
    /// The elements whose current a B expression reads, I(name), and which
    /// have no branch current of their own: by scope (the name of the
    /// .SUBCKT in upper case, "" for the top level) and by the element's name
    /// in upper case, the number of its probe in the scope. The parser puts a
    /// 0 V source in series with the first terminal of each (its
    /// read_current_probes and apply_current_probe)
    std::map<std::string, std::map<std::string, std::size_t>> current_probes;
    /// The terminals whose current an output names (.PRINT, .MEASURE and
    /// others): by the element with the names of its instances, in upper case
    /// (X1.M1), and by the number of the terminal, what the outputs call it
    /// (X1.M1:d). The parser's read_output_probes and apply_output_probes
    std::map<std::string, std::map<std::size_t, std::string>> output_probes;
    /// An operating value of a device that an output names, as @M1[gm]
    /// (devices::Device::operating_values)
    struct DeviceValue {
        std::string signal;  ///< what the outputs call it, @X1.M1[gm]
        std::string device;  ///< with the names of its instances, X1.M1
        std::string value;   ///< in lower case, gm
    };
    std::vector<DeviceValue> device_values;

    /// Find a .MODEL definition by name, ignoring case as SPICE does.
    /// Elements and subcircuit expansion look models up only through this.
    /// @return the definition, or nullptr if no model has that name
    const ModelDefinition* find_model(std::string_view name) const {
        const auto it = models.find(name);
        return it != models.end() ? &it->second : nullptr;
    }

    // DC analysis settings
    struct DC {
        std::uint32_t max_iterations = 100;
        Real abstol = 1e-12; ///< Absolute tolerance [A or V]
        Real reltol = 1e-3;  ///< Relative tolerance
        Real vntol = 1e-6;   ///< Voltage tolerance [V]

        // Source Stepping
        bool enable_source_stepping = false;        ///< Enable source stepping for difficult circuits
        std::uint32_t source_stepping_steps = 10;   ///< Number of stepping iterations
        Real source_stepping_start = 0.01;          ///< Starting fraction (1% of final value)
        std::uint32_t source_stepping_max_iterations = 0; ///< Max iterations per step (ITL6, 0=use ITL1)
        std::uint32_t dc_sweep_max_iterations = 0;        ///< DC sweep max iterations per point (ITL2, 0=use ITL1)

        /// When Newton's method alone does not converge, try Gmin stepping and
        /// then source stepping (.OPTIONS OP_FALLBACK, 0 turns it off)
        bool op_fallback = true;

        // Gmin Stepping
        bool enable_gmin_stepping = false;          ///< Enable Gmin stepping for difficult circuits
        std::uint32_t gmin_stepping_steps = 5;      ///< Number of Gmin stepping iterations
        Real gmin_start = 1e-6;                     ///< Starting Gmin conductance [S]
        Real gmin_end = 1e-12;                      ///< Final Gmin conductance [S] (same as global gmin)

        // Dynamic Gmin
        bool enable_dynamic_gmin = false;           ///< Enable adaptive Gmin adjustment (ngspice-style)
        Real dynamic_gmin_start = 1e-12;            ///< Initial dynamic Gmin [S]
        Real dynamic_gmin_min = 1e-12;              ///< Minimum dynamic Gmin [S]
        Real dynamic_gmin_max = 1e-3;               ///< Maximum dynamic Gmin [S]
        Real dynamic_gmin_increase_factor = 10.0;   ///< Multiplier when increasing Gmin after stalls
        Real dynamic_gmin_decrease_factor = 0.2;    ///< Multiplier when decreasing Gmin after improvement
        std::uint32_t dynamic_gmin_stall_iterations = 4; ///< Iterations without improvement before increase
        Real dynamic_gmin_improvement_threshold = 0.1;   ///< Required residual improvement ratio per iteration
        Real dynamic_gmin_residual_target = 1e-9;    ///< Residual level to aggressively relax Gmin

        // Continuation (Homotopy) method
        bool enable_continuation_method = false;     ///< Enable continuation after other methods
        std::uint32_t continuation_steps = 8;        ///< Number of continuation homotopy steps
        Real continuation_start = 0.05;              ///< Starting lambda (0..1)

        // Pseudo-transient fallback
        bool enable_pseudo_transient = false;        ///< Enable pseudo-transient after Newton failure
        Real pseudo_transient_dt = 1e-9;             ///< First artificial timestep [s]
        std::uint32_t pseudo_transient_steps = 200;  ///< Most pseudo steps
        Real pseudo_transient_capacitance = 1e-12;   ///< Virtual capacitance to ground [F]

        // Voltage Limiting
        bool enable_voltage_limiting = true;        ///< Enable PN junction voltage limiting for better convergence
    } dc;

    // Transient analysis settings
    struct Transient {
        Real start_time = 0.0;         ///< Start time [s]
        Real end_time = 1e-3;          ///< End time [s]
        Real max_step = 1e-6;          ///< Maximum timestep [s]
        Real min_step = 1e-15;         ///< Minimum timestep [s] (the counterpart of ngspice's delmin, relaxed)
        Real initial_step = 1e-9;      ///< Initial timestep [s]

        bool use_adaptive_timestep = false; ///< Enable adaptive timestep control
        bool use_initial_conditions = false; ///< UIC: Skip DC op-point, start from zero (for step response)

        IntegrationMethod method = IntegrationMethod::TRAPEZOIDAL;
        ErrorEstimation error_est = ErrorEstimation::PREDICTOR_CORRECTOR;

        // Relaxed to defaults that follow ngspice
        Real lte_abstol = 1e-6; ///< Local truncation error (absolute)
        Real lte_reltol = 1e-3; ///< Local truncation error (relative)
        Real trtol = 7.0;       ///< Truncation tolerance (ngspice TRTOL)
        Real chgtol = 1e-14;    ///< Charge tolerance [Coulombs] (ngspice CHGTOL)

        // Newton-Raphson convergence tolerances
        std::uint32_t max_iterations = 20; ///< Maximum Newton-Raphson iterations (ITL4)
        Real abstol = 1e-12;   ///< Absolute tolerance
        Real reltol = 1e-3;    ///< Relative tolerance
        Real vntol = 1e-6;     ///< Voltage tolerance

        /// Maximum of accepted steps (ITL5); 0: no limit. Without it as many as the
        /// .TRAN line needs (TransientSolver::begin_run)
        std::optional<std::uint32_t> max_timesteps;

        std::uint32_t max_order = 2; ///< Highest automatic order; 3 adds BDF3, which can feed weakly damped resonances
        bool adaptive_order = true;  ///< Automatic order for adaptive steps unless METHOD was named
        bool prefer_trapezoidal = false; ///< Use TRAPEZOIDAL instead of GEAR2 for order-2 (default: false = use GEAR2/BDF2)
    } transient;

    /// Times in place of those of each .TRAN line and tran command (parser::GivenValues)
    using TransientTimes = std::vector<std::pair<Real Transient::*, Real>>;
    TransientTimes given_times;

    // AC analysis settings
    struct AC {
        /// Frequency sweep type
        enum class SweepType {
            LIN,  ///< Linear sweep (equal spacing)
            DEC,  ///< Decade sweep (logarithmic, 10x per decade)
            OCT   ///< Octave sweep (logarithmic, 2x per octave)
        };

        SweepType sweep_type = SweepType::DEC;  ///< Sweep type (default: decade)
        Real start_freq = 0.0;                  ///< Start frequency [Hz] (0 when no .ac is given)
        Real stop_freq = 0.0;                   ///< Stop frequency [Hz]
        std::uint32_t num_points = 100;         ///< Number of frequency points

        std::string input_source = "Vin";       ///< Input source name for AC stimulus
        Real input_magnitude = 1.0;             ///< AC input magnitude (V or A)
        Real input_phase = 0.0;                 ///< AC input phase [degrees]
    } ac;
    // Distortion analysis
    /// .DISTO DEC|OCT|LIN <points> <fstart> <fstop> [<f2overf1>]
    struct Distortion {
        AC sweep;                        ///< the frequencies of the first tone, read as .AC reads them
        std::optional<Real> f2_over_f1;  ///< the second tone lies at this times sweep.start_freq; one tone without it
        bool enabled = false;
    } distortion;
    struct ControlSweeps {
        /// Every analysis of the netlist in the order in which it is run: the
        /// commands of the .CONTROL block, then the lines, by kind as in Kind
        std::vector<AnalysisRequest> order;
        std::vector<ControlWaveformSweep<DCSweepConfig>> dc;
        std::vector<ControlWaveformSweep<Transient>> tran;
        std::vector<ControlWaveformSweep<AC>> ac;
        std::vector<ControlWaveformSweep<Distortion>> disto;
        std::vector<SParameterConfig> sp;  ///< their frequencies
        // A single history belongs to the circuit, even when a solver copies the config.
        std::shared_ptr<parser::ControlAlterations> alterations;
        /// The netlist as it was read before each `reset` or `option` of the .CONTROL
        /// block, in order, each with the analyses that the commands up to that one
        /// ask for; this configuration belongs to the reading after the last.
        /// Their subcircuits are not expanded.
        std::vector<NetlistReading> before_reset;
        /// What print and echo write before the first analysis of the block, and in files
        std::string first_text;
        std::vector<DataFileRequest> first_files;
    } control_sweeps;

    // Measure statements
    std::vector<MeasureConfig> measures;  ///< .measure statements to evaluate after simulation

    // Output control
    struct Output {
        std::vector<std::string> print_signals;  ///< .print specified signals (e.g., "v(out)", "i(v1)")
        std::vector<std::string> print_tran_signals;  ///< the signals of .PRINT TRAN, in order
        std::vector<std::string> print_dc_signals;    ///< the signals of .PRINT DC, in order
        std::vector<std::string> print_op_signals;    ///< the signals of .PRINT OP, in order
        std::vector<std::string> print_ac_signals;    ///< the signals of .PRINT AC, in order
        std::vector<std::string> print_disto_signals; ///< the signals of .PRINT DISTO, in order
        std::vector<std::string> save_signals;   ///< .save specified signals
        bool save_all = true;                    ///< Default: save all signals (no .save directive)
        /// The signals of the .SAVE lines, in order, and of the command save
        /// (AnalysisRequest::saved), which the output files
        /// keep alone when there is one (output::SavedSignals); the print
        /// command of a .control block does not add to them, as in ngspice
        std::vector<std::string> saved_signals;
        /// Those of the .PROBE lines, which add to them
        std::vector<std::string> probe_signals;
        /// .OPTIONS SAVECURRENTS: every current is among them, and each
        /// element, those in instances too, has the probes for its own
        bool save_currents = false;
    } output;

    // Sensitivity analysis
    SensitivityConfig sensitivity;  ///< .sens sensitivity analysis configuration

    // Transfer function analysis
    struct TF {
        std::string output_signal;  ///< Output signal (e.g., "v(out)", "i(vload)")
        std::string input_source;   ///< Input source name (e.g., "Vin")
        bool enabled = false;       ///< Whether TF analysis is requested
    } tf;

    /// .NOISE V(<out>[,<ref>]) <source> DEC|OCT|LIN <points> <fstart> <fstop>
    struct Noise {
        bool enabled = false;
        std::string output_node;     ///< <out>
        std::string reference_node;  ///< <ref>, ground when not given
        std::string input_source;    ///< the independent source the noise is referred to
        AC sweep;                    ///< the frequencies, read as .AC reads them
        /// The number behind them, which asks for the parts of each element: `all` has them
        bool with_parts = false;
    } noise;

    // Fourier analysis
    struct Fourier {
        Real fundamental_freq = 1000.0;  ///< Fundamental frequency [Hz]
        std::string signal;              ///< The first signal to analyze (e.g., "v(out)")
        std::vector<std::string> signals; ///< Every signal of the .FOUR line, in order
        bool enabled = false;            ///< Whether Fourier analysis is requested
        std::uint32_t num_harmonics = 9; ///< Number of harmonics to calculate (default: 9)
    } fourier;

    // Pole-Zero analysis
    struct PZ {
        std::string node1;        ///< First node for transfer function (e.g., "out")
        std::string node2;        ///< Second node for transfer function (e.g., "0" for ground)
        std::string input_source; ///< Input source name (e.g., "Vin")
        enum class AnalysisType {
            POLES_ONLY,   ///< Calculate poles only
            ZEROS_ONLY,   ///< Calculate zeros only
            POLES_ZEROS   ///< Calculate both poles and zeros
        };
        AnalysisType type = AnalysisType::POLES_ZEROS;  ///< Analysis type
        bool enabled = false;  ///< Whether PZ analysis is requested
        enum class Drive { NAMED_SOURCE, VOLTAGE_PORT, CURRENT_PORT };
        Drive drive = Drive::NAMED_SOURCE;
        std::string input_positive, input_negative;  ///< Input terminals for VOL or CUR
    } pz;  ///< Last request (also used by single-analysis callers)
    std::vector<PZ> earlier_pz;  ///< Earlier requests in execution order

    // Monte Carlo analysis
    MonteCarloConfig monte_carlo;  ///< Monte Carlo analysis configuration

    // S-parameter analysis
    SParameterConfig sparam;  ///< S-parameter analysis configuration

    // Worst-case analysis
    WorstCaseConfig wcase;  ///< Worst-case analysis configuration, the last .WCASE line's
    std::vector<WorstCaseConfig> earlier_wcase;  ///< Those of the lines before it

    // Circuit optimization
    OptimizerConfig optimizer;  ///< Circuit optimization configuration, the last .OPTIMIZE line's
    std::vector<OptimizerConfig> earlier_optimizer;  ///< Those of the lines before it

    // Control block
    std::optional<ControlBlock> control_block;  ///< .CONTROL/.ENDC block (if present)

    // Logging settings
    struct Logging {
        std::string level = "info"; ///< trace/debug/info/warn/error
        bool console = true;
        std::string file_path = ""; ///< Empty = disabled
        bool noise_detail = false;  ///< Enable detailed noise contribution logs
    } logging;

    /// .OPTIONS TNOM in netlist units, the reference for models with no TNOM.
    std::optional<Real> nominal_temperature_celsius;

    /// Each AC .SENS line has its own outputs and frequency sweep.
    struct ACSensitivity {
        std::vector<std::string> outputs;
        AC sweep;
    };
    std::vector<ACSensitivity> ac_sensitivity;
    std::vector<TF> earlier_tf;        ///< Earlier requests in execution order, followed by tf.
    std::vector<Noise> earlier_noise;  ///< Earlier requests in execution order, followed by noise.

    // Set by the host. A deck can select only a model in this library.
    std::shared_ptr<const osdi::Catalog> osdi_catalog;
};

/// Solver convergence status
enum class ConvergenceStatus {
    SUCCESS,            ///< Converged successfully
    MAX_ITERATIONS,     ///< Maximum iterations reached
    SINGULAR_MATRIX,    ///< Matrix is singular
    TIMESTEP_TOO_SMALL, ///< Timestep is too small
    NUMERICAL_ERROR,    ///< Numerical error
};

/// Solver statistics
struct SolverStats {
    std::uint64_t total_iterations = 0;
    std::uint64_t function_evals = 0;
    std::uint64_t jacobian_evals = 0;
    std::uint64_t linear_solves = 0;
    std::uint32_t timestep_rejects = 0;
    Real total_time_seconds = 0.0;
    /// Voltage rows outside tolerance at the Newton limit, in decreasing order of change.
    std::vector<std::uint32_t> unsettled_rows{};
};

/// Noise source representation
/// Represents a single noise source in the circuit, either voltage or current.
/// Spectral density is in V²/Hz for voltage sources or A²/Hz for current sources.
struct NoiseSource {
    std::string name;        ///< Noise source identifier (e.g., "R1_thermal", "Q1_shot_ib")
    NodeId node_p;           ///< Positive terminal node
    NodeId node_n;           ///< Negative terminal node (0 for grounded)
    Real spectral_density;   ///< Noise spectral density (V²/Hz or A²/Hz)
    bool is_current;         ///< true: current source, false: voltage source
    // Additional terminal currents driven by this same random source.
    // For a series voltage source these weights are admittances [S].
    std::vector<std::pair<NodeId, Complex>> terminal_weights{};
};

/// Fourier harmonic component
/// Represents a single harmonic component in the Fourier series
struct FourierHarmonic {
    std::uint32_t harmonic_number;  ///< Harmonic number (1=fundamental, 2=2nd, etc.)
    Real frequency;                 ///< Frequency [Hz]
    Real magnitude;                 ///< Magnitude (amplitude) [V or A]
    Real phase_degrees;             ///< Phase in degrees [°]
    Real normalized_mag;            ///< Magnitude normalized to fundamental (ratio)
    Real normalized_phase;          ///< Phase normalized to fundamental [°]
};

/// Fourier analysis result
/// Contains DC component, fundamental, and harmonics of a periodic signal
struct FourierResult {
    Real dc_component = 0.0;                    ///< DC component [V or A]
    Real fundamental_freq = 0.0;                ///< Fundamental frequency [Hz]
    std::vector<FourierHarmonic> harmonics;     ///< Harmonic components (1=fundamental, 2=2nd, ...)
    Real thd = 0.0;                             ///< Total Harmonic Distortion (%)
    std::string signal;                         ///< Signal analyzed (e.g., "v(out)")
    bool success = false;                       ///< Whether analysis succeeded
};

/// Complex pole or zero
/// Represents a pole or zero in the s-plane (Laplace domain)
struct ComplexPoleZero {
    std::complex<Real> value;  ///< Complex value (σ + jω)
    Real frequency_hz = 0.0;   ///< Natural frequency [Hz] (|s| / 2π)
    Real damping_ratio = 0.0;  ///< Damping ratio ζ (for conjugate pairs)
    bool is_real = true;       ///< Whether this is a real pole/zero (not complex conjugate pair)
};

/// Pole-Zero analysis result
/// Contains poles and zeros of the transfer function H(s)
struct PoleZeroResult {
    std::vector<ComplexPoleZero> poles;   ///< Poles of H(s) (denominator roots)
    std::vector<ComplexPoleZero> zeros;   ///< Zeros of H(s) (numerator roots)
    Real dc_gain = 0.0;                   ///< DC gain H(0)
    std::string transfer_function;        ///< Description (e.g., "V(out)/V(in)")
    bool success = false;                 ///< Whether analysis succeeded
    std::string error_message;            ///< Reason an enabled analysis failed
};

/// Histogram data for Monte Carlo analysis
/// Represents binned statistical distribution of simulation results
struct HistogramData {
    std::vector<Real> bin_edges;    ///< Bin boundary values (size = num_bins + 1)
    std::vector<std::uint32_t> counts;  ///< Count in each bin (size = num_bins)
    Real bin_width = 0.0;           ///< Width of each bin (uniform binning)
    std::uint32_t num_bins = 20;    ///< Number of bins (default: 20)

    /// Calculate bin index for a given value
    int get_bin_index(Real value) const {
        if (bin_edges.empty() || value < bin_edges.front() || value > bin_edges.back()) {
            return -1;  // Out of range
        }
        // Binary search for bin
        for (size_t i = 0; i < bin_edges.size() - 1; ++i) {
            if (value >= bin_edges[i] && value < bin_edges[i + 1]) {
                return static_cast<int>(i);
            }
        }
        // Handle value equal to last edge (place in last bin)
        if (value == bin_edges.back()) {
            return static_cast<int>(bin_edges.size() - 2);
        }
        return -1;
    }
};

/// Statistical summary for Monte Carlo analysis
/// Contains key statistical measures for a distribution
struct MonteCarloStats {
    Real mean = 0.0;                ///< Mean value
    Real std_dev = 0.0;             ///< Standard deviation
    Real variance = 0.0;            ///< Variance (σ²)
    Real min = 0.0;                 ///< Minimum value
    Real max = 0.0;                 ///< Maximum value
    Real median = 0.0;              ///< Median (50th percentile)

    // Percentiles (for process capability analysis)
    Real percentile_1 = 0.0;        ///< 1st percentile
    Real percentile_5 = 0.0;        ///< 5th percentile
    Real percentile_25 = 0.0;       ///< 25th percentile (Q1)
    Real percentile_75 = 0.0;       ///< 75th percentile (Q3)
    Real percentile_95 = 0.0;       ///< 95th percentile
    Real percentile_99 = 0.0;       ///< 99th percentile

    /// The distance from the mean to the nearer specification limit in standard
    /// deviations (3 Cpk); none without a limit or without a spread
    std::optional<Real> sigma_level;
};

/// Monte Carlo analysis result
/// Contains results from multiple simulation runs with parameter variations
struct MonteCarloResult {
    std::string output_node;        ///< Output node that was analyzed (e.g., "v(out)")
    std::uint32_t num_runs = 0;     ///< Number of simulation runs completed
    std::uint32_t num_converged = 0; ///< Number of runs that converged

    // Statistical summary
    MonteCarloStats stats;          ///< Statistical measures
    HistogramData histogram;        ///< Histogram distribution

    // Yield analysis
    Real spec_min = -std::numeric_limits<Real>::infinity();  ///< Specification minimum
    Real spec_max = std::numeric_limits<Real>::infinity();   ///< Specification maximum
    std::uint32_t num_passed = 0;   ///< Number of runs meeting spec
    std::uint32_t num_failed = 0;   ///< Number of runs failing spec
    Real yield_percent = 0.0;       ///< Yield percentage (passed / converged * 100)

    // Raw data (for post-processing)
    std::vector<Real> all_values;   ///< All output values from converged runs
    std::vector<std::map<std::string, Real>> parameter_samples;  ///< Parameter values for each run

    bool success = false;           ///< Whether analysis completed successfully
};

/// The Monte Carlo analysis of a whole netlist (analysis::run_monte_carlo):
/// one column for each result that is one number, one row for each run
struct MonteCarloTable {
    std::uint32_t seed = 0;                 ///< The seed used, also when it was drawn
    std::vector<std::string> names;         ///< The columns: v(out), i(v1), <measure>
    std::vector<std::vector<Real>> values;  ///< By run and column; NaN where a run gave none
    std::vector<std::string> errors;        ///< By run: why it failed; empty if it did not
    std::vector<std::uint32_t> counts;      ///< By column: the runs that gave a value
    std::vector<MonteCarloStats> stats;     ///< By column, over those runs
    bool drew_random_numbers = false;       ///< Whether the netlist calls a random function
};

// ============================================================================
// BSIM4 Parameter Extraction
// ============================================================================

/// Single measurement point for BSIM4 parameter extraction
/// The voltages are those between the terminals, negative for the usual bias of
/// a P-channel device
struct BSIM4MeasurementPoint {
    Real vgs = 0.0;         ///< Gate-source voltage [V]
    Real vds = 0.0;         ///< Drain-source voltage [V]
    Real vbs = 0.0;         ///< Bulk-source voltage [V]
    Real ids_measured = 0.0; ///< Measured drain current [A]: from drain to source in an
                             ///< N-channel, from source to drain in a P-channel device
};

/// BSIM4 measurement dataset for parameter extraction
/// Contains I-V characteristic data points
struct BSIM4MeasurementData {
    std::vector<BSIM4MeasurementPoint> iv_data;  ///< I-V measurement points
    std::string device_name;                      ///< Device identifier
    bool is_nmos = true;                          ///< true: NMOS, false: PMOS
};

/// BSIM4 parameter extraction result
/// Contains extracted parameters and fitting quality metrics
struct BSIM4ParameterExtractionResult {
    std::map<std::string, Real> extracted_params;  ///< Extracted parameter values
    Real rms_error = 0.0;                          ///< RMS error between measured and simulated
    Real max_error = 0.0;                          ///< Maximum absolute error
    std::uint32_t num_evaluations = 0;             ///< Number of objective function evaluations
    std::uint32_t num_iterations = 0;              ///< Number of optimization iterations
    std::string message;                           ///< Status message
    bool success = false;                          ///< Whether extraction completed successfully
};

} // namespace kirimaspice

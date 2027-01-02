// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/devices/behavioral_source.hpp
#pragma once
#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/value_scaling.hpp"
#include "kirimaspice/devices/wave_history.hpp"
#include "kirimaspice/core/types.hpp"
#include "kirimaspice/util/time_functions.hpp"
#include <atomic>
#include <functional>
#include <mutex>
#include "kirimaspice/devices/device_evaluation_error.hpp"
#include <limits>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

namespace kirimaspice::devices {

/// A B expression that fails when it is evaluated during an analysis: the
/// analysis stops (the program exits with 1), as a person decided on
/// 2026-12-06, rather than taking 0 for the value
class ExpressionEvaluationError : public DeviceEvaluationError {
public:
    using DeviceEvaluationError::DeviceEvaluationError;
};

/// Behavioral Source: Arbitrary voltage or current source defined by expression
/// B{name} n+ n- V={expression}  (voltage source)
/// B{name} n+ n- I={expression}  (current source)
///
/// The other elements given by an expression are such sources too (the
/// parser's parse_behavioral_device): E, G, R, C and L.
///
/// Expressions can reference TIME, TEMPER, V(node), I(source) of a source with a
/// branch current (V, E, H and voltage-form B), the global .PARAM names, the
/// .FUNC functions and ExprTk's constants and functions (REFERENCE_MANUAL,
/// Behavioural sources), and the functions over the time, util::kTimeFunctions:
/// derivatives, integrals and delays of an expression.
/// Every stamp linearizes the expression at the present voltages and currents
/// (linearize, small_signal).
class BehavioralSource : public Device {
public:
    /// TIME and HERTZ: the time in a transient, the frequency in the small
    /// signals of AC, and 0 elsewhere
    struct Moment {
        Real time = 0.0;
        Real hertz = 0.0;
    };
    /// Where an expression is evaluated
    struct Point {
        Moment moment;
        Real temperature;      ///< of the circuit, in degrees Celsius
        const DenseVector& x;  ///< the node voltages, then the branch currents from x[num_nodes]
        std::size_t num_nodes;
        const std::vector<BranchId>& branches;  ///< of the controlling sources, in their order
        const std::vector<Real>& time_values;   ///< of the functions over the time (set_time_calls)
    };
    using ExpressionEvaluator = std::function<Real(const Point& at)>;

    /// @param controlling_nodes the nodes whose voltages the expression
    ///        reads; the stamps take its derivatives with respect to them
    /// @param controlling_sources the sources whose currents it reads, I(name),
    ///        given their branches by set_controlling_branches
    BehavioralSource(DeviceId id, const std::string& name,
                     NodeId np, NodeId nn,
                     BehavioralSourceType type,
                     const std::string& expression,
                     ExpressionEvaluator evaluator,
                     std::vector<NodeId> controlling_nodes = {},
                     std::vector<std::string> controlling_sources = {});

    /// A source whose expression reads node voltages only, given as a
    /// callable of (time, node_voltages)
    template <typename VoltageEvaluator,
              std::enable_if_t<std::is_invocable_r_v<Real, VoltageEvaluator, Real, const DenseVector&>, int> = 0>
    BehavioralSource(DeviceId id, const std::string& name,
                     NodeId np, NodeId nn,
                     BehavioralSourceType type,
                     const std::string& expression,
                     VoltageEvaluator evaluator,
                     std::vector<NodeId> controlling_nodes = {})
        : BehavioralSource(id, name, np, nn, type, expression,
                           ExpressionEvaluator([evaluator = std::move(evaluator)](const Point& at) mutable {
                               return evaluator(at.moment.time, at.x);
                           }),
                           std::move(controlling_nodes)) {}

    ~BehavioralSource() override = default;

    const std::vector<NodeId>& nodes() const override { return nodes_; }
    std::vector<CurrentPath> current_paths(Flow flow) const override {
        if (only_charge_ && flow == Flow::STEADY) return {};
        return {{nodes_[0], nodes_[1]}};
    }
    /// The source is a capacitor whose C or Q is an expression
    void set_only_charge() { only_charge_ = true; }

    // DC analysis: evaluate expression and stamp
    void stamp_dc_linear(MNASystem& mna,
                        const DenseVector& node_voltages) const override;

    void stamp_dc_nonlinear(MNASystem& mna,
                           const DenseVector& node_voltages) const override;

    // Transient analysis: evaluate expression at current time
    void stamp_transient(MNASystem& mna,
                        const DenseVector& node_voltages,
                        Real timestep,
                        IntegrationMethod method,
                        const BDFCoefficients* bdf_coef = nullptr,
                        const TR_BDF2_Coefficients* tr_bdf2_coef = nullptr) const override;

    // AC analysis: the source linearized at the operating point
    void stamp_ac(ComplexMNASystem& sys,
                  Real omega,
                  const DenseVector& dc_solution) const override;

    /// The last stamp stood beside the present iterate (linearize)
    bool limited_in_last_stamp() const override { return beside_iterate_; }

    bool is_linear() const override { return false; }  // Expression can be nonlinear

    /// Nothing where the value goes linearly with each ddt(), times anything,
    /// no ddt() stands inside another, nothing is integrated or delayed and
    /// HERTZ is not read
    std::optional<std::string> missing_in_ac_stamps(const DenseVector& x, std::size_t num_nodes) const override;
    std::vector<std::size_t> unknowns_read(std::size_t num_nodes) const override;
    bool is_dynamic() const override { return !calls_.empty(); }

    Checkpoint checkpoint() override { return checkpoint_fields(states_, delayed_); }
    void save_state() override;
    void restore_state() override;
    void reset_state() override;
    void accept_solution(const DenseVector& node_voltages) override;
    void accept_initial_point(const DenseVector& node_voltages) override;
    std::vector<WaveCorner> sent_corners() const override;
    std::optional<Real> threshold_at() const override;
    Onward goes_on() const override;
    void append_charges(const DenseVector& node_voltages, std::vector<Real>& charges) const override;

    // Accessors
    BehavioralSourceType type() const { return type_; }
    const std::string& expression() const { return expression_; }
    NodeId np() const { return nodes_[0]; }
    NodeId nn() const { return nodes_[1]; }
    BranchId branch_id() const { return branch_id_; }

    void set_branch_id(BranchId id) { branch_id_ = id; }

    /// What multiplies the expression: `multiplier`, and the factor
    /// 1 + TC1 (T - TNOM) + TC2 (T - TNOM)^2 of `coefficients` or, with
    /// `reciprocal`, one over it
    void set_scaling(Real multiplier, const ValueScaling& coefficients, bool reciprocal);
    void set_temperature(Real kelvin) override;

    /// A call of a function over the time in the expression
    struct TimeCall {
        struct Argument {
            ExpressionEvaluator evaluate;  ///< empty: not given
            std::optional<Real> constant;  ///< the value of one that is a number
        };
        util::TimeFunction function;
        util::ByTimeArgument<Argument> arguments;
    };
    /// The calls in the expression, one inside another before it.
    ///
    /// Of ddt(x) the source keeps the history of x as a capacitor that of its
    /// charge: the transient's method gives the derivative, the step control
    /// sees x, AC takes jw times the change, and an operating point 0.
    ///
    /// An integral has the same history, of itself, and x is its derivative.
    /// An operating point has its initial value, and so has every point after
    /// one at which its reset is above 0.5. AC takes the change of x over jw,
    /// or that of the initial value where the operating point holds the integral
    /// there. A folded one is folded only in the value.
    ///
    /// A delay reads x between the accepted points in a straight line, the
    /// point being solved among them, and before time 0 as it is at time 0.
    /// An operating point has x itself, and AC its change times e^(-jwt).
    void set_time_calls(std::vector<TimeCall> calls);
    /// Whether the expression has an integral or a delay, whose small signal
    /// is not that of conductances and capacitances
    bool integrates_or_delays() const;

    /// Whether the expression reads HERTZ, so that its small signal is not that
    /// of conductances and of the ddt()
    void set_reads_frequency(bool reads) { reads_frequency_ = reads; }
    bool reads_frequency() const { return reads_frequency_; }

    /// The voltage-form source of an inductor: in an operating point it is
    /// the short of 1/conductance that Inductor is there, so that inductors
    /// and voltage sources may form a loop
    void set_dc_conductance(Real conductance) { dc_resistance_ = 1.0 / conductance; }

    /// The sources named by I(name) in the expression, in its order
    const std::vector<std::string>& controlling_sources() const { return controlling_sources_; }
    /// Their branches (CircuitGraph::resolve_controlled_source_references)
    void set_controlling_branches(std::vector<BranchId> branches) {
        controlling_branches_ = std::move(branches);
    }
    /// TIME in the expression (Device::set_time), 0 outside a transient
    void set_time(std::optional<Real> time) override { current_time_ = time.value_or(0.0); }

private:
    std::vector<NodeId> nodes_;       // [np, nn]
    BehavioralSourceType type_;       // VOLTAGE or CURRENT
    std::string expression_;          // Expression string
    ExpressionEvaluator evaluator_;   // Expression evaluator function
    /// The evaluator writes the unknowns into the variables of its expression,
    /// so it runs in one thread at a time: the AC analysis stamps a device for
    /// several frequencies at once
    mutable std::mutex evaluation_;
    BranchId branch_id_;              // Branch current variable (for voltage source)
    mutable Real current_time_ = 0.0; // Current simulation time (for TIME variable)
    std::vector<NodeId> controlling_nodes_;  // Nodes the expression reads, ground left out
    std::vector<std::string> controlling_sources_;  // Sources whose currents it reads
    std::vector<BranchId> controlling_branches_;    // Their branches, once resolved

    bool reads_frequency_ = false;
    Real dc_resistance_ = 0.0;
    Real multiplier_ = 1.0;
    ValueScaling coefficients_;
    bool reciprocal_ = false;
    bool only_charge_ = false;
    Real factor_ = 1.0;  ///< multiplier_ and the coefficients at the present temperature

    std::vector<TimeCall> calls_;
    /// What a call takes from an accepted point to the next steps
    struct TimeState {
        device_utils::CapacitorHistory samples;  ///< of the x of a ddt(), of an integral
        Real reset = 0.0;                        ///< of an integral
        Onward onward = Onward::SMOOTH;          ///< of an integral
        Real delay = 0.0;
        Real longest = std::numeric_limits<Real>::infinity();  ///< delay, as it is at the start
    };
    std::vector<TimeState> states_, saved_states_;
    std::vector<WaveHistory<1>> delayed_;  ///< the x of each delay
    /// Of the last stamp; accept_solution finds the branch currents with it
    mutable std::size_t num_nodes_ = 0;

    /// The formula of the present step of a transient for each call: the
    /// derivative of a value x is g x + i_eq. Empty in an operating point.
    using Steps = std::vector<device_utils::CapacitorCompanion>;
    mutable Steps last_steps_;                ///< of the last stamp, until it is accepted
    mutable std::vector<Real> last_resets_;   ///< of the integrals at the last stamp
    mutable bool first_stage_ = false;        ///< it was TR-BDF2's, which ends between two points

    struct At {
        Moment moment;
        const DenseVector& x;
        std::size_t num_nodes;
    };
    /// The expression, or with `scaled` false an argument in it
    Real evaluate(const ExpressionEvaluator& evaluator, const At& at, const std::vector<Real>& time_values,
                  bool scaled) const;
    Real evaluate(const TimeCall::Argument& argument, const At& at, const std::vector<Real>& time_values,
                  Real otherwise) const;

    /// Every call at a point, each with the values of those before it, and the
    /// value of the expression with all of them
    struct Evaluation {
        struct Call {
            Real x = 0.0;
            Real integral = 0.0;
            Real turns = 0.0;  ///< the widths taken off by the folding
            Real reset = 0.0;
            Real delay = 0.0;
        };
        std::vector<Call> calls;
        std::vector<Real> values;  ///< of the calls
        Real value = 0.0;
    };
    /// `beside`: the evaluation at a point close by, of whose change only the
    /// value is needed; both are folded alike
    Evaluation evaluate_calls(const At& at, const Steps& steps, const Evaluation* beside = nullptr) const;
    /// The x of the k-th call, a delay, `delay` before the time of a step
    Real delayed(std::size_t k, Real time, Real x, Real delay) const;
    [[noreturn]] void refuse_delay(Real delay) const;

    /// Call `use` with the column and the scale of each unknown that the
    /// expression reads: 1 V for a voltage, 1 mA for a current
    template <typename Use>
    void for_each_unknown(std::size_t num_nodes, Use use) const;

    /// The value of the expression at the present unknowns and its derivative
    /// with respect to each controlling node's voltage and each controlling
    /// source's current (util::partial_derivative), for Newton's linearization.
    /// The stamps of an operating point and of a transient take the source
    /// from here. Where the expression has no finite value, as V(a)/V(b) with
    /// both at 0 in the first iteration, it is taken a little beside the
    /// iterate, which then is no solution yet (limited_in_last_stamp).
    struct Linearization {
        Real value = 0.0;
        std::vector<std::pair<int, Real>> derivatives;  // (MNA column, d value / d unknown)
        Real norton = 0.0;  // value - sum of derivative * unknown
    };
    Linearization linearize(Real time, const DenseVector& x, std::size_t num_nodes, const Steps& steps) const;
    /// The same derivatives for small signals of the angular frequency omega
    std::vector<std::pair<int, Complex>> small_signal(const DenseVector& x, std::size_t num_nodes, Real omega) const;
    mutable std::atomic<bool> beside_iterate_ = false;

    /// The DC and transient stamp, at the given TIME
    void stamp_at(MNASystem& mna, const DenseVector& node_voltages, Real time, const Steps& steps) const;
};

} // namespace kirimaspice::devices

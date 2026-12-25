// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/devices/behavioral_source.hpp
#pragma once
#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/value_scaling.hpp"
#include "kirimaspice/core/types.hpp"
#include <atomic>
#include <functional>
#include <mutex>
#include "kirimaspice/devices/device_evaluation_error.hpp"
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
/// Behavioural sources), and the time derivative ddt(<x>) of an expression.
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
        const std::vector<Real>& rates;         ///< the values of the ddt() (set_differentiated)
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
    /// no ddt() stands inside another and HERTZ is not read
    std::optional<std::string> missing_in_ac_stamps(const DenseVector& x, std::size_t num_nodes) const override;
    std::vector<std::size_t> unknowns_read(std::size_t num_nodes) const override;
    bool is_dynamic() const override { return !differentiated_.empty(); }

    Checkpoint checkpoint() override { return checkpoint_fields(histories_); }
    void save_state() override { saved_histories_ = histories_; }
    void restore_state() override { histories_ = saved_histories_; }
    void reset_state() override;
    void accept_solution(const DenseVector& node_voltages) override;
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

    /// What the expression takes the time derivative of, <x> of each ddt(<x>)
    /// in it, one inside another before it. The source keeps the history of
    /// each as a capacitor that of its charge: the transient's method gives
    /// the derivative, the step control sees the values, AC takes jw times
    /// the change, and an operating point 0.
    void set_differentiated(std::vector<ExpressionEvaluator> arguments);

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
    Real factor_ = 1.0;  ///< multiplier_ and the coefficients at the present temperature

    std::vector<ExpressionEvaluator> differentiated_;  ///< the arguments of the ddt()
    std::vector<device_utils::CapacitorHistory> histories_, saved_histories_;  ///< of their values
    /// Of the last stamp; accept_solution finds the branch currents with it
    mutable std::size_t num_nodes_ = 0;

    /// The values of the ddt() for those of their arguments: g x + i_eq over
    /// the step of a transient, 0 in an operating point (an empty vector)
    using Steps = std::vector<device_utils::CapacitorCompanion>;

    /// One of the functions of this source: the argument of its k-th ddt(),
    /// or after all of them its value
    Real evaluate_part(std::size_t part, Moment moment, const DenseVector& x, std::size_t num_nodes,
                       const std::vector<Real>& rates) const;
    /// The arguments of the ddt() and then the value, each with the values of
    /// those before it
    std::vector<Real> evaluate_parts(Real time, const DenseVector& x, std::size_t num_nodes, const Steps& steps) const;
    Real evaluate_expression(Real time, const DenseVector& x, std::size_t num_nodes, const Steps& steps) const;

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

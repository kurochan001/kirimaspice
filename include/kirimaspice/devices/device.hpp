// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/devices/device.hpp
#pragma once

#include <functional>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <tuple>
#include "kirimaspice/core/types.hpp"
#include "kirimaspice/core/matrix_types.hpp"
#include "kirimaspice/devices/operating_values.hpp"
#include "kirimaspice/devices/wave_corner.hpp"
#include <vector>
#include <string>
#include <cstdint>

namespace kirimaspice::devices {

/// Device base class (abstract interface)
class Device {
public:
    Device(DeviceId id, const std::string& name, DeviceType type)
        : id_(id), name_(name), type_(type) {}

    virtual ~Device() = default;

    // Identifiers
    DeviceId id() const { return id_; }
    const std::string& name() const { return name_; }
    DeviceType type() const { return type_; }

    // Connection nodes (max 4 terminals: c/b/e/s or d/g/s/b)
    virtual const std::vector<NodeId>& nodes() const = 0;

    /// DC analysis: MNA stamp (linear devices)
    /// @param mna MNA system
    /// @param node_voltages Current node voltages
    virtual void stamp_dc_linear(MNASystem& mna,
                                 const DenseVector& node_voltages) const = 0;

    /// DC analysis: Nonlinear device Newton-Raphson update
    /// @param mna Jacobian matrix and residual vector
    /// @param node_voltages Current node voltages
    virtual void stamp_dc_nonlinear(MNASystem& mna,
                                    const DenseVector& node_voltages) const = 0;

    /// Transient analysis: Companion model stamp
    /// @param mna MNA system
    /// @param node_voltages Current node voltages (t+Δt predicted)
    /// @param timestep Current timestep Δt
    /// @param method Integration method
    /// @param bdf_coef Variable-timestep BDF coefficients (nullptr = use fixed coefficients)
    /// @param tr_bdf2_coef TR-BDF2 two-stage coefficients (nullptr = not TR-BDF2 or simple mode)
    virtual void stamp_transient(MNASystem& mna,
                                 const DenseVector& node_voltages,
                                 Real timestep,
                                 IntegrationMethod method,
                                 const BDFCoefficients* bdf_coef = nullptr,
                                 const TR_BDF2_Coefficients* tr_bdf2_coef = nullptr) const = 0;

    /// AC analysis: Small-signal admittance stamp
    /// @param sys Complex MNA system (admittance matrix Y)
    /// @param omega Angular frequency [rad/s] (ω = 2πf)
    /// @param dc_solution DC operating point voltages
    /// @note Must call linearize_at(dc_solution) before this method
    virtual void stamp_ac(ComplexMNASystem& sys,
                         Real omega,
                         const DenseVector& dc_solution) const {
        // Default: no AC contribution (voltage/current sources without AC specification)
        (void)sys; (void)omega; (void)dc_solution;  // Suppress unused parameter warnings
    }

    /// Linearize device at DC operating point
    /// Computes small-signal parameters (gm, rπ, Cπ, etc.) for nonlinear devices
    /// @param dc_solution DC operating point voltages
    /// @note Linear devices (R/C/L) don't need linearization
    virtual void linearize_at(const DenseVector& dc_solution) {
        (void)dc_solution;  // Suppress unused parameter warning
    }

    /// DC analysis: Stamp gmin for numerical stability
    /// Adds small conductances (gmin) to prevent singular matrix in cut-off
    /// @param mna MNA system
    /// @param node_voltages Current node voltages
    /// @note Only needed for nonlinear devices (BJT, diode, MOSFET)
    virtual void stamp_gmin(MNASystem& mna, const DenseVector& node_voltages) const {
        (void)mna; (void)node_voltages;  // Suppress unused parameter warnings
        // Default: no gmin (linear devices don't need it)
    }

    /// True when the last nonlinear stamp limited a junction voltage, so that
    /// the stamp was not taken at the present iterate. The solvers do not
    /// accept convergence after such an iteration (as SPICE does with its
    /// non-convergence flag); see core::limit_junction_step.
    virtual bool limited_in_last_stamp() const { return false; }

    /// Turn the junction voltage limiting of a device on or off; devices
    /// without junctions ignore it (.OPTIONS VOLTAGE_LIMITING,
    /// apply_voltage_limiting_option).
    virtual void set_voltage_limiting(bool enable) { (void)enable; }

    /// Set the conductance in parallel with each semiconductor junction of a
    /// device, .OPTIONS GMIN; devices without such junctions ignore it. An
    /// analysis sets it where it sets the temperature
    /// (apply_temperature_to_devices).
    virtual void set_junction_gmin(Real gmin) { (void)gmin; }

    /// The relative tolerance of the transient that begins (.OPTIONS RELTOL).
    /// Near the voltages of its last evaluation a device may take its currents
    /// and charges from their tangent there, where the error of that is small
    /// against this tolerance; the others ignore it.
    virtual void set_transient_tolerance(Real reltol) { (void)reltol; }

    /// The time of the transient at which the next stamps are evaluated:
    /// the end of the step being solved, 0 for the operating point that
    /// starts a transient, and none outside a transient
    /// (TransientSolver::set_device_time). Devices whose equations depend on
    /// time (the waveforms of sources, the TIME of B sources, the IGBT's tail
    /// current) override it; the others ignore it.
    virtual void set_time(std::optional<Real> time) { (void)time; }

    /// Resolve any source timing arguments supplied by a transient request;
    /// seed: that of the random numbers of the netlist (SimulationConfig::seed).
    virtual void set_transient_times(Real step, Real stop, std::uint64_t seed) {
        (void)step;
        (void)stop;
        (void)seed;
    }

    /// State save/restore (for dynamic elements)
    // A session checkpoint survives any number of Newton retries and accepted
    // steps. The returned operation restores this same instance, repeatedly.
    // Devices without history need no checkpoint; source time is set by the solver.
    using Checkpoint = std::function<void()>;
    virtual Checkpoint checkpoint() { return {}; }

    virtual void save_state() {}
    virtual void restore_state() {}
    virtual void reset_state() {}  // Reset to initial state (for reused circuits)
    /// Take the state of a switch or a latch from the same element of the
    /// netlist read another time, from which a DC sweep goes on
    virtual void continue_from(const Device& /*other*/) {}
    /// Under UIC, after the initial node voltages have been accepted: take
    /// the state from the element's own IC= (the voltage of a capacitor,
    /// the current of an inductor) when it has one
    virtual void apply_initial_condition() {}
    /// Record an accepted transient time point. node_voltages has ground at
    /// element 0 and node k at element k (core::accepted_node_voltage), then
    /// the branch currents, as TransientSolver::accepted_vector builds it; the
    /// stamps' vectors instead hold node k at element k - 1.
    virtual void accept_solution(const DenseVector& /*node_voltages*/) {}

    /// Record a stage needed by a later solve in the same trial step.
    /// A model can advance its history here without acting on requests
    /// that are meaningful only at an accepted endpoint.
    virtual void accept_intermediate(const DenseVector& node_voltages) {
        accept_solution(node_voltages);
    }

    /// Record the operating point that starts a transient (not with UIC),
    /// in the same layout as accept_solution. A device whose transient
    /// state follows from its DC model takes it from there: an inductor's
    /// current is the current of its DC short. By default it is an accepted
    /// point like any other.
    virtual void accept_operating_point(const DenseVector& node_voltages) {
        accept_solution(node_voltages);
    }

    /// Under UIC, after the point at time 0 has been solved with the charges
    /// and fluxes held: its voltages, in the layout of accept_solution. An
    /// input that is not 0 there has jumped at time 0. A filter of its input
    /// goes on from that value. A line (sent_corners) goes back to rest, as it
    /// was before time 0: the solver makes the first step so short that it
    /// passes on the jump, not a slope over a whole step.
    virtual void accept_initial_point(const DenseVector& /*node_voltages*/) {}

    /// The longest time step the device's transient model allows: a
    /// transmission line reads its delayed waves from the accepted points,
    /// so a step longer than its delay TD would delay by the step instead,
    /// and SPICE limits the step to TD. The transient takes no longer step.
    virtual Real max_time_step() const { return std::numeric_limits<Real>::infinity(); }

    /// The corners of the waves that left a transmission line, or went into
    /// another delay, at the accepted point before the last one. The transient
    /// sets a time point where one arrives, as it does on a corner of a source:
    /// the wave is read between accepted points in a straight line, and a corner
    /// between two is cut. Before the first step a delay that was at rest until
    /// time 0 (accept_initial_point) has a corner too.
    virtual std::vector<WaveCorner> sent_corners() const { return {}; }

    /// Where in the solve just made the device came to a threshold from which
    /// it goes on differently after the next accepted point (goes_on), as the
    /// fraction of the way from the point where the step began. The step ends
    /// there (TransientSolver::retry_at_threshold).
    virtual std::optional<Real> threshold_at() const { return std::nullopt; }

    /// How the device goes on from the accepted point: a corner is one of the
    /// slopes of its values; in a jump the values go elsewhere at once, and the
    /// next step is made very short
    enum class Onward { SMOOTH, CORNER, JUMP };
    virtual Onward goes_on() const { return Onward::SMOOTH; }

    /// Where in the solve just made a switch passed its threshold, as the
    /// fraction of the way of its control from the point where the step began;
    /// none when it is in the state of that point. Adaptive steps end there, since
    /// a step has one state from its start to its end
    /// (TransientSolver::solve_timestep_adaptive).
    virtual std::optional<Real> switched_at() const { return std::nullopt; }

    /// Get charge/flux (for error estimation, dynamic elements only)
    virtual Real get_charge() const { return 0.0; }
    virtual Real get_flux() const { return 0.0; }

    /// The charges [C] and fluxes [Wb] at a solution (ground at index 0) that
    /// this device has just been stamped for, appended to charges in the same
    /// order at every call. The step control estimates their error, as that
    /// of the node voltages (TransientSolver::charge_error).
    virtual void append_charges(const DenseVector& /*node_voltages*/, std::vector<Real>& /*charges*/) const {}

    /// Noise analysis: Get noise sources
    /// Returns vector of noise sources contributed by this device
    /// @param dc_solution DC operating point voltages
    /// @param frequency Frequency for noise calculation [Hz]
    /// @return Vector of noise sources (thermal, shot, flicker, etc.)
    /// @note Default implementation returns empty vector (no noise)
    virtual std::vector<NoiseSource> get_noise_sources(const DenseVector& dc_solution,
                                                        Real frequency) const {
        (void)dc_solution; (void)frequency;  // Suppress unused parameter warnings
        return {};  // No noise by default
    }

    /// What the model's own equations give at the solution x (node k at element
    /// k - 1), such as the gm of a transistor, for the table that .OP prints;
    /// empty for a device that has no such values
    virtual OperatingValues operating_values(const DenseVector& /*x*/) const { return {}; }

    /// True if every RHS row written by the DC (including gmin) and transient
    /// stamps also has a matrix entry in that stamp. KCL already visits these
    /// rows. Other devices may identify RHS-only terminals below.
    virtual bool rhs_rows_covered_by_matrix() const { return false; }

    /// Possible RHS-only node rows, in circuit node numbering. Empty means
    /// the device makes no guarantee about rows outside its matrix stamp.
    virtual std::span<const NodeId> rhs_only_nodes() const { return {}; }

    /// Take the parameters at the device's temperature (kelvin). A device
    /// without a temperature model does nothing.
    virtual void set_temperature(Real kelvin) { (void)kelvin; }

    /// TEMP and DTEMP of the element line: a temperature of the device's own
    /// (kelvin), or else a difference from the circuit's
    void set_own_temperature(std::optional<Real> kelvin, Real difference) {
        own_temperature_ = kelvin;
        temperature_difference_ = difference;
    }
    /// The line of the netlist that made the device, for an error that is
    /// found later; 0 without one
    void set_netlist_line(std::size_t line) { netlist_line_ = line; }
    std::size_t netlist_line() const { return netlist_line_; }

    /// Set the temperature of the circuit (kelvin), and so the device's own
    void set_circuit_temperature(Real kelvin) {
        circuit_temperature_ = kelvin;
        set_temperature(own_temperature_.value_or(kelvin + temperature_difference_));
    }
    Real circuit_temperature() const { return circuit_temperature_; }

    /// M: the number of equal devices in parallel that this one stands for,
    /// also a fraction. R, C, L, I and the diode multiply by it themselves;
    /// for the others the netlist parser scales the parameters. The GMIN of
    /// the junctions is multiplied by solvers::apply_temperature_to_devices.
    virtual void set_parallel_copies(Real copies) { copies_ = copies; }
    Real parallel_copies() const { return copies_; }

    /// Whether the element needs its current among the unknowns, as a source
    /// has it: a resistance near 0 as a conductance would leave no digits for
    /// the others at its nodes. CircuitGraph::number_branches then gives it one,
    /// which it keeps.
    virtual bool needs_own_branch() const { return false; }
    std::optional<std::uint32_t> own_branch() const { return own_branch_; }
    void set_own_branch(std::uint32_t index) { own_branch_ = index; }

    /// What currents are asked for: those at DC, or also those that flow while
    /// voltages change, through capacitances
    enum class Flow { STEADY, CHANGING };
    /// A way of a current through the device, in either direction. One that
    /// comes back through the device on another way has that too: the same
    /// current goes from `from` to `to`, and from `back->first` to `back->second`.
    struct CurrentPath {
        NodeId from, to;
        std::optional<std::pair<NodeId, NodeId>> back = std::nullopt;
    };
    /// Between which nodes the device can carry a current, whatever the values
    /// are now. The currents that it draws from nodes joined by its paths add
    /// up to 0. From them floating_groups() finds the nodes that no path
    /// connects to ground. Not here are a node whose voltage is only read, as
    /// the control of a source, and the current of an independent source,
    /// which nothing in the circuit determines. By default a current can flow
    /// between all of nodes().
    virtual std::vector<CurrentPath> current_paths(Flow /*flow*/) const {
        std::vector<CurrentPath> paths;
        for (std::size_t k = 1; k < nodes().size(); ++k) paths.push_back({nodes()[0], nodes()[k]});
        return paths;
    }

    /// Is device linear? (R, C, L, independent sources are true). The stamps of
    /// a linear device do not depend on the solution that they are given, and
    /// the matrix entries of its transient stamp only on the step's length and
    /// method: its history and the time enter the right-hand side.
    virtual bool is_linear() const = 0;

    /// Whether a linear device has neither: its stamps are matrix entries alone
    /// that are the same at every step (R and the controlled sources)
    virtual bool is_static() const { return false; }

    /// Nothing where the AC stamps at all voltages tell the whole of a
    /// nonlinear device's equations, from which .DISTO takes their curvature;
    /// else what they would need for it. An equation that multiplies two rates
    /// of change does not show it there: the product has no slope while nothing
    /// changes. `x` holds the node voltages, then the branch currents.
    virtual std::optional<std::string> missing_in_ac_stamps(const DenseVector& /*x*/,
                                                            std::size_t /*num_nodes*/) const { return std::nullopt; }

    /// The number of currents of its small signal that have a relaxation time.
    /// Each is an unknown of .PZ.
    virtual std::uint32_t delayed_currents() const { return 0; }

    /// The places in such an x of what a nonlinear device's equations read
    /// besides the voltages of its nodes(). The AC stamp may have no entry for
    /// one of them, as for the V(a) of V(a)*ddt(V(b)), which multiplies 0.
    virtual std::vector<std::size_t> unknowns_read(std::size_t /*num_nodes*/) const { return {}; }

    /// Is device dynamic? (C, L, semiconductor junction capacitances are true)
    virtual bool is_dynamic() const = 0;

    /// Sensitivity analysis: Get parameter value
    /// @param param_name Parameter name (e.g., "resistance", "IS", "VTO")
    /// @return Parameter value, or nullopt if parameter doesn't exist
    /// @note Default implementation returns nullopt
    virtual std::optional<Real> get_parameter(const std::string& param_name) const {
        (void)param_name;  // Suppress unused parameter warning
        return std::nullopt;  // Default: no parameters exposed
    }

    /// Sensitivity analysis: Set parameter value
    /// @param param_name Parameter name
    /// @param value New parameter value
    /// @return true if parameter was set successfully, false otherwise
    /// @note Default implementation returns false
    virtual bool set_parameter(const std::string& param_name, Real value) {
        (void)param_name; (void)value;  // Suppress unused parameter warnings
        return false;  // Default: no parameters can be modified
    }

    /// Save the fields changed by a single ALTER. A device with implicit
    /// defaults must restore whether a value was specified as well.
    virtual Checkpoint parameter_checkpoint(const std::string& parameter) {
        const auto previous = get_parameter(parameter);
        if (!previous) return {};
        return [this, parameter, value = *previous] {
            if (!set_parameter(parameter, value))
                throw std::runtime_error("cannot restore ALTER parameter on " + name());
        };
    }

    /// Sensitivity analysis: Get list of perturbable parameters
    /// @return Vector of parameter names that can be perturbed
    /// @note Default implementation returns empty vector
    virtual std::vector<std::string> get_perturbable_parameters() const {
        return {};  // Default: no parameters
    }

    // ===== Internal node support for vendor bridges (optional) =====
    /// Number of additional internal nodes the device needs in MNA (rows/cols).
    /// Default: 0 (no extra nodes). Override when bridge mode uses prime/internal nodes.
    virtual std::uint32_t extra_node_count() const { return 0; }

    /// Assign base index for the device's extra nodes (0-based, after external nodes).
    /// Solver sets this before stamping; devices read it during stamp_*().
    void set_extra_node_base(std::uint32_t base) { extra_node_base_ = base; }
    std::uint32_t extra_node_base() const { return extra_node_base_; }

protected:
    /// The paths of a transistor with an insulated gate: between drain, source
    /// and bulk, and to the gate if a current reaches it
    static std::vector<CurrentPath> insulated_gate_paths(NodeId drain, NodeId gate, NodeId source,
                                                         std::optional<NodeId> bulk, bool gate_current) {
        std::vector<CurrentPath> paths{{drain, source}};
        if (bulk) paths.push_back({source, *bulk});
        if (gate_current) paths.push_back({gate, source});
        return paths;
    }

    // An unnamed ALTER value selects the primary instance parameter.
    static bool primary_parameter(std::string_view name, std::string_view full, std::string_view short_name) {
        return name.empty() || util::equals_icase(name, full) || util::equals_icase(name, short_name);
    }

    template<class... Fields>
    static Checkpoint checkpoint_fields(Fields&... fields) {
        return [target = std::tie(fields...), saved = std::make_tuple(fields...)]() mutable {
            target = saved;
        };
    }

    DeviceId id_;
    std::string name_;
    DeviceType type_;
    std::uint32_t extra_node_base_ = 0;

    /// The row, and the column, of the current of its own: those of these
    /// elements are the last, counted from the end
    template<class System>
    int own_row(const System& system) const { return static_cast<int>(system.size() - 1 - own_branch_.value()); }

private:
    std::optional<std::uint32_t> own_branch_;
    Real circuit_temperature_ = 300.15;
    std::optional<Real> own_temperature_;
    Real temperature_difference_ = 0.0;
    std::size_t netlist_line_ = 0;
    Real copies_ = 1.0;
};

} // namespace kirimaspice::devices

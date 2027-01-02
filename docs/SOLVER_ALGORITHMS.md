# How the circuit solver works

[日本語](SOLVER_ALGORITHMS.ja.md) · [Documentation guide](README.md)

Follow one voltage source, resistor and capacitor from a netlist to a matrix and then to one
point on a waveform. Adding a diode to the same circuit shows where the Jacobian and Newton
iteration enter the calculation. The netlist examples, their voltages and the step and iteration
counts were run again with kirimaspice at `60c52d5` on 2026-12-06 (macOS arm64, GCC 16.2.0) and
gave the values of the earlier run at `3854fbd` (Linux x86-64, GCC 15.2.0).
On 2026-12-26 v0.0.3 gave them again, and those of the step-halving and two-time-constant examples.
The source current at time zero follows from the circuit equations and the present `UIC` implementation.
Agreement with earlier versions for this initial current is unconfirmed.
The [cost comparison](#measure-cost-and-accuracy-on-the-same-rc-circuit)
uses the library of 2026-12-26 and the measurement tool in this revision of the guide.
`tools/solver_figures.py` draws all figures except the circuit from formulas or measured data.

## Contents

- [The path from a netlist to a waveform](#the-path-from-a-netlist-to-a-waveform)
- [Turn the circuit into three equations](#turn-the-circuit-into-three-equations)
- [Add the device stamps](#add-the-device-stamps)
- [Add a diode and solve with Newton's method](#add-a-diode-and-solve-with-newtons-method)
- [Change the integration method](#change-the-integration-method)
- [Stiffness and numerical stability](#stiffness-and-numerical-stability)
  - [Compare amplitude and phase in an ideal LC circuit](#compare-amplitude-and-phase-in-an-ideal-lc-circuit)
- [Estimate the error and decide on a step](#estimate-the-error-and-decide-on-a-step)
- [When adaptive steps save simulation time](#when-adaptive-steps-save-simulation-time)
- [Solve the same circuit in DC and AC](#solve-the-same-circuit-in-dc-and-ac)
- [Further reading](#further-reading)

## The path from a netlist to a waveform

![Five boxes in a row: netlist, parser, circuit, solver, output. Below the solver, a time loop contains a Newton loop of three steps, stamp, solve and check. A solution that has not converged returns to the stamp step. A converged one is accepted, goes to the output, and the time loop continues with the next time point.](figures/solver-flow.svg)

The program reads the netlist, builds a circuit of devices from it, and gives the circuit to
the solver of each analysis. A transient analysis repeats two loops. The outer loop advances
time. In the inner loop, Newton's method, the devices write a linear system `G x = b` for a
trial solution, the sparse solver solves it, and the result is checked. For a linear circuit
such as this RC example, the first solve usually gives the solution. A nonlinear device makes
the system depend on the trial solution, so the loop repeats until the convergence tests pass.
The operating-point solver works without advancing time. AC analysis linearizes the circuit
at the operating point and solves one linear system per frequency
([DC and AC](#solve-the-same-circuit-in-dc-and-ac)).

| Step | What it decides | Section | Code |
| --- | --- | --- | --- |
| Formulate | Which unknowns and which equations | [Three equations](#turn-the-circuit-into-three-equations) | [`circuit_graph.cpp`](../src/circuit/circuit_graph.cpp) |
| Stamp | The coefficients that each device adds | [Device stamps](#add-the-device-stamps) | [`src/devices`](../src/devices) |
| Solve | The solution of `G x = b` | [Linear solve](#solve-the-linear-system) | [`klu_solver.cpp`](../src/solvers/klu_solver.cpp) |
| Iterate | The next trial solution, and when to stop | [Newton's method](#add-a-diode-and-solve-with-newtons-method) | [Transient](../src/solvers/transient_integration.cpp) · [Operating point](../src/solvers/dc_solver.cpp) · [Shared tests](../src/solvers/convergence_checker.cpp) |
| Integrate | How a time derivative becomes coefficients | [Integration methods](#change-the-integration-method) | `stamp_transient` of each device |
| Control the step | How far the next time point is | [Step control](#estimate-the-error-and-decide-on-a-step) | [`transient_solver.cpp`](../src/solvers/transient_solver.cpp) |

[Architecture](ARCHITECTURE.md) describes the same path by class and function. The table lists
the main symbols. Individual sections define local meanings where these differ.

| Symbol | Meaning | Unit |
| --- | --- | --- |
| `x` | Unknowns: the node voltages, then the branch currents | V, A |
| `G`, `b` | Matrix and right-hand side of the linear system `G x = b` | — |
| `g` | Conductance of `R1`, `1/R` | S |
| `h` | Step length, `t_{n+1} − t_n` | s |
| `v_n`, `i_n` | Accepted voltage and current at time `t_n` | V, A |
| `G_C`, `G_eq`, `I_eq` | Conductance and current source of a companion model | S, A |
| `F(x)` | Residual: what the equations leave unbalanced at `x` | A or V per row |
| `J` | Jacobian matrix, `∂F/∂x` | — |
| `u` | Trial value of a Newton iteration | V |
| `λ`, `τ`, `z` | Eigenvalue of a mode, its decay time constant `τ = −1/Re(λ)` for `Re(λ) < 0`, and `z = hλ` | 1/s, s, — |
| `R(z)` | Factor by which one step multiplies a mode | — |
| `p` | Order of an integration method | — |
| `E` | Normalized error estimate of a trial step | — |

## Turn the circuit into three equations

```spice
RC charging from an initial voltage
V1 in 0 1
R1 in out 1k
C1 out 0 1u
.IC V(in)=1 V(out)=0
.OPTIONS METHOD=BE
.TRAN 100u 300u UIC
.END
```

`V1` holds `in` at 1 V. `R1` connects `in` to `out`, and `C1` connects `out` to ground. `UIC`
and `.IC` start the capacitor at 0 V. Save the netlist as `build/rc-algorithm.cir` and run the
following from the repository root. The raw file gives `v(in)`, `v(out)` and `i(v1)` at each
recorded time.

```sh
build/kirimaspice build/rc-algorithm.cir --raw-out build/rc-algorithm.raw
```

![RC charging circuit with the source positive terminal at in, the resistor leading to out and the capacitor connected to ground. Positive i_V enters the source.](figures/solver-rc.svg)

The arrows define positive current. During initial charging, the resistor carries current in
the direction shown and the source branch current `i_V` is negative.

Modified nodal analysis (MNA) sets ground to 0 V and treats the remaining node voltages as
unknowns. An ideal voltage source sets the voltage across its terminals. The surrounding circuit
determines its current. MNA therefore adds the branch current `i_V` as an unknown and adds one
equation imposing the source voltage. Positive `i_V` flows into the positive terminal. Writing
`g = 1/R`, Kirchhoff's current law (KCL) and the source constraint give

```text
in     g(v_in − v_out) + i_V = 0
out    g(v_out − v_in) + i_C = 0
V1     v_in = V_s
```

The first two rows sum the currents leaving a node, in amperes. The third row is a constraint in
volts. There are three unknowns, `x = [v_in, v_out, i_V]ᵀ`.

The table covers basic transient stamps. It excludes any internal nodes and auxiliary
branches a device model adds.

| Element | Unknown that it adds | Row that it adds |
| --- | --- | --- |
| `V`, `E`, `H`, and `B` in its voltage form | Its branch current | The voltage that it sets across its terminals |
| `R`, `C`, `L`, `I`, `G`, `F`, `D`, `Q`, `M`, … | None | None. Its currents go into the KCL rows of its nodes |

For example, BSIM4 with `RDSMOD=1` adds [internal nodes and the `#rd` and `#rs` branches](../src/circuit/add_semiconductors.cpp).
In a transient, a standalone inductor computes its current from terminal voltage and stored
current history, so it needs no extra branch unknown. At an operating point a conductance
of 10⁶ S (`Inductor::kDcConductance`) approximates a short circuit.
[Pole-zero analysis](#poles-and-zeros) adds the inductor current as an unknown.
[Source-current convention](spec/NETLIST_CONVENTIONS.md) ·
[Voltage-source stamp](../src/devices/voltage_source.cpp) ·
[Inductor](../src/devices/inductor.cpp)

## Add the device stamps

A stamp is the set of coefficients a device adds to the rows and columns for its terminals. For
a resistor between `p` and `q`, the current leaving `p` is `g(v_p − v_q)`. The current leaving
`q` has the opposite sign. Add `+g` at `(p,p)` and `(q,q)` and `−g` at `(p,q)` and `(q,p)`. Omit
any row or column for ground. For a current source delivering a constant `I` from `p` to `q`,
subtract `I` from the right-hand side `b` at `p` and add `I` at `q`.

To stamp `C1`, let `v_n` be its accepted voltage at time `t_n` and `h` the time interval to the
next point. Backward Euler (BE) replaces `i_C = C dv_out/dt` by `i_C ≈ (C/h)(v_out − v_n)`. For
this step the capacitor acts like a conductance `G_C = C/h` in parallel with a current source of
value `−G_C v_n`. This equivalent circuit is called its **companion model**. At `out`, `C1` adds
`G_C` to the diagonal and `+G_C v_n` to the right-hand side.

![A capacitor between nodes p and q on the left. An arrow labelled one step of length h leads to its companion model on the right: a conductance G_eq in parallel with a current source I_eq, with i = G_eq v + I_eq.](figures/solver-companion.svg)

Every integration method gives a companion of this shape. Only `G_eq` and `I_eq` differ
([table of the methods](#change-the-integration-method)).

Add the contributions with the same row name to obtain the matrix and right-hand side below.
A dash marks a position to which that device makes no contribution.

| Device | Equation row | `v_in` column | `v_out` column | `i_V` column | Right-hand side |
| --- | --- | ---: | ---: | ---: | ---: |
| `R1` | `in` | `+g` | `−g` | — | — |
| `R1` | `out` | `−g` | `+g` | — | — |
| `C1` (BE) | `out` | — | `+G_C` | — | `+G_C v_n` |
| `V1` | `in` | — | — | `+1` | — |
| `V1` | `V1` | `+1` | — | — | `+V_s` |

![The matrix G with rows in, out and V1 and columns v_in, v_out and i_V, the vector of unknowns and the right-hand side b. Each position shows which device writes there: R1 in four positions, C1 on the diagonal of out and in b, V1 in the row and the column of its branch current and in b.](figures/solver-stamps.svg)

```math
\begin{bmatrix}
g & -g & 1\\
-g & g+G_C & 0\\
1 & 0 & 0
\end{bmatrix}
\begin{bmatrix}v_{\rm in}\\v_{\rm out}\\i_V\end{bmatrix}
=
\begin{bmatrix}0\\G_C v_n\\V_s\end{bmatrix}.
```

For the first step `g = 1 mS`, `G_C = 10 mS` and `v_n = 0`. Row three gives `v_in = 1 V`, row
two gives `v_out = 1/11 V ≈ 0.0909091 V`, and row one gives `i_V ≈ −0.909091 mA`. The negative
sign means the source supplies current to the circuit. The next step uses that `1/11 V` on its
right-hand side.

With `UIC` the [solver](../src/solvers/transient_solver.cpp) applies the initial conditions, takes
very short BE steps and extrapolates back to time zero. The table rounds the
initial values. As `C1` starts charging from 0 V, the `in` row gives
`i(v1) = −(1 V − 0 V) / 1 kΩ = −1 mA`. At the steady operating point both ends of the
resistor are at 1 V, so the source current is 0 A.

<!-- solver-check: rc -->

| Time | `v(out)` from the raw file | By hand | `i(v1)` |
| ---: | ---: | --- | ---: |
| 0 | 0 V | `.IC` | −1.000000 mA |
| 100 µs | 0.0909091 V | `1/11` | −0.909091 mA |
| 200 µs | 0.173554 V | `(1 + 10/11)/11 = 21/121` | −0.826446 mA |
| 300 µs | 0.248685 V | `(1 + 210/121)/11 = 331/1331` | −0.751315 mA |

A device writes each coefficient as a (row, column, value) entry. In this RC circuit
the matrix pattern stays the same from one iteration to the next. A [behavioural source `B`](../src/devices/behavioral_source.cpp)
omits entries for zero derivatives, so the pattern can change during iteration.
Contributions at the same matrix position are summed when the entries are converted to the compressed-column
form that the KLU linear solver receives (`SparseMatrix::to_csc`).
[Resistor](../src/devices/resistor.cpp) ·
[Capacitor](../src/devices/capacitor.cpp) ·
[Sparse matrix assembly](../src/core/matrix_types.cpp)

## Add a diode and solve with Newton's method

Connect a diode from `out` (anode) to ground (cathode). For this derivation, keep the external
`C1` and the diode conduction current `i_D(v)` and omit the diode's own stored charge.
Substitute the known `v_in = V_s`. The current left unbalanced at `out` is the residual that the
solver must drive to zero.

```math
F(v)=g(v-V_s)+G_C(v-v_n)+i_D(v).
```

At iteration `k` take the tangent to the diode curve at the trial voltage `u`. Its slope is
`g_D = di_D/dv(u)`. The line `i_D(v) ≈ g_D v + I_eq` passes through `(u, i_D(u))` when
`I_eq = i_D(u) − g_D u`. The same stamp rules apply. Add `g_D` to the `out` diagonal and
subtract `I_eq` from its right-hand side. The implementation limits changes in junction voltage
([below](#limit-the-junction-voltage)) and includes the current and slope of a conductance
`GMIN` (10⁻¹² S by default) in parallel with the junction.
[Diode linearization](../src/devices/diode.cpp)

For this one row, the Newton update is `v_next = u − F(u)/(g + G_C + g_D)`. With several
unknowns, the **Jacobian matrix** `J` plays the role of the denominator. Its entry
`J[i,j] = ∂F_i/∂x_j` tells how much the residual of equation `i` changes for a small change of
unknown `j`. In the full MNA system, the derivative of the `out` residual with respect to `v_out` is
`g + G_C + g_D` and its derivative with respect to `v_in` is `−g`. In the voltage-constraint
row, `∂(v_in − V_s)/∂v_in = 1`.

![RC-diode residual curve and its tangent. The tangent crosses the horizontal axis at the next iterate, to the right of the root of the curve.](figures/solver-newton.svg)

This illustration uses `v_n = 0.500 V` and an ideal diode
`i_D(v) = I_S (exp(v/(nV_T)) − 1)` with `I_S = 1 pA` and `nV_T = 26 mV`.
The other circuit values and the step are those of the first example. The dashed tangent at
`u = 0.550 V` crosses zero at `v_next ≈ 0.52736 V`. The solid residual curve is still positive
there. Taking its tangent again moves the iterate toward the root `v* ≈ 0.51246 V`.

Newton's method solves `J(x_k) Δx = −F(x_k)` and takes `x_next = x_k + Δx`. The code stamps the
rearranged equation `J(x_k) x_next = J(x_k) x_k − F(x_k)` to solve directly for the next values.
Slopes and right-hand-side values are updated at every iteration.
[Transient Newton loop](../src/solvers/transient_integration.cpp)

A `B` source has no formula for its slope. `BehavioralSource::linearize` takes a central
difference of its expression for each voltage and current that it reads, with a step of
10⁻⁶ × max(1 V, |v|) for a voltage and 10⁻⁶ × max(1 mA, |i|) for a current. Where the
rounding of the value hides that change, it takes a wider step whose result agrees with the first.
[Behavioral source](../src/devices/behavioral_source.cpp)

### Follow the iterations

The table continues the illustration from `u = 0.550 V`. Its values are computed from the
formula above, not taken from a run of the program.

<!-- solver-check: newton -->

| Iteration `k` | Trial `u_k` | Residual `F(u_k)` | Slope `g_D(u_k)` | Change to `u_{k+1}` |
| ---: | ---: | ---: | ---: | ---: |
| 0 | 0.550000 V | 1.59 mA | 59.2 mS | 22.6 mV |
| 1 | 0.527364 V | 0.445 mA | 24.8 mS | 12.4 mV |
| 2 | 0.514923 V | 63.2 µA | 15.3 mS | 2.40 mV |
| 3 | 0.512522 V | 1.65 µA | 14.0 mS | 66.0 µV |
| 4 | 0.512456 V | 1.17 nA | 14.0 mS | 46.9 nV |
| 5 | 0.512456 V | 0.59 fA | 14.0 mS | — |

![Size of the change of v in each Newton iteration on a logarithmic scale: 22.6 mV, 12.4 mV, 2.40 mV, 66.0 microvolts and 46.9 nanovolts. A horizontal line marks the tolerance of 0.51 mV. The fourth change is the first below it.](figures/solver-newton-convergence.svg)

Far from the root the change shrinks slowly. Near the root each change is roughly proportional
to the square of the one before: 2.40 mV, then 66.0 µV, then 46.9 nV. The horizontal
line is the tolerance for a node at 0.512 V, `RELTOL × |v| + VNTOL = 0.51 mV`. The fourth change
is the first below it. Dividing the magnitude of the new residual by the previous total
slope gives an estimate of the magnitude of the next change. After the first update this gives
`0.445 mA / (11 mS + 59.2 mS) ≈ 6.34 mV`. With the diode slope updated to 24.8 mS,
the next change is about 12.4 mV.

### Limit the junction voltage

The exponential makes a tangent taken at a low voltage a poor guide. Take the operating point of
the same circuit and start at `v = 0`. The diode's slope there is almost zero, so the first
solve gives the answer of the circuit without the diode, `v = 1 V`. At 1 V the exponential
would give a current of tens of kiloamperes and a slope to match, and the following iterations
would come back down by about `nV_T` per iteration. SPICE therefore changes the voltage at which
a junction is evaluated when the proposal moves far from the previous one
(`core::limit_junction_step`).

| Proposal `v_new` after the previous `v_old` | Voltage at which the junction is evaluated |
| --- | --- |
| `v_new ≤ V_crit`, or `\|v_new − v_old\| ≤ 2 nV_T` | `v_new`, unchanged |
| Otherwise, with `v_old > 0` | `v_old + nV_T ln(1 + (v_new − v_old)/nV_T)`; `V_crit` when the logarithm has no value |
| Otherwise, with `v_old ≤ 0` | `nV_T ln(v_new / nV_T)` |

`V_crit = nV_T ln(nV_T / (√2 I_S))` is 0.6145 V for `I_S = 1 pA` and `nV_T = 26 mV`.

![Voltage at which the diode is evaluated against the voltage that Newton proposes, from 0 to 2 V. Without limiting the two are equal. From a previous voltage of 0.65 V the curve follows the proposal up to 0.702 V and then rises only logarithmically, to 0.753 V for a proposal of 2 V. From a previous voltage of 0 V it follows the proposal up to the critical voltage of 0.6145 V and is near 0.1 V beyond it.](figures/solver-junction-limit.svg)

The figure is computed from the rule for the same diode. From a previous voltage of 0.65 V, a
proposal of 2 V is evaluated at 0.753 V. From 0 V, a proposal of 1 V is evaluated at 0.095 V,
near the knee of the exponential, and the iteration climbs from there. The limit depends on the
previous iterate, so at a converged solution, where the proposal equals the previous voltage, it
changes nothing. An iteration in which a device limited a voltage is not accepted as converged.
This rule limits the diode and bipolar transistor junctions, the JFET gate junctions and the MOS bulk junctions of levels 1 and 3.
The gate of a JFET also turns its channel off, so two more of SPICE's rules limit it (`core::limit_jfet_gate_step`): a step into reverse bias
ends at `2 v_old − 1 V`, or at `−v_old − 1 V` from a forward voltage, and a step across `VTO` ends near it, as for any FET. Without them the
two transistors of a differential pair can turn off together, and the iteration goes round without end.
Level 1 and 3 MOSFETs, [BSIM3](../src/devices/mosfet_bsim3.cpp), BSIM4,
[VDMOS](../src/devices/power_mosfet.cpp) and MESFETs also limit gate and drain voltage changes.
The IGBT applies the drain rule to its collector-emitter voltage
([Architecture](ARCHITECTURE.md#dc-analysis)). `.OPTIONS VOLTAGE_LIMITING=0` turns the limits
off in every device. [Limiting rules](../include/kirimaspice/core/device_utils.hpp)

### Decide that the iteration has converged

**Both operating-point and transient solves** require all residuals at the candidate solution
to pass. No device may report limiting in either the stamps used for the solve or the stamps
evaluated at the candidate. A node row measures a current and a constraint row a voltage.

| Residual test | Passes when |
| --- | --- |
| Each node row | `\|residual\| ≤ RELTOL × largest current magnitude + ABSTOL + rounding allowance` |
| Each constraint row | `\|residual\| ≤ RELTOL × largest voltage magnitude + VNTOL + rounding allowance` |

The largest magnitude is taken over individual device contributions. The rounding allowance
is 10⁻¹² times the sum of the magnitudes of the terms in the row. In the change tests below,
the absolute tolerance `a` is `VNTOL` for a node voltage and `ABSTOL` for a branch current.

**At the operating point**, each unknown must also satisfy `|new − old| ≤ a` or
`|new − old| ≤ RELTOL × (|new| + a)`.

**In a transient**, once the common tests pass, any one of the following three conditions
ends Newton iteration for that stage. The accuracy of the time step is a separate question.

| Test | Passes when |
| --- | --- |
| Rounding | Every row's residual falls within the rounding bound below |
| Last change, from the third iteration on | Every unknown satisfies `\|new − old\| ≤ RELTOL × max(\|new\|, \|old\|) + a` |
| Estimated next correction | Every unknown satisfies `\|Δx\| ≤ 10⁻⁴ × (RELTOL × \|new\| + a)` |

In the first two iterations the last change can be small simply because the starting guess was
close. Stopping too early can let errors accumulate in the charges. If the rounding and last-change
tests have yet to establish convergence, the solver estimates the next correction from `J_old Δx = −F(x)`,
using the residual at the candidate `x` and the LU factors from the last solve.
If the candidate fails, the stamps at the candidate form the system for the next iteration.

The transient solver also treats residuals within a rounding bound as zero. This bound is
separate from the allowance in the residual test. For each row, multiply the sum of the
magnitudes of the voltage coefficients by the largest absolute node voltage, add the sum of
the magnitudes of the branch-current terms, and multiply the result by 16 times machine epsilon.
At rest the supply current may be just leakage, yet it carries the rounding of all transistors
that are on, about 10⁻¹⁵ A for eighty of them. Further iterations cannot remove this rounding.
[Tests](../tests/unit/test_transient_newton.cpp)

**Fixed steps start close.** Newton's first guess is the parabola through the last three accepted points. It is
the last point instead where the waveforms do not go on smoothly: after a jump, a corner of a source or a failed try.
There the parabola can lead to the other solution of a circuit with positive feedback
([rule](spec/FIXED_STEPS.md#1-where-the-iterations-of-a-step-start)).
Each stage of TR-BDF2 takes the value of the parabola at its own time.
On smooth waveforms most steps take one iteration.

**In a transient, BSIM3 and BSIM4 can reuse the last tangent for small changes in terminal voltage.**
When voltage limiting is inactive and the changes in V<sub>GS</sub>, V<sub>DS</sub> and
V<sub>BS</sub> from the last evaluation are each within `V_T √(2 × 10⁻⁴ × RELTOL)`
(about 12 µV at room temperature and the default `RELTOL`), the tangent there can give the currents
and charges. This range comes from the quadratic Taylor estimate `(ΔV/V_T)²/2` for the relative
error of a current that grows by a factor of e per thermal voltage V<sub>T</sub>. When several
terminals move, the change in `V_BD = V_BS − V_DS` can exceed that range, so the estimate does
not guarantee an error bound for the whole device.
An emission coefficient below 1 (BSIM3 `NJ` or BSIM4 `NJS`, `NJD` and reverse tunnelling
coefficients such as `NJTS`) shortens the range by that factor.
BSIM4 also checks the internal terminals added by `RGATEMOD=3` and `RBODYMOD=1`.
Operating-point and DC sweep analyses skip this reuse. BSIM4 also skips it when
`TRNQSMOD=1` or `uses_terminal_charges()` is false.
[Reach](../include/kirimaspice/core/tangent_reach.hpp) ·
[BSIM3 tests](../tests/unit/test_bsim3_tangent.cpp) · [BSIM4 tests](../tests/unit/test_bsim4_tangent.cpp)

| Option | Default | Meaning |
| --- | ---: | --- |
| `RELTOL` | 10⁻³ | Relative tolerance of the change and of the residual, and with it how far a BSIM3 or BSIM4 tangent reaches |
| `VNTOL` | 1 µV | Absolute tolerance of a voltage |
| `ABSTOL` | 1 pA | Absolute tolerance of a current |
| `ITL1` | 100 | Most iterations of an operating point |
| `ITL4` | 20 | Most iterations of one transient solve |

[Convergence checks](../src/solvers/convergence_checker.cpp) ·
[Diode operating-point KCL test](../tests/unit/test_dc_convergence_kcl.cpp)

### Solve the linear system

Each iteration ends in a sparse linear solve. The numerical LU factors are lower and upper
triangular, so the solve itself is a forward and a backward substitution.

| Step | When | KLU function called |
| --- | --- | --- |
| Convert the entries to compressed columns | First matrix, or after a change in the order of the entries | — (`SparseMatrix::to_csc`) |
| Add the values up in the compressed columns | Every iteration | — |
| Analyze the sparse structure | First factorization, or after a change in dimension or sparsity pattern | `klu_analyze` |
| Choose the pivots and factor the matrix | First use, a change in structure, or a solution that does not hold | `klu_factor` |
| Factor it with the pivots of the last matrix | After a change in values only | `klu_refactor` |
| Substitute forward and backward | Every iteration | `klu_solve` |

KLU can keep the symbolic analysis across Newton iterations, time steps and the two stages
of TR-BDF2. The solver checks the dimension, the column pointers and the row indices.
If all entries in the compressed columns also match, KLU reuses the numerical LU
factors and solves with the new right-hand side. An entry that sums to zero still
occupies its structural position.

Choosing the pivots takes much of the time of a factorization, and the pivots of one iteration mostly
suit the next. After a change in values, KLU therefore factors with the old ones. They can be bad for
the new values, for example when a switch opens. When the solver reuses the previous pivots,
it checks the solution against the equations. With $A$ the matrix, each row must satisfy
$|b_i - \sum_j a_{ij} x_j| \le 10^{-12}\,(|b_i| + \sum_j |a_{ij}| \, \max_j |x_j|)$.
If one does not, or if a pivot is zero, KLU chooses the pivots for the current values and the solver
solves again. If that factorization finds the matrix singular, the error message names the unknown of
the failing column, as `V(node)` or `I(source)`.
[KLU interface](../src/solvers/klu_solver.cpp)

### Try the diode

Try the diode in the example by inserting these two lines before `.END` and extending the
`.TRAN` stop time from `300u` to `2m`.

```spice
D1 out 0 Ddemo
.MODEL Ddemo D(IS=1p N=1 CJO=0 TT=0)
```

At 2 ms, `v(out)` is `0.8513564 V` for the original RC circuit and `0.5171735 V` with the diode.
As the voltage rises, the diode carries part of the current supplied by the resistor. In a
multi-terminal device with nonlinear charge, a BE terminal current `(Q_i(x) − Q_i(x_n))/h`
contributes `(∂Q_i/∂v_j)/h` to Jacobian entry `(i,j)`. Charge that depends on another terminal's
voltage produces an off-diagonal coefficient.
[BSIM4 terminal-charge and derivative tests](../tests/unit/test_bsim4_transient.cpp)

## Change the integration method

Choosing an approximation to the time derivative of charge or flux changes the matrix
coefficients and the history terms on the right-hand side. The connections, and hence the `out`
equation used in this circuit, stay the same.

Here `METHOD` changes the formulas for `G_eq` and `I_eq` of `C1`. The conductance of
`R1` stays at $1/R$. In a semiconductor, distinguish conduction current from
the current due to changing charge. To apply a formula below to the latter,
the model must keep the required history and use the coefficients for that
step. The [device table](TRANSIENT_ANALYSIS.md#device-model-limits) lists
which terms follow the selection.

- **Backward Euler (first order)** uses the endpoint current in `C(v_next − v_n) = h i_next`.
  The **trapezoidal rule (second order)** averages the currents at the two endpoints, giving
  `C(v_next − v_n) = h(i_n + i_next)/2`. Solving for current gives
  `i_next = (2C/h)(v_next − v_n) − i_n`. Its diagonal conductance is twice the BE value, and the
  previous current also enters the right-hand side.
- **The backward differentiation formulas (Gear, BDF2 and BDF3)** take the endpoint slope of a
  polynomial interpolating the new and past voltages. For constant steps BDF2 gives
  `i_next = (C/h)(3v_next/2 − 2v_n + v_{n−1}/2)`. BDF3 goes back one more point. When step
  lengths vary, the solver recalculates the coefficients using the previous step lengths.
- **NDF2 (second order)** uses the same three past voltages as BDF3. It adds a
  correction to BDF2, described [below](#compare-amplitude-and-phase-in-an-ideal-lc-circuit).
- **TR-BDF2 (second order)** first takes a trapezoidal stage to `t_n + γh`, with `γ = 2 − √2`. A
  BDF2 stage uses the intermediate and starting values to reach `t_n + h`. Each stage evaluates
  sources at its own time and runs its own Newton iteration.

![Time axis with the points t_n-2, t_n-1, t_n, t_n + gamma h and t_n+1, and one row per formula. Backward Euler uses the voltage at t_n. The trapezoidal rule uses the voltage and the current at t_n. BDF2 uses the voltages at t_n-1 and t_n. BDF3 and NDF2 also use the voltage at t_n-2. The first stage of TR-BDF2 solves the intermediate point from the voltage and current at t_n, and its second stage solves t_n+1 from t_n and the intermediate point.](figures/solver-stencils.svg)

For a capacitor at a constant step, each formula gives the companion `i_next = G_eq v_next + I_eq`.
The fourth column is the value for the example, where `C/h = 10 mS`.

<!-- solver-check: companion -->

| `METHOD` | Order | `G_eq` | In the example | `I_eq`, from stored values | Start of a fixed-step run |
| --- | ---: | --- | ---: | --- | --- |
| `BE` | 1 | `C/h` | 10 mS | `−(C/h) v_n` | BE throughout |
| `TRAP` (default) | 2 | `2C/h` | 20 mS | `−(2C/h) v_n − i_n` | First step BE |
| `GEAR2` (BDF2) | 2 | `3C/(2h)` | 15 mS | `−(C/h)(2v_n − v_{n−1}/2)` | First two steps BE |
| `GEAR3` (BDF3) | 3 | `11C/(6h)` | 18.3 mS | `−(C/h)(3v_n − 3v_{n−1}/2 + v_{n−2}/3)` | First step BE, next two BDF2 |
| `NDF2` | 2 | `5C/(3h)` | 16.7 mS | `−(C/h)(5v_n/2 − v_{n−1} + v_{n−2}/6)` | First step BE, next two BDF2 |
| `TR_BDF2`, stage 1 | 2 | `2C/(γh)` | 34.1 mS | `−(2C/(γh)) v_n − i_n` | First step BE |
| `TR_BDF2`, stage 2 | | `(2−γ)C/((1−γ)h)` | 34.1 mS | `−(C/h)(v_γ − (1−γ)² v_n)/(γ(1−γ))` | |

With `γ = 2 − √2` the two stages of TR-BDF2 have the same conductance, `(2 + √2) C/h`. Here
`v_γ` is the voltage that the first stage found at `t_n + γh`.

The CLI defaults to the trapezoidal rule with one BE startup step to establish history. The
example requests BE on every step. A source breakpoint repeats the startup sequence,
except that TR-BDF2 takes a [two-stage restart](TRANSIENT_ANALYSIS.md#where-tr-bdf2-helps).
[Integration methods and startup](TRANSIENT_ANALYSIS.md#integration-methods) ·
[TR-BDF2 stage-time tests](../tests/unit/test_tr_bdf2_accuracy.cpp)

### Where the BDF coefficients come from

A backward differentiation formula of order `k` passes a polynomial of degree `k` through the
new value and `k` accepted ones, at `t_{n+1}, t_n, …, t_{n+1−k}`, and takes its slope at
`t_{n+1}` as the derivative there. With `h = t_{n+1} − t_n` the result has the form

```math
h\,y'(t_{n+1}) \approx \alpha_0 y_{n+1} + \alpha_1 y_n + \dots + \alpha_k y_{n+1-k},
```

so a capacitor gives `i_next = (C/h)(α₀ v_next + α₁ v_n + …)`: `G_eq = α₀ C/h`, and the other
terms make up `I_eq`. Each `α_i` is `h` times the slope at `t_{n+1}` of the Lagrange basis
polynomial that is 1 at `t_{n+1−i}` and 0 at the other points. Writing `τ_j = t_{n+1−j}`, so
that `τ_0 = t_{n+1}`,

```math
\alpha_0 = h\sum_{j=1}^{k}\frac{1}{\tau_0-\tau_j},\qquad
\alpha_i = h\,\frac{\prod_{j\ne 0,i}(\tau_0-\tau_j)}{\prod_{j\ne i}(\tau_i-\tau_j)}
\quad (i = 1,\dots,k).
```

Two checks follow from the construction. The coefficients add up to zero, as a constant has no
slope, and the formula is exact for every polynomial of degree up to `k`. With equal steps it
gives the coefficients of the table above: `1, −1` for BE, `3/2, −2, 1/2` for BDF2 and
`11/6, −3, 3/2, −1/3` for BDF3. The inductor takes the same coefficients, with its current in
place of the voltage and `L` in place of `C`, and the solver turns the result into a Norton
companion (`device_utils::inductor_companion`).

The coefficients depend only on the ratios of the step lengths. In the RC example, suppose each
method has completed its starting procedure before it takes two steps of 100 µs and then
halves the step to 50 µs. Relative to `t_n`, the new point and the three previous
points are at 50, 0, −100 and −200 µs. NDF2 averages the BDF2 and BDF3 coefficients at these
same times, taking `α₃ = 0` for BDF2.

<!-- solver-check: weights -->

| Method | Steps | `α₀` | `α₁` | `α₂` | `α₃` |
| --- | --- | ---: | ---: | ---: | ---: |
| `GEAR2` | Equal | 3/2 | −2 | 1/2 | 0 |
| `GEAR3` | Equal | 11/6 | −3 | 3/2 | −1/3 |
| `NDF2` | Equal | 5/3 | −5/2 | 1 | −1/6 |
| `GEAR2` | Halved | 4/3 | −3/2 | 1/6 | 0 |
| `GEAR3` | Halved | 23/15 | −15/8 | 5/12 | −3/40 |
| `NDF2` | Halved | 43/30 | −27/16 | 7/24 | −3/80 |

At the shorter step `C/h = 20 mS`, so `G_eq` is 26.7 mS for BDF2, 30.7 mS for BDF3 and
28.7 mS for NDF2. Equal-step
coefficients kept after the change would not even follow a ramp: for `y = t` the equal-step BDF2 coefficients give
`h y′ = 3/2·50 − 2·0 + 1/2·(−100) = 25` µs where it is 50 µs, half the slope. The solver
therefore computes BDF2 from the ratio of the new step to the previous one, in the closed form
of the [transient guide](TRANSIENT_ANALYSIS.md#equations-and-companion-models), and BDF3 from
the new step and the two before it with the formula above
(`TransientSolver::compute_bdf2_coefficients` and `compute_bdf3_coefficients`).
`TransientSolver::get_bdf_coefficients` combines the two for NDF2.

### Check the order by halving the step

Run the RC example to 1 ms, one time constant, with a step that divides it into 5 to 320 parts,
and compare `v(out)` there with the exact `1 − e⁻¹ = 0.632121 V`. Each column changes only
`.OPTIONS METHOD`.

<!-- solver-check: order -->

| Step | `BE` | `TRAP` | `GEAR2` | `GEAR3` | `NDF2` | `TR_BDF2` |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 200 µs | 34.0 mV | 5.56 mV | 15.2 mV | 8.43 mV | 8.00 mV | 6.07 mV |
| 100 µs | 17.7 mV | 1.45 mV | 3.54 mV | 2.38 mV | 2.02 mV | 1.59 mV |
| 50 µs | 9.01 mV | 0.372 mV | 0.859 mV | 0.627 mV | 0.512 mV | 0.410 mV |
| 25 µs | 4.55 mV | 94.4 µV | 212 µV | 160 µV | 129 µV | 104 µV |
| 12.5 µs | 2.29 mV | 23.8 µV | 52.9 µV | 40.5 µV | 32.3 µV | 26.2 µV |
| 6.25 µs | 1.15 mV | 5.97 µV | 13.2 µV | 10.2 µV | 8.10 µV | 6.58 µV |
| 3.125 µs | 0.574 mV | 1.49 µV | 3.30 µV | 2.55 µV | 2.03 µV | 1.65 µV |
| Ratio of the last two rows | 2.00 | 3.99 | 4.00 | 3.99 | 4.00 | 3.99 |

![Above, the log-log slopes of error at 1 ms are 1 for BE and 2 for TRAP and GEAR2. Below, NDF2 has about 1.36 times the TRAP error at fine steps, less than either Gear method.](figures/solver-order.svg)

In the upper panel, halving the step roughly halves the BE error and quarters the TRAP
and GEAR2 errors. For NDF2 the last two errors also give a ratio of 4.00 before rounding
the voltages. The lower panel divides each error by the TRAP error at the same step to
separate the curves. At 3.125 µs the NDF2 error is 1.36 times the TRAP error and about 62 %
of the GEAR2 error.
`GEAR3` also quarters its error: with the BE and BDF2 steps of its startup, a fixed-step run is
second-order as a whole.

## Stiffness and numerical stability

A transient MNA model is a **differential-algebraic equation (DAE)**. It combines the time
evolution of charge and flux with KCL and the constraints imposed by voltage sources.
Diode currents and terminal charges that depend nonlinearly on voltage make these equations
nonlinear. **Stiffness** concerns time scales. Once a fast transient has decayed, a step can
be small enough for accuracy in the slow waveform of interest while still being too large for
a particular integration method to remain stable. Even a linear RC circuit can exhibit this.

Linearization at an operating point gives `C δx′ + G δx = 0` for an unforced perturbation.
Here `C` collects storage derivatives and `G` is the Jacobian of the static device terms.
A voltage constraint has no time derivative. A finite eigenvalue `λ` corresponds to a mode
`u` satisfying `(G + λC)u = 0`. Represent one decaying mode by `y′ = λy` with `Re(λ) < 0`,
and let `z = hλ`. For `λ = σ + jω` the amplitude is proportional to `exp(σt)`, so the decay
time constant is `τ = −1/σ` for `σ < 0`. An ideal LC circuit has `σ = 0` and no decay.
For an RC discharge, `λ = −1/(RC)` is real and `τ = −1/λ = RC`. The exact solution is multiplied
by `exp(z)` per step. A one-step method with amplification factor `R(z)` is **A-stable** if
`|R(z)| ≤ 1` throughout the left half of the complex plane.
For comparison, forward Euler gives `R(z) = 1 + z`. For real
negative `λ` its amplitude grows if `h > 2/|λ|`. Stability can therefore limit the step even
when the slow waveform would allow a larger one.

- **Backward Euler** has `R(z) = 1/(1−z)`. It is A-stable, and `R(z) → 0` as `|z| → ∞` in
  the left half-plane. This combination is called **L-stability**. Very fast decaying modes
  are strongly damped.
- **Trapezoidal integration** has `R(z) = (1+z/2)/(1−z/2)` and is also A-stable.
  Its factor changes sign for real `z < −2` and tends to `−1` as `z → −∞`. The amplitude
  stays bounded, but a physically extinguished signal can alternate in sign for many steps.
- **TR-BDF2** is L-stable with the `γ = 2 − √2` used here. It damps fast components at long
  steps and is second-order accurate for smooth solutions. [TR-BDF2 stability analysis](https://arxiv.org/abs/1510.04303)
- **Gear methods** use several past values, so stability is determined by all the roots of
  the recurrence. At a constant step **BDF2 is A-stable**. **BDF3 is A(α)-stable**. Its
  stability region includes a sector about the negative real axis with a half-angle of about
  86°. A weakly damped oscillation near the imaginary axis can fall outside the stable region
  at some step sizes. These results concern constant-step formulas. Startup and changes in
  step length also affect a computed waveform. [BDF stability regions](https://sundials.readthedocs.io/en/v6.3.0/cvode/Mathematics_link.html#bdf-stability-limit-detection) · [BDF stability angles](https://arxiv.org/abs/1901.08347)
- **NDF2** is also A-stable at constant steps. Setting $\xi=e^{i\theta}$ in the equation
  below gives $\operatorname{Re} z=\tfrac{2}{3}(1-\cos\theta)^3\ge 0$ on the boundary.
  All three roots approach zero as $z\to-\infty$ on the real axis, so they remain inside
  the unit circle throughout the open left half-plane.

| Method | Factor for one mode | As `z → −∞` | A-stable | Damps a very fast mode |
| --- | --- | --- | --- | --- |
| Forward Euler (not offered; for contrast) | `1 + z` | Grows without bound | No | No |
| `BE` | `1/(1 − z)` | 0 | Yes | Yes (L-stable) |
| `TRAP` | `(1 + z/2)/(1 − z/2)` | −1 | Yes | No |
| `TR_BDF2`, `γ = 2 − √2` | `(1 + (√2 − 1)z)/(1 − (1 − 1/√2)z)²` | 0 | Yes | Yes (L-stable) |
| `GEAR2` (BDF2) | Roots `ξ` of `(3/2 − z)ξ² − 2ξ + 1/2 = 0` | 0 | Yes | Yes |
| `GEAR3` (BDF3) | Roots `ξ` of `(11/6 − z)ξ³ − 3ξ² + 3ξ/2 − 1/3 = 0` | 0 | No: A(α), α ≈ 86.03° | Yes |
| `NDF2` | Roots `ξ` of `(10 − 6z)ξ³ − 15ξ² + 6ξ − 1 = 0` | 0 | Yes | Yes |

![Eight panels of the complex plane of z, with the stable region shaded. Forward Euler is stable only inside a disc of radius 1 centred at minus 1. Backward Euler is stable outside a disc of radius 1 centred at plus 1. The trapezoidal rule is stable in the left half-plane. TR-BDF2, BDF2 and NDF2 are stable outside a closed region in the right half-plane. An enlarged panel shows the boundary of BDF3 crossing into the left half-plane by 0.083.](figures/solver-stability-regions.svg)

Each panel shades the values of `z = hλ` for which no mode grows, computed from the factors and
recurrences in the table. A decaying mode lies in the left half of a panel. Forward Euler is
stable only in a small disc, so a fast mode forces a short step. The implicit methods are
stable in the whole left half-plane, with one exception: the boundary of BDF3 crosses the
imaginary axis into the left half-plane, by at most 0.083 near `Im z = ±1.30`, and returns to
the axis at `Im z = ±1.94`. The unstable region of TR-BDF2 reaches `Re z = 11.7` and
`Im z = ±6.8`; that of the trapezoidal rule is the whole right half-plane.

The sector of a BDF narrows as its order rises. The boundaries of their stability regions give a
half-angle of about 73.35° for BDF4, 51.84° for BDF5 and 17.84° for BDF6. From order 7 on, a BDF
is not stable even as `h` tends to zero, so it cannot be used, and no linear multistep method of
order above 2 is A-stable. The formulas of kirimaspice stop at BDF3, and its adaptive order
control chooses among orders 1 to 3
([adaptive stepping](TRANSIENT_ANALYSIS.md#adaptive-stepping-in-the-library)).
[Exact BDF stability angles](https://arxiv.org/abs/1901.08347) ·
[Zero-stability and A-stability of BDF](https://en.wikipedia.org/wiki/Backward_differentiation_formula)

![Above, the signed factor tends to minus one for TRAP and zero for BE and TR-BDF2 as the step grows. Below, the largest root modulus tends to zero for GEAR2, GEAR3 and NDF2.](figures/solver-damping.svg)

The horizontal axis is the ratio of step length to time constant, `h/τ`, on a logarithmic
scale. The upper panel shows the signed factor multiplying the voltage deviation in one step.
The dotted curve gives the exact decay. Beyond the open circle at `h/τ = 2` the trapezoidal
factor reverses sign and retains more amplitude as the ratio grows. BE and TR-BDF2 damp
the fast component in that limit. The TR-BDF2 factor is negative for `h/τ > 2.41` and is
lowest, −0.207, at `h/τ = 8.24`.

The lower panel shows the largest root modulus $\rho=\max_j |\xi_j|$ at constant steps.
GEAR2, GEAR3 and NDF2 use several past values, so the ratio of successive voltages can
vary. The value of $\rho$ gives the amplitude factor per step for the slowest decaying root.

### Try two time constants

In the original RC netlist, replace the `.IC` line with the three lines below. The `out`
node charges with a 1 ms time constant. The `fast` node discharges from 1 V with a 1 µs
time constant. These modes are independent, so each has an exact solution for comparison.

```spice
Rfast fast 0 1k
Cfast fast 0 1n
.IC V(in)=1 V(out)=0 V(fast)=1
```

Keep the 100 µs step and vary `METHOD`. These are measured voltages at 200 µs. All six
runs take their first step with BE. At step two `GEAR2` still uses BE, while `GEAR3` and
`NDF2` use BDF2.

<!-- solver-check: modes -->

| Solution or `METHOD` | `v(fast)` (fast decay) | `v(out)` (slow charge) |
| --- | ---: | ---: |
| Exact | 1.38 × 10⁻⁸⁷ V | 0.181269 V |
| `BE` | +0.0980 mV | 0.173554 V |
| `TRAP` | −9.5127 mV | 0.177489 V |
| `TR_BDF2` | −0.4362 mV | 0.177454 V |
| `GEAR2` | +0.0980 mV | 0.173554 V |
| `GEAR3` | −4.7310 mV | 0.176136 V |
| `NDF2` | −4.7310 mV | 0.176136 V |

For the fast mode `z = −100`. The first BE step leaves about 9.901 mV. A trapezoidal step
multiplies that by `−49/51`, producing a negative voltage in a passive RC discharge whose
exact voltage is always positive. On the slow node trapezoidal and TR-BDF2 differ by only
about 35 µV, while the fast node shows how differently they damp.

![Above, TRAP alternates in sign and retains −6.9 mV at 1 ms. Below, the multistep methods from 300 µs on a microvolt scale. At 400 µs GEAR3 gives +97.91 µV and NDF2 gives +59.27 µV.](figures/solver-ringing.svg)

Extend the stop time to `1m` to obtain the figure. The exact voltage is zero on this scale.
For the one-step methods in the upper panel, the ratio of successive `v(fast)` values after
startup equals the factor of the method.

<!-- solver-check: single -->

| `METHOD` | Measured ratio of successive `v(fast)` | `R(−100)` from the formula | `v(fast)` at 1 ms |
| --- | ---: | ---: | ---: |
| `BE` | 0.009901 | `1/101` = 0.009901 | 9.05 × 10⁻²¹ V |
| `TRAP` | −0.960784 | `−49/51` = −0.960784 | −6.9074 mV |
| `TR_BDF2` | −0.044059 | −0.044059 | −6.19 × 10⁻¹⁵ V |

The lower panel uses microvolts and starts at step three. `GEAR3` and `NDF2` share the
same startup and first use different formulas at step four (400 µs). NDF2 then leaves
about 39 µV less voltage than GEAR3.

<!-- solver-check: multi -->

| `METHOD` | Computed $\rho(-100)$ | `v(fast)` at 400 µs | `v(fast)` at 1 ms |
| --- | ---: | ---: | ---: |
| `GEAR2` | 0.070186 | −1.41 µV | 3.91 × 10⁻¹³ V |
| `GEAR3` | 0.162558 | +97.91 µV | 8.07 × 10⁻¹⁰ V |
| `NDF2` | 0.129923 | +59.27 µV | 9.46 × 10⁻¹¹ V |

To measure the fast transient itself, reduce the step until its time scale is resolved and
compare waveforms. Stability concerns amplification of decaying modes, Newton convergence
concerns the equations at a given time, and the LTE estimate below concerns the accuracy of one
step.

### Compare amplitude and phase in an ideal LC circuit

An LC circuit with no resistance keeps its amplitude and returns to its starting
phase after 100 cycles. Measure **amplitude retention** and **phase error** separately.
The table evaluates the formulas alone. It excludes the BE startup and Newton
iterations of a kirimaspice run.

<!-- solver-check: lc -->

| Formula | Amplitude at 100 steps/cycle | Phase error | Amplitude at 200 steps/cycle | Phase error |
| --- | ---: | ---: | ---: | ---: |
| BE | 2.7813 × 10⁻⁷% | −47.26° | 0.0052% | −11.84° |
| TRAP | 100.0000% | −11.84° | 100.0000% | −2.96° |
| GEAR2 | 96.2159% | −47.12° | 99.5154% | −11.83° |
| GEAR3 | 103.9596% | −0.17° | 100.4878% | −0.01° |
| TR_BDF2 | 99.9427% | −5.75° | 99.9928% | −1.44° |
| NDF2 | 99.9950% | −23.69° | 99.9998% | −5.92° |

![Ideal LC after 100 cycles. GEAR3 amplifies with little phase error. NDF2 nearly preserves amplitude but lags in phase.](figures/solver-lc.svg)

The left panel zooms in on 95–105% amplitude retention, with BE labelled
numerically outside that range. The right panel shows phase error.
Negative phase errors indicate lag. At 100 steps per cycle the trapezoidal rule
preserves amplitude but lags by 11.84°. TR-BDF2 loses about 0.057% of the amplitude
and lags by 5.75°. BDF3 gets the phase close yet adds about 4% to the amplitude.
Checking only the zero-crossing times would miss this growth.

**Select NDF2 with `.OPTIONS METHOD=ndf2`.**
We use the second-order numerical differentiation formula (NDF) with $\kappa=-1/9$
from [Shampine and Reichelt, section 2.1 and Table 1](https://www.mathworks.com/help/pdf_doc/otherdocs/ode_suite.pdf).
For a constant step $h$ it gives

$$
y'_{n+1} \approx \frac{10y_{n+1}-15y_n+6y_{n-1}-y_{n-2}}{6h}.
$$

This adds the third backward difference divided by $6h$ to the BDF2 derivative.
NDF2 is A-stable at constant step size and uses three past values and one implicit stage.
**The leading coefficient that halves relative to BDF2 is that of the residual.**
For a smooth ODE $y'=f(t,y)$, start one step from exact, equally spaced history.
Let $R$ be the residual after substituting the exact solution and $\delta$ the
computed endpoint minus the exact one.

$$
R=\sum_j \alpha_j y(t_{n+1-j})-h y'(t_{n+1}),\qquad
\delta=y_{n+1}-y(t_{n+1}).
$$

Taylor expansion gives the following coefficients of $h^3 y^{(3)}(t_{n+1})$.
For a bounded Jacobian of $f$, the leading term in $\delta$ comes from $-R/\alpha_0$.

<!-- solver-check: local_error -->

| Formula | Endpoint weight $\alpha_0$ | Residual $R$ | One-step solution error $\delta$ |
| --- | ---: | ---: | ---: |
| BDF2 | $3/2$ | $-1/3$ | $2/9$ |
| NDF2 | $5/3$ | $-1/6$ | $1/10$ |

The solution error coefficients therefore have ratio $(1/10)/(2/9)=9/20$.
This ratio does not predict the total waveform error or run time of a circuit.

For unequal steps kirimaspice uses the following extension. Let $D_2$ and $D_3$
be the derivatives of the quadratic and cubic interpolants at the new endpoint
using the actual accepted times. Use $(D_2+D_3)/2$. Both differentiate a
quadratic exactly, and for equal steps their average gives the formula above.
The constant-step stability result does not establish stability for arbitrary
step ratios: steps that keep growing by more than 1.9 make NDF2 unstable. The solver
[changes the formula before that](TRANSIENT_ANALYSIS.md#integration-methods). The [regression tests](../tests/unit/test_transient_methods.cpp)
check the derivative by divided differences on the accepted grid.

[TR-BDF2 was developed as a one-step method for circuit and semiconductor device simulation](https://doi.org/10.1016/0168-9274(95)00115-8).
It computes a fresh intermediate point each step. At 100 steps per cycle in this
example, NDF2 retains more amplitude and TR-BDF2 has less phase lag.
See [Choose a method from the waveform](TRANSIENT_ANALYSIS.md#choose-a-method-from-the-waveform).

<details>
<summary>Reproduce the table with the Python 3 standard library</summary>

Represent an LC oscillation by a complex number $u$ with $u'=i\omega u$ and $u(0)=1$.
For $N$ equal steps per cycle, $z=i\omega h=2\pi i/N$. Start the history with the exact
solution. After 100 cycles, report the magnitude as a percentage and the argument
in degrees. The phase drift stays below half a cycle in these examples.

```python
from cmath import exp, phase
from math import degrees, pi, sqrt

for n in (100, 200):
    z = 2j * pi / n
    gain = (1 + (sqrt(2) - 1)*z) / (1 - (1 - 1/sqrt(2))*z)**2
    formulas = {
        "BE":      lambda a, b, c: a / (1 - z),
        "TRAP":    lambda a, b, c: a * (1 + z/2) / (1 - z/2),
        "GEAR2":   lambda a, b, c: (4*a - b) / (3 - 2*z),
        "GEAR3":   lambda a, b, c: (18*a - 9*b + 2*c) / (11 - 6*z),
        "TR_BDF2": lambda a, b, c: gain * a,
        "NDF2":    lambda a, b, c: (15*a - 6*b + c) / (10 - 6*z),
    }
    for name, advance in formulas.items():
        a, b, c = 1, exp(-z), exp(-2*z)
        for _ in range(100 * n):
            a, b, c = advance(a, b, c), a, b
        print(n, name, 100 * abs(a), degrees(phase(a)))
```

</details>

## Estimate the error and decide on a step

The exact RC response is `v(t) = V_s (1 − exp(−t/(RC)))`. At 100 µs the exact voltage is
`0.0951626 V`. The BE result above is about 4.25 mV away. Change only the `.TRAN` step to `50u`.
Two steps reach the same 100 µs at `0.0929705 V`, an error of about 2.19 mV. Repeating a run at
finer steps is a way to check waveform accuracy with the fixed-step CLI. Fixed stepping also
clips steps at breakpoints and can retry with BE and halve the step after Newton failure.
[Fixed-step control](TRANSIENT_ANALYSIS.md#one-fixed-step-and-convergence)

Local truncation error (LTE) is the error in the solution introduced by one integration step
started with exact values and history. For a smooth solution and a method of order `p`, this
error is typically `O(h^(p+1))`. With sufficiently accurate starting values and stable
integration over a fixed time interval the accumulated error is `O(h^p)`. The startup error
of GEAR3 in the [table of halved steps](#check-the-order-by-halving-the-step) limits the
observed order to two.

When the exact solution is unknown, two estimates at the same time give an indication of whether
the step is too large. In the C++ library, `config.transient.use_adaptive_timestep = true`
enables this decision. For voltage estimates `a` and `b` at a trial endpoint, the solver forms
the dimensionless quantity

```math
E_V=\max_{\text{nodes }j}
\frac{|a_j-b_j|}
     {\mathrm{lte\_abstol}+\mathrm{lte\_reltol}\max(|a_j|,|b_j|)}.
```

The absolute tolerance provides a scale near zero volts. The relative tolerance makes the scale
grow with signal amplitude. The maximum runs over node voltages. There are two ways to obtain
the voltage estimates.

- **Predict and correct** (`ERROR_EST=pc`, `PREDICTOR_CORRECTOR`, the default). Extrapolate from
  the accepted voltages and compare the prediction with the result of the implicit solve. Two
  points give a line, three a parabola. BE keeps the line because a parabola follows the points
  of BE so closely that the difference misses the second-order term of its error. The solver
  multiplies the difference by `error_factor` to obtain the step control estimate listed with
  the charges below. It uses the BDF2 estimate for NDF2 and BDF3, and the trapezoidal estimate
  for TR-BDF2. When a prediction is available, it also serves as Newton's initial guess and the
  step needs no reference solve.
- **Embedded comparison** (`ERROR_EST=physical`, `PHYSICAL`). Solve from the same time and device
  history to the same endpoint with a formula of lower order, for example with BE beside BDF2.
  Whenever the selected formula is BE, compare one full step with two half steps
  and double their normalized difference. On acceptance, keep the full step. When comparing a
  higher-order formula with BE on a smooth solution at a sufficiently small step, the error of
  BE usually accounts for most of the difference.

Even `pc` uses the embedded comparison until the prediction history holds two points.
The solver records the solution at time zero but starts with an empty prediction
history. It therefore uses the embedded comparison for the first two steps of a new run.
At a source breakpoint it keeps the latest point, so usually only the first step after the
breakpoint needs the comparison.

The `combined` setting uses both estimates when a prediction is available. Normally both must
pass. Each estimate proposes a step using its own order, and the shortest proposal wins.

**Point counts and errors with the two estimates.** Apply 10 V to a lossless series LC circuit
(1 mH, 1 µF) initially at rest. The run with `.OPTIONS ADAPTIVE_STEP=1 METHOD=TRAP` and
`.TRAN 1u 2m 0 2m UIC` covers 2 ms, about 10.066 periods (v0.0.3, 2026-12-26).
Point counts include time zero. The error is the largest absolute difference between the
capacitor voltage and the exact $10(1-\cos(t/\sqrt{LC}))$ V at the accepted points.
The same `LTE_RELTOL` gives different errors with `pc` and `physical`.

<!-- solver-check: lc_adaptive -->

| `LTE_RELTOL` | `pc`: points | Largest error [V] | `physical`: points | Largest error [V] |
| ---: | ---: | ---: | ---: | ---: |
| 1e-3 (default) | 432 | 1.68 | 4,181 | 0.254 |
| 1e-4 | 912 | 0.344 | 10,538 | 0.027 |
| 1e-5 | 1,978 | 0.073 | 24,833 | 0.004 |

Now adjust `LTE_RELTOL` for `pc` to bring the errors close to those for `physical`.
In these three [comparisons with the analytic solution](../tests/scripts/test_solver_guide.py), `pc` took about 25 to 36% as many points as `physical`.

<!-- solver-check: lc_matched -->

| `physical` tolerance | Points | Largest error [V] | `pc` tolerance | Points | Largest error [V] | Point ratio `pc/physical` |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1e-3 | 4,181 | 0.254400 | 6.4e-5 | 1,057 | 0.254444 | 25.3% |
| 1e-4 | 10,538 | 0.027429 | 2.3e-6 | 3,256 | 0.027400 | 30.9% |
| 1e-5 | 24,833 | 0.003651 | 1.134e-7 | 8,994 | 0.003652 | 36.2% |

**How many solves does one trial take?** Count one Newton loop per implicit stage.
Each row assumes all stages converge. A retry counts as another trial.

| Actual formula | Embedded reference | Stages including reference | Stages on fixed steps or with a usable `pc` prediction |
| --- | --- | ---: | ---: |
| BE, including automatic order selection | Two BE half steps | 3 | 1 |
| TRAP, BDF2, NDF2 | One BE step | 2 | 1 |
| BDF3 | One BDF2 step | 2 | 1 |
| TR-BDF2 or SDIRK2 after an input change | One BE step | 3 | 2 |

For example, adaptive TR-BDF2 with `physical` takes one BE reference stage plus two main
stages. With `pc` and a usable prediction it takes just the two main stages. `ITL4` limits
iterations separately in each stage. `ITL5` counts accepted steps. It excludes internal stages,
rejected trials and steps ending when a wave arrives on a transmission line. `ITL5=0` sets no limit.

Run the example separately with `METHOD=BE` and `METHOD=TRAP`. Both take the same BE step to 100
µs. From that common history they reach 200 µs at `0.1735537 V` and `0.1774892 V` respectively.
Using the default scales of `1 µV` and `lte_reltol = 0.001` gives `E_V ≈ 22.05`. With the embedded
comparison, the acceptance test `E ≤ TRTOL = 7` would reject this step. This calculation uses
two measured fixed-step runs to illustrate the decision.

| Setting in `config.transient` | Default | Role |
| --- | ---: | --- |
| `use_adaptive_timestep` | `false` | Selects the adaptive path (`.OPTIONS ADAPTIVE_STEP=1`) |
| `initial_step` | 1 ns; `TSTEP` after parsing a netlist | Requested first step, capped by `max_step` and device limits |
| `max_step`, `min_step` | 1 µs, 10⁻¹⁵ s; `max_step` is `TMAX`, or `TSTEP` if omitted or zero, after parsing | Bounds of the step |
| `lte_abstol`, `lte_reltol` | 1 µV, 10⁻³ | Scales of `E_V` |
| `trtol` | 7 | For steps longer than `min_step`, each estimate must satisfy `E ≤ trtol` |
| `chgtol` | 10⁻¹⁴ C | Smallest charge that the relative tolerance of a charge uses |
| `error_est` | `PREDICTOR_CORRECTOR` | How the error of the voltages is estimated |
| `adaptive_order`, `max_order` | `true`, 2 | Select the order up to `max_order` (BE, BDF2, BDF3) only with `METHOD` omitted or `auto`. A named method sets `adaptive_order=false`. |

**Checking the charges.** Devices such as capacitors, junctions, gates and inductors report their
charge or flux at the trial solution (`Device::append_charges`). The solver estimates derivatives
from recent points in `charge_error`. The current step is `h` and the previous step is `h₁`.
The voltage predictor uses the same estimates.

| Formula of the step | Estimate used for step control (replace `Q` with the voltage for voltage prediction) |
| --- | --- |
| BE, and every formula while only two points are accepted | `h² Q'' / 2` |
| BDF2, NDF2 and BDF3 | `h² (h + h₁)² Q''' / (6 (2h + h₁))`, which is `2/9 h³ Q'''` for equal steps |
| TRAP and TR-BDF2 | `h³ Q''' / 12` |

For equal steps the [one-step error](#compare-amplitude-and-phase-in-an-ideal-lc-circuit) of NDF2
has a coefficient of $1/10$, but step control uses the BDF2 coefficient of $2/9$. With exact history
and a smooth solution, BDF3 has an $O(h^4)$ one-step error. Its step control uses an $O(h^3)$
estimate from BDF2.

For the charge tolerance, take the larger absolute value of the average currents over the
current and preceding intervals.

$$
I_{\rm scale}=\max\left(
\frac{|Q_{n+1}-Q_n|}{h},
\frac{|Q_n-Q_{n-1}|}{h_1}\right).
$$

With `Q` the trial charge and `Q_prev` the last accepted charge, the tolerance is

`max(LTE_RELTOL × max(|Q|, |Q_prev|, CHGTOL), h × (ABSTOL + LTE_RELTOL × I_scale))`

In the first term `CHGTOL` sets a floor on the charge scale. The second term can dominate as a charge
crosses zero under a large current or just after that current falls sharply. For an inductor use flux
in place of charge and voltage in place of current. Once the history holds two points, the solver
divides the absolute value of each estimate by its tolerance and checks the maximum alongside the
voltage estimates. This charge test is the same for all settings of `ERROR_EST`.

![Tolerance of a charge against the charge, on logarithmic axes. Without a current it is 1e-17 C up to CHGTOL = 1e-14 C and a thousandth of the charge above. A current of 1 mA through a step of 1 ns raises it to 1e-15 C for charges below 1 pC.](figures/solver-charge-tolerance.svg)

Below, `E` stands for any of the voltage and charge estimates. Once Newton's method has converged,
the step passes the error test if all estimates satisfy `E ≤ TRTOL` or if `h ≤ min_step`.
For example, when a behavioural source switches, a node voltage may jump and the difference
from the prediction may persist as the step shrinks. At the minimum step (1 fs by default),
the solver stops rejecting steps on the basis of their estimated error. These estimates can
then exceed the tolerance.
Rejection restores device state and retries from the same starting time. Acceptance records the
solution and the step actually taken.

**Where a switch turns.** An implicit step has one state of a switch (`S`, `W`) from its start to its
end, so a step in which it turns throws it too early. The first iterate past the threshold gives
the instant by linear interpolation of the control. Is it later than a thousandth of the step, the
step is given up and solved again up to just before that instant. The next step then begins with the
new state, by a startup formula, as after a source breakpoint. Fixed steps do the same and return to
their grid. A relaxation oscillator with a discharge of 10 µs in a period of 0.857 ms has the exact
period to 0.001 % with adaptive steps and `.TRAN 1u 10m 0 10u` (2026-12-24); without this rule the
error was 0.8 %.

**Where an integral goes back.** The reset of [`idt()`](REFERENCE_MANUAL.md#integrals-and-delays) acts from the
next point on, so a step in which its condition passes 0.5 ends just after that instant: at the place
that a straight line gives, or by halves where the condition is a comparison, which has only the
values 0 and 1. The jump back takes one step of 2e-5 of the longest step, and the integration starts
again before and after it.

The following step is the accepted one times a multiplier. A local indicator cannot guarantee a
maximum error for the whole waveform.

| Rule for the next step | Value |
| --- | --- |
| Target `T` | 1, or `TRTOL` when that is smaller, so that a rejected step is retried with a shorter one (`lte_target`) |
| Basic multiplier | `0.9 × (T / max(E, 10⁻¹⁰))^(1/(p+1))`, with `p` the order used by the controller |
| Bounds of the multiplier | 0.5 to 2. The upper bound is 1.5 with an explicit `METHOD=GEAR3`, including startup, or when automatic order selects BDF3 for the next step |
| Automatic order | `MAXORD=1` selects BE alone. The default of 2 allows up to BDF2. Values from 3 to 6 allow up to BDF3 |
| Bounds of the step | `min_step` to `max_step` |

**Automatic order selection.** With the default `prefer_trapezoidal=false` and `MAXORD` of at least 2, the solver takes two accepted BE
steps at startup or after a source breakpoint and then moves to BDF2. It returns to BE only
at a restart. A named method such as `METHOD=GEAR3` follows its own
[startup sequence](#change-the-integration-method) regardless of `MAXORD`.

With `MAXORD` of at least 3, `next_order` compares the step multipliers from two voltage estimates,
one for BE using a line and one for BDF2 using a parabola. A larger multiplier for the latter
selects BDF3 for the next step. Otherwise the solver selects BDF2. The comparison needs
no additional solves. It needs three points in the prediction history before the solver
adds the newly accepted solution. The earliest possible BDF3 step is therefore the fifth
in a new run, or the fourth after a restart that kept the point at the breakpoint.

BDF3 lacks A-stability and can amplify weakly damped oscillations. On a series RLC
circuit with a resonance at 100 kHz and Q = 1000, driven by a sine of 1 V and 1 kHz
for 10 ms, `MAXORD=2` took 4,009 points and stayed within 0.015 V of the exact waveform.
With `MAXORD=3` the solver took 38,059 points for a similar error. For an RC circuit
charging to 1 V over five time constants (`.TRAN 10u 5m 0 5m UIC`), the maximum absolute
error at accepted points was 2.5 mV in 29 points with `MAXORD=2` and 0.5 mV in 31 points
with `MAXORD=3` (measured 2026-12-24).

The controller uses $p=1$ for a prediction by a line (always for BE) and $p=2$ for one by a
parabola, and for the charges likewise. A comparison with BE (including NDF2 against BE) has $p=1$
and one of BDF3 with BDF2 $p=2$.
`TIMESTEP_TOO_SMALL` means that a step is too short to change the time in double precision.

[Adaptive API example](TRANSIENT_ANALYSIS.md#adaptive-stepping-in-the-library) ·
[Prediction, rejection and step control](../src/solvers/transient_solver.cpp)

The diagram shows the Newton and LTE tests, omitting retries caused by events such as switching.
Each retry starts at the same time `t_n`. After Newton failure the solver halves the failed step,
subject to the `min_step` floor, and retries up to 10 times. LTE rejections do not count toward this limit.

```mermaid
flowchart TD
    T["Try endpoint tₙ + h"] --> N{"All Newton solves converged?"}
    N -->|Yes| E{"All E ≤ TRTOL or h ≤ min_step?"}
    E -->|Yes| A["Accept and update time and history"]
    E -->|No| R["Restore state and retry with the shortest proposal"]
    R --> T
    N -->|No| B{"h ≤ min_step or 10 Newton retries used?"}
    B -->|Yes| F["Return failure"]
    B -->|No| H["Restore state and halve h down to min_step"]
    H --> T
```

## When adaptive steps save simulation time

By default the CLI uses fixed stepping. Its nominal integration step is the `.TRAN` value `TSTEP`,
capped by `TMAX` when the latter is smaller. The delay of a transmission line shorter than that
lowers the step for the whole run. Source breakpoints, the stop time or a failed Newton solve
can shorten a single step. The fixed-step loop then aims for its time grid again. A flat
waveform does not cause it to skip several grid points based on LTE. For example,
`.TRAN 1u 10m 0 100u UIC` normally advances by 1 µs in the CLI.
[CLI step selection](../src/main.cpp) · [Fixed-step loop](../src/solvers/transient_solver.cpp)

`.OPTIONS ADAPTIVE_STEP=1` in a netlist, or `config.transient.use_adaptive_timestep = true` in
the C++ library, enables adaptive stepping.
The initial step is the smaller of `initial_step` and `max_step`, subject to device
limits. An omitted or zero `TMAX` sets the ceiling to `TSTEP`. To grow beyond
`TSTEP`, give a larger `TMAX`. The example starts at 1 µs with a 100 µs ceiling.
[Library configuration example](TRANSIENT_ANALYSIS.md#adaptive-stepping-in-the-library) ·
[Parsing the time settings](../src/parser/directives.cpp)

Where the waveform changes rapidly and the estimated error is large, the adaptive solver
takes short steps. During smooth intervals it can increase the next step. Reaching the same
stop time in fewer steps can save device stamps, numerical factorizations and Newton
iterations. `ERROR_EST=physical` also needs a reference solution.
Rejected trials consume time as well. A waveform with
persistent fast changes or a small step ceiling leaves less room for savings.

### Measure cost and accuracy on the same RC circuit

Solve the original charging circuit (1 ms time constant, no diode) to 10 ms with the
same C++ library. All six named methods use `adaptive_order=false`. Adaptive
runs start at 1 µs with a 100 µs ceiling and default tolerances. The last row lets the
solver choose between BE and BDF2 with `adaptive_order=true` and `max_order=2`.

<!-- solver-check: cost -->

| Method | Step | Accepted steps | Newton iterations | Max voltage error | Median solve time |
| --- | --- | ---: | ---: | ---: | ---: |
| `BE` | Fixed 1 µs | 10,000 | 10,000 | 0.184 mV | 5.07 ms |
| `TRAP` | Fixed 1 µs | 10,000 | 10,000 | 0.000499 mV | 5.16 ms |
| `GEAR2` | Fixed 1 µs | 10,000 | 10,000 | 0.00124 mV | 5.25 ms |
| `GEAR3` | Fixed 1 µs | 10,000 | 10,000 | 0.000724 mV | 5.32 ms |
| `NDF2` | Fixed 1 µs | 10,000 | 10,000 | 0.00073 mV | 5.26 ms |
| `TR_BDF2` | Fixed 1 µs | 10,000 | 19,999 | 0.000499 mV | 9.04 ms |
| `BE` | Fixed 15 µs | 667 | 667 | 2.75 mV | 0.34 ms |
| `TRAP` | Fixed 15 µs | 667 | 667 | 0.136 mV | 0.35 ms |
| `GEAR2` | Fixed 15 µs | 667 | 667 | 0.282 mV | 0.36 ms |
| `GEAR3` | Fixed 15 µs | 667 | 667 | 0.179 mV | 0.37 ms |
| `NDF2` | Fixed 15 µs | 667 | 667 | 0.18 mV | 0.35 ms |
| `TR_BDF2` | Fixed 15 µs | 667 | 1,333 | 0.136 mV | 0.63 ms |
| `BE` | Adaptive | 142 | 146 | 6.99 mV | 0.12 ms |
| `TRAP` | Adaptive | 108 | 111 | 0.895 mV | 0.09 ms |
| `GEAR2` | Adaptive | 108 | 112 | 1.07 mV | 0.09 ms |
| `GEAR3` | Adaptive | 110 | 113 | 0.929 mV | 0.09 ms |
| `NDF2` | Adaptive | 108 | 111 | 0.754 mV | 0.09 ms |
| `TR_BDF2` | Adaptive | 108 | 218 | 0.939 mV | 0.13 ms |
| Auto (BE / BDF2) | Adaptive | 108 | 112 | 1.07 mV | 0.09 ms |

![RC charging cost and error for six methods. All adaptive runs of order 2 and 3 take about 0.09 ms with errors near 1 mV, TR-BDF2 0.13 ms.](figures/solver-cost.svg)

Both axes are logarithmic. Points farther left take less time, and lower
points have smaller maximum voltage errors. The cross in each panel marks
the same automatic-order run. On this linear circuit each stage converged in one Newton
iteration. For example, adaptive GEAR2 took 108 accepted steps. Each of the first two BE
steps added two half steps for comparison, bringing the total to 112 iterations. Adaptive
GEAR2 took about a quarter of the time of GEAR2 with fixed 15 µs steps.
The next plot shows how the steps of GEAR2, NDF2 and the automatic order grow.

![Step length over the first 0.6 ms. The steps of GEAR2, NDF2 and the automatic order grow from 1 µs to the 100 µs ceiling within 0.3 ms, at most by a factor of 2 from step to step.](figures/solver-adaptive-steps.svg)

The figure shows the step taken from each accepted point. The automatic order takes the steps of GEAR2,
which reached the ceiling at 0.28 ms, and NDF2 at 0.27 ms. None recorded an LTE rejection.
Each took a shorter final step to reach the stop time.

**Integration and interpolation errors.** For each run, linearly interpolate `v(out)` onto the
same 1 µs grid and take the largest absolute difference from the exact `1 − exp(−t/(1 ms))` V.
For each adaptive run, split the error at the time $t$ of that maximum. Let $v_h$ denote the
numerical solution, $v$ the exact solution and $L$ linear interpolation between the same two
accepted times bracketing $t$.

$$
L(v_h)(t)-v(t)=L(v_h-v)(t)+\bigl[L(v)(t)-v(t)\bigr].
$$

The first term on the right is the contribution of the integration errors at the endpoints.
The second is the error from interpolating the exact solution. The table gives both with their
signs and the sum before rounding. Only the last column takes a maximum over the accepted points.

<!-- solver-check: rc_split -->

| Method | Time of largest error [µs] | Integration [mV] | Interpolation [mV] | Signed total [mV] | Max absolute error at accepted points [mV] |
| --- | ---: | ---: | ---: | ---: | ---: |
| `BE` | 1,878 | −6.83508 | −0.15112 | −6.98620 | 6.84079 |
| `TRAP` | 237 | +0.08974 | −0.98466 | −0.89492 | 0.27813 |
| `GEAR2` | 1,181 | +1.07155 | −0.00612 | +1.06543 | 1.07159 |
| `GEAR3` | 268 | −0.00720 | −0.92189 | −0.92909 | 0.07746 |
| `NDF2` | 318 | +0.15309 | −0.90696 | −0.75386 | 0.50076 |
| `TR_BDF2` | 239 | +0.04472 | −0.98416 | −0.93943 | 0.13624 |
| Auto | 1,181 | +1.07155 | −0.00612 | +1.06543 | 1.07159 |

At the largest grid error in this example, interpolation contributes more for TRAP, GEAR3,
NDF2 and TR-BDF2. Integration contributes more for BE, GEAR2 and automatic order. The
[independent calculation](../tests/scripts/test_solver_guide.py) checks both contributions.

**Measurement procedure**

Each run used the library of 2026-12-26 (macOS arm64,
GCC 16, Release), a fresh circuit and solver, and logging off. We timed only
`solve()` and report the median of 21 runs per setting, rotating the order
after one warm-up per setting. Other programs were running during timing.
Times depend on host load and the relative costs may change on another circuit.

To reproduce all 19 cases with `--csv`,
build the [measurement tool](../tools/solver_guide_runs.cpp) from the same
revision as this guide.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTS=ON
cmake --build build --target kirimaspice solver_guide_runs
build/tests/solver_guide_runs --csv > build/solver-cost.csv
python3 tools/solver_figures.py --timings build/solver-cost.csv --out build/figures
```

Omit `--timings` to draw the scatter plot from the [published CSV](benchmarks/data/solver-cost.csv).
In that file `fixed_1u` and `fixed_15u` denote GEAR2, and `adaptive` denotes
automatic order. Running the tool with `--timing` also prints the accepted times
for the adaptive cases.

The [CI test](../tests/scripts/test_solver_guide.py) reads both editions and checks the RC and LC responses,
Newton iterations, integration coefficients, operating points and AC values in the tables.
It checks the printed times against the recorded CSV. The speed of the CI runner does not affect the result.
After the build above, run just this test with the following command.

```sh
ctest --test-dir build -R '^solver_guide_numbers$' --output-on-failure
```

## Solve the same circuit in DC and AC

The table compares the storage stamps and solve counts on the ordinary path without convergence aids.
Small-signal counts exclude the DC operating point used to linearize the circuit.
The stamp `1/(jωL)` for an uncoupled inductor applies at nonzero frequencies.
At 0 Hz it has the same conductance of 10⁶ S as at the operating point.

| Analysis | A capacitor writes | An inductor writes | System | Solves |
| --- | --- | --- | --- | --- |
| Operating point (`.OP`) | Nothing: an open circuit | A conductance of 10⁶ S | Nonlinear, real | One Newton loop |
| DC sweep (`.DC`) | Nothing | A conductance of 10⁶ S | Nonlinear, real | One Newton loop per source value, each from the solution of the value before it |
| Transient (`.TRAN`) | Its companion model | Its companion model | Nonlinear, real | One Newton loop per stage. A regular fixed step takes one stage, TR-BDF2 takes two. Count error estimation and retries separately. |
| AC (`.AC`) | `jωC` | `1/(jωL)` | Linear, complex | One per frequency |
| Transfer function (`.TF`) | Zero, as `ω = 0` | A conductance of 10⁶ S | Linear | One for unit input. For voltage output, one more with 1 A injected at the output to find its resistance |
| DC sensitivity (`.SENS`) | Zero, as `ω = 0` | A conductance of 10⁶ S | Linear | One per parameter, with the negative derivative of the residual as the source |
| Noise (`.NOISE`) | `jωC` | `1/(jωL)` | Linear, complex, adjoint | One per frequency |

### Operating point

At a DC operating point the capacitor's steady current is zero. The example settles at
`v_out = 1 V` and `i_V = 0 A`. With the diode added, Newton's method finds a voltage satisfying
`g(v_out − V_s) + i_D(v_out) = 0`. Replace the `.TRAN` line of either netlist by `.OP` to print
the values.

<!-- solver-check: dc -->

| Circuit | `V(out)` | `I(V1)` | Newton iterations |
| --- | ---: | ---: | ---: |
| RC example | 1 V | 0 A | 2 |
| With the diode | 0.517174 V | −0.482826 mA | 9 |

Node voltages normally start at zero. With `.NODESET` the solver first holds the named nodes at
the specified voltages, releases them and continues from that solution. If the held solve fails,
the specified values serve as initial guesses only. The linear example needs one solve and one
more pass to confirm it. With the diode, the junction limit holds the first iterations near the
knee of the exponential. The operating voltage is close to the transient value at 2 ms.

By default, if Newton's method fails, the solver tries Gmin stepping and then source stepping.
If the original failure was the iteration limit, the remaining choices are Gmin stepping by
decades from 10 mS and then a pseudo-transient. `.OPTIONS OP_FALLBACK=0` disables these automatic
aids. An explicit `PSEUDO_TRANSIENT=1` requests the pseudo-transient immediately after Newton
fails. A failed Gmin step is retried halfway from the last converged value on a logarithmic scale.
Other aids require an explicit option.

The solution that Gmin stepping follows can end at a conductance above zero: in some amplifiers with positive feedback, two
solutions meet there and vanish, and only one far away is left. No smaller step passes such a point. The pseudo-transient
(`DCSolver::solve_with_pseudo_transient`) puts a capacitor $C$ from every node to ground and follows the circuit from the starting
values until it is at rest, by the backward Euler rule: a step $h$ holds each node at its last voltage through the
conductance $C/h$. In time the voltages move on where a solution ends. Each step is solved by Newton's method in at most 50
iterations. A successful step increases the step length tenfold. A failed step is retried at a tenth of its length. $C/h$ starts at 1 mS;
below 1 pS a last solve without the capacitors gives the operating point. A circuit whose only operating point is unstable
may not come to rest: with the pseudo-transient alone, 82 of 300 CMOS rings of two to nine inverters failed, all of them with
five, seven or nine (run 2026-12-27). Newton's method alone solves all 300.

A device with [`THERMAL`](REFERENCE_MANUAL.md#self-heating-of-power-devices) heats itself: its heat
changes its current, and the current its heat. Newton's method may then leave for a solution
below the ambient temperature, or find one that no device would stay at. So the first solve
holds every junction at the ambient, and the next ones follow the warming up in time,
`C dT/dt = P(T) − T/R` with `T` above the ambient, by backward Euler. Each step begins at the solution of the last. The step
grows by 3 when no junction moved by more than 50 K, and shrinks by 5 otherwise, and at the
end the term `C dT/dt` is left out. Without a balance of the heat the junctions leave
every bound, and the program names a thermal runaway.

[DC solver](../src/solvers/dc_solver.cpp) · [DC analysis in the architecture](ARCHITECTURE.md#dc-analysis)

### AC, transfer function and noise

Small-signal AC analysis first obtains a DC operating point, evaluates device slopes there, and
solves a complex system `Y V = I` at each frequency. The capacitor stamps `jωC` and this RC
circuit has `V_out/V_in = 1/(1+jωRC)`. The independent variable is now angular frequency
`ω = 2πf`, and no time-step history is needed. The complex system of size `N` is solved as a
real system of size `2N` by the same linear solver:

```math
\begin{bmatrix}
\operatorname{Re}Y & -\operatorname{Im}Y\\
\operatorname{Im}Y & \operatorname{Re}Y
\end{bmatrix}
\begin{bmatrix}\operatorname{Re}V\\ \operatorname{Im}V\end{bmatrix}
=
\begin{bmatrix}\operatorname{Re}I\\ \operatorname{Im}I\end{bmatrix}.
```

Replace the `V1` line of the example by `V1 in 0 DC 1 AC 1` and the `.TRAN` line by
`.AC DEC 1 15.9154943 1591.54943`. The three frequencies are those at which `ωRC` is 0.1, 1 and
10. For a netlist `build/rc-ac.cir` the program writes `build/rc-ac_ac.csv`.

<!-- solver-check: ac -->

| Frequency | `ωRC` | `v(out)` in the CSV file | `1/(1 + jωRC)` |
| ---: | ---: | --- | --- |
| 15.9155 Hz | 0.1 | 0.990099 − j0.0990099 | `(1 − j0.1)/1.01` |
| 159.155 Hz | 1 | 0.500000 − j0.500000 | `(1 − j)/2` |
| 1591.55 Hz | 10 | 0.00990099 − j0.0990099 | `(1 − j10)/101` |

`.TF` solves the same small-signal system at `ω = 0`. For the circuit with the diode,
`.tf v(out) V1` in place of the `.TRAN` line prints a gain of 0.0508457, an input resistance
of 1053.57 Ω and an output resistance of 50.8457 Ω. They follow from the diode's slope at the
operating point,
`g_D = 18.67 mS`: the gain is `g/(g + g_D)`, the output resistance `1/(g + g_D)` and the input
resistance `R + 1/g_D`. For DC `.SENS`, differentiating the operating-point
equations $F(x,P)=0$ gives $J\,\partial x/\partial P=-\partial F/\partial P$.
One solve per parameter finds the change that cancels the change in residual caused by $P$.
`.sens v(out)` prints 0.0508457 for
`V1`, the gain of `.TF`, and −2.45496e-5 V/Ω for `R1`, that gain times the current of
0.482826 mA through `R1`, with a minus sign. `.NOISE` solves the adjoint system once per
frequency, which gives the transfer from every noise source to the output in one solve.
AC sensitivity differentiates the complex output phasor. For a device parameter or DC bias
`P`, the solver computes ordinary AC sweeps at `P + h` and `P − h` and divides their
difference by `2h`. Each sweep recomputes the DC operating point before linearization.
For an independent source with phasor `A exp(jφ)`, unit excitation at phase `φ` gives
the derivative with respect to amplitude. Multiplying that derivative by `j A π/180`
gives the derivative with respect to phase in degrees.

[AC solver](../src/solvers/ac_solver.cpp) ·
[Transfer function](../src/solvers/transfer_function_solver.cpp) ·
[DC sensitivity](../src/solvers/sensitivity_analyzer.cpp) · [AC sensitivity](../src/solvers/ac_sensitivity.cpp) ·
[Noise](../src/solvers/noise_solver.cpp) · [AC analysis in the architecture](ARCHITECTURE.md#ac-analysis)

### Poles and zeros

For a unit input, the output is $H(s)=c^T(G+sE)^{-1}b$. A voltage input applies a unit
voltage between the terminals. A `CUR` port injects one ampere into its positive terminal
and draws it from its negative terminal. A named independent current source follows its
own direction, drawing current from its positive node and injecting it into its negative node.
Fixed sources retain their small-signal constraints. DC bias does not enter the excitation.
For `.PZ` a capacitor contributes through its terminal voltage and an inductor through
an extra branch-current unknown for $v=sLi$.

Devices such as MOSFETs and BJTs stamp conductance and charge terms directly at the operating
point. For devices using the general AC path, the solver compares stamps at two angular
frequencies. The constant real part gives $G$ and the coefficient of angular frequency in the
imaginary part gives $E$. The solver rejects devices outside this form, such as a line with delay.

`.PZ` reports roots of the denominator and numerator before cancellation as poles and zeros.
The denominator is the determinant of $G+sE$. The numerator is the determinant of the matrix
with one more column for the input and one more row for the output.

$$
\begin{pmatrix} G+sE & -b \\ c^T & 0 \end{pmatrix}
$$

A numerator root gives zero output when the denominator is nonzero. At a shared root, take
the limit after cancelling common factors. In the [parallel winding test](../tests/unit/test_pole_zero.cpp),
a circulating current gives a pole and a zero at the origin, yet the DC gain is one.

The [solver](../src/solvers/pole_zero_solver.cpp) counts terms in `storage.size()` after combining
parallel capacitances and expanding device charges and other storage contributions.

**Five or more terms.** Use $G+sE$ for poles and the bordered matrix above for zeros.
Write either as $A+sB$ and choose a shift $\sigma$ at which $A+\sigma B$ is nonsingular.
Each nonzero eigenvalue $\lambda$ of $(A+\sigma B)^{-1}B$ gives a finite root $s=\sigma-1/\lambda$.
One sparse factorization and one solve per nonzero row of $B$ give a small dense matrix
whose eigenvalues are found by QR. Roots close to the shift are generally more accurate. Roots
far from it lose digits, so the solver ([pencil_roots](../src/solvers/pencil_roots.cpp))
repeats this for shifts from 10⁻¹² to 10¹⁶ s⁻¹, four decades apart, and takes from
each the roots nearest to it. A matrix that falls apart into blocks, as that of
stages with ideal buffers between them, is solved block by block. Capacitors
in a single loop have one fewer state than their number. The extra mode gives an
eigenvalue $\lambda$ that is 0 but for rounding. It would be a very fast
root, and the solver drops it when the rounding of $G$ and $E$ alone explains it.

**Up to four terms.** The determinant and the transfer numerator
are polynomials of degree at most four. The solver factors the sparse matrix once and solves
for the input and each storage port to form these polynomials. If the matrix
is singular at $s=0$, it tries $s=1,-1,2,-2$ in order, uses the first successful factorization
and translates the polynomials back.
For example, an equal-resistor divider with a shunt capacitor has
$H(s)=0.5/(1+s(R/2)C)$. Changing $C$ moves the pole while the DC gain stays 0.5.

## Further reading

Ho, Ruehli and Brennan introduced the MNA formulation. For the relationship between equation
assembly, linear and nonlinear solves, and numerical integration in SPICE, see Nagel's technical
report.
[Original MNA paper (IBM Research)](https://research.ibm.com/publications/the-modified-nodal-approach-to-network-analysis) ·
[SPICE2 technical report (UC Berkeley)](https://www2.eecs.berkeley.edu/Pubs/TechRpts/1975/9602.html)

Gear's book presents the backward differentiation formulas and their use for stiff equations.
Chapter V of the second volume of Hairer and Wanner treats multistep methods for stiff
problems, the BDF among them, and their stability.
C. W. Gear, *Numerical Initial Value Problems in Ordinary Differential Equations*,
Prentice-Hall, 1971 ·
[E. Hairer and G. Wanner, *Solving Ordinary Differential Equations II*, 2nd ed., Springer, 1996](https://link.springer.com/10.1007/978-3-642-05221-7)

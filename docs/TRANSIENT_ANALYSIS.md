# Transient analysis

[日本語](TRANSIENT_ANALYSIS.ja.md) · [Documentation guide](README.md) · This English text is the main version; the Japanese version follows it, and where they differ, this text holds.

Status: **working draft for review**. Checked first on **2026-11-15**
against commit `0cb0ac3`, on the macOS arm64 build, and reviewed again on
**2026-12-06** against commit `60c52d5` on the same platform: the
examples, the time-boundary probes, the discharge and ramp studies, the
diode probe, the ngspice-47 pulse comparison, the adaptive API example
and the targeted test selection were run again on that build and give
the numbers below; a number given with another commit was measured at
that commit. The integration methods and step control reflect `4959c20`.
On **2026-12-26** the discharge and ramp studies and the kirimaspice columns of the
table of fixed and adaptive steps were run again with v0.0.3 (macOS arm64).
The device table is based on the code at `bbf12e0`.
This is a description of the
implementation and its measured behaviour, not a new specification.
Examples and measurements below use kirimaspice unless stated otherwise.
The diagrams describe this implementation; they are not copied from a
simulator manual. Simulator code and existing test expectations were not
changed to produce this document.

Transient analysis computes how voltages and currents evolve with time.
It couples device equations, stored charge and magnetic flux, source
waveforms, nonlinear iteration and numerical integration. A successful
solve establishes convergence of the discretized equations. Accuracy also
depends on the time step and the device model.

For a worked RC example, assemble its stamps, differentiate the equations and calculate a step error in [How the circuit solver works](SOLVER_ALGORITHMS.md).

## Contents

- [Start with a small circuit](#start-with-a-small-circuit)
- [Time and the command line](#time-and-the-command-line)
  - [Fixed or adaptive steps](#fixed-or-adaptive-steps)
- [Initial conditions](#initial-conditions)
- [Equations and companion models](#equations-and-companion-models)
- [Integration methods](#integration-methods)
  - [Choose a method from the waveform](#choose-a-method-from-the-waveform)
  - [Where TR-BDF2 helps](#where-tr-bdf2-helps)
  - [Which method to try first](#which-method-to-try-first)
- [One fixed step and convergence](#one-fixed-step-and-convergence)
- [Adaptive stepping in the library](#adaptive-stepping-in-the-library)
- [Check accuracy](#check-accuracy)
- [Device model limits](#device-model-limits)
- [Read and measure the output](#read-and-measure-the-output)
- [Troubleshoot a run](#troubleshoot-a-run)
- [Implementation and test map](#implementation-and-test-map)

## Start with a small circuit

After the [normal build](USER_MANUAL.md#build), save this as
`build/rc-step.cir`. The first line is the title.

```spice
RC step response
V1 in 0 PULSE(0 1 0 1n 1n 1 2)
R1 in out 1k
C1 out 0 1u
.tran 10u 5m
.end
```

Run from the repository root:

```sh
build/kirimaspice build/rc-step.cir --raw-out build/rc-step.raw
```

The RC time constant is `tau = R C = 1 ms`. For an ideal instantaneous
1 V step from a discharged capacitor, `V(out,t) = 1 - exp(-t/tau)`.
The example has a finite 1 ns rise time; this formula is a useful check
away from the edge, not its exact solution during the rise. The measured
run retained 502 points (the 10 µs grid and the 1 ns corner), from 0 to
5 ms, and ended at about
`0.993261999 V`. The default method is trapezoidal, with a backward Euler
startup step.

For an exact analytic check without an input edge, use a discharging
capacitor. Save as `build/rc-discharge.cir` and run it in the same way:

```spice
RC discharge
R1 out 0 1k
C1 out 0 1u
.IC V(out)=1
.tran 10u 1m UIC
.end
```

Here `V(out,t) = exp(-t/1 ms)` volts, so the exact voltage at 1 ms is
`0.367879441171 V`. The measured default-method result was
`0.367894678694 V`. This circuit is used in the accuracy study below.
`UIC` makes the initial node voltage explicit and skips the initial DC
solve for this dynamic circuit.

## Time and the command line

```spice
.TRAN TSTEP TSTOP [TSTART [TMAX]] [UIC]
```

Use positive `TSTEP` and `TSTOP`, with `0 <= TSTART < TSTOP`; a `TSTART`
that is not below `TSTOP` and a negative `TMAX` are errors. Time values
are in seconds; `10u` is 10 microseconds and `1m` is 1 millisecond.

| Field | Current CLI behaviour |
| --- | --- |
| `TSTEP` | Nominal grid spacing for fixed steps, requested initial size for adaptive steps |
| `TSTOP` | Last simulated time; the final step is shortened to land on it |
| `TSTART` | Retain points starting here, after simulating from zero; default 0 |
| `TMAX` | Step ceiling. An omitted or zero value defaults to `TSTEP`. |
| `UIC` | For a dynamic circuit, initialize from `.IC` and zeros instead of solving DC |

By default the CLI uses `run_fixed_timestepping`. It reduces a step when
Newton iteration fails, but does not estimate LTE to control that step.
`.OPTIONS ADAPTIVE_STEP=1` selects the adaptive path instead:

| Behaviour | Fixed (default) | Adaptive (`ADAPTIVE_STEP=1`, or `use_adaptive_timestep=true` in C++) |
| --- | --- | --- |
| CLI starting step | `min(TSTEP, TMAX)` | `min(TSTEP, TMAX)` |
| Shorter steps on nonlinear failure | Yes | Yes |
| LTE acceptance/rejection | No | Yes |
| Subsequent steps | Aim for the same grid | May grow up to `TMAX` |
| Steps onto source breakpoints | Yes | Yes |
| Automatic integration order | No | Only with `METHOD` omitted or `METHOD=auto` (`adaptive_order=true` in C++) |

For example, `.tran 1u 10m 0 100u` gives a fixed grid of 1 µs or an adaptive
start of 1 µs with a 100 µs ceiling. Both paths also limit the starting
step and ceiling to device bounds such as transmission-line delays.

These three measurements use fixed steps.

| Directive | Retained times, without convergence retries |
| --- | --- |
| `.tran 30u 100u` | 0, 30, 60, 90, 100 microseconds |
| `.tran 10u 1m 205u` | 205, 210, 220, ..., 990, 1000 microseconds; 81 points |
| `.tran 10u 1m 0 2u` | 0, 2, ..., 1000 microseconds; 501 points |

`TSTART` is a step boundary. On a fixed grid an off-grid `TSTART` adds a
point before the solver returns to the grid. With adaptive stepping, error
estimates determine subsequent points. Splitting the interval can slightly
change the result on either path. A source breakpoint merges into `TSTART` or `TSTOP` if its distance from
that boundary is at most $10^{-5}$ times the reference step. The CLI
uses the fixed grid spacing or the adaptive ceiling as the reference step,
after applying device limits.
Discarding the earlier points happens after successful time stepping;
partial results returned after a library failure may still contain them.

Both paths step onto every breakpoint of a source: the four corners of
each `PULSE` period, the points of `PWL` and the delays of `SIN` and
`EXP` (`Waveform::breakpoints`). Corners get their points however close they are
beside the step: a pulse of 4 ps shows with steps of 1 µs. Only corners less than 1 fs
apart, or 10<sup>−9</sup> of the step when that is shorter, are one. A `PULSE` corner with a `TR` or `TF`
of 0 has the level before it on the corner, and the new level from the
next point on; ngspice-47 instead ramps a zero `TR` or `TF` over
`TSTEP` (for `PULSE(0 1 0 0 0 1m 2m)` into 1 kΩ and 1 µF with
`.tran 0.1m 1m`, ngspice-47 gives 0.6131 V at 1 ms, this program
0.630669 V, the ideal step 0.632121 V). The fixed step keeps its points at
multiples of the step as well, so a corner between two of them adds
points without moving the others. After a corner the solver discards the old
step and prediction history, but for the values at the corner. It restarts with BE and rebuilds the history for
multistep methods. TR-BDF2 uses a [two-stage restart](#where-tr-bdf2-helps).
On the fixed grid, choose `TSTEP` to resolve the fastest relevant changes
and oscillations, then check by halving it.

The CLI runs the transient when the parser has read a
complete `.TRAN`, continued, included or in the branch of `.IF` taken, as
any directive; a comment never selects it. Of several `.TRAN` lines each is
[a transient of its own](REFERENCE_MANUAL.md#how-the-program-chooses-analyses),
with its own TSTART, TMAX and `UIC`.

For comparison, ngspice documents `TSTEP` as an output/suggested computing
increment and `TMAX` as a maximum integration step; ngspice chooses its
steps, where the fixed path here takes `TSTEP` or `TMAX`.
See the [ngspice manual: .TRAN](https://nmg.gitlab.io/ngspice-manual/analysesandoutputcontrol_batchmode/analyses/tran_transientanalysis.html).

### Fixed or adaptive steps

The table compares fixed steps, `.OPTIONS ADAPTIVE_STEP=1` and ngspice-47 on
seven transients of [examples/](../examples/README.md): as they are, without
a `TMAX`, and with a `TMAX` of a fiftieth of the run. Fixed steps stay at
`TSTEP` there. Each cell gives the number of points and the rms error in
percent: that of the node voltage with the largest one, relative to its
range, with the points joined by straight lines, against adaptive steps
with `LTE_RELTOL=1e-6` and `RELTOL=1e-6` (kirimaspice v0.0.3, 2026-12-26; ngspice-47, 2026-12-24).

| Example | Fixed | Adaptive | ngspice-47 | Adaptive, long `TMAX` | ngspice-47, long `TMAX` |
| --- | --- | --- | --- | --- | --- |
| `cmos_inverter.sp` | 1001, 0.019 | 1028, 0.044 | 1020, 0.018 | 173, 0.16 | 80, 0.41 |
| `mos_amplifier.sp` | 601, 0.010 | 601, 0.016 | 608, 0.003 | 55, 0.49 | 62, 0.46 |
| `rc_discharge.sp` | 101, 0.004 | 101, 0.004 | 111, 0.001 | 52, 0.006 | 62, 0.002 |
| `rc_step.sp` | 502, 0.002 | 514, 0.0002 | 526, 0.0005 | 68, 0.053 | 79, 0.019 |
| `rlc_step.sp` | 2002, 0.002 | 2017, 0.001 | 2026, 0.002 | 245, 0.32 | 81, 1.4 |
| `square_fourier.sp` | 10021, 0.001 | 10183, 0.00002 | 10345, 0.0003 | 673, 0.14 | 575, 0.82 |
| `tline_reflection.sp` | 1010, 0.001 | 1097, 0.001 | 1019, 1.1 | 177, 0.006 | 73, 7.7 |

- Without a `TMAX` no step is longer than `TSTEP`, in either program, so the
  number of points hardly differs. Both kinds of steps set a point where a
  wave arrives at the end of a line; adaptive steps add more where something
  else happens between two points of the grid.
- With a long `TMAX` adaptive steps need a half to a fifteenth of the
  points, for an error of up to 0.5 %. They suit runs in which little
  happens most of the time.
- Circuits that ring or switch need more points: 3 ms of a buck converter
  (`.TRAN 100n 3m 0 1u`) take 31 501 points on fixed steps, 47 421 on
  adaptive ones and 19 950 in ngspice-47, with errors of 1.7, 0.35 and
  1.3 % at the switched node.
- Fixed steps give the even grid that a comparison point by point needs.

## Initial conditions

Initialization takes place at time zero, even when `TSTART` is positive.
The solver asks each device whether it is dynamic; this includes dynamic
semiconductor models as well as discrete capacitors and inductors.

```mermaid
flowchart TD
    A["Set source time to zero"] --> B{"Any dynamic device?"}
    B -->|no| C["Solve algebraic circuit at zero<br/>using transient iteration settings"]
    B -->|yes| D{"UIC?"}
    D -->|yes| E["Reset devices; zero the solution<br/>apply nodal .IC values"]
    D -->|no| F["Reset devices; solve DC<br/>temporarily hold .IC node voltages"]
    F --> G["Release holds; accept operating point<br/>initialize device histories"]
    C --> H["Record initial point"]
    E --> H
    G --> H
    H --> I["Simulate from zero to TSTART<br/>then to TSTOP"]
```

### Without UIC

For a dynamic circuit, the DC solver establishes the starting point.
Capacitors contribute no DC current. An inductor uses a large conductance
of `1e6 S` in the present DC model, so its starting state approximates a
short circuit; its stored DC current is derived from that conductance.
After the operating point is accepted, device histories are initialized.
Mutual-inductance devices are accepted after their coupled inductors.

`.IC V(out)=1` adds a temporary Norton hold of `1e10 S` to the initial
DC system, then releases it for time stepping. It therefore changes the
starting state. `.NODESET V(out)=1` holds the node the same way only for a
first pass of the DC solve, which then goes on with the hold released, so
it chooses among operating points without fixing the starting state.
In the discharge example, removing `UIC` still started near 1 V
(`0.9999999999999 V` measured) because of the hold; it did not start at
the unconstrained zero-voltage equilibrium.

The transient operating point uses each source's waveform value at time
zero. A separate `.OP` can use its explicit DC value instead. With
`V1 in 0 DC 2 PWL(0 0 1m 1)`, the measured standalone operating point was
2 V, while the first transient source voltage was 0 V. An extra `.OP`
plot is therefore not necessarily the initial transient state.

### With UIC

For a dynamic circuit, node voltages and MNA branch currents begin at zero;
nodal `.IC` values overwrite the corresponding voltages. Device histories
are initialized from that state, and then from the `IC=` of capacitors and
inductors. A circuit that stores neither charge nor flux has nothing to
initialize and starts from its operating point, as without `UIC`.

The point at time 0 is the circuit solved with every capacitor at its
initial voltage and every inductor at its initial current. Sources,
resistive nodes and branch currents have the values that follow from them.
A node without a capacitance takes the voltage of that solution, also when
`.IC` names it.

Initial conditions can contradict a source or each other, such as an
uncharged capacitor across a 1.8 V supply. Then the charge jumps at time 0,
and the transient starts from the state after the jump. The charge that
jumps is not in the current waveforms: ngspice-47 shows it as a very large
current in its first point. Give initial values that match the sources when
that charge matters. If the circuit has no solution at time 0, a warning
says so, and the point holds the `.IC` voltages and zeros.

There are important input limits:

- Keep node spelling consistent in `.IC` and `.NODESET` (`V(` or `v(`). A ground-node initial voltage is ignored.
- An inductor without `IC=` starts with no current under `UIC`.
- A line `T` or `O`, or the delay of a [`FREQ` table](REFERENCE_MANUAL.md#transfer-functions-from-a-table),
  starts at rest: no wave is on its way in it. `.IC` at its ends does not
  charge it; ngspice-47 does not either (`T`, run on 2026-12-25). A voltage
  that a source puts on its end at time 0 enters as
  [a jump](#waves-on-transmission-lines).
- `IC=` on a capacitor or inductor line gives that element's voltage or
  current at the start under `UIC`, after the node voltages of `.IC`; it
  is not used without `UIC`, as in SPICE.
- A circuit with no dynamic devices takes the algebraic initialization
  path even with `UIC`; the UIC/nodal-IC path above is not used there.

The distinction between `.IC` with and without UIC and `.NODESET`
also appears in the [ngspice manual: .IC](https://nmg.gitlab.io/ngspice-manual/analysesandoutputcontrol_batchmode/initialconditions/ic_setinitialconditions.html).
Device-level support and the finite hold above describe kirimaspice.

## Equations and companion models

Conceptually, a circuit with stored charge and flux is a differential
algebraic system:

```text
d q(x,t) / dt + f(x,t) = s(t)
```

`x` contains the circuit unknowns, `q` represents stored quantities, `f`
contains algebraic device contributions, and `s` is the excitation. Some
models in this implementation integrate differential capacitances rather
than conserved terminal charges, so this equation is a conceptual model,
not a claim that every device implements a charge-conserving formulation.

MNA unknowns are non-ground node voltages followed by branch currents for
voltage-defined sources (`V`, `E`, `H`, and voltage-mode `B`). Inductors use
Norton companion models and retain their currents inside the devices;
there is no MNA current unknown for each inductor.

For a two-terminal element, let voltage and current be positive from its
positive terminal to its negative terminal. A companion model has
`i_new = G v_new + H`. `G` is stamped into the conductance matrix; `H` is
subtracted from the positive-node RHS and added to the negative-node RHS.

| Element | Backward Euler | Trapezoidal |
| --- | --- | --- |
| Capacitor | `G=C/h`, `H=-G v_old` | `G=2C/h`, `H=-G v_old-i_old` |
| Inductor | `G=h/L`, `H=i_old` | `G=h/(2L)`, `H=i_old+G v_old` |

For constant step `h`, BDF methods approximate a derivative as:

```text
BDF2: (3/2 y_new - 2 y_n + 1/2 y_n-1) / h
BDF3: (11/6 y_new - 3 y_n + 3/2 y_n-1 - 1/3 y_n-2) / h
```

After a step changes, the solver supplies variable-step coefficients. For
BDF2, with `r = h / h_previous`, they are:

```text
a0 = (1 + 2r) / (1 + r)
a1 = -(1 + r)
a2 = r*r / (1 + r)
derivative = (a0 y_new + a1 y_n + a2 y_n-1) / h
```

BDF3 coefficients are computed from the available step intervals by
polynomial interpolation. Devices must consume the supplied coefficients;
choosing a method in the solver does not make an incomplete device support
that method.

For developers, the indexing convention matters: MNA node `k` is at
`solution[k-1]`, whereas the vector passed to device acceptance includes
ground at index 0 and node `k` at index `k`. Keep stamps and acceptance
consistent. Store history at accepted points; rejected attempts must not
advance physical history. Review each device's save/restore contract when
adding an integration stage or an error-estimation solve.

## Integration methods

`ADAPTIVE_STEP` controls the step size. A named `METHOD` selects the formula on
either grid, with the startup steps below. For example, `.OPTIONS METHOD=ndf2 ADAPTIVE_STEP=1`
varies the step size and uses NDF2 once enough history is available.
With `METHOD` omitted or `METHOD=auto`, fixed steps use trapezoidal integration
and adaptive steps start with BE and go on with BDF2. `MAXORD=3` also allows
BDF3, and `MAXORD=1` keeps BE.

**Check which quantities in each model use the selected method.**
For example, after startup, `METHOD=ndf2` applies NDF2 to a capacitor's voltage
and a BJT's junction charges. The same BJT uses backward Euler for the excess-phase
states that delay forward current. An ideal resistor needs no integration because its current
depends only on the present voltage. Use the [device table](#device-model-limits)
to identify the terms that affect your waveform, then halve the step and compare
amplitudes or threshold crossing times.

```mermaid
flowchart TD
    A{"METHOD?"} -->|auto or omitted| B{"ADAPTIVE_STEP"}
    A -->|Named formula| C{"ADAPTIVE_STEP"}
    B -->|0| D["Fixed step, TRAP"]
    B -->|1| E["Adaptive, auto up to MAXORD"]
    C -->|0| F["Fixed step, named formula"]
    C -->|1| G["Adaptive, named formula"]
```

| `METHOD` names | Formula | Nominal order | Implicit stages | Constant-step stability |
| --- | --- | ---: | ---: | --- |
| `euler`, `be`, `bdf1` | Backward Euler (BE) | 1 | 1 | L-stable |
| `trap`, `trapezoidal` | Trapezoidal (TRAP) | 2 | 1 | A-stable |
| `gear`, `gear2`, `bdf2` | BDF2 | 2 | 1 | A-stable |
| `gear3`, `bdf3` | BDF3 | 3 | 1 | A(α)-stable, half-angle about 86° |
| `ndf2` | NDF2 | 2 | 1 | A-stable |
| `tr_bdf2`, `trbdf2`, `tr-bdf2` | TR-BDF2 | 2 | 2 | L-stable |

Stage counts refer to the formula itself. L-stability implies A-stability.
See the [stability regions](SOLVER_ALGORITHMS.md#stiffness-and-numerical-stability).

**Startup and restart** count accepted steps. The table assumes no retries
or further breakpoints. A source breakpoint resets the history. Crossing
`TSTART` alone leaves it intact.

| Selection | Step 1 from time zero | Step 1 after a breakpoint | Step 2 | Step 3 | Step 4 onward |
| --- | --- | --- | --- | --- | --- |
| BE | BE | BE | BE | BE | BE |
| TRAP | BE | BE | TRAP | TRAP | TRAP |
| BDF2 | BE | BE | BE | BDF2 | BDF2 |
| BDF3 | BE | BE | BDF2 | BDF2 | BDF3 |
| NDF2 | BE | BE | BDF2 | BDF2 | NDF2 |
| TR-BDF2 | BE | SDIRK2 | TR-BDF2 | TR-BDF2 | TR-BDF2 |

**A whole step after a shortened one** is too much for a multistep formula. BDF2 stays stable while
each step is at most 2.4 times as long as the last one, NDF2 up to 1.9 and BDF3 up to 1.6 times. Adaptive steps grow
by no more than 2, with BDF3 by no more than 1.5. Fixed steps return to their grid at once, so there
the formula changes for a step or two (`TransientSolver::fixed_step_method`):

- A step more than twice as long as the last one takes TR-BDF2, which needs no earlier step.
- BDF3 and NDF2 become BDF2 while one of the last two steps grew by more than 1.5.

BE is dissipative and can suppress real ringing. Trapezoidal integration
has less numerical damping but can produce alternating numerical ringing
around fast changes. BDF methods provide a different damping/accuracy
tradeoff; the nominal order assumes sufficient history, smooth behaviour
and a consistent device discretization. BDF3 does not give a third-order
whole-run guarantee with the current startup sequence.

TR-BDF2 is implemented as two stages with `gamma = 2 - sqrt(2)`: a
trapezoidal stage over `gamma*h`, followed by a modified BDF2 stage to the
end of `h`. Both stages use the same diagonal coefficient. KLU reuses
the numerical LU factors when the entire assembled matrix matches.
A changed coefficient requires a new factorization. Each stage solves
with its own right-hand side. The first stage stamps the sources at `t + gamma*h`,
and the second at `t + h` (`solve_timestep_tr_bdf2`); the ramp experiment
below shows second-order error reduction. The intermediate point serves a
different purpose from a completed step. For example, MOSFET gate overlaps
use the intermediate voltage in stage 2 and keep only full endpoints for
subsequent multistep formulas. Transmission lines also advance their clocks
at full endpoints.

### Choose a method from the waveform

To compare methods on one circuit, start with fixed steps and change only `METHOD`.
Then halve the step for each method. If `TMAX` limits the step, adjust it too so
that the actual step halves. Where a waveform swings in fewer than five fixed steps, a
[warning](USER_MANUAL.md#the-fixed-step-of-time-is-too-long-for-vnode) names it.

```spice
.OPTIONS METHOD=tr_bdf2 ADAPTIVE_STEP=0
```

| What you see | Methods to compare | What to check |
| --- | --- | --- |
| Successive points alternate high and low after a switch changes state | The default `trap`, then `tr_bdf2` and `gear2` | A period that halves with the step suggests numerical ringing. The period of a physical resonance should settle to a fixed value as the step shrinks. |
| An oscillator loses or gains amplitude | Start with `trap` and compare `gear2`, `gear3`, `ndf2` and `tr_bdf2` | After the same number of cycles, check amplitude and the time of a zero crossing in the same direction separately. Damping by `be` can hide an instability. |
| An A/D output changes unexpectedly | `trap` and `tr_bdf2` | Compare the committed pin voltages and the number and times of threshold crossings. Check that the steps resolve the waveform on both sides of a crossing. |

### Where TR-BDF2 helps

This comparison covers the four second-order methods.

| Property | TRAP | Gear2 | NDF2 | TR-BDF2 |
| --- | :---: | :---: | :---: | :---: |
| Second order | ○ | ○ | ○ | ○ |
| A-stable at constant step size | ○ | ○ | ○ | ○ |
| Suppression of high-frequency numerical ringing | △ | ◎ | ○ | ◎ |
| Amplitude retention | ◎ | △ | ◎ | ○ |
| Phase accuracy | ○ | △ | ○ | ◎ |
| No need for values at several past times | ○ | × | × | ○ |
| Implicit stages per step | 1 | 1 | 1 | 2 |

For yes/no properties, ○ means yes and × means no. For the three qualitative
comparisons, ◎ is strongest, ○ good and △ weaker. The ringing row refers to
fast decaying modes. Amplitude and phase refer to the [ideal LC example](SOLVER_ALGORITHMS.md#compare-amplitude-and-phase-in-an-ideal-lc-circuit)
after 100 cycles at 100 steps per cycle. The stage counts exclude startup, error
estimates and retries. Each stage can take several Newton iterations.

**TR-BDF2 helps when you want to follow a slow signal after a fast transient has died away.**
Both trapezoidal integration and TR-BDF2 are A-stable. TR-BDF2 is also L-stable,
so it strongly damps modes that decay much faster than the step can resolve.
In the [RC circuit with two time constants](SOLVER_ALGORITHMS.md#try-two-time-constants),
switching from trapezoidal integration to TR-BDF2 brings the fast branch closer
to zero at 200 µs, from −9.51 mV to −0.44 mV. The slow branch changes by only about 35 µV.
To measure the fast discharge itself, shorten the step to resolve its time constant.
[Amplitude and phase in an ideal LC circuit](SOLVER_ALGORITHMS.md#compare-amplitude-and-phase-in-an-ideal-lc-circuit)
show a different tradeoff.

**TR-BDF2 takes two stages within one step.** The second stage uses the starting point
and the intermediate point found by the first stage. `gear2` needs the solution one step before
the starting point. TR-BDF2 avoids that requirement at the cost of two Newton loops per step.
To compare run times, choose the step for each method that gives the same accuracy
in the voltage or crossing time of interest.

A [mixed-signal session](MIXED_SIGNAL.md#when-an-input-changes-during-an-analog-step)
uses fixed steps. At a source corner, a change in D/A drive or a change to a driven
voltage, the previous derivative can be stale. For `tr_bdf2` the first step after
each event uses [SDIRK2](https://doi.org/10.3389/fphy.2014.00040), a second-order,
L-stable two-stage formula. It takes a BE substep of length $d h$, where
$d=1-1/\sqrt{2}$, then solves for the endpoint. It has the same scalar decay
factor as TR-BDF2. Even if the input changes every step, the restart still takes
two stages. The next uninterrupted step returns to TR-BDF2. At time zero
without an input change the first step remains BE.

![Two time lines from t_n to t_n + h. Above, an uninterrupted TR-BDF2 step: a trapezoidal stage to t_n + γh, then BDF2 to the end. Below, the first step after an event: a BE stage to t_n + dh, then the endpoint. The stage points are not output.](figures/tr-bdf2-stages.svg)

The figure places the two stages of each step on the time axis. Each
stage is a Newton solve of its own, with the sources at its own end
time. The stage point is not a time point of the result, and the
predictor does not see it.

### Which method to try first

| Use case | Suggested method |
| --- | --- |
| General circuits | TRAP |
| Speed with strong damping of fast transients | Gear2 |
| Balance between accuracy and speed | NDF2 |
| High accuracy and stability | TR-BDF2 |
| Mixed-signal simulation | TR-BDF2 |
| Recovery after convergence failure | BE |

Treat these as starting points. For speed, compare run times at the same
waveform error. For an oscillator check both amplitude and phase. For a
mixed-signal circuit compare the threshold crossing times as well.

## One fixed step and convergence

```mermaid
flowchart TD
    A["Next point of the step grid<br/>clip at TSTART, a breakpoint or TSTOP"] --> B["Set attempted endpoint time<br/>save device states; select startup method"]
    B --> C["Stamp devices; factorize and solve<br/>Newton iteration"]
    C --> D{"Updates and residuals converge?<br/>No device limiting active?"}
    D -->|yes| E["Accept solution and device histories<br/>record time, voltages and branch currents"]
    E --> F{"Reached segment end?"}
    F -->|no| A
    F -->|yes| G["Next segment or finish"]
    D -->|no| H["Restore device states"]
    H --> I{"BE fallback available<br/>at this step size?"}
    I -->|yes| J["Retry with BE at the same size"]
    J --> C
    I -->|no| K{"Minimum step or<br/>15 halvings reached?"}
    K -->|no| L["Halve the step<br/>retry with updated source time"]
    L --> B
    K -->|yes| M["Return failure status<br/>with any partial result"]
```

The iterations start on the parabola through the last three accepted
points, for TR-BDF2 at the time of each stage, and after a jump at the last point
([rule](spec/FIXED_STEPS.md#1-where-the-iterations-of-a-step-start)). At each Newton iteration, devices linearize their contributions and the
sparse solver solves `G x_new = b`. KLU checks whether it can reuse the
previous factors at each iteration.

The solver then re-stamps at the candidate solution using the same
integration context and checks row residuals. The tolerance includes a
relative scale from the largest device contribution, an absolute current
or voltage tolerance as appropriate for the row, and a small floating-point
roundoff allowance. Active device voltage limiting prevents acceptance.
From the residuals and the factors at hand it computes what the next
iteration would change. Success requires that to be small in both node
voltages and source branch currents:

```text
voltage: |next change| <= 1e-4 * (RELTOL * |new| + VNTOL)
current: |next change| <= 1e-4 * (RELTOL * |new| + ABSTOL)
```

Residuals no larger than their rounding count as zero. If the change is
larger, the same stamps are the system of the next iteration. From the
third iteration on, a last change within the full tolerance is enough
([why](SOLVER_ALGORITHMS.md#decide-that-the-iteration-has-converged)).
A linear circuit takes one iteration for each step.

If the selected non-BE method fails, fixed stepping first tries BE at the
same size. If that fails too, it halves the step and retries, for up to
15 halvings, bounded by `min_step` (default `1e-15 s`). After accepting a
reduced step, the next steps return to the multiples of the step. Thus
even this fixed-step mode can write irregularly spaced points.

| Setting | Default | Controls |
| --- | --- | --- |
| `RELTOL` | `1e-3` | Relative Newton update and residual tolerance |
| `VNTOL` | `1e-6 V` | Absolute voltage tolerance |
| `ABSTOL` | `1e-12 A` | Absolute current tolerance |
| `ITL4` | 20 | Newton iterations per solve/stage |
| `ITL5` | ten times the steps that `.TRAN` asks for, 100000 to 10<sup>7</sup> | Accepted time advances, including those before `TSTART`, without those that end where a wave arrives on a line; 0 for no limit |

`ITL5` is not a limit on the sum of Newton iterations. A TR-BDF2 step has
two Newton stages, each bounded by `ITL4`. Options take numeric values
such as `.OPTIONS RELTOL=1e-4 VNTOL=1e-7 ITL4=40`, with scale factors as
element values take them (`VNTOL=100n`). Tightening `RELTOL` cannot replace a time-step
study or activate LTE control in the CLI.

## Adaptive stepping in the library

For measured step counts, solve times and waveform errors on the same circuit, see the [RC cost and accuracy comparison](SOLVER_ALGORITHMS.md#measure-cost-and-accuracy-on-the-same-rc-circuit).

In C++, adaptive stepping is enabled through `SimulationConfig`; in a
netlist, `.OPTIONS ADAPTIVE_STEP=1` sets `use_adaptive_timestep=true`,
and enables `LTE_RELTOL` and `ERROR_EST`. `MAXORD` applies only to automatic
order selection. The selector implements orders 1 through 3 even though the
parser accepts higher limits.

This complete API example was compiled against the existing library and
run on the discharge netlist above. Link it with `kirimaspice_lib` using the
project's build configuration. It enables automatic startup/order selection
with orders up to 2, the default: BE, then BDF2.

```cpp
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"
#include <iostream>

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    kirimaspice::parser::NetlistParser parser;
    auto parsed = parser.parse_file(argv[1]);
    parsed.circuit->expand_all_subcircuits();
    auto config = parsed.config;
    config.transient.use_adaptive_timestep = true;
    config.transient.adaptive_order = true;
    config.transient.max_order = 2;
    config.transient.method = kirimaspice::IntegrationMethod::GEAR2;
    config.transient.initial_step = 1e-6;
    config.transient.max_step = 1e-5;
    config.transient.min_step = 1e-12;
    kirimaspice::solvers::TransientSolver solver(*parsed.circuit, config);
    auto result = solver.solve(config.transient.start_time,
                               config.transient.end_time,
                               config.transient.initial_step);
    if (result.status != kirimaspice::ConvergenceStatus::SUCCESS) return 1;
    const auto out = parsed.circuit->get_node_id("out");
    if (out == kirimaspice::NODE_GND) return 2;
    for (const auto& point : result.timepoints) {
        std::cout << point.time << ',' << point.node_voltages.at(out - 1) << '\n';
    }
}
```

The circuit must outlive the solver, which holds a reference to it. The
configuration is copied when the solver is constructed. Each run starts with
empty step and prediction histories.
Always inspect `result.status` before consuming `timepoints`.

When configuring C++ directly, set `adaptive_order=false` alongside
`method` to keep the named formula on adaptive steps. The netlist parser
does this for every explicit method except `auto`. With `adaptive_order=true`
(the C++ default), order 2 normally selects BDF2, or trapezoidal when
`prefer_trapezoidal=true`. Only accepted steps count toward startup.
At `60c52d5` in the discharge example above, fixed-order
adaptive GEAR2 reached 1 ms with 0.367868 V (analytic value 0.367879 V).

```mermaid
flowchart TD
    A["Trial step and formula"] --> B["Embedded comparison, predictor-corrector or both"]
    B --> C["Normalize the errors of the node voltages and of the charges"]
    C --> D{"LTE ≤ TRTOL?"}
    D -->|yes| E["Accept the full-step solution and advance time"]
    E --> F["Propose next step and update order if automatic"]
    F --> A
    D -->|no| G["Restore device states and reduce step"]
    G --> A
```

The default `ERROR_EST=pc` compares the solution with a prediction, a parabola
through the last three points (a line for BE), and takes the error of the
formula in use from their distance. The `physical` setting compares a reference
solution of lower order with the full-step solution (embedded comparison), and
so does the first step after startup or a breakpoint in every setting. The
`combined` setting makes both comparisons and takes the larger estimate. This choice affects the
[solve count per trial](SOLVER_ALGORITHMS.md#estimate-the-error-and-decide-on-a-step).

Whenever such a trial uses BE, the
embedded estimate compares a full BE step with two half steps. It doubles the normalized difference and keeps the full step
on acceptance. The normalized voltage difference is

```text
max over node voltages of
|V_high - V_low| / (lte_abstol + lte_reltol * max(|V_high|, |V_low|))
```

![For a 1 V RC charge with a 1 ms time constant, one 10 µs step gives 9.90099 mV and two 5 µs steps give 9.92550 mV. The normalized estimate is 4.486. TRTOL=7 accepts the full step. TRTOL=1 retries from zero time.](figures/be-step-doubling.svg)

MNA branch currents are not part of that voltage estimate. The charges of the
capacitances and the fluxes of the inductors are judged beside it, with SPICE's
tolerance of a charge and `CHGTOL`
([rule](SOLVER_ALGORITHMS.md#estimate-the-error-and-decide-on-a-step)).
Transmission lines hold waves instead of charges and limit the step by their
delay.

Defaults are `lte_abstol=1e-6`, `lte_reltol=1e-3`, `trtol=7` and
`chgtol=1e-14`. A step is accepted when its normalized estimate is at most
`TRTOL`; the step proposal aims at an estimate of 1, or of `TRTOL` when
that is smaller, so that a rejected step is retried with a shorter one,
with a safety factor
and limited growth/shrinkage, then applies step bounds. A local estimate
does not bound the global error of a whole waveform. Device method
support and startup still require checks.

TR-BDF2 supports every `ERROR_EST`. Only accepted endpoints
feed the predictor, and the first of a segment is its breakpoint. An internal stage or a rejected trial never adds a
point. The [method tests](../tests/unit/test_transient_methods.cpp) also
check retries at a pulse edge and rollback after repeated D/A changes.

## Check accuracy

### Separate three sources of error

| Error | What to vary or inspect |
| --- | --- |
| Nonlinear/linear solve error | Newton tolerances, residuals, limiting and failure status |
| Time discretization error | Halve the step, compare methods, check amplitude/phase/energy |
| Device/model error | Parameter parsing, equations, charge/capacitance and method coverage |

A small Newton residual does not test the last two. An adaptive LTE
estimate does not establish that the device equations are physically
complete.

### Reproducible discharge study

Use the exact discharge deck above, add `.OPTIONS METHOD=<name>` before
`.tran`, and repeat with `TSTEP=10u`, `5u` and `2.5u`. Select the
**Transient Analysis** plot from the raw file. Compare `V(out)` at exactly
1 ms with `exp(-1)`. The table gives absolute errors in volts for all six
methods with v0.0.3 (2026-12-26); `4959c20` on Linux x86-64 gave the same digits.

| Method | 10 microseconds | 5 microseconds | 2.5 microseconds | Reduction when halved |
| --- | --- | --- | --- | --- |
| `euler` | `1.83177e-3` | `9.17787e-4` | `4.59371e-4` | About 2 |
| `trap` | `1.52375e-5` | `3.82066e-6` | `9.56587e-7` | About 4 |
| `gear` | `3.38212e-5` | `8.44250e-6` | `2.10911e-6` | About 4 |
| `gear3` | `2.60034e-5` | `6.52907e-6` | `1.63578e-6` | About 4, including startup |
| `ndf2` | `2.07137e-5` | `5.18644e-6` | `1.29762e-6` | About 4 |
| `tr_bdf2` | `1.67985e-5` | `4.21301e-6` | `1.05494e-6` | About 4 for this source-free decay |

An observed order can be estimated as
`p = log2(error(h) / error(h/2))`. NDF2 gives 1.998 from 10 to 5 µs and
1.999 from 5 to 2.5 µs. These orders apply to this circuit, time and startup.

### A time-dependent source exposes a different limit

Use this ramp, with `TSTEP` changed between runs:

```spice
RC ramp
V1 in 0 PWL(0 0 1m 1)
R1 in out 1k
C1 out 0 1u
.OPTIONS METHOD=tr_bdf2
.tran 10u 1m
.end
```

Over this interval, the exact solution is
`V(out,t) = t/tau - 1 + exp(-t/tau)` volts, with `tau=1 ms`.
At 1 ms it is again `exp(-1)` volts.

| Step | TR-BDF2 absolute error at 1 ms |
| --- | --- |
| 10 microseconds | `1.67985e-5 V` |
| 5 microseconds | `4.21301e-6 V` |
| 2.5 microseconds | `1.05494e-6 V` |

The error drops by about 4 when the step is halved, second-order
behaviour. Until commit `d251cbd` both stages took the sources at the end
of the step, and this ramp gave `9.36316e-4 V`, `4.65525e-4 V` and
`2.32098e-4 V`, an error that halved with the step. With v0.0.3 all six methods match
the discharge errors to the digits shown.

### Apply the same procedure to a real circuit

1. Record the commit, netlist, model parameters, temperature, initial
   conditions and output format. First establish the expected initial DC
   or UIC state.
2. Run at `h`, `h/2`, and `h/4`. Check all return statuses and actual time
   grids. Compare at common physical times, interpolating deliberately
   when grids differ; do not compare row numbers.
3. Measure what matters: peak voltage/current, rise time, settling,
   oscillation amplitude and phase, and average power. For LC networks,
   inspect `C V^2/2 + L I^2/2` with any required mutual-energy terms;
   allow for physical sources and losses.
4. Tighten Newton tolerances separately. If halving `h` no longer helps,
   inspect model/parameter coverage and solve tolerances rather than
   assuming a method's nominal order.
5. For a reference comparison, record the other simulator's actual version
   and align models, parameters, temperature, sources and initial state.
   Different output interpolation must not be mistaken for solve error.

The numbers in this section use analytic solutions, not another simulator
as an oracle. They do not establish a universal recommended step size.

## Device model limits

A ✓ means the term follows the method passed by the solver. BE means the
term always uses backward Euler. A dash (—) means the transient model omits
the term. [Startup and restart rules](#integration-methods) still apply.
The table describes the implementation. It gives no accuracy guarantee for a circuit.

| Device and term | BE | TRAP | BDF2 | BDF3 | NDF2 | TR-BDF2 |
| --- | :---: | :---: | :---: | :---: | :---: | :---: |
| `C`, `L`, mutual inductance `K` | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ |
| Diode, BSIM3, BSIM4 and IGBT capacitances or charges | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ |
| JFET, SiC MOSFET, GaN HEMT, VDMOS (both models), FinFET and MESFET capacitances | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ |
| `ddt()` and integrals of a behavioural source, `C=`, `Q=` and `L=` with an expression | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ |
| BJT junction charges, and `QCO` of `<name>#rco` | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ |
| BJT excess phase (`TF > 0` and `PTF > 0`) | BE | BE | BE | BE | BE | BE |
| Level-1 and level-3 MOSFET gate overlaps | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ |
| Level-1 and level-3 MOSFET bulk junction charges | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ |
| Level-1 and level-3 MOSFET intrinsic gate capacitance from `TOX` | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ |

The model details below identify the quantities integrated and the limitations.

| Device/path | Relevant transient behaviour or limitation |
| --- | --- |
| Discrete `C`, `L` | BE, trapezoidal, BDF2, BDF3, NDF2 and TR-BDF2 companions from `device_utils::capacitor_companion`, the inductor's from its dual `inductor_companion` |
| Mutual inductance | Accepted after inductors; inductors that two or more `K` lines couple among themselves take the inverse of their whole inductance matrix (`MutualInductance::CoupledGroup`); a single pair at `k = 1` keeps the magnetizing inductance |
| Diode | A card sets `CJO`, `VJ`, `M`, `FC` and `TT`, so the capacitance (junction and diffusion) depends on the voltage; the selected method integrates its charge, of the depletion layer and `TT` times the current; with `VP` the latter follows the current with a delay, as the charge of the node `<name>#qp` |
| BJT | Junction charges use the selected method. With TR-BDF2 the excess-phase calculation takes one backward Euler step over each stage interval. |
| JFET, level 1 | Gate junction capacitances through `device_utils::CapacitorHistory`, by the chosen method |
| JFET, level 2 | The change of the gate charge over a step goes to the two branches as in the MESFET. The selected method integrates both, `CDS`, and the averages over `TAUG` and `TAUD`, which are nodes of the circuit |
| Level-1 and level-3 MOSFETs | Overlaps set by `CGSO`, `CGDO` and `CGBO` use the shared integration rule through `GateOverlapHistory`. At each Newton iteration both stamp the bulk–drain and bulk–source diode currents. The selected method integrates the depletion charge of each junction. Meyer's gate capacitances from `TOX` (level 1 without `TOX` has none) go through `MeyerGateHistory`: over a step, the charge of each branch grows by the mean of the capacitances at both ends times the change of its voltage, and the selected method integrates that charge. |
| BSIM3 | The selected method integrates the charge of each terminal, of the channel for `CAPMOD` 0 to 3, the overlaps, the fringes and the junctions |
| BSIM4 | `CAPMOD=0/1/2` compute intrinsic terminal charges for their respective models. The selected method integrates these charges. Overlap, fringe and junction capacitances use the shared capacitor helper. |
| SiC, GaN, FinFET | Capacitances through `device_utils::CapacitorHistory`, by the chosen method |
| MESFET | `CDS` as above. The change of Statz's gate charge over a step goes to the gate–source and gate–drain branches, to each the part along its own voltage, and the selected method integrates both |
| `VDMOS` card | The charges of `CGS` and `CGD`, `CGD` integrated over its voltage, through `device_utils::CapacitorHistory`, by the chosen method; the body diode as the diode |
| `THERMAL` of a `VDMOS` or a diode | The selected method integrates the heat capacity `CTHJ` or `CTH0` at the node of the junction, and the charges of the device at its temperature |
| VDMOS, `LEVEL=20` | `CDS` as above. `CGS` and the `CGD` that depends on the drain–source voltage go through `MeyerGateHistory`, as Meyer's capacitances do |
| IGBT | `CGE` and `CCE` through the shared capacitor helper for every method; the tail is the stored-carrier current, a lag of `TAU` behind the channel current, integrated exactly between accepted points |
| Switches `S`, `W` | A step has one state from its start to its end, so it ends where a switch turns (`Device::switched_at`, `TransientSolver::retry_at_switching`); the integration starts again there |
| Integrals and delays of a behavioural source | An integral has the history of a capacitor, with its argument as the derivative. A step ends where the condition of its reset passes 0.5 (`Device::threshold_at`, `TransientSolver::retry_at_threshold`); the integral goes back in a step of 2e-5 of the longest, and the integration starts again on both sides (`TransientSolver::follow_jumps`). A delay reads its argument as a [line](#waves-on-transmission-lines) its waves, without a limit of the step |
| SCR, TRIAC | No capacitance; their history is the latch, which their stamps set and clear, and a step given up restores it with the rest of their state |
| `A` bridges | Only in a mixed-signal session ([MIXED_SIGNAL](MIXED_SIGNAL.md)); the CLI rejects a netlist with one |
| Lossless transmission line | The step is no longer than `TD` (`Device::max_time_step`). Where a corner of a wave arrives, a time point is added ([below](#waves-on-transmission-lines)) |
| Lossy transmission line | The convolutions of the telegrapher's equations, exact for voltages and waves that are straight between the time points, whatever the method: the line's responses are sums of exponentials, so the work grows with the number of steps and not with its square. The step is no longer than `TD`, with points where corners arrive as for the lossless line; the history starts from the operating point |
| `E`, `G` with `FREQ` | A filter fitted to the table ([rules](REFERENCE_MANUAL.md#a-table-in-the-transient)), exact for an input that is straight between points, with every method. With a delay taken out of the table the step is no longer than it |

For each MOSFET level, the [overlap test](../tests/scripts/test_cli_analyses.py)
(`check_transient_overlaps`) covers the six methods by comparing gate voltage
with a model overlap and with an equivalent external 1 pF capacitor.
The [BJT test](../tests/unit/test_bjt_gummel_poon.cpp)
(`ForwardPhaseUsesBothStageIntervalsAndRollsBack`) checks the stage intervals
and state restoration on retry for excess phase.

At `4959c20` we compared a diode with a capacitor. With nearly
constant `CJO=1e-6`, `M=1e-8`, a 1 kohm resistor and a 0 to -1 V linear
ramp over 1 ms, the final node voltages at `h=10 us` are `-0.369711 V`
with BE, `-0.367895 V` with the trapezoidal rule, `-0.367913 V` with
BDF2, `-0.367905 V` with BDF3, `-0.367900 V` with NDF2 and `-0.367896 V`
with TR-BDF2. They agree to the digits shown with a 1 µF capacitor in its
place. The constant-capacitance RC limit is
`-exp(-1) V`. Until commits `b9f980a` and `514ec66` the diode wrote its
own companion, and the trapezoidal rule gave `-0.569003 V` and TR-BDF2
`-0.500217 V`: changing the solver option alone cannot establish model
accuracy.

For broader model limits see [KNOWN_ISSUES](../KNOWN_ISSUES.md). This table
is not an exhaustive validation of every device.

### Waves on transmission lines

`T` and `O` read the wave that left the other end `TD` earlier from the accepted
points, in a straight line between two of them. A corner of the wave is kept
only when a point lies on it, so the solver adds a point where a corner
arrives:

- A corner starts where slopes jump: at time 0, at a corner of a source, where
  a switch turns, where the host changes an input, and where another corner
  arrives, and on both sides of the reset of an
  [integral](REFERENCE_MANUAL.md#integrals-and-delays). So reflections, and lines after one another,
  are followed.
- A point is added when the wave without it would miss more than
  `RELTOL` · |wave| + `VNTOL`. Reflections that die out need no more points.
- The integration goes on there and does not start again. In a test with 5 pF at
  the far end, a start with backward Euler at each arrival made the largest
  error eight times as large.
- The points come between those of the grid, and are in the output. They do not
  count for `ITL5`. With `TD` a whole number of steps there are none, but for the
  edge of a jump.
- Under `UIC` a source that is on at time 0 sends a jump into the line. The first
  step is then 2·10<sup>−5</sup> of a step long, and the edge stays that steep at
  each arrival, with a point on both its ends. A source with a rise time makes no
  jump.

| 10 Ω, line of 10.03 ns, 1 kΩ; steps and edges of 0.1 ns | Largest error of a 1 V pulse, before | Now |
| --- | --- | --- |
| `T`, `Z0=50` | 0.23 V | 9·10<sup>−10</sup> V |
| `O`, 50 Ω, `R=5` | 0.17 V | 1.3·10<sup>−4</sup> V |

The errors are against the exact response (run on 2026-12-25). What is left
for `O` is on the edge itself: a wave with loss is not quite straight within a
step.

| 1 V on at time 0 under `UIC`, `T` with `Z0=50` and `TD=1.03n` | Largest error, before | Now |
| --- | --- | --- |
| 10 Ω and 1 kΩ, steps of 0.1 ns | 0.63 V | 2·10<sup>−10</sup> V |
| 50 Ω and 20 pF, steps of 0.05 ns | 0.024 V | 8·10<sup>−5</sup> V |

## Read and measure the output

| Output | Suitable use and limits |
| --- | --- |
| Console table | Only with `.PRINT TRAN`: time and the listed `v()` and `i()` signals, with 6 digits; the values of `.MEASURE TRAN` follow it |
| ASCII/binary raw | Preserve accepted timepoints and source branch currents; use for numerical comparisons |
| WAV | Interpolated audio-rate samples, with voltages clipped to the audio range of -1 to +1; use for listening |

Raw variables omit ground. Branch-current variables cover voltage-defined
sources; they are not an automatic list of every resistor, capacitor and
inductor current. The positive source-current direction is from its
positive terminal to its negative terminal. A voltage source delivering
power to the RC example therefore has negative current.

Raw files can contain several plots. `.OP`, other requested analyses and
temperature runs can add plots. Select by
`Plotname: Transient Analysis` and the intended run. The current
`parse_ascii_raw` helper in `tools/kirimaspice_pyapi.py` reads only the first plot;
when the netlist also has `.OP` or `.DC`, that plot comes first and is
read instead of the transient. Do not assume that a raw file's first plot has
a time axis. A reader must also preserve the recorded times rather than
reconstructing a uniform grid from `TSTEP`.

The CLI prints a table of signals after a transient only when `.PRINT TRAN` requests one. `.SAVE` limits the raw files to its signals
(not the WAV file). After the table the CLI prints the measures of
`.MEASURE TRAN`, evaluated on all the signals of the retained points
(`measure::transient_measures`); compute other measurements from the
desired raw plot. `.FOUR` operates on the retained
transient points and needs sufficient data for its last-period analysis;
currents are supported there for independent voltage sources, not every
raw branch variable. Check its own messages: a successful transient status
alone does not establish successful Fourier postprocessing.

Each `.TEMP` run uses a new transient solver with that run's temperature.
Raw output may contain multiple runs. The solver keeps the recorded points in memory.
With [`--control=stdio`](RUN_CONTROL.md) and `--raw-binary-out` the host can also read the waveform as it grows. Steps advance sequentially;
optional parallel device stamping does not make time steps independent.

## Troubleshoot a run

| Symptom | Check first |
| --- | --- |
| No transient plot | Top-level `.TRAN`, command exit status, parser/solver log |
| Flat waveform | Initial operating point, waveform values, missing capacitance parameters, step size versus pulse width |
| Wrong initial voltage | UIC versus DC hold, `.IC V(` spelling, waveform-at-zero versus explicit DC |
| Too much damping or ringing | Step-size study and actual device integration method |
| Singular matrix | Inconsistent ideal voltage constraints, controlled sources that cancel a conductance and unsupported topology |
| Nonlinear failure | First failing time, limiting, model parameters, initial state and `ITL4` |
| Step-count exhaustion | `ITL5`, total interval including time before `TSTART`, repeated small accepted steps |
| Library rejection exhaustion | LTE settings, startup/order combination, minimum step and model history handling |
| Missing `time` in Python | First raw plot may be an operating point |
| Different results after changing `TSTART` | Its segment boundary adds a step |

Library status values include `SUCCESS`, `MAX_ITERATIONS`,
`SINGULAR_MATRIX`, `NUMERICAL_ERROR` and `TIMESTEP_TOO_SMALL`.
On failure, returned points may be partial. The CLI returns a nonzero
status for transient failure and does not write that transient as a
successful result. Output files from an earlier run may still exist;
use distinct output paths and inspect the current exit status.

Starting in v0.0.6, [`retryStep/1`](RUN_CONTROL.md#retrying-a-transient-step-that-did-not-converge) lets a host pause at the last accepted point when a transient step
hits `ITL4` after automatic recovery. Before `TSTART` the recorded point count is zero even as time advances.
The first retry uses the failed step size. Error control or switching may still change the accepted endpoint.
This pause excludes initial bias failures, `ITL5` exhaustion and singular matrices.

For a report, keep a minimal netlist, the full option set, the first
failing time, the actual step sequence, the build commit and the analytic
or versioned reference grounds. Follow the [validation plan](VALIDATION_PLAN.md)
when turning a finding into a regression test. A correction to existing
expected values needs human review under the project rules.

## Implementation and test map

| Location | What to inspect |
| --- | --- |
| [TransientSolver implementation](../src/solvers/transient_solver.cpp) · [`transient_integration.cpp`](../src/solvers/transient_integration.cpp) | `initialize_simulation`, `run_fixed_timestepping`, `run_adaptive_timestepping`, `solve_timestep`, `solve_timestep_tr_bdf2`, `check_convergence` |
| [TransientSolver API](../include/kirimaspice/solvers/transient_solver.hpp) | `TimePoint`, `TransientResult`, solver ownership and history members |
| [Configuration](../include/kirimaspice/core/types.hpp) | `SimulationConfig::Transient`, `IntegrationMethod`, `ErrorEstimation` |
| [Netlist parser](../src/parser/directives.cpp) · [`option_directives.cpp`](../src/parser/option_directives.cpp) | `parse_tran_directive`, `parse_options_directive`, nodal initial conditions and model parameters |
| [CLI](../src/main.cpp) | `run_analyses`, output routing and exit status |
| [`step_check.cpp`](../src/solvers/step_check.cpp) | `find_long_steps`: looks for waveforms that the fixed step is too long for ([rules](spec/FIXED_STEPS.md)) |
| [Transient session](../src/solvers/transient_session.cpp) | `TransientSession`: the fixed step one step at a time, with `commit` and `rollback`, for a mixed-signal host ([MIXED_SIGNAL](MIXED_SIGNAL.md)) |
| [Device interface](../include/kirimaspice/devices/device.hpp) | Stamping, state save/restore, acceptance and physical LTE hooks |
| [Shared device helpers](../include/kirimaspice/core/device_utils.hpp) | `capacitor_companion`, its dual `inductor_companion`, and method fallback |
| [Discrete capacitor](../src/devices/capacitor.cpp), [inductor](../src/devices/inductor.cpp) | Stored voltage/current history, and the companion taken from the shared helpers |
| [Transient tests](../tests/unit/test_transient_solver.cpp) | RC/RL solutions, initial states, endpoints, TSTART and retried source time |
| [Initial step tests](../tests/unit/test_initial_timestep_control.cpp) | Adaptive startup and step growth |
| [LTE tests](../tests/unit/test_lte_tolerance.cpp), [predictor/corrector tests](../tests/unit/test_predictor_corrector_lte.cpp) | Error estimator and tolerance behaviour in selected circuits |
| [State restore tests](../tests/unit/test_device_state_restore.cpp), [session tests](../tests/unit/test_transient_session.cpp) | A step given up leaves no history in the devices; commit, rollback and drives of a session |
| [Integration methods](../tests/unit/test_transient_methods.cpp), [TR-BDF2](../tests/unit/test_tr_bdf2_accuracy.cpp) | Named methods and `MAXORD`, NDF2 coefficients and order, TR-BDF2 stage time, retries and restarts |
| [Adaptive options](../tests/unit/test_transient_adaptive_option.cpp), [physical LTE](../tests/unit/test_adaptive_physical_lte.cpp) | Step growth, tolerances, charge and flux prediction |

After building the tests, run these suites to check integration methods and adaptive steps.

```sh
ctest --test-dir build -j4 --output-on-failure --no-tests=error \
  -R '^(TransientMethods|TransientTrBdf2|TransientAdaptive|TransientAdaptiveOption)\.'
```

**Earlier verification runs**

On 2026-11-15, the following targeted selection ran **74 tests: 74 passed,
0 failed, 0 skipped** at `0cb0ac3`. At `60c52d5` it selected 86 tests, and
with v0.0.3 it selects 94 (`ctest -N`); all of them passed on 2026-12-26:

```sh
ctest --test-dir build -j4 --output-on-failure \
  -R '^(TransientSolver|TransientTemperatureSweep|TransientAdaptive|InitialTimestepControlTest|LTEToleranceTest|PredictorCorrectorLTETest|MOSFET_[NP]_Transient|MOSFET_Transient|MutualInductanceTransient|SourceWaveforms)\.'
```

Separately, the documented CLI timing/accuracy experiments ran 38 netlists
at `0cb0ac3`: 30 discharge/ramp comparisons, three time-boundary probes,
the quickstart, two initialization variants, the explicit-DC/waveform
comparison and an intentional `ITL5` failure. The adaptive API example and
two-method diode probe were compiled and run. The ramp and diode errors
above illustrate the limits of that 74-test selection. On 2026-12-06 these
experiments, the diode probe with the five methods available then and the adaptive API
example were run again at `60c52d5`.

Since `2e68dfe`, the default CTest suite also compares all three BSIM4
inverter outputs against a stored ngspice-47 waveform. To run that
comparison alone:

```sh
ctest --test-dir build -R '^BSIM4Transient[.]InverterChain_MatchesNgspiceReference$' --output-on-failure
```

Mermaid blocks were checked for structure and translation consistency;
rendering in a Mermaid-capable viewer is **not confirmed**. To verify the
visual appearance, preview this file in such a viewer before publication.

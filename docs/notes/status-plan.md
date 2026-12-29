# kirimaspice development plan | Six open items in Status

[日本語](status-plan.ja.md) · [Documentation guide](../README.md) · [Development tasks](../../TODO.md)

**Proposal · 2026-12-29** · Measurements for the original five items use [`a306c03f`](https://github.com/kurochan001/kirimaspice/commit/a306c03f716178d2fcd5890cc809d87f6a698b51).
The English version takes precedence if the two versions differ.

The [README status chart](../../README.md#status) shows **140 of 146 tasks complete, with six open**.
Address issues affecting existing analyses first. Separate measurements from structural changes before adding features.
The [Verilog-A support plan through OSDI](verilog-a-osdi-plan.md) is tracked separately.
Its two entries below show scheduling only. Neither changes the number of open Status items.

| Order | Task | Decision or check | Open after completion |
|---|---|---|---:|
| 1 | [Default time step](#step) | Confirm the decision to retain fixed steps | 5 |
| 2 | [SCR and TRIAC operating points](#devices) | Equations below the holding current and when to commit the latch state | 4 |
| 3 | [Transient performance](#performance) | Accept the prototype or decide when to end the investigation | 3 |
| 4 | [Large files](#files) | Include the fifth file and approve moving existing tests | 2 |
| 5 | [OSDI module and DC analysis](#osdi-dc) (separate) | M0–M3 through the first voltage divider | 2 |
| 6 | [Periodic steady-state analysis (PSS)](#pss) | Initial scope, period input and convergence criteria | 1 |
| 7 | [HDF5 output](#hdf5) | Proposed format, build options and verification | 0 |
| 8 | [Extend OSDI support](#osdi-more) (separate) | M4–M7 accuracy by analysis and state restoration | 0 |

The counts assume no new tasks. [Known issues](../../KNOWN_ISSUES.md) are tracked separately.
This is a proposed order. Approve specifications, acceptance thresholds and dependencies separately for each item.

**Sequence.** Confirm the default step, then address the missing SCR and TRIAC operating points.
While the model equations await a decision, collect the transient baseline. The two ring benchmarks differed from
ngspice-47 by about 1% or less, so limit optimization to a trial that shares coefficient calculations.
Evaluate it before splitting files. Start with `circuit_graph.cpp` and `directives.cpp`,
where new devices and analysis directives will be added. Use DC to assess external model support
before moving to PSS. The first PSS release can be checked with built-in devices and binary raw
independently of OSDI and HDF5. Include the [validation plan](../VALIDATION_PLAN.md) checks for
reference comparisons and state restoration after failures in each applicable task.

**Recheck at `c6309599`.** All 502 timestamps and values matched for omitted and explicit fixed stepping.
Adaptive stepping recorded 40 points. Both SCR and TRIAC converged at 340 Ω and exited with code 1 at 360 Ω.
All 28 related existing tests passed. The performance figures below are from the original measurements.

<a id="step"></a>

## 1. Confirm the default time step

The [analysis task](../../TODO.md#2-analyses) is open. The [handoff](../../HANDOFF.md) records a decision
on December 24 to retain fixed steps and also lists the question as pending.
The [implementation](../../include/kirimaspice/core/types.hpp) and [tests](../../tests/unit/test_transient_adaptive_option.cpp)
both default to fixed steps.

In the [RC example](../../examples/rc_step.sp), replace the analysis line with `.tran 10u 5m 0 1m` and vary `ADAPTIVE_STEP`.

| Setting | Recorded points | Observation |
|---|---:|---|
| Omitted | 502 | The binary raw data section matches explicit fixed stepping byte for byte |
| `.OPTIONS ADAPTIVE_STEP=0` | 502 | Same times and values as the default |
| `.OPTIONS ADAPTIVE_STEP=1` | 40 | Adaptive stepping is active. The point count depends on the circuit |

**Recommendation.** Retain fixed steps by default and select adaptive steps with `1`.
Consider the [comparison across circuits](../TRANSIENT_ANALYSIS.md#fixed-or-adaptive-steps).

**Completion.** After maintainer confirmation, align the English and Japanese TODO and FAQ entries
and the handoff. Check the omitted, zero and one cases. Keep the separate limitations on adaptive accuracy.

<a id="devices"></a>

## 2. Define SCR and TRIAC behavior near the holding current

We reproduced the [known limitation](../../KNOWN_ISSUES.md#device-models) with a 5 V supply, 3 V breakover,
`IH=10m` and a grounded gate.

| Series resistance | SCR | TRIAC |
|---|---|---|
| 340 Ω | Converges at about 10.29 mA | Converges at about 10.29 mA |
| 360 Ω | Fails to converge, exit 1 | Fails to converge, exit 1 |

At 360 Ω the conducting equation yields a current below the holding current.
Blocking raises the voltage to the trigger condition.

1. Distinguish trial latch states from committed states in the [SCR](../../include/kirimaspice/devices/scr.hpp)
   and [TRIAC](../../src/devices/triac.cpp). Tabulate transitions for DC, transient steps, rejection and retry.
2. Prefer a model that defines an operating point below the holding current. Compare it with retaining the present
   model and diagnosing cases with no solution. Show the basis of the equations, limits and effect on existing results.
   Closing on diagnostics alone requires an agreed change to the original objective.
3. Test 340 Ω and 360 Ω, points just below, at and above the holding current, gate triggering, turn-off and both TRIAC polarities.
   Include an intermediate Newton iterate that crosses a threshold alone and a rejected transient step followed by a retry.

**Completion.** Match the values and transitions from the approved equations. Verify that a rejected step restores
the previous latch state. Compare the transient with a small fixed-step reference. Increasing the iteration limit alone is insufficient.

<a id="performance"></a>

## 3. Decide whether to adopt the transient optimization

The [21-stage ring](../../tests/benchmarks/ring_oscillator.py) ran to 5 ns at 1 ps per step on macOS arm64
with a Release build, one thread requested and binary raw output. After one warm-up per configuration,
we alternated the order of the programs over seven measured runs each. Times are median process CPU times
(user and system combined).

| Circuit | kirimaspice | ngspice-47 | Recorded points, respectively |
|---|---:|---:|---:|
| BSIM3 | 0.2429 s | 0.2448 s | 5,001 / 5,016 |
| BSIM4 | 0.3263 s | 0.3233 s | 5,001 / 5,016 |

The medians differ by about 1% or less in these two cases, with overlapping ranges. Evaluate the prototype
against the same kirimaspice build settings before the change. The [previous measurements and commands](../../KNOWN_ISSUES.md#analyses)
report minima. Keep those results separate from these medians.

1. Profile the repeated charge calculations in [BSIM3](../../src/devices/mosfet_bsim3.cpp) and
   [BSIM4](../../src/devices/mosfet_bsim4.cpp). Share coefficient calculations while preserving each terminal's charge, sign and history.
2. Alternate the two builds on six cases. Use both rings, both models in [logic at rest](../../tests/benchmarks/logic_at_rest.py)
   and the [RC ladder](../../tests/benchmarks/rc_ladder.py) with the last node or all signals saved. Report the median and spread.
3. Compare against tighter-tolerance waveforms. Check the sum of terminal currents, accepted points, iteration counts,
   fixed and adaptive stepping, history restoration after rejection and retries.

**Proposed thresholds.** Reduce median CPU time on the BSIM4 ring by at least 5%, confirm the gain on a repeat run,
avoid reproducible regressions above 3% on the other cases and pass the accuracy checks.

**Completion.** If adopted, record the implementation, timing and accuracy results.
If the benefit is small, leave the prototype out and keep the task open until the maintainer accepts the
investigation as complete. Record the next target if work continues.

<a id="files"></a>

## 4. Split large files by responsibility

The [source code task](../../TODO.md#6-source-code) lists the first four files. The fifth also exceeds 2,000 lines
and is proposed for inclusion. Choose boundaries by responsibility and dependencies.

| File | Lines | Candidate boundaries |
|---|---:|---|
| `tests/unit/test_parser.cpp` | 4,552 | Input syntax, control blocks and analysis directives. Move tests separately after approval |
| `src/parser/control_commands.cpp` | 3,888 | Variables and expressions, plots and I/O, command execution |
| `src/circuit/circuit_graph.cpp` | 2,598 | Nodes and connections, device construction |
| `src/parser/directives.cpp` | 2,028 | Analyses, options, measurements and output |
| `src/solvers/transient_solver.cpp` | 2,091 | Initialization and time integration. Keep rollback and retry logic shared between fixed and adaptive steps |

**Completion.** Split one file at a time. Compare CTest names and counts, existing expected values and representative
circuit outputs before and after each split. Exclude run-specific fields such as dates. Move existing tests in a separate
approved change. If the fifth file stays out of scope, document the reason and remaining work.

<a id="osdi-dc"></a>

## 5. Solve a first DC circuit with OSDI (tracked separately)

Limit initial integration to a divider and a diode to assess external model support early.
Follow [OSDI milestones](verilog-a-osdi-plan.md) M0–M2 for independent builds, loading and device evaluation,
then connect the module to the simulator in M3. First identify the ABI, compiler and way to select trusted models.
If setting up the external environment takes longer, move ahead with PSS.

**Completion.** Reproduce 1.65 V and a branch current magnitude of 1.65 mA in the divider,
verify the diode DC sweep and pass regression tests with the module disabled.

<a id="pss"></a>

## 6. Add periodic steady-state analysis (PSS)

**Proposed first release.** Start with driven circuits whose period `T` is known. Integrate one period
with the transient solver and use shooting to find an initial state that repeats at the end of the period.
The simulator does not yet implement `.PSS`.

1. **Driven analysis.** Propose syntax, period input, supported devices, waveform output and iteration limits.
   Define the state passed between periods, including capacitor voltages, inductor currents and internal device
   states. Compare states at the same phase. Specify absolute and relative tolerances for voltages and currents.
2. **Convergence and speed.** Evaluate Newton corrections to reduce the difference between the final and initial
   states. Distinguish these corrections from Newton iterations within each transient step.
   Record iteration counts, transient step counts and elapsed time.

**Proposed completion criteria.** After approval of the specification and expected values, verify the following.

- Compare an RC circuit driven by a square wave with the analytic charging and discharging solution.
  Advance the computed state for one more period and check that every state returns within tolerance.
- For the [buck converter](../../examples/buck_converter.sp) at 100 kHz (10 µs period), establish periodic
  operation in a long `.TRAN` run. Compare mean output voltage and peak-to-peak inductor current over one
  period starting at the same phase in both analyses.
- Report invalid periods, unsupported devices and iteration limits separately. Never present an unconverged
  waveform as a periodic solution. Preserve existing `.TRAN` results and provide manuals and examples in both languages.

**Possible follow-ups.** Consider the following in order after evaluating the first release.
These extensions are outside its completion criteria and the current task count.

3. Solve for the unknown period and initial state of an autonomous oscillator with a phase condition.
4. Consider periodic small-signal analysis (PAC) around the periodic solution.
5. Consider periodic noise analysis (PNoise).

<a id="hdf5"></a>

## 7. Decide whether to adopt HDF5 output

Development builds have [removed SSF output](ssf-migration.md). Use binary raw for saving and live display.
The [HDF5 proposal](hdf5-output.md) is under review. This item stays open after SSF removal.

**Completion.** After approval of the specification and dependency, implement the writer and independently
read back all plots of operating points, DC sweeps, transients and noise. Check −50 pA, 0.3 ns steps,
adaptive steps, descending and nested DC sweeps, repeated runs and partial reads.
If the proposal is declined, record the reason and decide how to close this item.

<a id="osdi-more"></a>

## 8. Extend OSDI support by analysis (tracked separately)

Use M3 results to proceed to [OSDI milestones](verilog-a-osdi-plan.md) M4 (AC) and M5 (transient).
Verify state restoration on step rejection in M5 before testing rollback and replay in M6 (mixed-signal).
DC comparisons for practical models in M7 can start immediately after M3.
Record results separately for each analysis, including noise.

## Record completion

[CI for the original five items at the baseline](https://github.com/kurochan001/kirimaspice/actions/runs/52428190701) passed, as did 38 related
local tests. The reproduction cases above identify additional checks.

1. For each item, document the symptom, basis, expected result and verification method. Follow the
   [project rules](../../AGENTS.md) for approval of diffs affecting specifications, published wording or existing tests.
2. Record the evidence. Commit any approved change to existing expected values separately from the implementation and give its reason.
3. When the criteria are met, update both TODO files and remove only the resolved entries from KNOWN_ISSUES.
   Update the relevant guides and regenerate both charts with `python3 tools/progress_figure.py YYYY-MM-DD` using the update date.
4. Run `python3 tools/local_ci.py` and check document links. After an authorized push, verify GCC, Clang and history checks on GitHub.

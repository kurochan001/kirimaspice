# kirimaspice development plan | Six tasks from the status chart

[日本語](status-plan.ja.md) · [Documentation guide](../README.md) · [Development tasks](../../TODO.md)

**Proposal · 2026-12-29** · Measurements for the original five items use [`a306c03f`](https://github.com/kurochan001/kirimaspice/commit/a306c03f716178d2fcd5890cc809d87f6a698b51).
The English version takes precedence if the two versions differ.

The [README status chart](../../README.md#status) shows **144 of 146 tasks complete, with two open**.
Address issues affecting existing analyses first. Separate measurements from structural changes before adding features.
The [Verilog-A support plan through OSDI](verilog-a-osdi-plan.md) is tracked separately.
Its two entries below show scheduling only. Neither changes the number of open Status items.

| Order | Task | Decision or check | Open after completion |
|---|---|---|---:|
| 1 | [Default time step](#step) | Done. Fixed steps remain the default. | 5 |
| 2 | [SCR and TRIAC operating points](#devices) | Done. The transition covers the gap and the latch commits on acceptance. | 4 |
| 3 | [Transient performance](#performance) | Done. The prototype missed the timing criteria. | 3 |
| 4 | [Large files](#files) | Done. All five files were split. | 2 |
| 5 | [OSDI module and DC analysis](#osdi-dc) (separate) | M0–M3 through the first voltage divider | 2 |
| 6 | [Periodic steady-state analysis (PSS)](#pss) | Initial scope, period input and convergence criteria | 1 |
| 7 | [HDF5 output](#hdf5) | Proposed format, build options and verification | 0 |
| 8 | [Extend OSDI support](#osdi-more) (separate) | M4–M7 accuracy by analysis and state restoration | 0 |

The counts assume no new tasks. [Known issues](../../KNOWN_ISSUES.md) are tracked separately.
This is a proposed order. Approve specifications, acceptance thresholds and dependencies separately for each item.

**Sequence.** The first four tasks are complete. Use DC to assess external model support
before moving to PSS. The first PSS release can be checked with built-in devices and binary raw
independently of OSDI and HDF5. Include the [validation plan](../VALIDATION_PLAN.md) checks for
reference comparisons and state restoration after failures in each applicable task.

**Recheck at `c6309599`.** All 502 timestamps and values matched for omitted and explicit fixed stepping.
Adaptive stepping recorded 40 points. Both SCR and TRIAC converged at 340 Ω and exited with code 1 at 360 Ω.
All 28 related existing tests passed. The performance figures below are from the original measurements.

<a id="step"></a>

## 1. Confirm the default time step

The [analysis task](../../TODO.md#2-analyses) is complete. The [handoff](../../HANDOFF.md) records the decision to retain fixed steps.
The [implementation](../../include/kirimaspice/core/types.hpp) and [tests](../../tests/unit/test_transient_adaptive_option.cpp)
both default to fixed steps.

In the [RC example](../../examples/rc_step.sp), replace the analysis line with `.tran 10u 5m 0 1m` and vary `ADAPTIVE_STEP`.

| Setting | Recorded points | Observation |
|---|---:|---|
| Omitted | 502 | The binary raw data section matches explicit fixed stepping byte for byte |
| `.OPTIONS ADAPTIVE_STEP=0` | 502 | Same times and values as the default |
| `.OPTIONS ADAPTIVE_STEP=1` | 40 | Adaptive stepping is active. The point count depends on the circuit |

**Decision.** Retain fixed steps by default and select adaptive steps with `1`.
See the [comparison across circuits](../TRANSIENT_ANALYSIS.md#fixed-or-adaptive-steps).

**Verification.** The three cases above were reproduced on 2026-12-30 at `bfbc6b30`. All five
`TransientAdaptiveOption` tests passed. The limitations on adaptive accuracy still apply.

<a id="devices"></a>

## 2. SCR and TRIAC behavior near the holding current

The [static model](../spec/THYRISTOR.md) joins breakover and holding with a straight line.
Previously a grounded gate, 5 V supply, 3 V breakover and 360 Ω series resistor
gave no operating point. Blocking reached breakover and conduction fell below
`IH=10m`. The new region provides a solution without raising the iteration limit.

| Series resistance | Current magnitude for SCR and both TRIAC directions | Region |
|---|---:|---|
| 340 Ω | 10.29109 mA | On |
| 349.9 Ω | 10 mA | Holding point |
| 360 Ω | 9.51928 mA | Transition |

**Verification.** The [tests](../../tests/unit/test_thyristor.cpp) check the load line on either side
of the holding point, AC slope, noise, polarity reversal, gate thresholds and turn-off.
An intermediate Newton iterate cannot set the latch. A rejected step and retry agree
at the same times with a 0.25 µs fixed-step run. The [phase control example](../DEVICE_MODELS.md)
retained all 2,007 timestamps and values. See the [limits of the model](../../KNOWN_ISSUES.md#device-models).

<a id="performance"></a>

## 3. Measuring shared integration coefficients

The [21-stage ring](../../tests/benchmarks/ring_oscillator.py) ran to 5 ns at 1 ps per step on macOS arm64
with a Release build, one thread requested and binary raw output. After one warm-up per configuration,
we alternated the order of the programs over seven measured runs each. Times are median process CPU times
(user and system combined).

| Circuit | kirimaspice | ngspice-47 | Recorded points, respectively |
|---|---:|---:|---:|
| BSIM3 | 0.2429 s | 0.2448 s | 5,001 / 5,016 |
| BSIM4 | 0.3263 s | 0.3233 s | 5,001 / 5,016 |

The two medians differ by about 1% or less, with overlapping ranges.
The [earlier measurements and commands](../../KNOWN_ISSUES.md#analyses) use minima.

### Trial on 2026-12-30

We compared `57c75c89` with a prototype that prepared the time integration coefficients
once for all unit-scale charges in each transistor stamp and acceptance. Each terminal kept its
own sign, samples and current. Linear capacitances used their own scale. A 4 s profile of
the unmodified BSIM4 ring (stop time extended to 150 ns) placed 83 of 3,261 samples in
`capacitor_companion`. Inlined work can appear under its caller.

Both builds used Apple Clang 21, Release, macOS arm64, one thread requested and binary raw.
Each round used the warm-up and seven alternating runs above. We reversed the starting order
in the second round. The numbers are CPU seconds, median [minimum, maximum].
A positive change means a longer run.

| Circuit | Round | Original | Prototype | Change |
|---|---:|---:|---:|---:|
| BSIM4 ring | 1 | 0.18479 [0.18447,0.19165] | 0.18642 [0.18547,0.18844] | +0.88% |
| BSIM4 ring | 2 | 0.18523 [0.18449,0.19872] | 0.18770 [0.18609,0.20557] | +1.33% |
| BSIM3 ring | 1 | 0.13448 [0.13349,0.14176] | 0.13393 [0.13286,0.13431] | -0.41% |
| BSIM3 ring | 2 | 0.13393 [0.13308,0.14038] | 0.13364 [0.13242,0.13415] | -0.22% |
| BSIM4 at rest | 1 | 0.18299 [0.18266,0.18486] | 0.18450 [0.18418,0.18535] | +0.83% |
| BSIM4 at rest | 2 | 0.18252 [0.18206,0.18406] | 0.18500 [0.18384,0.19326] | +1.36% |
| BSIM3 at rest | 1 | 0.14094 [0.13965,0.14133] | 0.14046 [0.13974,0.14066] | -0.34% |
| BSIM3 at rest | 2 | 0.14082 [0.13985,0.15888] | 0.14209 [0.13971,0.15372] | +0.90% |
| RC last node | 1 | 0.05514 [0.05447,0.05569] | 0.05839 [0.05717,0.05851] | +5.89% |
| RC last node | 2 | 0.05574 [0.05532,0.05810] | 0.05817 [0.05733,0.05994] | +4.35% |
| RC all signals | 1 | 0.05699 [0.05588,0.05869] | 0.05968 [0.05937,0.06007] | +4.71% |
| RC all signals | 2 | 0.05643 [0.05572,0.05771] | 0.05884 [0.05849,0.06753] | +4.26% |

**Accuracy.** Both builds gave byte-identical time and sample data and equal iteration counts
on all six circuits. The fixed-step BSIM3 and BSIM4 rings took 5,788 and 6,205 iterations.
Against `RELTOL=1e-9`, peak differences in the saved voltage were 2.08 and 2.14 µV.
For the rings and [logic at rest](../../tests/benchmarks/logic_at_rest.py) the builds also matched
with the tighter tolerance and with adaptive stepping. Both retried the same 18 and 10 rejected
ring steps. With the benchmark cards, the absolute sum of four terminal currents stayed below
4.2 fA for both polarities under fixed and adaptive steps.

**Decision.** End this investigation and keep the current implementation. The BSIM4 ring missed
the 5% reduction in both rounds, and both [RC ladder](../../tests/benchmarks/rc_ladder.py)
cases exceeded the 3% regression limit twice. A future study could measure the cost of writing
transistor stamps separately from evaluating the device equations.

<a id="files"></a>

## 4. Split large files by responsibility

The [source code task](../../TODO.md#6-source-code) covered all five files over 2,000 lines.
Counts below are just before each split. Each row has its own commit.

| Original file | Lines | Responsibilities after the split |
|---|---:|---|
| `src/circuit/circuit_graph.cpp` | 2,598 | Registration and connections, semiconductor construction, other elements |
| `src/parser/directives.cpp` | 2,028 | Analyses and sweeps, options, measurements and output, optimization |
| `src/parser/control_commands.cpp` | 3,888 | Command execution, syntax, variables and plots, output and transforms |
| `src/solvers/transient_solver.cpp` | 2,099 | Initialization and step control, numerical integration. Both stepping modes still share rollback and retry logic |
| `tests/unit/test_parser.cpp` | 4,552 | Input, devices, directives and control blocks, all in the same executable |

**Verification.** At each split all 2,557 tests passed. The registered names and counts matched
after removing run-specific pointer addresses from parameter descriptions. All 189 parser test
bodies matched byte for byte. The raw data, printed results and data tables from 13 circuits
matched the pre-split build after excluding raw dates. The cases covered subcircuits, DC sweeps,
measurements, transmission lines, SCR phase control, fixed and adaptive rings and a control loop.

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

**Library available.** The [C++ interface](../PERIODIC_ANALYSIS.md) implements driven shooting
and the [initial specification](../spec/PSS.md). RC, RL, failure handling and the buck converter
have regression tests. The netlist directive `.PSS` and command-line waveform output remain open.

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

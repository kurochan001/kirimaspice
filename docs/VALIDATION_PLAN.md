# Validation improvement plan

[日本語](VALIDATION_PLAN.ja.md) · [Development](DEVELOPMENT.md) · [Known issues](../KNOWN_ISSUES.md)

**Status: working draft, recorded 2026-11-15; reviewed on 2026-12-06
against commit `60c52d5`.** This document preserves the
priorities discussed after the repository review, with completion criteria
and a starting point for the next session. The English version is the main
version; the Japanese version follows it.

The proposed direction is to limit new features while improving validation
of the existing implementation. This draft does not approve changes to
model specifications, existing expected values, the known-failure list,
dependencies, CI policy or published text. The approval rules remain in
[CLAUDE.md](../CLAUDE.md) and [AI_POLICY](spec/AI_POLICY.md).

## Starting point

The initial review build on 2026-11-15 was based on commit `75f8cb0` with uncommitted
review fixes, on macOS 27.2 arm64, GCC 16.2.0 and CMake 4.4.4. Running
`python3 tools/local_ci.py --jobs 8 --history` registered 1,276 tests:
1,246 passed, 7 failed with all 7 already listed as known failures,
22 skipped and 1 was disabled. Build, repository-content, history and SPDX
checks passed. These are local measurements of that working tree; other
platforms have not been checked again for these fixes.

The fixes cover sampled Monte Carlo parameters, parameter-sweep includes
and subcircuits, DC/AC boundaries and failure reporting, transfer-function
and Fourier boundaries, CLI/WAV validation, Python/REPL result handling,
and gaps in the repository history scan. The new regression cases are in
[test_analysis_edge_cases.cpp](../tests/unit/test_analysis_edge_cases.cpp)
and [test_tool_edge_cases.py](../tests/scripts/test_tool_edge_cases.py).
Passing them does not establish the accuracy of every device model.

At the time of recording, the implementation fixes are uncommitted.
Corrections to 22 documentation files, obsolete observations in 2
specification files, and a CI result-classification fix have been prepared
but have not been approved or applied. Check the actual working tree and
approval record before resuming; this paragraph is a dated snapshot.

## Priorities and completion criteria

Use this summary to locate the next task; the checklists below hold the
individual completion records. The fifth item applies throughout the work.

| Priority | Work | Completion evidence |
| --- | --- | --- |
| 1 | Review and preserve the fixes | commits, expected-value grounds and a local-CI summary |
| 2 | Reliable CI and reference comparisons | correct failure classification, executed comparisons and reasons for remaining exceptions |
| 3 | Verified scope from basic circuits to device models | analytic/reference checks with conditions and tolerances recorded |
| 4 | Equivalent paths and failure states | regression tests for matching results, restored state and propagated failures |
| 5 | A repeatable review process | reproduction, grounds, shared implementation fix and regression evidence for each issue |

### 1. Review and preserve the current fixes

- [ ] Review changes by purpose: analyses, CLI/output, Python tools and
  repository-content checks. Inspect the grounds of the regression tests
  as well as the implementation.
- [ ] Commit reviewed changes in small units with their regression tests
  and a record of the broken rule, its implementation point and the other
  paths using it, as required by CLAUDE.md. The review fixes were
  committed in `c53faa5`, `b24d060`, `bcbf92a`, `cb74f90` and `57de8e1`;
  whether each was reviewed by a person is not recorded here.
- [ ] Resolve the pending documentation, specification-observation and CI
  proposals through their required approval process.

Completion evidence: identifiable commits, the expected-value grounds and
a local-CI summary for the resulting revision. A push remains a separate
action requiring an explicit request.

### 2. Make CI outcomes and comparison coverage reliable

- [x] Fix CI classification so an unavailable test executable cannot be
  treated as a successful check. Done in `cef412f` (approved before
  committing): `tools/local_ci.py` fails on a test that CTest could not
  start, an unknown status, a missing or unreadable result file and a run
  without tests, removes an old result file first, and keeps skipped and
  disabled tests. `tests/scripts/test_tool_edge_cases.py` exercises the
  cases, except the removal of the old file. CI run 44613253295 after the
  push to `e8cc364` confirmed the forms: on Ubuntu 24.04 with CMake
  3.31.6, GCC 13.3.0 and clang 18.1.3, both jobs classified the file as
  expected. The totals were 1270 passed, 6 failed (all listed), 3 skipped,
  1 disabled, and no `did not run`. The third skip is
  `BSIM4ComprehensiveTest.NgspiceComparison`, which skips itself when
  ngspice is not installed. At the time, only Nightly installed it. The
  [regular CI jobs](../.github/workflows/ci.yml) now install ngspice too.
- [x] Restore the 20 reference comparisons. Done in `ebde192`, `810c728`
  and `5097fa0`: the tests read `validation/`, all 20 pass on Linux
  (x86-64) with clang 20.1.8 and with GCC 15.2.0, and CI run 44613253295
  passed them with GCC 13.3.0 and clang 18.1.3; other platforms are not
  confirmed. The phase
  mismatch of `MOSFET2StageAmplifierValidation.MatchesNgspice` was in the
  reference: its file held 0 V at every frequency, from a netlist whose
  transistors were cut off, and 11.7 degrees is the phase of the correct
  output. The simulator agrees with ngspice-45.2 and with the small-signal
  solution worked by hand within 3e-7 dB. The helper that reported 0 dB
  against a zero reference was corrected.
- [x] Restore six tests that depended on missing diode and BJT model files.
  `1a8a334` supplies project-owned test cards and `ae9a6a4` removes the
  six cases from the known-failure list.
- [x] Investigate the remaining CMOS near-zero assertion against the
  analytic solution and floating-point error. Done in `6088f8a`: the exact
  value is 0 V and -4.1e-25 V is roundoff; the lower bound now allows
  -1e-12 V, and the test leaves `tests/known_failures.txt`.
- [x] Restore the BSIM4 inverter-chain comparison. `1adca2a` records the
  ngspice-47 reference, `cf89994` implements the terminal-charge model,
  and `2e68dfe` enables the test. All three stages meet the 50 mV limit.
  The BSIM4 temperature test now runs against the committed
  ngspice-45.2 reference (commit `7f3bd69`); on Linux (x86-64) the model
  matches it within 0.65% (Vth), 2.41% (Ids) and 2.44% (Vdsat). The VDSAT
  branch test runs against values verified with ngspice-45.2 (commit
  `df3b036`).

Completion evidence: genuine failure/skip classification, comparisons that
execute, a reason and next action for each remaining exception, and
reproducible evidence for any discrepancy. Do not make a comparison pass
by silently loosening its tolerance or adding a known-failure exemption.

### 3. Establish a verified scope, starting with basic circuits

- [x] Check the voltage and signed branch current of resistive and RLC
  circuits in the ASCII and binary files of OP, DC, AC and transient runs.
- [x] Check a diode, NPN and PNP transistors and level 1 NMOS and PMOS at the biases below.
- [x] Repeat the analytic checks with ngspice 47. The 27 existing
  [reference files](../validation/README.md) also passed their comparison.
- [x] Record the conditions and absolute tolerances for these cases.

#### Results on macOS arm64, 2026-12-30

The two CTest cases use the equations below. These commands also run
ngspice 47 on the same flat circuits. Each program's results are checked
at its own time points. The included subcircuit and `.STEP` are tested
in kirimaspice alone.

```sh
python3 tests/scripts/test_linear_raw.py --binary build/kirimaspice --ngspice ngspice
python3 tests/scripts/test_device_bias.py --binary build/kirimaspice --ngspice ngspice
python3 tools/check_references.py
```

| Test | Conditions | Absolute limits |
| --- | --- | --- |
| `cli_linear_raw`, divider | 1 or 2 kΩ from a 3 V source to the output, 2 kΩ to ground. Sweep the injected current from −2 to 2 mA in 1 mA steps. For AC drive the two sources with 1 V at 90° and 2 mA at 0°, at 1, 2 and 3 Hz. Check the node equation, including the supply current. | 1e−10 V, 1e−13 A |
| `cli_linear_raw`, series RLC | 20 Ω, 1 mH and 1 µF. DC from −1 to 1 V, AC from 100 Hz to 100 kHz, three intervals per decade. The capacitor voltage for unit drive is 1/(1 + sRC + s²LC). | 1e−10 V, 1e−12 A |
| Same RLC, ramp | 0 to 1 V in 1 ns, then hold to 300 µs with a 100 ns output step. Average the step response over the rise time using poles −10000 ± 30000j per second. Check the capacitor voltage, inductor and source currents at every point. | 20 µV, 1 µA, current sum 1e−13 A |
| `cli_device_bias`, diode and bipolar | IS = 1e−14 A, unit emission coefficients, BF = 100, BR = 1. Sweep the forward bias from 0.45 to 0.70 V in 50 mV steps. For bipolar devices the collector bias magnitude is 0.70 V. Use 0.625 V for OP and AC. Check the exponential currents and their slopes, including the grounded substrate's DC shunt. | 1e−15 A for DC and constant bias, 1e−16 A for AC |
| `cli_device_bias`, level 1 MOS | W/L = 10 µm/1 µm, threshold magnitude 0.6 V, KP = 100 µA/V², GAMMA = 0, LAMBDA = 0.02/V. Sweep the gate bias magnitude from 0.4 to 1.6 V in 0.2 V steps at a drain bias magnitude of 0.6 V. Check the square law through cutoff, saturation and the linear region. Use 1.5 V for OP and AC. | Same current limits |

For the device cards, TEMP and TNOM are 27 °C, GMIN is 1e−12 S, RELTOL is
1e−9, ABSTOL is 1e−15 A and VNTOL is 1e−12 V. AC applies 1 mV in quadrature
at 1, 5.5 and 10 kHz. A separate case checks the [two-point sweep](../KNOWN_ISSUES.md).
The thermal voltage is 300.15 k/q. The checks use 1.380649e−23 J/K and
1.602176634e−19 C for kirimaspice, and 1.38064852e−23 J/K and 1.6021766208e−19 C
for ngspice 47. These cards omit stored charge. Their 2 µs transient
checks constant bias only. These results cover the listed circuits and conditions.


### 4. Check equivalent paths and failure states

- [x] Compare normal and fast Monte Carlo execution using identical
  sampled device values, and compare sequential and parallel execution
  where both modes exist. `test_monte_carlo_paths` compares the two
  paths run by run for resistor and Level1 KP variations (commit
  `97a4ba7`). Sequential and parallel now give the same samples for the
  same seed (commit `9b9c19f`); before the fix 19 of 20 runs differed
  between the two builds, and a test now checks the per-run seed. Since
  commit `c2b1c94` run k is seeded by `MonteCarloExecutor::run_seed(seed,
  k)`, a mix of the base seed and the run, not by seed + k, so two base
  seeds share no run (19 of 20 runs were shared by seeds 12345 and 12346
  before).
- [x] Compare the CLI with `analysis::run_netlist` for OP, DC, AC and
  transient results. `library_cli_paths` (`ae8f19ae`) runs the same 3 V
  divider both flat and in a subcircuit under a relative include. At each
  of two resistance settings it checks output voltage, signed source
  current, DC maximum, AC gain and transient mean to 1e−12 against the
  divider equation and 1e−14 between the two paths. Both report a
  missing sweep source.
- [x] Test boundaries and reuse. `test_analysis_edge_cases` covers a
  singular AC point, a missing source, an invalid output node, DC
  nonconvergence, a nonfinite device value, invalid grids and the
  [sweep contract](spec/SWEEP_RESULTS.md) (`dae05c9a`). An empty
  temperature list succeeds without producing results. A failed sweep
  cannot report full convergence or leave a previous branch current.
- [x] Check state after errors. A failed nested sweep restores the source.
  A transient temperature sweep interrupted on its second point restores
  the original resistance and succeeds on retry. The command-line
  checks (`67dc66c7`) reject temperatures at or below absolute zero
  before writing the first plot. The checks apply to these cases.

On 2026-12-31, `94cf1ba8` passed all 2,583 tests on macOS arm64 with Apple Clang 21,
OSDI and HDF5 enabled. To run the relevant checks in a configured build, use
`ctest --test-dir build -R 'library_cli_paths|BoundaryConditions|TemperatureSweepBoundaries|DCBranchCurrents|cli_(options|linear_raw|device_bias)' --output-on-failure`.

### 5. Make every future fix reviewable

Use the same sequence for each issue:

1. Write a minimal reproduction and record the observed failure.
2. Establish the expected result from a specification, analytic solution
   or reference run with its version recorded.
3. Fix the shared implementation of the rule, including its other callers.
4. Add a regression test, run the relevant checks and report remaining
   limitations.

Human review should focus on model meaning and the grounds of expected
values, as well as the code. Preserve the approval boundaries and commit
rules already defined in CLAUDE.md and AI_POLICY.

## Resume here

1. Read this plan, CLAUDE.md, AI_POLICY and KNOWN_ISSUES; inspect the current
   branch, working tree and approval record.
2. Check which review fixes and proposals have actually been applied. Start
   with the first incomplete priority. All items in priority 2 are complete;
   at `94cf1ba8`, `tests/known_failures.txt` has no entries.
   For current test counts, see the [README status](../README.md#status).
3. After meaningful changes, update completion markers with the commit,
   verification command and result, and record unresolved questions.
4. Before a requested push, run `python3 tools/local_ci.py` and attach its
   summary. Use `--history` when checking the full repository history.

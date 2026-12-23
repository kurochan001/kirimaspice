# Known issues

[日本語](KNOWN_ISSUES.ja.md) · This English text is the main version; the Japanese version follows it, and where they differ, this text holds.

This list holds what has been measured or read in the code. Measurements
were made on 2026-11-14 on macOS 27.2 (arm64) with GCC 16.2.0, CMake 4.4.4
and SuiteSparse 7.6.1 unless an entry says otherwise. On 2026-12-06 every
entry was checked against commit `60c52d5`, by a run or in the code and its
history; an entry whose result did not change keeps the date and commit of
its measurement. The runs at `60c52d5` used a Release build on macOS 27.2.1
(arm64) with GCC 16.2.0, CMake 4.4.4 and SuiteSparse 7.7.0.

The v0.0.0 notes below update the control commands, pole-zero limits and
device models changed since that review. Historical measurements apply
to their stated revisions. See the [preview notes](CHANGELOG.md).

## Tests

The [README status](README.md#status) gives the macOS test totals. The five
`ManufacturerModels.*` tests and `BJTModelTest.SimpleCommonEmitter`
use the diode and NPN example cards in [tests/models](tests/models).
The known-failure list is empty.

| Comparison | State | Reference |
| --- | --- | --- |
| BSIM4 temperature reference (1) | runs | reference from ngspice-45.2 is committed |
| BSIM4 VDSAT branch (1) | runs | reference verified with ngspice-45.2 |
| BSIM4 transient inverter chain (1) | runs | stored ngspice-47 waveform |
| Live ngspice comparison | conditional | runs only when ngspice is installed |

- `CMOS_Inverter.DCTransferCharacteristic_HighInput` used to require an output
  of at least 0 V and saw -4.1e-25 V on arm64, which is roundoff around the
  exact value of 0 V; its lower bound now allows -1e-12 V.
- The ngspice version used to make most of the reference data in
  `validation/` and `tests/validation/` is not recorded. Recorded examples include
  `validation/mosfet_2stage_amplifier_ac_ngspice.csv`, written by
  ngspice-45.2, and the inverter-chain reference described below. The twenty comparison tests that read `validation/` were
  skipped until their data paths were corrected; they have run since then
  on Linux (x86-64) with clang 20.1.8 and GCC 15.2.0, and CI run
  44613253295 passed them with GCC 13.3.0 and clang 18.1.3. At `60c52d5`
  they pass on macOS (arm64) too, where CTest skips no test; Windows is
  not confirmed. The decks that write the AC reference CSVs are in
  `validation/`. `tests/validation/diode_ac.cir` and
  `tests/validation/resistor_mesh_*.cir` write ngspice's output to `.dat`
  and `.txt` files, not to `validation/diode_ac_ngspice.csv` and
  `validation/resistor_mesh_*_dc.csv`. Those CSVs agree with ngspice-47's
  output of these decks: the diode's within 3·10<sup>−8</sup> (relative)
  at all 11 frequencies, and the five node voltages of each mesh, given to
  six digits, within 5·10<sup>−7</sup> V (run on 2026-12-06). Which
  version wrote the CSVs, and how they were made from that output, is not
  confirmed.
- `BSIM4TemperatureValidationTest.TemperatureSweepValidation` reads
  `tests/validation/bsim4_temperature_refs.json`, which
  `scripts/bench/generate_bsim4_temperature_refs.py` generated with
  ngspice-45.2. Threshold, saturation voltage, current, gm and gds agree
  with all seven digits of that reference.
- `BSIM4ComprehensiveTest.NgspiceComparison` runs `ngspice` and is skipped
  when ngspice is not installed. On macOS with ngspice-47 from Homebrew it
  runs and passes.
- `BSIM4ComprehensiveTest.VdsatBranchSelection` compares with the result of
  `validation/bsim4_vdsat_branch.cir`, id = 2.101601 A and
  vdsat = 0.841788 V. ngspice-45.2 and ngspice-47 give the same digits, and
  kirimaspice agrees with them.
- `BSIM4Transient.InverterChain_MatchesNgspiceReference` and the reference
  generator read the [same netlist](validation/bsim4_inv_chain.cir) (Gear,
  1 ps step, 10 ns duration). On macOS at `60c52d5`, the maximum absolute
  voltage errors against ngspice-47 were 2.51 mV at n1, 2.07 mV at n2
  and 2.39 mV at n3. The limit is 50 mV at each node.
- At commit `02261a2` on macOS, CTest had 1188 tests: 1158 passed, 22 were
  skipped (the twenty comparison tests, which looked for their data in the
  wrong directory then, `TemperatureSweepValidation` and
  `VdsatBranchSelection`), 7 failed and 1 was disabled.
- **`LTEToleranceTest.CHGTOL_TighterRequiresMoreSteps` compares two circuits
  at rest,** so it does not test `CHGTOL` ([analyses](#analyses)). It waits
  for a decision on what `CHGTOL` should do.
- **Some tests check little.** `MinimalBJTPhase` checks the sign of an
  amplifier's gain and that it is above 0.1; `BJTWithRbPhase` allows 0.1 V
  for an output of 0.47 V. The tests of the simplified BSIM3 mostly compare
  one current with another, not with a reference; BSIM3v3 is to replace that
  model.
- **CTest does not run 56 of the test programs.** They are benchmarks,
  debugging aids, and older validation programs of `tests/validation`. Some
  of the last do not check what they name: `test_bjt_amplifier_ngspice` has a
  base resistor of 100 Ω where the circuit of its reference has 1 kΩ, and
  `test_ngspice_params` starts its RC circuit at rest.

## Netlist input

These were found while writing the [User Manual](docs/USER_MANUAL.md) and
the [Reference Manual](docs/REFERENCE_MANUAL.md), by running the program
built from commit `91af284`. What this section says about SPICE and ngspice
comes from their manuals. Five differences from ngspice (scale factors,
AC inputs, source currents, nested `.DC` sweeps and `gnd`) were checked by
running ngspice-47 and removed by following ngspice, as
[NETLIST_CONVENTIONS.md](docs/spec/NETLIST_CONVENTIONS.md) sets out; that
document also lists differences not decided there.

- **Comment boundaries differ from ngspice 47.** On an element line,
  `$load` and `1k//load` do not start comments. Later assignments can take
  effect or the line can fail to parse. Use ` $ load` or ` //load`.
  [Measured differences](docs/spec/NETLIST_CONVENTIONS.md#7-end-of-line-comments)
- **`I(<name>)` in a `B` expression names an element of the `B` source's
  own scope only:** the top level, or the same subcircuit. An element
  inside a subcircuit instance cannot be named from outside it (`I(X1.R1)`
  is an error); ngspice-47 stops there too (`unknown controlling source
  v_x1.r1`, run on 2026-12-06), and ngspice-45.2 is not confirmed. The
  probe's node is `<node>_vmeas_<k>`, as in ngspice-45.2, where `<k>`
  counts the probed elements of the scope in the order the expressions
  name them. ngspice-47 numbers them alike: for `I(R2)*1k + I(R1)*10k`,
  with R1 on node `a` and R2 on node `c`, both programs make `c_vmeas_0`
  and `a_vmeas_1` (run on 2026-12-06). For ngspice-45.2 this is not
  confirmed.
- **The diode reads `IS`, `N`, `CJO`, `VJ`, `M`, `RS`, `TT`, `BV`, `IBV`,
  `FC`, `XTI`, `EG`, `TNOM`, `KF` and `AF` only, and names the others in
  a warning.** For BJT junction charges and level-1 and level-3 MOSFET gate
  overlaps, see the [device integration table](docs/TRANSIENT_ANALYSIS.md#device-model-limits).
  A top-level `.OPTIONS TNOM` supplies the default for cards that omit `TNOM`, including
  level-1 MOSFETs. Inside a `.SUBCKT`, the simulator warns and ignores the
  option. ngspice-47 applies it globally when that subcircuit is instantiated
  (checked 2026-12-17). The diode's
  currents differ from ngspice-45.2's by 6·10<sup>−6</sup> at most with
  `XTI`, `EG` and `TNOM` on the card; 5.5·10<sup>−6</sup> of that is in
  the thermal voltage at 27 °C, where the 2019 values of k and q, which
  kirimaspice takes, and those of 2014 give by hand this program's
  current and ngspice-45.2's. The diode's `FC` is as ngspice-45.2 takes it,
  a negative one too, but one from 1 on is an error here: ngspice-45.2
  takes that card and has no capacitance (NaN) above VJ (run 2026-11-29).
  A negative `KF` of the diode is named in a warning and not used;
  ngspice-45.2 takes it and gives NaN for the flicker noise and for the
  spectrum (run 2026-11-29).
  Level 3 names `LAMBDA` and a negative `KF` on the card in a warning and
  does not use them. `LAMBDA` is no parameter of ngspice-45.2's level 3
  either ("unrecognized parameter", run 2026-11-29).
  Its `RD` and `RS` are in the circuit when positive; a negative one is named in a
  warning and not used, where ngspice-45.2 puts the negative resistance in
  (−5.5896072e-04 A for `RD=-100` at 0.5 V on the drain and 5 V on the
  gate of VTO=0.7 KP=5e-5, 10 µm by 2 µm, where the card without `RD`
  gives −5.0625e-04 A; run 2026-11-29). For level 3, omitted `RD` and `RS` use
  `RSH` times `NRD` and `NRS` respectively (`8c52777`). An explicit zero
  suppresses the corresponding sheet resistance.
- **The bipolar transistor implements the Gummel–Poon currents in one
  device for NPN and PNP, with limits on its parasitics.** The currents
  and their analytic derivatives share `BJT::evaluate`. Forward-active,
  saturation, reverse-active and high-injection currents agree with
  ngspice-47 within 2e-5 relative error (run on 2026-11-15;
  `tests/unit/test_bjt_gummel_poon.cpp`). One GMIN lies in
  parallel with each junction, as in ngspice-47, so that the base
  current holds GMIN (V<sub>BE</sub> + V<sub>BC</sub>) and the collector
  current −GMIN V<sub>BC</sub>. The substrate junction has one too; a
  device of three terminals has its substrate at ground. Positive RB places
  resistance between the external and intrinsic base. XCJC partitions the base–collector
  depletion capacitance between these two nodes.
  A negative RE or RC is named in a warning and not used, where ngspice-45.2
  puts the negative resistance in the circuit (with RE=−1 it finds no
  operating point for 0.75 V on the base and 5 V through 100 Ω to the
  collector; run 2026-11-29). Transient analysis applies the selected method
  to the junction charges. Excess phase (`TF > 0` and `PTF > 0`) uses
  backward Euler (code at `bbf12e0`). Temperature
  scales IS, ISE, ISC, BF and BR by SPICE's Gummel–Poon laws (since
  `ba291cd`). The base–emitter and base–collector depletion capacitances and junction potentials also follow temperature (`729e267`), as do those of the substrate junction when its capacitance is positive.
- **`.MODEL` has no SCR or TRIAC type:** `S` and `Y` take `NAME=value`
  parameters on their lines only, and a model name there is an error.
- **`.SENS` gives the sensitivities to the parameters the devices expose
  and to the sources' values, not to every parameter ngspice lists.**
  ngspice-45.2 has a vector for each instance and model parameter (`r1_m`,
  `d1_area`, `d1:tnom`); here a resistor has its resistance, a diode `IS`
  and `N`, a bipolar transistor includes `IS`, `BF`, `NF`, `BR`, `NR`, `VAF`, `VAR`, `IKF` and `IKR`, a
  level-1 MOSFET `VTO`, `KP`, `W` and `L`, and a JFET or a BSIM4 device
  has no rows. A diode's `RS` is the row of its internal resistor,
  `<name>#rs`, a bipolar transistor's `RE` and `RC` those of
  `<name>#re` and `<name>#rc`, and a level-3 MOSFET's `RD` and `RS` those
  of `<name>#rd` and `<name>#rs`. A parameter whose value is 0 is named as not computed,
  which leaves out a threshold `VTO` of 0; so are the FinFET's `NFIN`, a
  count, and `U0`, `TOX` and `VSAT` of BSIM3, which the device lists but
  does not set.
  Each DC parameter costs one factorization of the small-signal matrix.
  AC sensitivity includes changes in DC bias. In a 1 kΩ series resistor
  feeding a diode (IS = 1 pA, N = 1) at 0.64 V DC with 1 V AC excitation,
  the 100 Hz derivative of the diode voltage phasor with respect to source
  bias is −0.69428 V/V. Separate ngspice-47 AC runs at 0.6399 and 0.6401 V
  confirm this derivative. Its `sens` command reports zero for this bias
  derivative (checked 2026-12-17).
- **`.MC` (also `.MONTECARLO`), `.DISTO`, `.PORT`, `.WCASE` and
  `.OPTIMIZE` are read but not run, each named in a warning;
  `.PRINT DC`, `.PRINT TRAN` and `.PRINT AC` are printed, `.SAVE` limits
  the output files, and `.STEP` runs the first `.STEP` line only (a
  second is named in a warning).** `.TITLE` and unknown
  directives are ignored with a warning. The ngspice form
  `.disto dec 10 1k 10k` is a parse error here.
- **Pole-zero analysis has a device and order limit.** The solver allows up to four distinct capacitive node pairs and inductors combined, including device contributions.
  Capacitors in parallel on the same pair count once. A level 1 or 3 MOSFET
  with its four terminals at four nodes can alone have five pairs: three at
  the gate and two at the bulk. The solver linearizes
  supported devices such as level 1 and 3 MOSFETs, BSIM4, JFETs and FinFETs
  at the operating point. A standalone diode is unsupported.
  The CLI accepts two-port and named-source requests and identifies unsupported
  circuits. With two 1 kΩ resistors between the input, output and a fixed
  bias, the gain is 0.5 and the pole is −4000 s⁻¹ for 0.5 µF at the output.
  The two-port result agrees with ngspice-47 (2026-12-17).
- **`.MEASURE` is evaluated in part of its forms.** `DERIV`
  (which ngspice-45.2 and ngspice-47 reject too, and which a person
  decided on 2026-12-06 to leave so) and
  `GOAL` are named in a warning and not evaluated, and so are the measures
  of analyses other than the transient, the DC sweep and AC. The right side
  of `WHEN` accepts a signal or a waveform expression inside `par('...')`
  or `par({...})`. The expression can read node voltages and the currents
  that have a branch unknown. In AC, the left operand selects the component
  of the expression’s small-signal response. `TIME` is zero outside transient
  analysis, as for B sources here. In a DC sweep from 0 to 1 V by 0.01 V,
  ngspice-47 evaluated `TIME` as 0.39 at 0.40 V. A separate signal on the
  right can also specify its own component (`when vdb(a)=vdb(b)`), where ngspice-45.2
  reads `v(...)` and `i(...)` only and stops with `Undefined parameter
  [vdb]` (run on 2026-11-29). A `PARAM`
  names the measures of its own analysis: one that names a measure of
  another analysis fails (what ngspice-45.2 does there is not confirmed;
  its batch mode did not run two analyses of one deck). The `meas`
  command of a `.control` block takes `param=` here as the directive
  does; ngspice-45.2's `meas` command fails on it. A nested sweep is
  measured once for each value of its outer source, on the inner sweep of
  the first source at that value, with x the first source's value, as a
  person decided on 2026-11-29; each group is printed under the line
  `<outer source> = <value>:`. ngspice-45.2 measures the points of all
  its inner sweeps as one row instead: for v(out) = (V1 + V2)/2 with
  `.dc V1 0 2 0.5 V2 0 1 1`, `integ v(out)` gives 1.5 there and 1 and 2
  here, and `when v(out)=0.6 fall=1` gives 0.2 there, where nothing falls,
  and fails here (run on 2026-11-29). A DC sweep whose values fall
  (`.DC V1 2 0 -0.1`) is measured on its points in their order, as
  ngspice-45.2 measures it. Beside what the ends of `FROM`..`TO` make
  different on any sweep (above), three things differ on v(out) = V1/2: `TD`
  is where the count of crossings starts on the way down, so
  `when v(out)=0.4 td=0.5` fails here (0.8 V comes before 0.5 V) and gives
  0.8 in ngspice-45.2; `INTEG` over `FROM`..`TO` is the signed area, −0.5
  for `from=1.5 to=0.5`, where ngspice-45.2 prints 0 with `from= nan`; and
  `from=` and `to=` are printed as the ends gone through, `from= 2 to= 0`,
  where ngspice-45.2 prints `from= -1.000000e+99` for `AVG` (run on
  2026-11-29). On a curved waveform `INTEG` and `AVG` differ from
  ngspice-45.2 in the fourth digit: with a diode (`IS=1e-14`) across the
  output of that divider and `.dc V1 0 2 0.1`, `INTEG` is 0.856116 here
  and 8.56552e-01 there. Whether that comes from the rule of integration
  or from the points of the diode is not confirmed; to check, compare the
  raw files of the two programs. The `meas` command of a `.control` block is
  read as a `.MEASURE` line and evaluated after its analysis, wherever it
  stands in the block. The values come from the time points of the fixed step: for an RC
  of 1 kΩ and 1 µF the delay of tau ln 2 = 0.693147 ms measures
  0.693202 ms with a step of 10 µs (`WHEN v(out)=0.5`, at `60c52d5`),
  where ngspice-45.2 gives 0.6931486 ms.
  `RMS` integrates the squares by the trapezoidal rule over the time
  points, which for a ramp from 0 to 2 V in ten steps gives 1.15758 V
  where the straight line has 1.15470 V (ngspice-45.2, on its own points:
  1.15491 V). Over `FROM`..`TO`, `MAX`, `MIN` and `AVG` take the waveform
  up to both ends; ngspice-45.2 gives 0.9 V at 1.45 ms for the maximum of
  a ramp over 1 to 1.5 ms that reaches 1 V at 1.5 ms, and 0.9 V for an
  average of 1 V over 1.25 to 1.75 ms. A crossing exactly on `TD`, `FROM`
  or `TO` counts here; for a crossing at 1.5 ms ngspice-45.2 gives the
  next one with `TD=1.5m` and "out of interval" with `FROM=1.5m TO=3m`
  and with `FROM=1m TO=1.5m` (run on 2026-11-28). In a DC sweep `TD` is
  where the count of crossings starts, as in a transient; ngspice-45.2
  takes no notice of it there: for v(out) = V1/2 over 0 to 2 V,
  `when v(out)=0.4 td=1.5` gives 0.8 V in ngspice-45.2 and fails here
  (run on 2026-11-29).
- **The CLI groups `.control` results by analysis type.** It executes
  repeated requests and preserves the device settings in effect at each
  command. For example, `op`, `alter R1=3k`, `op` gives two operating points.
  A later `alter` cannot change the first one. A DC sweep is still written
  before an operating point even when `op` comes first in the block.
  The CLI also handles `tran`, `ac`, `tf`, `sens`, `pz` and `noise`.
  It logs `plot`, `set` and `run` without executing them, and `quit` and
  `exit` end the block.

## Analyses

Measured with the program built from commit `91af284`, unless an entry
says otherwise.

- **`CHGTOL` means different things on adaptive steps.** A bipolar transistor
  divides the change of its charges by `CHGTOL` alone, so `CHGTOL` sets its
  steps: an inverter with 1 kΩ takes 404 points in 200 ns with 1e-9 C, 1295
  with the default 1e-14 C, and with 1e-16 C it stops at the limit of 100 000
  steps. The other devices divide by the charge itself plus `CHGTOL`, without
  `LTE_RELTOL`. A charge then contributes at most 2, below the default
  `TRTOL=7`, and `CHGTOL` has little effect: none on an RC charge, and 307 to
  387 points for a diode between 1e-20 and 1e-9 C (measured 2026-12-24).
- **The automatic order can stay at backward Euler on an oscillation.** On
  adaptive steps without a `METHOD`, the order rises when the estimate is
  below 0.2, while the steps of order 1 settle near 0.8. An LC circuit (1 mH,
  1 µF, a step of 10 V, `.TRAN 1u 2m 0 2m UIC`) is up to 0.44 V off with
  `ADAPTIVE_STEP=1`, and 0.19 V with `METHOD=TRAP`; the library, starting
  from its default first step of 1 ns, is up to 1.1 V off. Name
  `METHOD=TRAP` for oscillators (measured 2026-12-24).
- **A transient takes longer than in ngspice-47.** A ladder of 200
  sections of 100 Ω and 10 pF (201 unknowns), `.TRAN 1n 10u` with 10 001
  points, took 2.1 s; ngspice-47 with `tmax` 1 ns, 10 024 points, took
  0.36 to 0.40 s (macOS arm64, 2026-11-21).
  A [reproducible ladder](tests/benchmarks/rc_ladder.py) has 202 unknowns
  (201 node voltages and one source current). A profile at `9158d05`
  identified per-device KCL checks, COO-to-CSC conversion and KLU's
  symbolic analysis. The solver now groups stamps by column, reuses the
  symbolic analysis for matching patterns and checks blocks of zero
  RHS entries together. In ten steps the structural analyses fell from
  ten to one, with twenty numerical factorizations in both builds.

  | Binary raw output | Before (`9158d05`) | After these changes | ngspice-47 |
  | --- | ---: | ---: | ---: |
  | Far-end voltage | 2.34 s | 0.98 s | 0.30 s |
  | All 203 vectors | 2.54 s | 1.09 s | 0.35 s |

  Times are medians of six runs per configuration after warm-up on macOS
  arm64 (Release, 2026-12-03), rotating the order of the three executables.
  All 10 001 points and saved values matched the previous build bit for
  bit. ngspice-47 wrote 10 015 points. Interpolating its far-end voltage
  onto the 10 000 kirimaspice points in their common time interval gave a
  maximum difference of 6.26 nV (rounded up).
  On 2026-12-04 the DC and transient KCL checks began using the stamped
  matrix rows for resistors, capacitors and inductors. Other device models
  still scan the full RHS. Against `6d76f78` on the same 200-section ladder,
  the median of six alternating runs after warm-up fell from 1.35 to 0.99 s for
  the far-end voltage and from 1.64 to 1.16 s for all 203 vectors (macOS arm64,
  Release). All times and saved values matched bit for bit.
  To reproduce, run `python3 tests/benchmarks/rc_ladder.py > ladder.cir`
  (add `--all-nodes` to the generator for all signals), then time
  `build/kirimaspice ladder.cir --log-level error --raw-binary-out k.raw`
  and `ngspice -n -b -r ng.raw ladder.cir`.
- **Level-1 MOSFET drain current includes the bulk diode.** The drain supply measures channel current plus bulk–drain junction current, including the `GMIN` shunt. At a 3 V reverse bias the default 1 pS shunt alone contributes 3 pA. The channel-only DC and AC fixtures set `GMIN=0`; the junction regressions exercise the default and explicit settings.
  On 2026-12-20 the development build was compared with ngspice 47 on 576 NMOS/PMOS circuits. The maximum relative differences were 12 ppm for DC currents above 1 pA in magnitude and 10.4 ppm for AC conductances above 1 pS. The maximum voltage difference was 0.04424 mV across 288 samples in 48 loaded transient circuits. [CLI regression tests](tests/scripts/test_cli_analyses.py)

- **`.AC LIN 2` gives both ends; ngspice-47 gives the start only.**
  `.ac lin 2 1 10` gives 1 and 10 Hz here and 1 Hz in ngspice-47, whose
  linear step is 0 for fewer than three points (run on 2026-11-21). The
  two points `<n>` asks for are kept. `DEC` and `OCT` take ngspice-47's
  grid.
- **`NoiseSolver::solve(input_node, output_node)`, the library's call by
  an input node, divides the output noise by the transimpedance from that
  node,** not by a gain from a source; the call by a source's name, which
  `.NOISE` uses, divides by the gain from the source, as SPICE does.
- **`inoise_total` differs from ngspice-45.2 where the gain changes with
  frequency.** It is the integral of the input-referred noise spectrum;
  for an RC low-pass of 1 kOhm and 1 uF from 10 Hz to 100 kHz (5 points per
  decade) the spectrum is sqrt(4kTR) at every point in both, and this
  program gives 1.28742e-6 V, the analytic value, where ngspice-45.2
  prints 1.619906e-6 V (run 2026-11-28). `onoise_total` and the spectra
  agree.
- **The optimizer passes no `CONSTRAINT=` of `.OPTIMIZE` to NLopt.**
  `SLSQP` names them in a warning and searches within the bounds of the
  parameters alone; `COBYLA` and the others do not read them (read in the
  code at `60c52d5`; not confirmed by a run). `SLSQP` takes the gradient
  of the objective by central differences, two more solves of the circuit
  for each parameter at every point of its search, and `max_evaluations`
  counts those solves.

## Device models

- **BSIM4 noise depends on the selected model.** The simulator uses
  `BSIM4Core::evaluate_noise` for the channel. The tests cover thermal
  noise, induced gate noise and correlation, and empirical and unified
  flicker noise at selected biases.
- **The BSIM4 parameter extraction of the library is limited.** It fits
  `VTH0`, `U0`, `K1`, `VSAT` and `PCLM`, and no other parameter, to drain
  currents at 27 °C. It minimizes the error in amperes, so points below the
  threshold hardly count beside those with a large current.
- **BSIM4 junctions contribute to the terminal currents.** The source
  and drain diodes include reverse breakdown and trap-assisted tunnelling.
  DC, transient and AC include the junctions. Compare terminal currents
  with terminal currents, especially below threshold.

- **An SCR or TRIAC that has fired in a circuit that cannot supply its
  holding current has no operating point.** The model conducts only while
  its current is at least `IH`, and blocks only below `VBF` (`VBO` of the
  TRIAC) with a gate current below `IGT`; where neither holds, the DC
  solve fails after 100 iterations. With 5 V, `VBF=3` (or `VBO=3`) and the
  default `IH` of 10 mA, a series resistor of 340 Ω gives 10.29 mA, and
  one of 360 Ω, which would give 9.7 mA, fails (run on 2026-11-28 at
  `2b15f94`).
- **The SCR and the TRIAC decide their latch inside the Newton
  iteration.** Each stamp sets and clears it from the iterate, so an
  iterate that passes the trigger or falls under IH on the way to a
  solution leaves the latch changed where the solution itself does
  neither (read in the code on 2026-11-29). A time step that is given up
  leaves the latch as it was when the step began, since 2026-11-29, as
  the other devices with a history do (`DeviceStateRestore` in the tests,
  on the devices' stamps). A transient in which a step fails was not run
  for these two or for the other devices of that test; to check, run one
  whose step fails and compare it with a run of a smaller fixed step.
- **BSIM3 (`LEVEL` 8 and 49) is a simplified model, not BSIM3v3**
  (`src/devices/bsim3_core.cpp`, 387 lines at `60c52d5`). For TOX = 3 nm,
  VTH0 = 0.5 V, U0 = 670 cm²/Vs, VSAT = 8e4 m/s and W/L = 10 µm / 1 µm at
  VD = VG = 1 V it gives 6.230e-4 A, where ngspice-47's BSIM3 gives
  3.151e-4 A (run on 2026-11-15). It takes U0 in cm²/Vs whatever its size,
  where ngspice-47 takes a U0 up to 1 in m²/Vs (`u0=0.067` and `u0=670`
  give it the same current). It carries no current when V<sub>DS</sub> < 0
  (no reverse mode and no junction diodes: 0 A at VD = −1 V, VG = 1 V).
  With a realistic mobility its operating point does not always converge:
  VDD = 1.8 V through 10 kΩ, VG = 1 V, L = 0.18 µm, W = 1 µm and U0 = 670
  stop after 100 iterations, where ngspice-47 gives V(d) = 0.6291 V.
  Its threshold is not BSIM3's either: with the card above, K1 = 0.5,
  K2 = 0 and VD = 1 V, the term −DVT0·atan(DVT2·V<sub>BS</sub> /
  √(DVT1·L<sub>eff</sub>)) moves it by about ±3.3 V at
  |V<sub>BS</sub>| = 0.3 V, √(|V<sub>BS</sub>| + φ) makes a forward body
  bias raise it, and the current falls by six decades as VG rises past
  it: 1.90e-4 A at VG = 0.4999 V, 4.1e-11 A at 0.5001 V (run on
  2026-11-21 at `21bb991`; the body-bias terms read in the code).
- **BSIM4 model switches have limited coverage.** `CAPMOD=0/1/2` use
  terminal charges. `MOBMOD=0/1/2/5` are implemented. Other mobility
  selectors, including 3, 4 and 6, give a warning and use mode 0.
  The card reader accepts `RDSWMIN`, `RDSMOD=0/1` and `TEMPMOD=0/1/2/3`.
  Recheck older threshold and drain-current comparisons after changes to
  the thermal voltage, short-channel effects and DIBL. The earlier
  [measurements documented at `60c52d5`](https://github.com/kurochan001/kirimaspice/blob/60c52d5/KNOWN_ISSUES.md)
  do not establish error bounds for this preview.
- **In AC, BSIM4's tunnelling current to the bulk (`IGBMOD=1`) differs
  slightly from ngspice-47.** The current has the factor V<sub>GS</sub> −
  V<sub>BS</sub>, and the BSIM4 4.8.3 code multiplies the derivative of this
  factor by that of the effective body voltage, which does not belong there.
  For `VTH0=0.4 K1=0.35 K2=0 LPE0=0 U0=0.03 TOXE=1.5n NDEP=1e18 VSAT=1e5`,
  W/L = 10 µm / 1 µm, V<sub>G</sub> = 1.2 V, V<sub>D</sub> = 0.3 V and
  V<sub>B</sub> = 0, dI<sub>G</sub>/dV<sub>B</sub> is −7.164e-8 S in the AC of
  ngspice-47. The slope of its own DC current is −7.173e-8 S, the value here
  (run 2026-12-24). The DC currents agree.
- **In AC, BSIM4's leakage with `GIDLMOD=1` and `KGIDL` differs from
  ngspice-47.** The factor of `KGIDL` depends on the voltage between bulk
  and drain. The AC of ngspice-47 leaves its change with the drain voltage
  out: with `KGIDL=0.3`, `FGIDL=0.4` and `RGIDL=0.7` its dI<sub>B</sub>/dV<sub>D</sub>
  is −6.541e-5 S at V<sub>G</sub> = −1 V, V<sub>D</sub> = 1.2 V and
  V<sub>B</sub> = 0, where the slope of its own DC current is −7.013e-5 S,
  the value here (run 2026-12-23). The DC currents agree.
- **The level 3 MOSFET differs from ngspice-47 where ngspice-47 departs
  from the published equations.** Level 3 follows SPICE's level 3 as
  published (Vladimirescu and Liu, UCB/ERL M80/7, 1980), and agrees with
  ngspice-47 to 2·10<sup>−5</sup> wherever channel-length modulation does
  not act. Where it does (KAPPA with NSUB), the two agree to 10<sup>−5</sup>
  when ngspice-47 runs with `.options badmos3`, with VMAX and without it
  (run 2026-12-23). Without this option ngspice-47 departs in two ways,
  both inferred from its results:
  - It modulates the channel length below VDSAT as well and shifts it above:
    its dL<sup>2</sup>/(KAPPA X<sub>d</sub><sup>2</sup>) is V<sub>DS</sub> −
    7/8 V<sub>DSAT</sub> above VDSAT and V<sub>DSAT</sub>/8
    (V<sub>DS</sub>/V<sub>DSAT</sub>)<sup>8</sup> below, where the published
    equations have V<sub>DS</sub> − V<sub>DSAT</sub> above VDSAT and nothing
    below. The current here is lower, most of all just above VDSAT: for
    UO=600, NSUB=1e16, TOX=50n and L = 2 µm by up to 5.5 % at KAPPA = 0.2,
    the default, and 8.6 % at KAPPA = 0.5. At V<sub>DS</sub> = 10 V these are
    below 1 % and 1.7 %.
  - With VMAX it multiplies the field at VDSAT,
    I<sub>D</sub>/(G<sub>DSAT</sub> L<sub>eff</sub>), by KAPPA. With
    KAPPA = 1 there is no difference. For the same card with VMAX=1e5, at
    V<sub>DS</sub> = 10 V and V<sub>GS</sub> = 3 V, the current here is 10 %
    lower at KAPPA = 0.2 and 25 % higher at KAPPA = 2.

  A card without PHI gets PHI = 2 V<sub>t</sub> ln(NSUB/n<sub>i</sub>) at
  TNOM, with the constant n<sub>i</sub> = 1.45·10<sup>10</sup>
  cm<sup>−3</sup>. ngspice-47 scales n<sub>i</sub> from 300 K to TNOM. At
  TNOM = 27 °C PHI is 0.08 % higher here. Far from it the difference is
  large: at TNOM = 85 °C and NSUB=1e16, PHI is 0.830 V here and 0.600 V in
  ngspice-47, and the drain current 5 % higher here. A card with PHI does
  not have this difference.
- **The gate capacitances of levels 1 and 3 do not conserve charge.** They
  are Meyer's, as in SPICE: three capacitances that depend on all terminal
  voltages. After a cycle that returns to the same voltages, the integral of
  the gate current need not be zero, here and in ngspice-47 (level 3, run
  2026-12-23). BSIM4's charge models (`CAPMOD`) conserve charge.
  Where one of the three is zero, its branch carries no current here. With
  the trapezoidal rule ngspice-47 can carry the last current on: with a gate
  behind 2 kΩ and a bulk behind 10 kΩ, both were 17 to 21 mV off the
  solution that the resistors alone give, against 0.01 mV here and in
  ngspice-47 with `method=gear` (run 2026-12-23).
- **A transient can fail at a node without any capacitance between level 1
  or level 3 MOSFETs, here and in ngspice-47.** In saturation Meyer's
  gate-drain capacitance is 0, so the output of an inverter without a load,
  overlap capacitances or junction capacitances has none. Its voltage can
  then jump in no time to where a capacitance appears again, and the current
  of the jump through that capacitance grows as the time step shrinks: a
  smaller step makes the point harder to solve. Of 30 runs of a chain of six
  inverters with steps from 1 to 20 ps, 15 stopped here and 14 in ngspice-47
  (17 with `.options badmos3`), not all the same ones. With
  `.OPTIONS CSHUNT=1e-18` all 30 finish, here and in ngspice-47. So do they
  with `CGSO` and `CGDO`, or with `CJ`, `AD` and `AS`. With
  `ADAPTIVE_STEP=1`, which follows the jump in smaller steps, all 30 stop
  without a capacitance and 8 with 10<sup>−16</sup> F, and none with
  3·10<sup>−16</sup> F (run 2026-12-23).
- **With a forward-biased body, ngspice-47's level-1 g<sub>mbs</sub> is
  not the derivative of its current; here g<sub>mb</sub> is.** For
  `vto=0.7 kp=1e-4 gamma=0.5 phi=0.6`, W/L = 10 µm / 1 µm, VGS = 1.5 V,
  VDS = 2 V and VBS = 0.2 V both give 373.723 µA, rising by 2.79e-4 A/V
  with VBS, but ngspice-47 reports g<sub>mbs</sub> = 3.348e-4 S, which is
  g<sub>m</sub>·GAMMA/(2·sarg) with sarg the expression that replaces the
  root for a forward bias (run on 2026-11-21 at `21bb991`).
- **Some noise sources differ from SPICE's.** Level 1, level 3, the
  simplified BSIM3, the GaN HEMT, the MESFET, the FinFET and the IGBT take
  SPICE's channel thermal noise 4kT·(2/3)·g<sub>m</sub> (level 3 since
  2026-11-21; BSIM3 and the GaN HEMT since 2026-11-29, for which the
  reference is that formula, not a run of another simulator); BSIM4 does
  not (see its entry above). The
  level-1 flicker noise is ngspice-45.2's default since 2026-11-29,
  `KF`·g<sub>m</sub><sup>2</sup>/(C<sub>ox</sub>·W·L·f<sup>`AF`</sup>),
  with `AF` the exponent of the frequency and C<sub>ox</sub> that of
  `TOX`, or of 100 nm on a card without `TOX`; it agrees with
  ngspice-45.2 within 10<sup>−5</sup> in saturation, in the linear region,
  with `LAMBDA` and for a PMOS (1.447955·10<sup>−22</sup> A²/Hz for
  `KP`=50u, `VTO`=1, `KF`=1e-26, `AF`=1, `TOX`=20n, W = 10 µm, L = 1 µm at
  V<sub>GS</sub> = 2 V and 1 kHz; run 2026-11-29). What ngspice-45.2 does
  beside it is not here: `LD` (its L − 2·`LD`) is not read, and `NLEV`,
  which there selects
  `KF`·I<sub>d</sub><sup>`AF`</sup>/(C<sub>ox</sub>·L<sub>eff</sub><sup>2</sup>·f)
  for 0 and
  `KF`·I<sub>d</sub><sup>`AF`</sup>/(C<sub>ox</sub>·W·L<sub>eff</sub>·f)
  for 1 (as far as runs with `AF` = 1 and no `LD` show), is named in a
  warning. `EF`, which ngspice-45.2's level 1 does not
  have, is named in a warning too, and the library's calls no longer take
  it. A card without `KP` takes `KP` = `U0`·C<sub>ox</sub> from `TOX`, with
  `U0` (or `UO`) 600 cm²/Vs by default, as in ngspice-45.2. The
  level-1 channel noise is ngspice-45.2's (4kT × 3.33333·10<sup>−4</sup> S
  for g<sub>m</sub> = 5·10<sup>−4</sup> S). Level 3 has the same flicker
  noise, with its effective W and L; its spectra agree with ngspice-47 to
  4·10<sup>−6</sup> in 48 cases (run 2026-12-23). The MESFET, the SCR and the TRIAC
  have no temperature model: their noise sources take the circuit's
  temperature, as those of every device do and as ngspice-45.2's MESFET
  does (run 2026-11-29), and their currents do not change with it. `TNOM`
  on the cards of the MESFET, the SCR and the TRIAC is read and changes
  nothing in an analysis.
- **The MESFET has ngspice's `LEVEL=1` only,** Statz's model (0.240741 A
  for BETA 0.1, VTO −2 V, B 0.3, ALPHA 2, VGS = 0 and VDS = 1 V, as
  ngspice-47 gives, run on 2026-11-21); its other levels, other models,
  are an error. Both Schottky gate junctions conduct (`d9ffba1`).
  Voltage-dependent terminal charge is still missing. The capacitances
  `CGS`, `CGD` and `CDS` are constant. Curtice's
  model is the library's only (`MESFETModel::CURTICE`). The defaults are
  ngspice-45.2's since 2026-11-29, and `CDS`, which ngspice-45.2's MESFET
  does not have, is 0 by default. A `PMF` card uses the Statz
  channel convention for `VTO` (`bcb2144`). The netlist supports `AREA`,
  `M` and drain and source series resistances.
  For two parallel devices, kirimaspice gives the same gate pole with
  `M=2` as with two `M=1` instances. In the [zero-bias test](tests/scripts/test_cli_analyses.py),
  ngspice 47 AC agrees with both (−1.19465 × 10⁹ s⁻¹), but its direct
  `.PZ` gives −1.14599 × 10⁹ s⁻¹ for `M=2` (measured 2026-12-20).
- **The level 1 JFET includes the Parker–Skellern doping tail (`B`),
  channel thermal noise and flicker noise.** Both gate junction charges
  enter transient integration and the adaptive error estimate (`47e0cb5`,
  `63b232e`). The older constant-capacitance comparison predates this change.
- **The FinFET is a simplified square-law model** (`src/devices/finfet.cpp`).
  Below the threshold its current is β·V<sub>t</sub><sup>2</sup>·exp(…)·(1 −
  exp(−V<sub>DS</sub>/V<sub>t</sub>)), which at the threshold is about
  β·V<sub>t</sub><sup>2</sup> where the square law above it starts at 0, so
  the current jumps there (read in the code). W<sub>eff</sub> is
  NFIN·HFIN, without the fin's other side and top. Reverse channel operation uses the
  conducting source (`d7b705c`). `TFIN` and `VSAT` are read but not
  used ([reference manual](docs/REFERENCE_MANUAL.md#finfet-level12)).
- **The lossy line `O`'s transient is an approximation.** DC and AC take
  its exact two-port; the transient takes up to 16 sections of the
  constant-parameter (Bergeron) line, each lossless with its loss lumped
  at its ends (`TLineLossy`), so it does not follow a line whose loss per
  16 sections is large, such as an RC line. For a 1 V step through 50 Ω
  into L = 250 nH/m, C = 100 pF/m and TD = 10 ns loaded by 50 Ω, the far
  end is within 2·10<sup>−5</sup> V (R = 0.5 Ω/m) and 1·10<sup>−4</sup> V
  (R = 5 Ω/m) of ngspice-47's LTRA, and the near end within
  1.3·10<sup>−3</sup> V; on an edge the delays of the sections, read by
  linear interpolation, spread it over about √M steps (M sections): with
  steps of 0.1 ns and R = 5 Ω/m the far end is 0.37 V 0.2 ns after the
  edge arrives, where LTRA gives 0.45 V, and 0.02 ns steps agree (run on
  2026-11-21). Each section's delay TD/M bounds the step.

## Command line and output

- No SSF file is written for a DC sweep.
- The SSF output format has no published specification in this repository.
- **SSF stores voltages and currents as integers of 1 µV and 1 µA, and
  writes no scale into the file,** so 50 pA is stored as 0. The times of
  its blocks are the time times 10⁹, truncated (`.tran 0.3n 3n` gives 0,
  0, 0, 0, 1, 1, ...), and its header says version 3.4 where
  `file.version` says 4.3 (run and read on 2026-11-21 at `63ce9a6`).

## Platforms

- On macOS (arm64), GCC 16.2.0, Homebrew's clang 23.1.4 (libc++, OpenMP)
  and Apple clang 21.0.0 (no OpenMP) give the same test results.
- On Ubuntu 24.04 (x86-64), CI builds and tests with GCC 13.3.0 and clang
  18.1.3 (libstdc++), CMake 3.31.6 and SuiteSparse 7.6.1 from
  `libsuitesparse-dev`. At `60c52d5` (CI run 47209702151), each compiler
  passed 1668 of the 1669 tests and skipped one; the nightly job that
  installs ngspice (run 47457858689, GCC) passed all 1669, as macOS does.
- On 2026-11-14, the README's steps were followed in a fresh `ubuntu:24.04`
  container on arm64 (Colima on macOS): GCC 13.3.0, CMake 3.28.3, Ninja
  1.11.1, Python 3.12.3, Git 2.43.0 and `libsuitesparse-dev`
  1:7.6.1+dfsg-1build1. It built, and 1097 tests were registered: 1066
  passed, 23 were skipped, 1 is disabled, and the 7 listed tests failed,
  as on macOS (arm64).
- CMake 3.25, the minimum the README names, is not tested; the oldest
  tested is 3.28.3.
- Windows is not tested.

## Source code

Counted on 2026-12-06 at commit `60c52d5`, where no other date is given.

- **Compiler warnings.** With GCC 15.2.0 and with clang 20.1.8 on Linux
  x86-64 (counted on 2026-11-29), and with GCC 16.2.0 on macOS arm64, the
  library and the program build without a warning in kirimaspice's own
  sources. Before, GCC gave them at 125 places and clang at 138 on Linux,
  and GCC 16.2.0 at 150 on macOS (2026-11-21). Clang on macOS is not
  confirmed: build with it and count the `warning:` lines under `src/` and
  `include/`. The warning flags are set for the library; `src/main.cpp`,
  the C interface (`src/solvers/transient_c.cpp`) and the tests are
  compiled without them.
- **Large files.** Five source files have more than 2000 lines:
  `src/parser/netlist_parser.cpp` (7667), `tests/unit/test_parser.cpp`
  (4552), `src/devices/bsim4_core.cpp` (3146),
  `src/circuit/circuit_graph.cpp` (2354) and `tests/unit/test_bsim3.cpp`
  (2005).
- **Two directories of helpers**, `include/kirimaspice/util/` and
  `include/kirimaspice/utils/`.

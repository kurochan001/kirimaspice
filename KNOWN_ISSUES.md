# Known issues

[日本語](KNOWN_ISSUES.ja.md) · This English text is the main version; the Japanese version follows it, and where they differ, this text holds.

This list holds what has been measured or read in the code. Measurements
were made on 2026-11-14 on macOS 27.2 (arm64) with GCC 16.2.0, CMake 4.4.4
and SuiteSparse 7.6.1 unless an entry says otherwise. On 2026-12-06 every
entry was checked against commit `60c52d5`, by a run or in the code and its
history; an entry whose result did not change keeps the date and commit of
its measurement. The runs at `60c52d5` used a Release build on macOS 27.2.1
(arm64) with GCC 16.2.0, CMake 4.4.4 and SuiteSparse 7.7.0.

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
  ngspice-45.2. On Linux (x86-64), and on macOS at `60c52d5`, the model
  matches that reference:
  average errors are 0.09% (Vth), 1.99% (Ids) and 1.66% (Vdsat); the
  worst points are 0.65%, 2.41% and 2.44%.
- `BSIM4ComprehensiveTest.NgspiceComparison` runs `ngspice` and is skipped
  when ngspice is not installed. On macOS with ngspice-47 from Homebrew it
  runs and passes.
- `BSIM4ComprehensiveTest.VdsatBranchSelection` compares with 2.10 A and
  0.838 V, stored in the test as the rounded result of
  `validation/bsim4_vdsat_branch.cir`. With ngspice-45.2 that deck gives
  id = 2.1016 A and vdsat = 0.8418 V. kirimaspice's values are 0.08% and
  0.45% from the stored ones, and the test passes (also at `60c52d5`).
- `BSIM4Transient.InverterChain_MatchesNgspiceReference` and the reference
  generator read the [same netlist](validation/bsim4_inv_chain.cir) (Gear,
  1 ps step, 10 ns duration). On macOS at `60c52d5`, the maximum absolute
  voltage errors against ngspice-47 were 2.51 mV at n1, 2.07 mV at n2
  and 2.39 mV at n3. The limit is 50 mV at each node.
- At commit `02261a2` on macOS, CTest had 1188 tests: 1158 passed, 22 were
  skipped (the twenty comparison tests, which looked for their data in the
  wrong directory then, `TemperatureSweepValidation` and
  `VdsatBranchSelection`), 7 failed and 1 was disabled.
- **About 34 tests of the time step and the LTE check circuits that do
  not move.** Those of `test_predictor_corrector_lte`,
  `test_trapezoidal_variable_step`, `test_multistage_rc`,
  `test_lte_tolerance` and `test_initial_timestep_control` start from the
  operating point of a DC source without `UIC`, so their circuits stay at
  rest and the checks hold whatever the LTE code does (read in the tests
  at `63ce9a6`).
- **Some tests cannot fail, or check little** (read at `63ce9a6`). The
  VDMOS tests `LinearRegion` and `SaturationRegion` read a node that a
  source fixes; the tests of the library's Curtice MESFET check only that
  the solve converges (Statz's `LEVEL=1` currents are checked against
  values in `MesfetStatz` and `MesfetDefaults`, read at `60c52d5`); the
  "ngspice validation" references of the transmission-line tests are DC values;
  `bsim4_dc_smoke` checks only that Id is finite;
  `BSIM4NgspiceCompareTest.IdsVsNgspice_T27C` passes with errors up to
  100 % (its comment says 30 %) and sets DVT0, DVT1, ETA0 and K3 to 0,
  which are not BSIM4's defaults; several BJT validation programs check
  another region than they name, or allow 5 to 21 %; the level-3 "Meyer"
  capacitance tests expect Cgs = Cgd = 2/3 Cox W L in the linear region
  from helpers that no stamp uses.

## Netlist input

These were found while writing the [User Manual](docs/USER_MANUAL.md) and
the [Reference Manual](docs/REFERENCE_MANUAL.md), by running the program
built from commit `91af284`. What this section says about SPICE and ngspice
comes from their manuals. Five differences from ngspice (scale factors,
AC inputs, source currents, nested `.DC` sweeps and `gnd`) were checked by
running ngspice-47 and removed by following ngspice, as
[NETLIST_CONVENTIONS.md](docs/spec/NETLIST_CONVENTIONS.md) sets out; that
document also lists differences not decided there.

- **A `B` expression that fails when it is evaluated gives 0, with an
  error message at each evaluation, and the run goes on.** It is checked
  once when the line is read, at `TIME` 0 with every voltage and current
  0, so this is left only for a failure that that evaluation does not
  reach, such as a failing `.FUNC` in a branch of `? :` not taken there.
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
  a warning; the bipolar
  transistor does not read `CJS`, `XTF`, `VTF`, `ITF`, `PTF`
  and `XCJC`; the level-1 MOSFET has no capacitances and no bulk
  junctions.** Other parameters on the cards of these devices and of the
  MOSFET levels are named in a warning
  ([Reference Manual](docs/REFERENCE_MANUAL.md#models)). Among them is
  `TNOM` of the level-1 MOSFET, which takes 27 °C (run on
  2026-11-21 at `21bb991`). `.OPTIONS TNOM`, which in ngspice-45.2 is the
  `TNOM` of the cards that give none (run 2026-11-29), is not read and is
  named in a warning: a card's own `TNOM` is the only one. The diode's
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
  Level 3 names `LAMBDA` and the bulk junction capacitances, `CBD`,
  `CBS`, `CJ`, `CJSW`, `MJ`, `MJSW` and `PB`, in a warning and does not use
  them: `LAMBDA` is no parameter of ngspice-45.2's level 3 either
  ("unrecognized parameter", run 2026-11-29), and no stamp reads the
  junction capacitances. Of level 3's capacitances the AC analysis has
  the overlaps `CGSO`, `CGDO` and `CGBO` only, not the intrinsic gate
  capacitance of `TOX`, and the transient has none (runs with and without
  each name, 2026-11-29). Its `RD` and
  `RS` are in the circuit when positive; a negative one is named in a
  warning and not used, where ngspice-45.2 puts the negative resistance in
  (−5.5896072e-04 A for `RD=-100` at 0.5 V on the drain and 5 V on the
  gate of VTO=0.7 KP=5e-5, 10 µm by 2 µm, where the card without `RD`
  gives −5.0625e-04 A; run 2026-11-29). `RSH`, which level 3 names in a
  warning, is the `RD` and `RS` of a ngspice-45.2 card that gives neither
  (4.34624679 V at the drain with `RSH=10` where the card without it gives
  4.34252507 V, for 5 V through 1 kΩ, 3 V on the gate and 10 Ω under the
  source).
- **The bipolar transistor implements the Gummel–Poon currents in one
  device for NPN and PNP, with limits on its parasitics.** The currents
  and their analytic derivatives share `BJT::evaluate`. Forward-active,
  saturation, reverse-active and high-injection currents agree with
  ngspice-47 within 2e-5 relative error (run on 2026-11-15;
  `tests/unit/test_bjt_gummel_poon.cpp`). The share of GMIN in the base
  current is not ngspice-45.2's: for a card without parameters at
  V<sub>BE</sub> = 0.6 V, V<sub>CE</sub> = 1 V, ngspice-45.2's base
  current rises by GMIN × 0.2 V and its collector current by GMIN × 1.4 V
  (run 2026-11-29, `.OPTIONS GMIN` from 1e-12 to 1e-10). kirimaspice's
  hold GMIN × (0.6 V/BF − 0.4 V/BR) and GMIN × 1.4 V, by its equations
  and a hand calculation at the default GMIN, not by a run that changes
  GMIN. At the default GMIN
  the base currents are 1.187147532e-08 A here and 1.187216280e-08 A
  there, 6·10<sup>−5</sup> apart, of which 0.8·10<sup>−5</sup> is the
  thermal voltage's; where ngspice-45.2 puts GMIN in the
  base current is not confirmed (to check, change V<sub>BE</sub> and
  V<sub>BC</sub> one at a time in such a run). RB, RBM and IRB give the base
  resistance through an accessor, but that resistance is not stamped, so
  a card with RB, RE and RC has two of its three series resistances. A
  negative RE or RC is named in a warning and not used, where ngspice-45.2
  puts the negative resistance in the circuit (with RE=−1 it finds no
  operating point for 0.75 V on the base and 5 V through 100 Ω to the
  collector; run 2026-11-29). The
  substrate junction, XTF, VTF, ITF, PTF and XCJC are not
  modelled. The transient integrates the
  voltage-dependent capacitances rather than the junction charges, and
  AC and transient omit the derivative of B-E charge by VBC. Temperature
  scales IS, ISE, ISC, BF and BR by SPICE's Gummel–Poon laws (since
  `ba291cd`), but not the junction potentials or the depletion
  capacitances (read in the code at `ba291cd`).
- **`.MODEL` has no SCR or TRIAC type:** `S` and `Y` take `NAME=value`
  parameters on their lines only, and a model name there is an error.
- **`.SENS` gives the sensitivities to the parameters the devices expose
  and to the sources' values, not to every parameter ngspice lists.**
  ngspice-45.2 has a vector for each instance and model parameter (`r1_m`,
  `d1_area`, `d1:tnom`); here a resistor has its resistance, a diode `IS`
  and `N`, a bipolar transistor `IS`, `BF`, `NF`, `BR`, `NR` and `VAF`, a
  level-1 MOSFET `VTO`, `KP`, `W` and `L`, and a JFET or a BSIM4 device
  has no rows. A diode's `RS` is the row of its internal resistor,
  `<name>#rs`, a bipolar transistor's `RE` and `RC` those of
  `<name>#re` and `<name>#rc`, and a level-3 MOSFET's `RD` and `RS` those
  of `<name>#rd` and `<name>#rs`. A parameter whose value is 0 is named as not computed,
  which leaves out a threshold `VTO` of 0; so are the FinFET's `NFIN`, a
  count, and `U0`, `TOX` and `VSAT` of BSIM3, which the device lists but
  does not set.
  The AC form, `.SENS <output> AC ...`, is a parse error, and the `sens`
  command of a `.control` block is not run. Each parameter costs one
  factorization of the circuit's matrix (run on 2026-11-28).
- **`.MC` (also `.MONTECARLO`), `.PZ`, `.DISTO`, `.PORT`, `.WCASE` and
  `.OPTIMIZE` are read but not run, each named in a warning;
  `.PRINT DC`, `.PRINT TRAN` and `.PRINT AC` are printed, `.SAVE` limits
  the output files, and `.STEP` runs the first `.STEP` line only (a
  second is named in a warning).** `.TITLE` and unknown
  directives are ignored with a warning. `.PZ` and `.DISTO` are read in
  forms of their own: ngspice's `.pz in 0 out 0 vol pz` and
  `.disto dec 10 1k 10k` are parse errors here (run on 2026-12-06 at
  `60c52d5`).
- **`.MEASURE` is evaluated in part of its forms.** `DERIV`
  (which ngspice-45.2 rejects too) and
  `GOAL` are named in a warning and not evaluated, and so are the measures
  of analyses other than the transient, the DC sweep and AC. On the right
  of `WHEN`, a signal is read and an expression that holds one is not; in
  AC the signal may be a part (`when vdb(a)=vdb(b)`), where ngspice-45.2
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
- **A `.control` block runs `op`, `dc`, `tran` and `ac` in the program's
  order, each kind once,** not in the order of the block as ngspice does.
  `noise`, `pz`, `sens` and the other commands the block does not know are
  named in a warning and not run; `plot`, `set` and `run` are not run either and
  are named only in an info message (run on 2026-12-06 at `60c52d5`).

## Analyses

Measured with the program built from commit `91af284`, unless an entry
says otherwise.

- **`TRTOL`, `CHGTOL`, the `LTE_*` options, `ERROR_EST` and `MAXORD` have
  no effect**, because they act on the adaptive path that the program
  does not use (read in the code).
- **No convergence aid is on by default.** Source stepping, Gmin
  stepping, dynamic Gmin, the continuation method and the
  pseudo-transient fallback run only when `.OPTIONS` asks for them, so a
  DC solve that Newton's method alone does not finish fails. What
  ngspice-47 does by default is not confirmed. An example is a VDMOS of
  the default card with 20 V over 10 Ω at its drain: the operating point
  converges with 14 V at the gate and fails with 15 V, where
  `.OPTIONS SOURCE_STEPPING=1` finds V(d) = 0.20693 V and
  `GMIN_STEPPING=1` does not (run on 2026-11-28 at `a66191a`).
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
- **Of the devices, only the diode (since `36d8f96`), the bipolar
  transistor and the JFET carry a GMIN across their junctions.** The GaN
  HEMT, the FinFET, the VDMOS and the IGBT have 10<sup>−12</sup> S between
  drain and source (collector and emitter) instead: turned off with 10 V
  across, each draws 10<sup>−11</sup> A. The level-1 and level-3 MOSFETs,
  BSIM3 and the SiC MOSFET stamp theirs in `stamp_dc_linear`, which no
  solver calls for a nonlinear device, so they have none and draw 0 A in
  that circuit (run on 2026-11-28 at `2b15f94`). SPICE puts it across the
  bulk junctions, which these models mostly do not have (read in the code
  at `63ce9a6`).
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

- **BSIM4 noise and the BSIM4 parameter extractor use a separate,
  simplified current model.** The operating point, DC, transient and AC
  analyses evaluate BSIM4 through `BSIM4Core` (`src/devices/bsim4_core.cpp`).
  The noise sources (`MOSFET_BSIM4::get_noise_sources`) and
  `BSIM4ParameterExtractor` instead use `compute_drain_current` and
  `compute_threshold_voltage` in `src/devices/mosfet_bsim4.cpp`.
  The noise is far from ngspice-45.2's (run 2026-11-29: the card of
  `validation/bsim4_vdsat_branch.cir`, W = 5 µm, L = 45 nm, the drain
  through 1 Ω, at 1 kHz). ngspice-45.2's channel noise `onoise.m1.id` is
  4kT × 5.48·10<sup>−3</sup> S at V<sub>GS</sub> = 1.0 V, V<sub>DS</sub> =
  1.50 V (g<sub>m</sub> 1.24·10<sup>−2</sup> S, g<sub>ds</sub>
  5.7·10<sup>−3</sup> S) and 4kT × 1.47·10<sup>−2</sup> S at
  V<sub>GS</sub> = 1.5 V, V<sub>DS</sub> = 0.049 V (g<sub>m</sub>
  5.5·10<sup>−4</sup> S, g<sub>ds</sub> 1.30·10<sup>−2</sup> S), so no
  multiple of g<sub>m</sub> gives both. kirimaspice's
  4kT·(8/3)·g<sub>m</sub> is 4kT × 2.86·10<sup>4</sup> S and
  4kT × 1.58·10<sup>−3</sup> S there, the first about 5·10<sup>6</sup>
  times ngspice-45.2's power. Its g<sub>m</sub> is the quotient of two
  currents of the separate model 1 µV apart, 1.07·10<sup>4</sup> S at the
  first bias for a current of 3.55 mA; why is not confirmed (to check,
  print the two currents of the quotient in
  `MOSFET_BSIM4::get_noise_sources` at that bias).
  ngspice-45.2 also has flicker noise on a card without `KF`
  (`onoise.m1.1overf`, 1.87·10<sup>−8</sup> V/√Hz at the first bias);
  kirimaspice has it only with `KF`.
- **BSIM4 has no DC model of its source and drain junctions.** ngspice-47's
  `i(vd)` holds their GMIN currents as well (10<sup>−12</sup> S times the
  junction voltage), which shows below the threshold: for the card of
  `tests/unit/test_bsim4_reference.cpp` at V<sub>GS</sub> = 0.2 V the
  channel currents agree and `i(vd)` is larger by GMIN·V<sub>DB</sub>.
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
- **BSIM4 uses simplified Meyer capacitances for `CAPMOD=0` and `1`.**
  The default `CAPMOD=2` uses `BSIM4Core::intrinsic_charges` for AC and
  transient analysis. Overlap, outer fringe (`CF`) and junction
  capacitances are calculated separately. When `PS` or `PD` is omitted,
  the isolation perimeter follows the finger layout for the supported
  default geometry (`GEOMOD=0`, zero diffusion lengths). Each finger
  also contributes a gate-edge junction capacitance on both sides.
- **BSIM4's MOBMOD 3 (the high-k mobility model) to 6 are computed as
  MOBMOD 0,** and the card is named in a warning. MOBMOD 0, 1 and 2 follow
  the BSIM4 4.8.3 code.
- **BSIM4's threshold differs from ngspice-47's by up to 10 µV with body
  bias** (1 µV at V<sub>BS</sub> = 0, 6 to 10 µV from −0.5 V to −3 V, for
  the card of the reference test). The cause is not confirmed; the BSIM4
  code's k/q (8.617087·10<sup>−5</sup> V/K) differs from the one
  kirimaspice uses (CODATA, 8.617333·10<sup>−5</sup> V/K) by 2.8·10<sup>−5</sup>,
  which moves φ by about 12 µV (an estimate, not checked). VBSC, the lower
  limit of V<sub>bseff</sub>, which was 0 before `74ba4d2`, was one
  cause: with it the current at V<sub>BS</sub> = −1 V went from −5.0e-5 to
  +1.1e-5 relative to ngspice-47's. How much of the threshold difference
  above remains is not confirmed (measure V<sub>th</sub> again with the
  reference test's card).
- **Some BSIM4 parameters and limits are not BSIM4's.** `RDSWMIN`,
  `RDSMOD` and `TEMPMOD` are not read from a card. A card with
  `DROUT = 0` gives −8.7e5 A and one with `DSUB = 0` 1.2e-3 A, where
  ngspice-47 turns the device off. Other exponential limits (AGS, the
  smoothing of V<sub>gsteff</sub>) take `MAX_EXP` = 2.353853e15, not
  BSIM4's 5.83e14 (not compared with ngspice-47). The guard for
  `DVT1 = 0` and a clamp of the DIBL shift to ±0.5 V are not BSIM4's (run
  and read on 2026-11-21 at `63ce9a6`).
- **BSIM4's gm, gds and gmb are central differences of its drain current**
  (`BSIM4Core::evaluate`), so a stamp evaluates the current seven times.
  `BSIM4Core::compute_cdrain` still computes analytic derivatives, which are
  not used.
- **The level 3 MOSFET differs from ngspice-47 where ngspice-47 departs
  from the published equations.** Level 3 follows SPICE's level 3 as
  published (Vladimirescu and Liu, UCB/ERL M80/7, 1980), and agrees with
  ngspice-47 to 2·10<sup>−5</sup> wherever channel-length modulation does
  not act. With KAPPA and NSUB, ngspice-47 modulates the channel length
  below VDSAT as well and shifts it above: its dL<sup>2</sup>/(KAPPA
  X<sub>d</sub><sup>2</sup>) is V<sub>DS</sub> − 7/8 V<sub>DSAT</sub> above
  VDSAT and V<sub>DSAT</sub>/8 (V<sub>DS</sub>/V<sub>DSAT</sub>)<sup>8</sup>
  below (inferred from its results; not found in its documentation), where
  the published equations have V<sub>DS</sub> − V<sub>DSAT</sub> above
  VDSAT and nothing below. The difference is up to 4.2 % next to VDSAT and
  below 1 % far above it. A card without PHI gets PHI = 2 V<sub>t</sub>
  ln(NSUB/n<sub>i</sub>) with n<sub>i</sub> = 1.45·10<sup>10</sup>
  cm<sup>−3</sup>, which is 0.08 % above ngspice-47's (whose results
  correspond to n<sub>i</sub> ≈ 1.466·10<sup>10</sup> cm<sup>−3</sup>; the
  cause is not confirmed). Level 3 has no DC junction diodes (ngspice-47's
  current includes them when a junction is forward biased), no
  temperature dependence (it reads TNOM), and no capacitances in the
  transient.
  With VMAX and KAPPA together, level 3 differs from ngspice-47 by up to
  12 % at V<sub>DS</sub> = 10 V; the cause is not confirmed.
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
  `U0` (or `UO`) 600 cm²/Vs by default, as in ngspice-45.2; the gate
  capacitance that `TOX` gives there (at 1 GHz, 0.994796676 − 0.071946157j
  at a gate fed through 1 kΩ, against 1 without `TOX`) is not built, and a
  card with `TOX` says so in a warning. The
  level-1 channel noise is ngspice-45.2's (4kT × 3.33333·10<sup>−4</sup> S
  for g<sub>m</sub> = 5·10<sup>−4</sup> S). Level 3, the MESFET, the SCR and the TRIAC
  have no temperature model: their noise sources take the circuit's
  temperature, as those of every device do and as ngspice-45.2's MESFET
  does (run 2026-11-29), and their currents do not change with it. `TNOM`
  on the cards of the MESFET, the SCR and the TRIAC is read and changes
  nothing in an analysis.
- **The MESFET has ngspice's `LEVEL=1` only,** Statz's model (0.240741 A
  for BETA 0.1, VTO −2 V, B 0.3, ALPHA 2, VGS = 0 and VDS = 1 V, as
  ngspice-47 gives, run on 2026-11-21); its other levels, other models,
  are an error. The gate junctions and the charge model of ngspice's
  MESFET are not modelled; `CGS`, `CGD` and `CDS` are constant. Curtice's
  model is the library's only (`MESFETModel::CURTICE`). The defaults are
  ngspice-45.2's since 2026-11-29, and `CDS`, which ngspice-45.2's MESFET
  does not have, is 0 by default. A `VTO` written on a `PMF` card is read
  with the device's sign here and in the N-channel frame in ngspice-45.2:
  at V<sub>GS</sub> = +1 V and V<sub>DS</sub> = −3 V, `VTO=2` gives
  1.92308·10<sup>−3</sup> A here and 4.01·10<sup>−12</sup> A there, and
  `VTO=-2` 0 A here and 1.92308·10<sup>−3</sup> A there; a card without
  `VTO` gives 1.92308·10<sup>−3</sup> A in both (run 2026-11-29).
- **The JFET is ngspice's level 1 without its doping tail and its
  noise.** `B` other than 1 is not used. The capacitances are integrated
  at the voltage of the last accepted point, as the diode's are, not as
  charges; a gate step through 10 kOhm into 1 pF differs from
  ngspice-45.2 by 1.5 mV at most (run 2026-11-28). The device has no
  noise sources of its own; `RD` and `RS`, which are resistors of the
  circuit, have their thermal noise. `.OPTIONS VOLTAGE_LIMITING=0` does
  not turn off the limiting of its gate junctions: the JFET does not
  take `Device::set_voltage_limiting` (read in the code at `60c52d5`).
- **The FinFET is a simplified square-law model** (`src/devices/finfet.cpp`).
  Below the threshold its current is β·V<sub>t</sub><sup>2</sup>·exp(…)·(1 −
  exp(−V<sub>DS</sub>/V<sub>t</sub>)), which at the threshold is about
  β·V<sub>t</sub><sup>2</sup> where the square law above it starts at 0, so
  the current jumps there (read in the code). W<sub>eff</sub> is
  NFIN·HFIN, without the fin's other side and top. Drain and source are not
  swapped when V<sub>DS</sub> < 0, and `TFIN` and `VSAT` are read but not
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
- KLU is the only working linear solver. The SuperLU_DIST backend of the
  library is a placeholder, and the program has no option to choose it.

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

- **Three places read a signal such as `v(out)` or `i(V1)`.**
  `solvers::output_signal` reads it for `.TF`, `.SENS` and `.MEASURE`,
  `print_columns` in `src/main.cpp` for `.PRINT`, and
  `TransientSolver::run_fourier_analysis` for `.FOUR`. They differ:
  `.MEASURE` takes `v(a,b)`; `.PRINT TRAN v(a,b)` is left out with the
  warning `no such node or voltage source` (run on 2026-11-28), and
  `.FOUR` gives the error `Node not found for Fourier analysis` for it.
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

# Known issues

[日本語](KNOWN_ISSUES.ja.md) · This English text is the main version; the Japanese version follows it, and where they differ, this text holds.

This list holds what has been measured or read in the code. Measurements
were made on 2026-11-14 on macOS 27.2 (arm64) with GCC 16.2.0, CMake 4.4.4
and SuiteSparse 7.6.1 unless an entry says otherwise. On 2026-12-06 every
entry was checked against commit `60c52d5`, by a run or in the code and its
history; an entry whose result did not change keeps the date and commit of
its measurement. The runs at `60c52d5` used a Release build on macOS 27.2.1
(arm64) with GCC 16.2.0, CMake 4.4.4 and SuiteSparse 7.7.0.

The entries were updated with the program since; those changed after that review give
the date of their own runs. What a release corrected is in the [release notes](CHANGELOG.md).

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
- ngspice-47 reproduces the reference data of `validation/` and
  `tests/validation/` from the decks beside it (2026-12-24); the version that
  first wrote most of the older files is not recorded.
  [validation/README.md](validation/README.md) lists the files, and
  `tools/check_references.py` repeats the comparison. The comparison tests
  pass on Linux (x86-64) and macOS (arm64); Windows is not confirmed.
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
  1 ps step, 10 ns duration). With v0.0.3 on macOS, the maximum absolute
  voltage errors against ngspice-47 are 2.47 mV at n1, 1.93 mV at n2
  and 2.25 mV at n3 (2026-12-26). The limit is 50 mV at each node.
- At commit `02261a2` on macOS, CTest had 1188 tests: 1158 passed, 22 were
  skipped (the twenty comparison tests, which looked for their data in the
  wrong directory then, `TemperatureSweepValidation` and
  `VdsatBranchSelection`), 7 failed and 1 was disabled.
- Since `f87b3130`, `MinimalBJTPhase` and `BJTWithRbPhase` check the
  bias voltages and both components of the AC voltages at the base and
  collector against the transport equations. Both models omit charge.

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
- **A diode of `LEVEL=3`** has the area and the perimeter of its `W` and `L`, but not the
  overlap capacitances, whose parameters are named in a warning. `M` counts
  once; ngspice-47 applies it twice beside `W` and `L`, so that `M=2` gives four times
  the current (run 2027-01-02). Where the diode's other parameters give other
  results than in ngspice-47 and PSpice is listed under
  [Diodes in ngspice and PSpice](docs/REFERENCE_MANUAL.md#diodes-in-ngspice-and-pspice).
  Its currents differ from ngspice-45.2's by 6·10<sup>−6</sup> at most with
  `XTI`, `EG` and `TNOM` on the card; 5.5·10<sup>−6</sup> of that is in
  the thermal voltage at 27 °C, where the 2019 values of k and q, which
  kirimaspice takes, and those of 2014 give by hand this program's
  current and ngspice-45.2's. The diode's `FC` is as ngspice-45.2 takes it,
  a negative one too, but one from 1 on is an error here: ngspice-45.2
  takes that card and has no capacitance (NaN) above VJ (run 2026-11-29).
  A negative `KF` of the diode is named in a warning and not used;
  ngspice-45.2 takes it and gives NaN for the flicker noise and for the
  spectrum (run 2026-11-29).
- **Notes on other cards.** For BJT junction charges and level-1 and level-3 MOSFET gate
  overlaps, see the [device integration table](docs/TRANSIENT_ANALYSIS.md#device-model-limits).
  A top-level `.OPTIONS TNOM` supplies the default for cards that omit `TNOM`, including
  level-1 MOSFETs. Inside a `.SUBCKT`, the simulator warns and ignores the
  option. ngspice-47 applies it globally when that subcircuit is instantiated
  (checked 2026-12-17).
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
- **`AREA`, `M`, `TEMP` and the cards of `R`, `C` and `L` differ from
  ngspice-47 in a few places** (run 2026-12-24; elsewhere the two programs
  agree within 7·10<sup>−6</sup>, and within 4·10<sup>−5</sup> for the noise,
  which ngspice prints with fewer digits).
  - With `AREA=2` alone, ngspice-47 gives a forward-biased base–collector
    junction of a bipolar transistor four times the current; here it is twice
    ([the other differences](docs/REFERENCE_MANUAL.md#bipolar-transistors-in-ngspice-and-pspice)).
  - The number after the model of a `Z` line is the area. ngspice-47 has it in
    its manual and ignores it without a message. It also ignores `DTEMP` of
    BSIM4 and refuses `TEMP` of BSIM3 and BSIM4 and both of a `Z`; here all
    of them act.
  - `SHORT` and `NARROW` of a resistor card are taken from the length and the
    width once, as the ngspice manual has it. ngspice-47 takes them twice.
  - `DEFW` is 1 µm where neither it nor `W` is given, as in the ngspice manual,
    with a warning. ngspice-47 takes 10 µm.
  - `DEFL` of a capacitor card is the length of a line without `L`. ngspice-47
    does not use it.
  - A resistor that gets a value from neither its line nor its card is an
    error. ngspice-47 takes a length of 10 µm with `RSH`.
  - [A resistance of 0](docs/REFERENCE_MANUAL.md#resistors-capacitors-and-inductors) is a short here.
    ngspice-47 puts a conductance of 10<sup>12</sup> S in its place, beside which
    smaller ones lose their digits: in the middle of a divider of 1 V it gives
    0.506 V between resistors of 1 kΩ, 0.291 V between 10 kΩ and a singular
    matrix between 100 kΩ, where the value is 0.5 V (run 2027-01-02).
  - A negative resistance has the thermal noise of its amount here. ngspice-47
    subtracts it from that of the others: 4.99 nV/√Hz with 1 kΩ and −3 kΩ
    in parallel, here 7.05 nV/√Hz (run 2027-01-02).
  - `K` beyond −1 and 1, and `K` with a negative inductance, are errors.
    ngspice-47 computes with them (run 2027-01-02).
  - `POLY` on a `C` or `L` line is an error; write the capacitance or inductance
    as [an expression](docs/REFERENCE_MANUAL.md#elements-given-by-an-expression).
    The geometry of an inductor card (`CSECT`, `DIA`, `LENGTH`, `NT`, `MU`) is
    named in a warning and not used.
- **Expressions differ from ngspice-47 in a few places** (run 2026-12-24; of
  258 lines and expressions compared, the others agree).
  - A power of a negative number is that of mathematics: `(-0.7)^3` is −0.343 in
    braces too, where ngspice takes |x|<sup>y</sup>, and `(-0.7)^0.5` is an
    error there. `pow(0,0)` is 1.
  - A sign behind an operator comes after the power, `{2*-3^2}` is −18, and that of an
    exponent after the powers behind it, `{2^-3^2}` is 1/512. In braces and `.PARAM`
    ngspice takes the sign first, 18 and 1/64; in its `B` sources and commands
    the values are those of kirimaspice (run 2026-12-26). Brackets give one value everywhere.
  - `V={k}*V(a)+1` and `V=V(a)*{k+1}` take a value in braces as a whole. ngspice
    puts its text in the place, so that the second is `V(a)*k+1` there.
  - `limit(x, low, high)` with three arguments is an error; ngspice gives 0.
    The gates (`AND`, `OR`, ...) of `E`, and `\\` as a division of whole
    numbers, are not supported.
  - `HERTZ` is 0 in the operating point of an `.AC`. ngspice-47 solves the
    operating point again at every frequency, with that frequency in `HERTZ`,
    so that a circuit whose bias depends on it has other small signals there.
    `.PZ`, `.DISTO` and `par('...')` do not take it.
  - `FREQ` of `E` and `G`: between the entries of a coarse table the values of
    `.AC` differ from those of ngspice's `xfer`, and from those of `.TRAN`
    ([tables](docs/REFERENCE_MANUAL.md#a-table-in-the-transient)).
  - `LAPLACE` takes a ratio of polynomials of `s` only: a delay `exp(-s*T)`
    and a root of `s` are errors
    ([transfer functions](docs/REFERENCE_MANUAL.md#transfer-functions)).
  - [`TEMPER`](docs/REFERENCE_MANUAL.md#the-temperature-in-a-value) may stand
    in every expression; ngspice-47 has no value for it in those of `V` and
    `I`, on an `X` line and in `.IF`. It is the temperature of the
    circuit, also in an element with a `TEMP=` of its own. Where values read
    it, a `.DC TEMP` reads the netlist at every point: 200 points of a circuit
    of 400 elements take 3 s in place of 0.1 s.
  - `ddt()` acts in AC, where ngspice gives 0 for it, and may stand inside
    another.
  - `M` multiplies the current of a source; on a voltage it is named in a
    warning and not used. ngspice multiplies the voltage. With `M` a `C=` has
    almost no capacitance there, and it ignores `M` of a `Q=`, `TC1` and `TC2`
    of a `C=` and `DTEMP` and `TEMP` of an `R=`, which act here.
  - At a corner of `pwl`, `abs` or `table` the slope is the mean of both sides,
    and at a step, as of `u(x)` at 0, it is large. Move the operating point off
    such a point before an AC analysis.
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
  backward Euler (code at `bbf12e0`). The laws of the temperature, the areas and
  the quasi-saturation are in the reference manual,
  [Bipolar cards](docs/REFERENCE_MANUAL.md#bipolar-cards). VBIC, HICUM, and
  `XCJC2` and `XCJS` of PSpice are not implemented.
- **In AC, a bipolar transistor whose base resistance changes with the bias
  (`RBM` other than `RB`) differs from ngspice-47.** That program leaves the
  slope of the resistance out of AC, noise, `.TF` and the poles. For
  `IS=1e-15 BF=150 VAF=80 IKF=10m RB=200 RBM=20 RC=2 RE=0.5`, V<sub>B</sub> =
  0.8 V behind 10 Ω and 200 Ω from the collector to 5 V, the gain is −26.861 in
  its AC. The slope of its own DC curve is −29.069, the value here (run
  2027-01-02). The DC currents agree.
- **The defaults of `VDMOS` cards are ngspice's, not LTspice's**
  ([Power MOSFET cards](docs/REFERENCE_MANUAL.md#power-mosfets-in-ngspice-and-ltspice)).
- **Only diodes and `VDMOS` cards heat themselves (`THERMAL`),** and of several operating
  points the program gives the one that the devices reach from the ambient temperature
  ([Self-heating](docs/REFERENCE_MANUAL.md#self-heating-of-power-devices)).
- **`.MODEL` has no SCR or TRIAC type:** both take `NAME=value`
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
  which leaves out a threshold `VTO` of 0; so is the FinFET's `NFIN`, a
  count.
  Each DC parameter costs one factorization of the small-signal matrix.
  AC sensitivity includes changes in DC bias. In a 1 kΩ series resistor
  feeding a diode (IS = 1 pA, N = 1) at 0.64 V DC with 1 V AC excitation,
  the 100 Hz derivative of the diode voltage phasor with respect to source
  bias is −0.69428 V/V. Separate ngspice-47 AC runs at 0.6399 and 0.6401 V
  confirm this derivative. Its `sens` command reports zero for this bias
  derivative (checked 2026-12-17).
- **`.PRINT DC`, `.PRINT TRAN`, `.PRINT AC` and `.PRINT DISTO` are printed,
  `.SAVE` limits the output files, and `.STEP` runs the first `.STEP` line only (a
  second is named in a warning).** `.TITLE` and unknown
  directives are ignored with a warning.
- **`.DISTO` takes the excess phase (`PTF`) of a bipolar transistor to its first
  order in the frequency.** In a stage with `PTF=30` and `TF=50p` at 100 MHz the
  second harmonic differs by 0.08 % and the third by 0.13 % from those of a
  transient. A `B` source that is not linear in its `ddt()`, as with a product of
  two or one inside another, or that has an
  [integral or a delay](docs/REFERENCE_MANUAL.md#integrals-and-delays), is an error in `.DISTO`;
  `.PZ` does not take integrals and delays either.
- **`.MC` gives statistics of the operating point and of `.MEASURE` only.** The
  results of `.TF`, `.SENS`, `.PZ`, `.NOISE`, `.DISTO`, `.FOUR` and `.SP` are not repeated,
  and a netlist with a `.CONTROL` block runs without `.MC`. With one seed the
  numbers are the same on every run of one build; another C++ standard library
  may draw others.
- **`.SP` writes the S-parameters to a Touchstone file only.** `.PRINT` and
  `.MEASURE` cannot read them, and the noise parameters that ngspice computes
  for a `donoise` of 1 are not computed (a warning says so).
- **`.PZ` takes no transmission line, and rounds many equal roots.** A line
  (`T`, `O`) has infinitely many poles, and the analysis stops with its name.
  A root that a circuit has n times is found to about the n-th root of the
  rounding, 10⁻¹⁶, where the stages act on each other; equal stages with ideal
  buffers between them keep their roots exactly. A transistor amplifier of
  nine poles and eight zeros agrees with ngspice-47 to 3·10⁻⁶, and an RC
  ladder of 100 sections with its analytic poles to the seven printed digits
  (2026-12-24).
- **`.MEASURE` is evaluated in part of its forms.** `DERIV`
  (which ngspice-45.2 and ngspice-47 reject too, and which a person
  decided on 2026-12-06 to leave so) is named in a warning and not
  evaluated, and so are the measures of analyses other than the transient,
  the DC sweep and AC. In an expression of signals, `par('...')`
  or `par({...})`, `TIME` is zero outside transient
  analysis, as for B sources here. In a DC sweep from 0 to 1 V by 0.01 V,
  ngspice-47 evaluated `TIME` as 0.39 at 0.40 V. A separate signal on the
  right can also specify its own component (`when vdb(a)=vdb(b)`), where ngspice-45.2
  reads `v(...)` and `i(...)` only and stops with `Undefined parameter
  [vdb]` (run on 2026-11-29). A `PARAM`
  may name measures of other analyses, where ngspice-47 stops with
  `Undefined parameter` (run on 2026-12-24). The `meas`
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
  read as a `.MEASURE` line and printed with its analysis, wherever it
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
- **A `.control` block runs `op`, `dc`, `tran`, `ac`, `tf`, `sens`, `pz`,
  `noise`, `disto`, `sp` and `run` in its order,** each with the device settings at that
  command. `plot` is logged and not used, commands that the program does not know, such as `show`, `listing` and
  `rusage`, are named in one warning each, and `quit` and `exit` end the block. `shell` is left out on purpose, as it runs programs.
  [Other differences](docs/REFERENCE_MANUAL.md#variables-and-functions-in-a-control-block) from ngspice-47 are in the manual. ngspice-47 runs the analysis lines of the netlist after the
  block in every case; here they are not run after a `run`, nor those of an
  analysis that the block has as a command.
- **[Model libraries](docs/spec/MODEL_LIBRARIES.md) are read as in ngspice-47** (run 2027-01-02) but for:

  | Case | kirimaspice | ngspice-47 |
  | --- | --- | --- |
  | a `.PARAM` in a branch of `.IF` that is not taken, in a subcircuit | does not count | counts |
  | `X1 a s r=k`, where the subcircuit `s` has a parameter `k` too | the `k` around the line | the `k` of `s` |
  | two `.OPTIONS SCALE` | the last, with a warning | the first |
  | a `.SUBCKT` inside an `.IF` of another one | an error | read, whatever the condition |
  | in a subcircuit, `R1 a b rm w=w r='<expression of voltages>'` | the expression | the value of `W` in ohms, almost a short circuit |
  | `.CSPARAM` | not read | read |

  The fifth case is the body of the poly resistors of GF180MCU: in ngspice-47 only their contacts are left.
- **A node that only capacitors reach has 0 V at the operating point here**, and ngspice-47 gives it another voltage
  (run 2027-01-02): 0.990 V between two capacitors of 1 µF from 1 V to 1 kΩ. A BSIM4 transistor whose gate is
  behind 10 fF is off here and on there. AC of linear circuits agrees. Give the voltage with `.IC` for a transient, or with a resistor.
  [Rules](docs/spec/FLOATING_NODES.md)

## Analyses

Measured with the program built from commit `91af284`, unless an entry
says otherwise.

- **Adaptive steps without a `METHOD` damp an oscillation,** as BDF2 does. An
  LC circuit (1 mH, 1 µF, a step of 10 V, `.TRAN 1u 2m 0 2m UIC`) is up to
  3.4 V off after ten periods with `ADAPTIVE_STEP=1` (557 points) and
  1.7 V with `METHOD=TRAP` (432 points). Name `METHOD=TRAP` for oscillators
  and lower `LTE_RELTOL`: with 1e-5 the error is 0.07 V in 1978 points
  (measured 2026-12-24).
- **Transients of BSIM circuits that switch take about as long as in ngspice-47.** Those of BSIM4 inverters execute
  1.1 to 1.2 times as many instructions. The other circuits of this table take less time:

  | Transient | `fc9cb30` | 2026-12-26 | ngspice-47 |
  | --- | ---: | ---: | ---: |
  | [Ring oscillator](tests/benchmarks/ring_oscillator.py) of 21 BSIM3 inverters, 5 ns in steps of 1 ps | 0.52 s (5.29 G) | 0.23 s (2.57 G) | 0.24 s (2.30 G) |
  | The same with BSIM4 | 0.75 s (7.68 G) | 0.31 s (3.50 G) | 0.32 s (3.14 G) |
  | [Logic at rest](tests/benchmarks/logic_at_rest.py): one of 8 chains of 5 BSIM3 inverters switches, 5 ns in steps of 1 ps | 0.83 s (8.47 G) | 0.20 s (2.59 G) | 0.46 s (4.27 G) |
  | The same with BSIM4 | 1.07 s (10.84 G) | 0.29 s (3.64 G) | 0.61 s (5.88 G) |
  | [RC ladder](tests/benchmarks/rc_ladder.py) of 200 sections, 10 µs in steps of 1 ns, far-end voltage saved | 0.34 s (3.70 G) | 0.09 s (1.06 G) | 0.23 s (1.80 G) |
  | The same, all 203 vectors saved | 0.41 s (4.39 G) | 0.10 s (1.07 G) | 0.27 s (1.98 G) |

  With ten RC sections of wiring behind each inverter, the ring of BSIM4 inverters takes 0.50 s (4.96 G), and
  0.48 s (4.03 G) in ngspice-47.

  Each value is the processor time of the fastest of seven runs, the
  programs of a row in turn, on a machine that other work also used (macOS arm64,
  Release, binary raw output); in brackets, the instructions it executed, on which
  the other work has little effect. The points of kirimaspice are those of `fc9cb30`, and the voltages
  of both rings are as near as before to those of a run with
  `RELTOL=1e-9`, 2.1 µV. ngspice-47 takes about as many points:
  5 018 against 5 001 on the rings and 10 015 against 10 001 on the ladder.
  On the BSIM4 ring it needs 10 065 Newton iterations, kirimaspice 6 205
  (`fc9cb30`: 13 375).
  - The iterations start on the parabola through the last three points where the waveforms are smooth, and end
    where the next one would change the solution by no more than 10<sup>−4</sup> of the tolerance
    ([rule](docs/SOLVER_ALGORITHMS.md#decide-that-the-iteration-has-converged)):
    1.2 for each step instead of 2.7. The check of Kirchhoff's current law
    leaves the system of the next iteration, so a nonlinear device is stamped once for
    each iterate.
  - Linear elements are stamped once per step. Their entries of the matrix are kept while
    the step's length and method stay the same; only the right-hand side is new.
  - A BSIM device is evaluated once for the voltages of an iterate. A
    transistor whose voltages have moved by no more than 12 µV
    is not evaluated again: its tangent holds, for the channel, the junctions and the overlap
    capacitances. This saves most where a circuit is at rest.
    The matrix keeps the places of its entries while the pattern stays the same, and
    KLU keeps its pivots while they suit the values.
  - On the BSIM4 ring the time that remains goes to the equations of the transistors
    (about a third), to writing their stamps and keeping their history (as much)
    and to the factorization, the solutions and their check (a sixth); on the BSIM3 ring the
    equations take a third too.
  - The matrix of the RC ladder stays the same, and one factorization serves nearly all
    steps (4 for 10 002 systems). About a third of its time goes to the solutions and their
    check, and about a fifth each to the stamps and the history of the elements and to the
    check of Kirchhoff's current law.
  - The check of the current law takes the linear elements together, as one sum. Of the others
    it reads only the rows that a device writes. `B` sources do not name them, so it reads every
    row for each of these.

  To reproduce, run
  `python3 tests/benchmarks/ring_oscillator.py --bsim 3 --stop 5n > ring.cir`,
  `python3 tests/benchmarks/logic_at_rest.py --bsim 3 > rest.cir`
  or `python3 tests/benchmarks/rc_ladder.py > ladder.cir` (`--all-nodes`
  saves all signals), then time
  `build/kirimaspice ring.cir --log-level error --raw-binary-out k.raw`
  and `ngspice -n -b -r ng.raw ring.cir`.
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
  prints 1.619906e-6 V (run 2026-11-28), and so does ngspice-47 (run 2026-12-27). `onoise_total` and the spectra
  agree.
- **`.WCASE` looks at the limits of the parameters and at their nominal values
  only.** An output that peaks between them goes further than the printed worst
  case.
- **`.OPTIMIZE` finds an optimum near the initial values.** It is the best of all
  only if the output has a single one within the bounds; start from other values
  to look for others. `BOBYQA` and `NELDERMEAD` take no `CONSTRAINT`.
  The optimum is printed and does not change the results of the other analyses.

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

- **A switch without hysteresis that acts on its own control has no solution
  at its threshold.** On, it takes the control below the threshold, and off,
  above it. The transient stops there, as ngspice-47's does (an RC charged
  through 1 kΩ that its own switch discharges, `VT=5`, run 2026-12-24). Give
  `VH`.
- **The SCR and TRIAC use a static approximation below the holding current.**
  If blocking reaches breakover and the on current would fall below `IH`
  without gate drive, the [model](docs/spec/THYRISTOR.md) joins the breakover
  and holding points by a straight line. With 5 V, 360 Ω, 3 V breakover, a
  grounded gate and the other parameters at their defaults, this gives
  9.51928 mA. AC sees a negative slope there. The model does not predict
  the stability of this operating point, switching time or stored charge.
- **BSIM3 (`LEVEL` 8 and 49) gives every card the equations of BSIM3v3.3.**
  They are written from Berkeley's manual. Against ngspice-47 (run on
  2026-12-24, `tests/unit/test_bsim3_reference.cpp`) the drain current, its
  conductances, the threshold, the charges for `CAPMOD` 0 to 3, the
  junctions, the impact ionization and the thermal noise agree to six
  digits, and the flicker noise to 0.04 %. What is missing or differs:
  - `VERSION` chooses nothing; another version than 3.3 gives a warning.
    For the card `tox=3n vth0=0.5 u0=670
    vsat=8e4` and W/L = 10 µm / 1 µm at VD = VG = 1 V, ngspice-47 gives
    the same current for 3.2.4 and 3.3.0, and a gate capacitance that
    differs by 0.02 %. For other cards, and for versions before 3.2.4, the
    difference is not confirmed; run a card in ngspice with both versions
    to see it.
  - The non-quasi-static model is not there: `NQSMOD` and `ACNQSMOD` other
    than 0 are named in a warning. So are names that are not in Berkeley's
    manual, such as `ACM` and the diode parameters that belong to it.
  - A few results depart from ngspice-47 on purpose. `NCH` from `GAMMA1`
    follows the manual's formula, 0.29 % from ngspice's. A default overlap
    that comes out negative, with a small `DLC` and `CGSL`, is 0, as in the
    manual. `PCLM=0` turns the channel-length modulation off, where ngspice
    stops. `NOIMOD` 5 and 6 give a transistor the same noise when drain
    and source change places.
- **BSIM4 differs from ngspice-47 in the next items.** Apart from them, each
  selector and each parameter of a BSIM4 4.8.3 card changes the DC and AC currents
  of all four terminals as it does there (runs of 2026-12-25).
- **In AC, BSIM4's tunnelling current to the bulk (`IGBMOD=1`) differs
  slightly from ngspice-47.** The current has the factor V<sub>GS</sub> −
  V<sub>BS</sub>, and the BSIM4 4.8.3 code multiplies the derivative of this
  factor by that of the effective body voltage, which does not belong there.
  For `VTH0=0.4 K1=0.35 K2=0 LPE0=0 U0=0.03 TOXE=1.5n NDEP=1e18 VSAT=1e5`,
  W/L = 10 µm / 1 µm, V<sub>G</sub> = 1.2 V, V<sub>D</sub> = 0.3 V and
  V<sub>B</sub> = 0, dI<sub>G</sub>/dV<sub>B</sub> is −7.164e-8 S in the AC of
  ngspice-47. The slope of its own DC current is −7.173e-8 S, the value here
  (run 2026-12-24). The DC currents agree.
- **In AC, BSIM4's velocity limit at the source end (`VTL`) differs from
  ngspice-47.** The limit depends on the oxide capacitance and the channel
  width, which change with the bias; the BSIM4 4.8.3 code leaves the
  derivatives of both out. With `VTL=8e4 XN=4 LC=10n DWG=3e-8 VTH0=0.4`,
  W/L = 0.7 µm / 0.13 µm, V<sub>G</sub> = 1.5 V, V<sub>D</sub> = 3 V and
  V<sub>B</sub> = −0.3 V, g<sub>m</sub> is 3.300e-4 S in the AC of ngspice-47.
  The slope of its own DC current is 3.055e-4 S, the value here (run
  2026-12-25). The DC currents agree.
- **BSIM4's mobility under stress differs from ngspice-47,** which leaves the
  factors of the mobility by `KU0` (with `SA` and `SB`) and by `KU0WE` (with
  `WPEMOD=1`) out; here they are those of the BSIM4 4.8.3 code. With
  `VTH0=0.4 U0=0.05 WPEMOD=1 KU0WE=0.05` and `SCA=2`, the factor is 1.1 and
  the drain current that of `U0=0.055`; in ngspice-47 it is that of `U0=0.05`
  (run 2026-12-25). The saturation velocity, the threshold voltage, K2 and
  ETA0 agree.
- **The noise of BSIM4's gate electrode with `RGATEMOD=2` is larger than in
  ngspice-47.** Here it is that of its resistance, 4kT·R. The BSIM4 4.8.3 code
  (b4noi.c) divides it over the electrode and the channel, and takes for the
  channel a resistance that has the electrode's in it already. With
  `VTH0=0.4 RGATEMOD=2 RSHG=5`, W/L = 10 µm / 1 µm, V<sub>G</sub> = 0.7 V behind
  200 Ω and 2 kΩ from the drain to 1.2 V, the noise at the drain is 10.233 nV/√Hz
  at 100 MHz, and 10.215 there (run 2026-12-25).
- **BSIM4's series resistances of `RDSMOD=1` are 1 mΩ smaller than in
  ngspice-47,** which adds 1 mΩ at the drain and at the source, also where the
  card asks for no resistance. With `VTH0=0.4 U0=0.05 TOXE=2n RDSMOD=1 RSW=0
  RDW=0 RDSW=0`, W/L = 100 µm / 0.1 µm, V<sub>G</sub> = 1.5 V and V<sub>D</sub> =
  0.1 V, the drain current is 30.468 mA, that of `RDSMOD=0`, and 30.452 mA there
  (run 2026-12-25).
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
  without a capacitance (run 2026-12-23) and none with 10<sup>−16</sup> F
  (run 2026-12-24).
- **With a forward-biased body, ngspice-47's level-1 g<sub>mbs</sub> is
  not the derivative of its current; here g<sub>mb</sub> is.** For
  `vto=0.7 kp=1e-4 gamma=0.5 phi=0.6`, W/L = 10 µm / 1 µm, VGS = 1.5 V,
  VDS = 2 V and VBS = 0.2 V both give 373.723 µA, rising by 2.79e-4 A/V
  with VBS, but ngspice-47 reports g<sub>mbs</sub> = 3.348e-4 S, which is
  g<sub>m</sub>·GAMMA/(2·sarg) with sarg the expression that replaces the
  root for a forward bias (run on 2026-11-21 at `21bb991`).
- **Some noise sources differ from SPICE's.** Level 1, level 3, the
  GaN HEMT, the MESFET, the FinFET and the IGBT take
  SPICE's channel thermal noise 4kT·(2/3)·g<sub>m</sub> (level 3 since
  2026-11-21; the GaN HEMT since 2026-11-29, for which the
  reference is that formula, not a run of another simulator); BSIM3 and
  BSIM4 have their own models, chosen by `NOIMOD` and `TNOIMOD`. The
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
  are an error. Both Schottky gate junctions conduct (`d9ffba1`). `CGS`,
  `CGD` and `PB` give Statz's gate charge, whose capacitances agree with
  ngspice-47's within 10<sup>−5</sup> at eight biases (run 2026-12-24);
  `CDS` is constant. As in ngspice-47, `FC` has no effect; here a warning
  names it. Curtice's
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
- **The AC of a level 2 JFET with `TAUG` differs from ngspice-47 when its drain is below its source.** ngspice's
  small signal contradicts its own transient there, and this program follows the
  model's equations. With `NJF(LEVEL=2 VTO=-2 BETA=1m LFGAM=0.05 HFGAM=0.02 HFETA=0.1 TAUG=1m)`, V(gs) = 0 V and V(ds) = −0.4 V, a small
  step of the drain gives a conductance of 4.646 mS in both programs. The AC at 1 MHz gives 4.647 mS here
  and 4.751 mS in ngspice-47; at 1 mHz both give 4.727 mS (run 2026-12-27). The noise takes its gain from the AC
  and differed by up to 1.3 % in reverse; forward the two agree within 2 × 10<sup>−7</sup>.
- **The FinFET is a simplified model** (`src/devices/finfet.cpp`), one
  equation with the square law, the subthreshold swing `SS` and the velocity
  `VSAT` as its limits. `CGS` and `CGD` are constant. It has no series
  resistance, no channel-length modulation but `DIBL`, no quantum effects
  and no temperature dependence of `SS` and `VSAT`
  ([reference manual](docs/REFERENCE_MANUAL.md#finfet-level12)).
- **The lossy line `O` needs `L` and `C` above 0.** An RC line is one with a
  small `L`; its step is no longer than the delay TD, which is small then.

## Platforms

- On [macOS arm64](README.md#status), `94cf1ba8` passed all 2,575 tests with GCC 16.2.0 in the default build
  and all 2,583 with Apple Clang 21 and both OSDI and HDF5 enabled. Both builds used ngspice 47.
  On Ubuntu 24.04 x86-64, the [v0.0.6 CI jobs](https://github.com/kurochan001/kirimaspice/actions/runs/52874111165)
  for GCC and Clang each passed 2,574 and skipped the test requiring ngspice.
  See the separate [Linux OSDI results](docs/notes/verilog-a-osdi-plan.md#linux-x86-64-verification).
- On 2026-11-14, the README's steps were followed in a fresh `ubuntu:24.04`
  container on arm64 (Colima on macOS): GCC 13.3.0, CMake 3.28.3, Ninja
  1.11.1, Python 3.12.3, Git 2.43.0 and `libsuitesparse-dev`
  1:7.6.1+dfsg-1build1. It built, and 1097 tests were registered: 1066
  passed, 23 were skipped, 1 is disabled, and the 7 listed tests failed,
  as on macOS (arm64).
- The C++26 default requires CMake 3.30 or newer. If CMake does not recognize
  the compiler’s C++26 mode, use `-DCMAKE_CXX_STANDARD=23`. The minimum versions
  for the two modes (3.30 and 3.25) have not been tested.
- Windows is not tested.

## Source code

Counted on 2026-12-06 at commit `60c52d5`, where no other date is given.

- **Compiler warnings.** On 2026-12-30, separate clean Release builds of
  `a37065ef` on macOS arm64 with GCC 16.2.0 and Clang 23.1.4 gave no warnings
  in `src/` or `include/`. Boost still gave warnings. On Linux x86-64,
  GCC 15.2.0 and Clang 20.1.8 gave no warnings in the project's own sources
  on 2026-11-29. On 2026-11-21 there were warnings at 125 places with GCC and
  138 with Clang on Linux, and at 150 with GCC on macOS. The library uses
  `-Wall -Wextra -Wpedantic`. The program entry point (`src/main.cpp`),
  the C interface (`src/solvers/transient_c.cpp`) and the tests are
  compiled without them.

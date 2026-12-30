# To do

[日本語](TODO.ja.md) · This English text is the main version; the Japanese version follows it, and where they differ, this text holds.

**Written 2026-11-21** at commit `6004202`, and checked against commit
`60c52d5` on 2026-12-06, when eleven items were added for known issues
that had none. The work still to do, in the order recommended.
[KNOWN_ISSUES](KNOWN_ISSUES.md) describes each item with what was
measured; this list says what to do about it. Size: S is a day or less, M
a few days, L a week or more (estimates, not measured).
Tick an item when its fix is pushed, and remove its entry from
KNOWN_ISSUES in the same commit.

## 1. Netlist compatibility with ngspice

Small items with a direct effect on netlists written for ngspice.

- [x] **Global parameters in `.IF` and `.ELSEIF`** (S). Since `aa81d0d`,
  both conditions use the final global `.PARAM` values, including forward definitions.
- [x] **`.FUNC` in element values** (S). Functions can be called in
  every expression in braces and in `B` expressions, also in subcircuit
  bodies (`util::ExpressionFunctions`).
- [x] **ngspice's operators and functions in expressions, and elements given by
  an expression** (M): `E` and `G` with `VALUE` and `TABLE`, `R`, `C` and `L` of
  voltages, `TEMPER` and `ddt()`; `util::SpiceOperators`,
  `util::SpiceFunctions` and `circuit::behavioral_lines`.
- [x] **`TEMPER` in `.PARAM` and in every value** (M): the netlist is read again
  for each temperature (`SimulationConfig::read_at_temperature`).
- [x] **`LAPLACE` of `E` and `G`, and `laplace()` in expressions** (M): ratios
  of polynomials of `s` (`circuit::read_rational_function`), solved as nodes of
  the circuit in every analysis.
- [x] **`FREQ` of `E` and `G`** (M), a table of gain and phase, in the operating
  point and in AC (`devices::FrequencyResponse`).
- [x] **`FREQ` in a transient** (L): the response in time that belongs to the
  table, from as few poles as it needs (`devices::fit_response`).
- [x] **Parameters and other functions in a `.FUNC` body** (S). A body
  sees the parameters where it is called, in a subcircuit the
  instance's, and the other functions; one that calls itself is an error.
- [x] **`I(<source>)` in `B` expressions** (M). The current of a voltage
  source, `E`, `H` or voltage-form `B`, with its derivative in Newton and
  AC (`BehavioralSource::linearize`).
- [x] **`I(<name>)` of other elements in `B` expressions** (M): the current
  into the element's first terminal, through a 0 V source in series, as
  ngspice-45.2 reads `I(R1)` (the parser's `read_current_probes`).
- [x] **Currents of every terminal as outputs** (M): `i(R1)`, `id(M1)`, `i(X1.Q2:b)`, `@m1[id]` in
  every line with outputs, and `.PROBE`, through 0 V sources as with ngspice-47's
  `.probe` (the parser's `read_output_probes`).
- [x] **`par('...')` wherever `.PRINT`, `.FOUR` and `.MEASURE` take a signal** (S), as in
  ngspice-47: the power `par('v(d,s)*id(M1)')` (`WaveformExpression`).
- [x] **Expressions on the lines of the analyses, `.OPTIONS` and others** (S):
  `.tran {tau/100} {5*tau}` (`evaluate_directive_values`).
- [x] **The name of a parameter alone as a value** (S), `R1 a b rv` (`braces_for_parameter_names`).
- [x] **Operating values as outputs, `@m1[gm]`** (M), in the table of `.OP`, `.PRINT`, `.MEASURE`,
  `.FOUR` and `.SAVE` (`Device::operating_values`).
- [x] **`TRNOISE` and `TRRANDOM`** (M), noise and random levels in a transient (`devices::RandomWaveform`).
- [x] **Netlists written for LTspice** (M): series and parallel elements on one line, the
  measures, the diode of straight lines, `.tran <tstop>`
  ([list](docs/PORTING.md#netlists-written-for-ltspice)).
- [x] **Integrals and delays in `B` expressions** (M): LTspice's `idt()`, `idtmod()` and `delay()`,
  PSpice's `SDT()` (`util::kTimeFunctions`, `devices::BehavioralSource`).
- [x] **`POLY` form of `E`, `F`, `G` and `H`** (M), read as a `B` source
  of the polynomial (`parse_poly_controlled_source`).
- [x] **`J` elements** (M), with the JFET as ngspice's level 1 and its
  gate capacitances through `device_utils::CapacitorHistory`.
- [x] **The JFET's `RD`, `RS` and temperature of `VTO`, `BETA`, `PB` and the
  capacitances** (M): `RD` and `RS` as resistors in series, `VTOTC` or
  `TCV`, `BETATCE` or `BEX`, and the junction law of the diode for `PB`,
  `CGS` and `CGD`, as ngspice-45.2 gives them.
- [x] **Scale factors in `.OPTIONS` values** (S). A numeric option is read
  as an element value is (`util::parse_value_with_unit`): `itl1=1k` is 1000.
- [x] **An empty first line is the title** (S), as in ngspice-47; the
  test netlists that began with an empty line were changed first.
- [x] **`S` and `Y` with a model not defined before them** (S): an error,
  as for the other elements; `.MODEL` has no SCR or TRIAC type.
- [x] **`.PRINT DC` and `.PRINT AC`**, as tables on standard output.
- [x] **`.SAVE`**, for the raw files (`output::SavedSignals`).
- [x] **`.STEP`**, one run of every analysis per value, as the `.TEMP` runs
  are; the first `.STEP` line only.
- [x] **`.TF`**, through the small-signal circuit at omega = 0, with voltage
  outputs and currents of voltage sources.
- [x] **`.SENS`**, the DC sensitivities of `v(...)` and `i(...)` outputs,
  solved on the small-signal circuit at omega = 0 and printed as a table.
- [x] **`.MEASURE TRAN`, `DC` and `AC`**: `TRIG`/`TARG`, `FIND`, `WHEN`
  and the measures over a range, printed as ngspice-45.2 prints them.
- [x] **The rest of `.MEASURE`** (M): a nested sweep is measured once
  for each value of its outer source, as a person decided on 2026-11-29.
- [x] **`.SP` with `.PORT` and `PORTNUM`** (M): the S-parameters between
  the ports, as in ngspice-47, in a Touchstone file.
- [x] **`.MC`** (M): the runs repeat the operating point and the measures
  with the random functions of ngspice, and give their statistics.
- [x] **`.WCASE` and `.OPTIMIZE`** (M each): of measures, voltages and
  currents, over `.PARAM` values and parameters of devices.
- [x] **`.DISTO`** (L): the harmonics and the products of two tones for small
  signals, with every nonlinear device
  ([reference](docs/REFERENCE_MANUAL.md#small-signal-distortion)).
- [x] **Poles and zeros of larger circuits** (M): any number of capacitances
  and inductances, and every device but the transmission lines
  ([netlist input](KNOWN_ISSUES.md#netlist-input)).
- [x] **`.NOISE`**, with the spectra and totals of ngspice; `inoise_total`
  differs where the gain changes with frequency
  ([analyses](KNOWN_ISSUES.md#analyses)).
- [x] **`.OP` with `.DC` runs both** (S), the sweep first, as in
  ngspice-45.2's raw file.
- [x] **Analyses in `.control` blocks** (M): `op`, `dc` (also nested),
  `tran` and `ac`, read by their directives' parsers; `print` and `meas`
  run too. A command that is not run is named in a message
  ([netlist input](KNOWN_ISSUES.md#netlist-input)).
- [x] **A `B` expression that fails when it is evaluated** (S), as a
  person decided on 2026-12-06: the bodies of the functions a `B` line
  calls are checked where it is read, an input error as in ngspice-47,
  and an evaluation that still fails stops the run with exit code 1
  (`ExpressionFunctions::check_calls`, `ExpressionEvaluationError`).
- [x] **`.OPTIONS TNOM`** (S). A top-level option sets the reference temperature
  for model cards that omit it, including cards inside subcircuits ([netlist input](KNOWN_ISSUES.md#netlist-input)).
- [x] **AC `.SENS` and the `sens` command** (M). Both accept DC or an AC
  sweep. AC reports complex derivatives at each frequency ([netlist input](KNOWN_ISSUES.md#netlist-input)).
- [x] **`GOAL` and expressions in `.MEASURE`** (M): a `PARAM` may name
  measures of other analyses, and a measure with `GOAL` is evaluated
  without it. `WHEN` and
  `FIND ... WHEN` now accept `par('...')` in DC, transient and AC analyses. `DERIV` stays a warning, as ngspice-47 rejects it too
  (decided on 2026-12-06) ([netlist input](KNOWN_ISSUES.md#netlist-input)).
- [x] **A `.control` block in its own order** (M): each command where it
  stands, as ngspice does, and `run` for the lines of the netlist
  (`AnalysisRequest`) ([netlist input](KNOWN_ISSUES.md#netlist-input)).
- [x] **Computing with the results in a `.control` block** (L): numbers, whole waveforms and
  complex numbers in `let`, `if`, `print`, `echo` and `alter`, with `mean()`, `vecmax()`, `db()`
  and others, ranges, assigned points and rows, against ngspice-47 (`parser::evaluate_command`)
  ([reference](docs/REFERENCE_MANUAL.md#numbers-from-the-results-in-a-control-block)).
- [x] **`alterparam` and `reset`** (M): the netlist read again with other parameters, also in a
  loop ([reference](docs/REFERENCE_MANUAL.md#other-parameter-values-in-a-control-block)).
- [x] **Variables, functions and plots in a `.control` block** (M): `$x` and lists, `define`, `continue`, `goto`,
  `altermod`, `compose`, `setplot new`, `destroy`, `display`, `> file`, random numbers and degrees
  ([reference](docs/REFERENCE_MANUAL.md#variables-and-functions-in-a-control-block)).
- [x] **The results of `noise`, `sp`, `tf`, `pz`, `sens` and `disto` in the commands** (M): in `print` and `let`,
  with `meas sp`, `psd`, `spec`, `setscale` and `load` (`solvers::NamedResults`,
  [names](docs/REFERENCE_MANUAL.md#results-of-noise-tf-pz-sens-sp-and-disto-in-a-control-block)).
- [x] **`.DC` over a parameter** (M), and by `DEC`, `OCT` and `LIST`, as in PSpice
  ([sweeps](docs/REFERENCE_MANUAL.md#sweeps-of-dc)).
- [x] **`4k7`, `.OPTIONS SAVECURRENTS` and options without a value** (S)
  ([numbers](docs/REFERENCE_MANUAL.md#numbers), [flags](docs/REFERENCE_MANUAL.md#flags-of-other-simulators)).

## 2. Analyses

- [ ] **The transient's speed** (M). Rings of BSIM3 and BSIM4 inverters take about as long as in ngspice-47, with
  1.1 to 1.2 times as many instructions for BSIM4; inverters at rest and an RC ladder take less time. What takes the
  time, with the measurements and how to repeat them, is in
  [KNOWN_ISSUES](KNOWN_ISSUES.md#analyses). What is left to try: the integration rule once for all charges of a transistor.
- [x] **Adaptive integration startup and physical LTE**. The library builds
  history before using the named higher-order method. BDF2 and BDF3 keep
  a circuit at rest, and capacitor charge and inductor flux predictions
  start at the last accepted point. See the
  [regression tests](tests/unit/test_adaptive_physical_lte.cpp).
- [x] **Adaptive steps in the CLI, as an option** (L), as a person
  decided on 2026-12-06: `.OPTIONS ADAPTIVE_STEP=1` selects the library's
  adaptive path (`TransientSolver::run_adaptive_timestepping`), on which
  `TRTOL`, the `LTE_*` options, `ERROR_EST` and `MAXORD` act; the
  transient session refuses it. Fixed steps stay the default.
- [x] **The automatic order** (M). It goes from backward Euler to BDF2 and
  stays there; it used to fall back and rarely rose again. `MAXORD` is 2 by
  default, as in ngspice, and 3 allows BDF3 where its steps are longer.
- [x] **What `CHGTOL` does** (M). One rule for the charges and fluxes of all
  devices, SPICE's: the error of the formula in use against `LTE_RELTOL` of
  the charge or of `CHGTOL`
  ([rule](docs/SOLVER_ALGORITHMS.md#estimate-the-error-and-decide-on-a-step)).
- [x] **Charges of the devices that reported none** (S): VDMOS, GaN HEMT, SiC
  MOSFET and FinFET, for the adaptive step control. A transmission line holds
  no charge; its delay limits the step.
- [x] **How adaptive steps judge the node voltages** (M). By the error of the
  formula in use, as the charges, and not by that of backward Euler from a
  second solution. A step may double, as in SPICE
  ([rule](docs/SOLVER_ALGORITHMS.md#estimate-the-error-and-decide-on-a-step)).
- [x] **Fixed and adaptive steps against ngspice-47** (S), on the examples
  ([table](docs/TRANSIENT_ANALYSIS.md#fixed-or-adaptive-steps)).
- [x] **Retain fixed time steps by default** (S). Set `.OPTIONS ADAPTIVE_STEP=1`
  for adaptive steps. Without a `tmax` adaptive ones take about as many points and
  follow what happens between them; with one they take fewer. Against them: circuits that
  ring take many points, as ngspice-47 judges the charges only (3585 for a
  flyback converter over 50 µs, where adaptive steps take 40 369;
  2026-12-24), and the points of every netlist would change.
- [x] **Voltage- and current-controlled switches** (M), `S` and `W` of SPICE. An
  `S` with four nodes and a model is a switch, one with three nodes an SCR. The
  steps of a transient end where a switch turns
  ([switches](docs/REFERENCE_MANUAL.md#switches)).
- [x] **Method selection on adaptive steps.** `METHOD=auto` leaves order selection
  to the solver. Named methods, including NDF2 and TR-BDF2, keep their own
  [startup and restart rules](docs/TRANSIENT_ANALYSIS.md#integration-methods).
- [x] **Convergence aids by default** (M), as a person decided on
  2026-12-06: when Newton's method alone fails, Gmin stepping and then
  source stepping are tried (`DCSolver::solve_with_fallback`,
  `.OPTIONS OP_FALLBACK=0` to turn it off); a circuit that converges
  without them keeps its result. What ngspice-47 does by default is not
  confirmed.
- [x] **The operating point of amplifiers with positive feedback** (S): the pseudo-transient, whose
  steps now have to converge, is the last of the aids (`DCSolver::solve_with_pseudo_transient`).
- [x] **Junction GMIN in the remaining device models** (M). The diode, the JFET, the bipolar transistor and BSIM4 now take `.OPTIONS GMIN` too, through one function (`Device::set_junction_gmin`). Level 3 takes it since its bulk junctions were added (below). BSIM3 takes it since BSIM3v3 replaced the simplified model (below).
- [x] **GMIN across the junctions of the bipolar transistor** (S), where ngspice-47 puts it: in parallel with each junction, outside the gains and the base charge.
- [x] **The substrate junction of a bipolar transistor with three terminals** (S), as a person decided on 2026-12-22: its substrate is ground, and its junction carries GMIN there, as in ngspice-47.
- [x] **Input-referred noise** (S): divided by the gain from the input
  source in the call by a source's name, which `.NOISE` uses.
- [x] **A gradient for `LD_SLSQP`** (S): central differences of the
  objective, and a search in parameters scaled to their bounds.
- [ ] **Periodic steady-state analysis (PSS)** (L). Start with driven circuits of known period.
  Evaluate shooting against an analytic RC solution and a buck converter transient
  as described in the [development plan](docs/notes/status-plan.md#pss).

## 3. Test quality

Changes to existing tests need a person's approval, each in its own
commit.

- [x] **The time-step and LTE tests whose circuits do not move** (M): 33
  tests now start with their source switched on, use the method they name,
  and compare the waveform, the formula of the method and the error of every
  step with exact solutions.
- [x] **Tests that cannot fail or check little** (M): 44 tests now compare
  with ngspice-47, an exact solution or the equations of the model: BSIM4,
  bipolar transistors, VDMOS, MESFETs, transmission lines, a transformer,
  diodes, `.TF` and `.FOUR`. Two BJT tests that check little remain
  ([tests](KNOWN_ISSUES.md#tests)).
- [x] **The test programs that CTest did not run** (M). Two comparisons of
  transients with ngspice's waveforms are tests now. 44 debugging aids and
  older programs are gone, whose checks other tests make. The benchmarks and
  two tools stay outside CTest.
- [x] **Restore the six diode and BJT tests** (M). `1a8a334` supplies
  the project-owned model cards. `ae9a6a4` removes the passing cases from the known-failure list.
- [x] **The ngspice versions of the reference data** (M): every file has its
  deck, ngspice-47 reproduces them, and `tools/check_references.py` repeats
  the comparison ([list](validation/README.md)).

## 4. Device models

- [x] **Bipolar parasitics** (M). The model includes base resistance, the substrate junction, bias-dependent transit charge (`XTF`, `VTF`, `ITF`), `PTF`, `XCJC`, charge cross-derivatives and temperature-dependent junction potentials. [Netlist input](KNOWN_ISSUES.md#netlist-input)
- [x] **The bipolar transistor's default `IS`** (S): 10<sup>−16</sup> A, as
  in ngspice-45.2, for the cards and for the library's calls alike.
- [x] **Level-1 MOS intrinsic gate capacitance from `TOX`** (M). Meyer's capacitances, in the same code as level 3's, on cards that give `TOX`. [Reference manual](docs/REFERENCE_MANUAL.md)
- [x] **The diode's remaining parameters** (S): `FC`, `KF`, `AF`, `TNOM`,
  `EG` and `XTI` are read from the card, with the values of ngspice-45.2.
- [x] **The complete diode card** (M): recombination, high injection,
  tunnelling, the sidewall, PSpice's soft breakdown and every temperature
  coefficient, against ngspice-47 and the PSpice Reference Guide.
  [Diode cards](docs/REFERENCE_MANUAL.md#diode-cards)
- [x] **The complete bipolar card** (M): quasi-saturation, `NKF`, `IBE` and
  `IBC`, three areas and every temperature coefficient, against ngspice-47 and
  the PSpice Reference Guide.
  [Bipolar cards](docs/REFERENCE_MANUAL.md#bipolar-cards)
- [x] **Power MOSFET cards of type `VDMOS`** (M), the model of ngspice and
  LTspice, against ngspice-47.
  [Power MOSFET cards](docs/REFERENCE_MANUAL.md#power-mosfet-cards)
- [x] **Soft recovery of diodes** (S): `VP` of the diode and of the body diode.
- [x] **Self-heating of power devices** (M): `THERMAL` of a `VDMOS`, and `RTH0` and
  `CTH0` of a diode, against ngspice-47.
  [Self-heating](docs/REFERENCE_MANUAL.md#self-heating-of-power-devices)
- [x] **BSIM4 terminal charges for the default `CAPMOD=2`** (L).
  Implemented in `cf89994` and covered by the inverter-chain regression enabled in `2e68dfe`.
- [x] **BSIM4 intrinsic capacitance for `CAPMOD=0` and `1`, and source
  and drain junction currents in DC**. For one transistor, the gate and
  drain susceptances at 1 MHz of `CAPMOD=0`, `1` and `2` and the current of a
  forward-biased body agree with ngspice-42 to six digits (run on 2026-12-18)
  ([device models](KNOWN_ISSUES.md#device-models)).
- [x] **Use the device equations for BSIM4 parameter extraction** (M). The
  extraction solves the transistor as a circuit, and finds the parameters of a
  card from drain currents of ngspice-47. [Device models](KNOWN_ISSUES.md#device-models)
- [x] **BSIM4 mobility selectors and remaining limits** (M). `MOBMOD` 0 to 6
  agree with ngspice-47, and so do `DROUT=0`, `DSUB=0`, `DVT1=0` and the
  exponents beyond the limits of the BSIM4 code, in the drain current and its
  derivatives.
- [x] **BSIM4's threshold with body bias** (S). The rest of the difference came from the digits of the permittivities and the electron charge. The threshold now follows ngspice-47's to a nanovolt.
- [x] **BSIM4's tunnelling current through the gate oxide** (M): `IGCMOD`
  and `IGBMOD`, in every analysis, with its shot noise. The DC currents
  agree with ngspice-47 to five digits.
- [x] **BSIM3v3** (L), version 3.3, in place of the simplified BSIM3. The drain current, charges, junctions and noise agree with ngspice-47
  ([device models](KNOWN_ISSUES.md#device-models)).
- [x] **BSIM1** (L): the library's class is removed. It was a simplified
  model that no netlist could select; ngspice's BSIM1 (its `LEVEL` 4) is
  not ported.
- [x] **The FinFET** (M): one equation without a jump at the threshold, the
  gate's width around the fins with `TFIN`, and `VSAT`
  ([reference manual](docs/REFERENCE_MANUAL.md#finfet-level12)).
- [ ] **An operating point for an SCR or TRIAC below its holding current**
  (M). Between conducting and blocking the model has no state, and the
  iterates of a Newton iteration set and clear the latch
  ([device models](KNOWN_ISSUES.md#device-models)).
- [x] **Voltage-dependent terminal charge in Statz MESFETs** (M). `CGS`,
  `CGD` and `PB` give Statz's gate charge. The capacitances and transients
  agree with ngspice-47.
- [x] **Noise** (S): the GaN HEMT takes
  4kT·(2/3)·g<sub>m</sub>, and the noise of level 3, the MESFET, the SCR
  and the TRIAC the circuit's temperature.
- [x] **Level-1 MOS gate overlap capacitances follow the transient integration method** (S). `GateOverlapHistory` applies the selected method to `CGSO`, `CGDO` and `CGBO`. [Device integration table](docs/TRANSIENT_ANALYSIS.md#device-model-limits)
- [x] **The lossy line `O` without its approximation** (L): the convolutions
  of the telegrapher's equations, as sums of exponentials
  (`devices::LineExponentials`), within 10<sup>−6</sup> V of the exact answer
  to a 1 V step for R up to the line's impedance.
- [x] **A time point where an edge arrives at the end of a line `T` or `O`** (M),
  as at the corners of the sources (`TransientSolver::follow_corners`).
- [x] **The JFET's noise and `B`** (M): the channel's thermal noise, the
  flicker noise and the doping tail. With `B=0.6`, `KF=1e-15` and `AF=1.2`
  the output noise and the operating point agree with ngspice-42 to five
  digits (run on 2026-12-18) ([device models](KNOWN_ISSUES.md#device-models)).
- [x] **The JFET of `LEVEL=2`** (M), the model of Parker and Skellern
  (`devices::JfetLevel2`). A level that is not implemented is an error.
- [x] **The operating point of differential pairs of JFETs** (S): both levels limit the
  steps of the gate voltages as SPICE does (`core::limit_jfet_gate_step`), and Gmin stepping halves a step that fails.
- [x] **BSIM4's gm, gds and gmb from analytic derivatives** (M): one
  evaluation of the drain current with `core::Dual` gives the current and
  its derivatives, where central differences took seven. The equations are
  written once, and the separate derivative formulas, which were not used,
  are gone.
- [x] **Convergence of long BSIM4 chains** (M): BSIM4 limits V<sub>GS</sub>
  and V<sub>DS</sub> between iterations by the function that level 1 uses
  (`core::limit_fet_steps`). Newton's iteration alone now finds the operating
  point of 480 chains of 18 to 30 inverters, of which 142 had none.
- [x] **The same limits for level 3** (S), whose channel also takes
  V<sub>BS</sub> as its junction limits it. Newton's iteration alone finds the
  operating point of 160 chains of up to 60 level 3 inverters, of which 92
  needed an aid and 9 had none.
- [x] **DC sweeps of level 3 inverter chains at 5 V and above** (M). Just
  above V<sub>DSAT</sub> the current rises as a square root (`KAPPA`), whose
  tangent sent the iteration back and forth across V<sub>DSAT</sub>. A step
  that leaves saturation is now evaluated at its middle where that is still
  in saturation. The five sweeps that failed, of 20, finish.
- [x] **Analytic g<sub>m</sub>, g<sub>ds</sub> and g<sub>mb</sub> of level
  3** (S), from one evaluation with `core::Dual`. Differences over 1e-6 V
  are no slope closer than that to V<sub>DSAT</sub>, where 3 of 108 finer
  sweeps still stopped; all finish.
- [x] **`.OPTIONS CSHUNT`** (S), a capacitance from every node to ground as in
  ngspice, for transients that stop at a node without any
  ([device models](KNOWN_ISSUES.md#device-models)). Their error message names
  the node.
- [x] **The capacitances of BSIM4's `CAPMOD` 1 and 2 from `core::Dual`** (M):
  one evaluation of the terminal charges in place of seven
  (`BSIM4Core::intrinsic_charges`). All nine independent capacitances agree
  with ngspice-47 to the six digits that `.PRINT AC` shows. `CAPMOD` 0 takes
  its capacitances in the same way.
- [x] **The start of a transient with `UIC`** (S): the point at time 0 is
  solved with the initial charges and fluxes, and initial conditions that
  contradict a source no longer make the trapezoidal rule ring.
- [x] **Binned model cards** (M): a transistor that names `nch` takes the
  card `nch.1`, `nch.2`, ... for its size, and BSIM4 has the binning terms
  (`LVTH0`, `WVTH0`, `PVTH0`). Both agree with ngspice-47, each term by its
  effect on the DC and AC currents.
- [x] **More effects of BSIM4** (M): impact ionization, the channel width by
  the bias, velocity overshoot, the velocity limit at the source end, the
  stress of the trench isolation and the proximity of the well. The currents
  agree with ngspice-47 to 10<sup>−8</sup>.
- [x] **BSIM4's substrate resistances** (M): `RBODYMOD` 1 and 2 with their
  noise. The DC and AC currents agree with ngspice-47 to 10<sup>−7</sup>.
- [x] **The delay of BSIM4's channel charge** (M): `ACNQSMOD` and `TRNQSMOD`. The
  AC currents agree with ngspice-47 to 10<sup>−9</sup>, the transient ones to
  2·10<sup>−5</sup> with steps of 0.1 ps.
- [x] **High-k and metal gates of BSIM4** (M): `MTRLMOD=1`, and substrates other
  than silicon. The DC and AC currents agree with ngspice-47 to 10<sup>−7</sup>.
- [x] **BSIM4's gate-induced leakage** (M): GIDL and GISL with `GIDLMOD` 0
  and 1. The currents of all four terminals agree with ngspice-47 to
  5·10<sup>−6</sup> for 12 cards at 60 bias points each, NMOS and PMOS.
- [x] **BSIM4's poly-gate depletion** (S): `NGATE` lowers the gate voltage of
  the current, the charges and the leakage in one place
  (`effective_gate_voltage`). Currents, conductances and capacitances agree
  with ngspice-47 to 5·10<sup>−6</sup> for cards with `CAPMOD` 0, 1 and 2,
  NMOS and PMOS, at 27 and 110 °C.
- [x] **BSIM4's bulk charge factor** (S): `K3B` counts in it, and its limits
  are those of the BSIM4 code. Drain currents with `K3B`, `A0`, `AGS` and
  `B0` agree with ngspice-47 to 5·10<sup>−6</sup>.
- [x] **Level 3's junctions, temperature and capacitances** (M): the
  bulk diodes, their depletion charge and Meyer's gate capacitances follow
  ngspice-47 from −40 to 125 °C in DC, AC and the transient. The difference
  with `VMAX` and `KAPPA` comes from a change ngspice-47 makes to the
  published equations; level 3 keeps to the published ones
  ([device models](KNOWN_ISSUES.md#device-models)).
- [x] **`M`, `KF` and `AF` of level 3** (S): `M` parallel devices, and the
  flicker noise of level 1, in one function for both levels
  ([device models](KNOWN_ISSUES.md#device-models)).
- [x] **Parameters of the element lines** (M): `M`, also of an `X` line,
  `AREA`, `TEMP` and `DTEMP`, in every analysis. A test compares `M=3` with
  three elements written out, for 27 element lines and 28 subcircuit bodies.
- [x] **`.DC` over the temperature and a resistor** (S), alone or nested, as in
  ngspice.
- [x] **Cards of resistors, capacitors and inductors** (M): values from a
  length and a width, temperature coefficients, flicker noise, `AC=` and
  `SCALE` ([netlist input](KNOWN_ISSUES.md#netlist-input)).

## 5. Output and tools

- [x] **`kirimaspice inspect`** (M): the circuit of a netlist as JSON, with the file, line and column of
  each element and node name, for schematics in kirimasim-vscode, K1 of
  [its plan](https://github.com/kurochan001/kirimasim-vscode/blob/main/docs/spice.md#stages)
  ([format](docs/INSPECT.md)).
- [x] **`inspect --stdin`** (S): the text of an editor that has not saved it, the models of each circuit and
  the ends of the elements, for editing a netlist in its schematic, K7 of the same plan.
- [x] **`--control=stdio`** (M): another program pauses a transient, goes on and ends it, and reads the binary raw file
  while it grows, for live waveforms in kirimasim-vscode, K2 and K3 of the same plan ([protocol](docs/RUN_CONTROL.md)).
- [x] **Settings during a run** (M): the other program changes the method, the steps, the end, the tolerances, and values of
  sources and resistors in the middle of a transient, K4 of the same plan ([settings](docs/RUN_CONTROL.md#settings-during-a-run)).
- [x] **`--set NAME=VALUE`** (S): the same settings and values for one run, without a change of the netlist, so that a run
  can be repeated with what was changed during it ([names](docs/REFERENCE_MANUAL.md#other-values-than-in-the-netlist)).
- [x] **`--probe`** records [additional currents and transistor operating values](docs/REFERENCE_MANUAL.md#further-signals-in-the-output-files) without editing the netlist (K6).
- [x] **`--result`** reports inputs, measurements and [unsettled node names](docs/RUN_RESULT.md#nodes-that-did-not-settle) when available on final failure (K5, SPICE-10).
- [x] **Retry a failed transient step** after changing Newton settings with [`retryStep/1`](docs/RUN_CONTROL.md#retrying-a-transient-step-that-did-not-converge) on main (SPICE-10, T50).
- [x] **Messages with the file and its own line** (S) for the lines of included files
  ([rules](docs/REFERENCE_MANUAL.md#lines)).
- [ ] **HDF5 output** (M). Decide on the [proposal](docs/notes/hdf5-output.md).
  If adopted, verify double precision, multiple plots and partial reads.
  [SSF removal](docs/notes/ssf-migration.md) is independent.
- [x] **Table files with `wrdata`** (S), in the form of ngspice-47 (`output::write_data_table`)
  ([form](docs/REFERENCE_MANUAL.md#table-files-wrdata)).
- [x] **Options from the commands `option` and `set`** (S), until a `reset`
  ([rules](docs/REFERENCE_MANUAL.md#other-options-in-a-control-block)).
- [x] **Raw files with `write`** (S), with the names and plots of ngspice-47 (`output::write_raw_plot`)
  ([form](docs/REFERENCE_MANUAL.md#raw-files-of-a-control-block-write)).
- [x] **Spectra with `linearize`, `fft` and `fourier`** (M), with the windows and values of ngspice-47
  (`src/solvers/spectrum.cpp`), and the command `save`
  ([rules](docs/REFERENCE_MANUAL.md#spectra-in-a-control-block)).
- [x] **`run_netlist` of the Python tools with relative `.include`** (S):
  `run_file` runs a netlist file where it is, and `run_netlist` takes the
  directory of the text's relative paths as `base_dir`.

## 6. Source code

- [x] **The capacitor, the inductor and the mutual inductance through
  `device_utils::capacitor_companion`** (S): the inductors through its
  dual, `inductor_companion`, so that the companion of each method is
  written once.
- [x] **Compiler warnings** (S): none left in kirimaspice's own sources
  with GCC 15.2.0 and clang 20.1.8 on Linux and with GCC 16.2.0 on macOS;
  clang on macOS is not confirmed
  ([source code](KNOWN_ISSUES.md#source-code)).
- [x] **Comments in Japanese** to English (S): in `src/`, `include/`,
  `tests/` and `CMakeLists.txt`.
- [x] **One directory of helpers** (S): `util/`, which has taken in `utils/`.
- [x] **Split `netlist_parser.cpp`** (M) into the files of `src/parser/`, one for
  each stage of reading ([architecture](docs/ARCHITECTURE.md#parser)).
- [ ] **Split the other large files** (S): `test_parser.cpp`, `circuit_graph.cpp`, `control_commands.cpp`, `directives.cpp`
  ([source code](KNOWN_ISSUES.md#source-code)).
- [x] **The Monte Carlo "GPU" path** (S): removed. `MonteCarloBatchExecutor`
  had no GPU code and no caller; `MonteCarloExecutor::execute_dc_monte_carlo_fast`
  is the path it ran.
- [x] **One reader of signals** (M): `.TF`, `.SENS`, `.MEASURE`, `.PRINT`
  and `.FOUR` read signals through `solvers/output_signal.hpp`, and
  `v(a,b)` reads the same in each (run on 2026-12-20 at `d7389e3`).
- [x] **The SuperLU_DIST placeholder** (S): removed, as a person decided
  on 2026-12-06. Its solver class returned `false` from every method and
  no option chose it; KLU is the only linear solver.

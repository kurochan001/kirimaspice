# kirimaspice release notes

[日本語](CHANGELOG.ja.md) · [README](README.md) · [Known issues](KNOWN_ISSUES.md)

## Unreleased

- [Model libraries of open process design kits](docs/PORTING.md#model-libraries-of-open-process-design-kits) for ngspice are read unchanged:
  SKY130, GF180MCU, and the capacitors and diodes of IHP SG13G2. New are
  - `.INCLUDE` and `.LIB` inside each other, with files that are found from the netlist's directory, and `.SUBCKT` inside a `.SUBCKT`;
  - `.IF` in a subcircuit, decided for each instance, and names of the instances around it;
  - `.OPTIONS SCALE`, expressions without braces behind `=`, and commas between values;
  - `DW`, `DLR`, `TC1R`, `TC2R` of resistors, `COX`, `CAPSW` of capacitors, and diodes of `LEVEL=3`.
- **These netlists give other results now.** A condition of `.IF` in a subcircuit took the global parameter of a name that
  the subcircuit has too, and so did a value that names a parameter of the calling subcircuit.
  `.OPTIONS SCALE` changed nothing but for a warning. [Rules](docs/spec/MODEL_LIBRARIES.md)
- **A transistor on the common limit of two [cards for its size](docs/REFERENCE_MANUAL.md#binning-of-bsim3-and-bsim4-cards) may take the other one now:**
  the last one of the netlist, as in ngspice-47, and no longer the one whose range begins there. The same holds up to 1 nm beside a limit.
  Cards in ascending order of their sizes give the same results as before, except up to 1 nm below a limit.
- [Resistors, capacitors and inductors](docs/REFERENCE_MANUAL.md#resistors-capacitors-and-inductors) may be 0 or negative, and `K` may be −1 to 1.
  A resistor of 0 Ω is a short, and those below 1 mΩ take no digits from the voltages around them any more.
  An element or a subcircuit instance with `M=0` is left out with a warning. All of these stopped the program with an error.
- **A MOSFET of `LEVEL` 1, 3 or 14 with `M=0` is left out now.** It counted as one transistor.
- [Nodes without a DC path to ground](docs/spec/FLOATING_NODES.md) no longer stop an analysis with `singular matrix`:
  a node between two capacitors, a gate behind a capacitor or the isolated side of a transformer.
  Such a node has 0 V at DC, and a warning names it. In AC and in a transient its capacitors hold it.
  Circuits without such nodes give the same results, bit by bit.
- **A misspelled node name that was found by this error now gives the warning `no DC path to ground from ...` only.**
- **Relaxation oscillators and comparators with hysteresis give other results now.** With fixed steps, the default, their output
  could change after every step or two since v0.0.3: an oscillator with a period of 216 µs ran with 4 µs at a `TSTEP` of 1 µs, without a warning.
  The iterations of a step [started at a wrong place](docs/spec/FIXED_STEPS.md) after a jump. Circuits without jumps
  give the same results within the tolerance of the solver.
- A transient with fixed steps now [warns of waveforms](docs/USER_MANUAL.md#the-fixed-step-of-time-is-too-long-for-vnode)
  that swing up and down in fewer than five steps each. The results and the exit code stay the same.
- **With fixed steps and `METHOD=gear2`, `gear3` or `ndf2`, voltages no longer overshoot where a whole step follows a much shorter one.**
  A comparator with a supply of 5 V could reach −513 V behind a jump. That one step now takes
  [another formula](docs/TRANSIENT_ANALYSIS.md#integration-methods). The default `trap` and the times of the points are unchanged.
- [#12](https://github.com/kurochan001/kirimaspice/issues/12) [`inspect`](docs/INSPECT.md#analyses) now reports `.PSS`
  in `analyses` with kind `pss`, the original text and its location for both file input and `--stdin`.
- Building the tests now requires Python 3.12 or later. Use `-DBUILD_TESTS=OFF` to omit them.
- The [default build](README.md#building) now uses C++26. Select C++23 with `-DCMAKE_CXX_STANDARD=23`.
  [Compare both builds](docs/DEVELOPMENT.md#compare-standards) on the same circuits. Device diagnostics retain six decimal places for temperatures in both modes.
- [#11](https://github.com/kurochan001/kirimaspice/issues/11) Isolated the Git history scanner tests from the calling repository.
  A regression test checks that its history, index and working files remain unchanged even when variables such as `GIT_DIR` are set.
- Long transients with many source corners no longer slow down with the square of their number.
- A device that cannot be evaluated in a circuit of 10,000 or more devices now gives an error message instead of ending the program.
- The C interface now reads netlists correctly when the host program uses a locale with a decimal comma.
- [#13](https://github.com/kurochan001/kirimaspice/issues/13) A node name with a comma is now [an input error](docs/spec/NETLIST_CONVENTIONS.md#8-names-of-nodes) with its line number.
  AC raw files wrote V(a) − V(b) for a node named `a,b`, or the program stopped with an internal error.
- [#16](https://github.com/kurochan001/kirimaspice/issues/16) The C library no longer writes to the standard output of its host. Warnings and errors go to standard error.
  The new function [`kirimaspice_set_log`](docs/USER_MANUAL.md#embed-a-transient-session) sets the level and can send the messages to the host.
- [#17](https://github.com/kurochan001/kirimaspice/issues/17) AC, noise, `.TF`, `.SENS`, `.DISTO` and pole-zero results now include how the base resistance of a bipolar transistor
  changes with the bias, when `RBM` differs from `RB`. The gain at low frequency is now the slope of the DC curve,
  and [differs from ngspice-47](KNOWN_ISSUES.md), which leaves this part out.
- [#19](https://github.com/kurochan001/kirimaspice/issues/19) C++ programs that set a Turkish locale can now read netlists. Elements beginning with `i`, `.options`
  and functions such as `MIN` in expressions were not recognized.
- [#14](https://github.com/kurochan001/kirimaspice/issues/14) Netlists with many `.PARAM` definitions are read in a time in proportion to their number,
  in the netlist and in subcircuits. 4,000 numbers took 7.3 s and now take 0.03 s on macOS arm64. Values, messages and random numbers stay the same.
- [#15](https://github.com/kurochan001/kirimaspice/issues/15) A transient step with a lossless line `T` no longer becomes slower with the delay.
  The example of the issue, with 10,000 steps in the line, took 2.4 s and now takes 0.05 s. The waveforms agree within rounding.
- [#18](https://github.com/kurochan001/kirimaspice/issues/18) A build of `main` now shows a version of its own, `0.0.7-dev`, in every output that has the version.
  `--version` and the first line of the log also name [the commit that was built](docs/DEVELOPMENT.md#versions-and-releases).
- PSpice's `~` in expressions is now [logical NOT](docs/REFERENCE_MANUAL.md#expressions), the same as `!`.
  `~(V(a)==3)` gave the value of the bracket without NOT, and no warning.
- Raw and CSV files no longer have separators in their counts when a C++ host sets a global locale that groups digits.

## v0.0.6 — 2026-12-31

- **Breaking change.** Removed SSF output and its Zstandard dependency.
  Save waveforms with `--raw-binary-out waves.raw`. The `-o` path still sets
  the base name for CSV and Touchstone. A command using only `-o waves.ssf` can succeed without saving waveforms.
  See the [migration guide](docs/notes/ssf-migration.md) for CLI and C++ changes.
- Added [periodic steady-state analysis](docs/PERIODIC_ANALYSIS.md) for driven circuits of known period through `.PSS` and the C++ API.
- Added [HDF5 output](docs/notes/hdf5-output.md). Build with `KIRIMASPICE_WITH_HDF5=ON` to use `--hdf5-out`.
- Added experimental [Verilog-A model support through OSDI 0.5](docs/notes/verilog-a-osdi-plan.md#run).
  Compile models externally with OpenVAF. Build with `KIRIMASPICE_WITH_OSDI=ON` and pass a trusted native library
  to `--osdi` by absolute path. Use `N` elements for operating points, single-source DC sweeps, AC, transient and noise analyses.
  We [compared BSIM-CMG 112.1.0](docs/notes/verilog-a-osdi-plan.md#linux-x86-64-verification) with ngspice 47 on macOS arm64 and Linux x86-64.
- AC sweeps now write complex voltages and currents to both [ASCII and binary raw files](docs/spec/AC_RAW.md). Python readers can select an AC plot from a multi-plot ASCII file.
- Batch runs check output paths against the netlist, included files and other outputs, including generated CSV and Touchstone files. A collision stops the run with exit code 2.
- Improved the accuracy of small branch currents in DC analysis and the rounding of numbers with scale suffixes. SCR and TRIAC operating points now cover the transition below the holding current.
- Fixed stale branch currents after a failed DC sweep. Temperatures at or below absolute zero now cause an input error.
- Noise totals now integrate each independent source's power before summing. This affects bands where sources have different spectral shapes.
- A host that enables [`retryStep/1`](docs/RUN_CONTROL.md#retrying-a-transient-step-that-did-not-converge) can pause at the last accepted point
  when a transient still hits the Newton iteration limit after automatic recovery.
  Change one or more of `ITL4`, `RELTOL`, `ABSTOL` and `VNTOL` to retry at the same step size.
  This works with fixed and adaptive steps. Batch runs and hosts that leave the extension off behave as before.
- `--help` now lists all analyses supported by raw output, the syntax of `-o` and the default log level for `inspect`.

## v0.0.5 — 2026-12-28

An editor can now read an unsaved netlist, pause a transient, show its waveforms
as they grow and change settings before continuing. Use `--set` and `--probe`
to try a value or record a signal without editing the file. `--result` writes
the measurements and diagnostics as JSON.
[Build from source on Linux or macOS](README.md#building).

**When moving from v0.0.4**, rerun circuits with small branch currents, narrow
pulses or probes together with `CSHUNT`. Check measurements at sample points
and tables with repeated measure names. Readers of raw files should allow
for the added noise plots and both sweep variables in a nested DC sweep.
The formats and APIs may still change during 0.x development.

On macOS arm64 with GCC 16.2.0, the v0.0.5 candidate and v0.0.4 gave the same exit codes
on all 68 netlists in the repository. The two bridge circuits require a mixed-signal session.
Of the 66 that ran to completion, four had different DC sweep samples in ASCII raw files.
The largest changes were 0.3064 µV and 0.1379 pA, both in `examples/cmos_inverter.sp`.
`examples/rc_noise.sp` also wrote a raw file for the first time.
The BSIM4 template used `VGS=0.9`. These figures describe these examples only.

### Changes to simulation results

- **The operating point could converge too early for small branch currents.**
  The relative change of a branch current now uses the current tolerance `ABSTOL` in the denominator.
  With the voltage tolerance `VNTOL`, the regression circuit gave −375 pA. It now reaches the analytic value of −500 pA within tolerance.
- **Pulses far shorter than the step are no longer missed.** `PULSE(0 1 1.5u 1p 1p 2p 9u)` with `.tran 1u 3u` stayed at 0 V, with fixed and
  adaptive steps. Every corner gets its point now, also where the pulse arrives over a delay line.
- **A `.PROBE` no longer changes a circuit with `CSHUNT`.** `.probe i(X1:p)` gave the node of the terminal a second capacitor, which doubled
  its time constant.
- **`altermod` with a name that the model does not take leaves the card as it is.** `altermod nm vth=0.5` for a card with `LEVEL=3` removed its
  `VTO` without a warning, so that the transistor ran with 0 V. The unused names of cards with `LEVEL=3`, 10, 11, 12, 20 and 21 are now reported too.

### Measurements and commands

- **`.MEASURE ... FIND` at a computed point gives exactly the value of that point.** Beside a much larger value a small one was lost: a diode's
  reverse current of 10 fA came out as 0 after a point with 618 A.
- **`v(0)` can be measured:** it is 0 in `.MEASURE`, as in `.PRINT`. The measure failed with "no signal".
- **A value of a device can stand in a function:** `par('abs(@d1[gd])')` was refused for its brackets.
- **`meas dc` after another analysis takes the variable that it names.** With `let p=...`, `let q=...`, `print p` and a `tran` before it,
  `meas dc m max q` gave the maximum of `p`.
- **`destroy` forgets the numbers of `let` too.** After `let a=7`, `destroy op1` and another `op`, `a` stayed 7 for a circuit with a node `a`.
- **`print v(a)>500mV` is a comparison,** as `print v(a)>0.5` is. It wrote a file named `500mV`.
- **`.WCASE TRAN top ...` takes the measure `top` of the transient** when a `.MEASURE DC` has that name too. It took the first line of the name.
  Where the analysis does not tell them apart, that is an error.
- **`.MC` has a column for each measure.** Measures of one name in two analyses shared a column, as did values of an outer sweep that are equal
  in six digits, and only the last one stayed. They are now `high (DC)`, `high (TRAN)` and `high (V2 = 1.000001)`.
- **A header written before the first analysis stands above the data at each temperature.** With `.TEMP 27 127`, `echo HEADER > data.txt`
  wrote `data.txt`, and the lines behind `op` went to `data_27C.txt` and `data_127C.txt`.

### Running a circuit from an editor

- **`kirimaspice inspect --format=json --stdin deck.cir`** reads the text of the netlist from standard input, for an editor that has not
  saved it. The document also lists the models of each circuit, and says where each element, `.SUBCKT` and model card
  ends ([format](docs/INSPECT.md)).
- **`--control=stdio` lets another program follow and control a run:** pause a transient, go on for some steps or up to a time,
  slow it down to watch it, and end it without losing its points. The binary raw file grows with
  the transient, so its waveforms can be drawn while it runs. A pause changes no value. During a run, the other program can change
  the integration method, the steps, the end time, the tolerances, and the values of sources and resistors ([protocol](docs/RUN_CONTROL.md)).
- **`--set METHOD=gear2` or `--set R1=4.7k` gives a value for one run** in place of the netlist's: the same settings, sources and resistors
  ([names](docs/REFERENCE_MANUAL.md#other-values-than-in-the-netlist)).
- **`--probe 'i(R1)'` or `--probe '@m1[gm]'` records another signal** for one run without a change of the netlist
  ([signals](docs/REFERENCE_MANUAL.md#further-signals-in-the-output-files)). A `.PROBE` line takes operating values like `@m1[gm]` too.
- **`--result=result.json` writes a summary of the run** for another program: the exit code, the files read with their SHA-256,
  the measures, the warnings and the errors ([format](docs/RUN_RESULT.md)).
  On a final Newton failure in an operating point or transient, [`nonconvergence`](docs/RUN_RESULT.md#nodes-that-did-not-settle)
  lists up to three unsettled nodes when their names are available.
- **When the operating point does not converge, the warning names the nodes** whose voltage still moved most, as it does for a
  time step: `DC analysis failed to converge after 100 iterations; V(b) changed most in the last iteration`.
  A later convergence aid may succeed. Check the exit code to tell whether the run failed.

### Netlist input and diagnostics

- **`inspect` gives the right places on lines with names like `OUT[7]`.** The value of `R1 src OUT[7] 1k` was reported as `OUT[7] 1k`.
  Its list of supplies also leaves out sources that `dc<TAB>V1 ...` sweeps and the outputs of `A` bridges, and keeps a source whose name
  only a parameter shares. A misspelled `.models` line gives a warning, no longer an error of the program.
- **An error or a warning about a line of an included file names the file:** `Parse error at line 2 of models/diodes.lib: ...`.
  The numbers of the lines behind an `.INCLUDE` or `.LIB` line are those of your editor. The lines of the included files counted
  too, and no file was named.
- **More errors give the line:** a missing element that an `F`, `H`, `K`, `B` or switch line names, a subcircuit that holds itself,
  and a parameter or an `{expression}` of a `.SUBCKT` body that cannot be computed.
- **More slips in the input are errors:** a parameter that `.WCASE` or `.OPTIMIZE` has twice, of which the last limits held, and a
  `TSTOP` of `.TRAN` that is not above 0, which gave one point.

### Raw files and the C++ library

- **The raw files hold the results of `.NOISE`:** the densities over the frequency and the totals, with the names of ngspice.
  They were only printed.
- **The binary raw file of a DC sweep over two sources has both swept values,** as the ASCII file has. It had one variable `V1-V2` with the
  value of `V1`; now there are `V1` and `V2`, and the plot is named `DC Sweep (2D)`.
- **C++ library:** `StatisticalAnalyzer::compute_stats` gives a `sigma_level` only where the specification has a limit; it was always 3.
  The bins of a histogram no longer depend on the unit of the values.

## v0.0.4 — 2026-12-28

This release runs many more commands of the `.control` blocks written for
ngspice, among them `write`, `option`, `fft`, `altermod` and `load`. It
computes JFET cards of level 2, finds operating points that v0.0.3 gave up, and
writes the circuit of a netlist as JSON for other programs. It also corrects three
faults of v0.0.3 that gave wrong results without a warning.
Follow the [build instructions](README.md#building) for Linux or macOS.
APIs, netlist syntax and output formats may still change during 0.x development.

**Results of existing netlists can change:**

| If a netlist has | Then |
| --- | --- |
| `option temp=125` or `set reltol=1e-5` in a `.control` block | the analyses after it are computed with this value; it had no effect |
| `linearize`, `fft`, `fourier`, `save`, `altermod`, `continue`, `goto`, `psd`, `spec`, `setscale` or `load` there | the command is run; it was skipped with a warning |
| several `sp` commands there | each is run, and not the last alone |
| `echo` or `print` with `> file` there | the text goes to that file, and not to standard output |
| a node with the name `e`, `pi` or `i`, and this name in an expression of the commands | it is the voltage of the node, and not the constant |
| a JFET card with `LEVEL=2` | another model computes it; it was taken as level 1, with a warning |
| a JFET card with `LEVEL=3` or another level that is not implemented | it stops with an error |
| a circuit with several operating points | the program can come to another one of them |
| the file name `inspect` | run it as `./inspect`; the word alone is a command now |

The 68 netlists of the repository give the same results as with v0.0.3, but
for three that use `linearize` and four that print into a file.

### Faults of v0.0.3 that gave wrong results

- **`set temp=77` in a `.control` block sets the temperature,** and `set reltol=1e-5` the option. Both were named as
  not used, but in the log alone: a diode behind 1 kΩ at 1 V had 0.629 V, its value at 27 °C, and has 0.542 V now.
  `set units=degrees` had no effect either: `cos(60)` was −0.95 and is 0.5. In v0.0.3, write `.TEMP 77` and `.OPTIONS RELTOL=1e-5` as lines of the
  netlist, and give angles in radians.
  [Other options in a control block](docs/REFERENCE_MANUAL.md#other-options-in-a-control-block)
- **A node with the name `e`, `pi` or `i` is its voltage in the expressions of the commands,** as in ngspice. With 5 V at the node `e`, `e*2` was
  5.44 and `if e > 4` was false. In v0.0.3, write `v(e)`.
- **`set appendwrite` and `setplot` together keep all data of `wrdata`.** After `tran` and `ac`, a table of `tran` that was added
  to a file begun with `ac` was lost. Now each file has what the commands wrote to it, in
  the order of the analyses. In v0.0.3, give each table its own file.

### Commands of a `.control` block

- **The commands `option` and `set` change the options** and the temperature for the analyses after them, until a `reset`,
  as in ngspice-47: `option temp=$t reltol=1e-5`.
  [Other options in a control block](docs/REFERENCE_MANUAL.md#other-options-in-a-control-block)
- **The command `write` writes raw files:** `write out.raw` has all signals of the analysis before
  it, `write out.raw v(out) v(a)-v(b) p` those named, also expressions and waveforms of `let`, in the form of ngspice-47, binary or
  with `set filetype=ascii` as text.
  [Raw files of a control block](docs/REFERENCE_MANUAL.md#raw-files-of-a-control-block-write)
- **The command `load ref.raw`** reads the plots of a raw file, so that `v(out) - tran1.v(out)` compares the circuit with an earlier or a measured
  result. [Raw files as a reference](docs/REFERENCE_MANUAL.md#raw-files-as-a-reference-load)
- **Spectra:** `linearize` gives a transient even times, `fft v(b)` computes its spectrum, with eight windows of
  `set specwindow=`, and `fourier 1k v(b)` prints the harmonics as `.FOUR` does. The values are those of ngspice-47.
  `psd` gives the power density of a waveform, and `spec` its spectrum at chosen frequencies.
  [Spectra in a control block](docs/REFERENCE_MANUAL.md#spectra-in-a-control-block)
- **The commands read the results of `noise`, `tf`, `pz`, `sens`, `sp` and `disto`,** by the names of ngspice-47: `print inoise_total onoise_total_r1`,
  `let g = transfer_function`, `pole(1)`, `db(S_2_1)`, and `meas sp fc when g=-3`. `wrs2p` writes the S-parameters of each `sp`.
  [Results in a control block](docs/REFERENCE_MANUAL.md#results-of-noise-tf-pz-sens-sp-and-disto-in-a-control-block)
- **Variables, functions and jumps:** `set v = ( 1k 2k )` with `$v[2]`, `$#v` and `$?v`, `define last(x) x[length(x)-1]`,
  `continue`, `goto`, `compose`, `strcmp`, the random numbers `sgauss()` and `sunif()` with `setseed`, and `set units=degrees`, as in ngspice-47.
  Before, `$r` of `foreach` alone was read.
  [Variables and functions in a control block](docs/REFERENCE_MANUAL.md#variables-and-functions-in-a-control-block)
- **Plots of variables and text files:** `setplot new`, `destroy`, `unlet`, `display`, `print line`, `print col`, and `echo` and `print` with `> file` or
  `>> file`, in the folder where the program was started or below it.
  [Plots and text files in a control block](docs/REFERENCE_MANUAL.md#plots-and-text-files-in-a-control-block)
- **`altermod nm vto=0.6 kp=200u`** changes a model card for the analyses after it, also one in a subcircuit, `x1:nm`.
- **`save v(b)`** adds signals to those of `.SAVE` for the analyses after it.
- **`setscale v(in)`** puts a signal in place of the time in `print`, `meas`, `wrdata` and `write`; `settype` names the
  quantity of a variable.
- **`print b` and `v1#branch`** read `v(b)` and `i(v1)`, as in ngspice. They were an error or were left out.
- **The functions `avg()`, `norm()` and `group_delay()`:** the running mean, a waveform over its largest magnitude, and the group delay in AC.
- A command that the program does not know gives one warning; it gave two.

### Operating points and device models

- **JFET cards with `LEVEL=2`** have the model of Parker and Skellern, as in ngspice, in every analysis. With
  `NJF(LEVEL=2 VTO=-3 BETA=0.5m Q=1.8 LFGAM=0.05)`, V(gs) = −1 V and V(ds) = 5 V the drain current is 2.227 mA, that of ngspice-47;
  it was 2.000 mA. [JFET cards of level 2](docs/REFERENCE_MANUAL.md#jfet-cards-of-level-2)
- **More operating points are found.** Some differential pairs of JFETs and some amplifiers of bipolar transistors ended with
  `DC analysis failed to converge`: 45 of 3,600 amplifiers with random values, and none of them now. The gate voltages of a JFET
  are limited between iterations as in SPICE, and Gmin stepping goes on with smaller steps where one fails.
- **The pseudo-transient is the last of the convergence aids,** and is tried by itself. It finds the operating point of amplifiers with
  positive feedback where Gmin stepping stops. Each of its steps now has to converge: `PSEUDO_STEPS` is the most steps, 200 by
  default (30 before), and `PSEUDO_DT` the first step. [Options](docs/REFERENCE_MANUAL.md#options)

### The circuit of a netlist for other programs

- **`kirimaspice inspect --format=json deck.cir`** writes the circuit of a netlist: elements, terminals,
  nets, models and subcircuits, each with its file, line and column. It solves nothing. An editor can draw the
  circuit from it. [The circuit of a netlist as JSON](docs/INSPECT.md)
- The program contains [JSON for Modern C++](THIRD_PARTY_NOTICES.md) (MIT) for this command. The build fetched it before too, for a test.

## v0.0.3 — 2026-12-27

This release runs more netlists that were written for ngspice, LTspice and
PSpice, computes nearly every parameter of diode, bipolar and BSIM4 cards, adds
the distortion analysis `.DISTO` and lets the commands of a `.control` block
compute with the results. Transients of BSIM circuits take about a third of the
time. It also corrects six faults of v0.0.2 that gave wrong results without an
error. Follow the [build instructions](README.md#building) for Linux or macOS.
APIs, netlist syntax and output formats may still change during 0.x development.

**Results of existing netlists can change.** These changes are the largest:

| If a netlist has | Then |
| --- | --- |
| a `D`, `Q` or BSIM4 card with parameters that v0.0.2 named in a warning, such as `ISR`, `IKF`, `VP`, `NKF`, `RCO`, `JSS`, `LVTH0` or `RBODYMOD` | its currents, charges or noise change: these parameters are computed now |
| a BSIM4 card with values that the model does not allow, such as `A2=0.005`, or with `VSAT` below 1e4, `DTOX` or `GAMMA1` | its currents change, or the netlist stops with an error |
| a line `T` or `O` | its reflected edges and, under `UIC`, its first edge are right, and the transient has more points; the lossy line `O` is computed exactly |
| `4k7` or `3V3` in an expression | `4k7` is 4700, and was 40007; `3V3` is an error |
| an `R`, `C` or `L` line whose value is the name of a parameter and of a `.MODEL` too | the value of the parameter counts, and not the card |
| `Rser`, `Lser`, `Rpar` or `Cpar` on a `C` or `L` line | they are elements of the circuit, and were named in a warning |
| a `.control` block with `wrdata`, `echo`, `reset` or `2^3^2` | `wrdata` writes its file, `echo` writes to standard output, `reset` undoes an `alter`, and `2^3^2` is 512 |
| the word `ADAPTIVE_STEP` alone in `.OPTIONS` | adaptive steps are on; the word was skipped |
| `.DISTO <rload> <inter>`, or a `Q` card with a `LEVEL` other than 1 and 2 | it stops with an error |

The voltages of other transients differ from those of v0.0.2 by less than the
tolerance `RELTOL`.

### Faults of v0.0.2 that gave wrong results

- **Under `UIC` a source that is on at time 0 sends a steep edge into a line `T`
  or `O`.** It was taken for a slope over the first step, which grew wider with
  each reflection: points of a line of 1.03 ns with steps of 0.1 ns were up to
  0.63 V off, and are now within 10<sup>−9</sup> V. The voltages of `.IC` at the ends of a line
  no longer send a wave into it. In v0.0.2, let the source rise shortly after time 0.
- **The transient sets a time point where a corner of a wave arrives at the
  end of a line `T` or `O`.** When the delay is no whole number of steps,
  reflected edges were cut: one point on the edge of a line of 10.03 ns with
  steps of 0.1 ns was 0.23 V off, and is now within 10<sup>−9</sup> V. Such a run has more points;
  `ITL5` does not count them. With a delay of whole steps nothing changes: choose such a step
  in v0.0.2.
- **`4k7` is 4.7k and `4R7` is 4.7,** also in expressions. On a line they were errors, but in an expression, and in
  `.param r=4k7`, they gave a wrong value without a word: `{4k7}` was 40007. There `3V3`, `10u2x` and `1k.5` are errors now,
  which were 33, 10<sup>−61</sup> and 1000.5. In v0.0.2, write `4.7k`.
  [Numbers](docs/REFERENCE_MANUAL.md#numbers)
- **A capacitor whose current a `B` expression reads keeps its voltage of `.IC` under
  `UIC`.** With `B1 b 0 V=I(C1)*1k` and `.IC V(out)=1`, `C1` at the node `out`
  started from 0 V. In v0.0.2, write `IC=1` on the line of `C1`.
- **BSIM4 checks a card's values as the BSIM4 code does.** `A2` outside 0.01 to
  1, a negative `PRWG` and others are corrected, with a warning; the current of
  a card with `A2=0.005` was off by half. Values without a meaning, such as a
  negative `DVT1` or `VSAT`, stop with an error instead of a wrong result. A
  `VSAT` below 1e4 m/s was raised to it, and is used as it is. `DTOX` gives `TOXP`,
  and `GAMMA1` gives `NDEP` that the card leaves out: neither had an effect. In v0.0.2, give `TOXP` and `NDEP`
  themselves.
  [Checks](docs/REFERENCE_MANUAL.md#checks-of-bsim4-cards)
- **BSIM3 reads the binning terms of `NCH` and `NGATE` per m³ too,** as the
  parameters themselves: `LNCH` above 1e20, `LNGATE` above 1e23. They were taken
  per cm³, and such a transistor carried a wrong current or none.
  In v0.0.2, give `NCH` and its terms per cm³. A value that
  the binning terms move out of the model's range is an error.

### Analyses and outputs

- **The current into any terminal of any element is an output.** `.print tran i(R1)
  id(M1) ic(X1.Q3)`, `.meas tran peak max i(L1)`, and likewise in `.SAVE`, `.FOUR`, `.TF`,
  `.SENS`, `.WCASE`, `.OPTIMIZE` and the commands of a `.control` block, also as ngspice's
  `@m1[id]`. Before, only the currents of voltage sources were outputs. `.PROBE`
  adds currents to the output files, as in ngspice-47; it was ignored.
  [Output signals](docs/REFERENCE_MANUAL.md#output-signals)
- **`par('...')` stands wherever `.PRINT`, `.FOUR` and `.MEASURE` take a signal,** as in
  ngspice-47: `.meas tran p avg par('v(d,s)*id(M1)')` gives the average power in `M1`. Before,
  only the right side of `WHEN` took it.
  [Expressions of signals](docs/REFERENCE_MANUAL.md#expressions-of-signals)
- **`.OP` prints the operating values of the transistors and diodes,** `id`, `vth`, `vdsat`,
  `gm`, `gds`, the capacitances and others, as ngspice does. `.PRINT`, `.MEASURE`, `.FOUR` and
  `.SAVE` take them at each point of a DC sweep or a transient: `@m1[gm]`,
  `par('@m1[gm]/@m1[id]')`.
  [Operating values](docs/REFERENCE_MANUAL.md#operating-values-of-transistors-and-diodes)
- **`.DISTO` computes the distortion of small signals,** with the syntax of
  ngspice: `.DISTO DEC 10 1k 100meg` gives the second and the third harmonic of
  the sources with `DISTOF1`, and a value of F2OVERF1 behind it the products of
  two tones. `.PRINT DISTO v(out)` prints them with their ratios to the signal in
  %, and `<base>_disto.csv` holds them for every node. It works for every device,
  also for BSIM4 and `B` sources, where ngspice-47 gives 0. The line was read and
  not run; its old form `.DISTO <rload> <inter>` is an error now.
  [Small-signal distortion](docs/REFERENCE_MANUAL.md#small-signal-distortion)
- **`.DC` sweeps a parameter of the netlist,** `.dc param rload 1k 10k 1k`, and takes `DEC`, `OCT` and `LIST`,
  as PSpice's does, alone or nested, also as the command `dc`. They were errors. In the expressions of `.PRINT DC` and
  `.MEASURE DC` the parameters have the values of each point, also in a `.DC TEMP` where they read `TEMPER`: there they had
  those of the circuit temperature. [Sweeps of `.DC`](docs/REFERENCE_MANUAL.md#sweeps-of-dc)
- **`.OPTIONS SAVECURRENTS` puts the currents of all elements in the output files,** those inside subcircuits too, as in
  ngspice. It was skipped with a warning. [Save the currents of all elements](docs/REFERENCE_MANUAL.md#save-the-currents-of-all-elements)
- `.PRINT DC`, `TRAN` and `OP` and the `print` command take an expression of signals without `par('...')`,
  `v(a)-v(b)`, as the `print` of ngspice-47 does. It was left out with a warning.
- `.PRINT AC`, `.MEASURE AC` and the `print` command take `db(v(out))`, `mag()`, `ph()`, `real()` and
  `imag()` beside `vdb(out)` and the others, as in ngspice-47. They were left out with a warning.
- `PWL FILE=<path>` takes the points of a source from a text file, `.PRINT OP` prints
  signals at the operating point, `all` stands for every node voltage and branch current,
  and `.PRINT NOISE` is read.
- A `.MEASURE` uses the values of measures before it, as in LTspice: the bandwidth is `.meas ac bw trig vm(out)=top/sqrt(2) rise=1
  targ vm(out)=top/sqrt(2) fall=last`. Such lines were left out with a warning.
- `.MEASURE` has `MAX_AT` and `MIN_AT`, the time, frequency or swept value of the
  maximum and the minimum, as in ngspice-47.

### Commands of a `.control` block

- **The commands of a `.control` block compute with the results,** as in ngspice-47: `print v(b)[3]`,
  `let f = 1/t50` with a measure of `meas`, `if v(b)[3] > 1`, `alter R1 = 2k*x`. They were errors, or left
  out with a warning. `print x` prints a variable, and `echo` writes to standard output with the values of
  `$&x`; it wrote its text as it stood to the log.
  [Numbers from the results](docs/REFERENCE_MANUAL.md#numbers-from-the-results-in-a-control-block)
- **A variable of a `.control` block holds a waveform,** `let p = v(a)*i(V1)`, for `print`, `wrdata` and `meas`,
  with `mean`, `vecmax`, `vecmin`, `stddev`, `integ` and `deriv`, as in ngspice-47. In AC the commands compute with
  complex numbers, `print db(v(out)/v(in))`, and `tran1.v(b)` reads the result of another analysis. These were
  errors, or left out with a warning. `print` behind `setplot` writes to the table of that analysis, also when
  another of its kind follows. [Waveforms in the commands](docs/REFERENCE_MANUAL.md#waveforms-in-the-commands-of-a-control-block)
- **A variable of a `.control` block holds a complex number too,** as in ngspice-47: `let x = h[3]`, `let z = (50,10)`,
  and behind `ac lin 1` `let h = v(b)/v(a)`. They were errors. `j()`, `conj()` and the imaginary unit `i` are new.
  [Complex numbers in the commands](docs/REFERENCE_MANUAL.md#complex-numbers-in-the-commands)
- **The commands of a `.control` block take parts of a waveform,** `v(b)[2,4]` and by the time `v(b)[[5u,10u]]`, and assign
  points of a variable, `let p[1] = 7`. `vector()` and `unitvec()` make rows of numbers that gather a result of each analysis in a
  loop. They were errors. A range keeps its times, where that of ngspice-47 begins at the first one.
  [Ranges, points and rows](docs/REFERENCE_MANUAL.md#ranges-points-and-rows-in-a-control-block)
- **Powers in a row are read from the right in the commands of a `.control` block and in a bare expression on a
  `.PRINT` line,** as in ngspice-47: `let x = 2^3^2` gives 512, and gave 64. A netlist with such a command gives other
  results. The expressions of the netlist itself keep 64, as in ngspice.
  [Powers in a row](docs/REFERENCE_MANUAL.md#powers-in-a-row)
- **The command `wrdata` of a `.control` block writes signals to a file,** as columns of numbers in
  the form of ngspice-47, with `setplot` and the variables `wr_singlescale`, `wr_vecnames`, `numdgt` and
  `appendwrite`. It was skipped with a warning. It writes only in the folder where the program was started,
  or below it. [Table files](docs/REFERENCE_MANUAL.md#table-files-wrdata)
- **The commands `alterparam` and `reset` of a `.control` block run a netlist with other parameters,** also
  in a loop, as in ngspice-47: `alterparam r=2k`, `alterparam <subcircuit> z=1k`. They were skipped with a warning.
  So a netlist with a `reset` behind an `alter` may give other results: the `alter` ends there now.
  [Other parameter values](docs/REFERENCE_MANUAL.md#other-parameter-values-in-a-control-block)
- A line of comment in the block, which begins with `*`, is no longer named in a warning as an unknown command.

### Netlists and expressions

- **The lines of the analyses, `.OPTIONS`, `.TEMP`, `.IC`, `.STEP` and others take
  expressions,** `.tran {tau/100} {5*tau}`, as in ngspice-47. They were errors, and in
  `.OPTIONS` warnings. A number that cannot be read is now named with its line.
  [Expressions](docs/REFERENCE_MANUAL.md#expressions)
- **The name of a parameter stands for its value without braces,** `R1 a b rv`,
  `M1 d g s b nch W=wn`, on the lines of elements, `.MODEL` and `.SUBCKT`, as in ngspice-47,
  and `.param f(x)='2*x'` defines a function. They were errors, but where an `R`, `C` or `L`
  line named a parameter and a `.MODEL` of one name: now the parameter counts.
  [Expressions](docs/REFERENCE_MANUAL.md#expressions)
- **`.OPTIONS` takes words without a value.** `NOACCT`, `NOPAGE`, `KLU` and other flags that change no result pass in silence,
  `AUTOSTOP`, `INTERP` and others are named as not supported, and a switch alone, `ADAPTIVE_STEP`, is on. Each was
  skipped as malformed. [Flags of other simulators](docs/REFERENCE_MANUAL.md#flags-of-other-simulators)
- **Netlists written for LTspice run in more cases.** `Rser`, `Lser`, `Rpar`, `Cpar` and
  `RLshunt` on the lines of `C`, `L` and `V` are elements of the circuit; before, a warning said that they
  were not used, and on a `V` they were an error. `SINE(0 1 1k)`, `10µ`, `.tran 5m`, `.meas top MAX V(a)`,
  `.meas p AVG V(a)*I(R1) FROM 0 TO 1m` and `.meas y PARAM x*2` are read, `.tran 0 5m` steps by 5 µs instead of ending at 0, and `mfg=OnSemi type=silicon` on a card is no error.
  [Netlists written for LTspice](docs/PORTING.md#netlists-written-for-ltspice)
- **`E` and `G` take a transfer function as a table of frequency, gain and
  phase,** `E1 out 0 FREQ {V(in)} = (0,0,0) (1k,-3,-45)`, with PSpice's words
  `DB`, `MAG`, `DEG`, `RAD`, `R_I` and `DELAY=`. All analyses but `.PZ` use it. The form
  was an error. The transient finds the filter behind the table, and stops with
  an error where none comes within 10 %.
  [Transfer functions from a table](docs/REFERENCE_MANUAL.md#transfer-functions-from-a-table)
- **The expressions of elements integrate and delay,** with `sdt()`, `idt()`, `idtmod()`, `delay()` and
  `absdelay()`, the names of LTspice; `SDT()` is PSpice's too. `B1 saw 0 V=idt(10k, 0, V(saw) > 1)` is an oscillator.
  They were errors. [Integrals and delays](docs/REFERENCE_MANUAL.md#integrals-and-delays)
- **`HERTZ` is the frequency in the expressions of elements,** `R1 a b R='0.1*sqrt(1+HERTZ/1e5)'`,
  in `.AC`, `.NOISE` and `.SP`, as in ngspice-47. It was an unknown name.
  [Behavioural sources](docs/REFERENCE_MANUAL.md#behavioural-sources)
- `B` expressions take `limit(x, min, max)`, and all expressions `pwrs(x, y)` and `stp(x)`, as in PSpice.
- **A `.MODEL` card may be like another one,** `.model q2 AKO:q1 (bf=50)`, as in PSpice.
  It was an error. [Models](docs/REFERENCE_MANUAL.md#models)
- **`PWL` repeats with `R=<time>` and starts later with `TD=<delay>`, and the waveform
  `AM` is there,** as in ngspice-47. They were errors. The transient sets a point
  on the `TD` of `AM` and `SFFM`, where they jump from 0.
  [Sources](docs/REFERENCE_MANUAL.md#sources)
- `PULSE` takes the number of its pulses, `PULSE(0 1 0 1n 1n 5u 10u 3)`, as in ngspice-47, and
  `SIN` that of its periods, as in LTspice. They were errors.
- **Sources give noise and random levels in a transient, `TRNOISE` and `TRRANDOM`,** with
  the arguments of ngspice-47: white and 1/f noise, telegraph signals, and four
  distributions. They were errors. The waveforms are the same in every run until
  `.OPTIONS SEED` changes them.
  [Noise and random levels](docs/REFERENCE_MANUAL.md#noise-and-random-levels-in-a-transient)
- **One `K` line couples more than two inductors,** `K1 L1 L2 L3 0.99`, each pair with
  the same coefficient, as in PSpice and LTspice. It was an error.
- The line `T` takes its length as `F=<frequency> NL=<wavelengths>` too, as in ngspice.
- **`O` takes an `LTRA` card, as in ngspice:** `O1 a 0 b 0 lm` with
  `.model lm ltra(r=5 l=250n c=100p len=2)`. It was an error. `L` and `C` must
  be above 0. A word of an `O` line that is not used is named in a warning.
- **The message for a missing model names the model** on a MOSFET line with four
  terminals and a bipolar transistor's with a substrate. `M1 a a 0 0 NOM` gave
  `Undefined MOSFET model: 0`, the name of the bulk node.
- Three new [examples](examples/README.md): `buck_converter.sp`, a converter from 12 V to 4.7 V and where the rest
  of its power goes, `gm_over_id.sp`, which sizes a transistor by g<sub>m</sub>/I<sub>D</sub>, and `bjt_distortion.sp`.

### Device models

- **The diode uses nearly all of the parameters of ngspice's and PSpice's cards:** recombination
  (`ISR`, `NR`), high injection (`IKF`, `IKR`), the breakdown's `NBV`, `IBVL` and
  `NBVL`, tunnelling (`JTUN`), the sidewall (`PJ` with `JSW`, `CJP`, `RSW` and
  others) and the temperature coefficients (`TRS1`, `TBV1`, `TIKF`, `TLEV`
  and others). They were named in a warning and not used: results with such cards
  change. [Diode cards](docs/REFERENCE_MANUAL.md#diode-cards)
- **Soft recovery of diodes, `VP`,** for `D` cards and the body diode of `VDMOS` cards, as in ngspice:
  after a turn-off the reverse current falls with the time constant `VP`·`TT` and does not stop at once.
  It was named in a warning and not used: results with such cards change.
  [Diode cards](docs/REFERENCE_MANUAL.md#diode-cards)
- **The bipolar transistor uses all of the parameters of ngspice's `LEVEL=1` cards:**
  quasi-saturation (`RCO`, `VO`, `GAMMA`, `QCO`), the roll-off exponent `NKF`,
  separate currents `IBE` and `IBC`, the areas `AREAB` and `AREAC`, `TREF`, `TLEV`, `TLEVC` and
  the temperature coefficients (`TRB1`, `TBF1`, `TIKF1` and others). They were
  named in a warning and not used: results with such cards change. A `LEVEL`
  other than 1 and 2 is an error.
  [Bipolar cards](docs/REFERENCE_MANUAL.md#bipolar-cards)
- **A `D` card with `RON`, `ROFF`, `VFWD`, `VREV` or `RREV` is a diode of straight lines,** as in
  LTspice, with `EPSILON` and `ILIMIT` for a round corner and a limited current. Before, a warning
  said that these were not used, and the diode was a junction of 10<sup>−14</sup> A.
  [Diodes of straight lines](docs/REFERENCE_MANUAL.md#diodes-of-straight-lines)
- **Power MOSFET cards of type `VDMOS`,** as ngspice and LTspice have them: `.model QM
  VDMOS(pchan Vto=-4 Kp=30 Rd=20m Cgdmax=1n ...)`, with weak inversion,
  quasi-saturation, the gate charge, the body diode and the temperature. They were an error.
  [Power MOSFET cards](docs/REFERENCE_MANUAL.md#power-mosfet-cards)
- **Self-heating of power MOSFETs and diodes,** `THERMAL` on the element line with
  `RTHJC`, `RTHCA` and `CTHJ` of a `VDMOS` card or `RTH0` and `CTH0` of a `D` card, as in ngspice. The
  temperatures of the junction and of the case are the voltages of nodes.
  [Self-heating](docs/REFERENCE_MANUAL.md#self-heating-of-power-devices)
- **BSIM3 and BSIM4 cards of a process with several sizes.** A transistor
  that names `nch` takes the card `nch.1`, `nch.2`, ... whose `LMIN`, `LMAX`,
  `WMIN` and `WMAX` hold its size, as in ngspice. It was an error. BSIM4 also
  reads the binning parameters (`LVTH0`, `WVTH0`, `PVTH0` and the others),
  which were named in a warning and not used: results with such cards change.
  [Binning](docs/REFERENCE_MANUAL.md#binning-of-bsim3-and-bsim4-cards)
- **BSIM4 reads `JSS`,** the saturation current of the bulk junctions. It was
  named in a warning, and the source, and the drain without `JSD`, took the
  default 1e-4 A/m². Leakage and forward currents of such cards change.
- **More effects of BSIM4,** which were named in a warning and not computed:
  impact ionization (`ALPHA0`, `ALPHA1`, `BETA0`), the channel width that
  depends on the bias (`DWG`, `DWB`), the velocity overshoot (`LAMBDA`), the
  velocity limit at the source end (`VTL`, `XN`, `LC`) and `KETAC`.
  [Further effects](docs/REFERENCE_MANUAL.md#further-effects-of-bsim4-level14-or-54)
- **The layout of BSIM4 transistors:** the stress of the trench isolation
  (`SA`, `SB` and `SD` on the element line, `KU0`, `KVTH0` and others on the
  card), the proximity of the well's edge (`WPEMOD=1`, `SC` or `SCA`, `SCB`,
  `SCC`), and `DELVTO` and `MULU0` on the element line.
  [Layout](docs/REFERENCE_MANUAL.md#layout-of-bsim4-transistors)
- **The substrate resistances of BSIM4,** `RBODYMOD` 1 and 2, with their thermal
  noise. The names were listed in a warning, and the substrate had no
  resistance.
  [Resistances](docs/REFERENCE_MANUAL.md#gate-and-substrate-resistances-of-bsim4)
- **The time that the charge of a BSIM4 channel needs:** `ACNQSMOD=1` in AC, noise
  and `.PZ`, and `TRNQSMOD=1` in the transient. Both were named in a warning, and
  the charge followed the voltages at once.
  [Delay](docs/REFERENCE_MANUAL.md#the-delay-of-bsim4s-channel-charge)
- **High-k dielectrics, metal gates and substrates other than silicon in BSIM4:**
  `MTRLMOD=1` with `EOT`, `PHIG`, `EPSRGATE`, `EPSRSUB` and the others, which were named
  in a warning. With this the model computes everything that a BSIM4 4.8.3 card
  can select.
  [Materials](docs/REFERENCE_MANUAL.md#high-k-dielectrics-metal-gates-and-other-substrates-of-bsim4)
- The saturation voltage of BSIM4 takes a low mobility as it is. With `MOBMOD=2` above
  `TNOM` the drain current was off by up to 1e-5 of its value.

### Transients and speed

- **Transients take less time.** A ring of 21 BSIM4 inverters takes
  0.32 s instead of 0.86 s (ngspice-47: 0.32 s), one of BSIM3 inverters 0.23 s instead of 0.62 s (0.24 s),
  40 BSIM3 inverters most of which are at rest 0.21 s instead of 0.98 s (0.45 s), and an RC ladder of 200 sections
  0.09 s instead of 0.33 s (0.24 s). Fixed steps start their iterations on the parabola
  through the last points, the iterations end where the next one would change nothing that matters, a BSIM3 or BSIM4
  transistor that hardly moved keeps its last evaluation, and the matrix entries of linear elements are kept
  while the step stays the same. The waveforms differ from those
  before by less than the tolerance (`RELTOL`), and a linear circuit runs with `ITL4=1`.
  [Measurements](KNOWN_ISSUES.md#analyses),
  [when an iteration has converged](docs/SOLVER_ALGORITHMS.md#decide-that-the-iteration-has-converged)
- **`.tran 20n 4m` runs to its end.** The limit `ITL5` stopped every transient after 100000 steps. Without
  `.OPTIONS ITL5` it is now ten times the steps that the `.TRAN` line asks for, up to 10<sup>7</sup>.
  [Options](docs/REFERENCE_MANUAL.md#options)
- **The transient of the lossy line `O` is no longer an approximation.** It
  solves the telegrapher's equations for any `R` and `G`. A 1 V step through a
  line of 2 m, 50 Ω and `R=5` differed by up to 0.17 V on its edge, and is now
  within 10<sup>−8</sup> V of the exact answer. Results with a lossy line
  change. The step is limited to `TD`, no longer to a sixteenth of it.
- **Waveform files are written faster,** with the same content. For an RC low-pass with 200 000 points, the SSF file of
  `-o` adds 0.04 s to a run instead of 0.29 s, `--raw-out` 0.05 s instead of 0.29 s and `--raw-binary-out` 0.01 s
  instead of 0.04 s.

## v0.0.2 — 2026-12-25

This release corrects faults of v0.0.1 that gave wrong results without an
error. It also adds analyses, device equations and netlist syntax. Follow the
[build instructions](README.md#building) for Linux or macOS. APIs, netlist
syntax and output formats may still change during 0.x development.

**Results of existing netlists can change.** These changes are the largest:

| If a netlist has | Then |
| --- | --- |
| a BSIM3 card (`LEVEL` 8 or 49) | every result changes: the model is BSIM3v3.3 now, and was a simplified one |
| a FinFET (`LEVEL=12`) | its current changes, to 2.1 times the old one at 0.8 V with the default parameters |
| a level 3 MOSFET, or a level 1 card with `TOX` | it switches more slowly: its gate capacitance is computed, and at level 3 its junctions too |
| a BSIM4 card with `AGIDL`, `NGATE`, `IGCMOD` or `IGBMOD`, or with `TEMPMOD` 1 or 2 away from `TNOM` | its currents change: these parameters are computed, or follow the BSIM4 code now |
| a Statz MESFET | its gates conduct, and their capacitances follow the bias |
| a `.PORT` line | the port loads the circuit in every analysis |
| several `.DC`, `.TRAN` or `.AC` lines, or a `.control` block | every line runs, and the results stand in the order of the commands |
| adaptive time steps | the number of points changes, and `MAXORD` is 2 by default |

### Faults of v0.0.1 that gave wrong results

- The AC analysis of a circuit with a `B` source, or with an `E`, `F`, `G` or
  `H` in the `POLY` form, could give wrong values at single frequencies,
  without a message. The frequencies are solved in parallel and used the
  variables of one expression at the same time. In one circuit, 1 run in 40 of
  13 points had such a point, off by 6 %; in a chain of 24 `B` sources, 142 runs
  in 200 of 121 points had one. v0.0.1 has this fault too: run such an analysis
  with `OMP_NUM_THREADS=1` there.
- A `B` expression that begins with a value in braces and goes on after it, as
  `V={k}*V(a)+1`, was cut at the brace: the source gave `{k}`, without a
  message. v0.0.1 has this fault too; write the whole expression in braces there.
- **A `.FUNC` with the name of a built-in function takes its place.** One named
  `sgn`, `clamp`, `max`, `sum` or so was named in a warning, and the built-in
  function gave the value. v0.0.1 has this fault too: give the function
  another name there.
- **Every `.DC`, `.TRAN`, `.AC`, `.WCASE` and `.OPTIMIZE` line is run.** Of
  several, only the last was, without a message, and a `.TRAN` without a TSTART
  took that of the line before it. v0.0.1 has this fault too, of `.DC`, `.TRAN`
  and `.AC`: write one line of each there. `.MC` and `.SP` still run the last line, now with a warning.
  [How the program chooses analyses](docs/REFERENCE_MANUAL.md#how-the-program-chooses-analyses)
- **`M=<n>` on an `X` line gives n copies of the subcircuit in parallel.** It
  was taken as an unknown parameter without a word, and the circuit had one
  copy. Where the subcircuit declares `M` itself, it stays its parameter.
  v0.0.1 has this fault too: write one `X` line for each copy there.

### Netlists and expressions

- **Resistors, capacitors, inductors and the sources `E` and `G` take an
  expression of voltages and currents,** as in ngspice: `R1 a b R='1k*(1+V(c))'`,
  `C=`, the charge `Q=`, `L=`, `VALUE={...}`, `VOL=`, `CUR=` and `TABLE`. They
  were errors.
  [Elements given by an expression](docs/REFERENCE_MANUAL.md#elements-given-by-an-expression)
- **`E` and `G` take a transfer function,** `E1 out 0 LAPLACE {V(in)}
  {1/(1+s*1u)}`, and every `B` expression may call `laplace(<x>, <H>)`. The
  operating point, AC, transient, noise and `.PZ` include it. It was an error.
  [Transfer functions](docs/REFERENCE_MANUAL.md#transfer-functions)
- Expressions take ngspice's operators `**`, `&&`, `||`, `!` and `<>` and its
  functions `ln`, `int`, `nint`, `sqr`, `arctan`, `u`, `u2`, `uramp`, `pwr`,
  `pwl` and `ternary_fcn`, and `table`. A `B` source also reads `TEMPER`, the
  constant `e` and the time derivative `ddt()`, and takes `M`, `TC1`, `TC2`,
  `TEMP` and `DTEMP`. [Operators and functions](docs/REFERENCE_MANUAL.md#expressions)
- A `.FUNC` takes up to 20 arguments, or none; it took one to three. Its body
  may read voltages, currents, `TIME` and `TEMPER` and call `ddt()` where an
  element calls it. A circuit whose `B` sources call functions runs much
  faster: 24 s became 0.02 s in one of 4000 time steps.
- **`TEMPER`, the temperature of the circuit, may stand in every value:** in
  `.PARAM`, on the lines of the elements, in `.MODEL` cards, on `X` lines and in
  `.IF`. It was an error there. A `.TEMP` list and `.DC TEMP` take the values of
  each temperature.
  [The temperature in a value](docs/REFERENCE_MANUAL.md#the-temperature-in-a-value)
- The lines of `R`, `C`, `L`, `D`, `Q`, `J`, `I`, `F` and `G` take `M`, those of
  `D`, `Q`, `J` and `Z` an area, as `AREA=<v>` or as the number after the model,
  and those of `R`, `C`, `L`, `D`, `Q`, `J`, `M` and `Z` a temperature of their
  own, `TEMP=<°C>` or `DTEMP=<°C>`. They were named in a warning and not used.
  [Parameters of the element lines](docs/REFERENCE_MANUAL.md#parameters-that-many-elements-take)
- Resistors, capacitors and inductors take a `.MODEL` card, of type `R` (or
  `RES`), `C` or `L`, with the value from a length and a width, temperature
  coefficients and the flicker noise of a resistor. Such a card was an error.
  The lines of `R`, `C` and `L` take `SCALE`, `TC1`, `TC2`, `TC=` and the value by
  name, such as `R=`, and a resistor also `TCE`, `AC` and `NOISY`.
  [Resistors, capacitors and inductors](docs/REFERENCE_MANUAL.md#resistors-capacitors-and-inductors)
- **The commands of a `.control` block run in their order,** and their results
  stand in it; they were grouped by analysis. `run` runs the analysis lines
  of the netlist where it stands, with the `alter` settings there. It was
  only logged, and the lines ran once with the last settings. Without `run`
  the lines follow the block; they came first. The order of the plots in the raw
  files changes with it.
  [How the program chooses analyses](docs/REFERENCE_MANUAL.md#how-the-program-chooses-analyses)
- `2^3^2` is 64, as in ngspice. It was 512.
- An expression in braces that has no value, as the root of a negative number,
  is an error at its line. It went on as NaN.
- `M` other than 1 on a SiC MOSFET, GaN HEMT, FinFET, VDMOS or IGBT is an
  error. It was named in a warning, and the circuit had one transistor.
- Read `$ load` and `//load` as end comments. The width in `W=10u $ W=20u`
  is 10 µm. [Comment syntax](docs/FAQ.md#how-do-i-write-a-comment-at-the-end-of-a-line)
- `.OPTIONS CSHUNT` adds a capacitance from every node to ground, as in
  ngspice. It is for transients that stop at a node without any capacitance,
  such as the output of a CMOS inverter without a load. When a transient
  stops at the iteration limit, the message now names the node that did not
  settle and those without capacitance.

### Analyses and measurements

- `.MC <runs> DC|AC|TRAN [SEED=<n>]` runs the Monte Carlo analysis, which was
  read and skipped: the statistics of the operating point and of each
  `.MEASURE`, and the values of all runs in `<base>_mc.csv`. The parts vary by
  the functions `gauss`, `agauss`, `unif`, `aunif` and `limit` of ngspice, which
  give their nominal values without `.MC`.
  [How to use it](docs/FAQ.md#how-do-i-run-a-monte-carlo-analysis)
- `.WCASE` and `.OPTIMIZE` run; they were read and skipped. `.WCASE` prints the
  limits of a measure, a voltage or a current over the tolerances of the parts,
  and `.OPTIMIZE` searches for the part values that give its minimum, its maximum
  or a wanted value, with constraints if asked. The parameters are `.PARAM`
  values or those of a device (`R1.resistance`). A word that these lines cannot
  use was ignored and is now an error.
  [How to use them](docs/FAQ.md#how-do-i-find-the-part-value-that-gives-a-wanted-result)
- `.SP DEC|OCT|LIN <n> <fstart> <fstop>` computes the S-parameters between
  the ports, as in ngspice-47, and writes a Touchstone file such as
  `circuit.s2p`. `.SP` was an unknown directive. Ports are voltage sources with
  `PORTNUM <n>` and `Z0 <ohm>`, which were an error, or `.PORT` lines.
  [Ports](docs/REFERENCE_MANUAL.md#ports)
- A `.PORT` line was named in a warning and not used. It is now a source of 0 V
  behind its resistance in **every** analysis of the netlist.
- `SParameterSolver` of the library uses the bias and the equations of the AC
  analysis. It took a zero bias when the operating point failed, the ports in
  the order of their lines instead of their numbers, and an open circuit at
  each port for the bias. Ports with different resistances give a Touchstone
  2.0 file with `[Reference]`; before, the file named that of the first port.
- **`.PZ` finds the poles and zeros of circuits of any size** and takes every
  device but the transmission lines. It stopped at more than four capacitances
  and inductances and at diodes, `B` sources, switches and power devices. A
  voltage source at the input terminals, which gave `singular small-signal
  matrix`, is now the input.
  [How it works](docs/SOLVER_ALGORITHMS.md#poles-and-zeros)
- `.DC` sweeps the temperature, `.DC TEMP -40 125 5`, and the value of a
  resistor, `.DC R1 1k 10k 1k`, alone or as one of two sweeps. Both were an
  error. [Example](examples/README.md#a-voltage-that-does-not-depend-on-the-temperature)
- A `.MEASURE ... PARAM=` may name measures of other analyses, such as a time
  of the transient beside a gain of AC, also in `.MC`, `.WCASE` and
  `.OPTIMIZE`. It failed. A measure with `GOAL`, `MINVAL` or `WEIGHT` is
  evaluated without them, with a warning; the line was left out.
- `.AC` of a linear circuit runs also when the operating point has no
  solution, as in ngspice-47: a filter with a node between two capacitors
  stopped with `singular matrix` and exit code 1.
- If any `.FOUR` signal fails, the exit code changes **from 0 to 1**.
  The program finishes the other signals and writes the transient table,
  measurements and requested waveform files before stopping. A failed
  `.MEASURE` alone still leaves the exit code at 0.
- The BSIM4 parameter extraction of the library (`BSIM4ParameterExtractor`)
  fits the drain current of the simulator. It had a simplified current that
  was off by orders of magnitude, so it returned its start values and
  reported success. From drain currents of ngspice-47 it now finds `VTH0`,
  `U0`, `K1`, `VSAT` and `PCLM` of the card, for N and P. It reports a failure
  for other parameters, without measurements and when the search does not
  converge, and names a parameter that ends at a limit of the search.

### Device models

- BSIM3 (`LEVEL` 8 and 49) is BSIM3v3.3, written from Berkeley's manual. It
  was a simplified model whose currents were off by a factor of two and that
  carried none for V<sub>DS</sub> < 0. Drain current, charges, junctions,
  impact ionization and noise agree with ngspice-47, and so does the period of
  a ring oscillator, within 2·10<sup>−6</sup>. **Results of every circuit with
  such a card change.** The element line takes `M`, `AD`, `AS`, `PD`, `PS`,
  `NRD` and `NRS` too, `.PZ` accepts the device, and `.SENS` has rows for `U0`,
  `TOX` and `VSAT`. A card with another `VERSION` gives a warning.
  [BSIM3](docs/REFERENCE_MANUAL.md#bsim3-level8-or-49)
- BSIM4 computes the mobility models `MOBMOD` 3, 4 and 6, which fell back to
  0 with a warning. Mode 3, for gates of high permittivity, reads `UCS` and
  `UCSTE`. Another selector is taken as 0, as in ngspice-47.
- BSIM4 computes the depletion of the poly-silicon gate from `NGATE`, for the
  current, the capacitances and the gate-induced leakage. `NGATE` was named
  in a warning and not used (`RDSMOD=1` took only a flat-band voltage from
  it), so cards that give it now have a smaller current when the transistor
  is on: by 13 % with `NGATE=1e20` and `TOXE=2n` at 1.2 V. Cards without
  `NGATE` give the same results as before.
  [BSIM4 poly-gate depletion](docs/REFERENCE_MANUAL.md#bsim4-poly-gate-depletion-level14-or-54)
- BSIM4 computes the gate-induced leakage from the drain (GIDL) and from the
  source (GISL) to the bulk, with both equations of the BSIM4 code
  (`GIDLMOD` 0 and 1). `AGIDL` and the parameters that go with it were named
  in a warning and not used, so cards that give `AGIDL` now have a larger
  current when the transistor is off. As in ngspice, GISL takes the
  parameters of GIDL that the card does not give for it.
- BSIM4 computes the tunnelling current through the gate oxide, to the
  channel, source and drain (`IGCMOD` 1 and 2) and to the bulk (`IGBMOD=1`),
  in every analysis and with its shot noise. The two selectors were read
  without a word and the gate current was 0, so cards that set them now have
  a gate current: 3 µA for `TOXE=1.5n` and 11 nA for 2 nm at 1.2 V, for a
  transistor of 10 µm by 1 µm. Other cards give the same results as before.
  [BSIM4 gate tunnelling current](docs/REFERENCE_MANUAL.md#bsim4-gate-tunnelling-current-level14-or-54)
- `DVT0W`, `DVT1W` and `DVT2W` of a BSIM4 card, the short-channel shift of
  narrow devices, are read. They were named in a warning and not used.
- `EPSROX` of a BSIM4 card now acts on velocity saturation too. With
  `EPSROX=20` the drain current was up to 9 % too low.
- `K3B` of a BSIM4 card now acts on the bulk charge factor too, and not only
  on the threshold voltage. With `K3B=10` the drain current was off by up to
  0.2 %, and in some narrow devices with `W0=0` by 3 %.
- `NDEP` above 1e20 and `NSD` above 1e23 on a BSIM4 card are read as
  m<sup>−3</sup>, as in the BSIM4 code. They were taken as cm<sup>−3</sup>,
  so a card with `NDEP=1.7e23` had no drain current.
- The output resistance of BSIM4 takes `NDEP` below 1e15 cm<sup>−3</sup> as
  it is, and not as 1e15. With `NDEP=1e14` the drain current was 18 % too low.
- With `RDSMOD=1` and `NGATE`, the flat-band voltage in the source and drain
  resistances of BSIM4 follows the BSIM4 code and ngspice-47, where the BSIM4
  manual differs: it is that of `TNOM` at every temperature, and `VFBSDOFF`
  and `TVFBSDOFF` do not enter. These two act only on the gate tunnelling
  current. In the cards tried, the current away from `TNOM` changes by up to
  0.03 %, by 0.2 % with a low `NGATE` of 1e18, and with `VFBSDOFF=0.1` by
  about 0.3 %.
- With `TEMPMOD` 1 and 2, `UB1` of BSIM4 scales `UB` as
  UB·(1 + UB1·(T − `TNOM`)), as in the BSIM4 code and ngspice-47. It was
  added as UB1·(T/`TNOM` − 1), as the BSIM4 manual has it. Away from `TNOM`
  the drain current of cards without `UB1` was off by up to 15 % in the cards
  tried, and a `UB1` meant for the rule of the code, such as 1e-3, gave
  almost no current or ten times too much.
- `NOIC` of BSIM4 is 8.75e9 by default, as in the BSIM4 code and ngspice-47,
  and not the 8.75 of the manual. In cards that leave it out, the flicker
  noise was too low: the noise voltage at the drain at 1 kHz by up to 74 % in
  the cards tried.
- The unified flicker noise of BSIM4 takes the bulk charge factor without the
  body-bias factor of `KETA`, as the BSIM4 code and ngspice-47 do. With a bulk
  bias the noise voltage was too high: by 1 % at −0.8 V with the default
  `KETA`, and by 3 % at −1 V with `KETA=-0.2`.
- With `TNOIMOD=2`, the correlation between the drain noise and the induced
  gate noise of BSIM4 follows the BSIM4 code and ngspice-47. One term had the
  wrong sign, so the correlation was up to twice too strong. The total noise
  at the drain at 1 GHz was off by up to 10 % in the cards tried, with the
  gate behind an impedance.
- BSIM4 uses the permittivities and the electron charge of the BSIM4 code
  everywhere. Its threshold voltage, which was up to 3 µV from ngspice-47's,
  now follows it to a nanovolt.
- The bulk charge factor of BSIM4 has the limits of the BSIM4 code: a smooth
  one below 0.1 and none above. Only unusual cards are affected, such as
  those with `A0=-10` (3 % in the drain current) or a very large `B0`.
- The BSIM4 drain current keeps the terms of the output resistance that are
  small. They were dropped where their Early voltage exceeded 1e5 V, which
  moved the current by up to 1e-5 of its value and made it jump there. At
  the bias points compared, the current now agrees with ngspice-47 to about
  ten digits.
- Operating points of BSIM4 circuits are found more reliably. Between
  iterations BSIM4 now limits its gate and drain voltages, as SPICE does. A
  chain of 30 inverters, which could end without an operating point, is now
  solved in 6 to 10 iterations. `.OPTIONS VOLTAGE_LIMITING=0` turns this off
  too.
- Level 3 MOSFETs have bulk junctions and gate capacitances, as in SPICE.
  Results of existing netlists change. The junctions conduct with `IS`
  (default 1e-14 A) or `JS` with `AD` and `AS`, carry `.OPTIONS GMIN`, and
  hold the charge of `CBD`, `CBS`, `CJ` and `CJSW`. The gate has the
  capacitance of `TOX` in AC, transient and pole-zero analysis, also when
  the card does not give `TOX` (default 100 nm), so switching is slower than
  before.
- Level 3 MOSFETs take `M` on the element line (parallel devices) and `KF`
  and `AF` on the card (flicker noise, the formula of level 1). They were
  named in a warning and not used, so netlists that give them change their
  results.
- Level 3 MOSFETs limit their gate, drain and bulk voltages between
  iterations in the same way, so that long chains of them have an operating
  point too. They also limit a step out of saturation, so that a drain can
  settle just above V<sub>DSAT</sub>; some DC sweeps of inverters at 5 V and
  above failed there. Their conductances come from the equations of the
  current itself, not from differences.
- `TOX` on a level-1 card gives the gate its capacitance, as in SPICE, in AC,
  transient and pole-zero analysis. Netlists with such a card switch more
  slowly than before, and the warning that the capacitance is not used is
  gone. A level-1 card without `TOX` gives the same results as before.
- The FinFET (`LEVEL=12`) computes its current with one equation in every
  region. The current jumped at the threshold. `TFIN` and `VSAT`, which were
  read and not used, act on it: the gate's width is
  `NFIN`·(2·`HFIN` + `TFIN`), not `NFIN`·`HFIN`, and `VSAT` limits the
  carriers' velocity. With the default parameters the current at 0.8 V is
  2.1 times the old one, and `NFIN` or `U0` of a fitted card needs a new value.
  [The equation](docs/REFERENCE_MANUAL.md#finfet-level12)
- Statz MESFETs now conduct through both gate junctions. The model card
  accepts `IS` (default 1e-14 A). Set `IS=0` to disable Schottky current
  while keeping the `GMIN` shunts.
- `CGS` and `CGD` of a Statz MESFET were constant capacitances. They now
  give Statz's gate charge, with the new parameter `PB` (default 1 V), as in
  ngspice-47. The capacitances follow the bias, so AC, pole–zero and
  transient results of circuits with them change.
- `.OPTIONS GMIN` now also sets the shunts across the junctions of diodes,
  JFETs, bipolar transistors and BSIM4, which were fixed at 1e-12 S. A
  netlist that does not set `GMIN` gives the same results as before, but
  for bipolar transistors.
- The `GMIN` of a bipolar transistor lies in parallel with its junctions,
  as in ngspice-47. At the default `GMIN` its currents move by about
  1 pA per volt, which shows only at base currents of nanoamperes or less.
  The substrate of a transistor with three terminals is ground, and its
  junction carries `GMIN` too: at the collector of an NPN, at the base of a
  PNP, unless `SUBS` says otherwise.
- `S` and `W` are SPICE's switches, with the cards `SW` and `CSW`: thresholds
  with hysteresis, `RON`, `ROFF`, `ON` and `OFF`. The steps of a transient end
  where a switch turns ([switches](docs/REFERENCE_MANUAL.md#switches)). An `S`
  with three nodes and `NAME=value` parameters stays an SCR.
- An operating point starts with the latches of SCRs and TRIACs off, also after
  a DC sweep that ended with them on.

### Transient analysis

- Adaptive steps estimate the error of the integration formula in use, for the
  node voltages as for the charges. `ERROR_EST=pc` does so and is the default.
  The old default, `physical`, took the error of backward Euler whatever the
  method, from a second solution of every step. A step may be twice as long as
  the one before, as in SPICE, instead of 1.1 or 1.2 times. An inverter of
  bipolar transistors takes 156 points instead of 410, a buck converter 19 600
  instead of 63 900, and each point half the work. The errors stay within the
  tolerances but use more of them: by 1 to 2 times in the transistor circuits
  tried, and more in an oscillation without losses, where a lower
  `LTE_RELTOL` gives the old accuracy with a third of the old points.
  `ERROR_EST=physical` is still there.
  [Comparison](docs/SOLVER_ALGORITHMS.md#estimate-the-error-and-decide-on-a-step)
- Adaptive steps without a `METHOD` go from backward Euler to BDF2 and stay
  there, and `MAXORD` is 2 by default, as in ngspice (it was 3). The order
  used to fall back to backward Euler and rarely rose again: a ring
  oscillator of five level 1 inverters was up to 1.6 V off its waveform. BDF3 fed weakly damped
  resonances and needs `MAXORD=3` now.
- Adaptive steps with `METHOD=BE` and `ERROR_EST=pc` keep the tolerance. The
  estimate did not contain the error of backward Euler, so steps passed with
  up to 226 times the error scale of `LTE_RELTOL` and `LTE_ABSTOL` in the
  circuits tried, where `TRTOL=7` allows 7. Such runs take more points and are closer to the exact
  waveform; with `combined`, and where the automatic order uses backward
  Euler, the points change too.
- `CHGTOL` means the same for every device on adaptive steps, as in SPICE: the
  charge below which `LTE_RELTOL` no longer shrinks the tolerance of a charge.
  Bipolar transistors measured their charges against `CHGTOL` alone, and the
  other devices hardly used it. An inverter with a bipolar transistor took 1293
  points instead of 410 for the same error, and stopped with
  `CHGTOL=1e-16`. The fluxes of inductors are controlled too. A rectifier takes
  459 points instead of 334, and its error falls from 17 to 0.7 mV. A weakly
  damped resonance whose current matters takes more points: 3699 instead of
  426 for 500 periods.
- Adaptive steps pass a jump of a node voltage, such as that of a behavioural
  source with a condition, at the minimum step. The same holds for the first
  step under `UIC`, where a supply jumps from 0 to its value: a ring
  oscillator with node capacitances of a few fF behind a few ohm stopped
  there with `Timestep 1 failed`.
- Under `UIC`, the point at time 0 is the solved circuit: it has the voltages
  that `IC=` of a capacitor sets, the voltages of the sources, and the
  branch currents. It had only the voltages of `.IC` and zeros elsewhere,
  which also gave wrong maxima, integrals and crossings in `.MEASURE`.
- Under `UIC`, initial conditions that contradict a source, such as an
  uncharged capacitor across a supply, no longer leave a supply current that
  alternates in sign until the end with the default `METHOD=trap`. The
  charge jumps at time 0, and the transient starts after the jump.
  [Start with UIC](docs/TRANSIENT_ANALYSIS.md#with-uic)
- The transient integrates the charge of a diode, as it did for the other
  junctions, and not its capacitance times the change of the voltage. The error
  shrank only in proportion to the time step, whatever the method. In a
  reverse recovery with `TT=5n` and steps of 0.4 ns the trapezoidal rule was
  61 mV (rms) from a fine run of ngspice-47 and is 0.7 mV now; with the
  depletion charge alone, 4.2 and 0.2 mV.
- The gate-drain charge of a VDMOS follows its changing `CGD` over each step.
  The capacitance of the end of the step stood for all of it, so the error
  shrank only in proportion to the step too: for a 20 V switch with a 10 MHz
  sine at its gate, in steps of 0.4 ns, it falls from 183 to 4.4 mV (rms).
- A transient of a circuit without capacitances and inductances starts from the
  same operating point as `.OP`. It was solved as a time step, with at most
  `ITL4` iterations and without `.IC`. A saturated bipolar transistor stopped
  with "Failed to solve initial DC operating point", and a latch started halfway
  between its two states.
- A transient no longer stops with "Sparsity pattern changed significantly"
  when a behavioural source switches from a constant to an expression within
  the iteration of a time step, as `B1 0 out I={V(a)>0.5 ? 1m*V(a)*V(b) : 0}`
  may do.
- `ITL5=0` sets no limit to the number of time points. It stopped every
  transient at once.
- A switch whose control stops at its threshold, as with the default `VT` of 0
  and a pulse from 0 V, no longer slows the transient: 20 µs of a boost
  converter took 14 s and take 0.04 s.

### Speed, messages and documents

- BSIM4 circuits run faster: the transient analysis of a ring oscillator
  with 31 inverters takes about half the time. The conductances now come
  from the current's own equations and no longer from differences of seven
  currents. The currents are the same. The capacitances of `CAPMOD` 1 and 2
  (the default) come from the equations of the charges in the same way, which
  takes about another fifth off such a transient.
- Transients of circuits with BSIM transistors run faster again: a ring
  oscillator of 21 BSIM4 inverters takes less than a fifth of the time, one
  of BSIM3 inverters less than half. The results are the same.
  [Measurements](KNOWN_ISSUES.md#analyses)
- The program starts faster on macOS: a small circuit takes 0.02 s instead of
  0.13 s. The dynamic linker matched 50 000 symbols of the program against its
  libraries at each start.
- A slip in a number no longer fills the memory: a `.DC` or `.STEP` of more
  than 4 294 967 295 values is an error, and a transient lists no more periods
  of a `PULSE` than `ITL5` allows it steps.
- Messages give the line number of the file. The number was too low behind a
  continuation line, an `.IF` or a `.CONTROL` block, in a subcircuit body it
  was that of the `.SUBCKT` line, and in a `.CONTROL` block it was 0.
- A misspelt parameter on an `X` line and unused words on a `T` line are named
  in a warning. A word or a card in a subcircuit's body is named once, and not
  for every instance.
- The debug log no longer lists the intermediate values of BSIM4 at each
  evaluation.
- New guide [Device models in pictures](docs/DEVICE_MODELS.md): which model to
  choose, which parameter shapes which part of a curve, and the difference
  from ngspice-47 for each card shown.
- Seven new [examples](examples/README.md), each with an analytic solution, a
  figure and a test: an RLC step, a parameter step, the harmonics of a square
  wave, the noise of a filter, reflections on a line, an amplifier and a CMOS
  inverter.

## v0.0.1 — 2026-12-20

This is the first regular release. Follow the [build instructions](README.md#building) for Linux or macOS. APIs, netlist syntax and output formats may still change during 0.x development.

Changes since the v0.0.0 technical preview include the following.

- Level-1 NMOS and PMOS now include bulk–drain and bulk–source diode currents in DC and transient analysis and their conductances in AC and pole-zero analysis. This was verified locally on 2026-12-20.
- DC sweeps start each point from the previous solution, preserving hysteresis. Difficult operating points get a further Gmin stepping attempt by decades.
- Each subcircuit instance evaluates its own parameter defaults, `.PARAM` lines and `.MODEL` cards. An incomplete output file write produces exit code 2.
- A linear `.STEP` includes its endpoint, and `.FOUR` accepts a transient spanning exactly one period.

## v0.0.0 — First Technical Preview

This source preview is for trying small circuits, checking numerical results and
evaluating mixed-signal integration. APIs, accepted netlist syntax and output
formats may change. Check critical results against an analytic solution or an
independent simulator. Keep the netlist, build commit, options and model cards
with the results. Earlier development builds also report version `0.0.0`.

### Try the voltage divider

Follow the [build instructions](README.md#building) on Linux or macOS.
The first configuration downloads pinned dependencies. No prebuilt binaries
are included. From the source directory, run

```sh
build/kirimaspice --version
build/kirimaspice examples/test_simple_divider.sp
```

Two equal 1 kΩ resistors divide the 3.3 V supply in half. Look for
`V(n2) = 1.65 V`. The [examples](examples/README.md) include other circuits
with results you can check by hand.

### What you can evaluate

- Use the batch CLI for operating points, nested DC sweeps, transient and AC
  analysis, noise, transfer functions, sensitivity and low-order poles and zeros.
- Repeat analyses with `.TEMP` and `.STEP PARAM`. Use `.MEASURE` for scalar results.
  Depending on the analysis, the program writes SPICE3 raw, CSV, SSF or WAV.
- Drive a fixed-step transient session from C or C++ and commit or restore
  points. The [mixed-signal guide](docs/MIXED_SIGNAL.md) shows how to connect
  kirimasim and the ADC/DAC bridges. These bridges require a host.

### Changes since the development builds

- In `.control`, an `alter` between analyses changes subsequent requests.
  Earlier plots retain their original settings, including a source's DC
  default and AC phase. Results remain grouped by analysis type.
- Pole-zero analysis supports up to four storage terms. Level 3 MOSFETs use
  sheet resistance for unspecified diffusion resistances. Transient analysis
  integrates both JFET gate junction charges.
- BSIM4 adds source and drain junction currents, terminal charge models,
  thermal and flicker noise, and `MOBMOD=5`.

### Limits and verification

In the tagged release (`c2d4c3c`, 2026-12-18), only the first `.STEP` directive runs. The CLI skips `.MC`, `.DISTO`, `.PORT`,
`.WCASE` and `.OPTIMIZE` with warnings. Level 1 MOS bulk diode conduction and
Statz MESFET gate junction conduction remain open. BSIM4 `MOBMOD=3/4/6` falls
back to mode 0 with a warning. Confirm the parameters used by each model in
[Known issues](KNOWN_ISSUES.md).

The [test table](README.md#status) identifies the commit and tool versions
for each run. Run `ctest --test-dir build --output-on-failure` with ngspice
on `PATH` to include the live comparison. The checks cover specific circuits
and operating conditions. Windows remains untested.

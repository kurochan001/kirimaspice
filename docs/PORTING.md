# Moving a netlist from ngspice

[日本語](PORTING.ja.md) · [Project README](../README.md) · This English text is the main version; the Japanese version follows it, and where they differ, this text holds.

**Updated 2026-12-31** for [v0.0.6](../CHANGELOG.md). This guide is for running with
kirimaspice a netlist written for ngspice. It says what is the same, how
the commands map, and what to check in the netlist, in the order in which
it is usually met. Each difference was found by running kirimaspice and
ngspice-47, or ngspice-45.2 where an entry names it; the details and
measurements are in
[KNOWN_ISSUES](../KNOWN_ISSUES.md), and the syntax in the
[Reference Manual](REFERENCE_MANUAL.md).

## Contents

- [What is the same](#what-is-the-same)
- [Side by side](#side-by-side)
- [Run it](#run-it)
- [Check the netlist](#check-the-netlist)
- [Netlists written for LTspice](#netlists-written-for-ltspice)
- [Compare the results](#compare-the-results)

## What is the same

Where SPICE dialects differ, kirimaspice follows ngspice in seven rules,
each checked against ngspice-47
([NETLIST_CONVENTIONS](spec/NETLIST_CONVENTIONS.md)):

1. Scale factors are those of ngspice, in any case: `M` is milli, `MEG` is
   mega, `MIL` is 25.4×10⁻⁶ and `A` is atto.
2. Only sources written with `AC` are inputs of an AC analysis.
3. The current of `V`, `E`, `H` and voltage-form `B` sources is positive
   into the `+` terminal, so a supply that delivers current is negative.
4. In a nested `.DC`, the first source is the inner loop.
5. `gnd`, in any case, is ground.
6. The `adc_bridge` and `dac_bridge` models of `A` elements take
   ngspice's parameter names and defaults; they run only in a
   mixed-signal session.
7. `;`, and `$` or `//` after a blank, start a comment at the end of a line. A
   few forms without the blank differ
   ([the table of rule 7](spec/NETLIST_CONVENTIONS.md#7-end-of-line-comments)).

Model and subcircuit names are not case-sensitive, and a `.MODEL` may stand
after the diodes, bipolar transistors, MOSFETs, MESFETs and JFETs that use
it.
ngspice-47 loads the ASCII and binary raw files that kirimaspice writes
([Reference Manual](REFERENCE_MANUAL.md#output-formats)).

## Side by side

Three tables show at a glance what carries over. The ngspice columns are
from its manual (version 42, Table 2.1, sections 2.2 and 11.2); the
kirimaspice columns were checked by running v0.0.3 on 2026-12-26, and the row of `.CONTROL`
with commit `448c8ad` on 2026-12-27.
On 2026-12-31 at `94cf1ba8`, the [`N` divider](../examples/osdi_divider.sp) gave 1.65 V with OSDI enabled
and the [`.PSS` RC circuit](../examples/periodic_rc.sp) returned 101 points over one period.

**First letters.** Look for the rows in bold: the letter exists in both
programs and means another device.

| Letter | In ngspice | In kirimaspice |
| --- | --- | --- |
| `R C L K V I E F G H B D Q J S W T X` | As in SPICE | The same; `S` with three nodes and `NAME=value` parameters is an SCR |
| `M` | MOSFET | The same, but compare the `LEVEL` (below) |
| `Z` | MESFET | The same, `LEVEL=1` only |
| `O` | Lossy line, parameters on an `LTRA` card | The same, with `L` and `C` above 0; or parameters on its own line |
| `A` | Any XSPICE code model | `adc_bridge` and `dac_bridge` only, in a mixed-signal session |
| **`Y`** | **Single lossy line (TXL)** | **TRIAC** |
| `N` | Verilog-A or numerical device | Experimental [OSDI 0.5](notes/verilog-a-osdi-plan.md#run) in v0.0.6 for compiled Verilog-A models. Unavailable in v0.0.5. |
| `P`, `U` | Coupled lines, RC line or digital block | Parse error |

For `N`, build with `-DKIRIMASPICE_WITH_OSDI=ON`. Pass one trusted library to `--osdi` by absolute path.
The netlist cannot open the library. List all terminals in declaration order, then the exported module name and the overrides,
as in [`N1 high out k_resistor r=500 scale=2`](../examples/osdi_divider.sp).

**MOSFET levels.** `LEVEL=10` is accepted by both and is not the same device.

| `LEVEL` | In ngspice | In kirimaspice |
| --- | --- | --- |
| 1, 3 | MOS1, MOS3 | The same models, with the limits of [KNOWN_ISSUES](../KNOWN_ISSUES.md#device-models) |
| 2, 4, 5, 6, 9 | MOS2, BSIM1, BSIM2, MOS6, MOS9 | Error |
| 8, 49 | BSIM3 | BSIM3v3.3 for every `VERSION` |
| 14, 54 | BSIM4 | BSIM4 4.8.3 |
| **10** | **BSIMSOI 4** | **SiC MOSFET** |
| 55 to 58, 60, 68, 73 | SOI models, HiSIM2, HiSIM_HV | Error |
| 11, 12, 20, 21 | Not in the manual's table | GaN HEMT, FinFET, VDMOS, IGBT |
| A card of type `VDMOS` | Power MOSFET | [The same model](REFERENCE_MANUAL.md#power-mosfet-cards), with `THERMAL` |

**Dot commands.**

| Directive | In kirimaspice |
| --- | --- |
| `.OP .DC .AC .TRAN .TF .PZ .SENS .NOISE .DISTO .SP .FOUR .MEAS .PRINT .SAVE .PROBE` | Run, within the limits of the checklist below |
| `.MODEL .SUBCKT .PARAM .FUNC .INCLUDE .LIB .IF .GLOBAL .IC .NODESET .OPTIONS .TEMP` | Read as in ngspice, with the same checklist |
| `.CONTROL` | Analyses in the order of the commands, `alter`, `altermod`, `alterparam`, `reset`, `option`, `set`, `define`, `compose`, `save`, `let`, `print`, `display`, `meas`, `echo`, `wrdata`, `write`, `load`, `linearize`, `fft`, `psd`, `spec`, `fourier`, `setplot`, `setscale`, `destroy`, conditions, loops and `goto`; the others are named in a message ([below](#run-it)) |
| `.PSS` | Use the [known-period syntax](PERIODIC_ANALYSIS.md) for driven circuits only |
| `.PLOT .CSPARAM .WIDTH` | Ignored with a warning |
| `.STEP`, `.MC`, `.WCASE`, `.OPTIMIZE`, a list on `.TEMP` | Only here; ngspice uses a loop in `.control` |

## Run it

| With ngspice | With kirimaspice |
| --- | --- |
| `ngspice -b circuit.cir` | `build/kirimaspice circuit.cir` |
| `ngspice -b -r out.raw circuit.cir` | `build/kirimaspice circuit.cir --raw-out out.raw`, or `python3 tools/ngspice_shim.py -b -r out.raw circuit.cir` |
| analyses in `.control` | The same order, each with the `alter` settings at its command, then the lines of the netlist. After `run` the lines are not run again, and a command `tran`, `ac`, `dc`, `op` or `sp` without `run` takes the place of its lines. [Divider example](USER_MANUAL.md#choose-the-analyses) |
| `let`, `if`, `echo` with results, `print v(b)[3]` | [the same](REFERENCE_MANUAL.md#numbers-from-the-results-in-a-control-block) for single numbers and measures |
| `let p = v(a)*i(V1)`, `mean(p)`, `print db(v(b)/v(a))` | [the same](REFERENCE_MANUAL.md#waveforms-in-the-commands-of-a-control-block); `v(b)[2,4]`, `let p[1]=7` and `vector()` too, and a [range keeps its times](REFERENCE_MANUAL.md#ranges-points-and-rows-in-a-control-block) |
| `print b`, `v1#branch` | read as [`v(b)` and `i(v1)`](REFERENCE_MANUAL.md#numbers-from-the-results-in-a-control-block); in an expression, a parameter of the same name comes first, with a warning |
| `linearize`, `fft`, `psd`, `spec`, `fourier`, `set specwindow` | [the same](REFERENCE_MANUAL.md#spectra-in-a-control-block); uneven times ask for `linearize`, also with `spec`, whose phase has the sign of `fft`; without the function `fft()` |
| `onoise_total`, `transfer_function`, `pole(1)`, `r1` of `sens`, `S_2_1`, `meas sp` | [the same names](REFERENCE_MANUAL.md#results-of-noise-tf-pz-sens-sp-and-disto-in-a-control-block); without the noise parameters of `sp`; the totals of a noise are the exact integral |
| `setscale`, `settype`, `group_delay()` | [the same](REFERENCE_MANUAL.md#plots-and-text-files-in-a-control-block); `from=` and `to=` of `meas` go by the new scale |
| `load ref.raw` | [the same](REFERENCE_MANUAL.md#raw-files-as-a-reference-load), but not for a file that the same run writes |
| `wrs2p a.s2p` | [the same](REFERENCE_MANUAL.md#touchstone-sp), with the resistance of the ports in place of `Rbase` |
| `save v(out)` | the same for the [output files](REFERENCE_MANUAL.md#directives); the commands still read every signal |
| `let x = h[3]`, `(3,4)`, `50+20*i`, `j()`, `conj()` | [the same](REFERENCE_MANUAL.md#complex-numbers-in-the-commands); `if x > 0` with a complex `x` is an error, `echo $&x` writes both parts |
| `alterparam`, `reset` | [the same](REFERENCE_MANUAL.md#other-parameter-values-in-a-control-block), but random functions keep their nominal values: a Monte Carlo loop with `reset` becomes a [`.MC`](REFERENCE_MANUAL.md#directives) line |
| `option temp=125`, `set temp=125` | [the same](REFERENCE_MANUAL.md#other-options-in-a-control-block), for the options that kirimaspice has; without a list of the settings |
| `$x`, `$v[2]`, `define`, `continue`, `goto`, `compose`, `strcmp`, `set units=degrees` | [the same](REFERENCE_MANUAL.md#variables-and-functions-in-a-control-block); a number of `set` keeps all its digits |
| `sgauss()`, `sunif()`, `rnd()`, `setseed` | [the same distributions](REFERENCE_MANUAL.md#variables-and-functions-in-a-control-block), other numbers |
| `altermod nm vto=0.6 kp=200u` | [the same](REFERENCE_MANUAL.md#other-parameter-values-in-a-control-block), and every value of the line counts |
| `setplot new`, `destroy`, `unlet`, `display`, `print line`, `echo x > file` | [the same](REFERENCE_MANUAL.md#plots-and-text-files-in-a-control-block); files lie where those of `wrdata` may; `unlet` takes variables only |
| `shell`, backquotes | not there, on purpose: they run programs |
| `wrdata` | read, [in the same form](REFERENCE_MANUAL.md#table-files-wrdata), but only for files in the folder where the program was started, or below it |
| `write` | [the same](REFERENCE_MANUAL.md#raw-files-of-a-control-block-write), for files in the same places; signals with other points than the first are refused, not filled with zeros |
| `plot` (`print` prints its signals in the `.PRINT` table of the analysis before it, and `meas` is read as `.MEASURE`) | the raw file, read with the [Python tools](USER_MANUAL.md#use-the-python-tools); the AC result is always in `<base>_ac.csv` |

By default kirimaspice runs in batch mode. On Linux and macOS a host can use
[`--control=stdio`](RUN_CONTROL.md) to pause a transient, change settings and resume it.
`tools/ngspice_shim.py` always runs in batch mode.

In batch mode the program prints the operating point, a summary
of a DC sweep, the tables of `.PRINT DC`, `.PRINT TRAN` and `.PRINT AC`
after their analyses, the results of `.TF`, `.PZ`, `.SENS`, `.NOISE` and
`.FOUR`, and the measures of `.MEASURE`; an AC
analysis without `.PRINT AC` prints nothing;
the values of a sweep are in the raw file. What each analysis prints and
writes is in the [Reference Manual](REFERENCE_MANUAL.md#how-the-program-chooses-analyses).

## Check the netlist

### Analyses and directives

- [ ] **Analyses as dot directives.** The program runs `.OP`, `.DC`,
  `.TF`, `.PZ`, `.SENS`, `.TRAN`, `.AC`, `.SP`, `.DISTO` and `.NOISE`, and `.FOUR` after a
  transient, and the `op`, `dc`, `tran`, `ac`, `tf`, `pz`, `sens`, `noise`, `disto` and `sp` commands of a `.control`
  block: these in the order of the block, and the lines in an order of its own.
- [ ] **S-parameters from the file.** `.SP` and the ports of voltage sources
  (`portnum`, `z0`) are those of ngspice-47. The results go to a Touchstone
  file, `circuit.s2p`, without `wrs2p`; the vectors `S_1_1` and the noise
  parameters of a `donoise` of 1 do not exist here.
- [ ] **Random values only in `.MC`.** `gauss`, `agauss`, `unif`, `aunif` and
  `limit` give their nominal value in an ordinary run, where ngspice draws a
  number each time it reads the netlist. In place of a loop with `reset`, write
  [`.MC`](FAQ.md#how-do-i-run-a-monte-carlo-analysis), or a loop with
  [`sgauss()` or `sunif()`](REFERENCE_MANUAL.md#plots-and-text-files-in-a-control-block) and `alter`.
- [ ] **`.MEASURE TRAN`, `DC` and `AC`, in the forms the program reads.**
  `TRIG`/`TARG`, `FIND ... AT`, `FIND ... WHEN`, `WHEN`, `MAX`, `MIN`,
  `MAX_AT`, `MIN_AT`, `PP`, `AVG`, `RMS`, `INTEG` and `PARAM` are printed as ngspice-45.2
  prints them. A `PARAM` may also name measures of other analyses, and `VAL=`, `AT=` and
  `WHEN v(out)='vmax/2'` those that stand before it. ngspice-47 stops at a `PARAM` over several analyses.
  `WHEN <signal>=<signal>` is where the two cross; in AC its right side
  takes `vdb(...)` and the other parts, which ngspice-45.2 does not read.
  `DERIV` is named in a
  warning and not evaluated. A DC sweep that falls is measured on its
  points in their order, as in ngspice-45.2, except that `TD` counts
  there. A nested sweep is measured once for each value of its outer
  source, where ngspice-45.2 measures the points of all its sweeps as one
  row.
  The values come from
  kirimaspice's own time points, a fixed `tstep`: an RC delay of
  0.693147 ms (1 kΩ and 1 µF) measured 0.693202 ms with a step of
  10 µs. Over an interval that ends on a time point, ngspice-45.2's
  `MAX` and `MIN` leave that point out and its `AVG` differs; kirimaspice gives the values of the
  waveform. A crossing exactly on `TD`, `FROM` or `TO` counts here and
  did not in ngspice-45.2
  ([KNOWN_ISSUES](../KNOWN_ISSUES.md#netlist-input)).
- [ ] **`.SENS` prints its table.** ngspice-45.2 prints nothing for
  `.SENS` in batch mode and writes a vector for each parameter to the raw
  file; kirimaspice prints, for each output, a table of the parameters
  with their values and sensitivities, and writes no file. It has rows for
  fewer parameters than ngspice and takes several outputs on the line. The
  AC form prints the complex derivatives at each frequency
  ([KNOWN_ISSUES](../KNOWN_ISSUES.md#netlist-input)).
- [ ] **`.DC` with the values of one or two sweeps only.** A `.DC` line
  with values after the second sweep is an error, where ngspice-47 ignores
  them. A line with fewer than four values is skipped with a warning, where
  ngspice-47 stops with an error; an incomplete second sweep is an error
  in both. `DEC`, `OCT`, `LIST` and `PARAM` of PSpice's `.DC` are
  [read here](REFERENCE_MANUAL.md#sweeps-of-dc), and errors in ngspice-47.
- [ ] **Directives that do nothing here:**

  | Status | Directives |
  | --- | --- |
  | run | `.OP`, `.DC`, `.TF`, `.PZ`, `.SENS`, `.TRAN`, `.AC`, `.SP`, `.NOISE`, `.DISTO`, `.FOUR`, `.MEASURE TRAN`, `DC` and `AC`, `.PRINT DC`, `.PRINT TRAN`, `.PRINT AC`, `.PRINT DISTO`, `.SAVE`, `.STEP` (the first `.STEP` line only), `.MC`, `.WCASE`, `.OPTIMIZE` |
  | ignored | `.MEASURE` in other forms than those above, `.TITLE`, `.END` (lines after it are read) |

  Everything in the second row, except `.END`, is named in a warning.
  The two-port form `.pz 1 0 3 0 cur pol` and the named-source form
  `.pz out 0 Vin pol` both run, for every device but the transmission lines.

- [ ] **`.DISTO`.** The line, `DISTOF1` and `DISTOF2` are those of ngspice.
  `.PRINT DISTO v(out)` prints every product, and the ratios to the fundamental,
  which ngspice leaves to a separate `.AC`. Two cases are an error here and not
  in ngspice-47: no source with `DISTOF1` (it gives 0) and an F2OVERF1 outside
  0 to 1 (it gives values). **The values are the same for some devices only**
  (runs of 2026-12-25):

  | Devices | Difference of ngspice-47's `.disto` |
  | --- | --- |
  | diode, NPN, JFET, level 1 MOSFET at 2f1 and 3f1 | within 3 × 10<sup>−5</sup> |
  | PNP with capacitances | up to 10 % |
  | level 3 MOSFET | 6 to 9 % |
  | Statz MESFET | 11 to 24 % |
  | BSIM4, `B` | gives 0 |

  In the last four rows the harmonics of transients with small signals, in both
  programs, agree with kirimaspice's `.DISTO`; of the MESFET and of `ddt()` in a
  `B` source only kirimaspice's transient was compared.

- [ ] **`.TEMP`.** One value is `.OPTIONS TEMP`, as in ngspice. A list of
  values, which ngspice-47 does not take (it warns and runs at 27 °C), runs
  every analysis at each value, names the WAV, AC CSV and Touchstone files after
  the temperature, and appends the plots for each temperature to the raw file. Noise adds two plots per temperature.
- [ ] **A netlist without analyses.** ngspice does nothing; kirimaspice
  computes the operating point as for `.OP`, prints the voltages and
  currents and writes the output files.

### Names and numbers

- [ ] **`4k7` is 4700.** ngspice-47 reads 4000, and 4700 only for resistors and
  capacitors in its LT mode; here the [scale factor may stand for the decimal
  point](REFERENCE_MANUAL.md#numbers) in every number, as LTspice's help has it.
- [ ] **Nothing else after a number.** ngspice-47 reads `1.2k3` as 1.2k
  and `1.5.3k` as 1.5; here they are errors.
- [ ] **Check the spacing of end comments.** For comments, change `$load`
  to `$ load` and `1k//load` to `1k //load`. Keep variables in `.control`
  and paths such as `inc//r.inc` intact. [Examples](FAQ.md#how-do-i-write-a-comment-at-the-end-of-a-line)
- [ ] **Options without a value.** Flags that only choose what is printed,
  `NOACCT` or `NOPAGE`, and `KLU` have no effect here. Those that change the
  computation, `AUTOSTOP` or `INTERP`, are named in a warning and ignored.
  [Which are which](REFERENCE_MANUAL.md#flags-of-other-simulators)

### Sources

- [ ] **Nothing after a waveform but `DC` or `AC`.** `PULSE`, `SIN`,
  `EXP`, `PWL`, `SFFM`, `AM`, `TRNOISE` and `TRRANDOM` work on voltage and current sources, with the
  defaults of the arguments left out, as in ngspice-47; anything after
  the waveform other than `DC` or `AC`, or the `R=` and `TD=` of a `PWL`, is an
  error. `EXTERNAL` is not there.
- [ ] **`TRNOISE` and `TRRANDOM` draw other numbers than ngspice.** The
  arguments and the statistics are those of ngspice-47, but the waveforms are the
  same in every run until `.OPTIONS SEED=<n>` changes them. The 1/f noise has the
  deviation `NAMP` before its filter throughout; in an ngspice-47 built with
  FFTW it is about 0.85 `NAMP` in the first half of the transient and
  1.7 `NAMP` in the second (measured 2026-12-25)
  ([Reference Manual](REFERENCE_MANUAL.md#noise-and-random-levels-in-a-transient)).
- [ ] **A `PULSE` with `TR` or `TF` of 0 is an ideal step.** The corner
  takes the level before it and the step after it the new level, which
  gives the analytic step response; ngspice-47 ramps a zero `TR` or `TF`
  over `TSTEP`, so its result depends on `TSTEP` (0.6131 V with a `TSTEP`
  of 100 µs, where the ideal step gives 0.6321 V, for
  `PULSE(0 1 0 0 0 1m 2m)` into 1 kΩ and 1 µF at 1 ms). Give the rise
  you mean when the two must agree.
- [ ] **`I(...)` in a `B` expression names an element of the top level,
  or of the same subcircuit as the `B` source.** `I(R1)` is read as in
  ngspice; an element inside a subcircuit instance cannot be named from
  outside it ([KNOWN_ISSUES](../KNOWN_ISSUES.md#netlist-input)).
- [ ] **Currents as outputs need no sense source.** `.print`, `.meas`, `.save` and the
  other lines with outputs read `i(R1)`, `id(M1)`, `i(X1.Q2:b)` and ngspice's `@m1[id]`
  ([Output signals](REFERENCE_MANUAL.md#output-signals)). Of the other `@<element>[...]` they
  read the [operating values](REFERENCE_MANUAL.md#operating-values-of-transistors-and-diodes) of
  transistors and diodes, such as `gm` and `vth`, without a `.save`, but no parameters such as
  `@m1[w]` and no `@m1[p]`; write the power as `par('v(d,s)*id(M1)')`. In a transient the current
  of a MOSFET's terminal includes that which charges the gate; the `@m1[id]` of ngspice-47 leaves it
  out (level 1 with `CGDO`, run 2026-12-25).

### Subcircuits and parameters

- [ ] **Parameters of a subcircuit.** Write defaults as `NAME=value` after
  the pins, after the keyword `PARAMS:` or without it. As in ngspice, a subcircuit body
  sees the global `.PARAM` values, a `.PARAM` inside a `.SUBCKT` is
  local to it, and defaults, `.PARAM` lines and `.MODEL` cards of the body
  may use the parameters of the instance. A parameter on the `X` line that
  the subcircuit does not declare is seen in its body, where ngspice-42
  keeps the global value of that name (run 2026-12-18).
- [ ] **`.FUNC` with more than 20 arguments** is an error. Otherwise a function
  is called as in ngspice-47, in every expression in braces and in the
  expressions of elements, where its body may read voltages and currents.
- [ ] **Global parameters in `.IF`.** The last global definition of a name
  supplies its value, even if that definition is inside a branch or below the
  condition. An undefined name in a condition that is evaluated is an error.
  In a subcircuit each instance decides with its own parameters.

### Models

- [ ] **The parameters the models read.** Every model names in a warning what
  it does not use of its card and of its element line
  ([Reference Manual](REFERENCE_MANUAL.md#models)). The diode reads all of
  ngspice's `LEVEL=1` but the limits such as
  `BV_MAX`. **`TBV1` means here what it means in PSpice,** a rising `BV`; ngspice-47
  takes it for its `TCV`, a falling one
  ([Diodes in ngspice and PSpice](REFERENCE_MANUAL.md#diodes-in-ngspice-and-pspice)).
  The bipolar transistor reads all of ngspice's `LEVEL=1`. **A `PNP` card of
  PSpice needs `SUBS=1` here,** as in ngspice
  ([Bipolar transistors in ngspice and PSpice](REFERENCE_MANUAL.md#bipolar-transistors-in-ngspice-and-pspice)).
  Of a `VDMOS` card the limits are not used. **A card written for LTspice that
  leaves out `VTO`, `KP` or a capacitance needs it here,** since the defaults are those of ngspice
  ([Power MOSFETs in ngspice and LTspice](REFERENCE_MANUAL.md#power-mosfets-in-ngspice-and-ltspice)).
- [ ] **The `LEVEL` of each MOSFET card.** The levels here are 1, 3,
  8/49 (BSIM3), 10 (SiC), 11 (GaN HEMT), 12 (FinFET), 14/54
  (BSIM4), 20 (VDMOS) and 21 (IGBT)
  ([Reference Manual](REFERENCE_MANUAL.md#models)). Check that each card
  of the netlist means the same device by its number: `LEVEL=10` does not
  ([side by side](#side-by-side)). Any other `LEVEL` is an error, as in
  ngspice, and so is `LEVEL=9`, ngspice's MOS9
  ([KNOWN_ISSUES](../KNOWN_ISSUES.md#device-models)). How closely the
  currents agree is in a table of
  [Device models in pictures](DEVICE_MODELS.md#compared-with-ngspice-47).
- [ ] **Element letters and model types.** The elements are
  `A B C D E F G H I J K L M O Q R S T V W X Y Z`; any other letter, such
  as ngspice's `U`, `P` or `N`, is an error. `Y` is a TRIAC and an `S` with three
  nodes an SCR, with their parameters on the element line, and `O` takes
  an `LTRA` card, or `R`, `L`, `C`, `G` and `TD` on its line. `.MODEL` takes the types `R`, `C`, `L`, `D`, `NPN`, `PNP`,
  `NMOS`, `PMOS`, `NJF`, `PJF`, `NMF`, `PMF`, `SW`, `CSW`, `LTRA`, `ADC_BRIDGE` and
  `DAC_BRIDGE`; a card of another type, such as ngspice's `URC`, is an
  error, and the lines that name such a card must be rewritten. An `A` element is an `adc_bridge` or a
  `dac_bridge` for a [mixed-signal session](MIXED_SIGNAL.md); run alone,
  the program stops with an input error that names it
  ([Reference Manual](REFERENCE_MANUAL.md#elements)).
- [ ] **Areas, multipliers and the cards of `R`, `C` and `L`.** `M`, `AREA`,
  `TEMP` and `DTEMP` mean the same, also `M` of an `X` line. A width that
  neither the line nor the card gives, and `SHORT` and `NARROW` of a resistor
  differ ([KNOWN_ISSUES](../KNOWN_ISSUES.md#netlist-input)).
- [ ] **Expressions.** The forms of `B`, `E`, `G`, `R`, `C` and `L` with an
  expression, `TABLE`, `pwl`, `ddt`, `TEMPER` and the operators are read as in
  ngspice ([Reference Manual](REFERENCE_MANUAL.md#elements-given-by-an-expression)).
  Look for a power of a negative number, for `M` on a voltage, and for the forms
  that are not read, such as the gates `AND` and `OR` of `E`
  ([KNOWN_ISSUES](../KNOWN_ISSUES.md#netlist-input)).
- [ ] **`J` elements.** A JFET card's `RD`, `RS`, doping tail `B`, noise and
  temperature coefficients are read as in ngspice's level 1, and a card with
  `LEVEL=2` as its [other JFET model](REFERENCE_MANUAL.md#jfet-cards-of-level-2). `OFF` and `IC=` on the line are named in a warning and
  not used.

### Model libraries of open process design kits

The files of these kits for ngspice are read unchanged
([rules](spec/MODEL_LIBRARIES.md), [differences](../KNOWN_ISSUES.md#netlist-input)):

```text
.lib "sky130A/libs.tech/ngspice/sky130.lib.spice" tt
X1 d g 0 0 sky130_fd_pr__nfet_01v8 w=1 l=0.15
```

Both programs ran one circuit for each device below, in the typical corner at 27 °C, on 2027-01-02:

| Kit | Device | kirimaspice | ngspice-47 |
| --- | --- | --- | --- |
| SKY130, open_pdks build of 2026-11-12 | `nfet_01v8`, drain current at 1.2 V and 1.8 V | 184.628 µA | 184.628 µA |
| | inverter of `nfet_01v8` and `pfet_01v8`, delay | 36.00 ps | 35.95 ps |
| | `pnp_05v5_W3p40L3p40`, voltage at 10 µA | 740.293 mV | 740.293 mV |
| | `res_high_po_0p35`, divider with 10 kΩ at 1 V | 687.787 mV | 687.787 mV |
| GF180MCU, without variation | `nmos_3p3`, drain current at 2 V and 3.3 V | 240.040 µA | 240.014 µA |
| | `nplus_u`, divider with 10 kΩ at 1 V | 945.123 mV | 945.123 mV |
| IHP SG13G2 | `cap_cmim`, magnitude behind 1 kΩ at 1 GHz | 0.905415 | 0.905415 |
| | `schottky_nbl1`, voltage at 100 µA | 505.000 mV | 505.007 mV |

- [ ] **Sizes on the limit of two cards.** In the SKY130 models of `libs.tech/combined`, W = 1, 3, 5 and 7 µm
  are such limits. The two programs [take different cards](REFERENCE_MANUAL.md#binning-of-bsim3-and-bsim4-cards) there,
  and the drain current of `nfet_01v8` in the corners `ss` and `ff` differed by up to 1.1 % at the sizes tried. Off the limits it was the same.
- [ ] **Variation.** ngspice-47 draws the random numbers of `agauss` in every run, kirimaspice only in `.MC`.
  For GF180MCU set `sw_stat_global` and `sw_stat_mismatch` to 0 before you compare.
- [ ] **The poly resistors of GF180MCU** are almost short circuits in ngspice-47
  ([why](../KNOWN_ISSUES.md#netlist-input)).
- [ ] **Cards for BSIM4 4.5** are computed with version 4.8.3, and a warning says so.
- [ ] **IHP SG13G2.** The MOSFETs (PSP103) and the resistors (`r3_cmc`) are
  compact models for OSDI; whether they run here is not confirmed. The bipolar transistor
  `npn13G2` is a VBIC model, which is not implemented.
- [ ] **Most devices and corners** of these kits are not confirmed. Compare one device of each
  kind that the circuit uses with ngspice first.

### Transient

- [ ] **The time step.** The program steps by `tstep` (or `tmax` when it
  is shorter), fixed, and onto the corners of the sources, unless
  `.OPTIONS ADAPTIVE_STEP=1` asks for steps chosen from the truncation
  error. ngspice chooses its steps, so give kirimaspice a `tstep` small
  enough for the fastest change of the circuit, or `ADAPTIVE_STEP=1` with
  a `tmax` ([comparison](TRANSIENT_ANALYSIS.md#fixed-or-adaptive-steps)).
- [ ] **The first step.** With the trapezoidal rule, the first step is a
  backward Euler step.
- [ ] **Options of the time step.** `TRTOL`, `CHGTOL`, the `LTE_*`
  options and `ERROR_EST` act only with `ADAPTIVE_STEP=1`. The node voltages
  are judged beside the charges, by the same rule; ngspice judges the charges
  only. A named method now
  takes effect there too. Without one, or with `METHOD=auto`, the steps use
  BDF2 after the start. Only this automatic order uses `MAXORD`, which is 2
  by default, as in ngspice.

## Netlists written for LTspice

The rules of this guide hold for these netlists too. LTspice was not run: what is said
of it here is from a [copy of its help](https://ltwiki.org/LTspiceHelp/LTspiceHelp/C_Capacitor.htm)
(read 2026-12-25).

| In the netlist | Here |
| --- | --- |
| `10µ` | read as `10u` |
| `Rser`, `Lser`, `Rpar`, `Cpar`, `RLshunt` on `C`, `L` and `V` | the [same circuits](REFERENCE_MANUAL.md#series-and-parallel-elements-on-one-line), but without the 1 mΩ that LTspice adds to an inductor that has no `Rser` |
| `mfg`, `pn`, `type`, `V`, `Irms`, `Ipk`, `tol`, `pwr` on `R`, `C` and `L` | read over |
| `mfg=OnSemi`, `type=silicon`, and the ratings `Vpk`, `Ipk`, `Iave`, `Irms`, `diss` of a `D`, `Vceo`, `Icrating` of an `NPN` or `PNP`, `Vds`, `Ron`, `Qg` of a `VDMOS`, on a `.model` | read over |
| `.tran 5m`, `.tran 0 5m` | `TSTEP` is a thousandth of `TSTOP`, and the steps are of this size. For a switching circuit give `TSTEP` and `TMAX`, or `.options adaptive_step=1` |
| `startup` and other words behind the times of `.tran` | not used, with a warning: the sources have their values from the start |
| `.meas` without an analysis | the measure of the netlist's `.TRAN`, `.AC` or `.DC`, if it has only one kind of them |
| `.meas p avg V(a)*I(R1)`, `.meas y param x*2` | read, as `par('...')` and `param='...'` |
| `SINE(...)` with `Ncycles`, `PULSE(...)` with a number of pulses | [read](REFERENCE_MANUAL.md#sources) |
| `mag(V(out))`, `dB(V(out))`, `ph(V(out))` in AC measures | read as `vm(out)`, `vdb(out)`, `vp(out)`; the phase is in radians as in ngspice |
| `PWL file=load.txt` | [read](REFERENCE_MANUAL.md#points-from-a-file); relative times (`+1u`) are an error there. In `PWL(0 0 +1u 1)` they count from 0 as in ngspice, with a warning |
| `.lib` with the path of LTspice's own library | an error: copy the cards that the netlist uses |
| `D` cards with `Ron`, `Roff`, `Vfwd` | [diodes of straight lines](REFERENCE_MANUAL.md#diodes-of-straight-lines) |
| `VDMOS` cards | read, with [other defaults](REFERENCE_MANUAL.md#power-mosfets-in-ngspice-and-ltspice) |
| `idt()`, `sdt()`, `idtmod()`, `delay()`, `absdelay()` in `B` | [read](REFERENCE_MANUAL.md#integrals-and-delays); the values of an operating point are not confirmed to be the same |
| `A` elements (gates, flip-flops), `uplim()`, `dnlim()` in `B` | not there: an error |

## Compare the results

A comparison checks the conditions of that run. Use the following order
to distinguish input differences from a numerical or model discrepancy.

```mermaid
flowchart TD
    N["Check directives, names, units and model parameters"]
    N --> O["Check the operating point first"]
    O --> S["Run the requested DC, AC or transient analysis"]
    S --> C["Compare saved values and any analytic solution"]
    C --> Q{"Unexplained difference?"}
    Q -->|yes| M["Minimize the circuit and inspect known limits"]
    M --> R["Report the discrepancy with evidence and versions"]
    Q -->|no| V["Record the versions and verified conditions"]
```

Run the same netlist with both, and record the ngspice version
(`ngspice -v`). Compare node voltages from the raw files rather than
printed values, which are rounded differently. Where an analytic solution
exists, compare both with it: the [examples](../examples/README.md) show
how close kirimaspice is for a few circuits. When the two simulators
disagree, report it with the netlist, both results and the versions
([CONTRIBUTING](../CONTRIBUTING.md)). Commercial simulators are not used for
such comparisons ([FAQ](FAQ.md#do-you-check-against-commercial-simulators)).

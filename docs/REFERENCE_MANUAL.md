# kirimaspice Reference Manual

[日本語](REFERENCE_MANUAL.ja.md) · This English text is the main version; the Japanese version follows it, and where they differ, this text holds.

This is a reference to the command line, the netlist language and the
output files of the program `kirimaspice`. It was written on
**2026-11-14** from the source at commit `91af284`, reviewed again on
**2026-11-15** at commit `db0fef6`, and updated with the program since. On
**2026-11-21** the whole manual was reviewed again against the code and
the build of commit `2826a81` (macOS 27.2, arm64, GCC 16.2.0, `kirimaspice
0.0.0`); the entries corrected then were checked by running that build.
The entries that the fixes up to commit `9bc2043` changed were updated
on the same day. On **2026-12-06** the whole manual was reviewed again
against the code and the build of commit `60c52d5` (macOS 27.2.1, arm64,
GCC 16.2.0, `kirimaspice 0.0.0`); the entries corrected then were checked
by running that build, and by running ngspice-47 where they name it.
Where an entry was read in the code but not run, it says so. For a guided first run, use
the [User Manual](USER_MANUAL.md); for what is wrong or missing, see
[KNOWN_ISSUES.md](../KNOWN_ISSUES.md).

On 2026-12-31, all ten complete netlists in this manual ran successfully at `94cf1ba8`.
See the [v0.0.6 release notes](../CHANGELOG.md) for differences from v0.0.5.

## Contents

- [Command line](#command-line)
- [Environment variables](#environment-variables)
- [Exit codes](#exit-codes)
- [Netlist syntax](#netlist-syntax)
- [Elements](#elements)
- [Models](#models)
- [Directives](#directives)
- [Options](#options)
- [Output formats](#output-formats)
- [Build options](#build-options)
- [C interface](#c-interface)
- [Source files](#source-files)

## Command line

```text
kirimaspice [options] <netlist>
kirimaspice inspect --format=json [--stdin] [--log-level <level>] <netlist>
kirimaspice --version | --help | -h
```

`inspect` writes the circuit of the netlist as JSON to standard output and solves nothing:
[The circuit of a netlist as JSON](INSPECT.md).
With `--stdin` the path is still required to resolve relative includes. For `inspect` the default log level is `warning`.
The rest of this section is about a run.

Options may come before or after the netlist, and there is one netlist.
An option that takes a value accepts both `--opt value` and
`--opt=value` (`-o` only `-o value`). An option the program does not
know, an option without its value and a second netlist are errors: the program says which and exits with
code 2.
The output options write files only for some runs; the table under
[How the program chooses analyses](#how-the-program-chooses-analyses)
says which.

| Option | Effect |
| --- | --- |
| `-h`, `--help` | print the usage and exit with 0 |
| `--version` | print `kirimaspice <version>`, with the [commit that was built](DEVELOPMENT.md#versions-and-releases) in parentheses where it is known, and exit with 0 |
| `-o <path>` | Set the base name of CSV and Touchstone files. The last extension is removed. No waveform is written to the path itself. |
| `--raw-out <file>` | write operating point, DC sweep, AC, transient, periodic steady-state and noise results as SPICE3 ASCII raw. Noise produces two plots, spectral densities and integrated noise |
| `--osdi <absolute-path>` | Open one trusted native [OSDI 0.5 library](notes/verilog-a-osdi-plan.md#run) for `N` elements. Opening it can execute code. Batch only, incompatible with `--control`. |
| `--hdf5-out <file>` | [Optional build](notes/hdf5-output.md). Save operating points, DC sweeps, transients and noise in a new file. Unavailable with `--control`. |
| `--raw-binary-out <file>` | the same as a binary SPICE3 raw file |
| `--wav-out <file>` | write the transient result as a WAV file |
| `--wav-sample-rate <Hz>` | WAV sample rate (default 44100) |
| `--wav-bits <n>` | WAV sample size: 8, 16, 24 or 32 (default 16) |
| `--log-level <level>` | the lowest level of the messages on standard error: `error`, `warning`, `info` (default) or `debug`; another value is an error |
| `--control stdio` | read JSON requests from stdin and write [replies and events](RUN_CONTROL.md) to stdout on Linux and macOS. Any value other than `stdio` is an error |
| `--set <name>=<value>` | a value in place of the netlist's, [below](#other-values-than-in-the-netlist). May stand several times |
| `--probe <signal>` | another signal in the output files, [below](#further-signals-in-the-output-files). May stand several times |
| `--result <file>` | write a [JSON summary](RUN_RESULT.md) of the exit code, input files, measures and messages. A final Newton failure can include [node names](RUN_RESULT.md#nodes-that-did-not-settle) |

To pause on a failed transient step in v0.0.6, use `hello` to check for
[`retryStep/1`](RUN_CONTROL.md#retrying-a-transient-step-that-did-not-converge) and enable it before the first `run` or `step`.
There is no separate command-line switch for retries.

The linear solver is KLU, the only one the program and the library have.

### Other values than in the netlist

`--set` gives a value for one run without a change of the file. The run is the one of a netlist with that value in its lines:

```sh
kirimaspice --set METHOD=gear2 --set TSTOP=2m --set X1.R1=4.7k deck.cir
```

| Name | Value |
| --- | --- |
| `METHOD`, `ERROR_EST`, `ADAPTIVE_STEP`, `MAXORD`, `TRTOL`, `CHGTOL`, `LTE_RELTOL`, `LTE_ABSTOL`, `RELTOL`, `ABSTOL`, `VNTOL`, `ITL4`, `ITL5` | as on a [`.OPTIONS`](#options) line behind those of the netlist |
| `TSTEP`, `TSTOP`, `TMAX` | in place of the time in every `.TRAN` line and `tran` command. What follows from it changes too, such as a `TMAX` that is not given, or the times that a `PULSE` source leaves out |
| any other name | the value of the source or resistor with that name, `X1.R1` in a subcircuit. A resistor keeps its `TC1` and `TC2` |

- Case does not matter in the names, and numbers have the [suffixes](#numbers) of a netlist.
- Every analysis has the values, also those of `.STEP`, `.TEMP`, `.MC`, `.WCASE`, `.OPTIMIZE` and `.CONTROL`. What such a line or command
  itself sets, such as `alter` or `option`, comes later and counts.
- A name that is given twice, a value that the setting cannot have, an element that the circuit does not have and a source with a waveform are
  errors with exit code 2. A time without a transient analysis gives a warning.
- These are the settings and elements that [another program can change during a run](RUN_CONTROL.md#settings-during-a-run).

### Further signals in the output files

`--probe` records another signal for one run without a change of the file. The run is the one of a netlist with a
[`.PROBE`](#directives) line for it at its end:

```sh
kirimaspice --raw-binary-out deck.raw --probe 'i(R1)' --probe 'i(X1.M1:d)' --probe '@m1[gm]' deck.cir
```

- A signal is a current into a terminal or an operating value, as under [output signals](#output-signals), or the voltage of a node,
  `v(b)`, which counts where a `.SAVE` line leaves it out. `ALLI` stands for the currents of all elements of the top level.
- Put quotes around it: a shell reads the brackets in its own way.
- What the circuit does not have is named in a warning and left out. A word that is no signal at all is an error with exit code 2.
- A current is one more unknown of the circuit. The other results stay the same within the tolerances of the solver.

## Environment variables

| Variable | Effect |
| --- | --- |
| `KIRIMASPICE_DEBUG_DUMP` | for development: when set, to any value, writes the MNA system of the second Newton iteration of each DC solve to `debug_coo.txt`, `debug_csc.txt`, `debug_b.txt` and `debug_x.txt` in the current directory, each solve overwriting the last |

## Exit codes

| Code | Meaning |
| --- | --- |
| 0 | analyses completed, a controlled run stopped cleanly (e.g. `finish` or end of input), `inspect` succeeded, or the program printed help or its version |
| 1 | an analysis failed, including the default operating point or a `.FOUR` signal after a transient |
| 2 | an error of the command line or the input: no netlist, a second netlist, an unknown option or one without its value, a rejected option value such as a non-numeric `--wav-sample-rate` or an unknown `--log-level`, a file that cannot be read, a parse error, an error in building the circuit (also an `A` element, which needs a mixed-signal session), an output file or a redirected standard output that cannot be written, also in part (a full disk) |
| 3 | an internal error: an exception while an analysis runs, or one not derived from `std::exception` |
| other | the program was stopped by a signal |

The codes are those of kirimasim, the sister simulator (its
`docs/spec/CLI.md` section 5), so that a script driving both reads them
alike.

## Netlist syntax

### Lines

- Lines may end with LF or with CR LF; the CR of a CR LF is removed as
  each file is read.
- The netlist is read in this order: `.INCLUDE` files and `.LIB` sections
  are inserted, `+` continuation lines are joined to the line
  before them and empty lines are dropped, `.IF` blocks outside subcircuits are resolved, and
  `.CONTROL` blocks are taken out. The lines that remain are read one by
  one; a line that the grammar cannot read (one with a CR inside it) is a
  parse error.

  ```mermaid
  flowchart LR
    F[netlist file] --> I[".INCLUDE / .INC / .LIB: insert files and sections"]
    I --> C["join + lines, drop empty lines after the first"]
    C --> IF[".IF / .ELIF / .ELSE: keep one branch"]
    IF --> CT[".CONTROL: take out"]
    CT --> T[first line: title]
    T --> R["the other lines, one by one"]
    R --> D["elements whose model or subcircuit comes later: read again at the end"]
  ```

- A file of `.INCLUDE` or `.LIB` is found relative to the directory of the file
  that names it. If it is not there, the directories of the files around that one
  are tried, from the inside out to the netlist's. ngspice-47 begins with the working
  directory and the netlist's (run 2027-01-02). `.LIB <file>`
  without a section inserts the whole file. Each of the two may stand in a
  file or a section that the other inserts, up to 10 levels deep. A file or a
  section that inserts itself is an error.
- The first line is the title, also when it is empty, as in ngspice-47.
- Keep the main title intact. In included files and libraries, comments
  apply from the first line. A line whose first non-blank character is `*`
  is a comment.
- `;` starts a comment even inside braces or quotes. Outside braces and
  single or double quotes, `$` and `//` can start a line or follow whitespace
  (including a tab). A `$` must precede whitespace or the end of the line.
  Any character may follow `//`. This preserves `.control` variables `$name`
  and `$&name` and paths such as `inc//r.inc`.
- Comments end at the physical line break. A line starting with `+`
  continues the preceding statement across blank lines and comment lines.
- A line that starts with `.` is a directive; any other line is an element,
  identified by its first letter in either case.
- Lines after `.END` are read like any other, as ngspice-47 reads them,
  and so is an `.END` in an included file (run on 2026-11-21). A directive the parser does
  not read is ignored and named in one warning (`unknown directive`, or
  `is not supported` for `.TITLE`), and the
  program names once each directive it reads but does not run
  (`is read, but this program does not run it`). An element of a letter not in the table
  below (such as `U`) is a parse error, `Unknown element letter`, also in
  a subcircuit body.
- A message names a line as an editor shows it, also in a subcircuit body and
  behind continuation lines, `.IF`, `.CONTROL`, `.INCLUDE` and `.LIB`: `line 5` of
  the netlist, or `line 2 of models/diodes.lib` for a line of an included
  file. The path starts at the working directory if the file is below it; otherwise it is absolute.
  A statement over several lines has the number of its first one.

### Names

- Node, element, model and subcircuit names are not case-sensitive, as in
  SPICE: `OUT` and `out` are one node, kept and written in lower case.
- A node name has no comma, as `v(a,b)` is the voltage between two nodes
  ([rule 8](spec/NETLIST_CONVENTIONS.md#8-names-of-nodes)). Blanks separate the
  words of a line.
- `0` is ground, and so is a node named `gnd` in any case, at the top
  level and inside subcircuits.
- Nodes inside a subcircuit instance are named `<instance>.<node>`, for
  example `x1.n1`; element names keep their case, `X1.R1`.

### Numbers

A number is a decimal or scientific number followed by an optional scale
factor, in any case, as in ngspice. Letters after the number that are not
a scale factor, and letters after a scale factor, are ignored (`10mA` is
0.01, `10MHz` is 0.01).

A scale factor, or `R`, may stand in the place of the decimal point, as on
the labels of resistors and capacitors. The number before it is a whole one,
and a unit may follow (`ohm`, `F`, `H`, `V`, `A`, `W`, `s`, `Hz` or `m`, also
as `ohms`, `farad`, `henry`, `volt`, `volts`, `amp`, `amps`, `watt`, `sec`):

| Written | Value | ngspice-47 | ngspice-47 in its LT mode |
| --- | --- | --- | --- |
| `4k7`, `4k7ohm` | 4700 | 4000 | 4700 |
| `4R7` | 4.7 | 4 | 4.7 |
| `2n2` | 2.2×10⁻⁹ | 2×10⁻⁹ | 2.2×10⁻⁹ |
| `1M5` (`M` is milli) | 1.5×10⁻³ | 10⁻³ | 1.5×10⁻³ |
| `1MEG5` | 1.5×10⁶ | 10⁶ | 1.5×10⁶ |

This holds wherever a number stands, also in expressions (`{2*4k7}` is 9400),
as LTspice's help has it for the scale factors; how LTspice reads `4R7` and
numbers in expressions is not confirmed. ngspice-47 reads such numbers only
on the lines of resistors and capacitors, and its expressions refuse them.

Anything else after the number is an error: `2*1k`, `1.2k3`, `3V3`, `10u2x` and
`1.5.3k` are not numbers, where ngspice-47 reads `1.2k3` as 1.2k and
`1.5.3k` as 1.5. `R47` for 0.47 is the name of a model, not a number. A name
may look like a number: the model `2N3904` and the node `1p8` stay names.

| Scale factor | Scale |
| --- | --- |
| `T` | 10¹² |
| `G` | 10⁹ |
| `MEG` | 10⁶ |
| `K` | 10³ |
| `MIL` | 25.4×10⁻⁶ |
| `M` | 10⁻³ |
| `U`, `µ` | 10⁻⁶ |
| `N` | 10⁻⁹ |
| `P` | 10⁻¹² |
| `F` | 10⁻¹⁵ |
| `A` | 10⁻¹⁸ |

`M` is milli in either case; mega is `MEG`.

### Expressions

A value written in braces, `{...}`, or in single quotes, `'...'`, as in
ngspice, is evaluated with ExprTk. It can use
the global parameters, wherever their `.PARAM` lines are, the constants `pi` and `e`, ExprTk's
built-in functions, and the functions defined by `.FUNC`, wherever their lines are.
Numbers inside take scale suffixes and units, as in ngspice-47
(`{2*1k}` is 2000; `util::expand_scale_factors`). A
value that starts with `{` and has no closing `}` is an error. A brace
group is one token even if it contains spaces, and one that follows `=`
stays in the same token, so `IS={ISAT}` and `IS={a * 2}` are each one
parameter, on a `.MODEL` line too. The arguments of a source waveform may
have spaces inside braces. A `.PARAM` value without braces is a number
or, failing that, an expression, whose numbers take scale factors as in
braces: `.param r = 2*1000` and `.param r = 2*1k` both give 2000, as in
ngspice-47 (run 2026-12-06).

A parameter that stands alone for a value needs no braces on the lines of elements,
of `.MODEL` and of `.SUBCKT`, as in ngspice-47 (run 2026-12-25):

| Place | Example |
| --- | --- |
| behind `=` | `M1 d g s b nch W=wn L=lmin`, `X1 a 0 filter r=rv`, `.model nch nmos vto=vt0` |
| the value of `R`, `C`, `L`, `V`, `I`, the arguments of a source's waveform | `R1 a b rv`, `V1 a 0 DC vdd`, `V2 a 0 PULSE(0 vdd 0 tr tr 5n 10n)` |
| the gain of `E`, `F`, `G`, `H`, the coupling of `K` | `E1 b 0 a 0 gain` |

In a `.SUBCKT` its own parameters count before the global ones. On an `R`, `C` or `L`
line the parameter counts before a `.MODEL` of the same name.

Behind `=` an expression may stand without braces too (`braces_for_parameter_names`):

| Line | Which expressions |
| --- | --- |
| `.SUBCKT`, `X` | any without a blank: `X1 a 0 filter r=rv*1k` |
| other elements, `.MODEL` | those without a blank in which every name is a parameter or a function: `C1 a 0 cm l=len/2` |

Elsewhere, as for the coefficients of `POLY` and the value of `R1 a b {2*rv}`, an
expression needs its braces.

Two more spellings are read, as in ngspice-47 (run 2027-01-02):

- quotes around the whole expression in braces, `{"q*2"}`;
- a comma behind a value, before the next `name=` or at the end of an element, `.PARAM` or
  `.MODEL` line: `.model dx d(is=1e-15, n=1.1)`.

The lines of the analyses, `.OPTIONS`, `.TEMP`, `.IC`, `.NODESET`, `.STEP`, `.MC`,
`.WCASE` and `.OPTIMIZE` take an expression in braces or quotes wherever they take a
number, and `.FOUR` for its frequency: `.tran {tau/100} {5*tau}`, `.ac dec {n} 1 {10*f0}`,
`.options reltol={tol}`. ngspice-47 reads them likewise, but for `.FOUR` (run
2026-12-25). The value is written into the line before the line is read
(`evaluate_directive_values`). On these lines a name alone is not a number: `.tran 1u tstop` is an
error, here as there. The commands of a `.control` block take numbers only. When the
`.STEP` line itself has an expression, its parameter needs a `.PARAM` line.

Beside ExprTk's functions (`sqrt`, `exp`, `abs`, `min`, `max`, `sin`, `atan2`
and others), an expression in braces and that of a
[behavioural source](#behavioural-sources) take these operators and functions
of ngspice:

| Written | Meaning |
| --- | --- |
| `^`, `**` | power; for several in a row see [below](#powers-in-a-row). A minus sign before a number comes after its power, `-2^2` is −4, and the sign of an exponent before the powers of the exponent, `2^-3^2` is 2<sup>−9</sup> |
| `==`, `!=`, `<>`, `<`, `<=`, `>`, `>=` | 1 where it holds, else 0 |
| `!`, `&&`, `\|\|` or `not`, `and`, `or` | logic, in this order; every value but 0 is true. PSpice's `~` is `!` |
| `<x> ? <y> : <z>`, `ternary_fcn(x, y, z)` | y where x is not 0, else z |
| `ln(x)`, `log(x)`, `log10(x)` | the first two are the natural logarithm |
| `int(x)`, `nint(x)`, `floor(x)`, `ceil(x)` | without the digits after the point; the nearest whole number, of two equally near the even one |
| `sqr(x)`, `arctan(x)`, `sgn(x)` | x², `atan(x)`, the sign |
| `u(x)`, `u2(x)`, `uramp(x)` | a step (0, at x = 0 a half, 1); x kept within 0 and 1; x above 0, else 0 |
| `pwr(x, y)` | \|x\|<sup>y</sup>; in a behavioural source with the sign of x |
| `pwrs(x, y)`, `stp(x)` | \|x\|<sup>y</sup> with the sign of x; 1 for x above 0, else 0 (PSpice's; not in ngspice) |
| `limit(x, min, max)` | x kept within `min` and `max` (PSpice's and LTspice's); only in a behavioural source: in braces `limit(nom, avar)` is a [random number](#random-functions) |
| `pwl(x, x0, y0, x1, y1, ...)` | straight lines through the points, of which the outer two go on beyond the ends |
| `table(x, x0, y0, x1, y1, ...)` | the same with the values of the end points beyond them (not in ngspice) |

A `.FUNC` with the name of a built-in function takes its place. An expression in braces without
a value, as `{(0-1)^0.5}`, is an error.
[Differences from ngspice](../KNOWN_ISSUES.md#netlist-input)

#### Powers in a row

The order of `a^b^c` depends on the place, as in ngspice-47 (run 2026-12-26):

| Place | Order | `2^3^2` |
| --- | --- | --- |
| values in braces, `.PARAM`, `.FUNC`, `.IF`; `B` sources and other elements with an expression; `par('...')`; `PARAM=` of `.MEASURE` and `meas`; `alterparam` | from the left, (2<sup>3</sup>)<sup>2</sup> | 64 |
| the commands `let`, `if`, `while`, `dowhile`, `alter`, `print` and `wrdata`, there also in braces; an expression that stands bare on a `.PRINT` line, `.print dc v(a)^3^2` | from the right, 2<sup>(3<sup>2</sup>)</sup> | 512 |

**Write the brackets,** `(2^3)^2` or `2^(3^2)`, and the value is the same in every place. A `.FUNC` that a command
calls keeps the order of its line. The commands take `**` like `^`; in those of ngspice-47 `2**3**2` is an error.

### The temperature in a value

`TEMPER` is the temperature of the circuit in °C, in every expression:

```spice
.param rt = '1k*(1 + 3.9m*(TEMPER-25))'          ; a parameter
R1 a b {rt}
I1 0 c {10u + 20n*TEMPER}                        ; a value
.model dm D(IS='1f*exp(0.05*(TEMPER-27))')       ; a model
.if (TEMPER > 100)
```

A value belongs to one temperature. For each value of a
[`.TEMP`](#directives) list and of `.DC TEMP` the program therefore reads the
netlist again. The random functions then give the same numbers as before, so
that one run of `.MC` is one circuit at all temperatures. `.PARAM TEMPER=` is
not used, with a warning; `.STEP PARAM TEMPER` steps the temperature of the
circuit.

Under `.DC TEMP`

- an `.IF` may change values and elements, but not the nodes or the voltage
  sources: that is an error;
- a switch or a latch goes on from its state at the temperature before;
- what `.WCASE` and `.OPTIMIZE` set is the value at the temperature of the
  netlist. At another one it changes in the ratio in which the netlist's own
  value does. A value set by `alter` stays.

A `TEMP=` of an element has no influence on `TEMPER`. The expression of a
[behavioural source](#behavioural-sources) reads the temperature during the
analysis, and needs no second reading.

### Random functions

An expression may call five functions, named as in ngspice. Each gives a
random value around `nom` in the runs of [`.MC`](#directives), and `nom`
itself everywhere else:

| Function | Value in a Monte Carlo run | Standard deviation |
| --- | --- | --- |
| `gauss(nom, rvar, sigma)` | normal distribution; `rvar` is relative to `nom` | nom × rvar / sigma |
| `agauss(nom, avar, sigma)` | normal distribution; `avar` is absolute | avar / sigma |
| `unif(nom, rvar)` | uniform from nom × (1 − rvar) to nom × (1 + rvar) | nom × rvar / √3 |
| `aunif(nom, avar)` | uniform from nom − avar to nom + avar | avar / √3 |
| `limit(nom, avar)` | nom − avar or nom + avar, each with probability ½ | avar |

A `sigma` of 0 gives `nom` in every run, as libraries use it to switch the
variation off; a negative one is an error.

`gauss(1k, 0.05, 3)` is a 1 kΩ resistor of 5 % at three standard
deviations. Which elements share a number depends on where the function is
written:

| Written in | Numbers drawn |
| --- | --- |
| an element, `R1 a b {gauss(1k, 0.05, 3)}` | one for the element |
| a parameter, `.param r=gauss(1k, 0.05, 3)` | a new one at each use of `r`: two resistors of value `{r}` differ |
| a parameter that another one names, `.param rs={r}` | one: every element with `{rs}` has the same value |
| a `.MODEL` card | one for all elements of the card; one per instance for a card in a `.SUBCKT` |
| a parameter of a subcircuit | a new one at each use in each instance; a value on the `X` line, `rv={r}`, is one number for that instance |

ngspice-47 draws in the same way, but for `rv={r}` on an `X` line, where
each use in the body is a new number, and it also draws without `.MC`
(run 2026-12-24). A `.FUNC` with one of the five names is used in its place.
The expression of a `B` source cannot call them; give it a parameter.

## Worst case and optimization

`.WCASE` and `.OPTIMIZE` read the netlist again for each set of parameter
values and run the analyses that the output needs. Both name parameters and
outputs in the same way:

| Name | Meaning |
| --- | --- |
| `r1` | a `.PARAM` of the netlist; what is computed from it follows |
| `R1.resistance`, `X1.C2.capacitance`, `D1.IS` | a parameter of one device, as [`.SENS`](#directives) lists them; `V1.dc` for the value of a source. A `.MODEL` parameter changes for that device alone |
| a `.MEASURE` name | an output: the measure, from its own analysis, or a `PARAM` of several. Of two with the name it is that of the analysis on the line |
| `v(<node>)`, `v(<n1>,<n2>)`, `i(<element>)` | an [output](#output-signals): its value at the operating point. After `.WCASE TRAN` it is the value at the end of the transient, after `.WCASE AC` the magnitude at the last frequency (or the part that `vdb`, `vm`, `vp`, `vr` or `vi` names) |

A parameter that stands on one line twice is an error (exit code 2).
The [random functions](#random-functions) give their nominal values here.

The worst case is exact if the output rises or falls with each parameter over
its whole range. A resonance that peaks between two limits is missed; sweep it
with `.STEP`.

The four algorithms of `.OPTIMIZE` are those of the NLopt library. Each finds an
optimum near the initial values, which need not be the best of all:

| Algorithm | Method | `CONSTRAINT` |
| --- | --- | --- |
| `BOBYQA` | fits a parabola to the points; the fewest runs for a smooth output | no, an error |
| `COBYLA` | fits a plane to the points | yes |
| `SLSQP` | follows the slope, from two more runs for each parameter at each point | yes |
| `NELDERMEAD` | moves a simplex of points; for an output with steps or noise | no, an error |

A search ends when the parameters or the objective change by less than `TOL`
relative to their size (default 1e-4), or after 1000 runs. An objective is flat
at its optimum, so that 1e-4 in the objective leaves about 1 % in the parameter;
`TOL=1e-6` gives 0.1 %. A bound of a constraint may be empty (`CONSTRAINT=gain:10:`),
and a constraint is met within 1e-4 of its bound. A set of values with which an
analysis or the measure fails counts as a bad one, and the search goes on.

## Elements

`<n+>` and `<n->` are nodes; `<value>` is a number or an expression in
braces. Parameters written `NAME=value` may appear in any order; names are
not case-sensitive. Blanks may stand on either side of the `=`, on any line
(`W = 10u`, `.param rv ={2*1000}`). Element names are not case-sensitive,
and an element name, `X` instances included, is used once: `R1` and `r1`
are the same element, and a second is an error.

The numbers in the figure are the order of the nodes on the line, and each
arrow is the positive direction of the current that `I(<name>)` reads in a
`B` source. [Device models in pictures](DEVICE_MODELS.md) shows what the
semiconductor devices do.

![Fifteen symbols with numbered terminals in the order of the netlist line and an arrow for the positive current: R, C, L, V, I, E, D, NPN, PNP, JFET and MESFET, NMOS, PMOS, SCR, TRIAC and T.](figures/device-symbols.svg)

| Element | Syntax | Notes |
| --- | --- | --- |
| Resistor | `R<name> <n+> <n-> [<value>] [<model>] [TC1=<v>] [TC2=<v>] [parameters]` | R(T) = R (1 + TC1 (T − TNOM) + TC2 (T − TNOM)²), TNOM from `.OPTIONS TNOM` (default 27 °C); [cards and other parameters](#resistors-capacitors-and-inductors); like `C` and `L`, also [by an expression](#elements-given-by-an-expression) of voltages and currents |
| Capacitor | `C<name> <n+> <n-> [<value>] [<model>] [IC=<V>] [parameters]` | `IC=`: the voltage from `<n+>` to `<n->` at the start of a transient under `UIC`, not used without it; [cards and other parameters](#resistors-capacitors-and-inductors) |
| Inductor | `L<name> <n+> <n-> [<value>] [<model>] [IC=<A>] [parameters]` | `IC=`: the current from `<n+>` through the inductor to `<n->` at the start of a transient under `UIC`, not used without it; [cards and other parameters](#resistors-capacitors-and-inductors) |
| Mutual inductance | `K<name> <L1> <L2> [<L3> ...] <k>` | `<L1>`, `<L2>` are inductor names; of more than two, each pair has the coefficient `<k>`, as in PSpice and LTspice; `<k>` is −1 to 1, and a negative one turns the polarity of one winding; inductors that several `K` lines couple among themselves take the inverse of their whole inductance matrix, as in ngspice-47 |
| Voltage source | `V<name> <n+> <n-> [[DC] <value>] [AC [<mag> [<phase>]]] [DISTOF1 [<mag> [<phase>]]] [DISTOF2 [<mag> [<phase>]]] [<waveform>] [PORTNUM <number> [Z0 <Z0>]]` | see below; `PORTNUM` makes it a [port](#ports) |
| Current source | `I<name> <n+> <n-> [[DC] <value>] [AC [<mag> [<phase>]]] [DISTOF1 [<mag> [<phase>]]] [DISTOF2 [<mag> [<phase>]]] [<waveform>]` | see below |
| VCVS | `E<name> <n+> <n-> <nc+> <nc-> <gain>` or `E<name> <n+> <n-> POLY(<n>) <nc1+> <nc1-> ... <p0> <p1> ...` | `POLY`: see below; like `G`, also `VALUE={<expr>}` and `TABLE` ([below](#elements-given-by-an-expression)) |
| CCCS | `F<name> <n+> <n-> <Vcontrol> <gain>` or `F<name> <n+> <n-> POLY(<n>) <V1> ... <p0> <p1> ...` | `<Vcontrol>` must be a `V` source |
| VCCS | `G<name> <n+> <n-> <nc+> <nc-> <gm>` or `G<name> <n+> <n-> POLY(<n>) <nc1+> <nc1-> ... <p0> <p1> ...` | |
| CCVS | `H<name> <n+> <n-> <Vcontrol> <r>` or `H<name> <n+> <n-> POLY(<n>) <V1> ... <p0> <p1> ...` | `<Vcontrol>` must be a `V` source |
| Behavioural source | `B<name> <n+> <n-> I=<expr>` or `V=<expr>` | [behavioural sources](#behavioural-sources) |
| Diode | `D<name> <anode> <cathode> [<tj>] [<model> [<area>]] [PJ=<v>] [IS=<v>] [N=<v>] [THERMAL]` | |
| Bipolar transistor | `Q<name> <c> <b> <e> <NPN\|PNP\|model> [<area>] [parameters]` | |
| MOSFET and related | `M<name> <d> <g> <s> [<b>] <NMOS\|PMOS\|model> [parameters]` | model `LEVEL` selects the device |
| MESFET | `Z<name> <d> <g> <s> [<NMF\|PMF\|model> [<area>]] [parameters]` | |
| JFET | `J<name> <d> <g> <s> <model> [<area>]` | an `NJF` or `PJF` card; `OFF`, `IC=` and other tokens after it are named in a warning and not used |
| Switch, by a voltage | `S<name> <n+> <n-> <nc+> <nc-> <model> [ON\|OFF]` | an `SW` card; [switches](#switches) |
| Switch, by a current | `W<name> <n+> <n-> <Vcontrol> <model> [ON\|OFF]` | a `CSW` card; `<Vcontrol>` is a voltage source, or an `E`, `H` or voltage-form `B` source |
| SCR | `S<name> <anode> <cathode> <gate> [parameters]` | `NAME=value` parameters only; `.MODEL` has no SCR type, so a model name is an error |
| TRIAC | `Y<name> <mt2> <mt1> <gate> [parameters]` | `NAME=value` parameters only; `.MODEL` has no TRIAC type, so a model name is an error |
| Lossless line | `T<name> <a+> <a-> <b+> <b-> Z0=<v> TD=<v>`, or `F=<f> [NL=<n>]` for `TD` | all positive; `NL` is the length in wavelengths at the frequency `F`, 0.25 by default, so that `TD` = `NL`/`F`; `ZO` is accepted for `Z0`; the transient takes no step longer than `TD` |
| Lossy line | `O<name> <a+> <a-> <b+> <b-> R=<v> L=<v> C=<v> G=<v> TD=<v>`, or `O<name> <a+> <a-> <b+> <b-> <model>` | per unit length; `TD`, `L` and `C` above 0; the length is `TD`/√(`L`·`C`). `<model>` is an `LTRA` card as in ngspice, `.model lm ltra(r=5 l=250n c=100p g=0 len=2)`, whose `LEN` gives `TD`; its other parameters control ngspice's own calculation and are named in a warning. DC and AC use the line's exact two-port; the transient solves the same equations in time, for any loss, with no step longer than `TD` ([device model limits](TRANSIENT_ANALYSIS.md#device-model-limits)) |
| External model | `N<name> <nodes...> <module> [name=value ...]` | List all terminals in declaration order. The module must be exported by the library selected with `--osdi`. |
| Subcircuit instance | `X<name> <nodes...> <subckt> [M=<n>] [NAME=<v> ...]` | `M`: n copies in parallel ([below](#parameters-that-many-elements-take)) |
| Mixed-signal bridge | `A<name> [<inputs>] [<outputs>] <model>` | `<model>` is an `ADC_BRIDGE` card (nodes in, digital names out) or a `DAC_BRIDGE` card (digital names in, nodes out); the two lists, in brackets, are of equal length and pair in order; the card's parameters are in [NETLIST_CONVENTIONS.md](spec/NETLIST_CONVENTIONS.md#6-mixed-signal-boundary-elements). Only a mixed-signal session of the library simulates it ([MIXED_SIGNAL.md](MIXED_SIGNAL.md)): the program stops with `<name> requires a mixed-signal session` and exit code 2 |

For example, [`N1 high out k_resistor r=500 scale=2`](../examples/osdi_divider.sp) connects the `k_resistor` module
between `high` and `out`. The netlist cannot load a library. With `--osdi` the batch CLI accepts `.OP`,
`.DC` with one independent source, `.AC`, `.TRAN` without `UIC` and `.NOISE`.
Omit `.CONTROL` blocks. `inspect` can list connections without loading the native code.

In the `POLY` form, as in SPICE, the output is a polynomial of the `<n>`
controls x1 ... xn (the voltages of the node pairs of `E` and `G`, written
`<a> <b>` or `(<a>,<b>)`, or the currents of the sources of `F` and `H`):
the coefficients are those of 1, then x1 ... xn, then the products of
two, x1·x1, x1·x2, ..., x1·xn, x2·x2, ..., xn·xn, then of three, and so
on, each degree's products with their factors in increasing order, in
lexicographic order. At least two coefficients are needed. The line is
read as a `B` source of that polynomial, voltage-form for `E` and `H` and
current-form for `G` and `F`, with the signs of the linear forms; it keeps
its name, so `I(E1)` reads it.

An element means the same inside a subcircuit as at the top level: the
lines of a body are read by the same element parsers, with the element's
name, its nodes and the names of the elements it refers to (the control of
`F` and `H`, also in the `POLY` form, the inductors of `K`, the nodes of
`V(...)` and the sources of `I(...)` in `B`) renamed into
the instance, `X1.R1` and `x1.n1`.

### Parameters that many elements take

| Parameter | Lines | Meaning |
| --- | --- | --- |
| `M=<n>` | `R`, `C`, `L`, `D`, `Q`, `J`, `Z`, `I`, `F`, `G`, `B` with `I=`, `M` of levels 1, 3, 8, 14, 49 and 54, and `X` | n equal elements in parallel; not negative, and not only whole numbers (1). With 0 the circuit does not have the element |
| `AREA=<a>`, or the number after the model | `D`, `Q`, `J`, `Z` | one device with a times the area; above 0 (1) |
| `PJ=<p>` or `PERIM=<p>` | `D` | the perimeter, by which the card's sidewall values scale (that of the card, 0) |
| `TEMP=<°C>` | `R`, `C`, `L`, `D`, `Q`, `J`, `Z`, `M`, and `B`, `E`, `G` with an expression | the temperature of this element (the circuit's) |
| `DTEMP=<°C>` | the same | how much hotter the element is than the circuit; not used beside `TEMP` (0) |

![Three diodes in parallel for M=3, each with a third of the current, and one diode of three times the width for AREA=3.](figures/copies-and-area.svg)

- An element with `M=0` is left out with a warning that names it, as if its line were not there. Its current
  (`I(R1)`) and its parameters cannot be read, and a `K` line cannot couple it.
- `X1 a b cell M=3` gives the currents, the charges and the noise of three
  instances written out. Where the body has instances with an `M` too, the
  two multiply. When the `.SUBCKT` line or a `.PARAM` in the body declares a
  parameter `M`, `M=` is the value of that parameter and nothing else.
- `AREA` multiplies the currents and the capacitances of the card and divides
  its resistances: `IS`, `ISR`, `IKF`, `IKR`, `JTUN`, `IBV`, `IBVL`, `CJO` and `RS`
  of a diode; `IS`, `ISE`, `ISC`,
  `ISS`, `IKF`, `IKR`, `IRB`, `ITF`, `CJE`, `CJC`, `CJS`, `QCO`, `RB`, `RBM`, `RE`,
  `RC` and `RCO` of a bipolar transistor ([more areas](#bipolar-cards)); `BETA`, `IS`, `CGS`, `CGD`, `RD` and `RS` of a
  JFET and a MESFET, and for a JFET of level 2 also `IBD` and `CDS`.
- `M` and `AREA` differ in the flicker noise only: each of n transistors has
  the noise of its own current, 1/n of the whole.
- `.SENS` and a `.DC` over a resistor take the value of one of the n elements,
  as written on the line.
- A `K` line couples the inductor of all its copies.
- The series resistors of the element's card, such as `D1#rs`, have the
  temperature of the element too, in their value and in their noise.
- `M` other than 1 is an error on a line of `LEVEL` 10, 11, 12, 20 or 21, and
  for an `X` whose body has one of these, an SCR, a TRIAC or a bridge.

### Resistors, capacitors and inductors

```text
R1 a b 10k TC=1m,5u
R2 a b RPOLY L=21u W=2.5u
C1 a b CPLATE L=52u W=21u
L1 a b 10n LCOIL DTEMP=20
.MODEL RPOLY  R(RSH=50 SHORT=1u NARROW=0.5u TC1=1m)
.MODEL CPLATE C(CJ=1m CJSW=1n SHORT=2u NARROW=1u)
.MODEL LCOIL  L(TC1=2m)
```

The value and the name of a card may stand in either order, and one of them is
enough. A name begins with a letter: a word that begins like a number is the
value. What the line gives goes before the card.

| On the line | Elements | Meaning (default) |
| --- | --- | --- |
| `R=` or `RESISTANCE=`; `C=`, `CAP=` or `CAPACITANCE=`; `L=` or `INDUCTANCE=` | `R`; `C`; `L` | the value by name; beside a value without a name, an error |
| `SCALE` | all | multiplies the value (1) |
| `TC1`, `TC2`, or `TC=<TC1>[,<TC2>]` | all | the value times 1 + TC1 (T − TNOM) + TC2 (T − TNOM)² (0) |
| `TCE` | `R` | the value times 1.01<sup>TCE (T − TNOM)</sup>, in place of `TC1` and `TC2` (none) |
| `L`, `W` | `R`, `C` | length and width (m) for the process data of the card |
| `AC` | `R` | the resistance in the AC analysis, in `.SP` and in the gains of `.NOISE` (the value); the scale factor, `M` and the temperature act on it too |
| `NOISY` or `NOISE` | `R` | 0: the resistor has no noise (1) |

| Card | Parameters (default) |
| --- | --- |
| `R` or `RES` | `R` or `RES`, the resistance; `RSH`, the sheet resistance, with `L`, `W` and `DEFW` (1 µm), `SHORT`, `NARROW`, `DLR`, `DW` (0); `TC1` or `TC1R`, `TC2` or `TC2R`, `TCE`, `TNOM`; `KF` (0), `AF`, `EF`, `WF`, `LF` (1) |
| `C` | `CAP`, the capacitance; `CJ` or `COX` (F/m²) and `CJSW` or `CAPSW` (F/m), or `THICK` (m) with `DI` (3.9), with `DEFL`, `DEFW` (1 µm), `SHORT`, `NARROW` (0); `TC1`, `TC2`, `TNOM` |
| `L` | `IND`, the inductance; `TC1`, `TC2`, `TNOM` |

With l = `L` − `SHORT` and w = `W` − `NARROW`, and for a resistor also
− 2 `DLR` and − 2 `DW`, which are lost on each of the two sides:

- the resistance is `RSH`·l/w. A card without `RSH`, or a line and a card
  without a length, gives `R`;
- the capacitance is that of the card's `CAP`, or `CJ`·l·w + 2 `CJSW`·(l + w).
  Without `CJ`, the area has ε₀ `DI`/`THICK`;
- the flicker noise current of a resistor is
  `KF`·|I|<sup>`AF`</sup>/(w<sup>`WF`</sup> l<sup>`LF`</sup> f<sup>`EF`</sup>)
  in A²/Hz, without w and l where the line and the card give no length. I is the
  current of the operating point.

`R2` above has 50 Ω · 20 µm/2 µm = 500 Ω at 27 °C, and `C1` 1 pF of its area and
0.14 pF of its edges. An element for which neither the line nor the card gives a
value is an error. [Differences from ngspice](../KNOWN_ISSUES.md#netlist-input)

The value may be 0 or negative:

| Value | Meaning |
| --- | --- |
| R = 0 | a short. `I(R1)` gives its current, as with any resistor |
| \|R\| below 1 mΩ | the same equation V = R·I, with the current as an unknown, so that the voltages around it keep their digits. Below 10<sup>−12</sup> Ω it is taken as 10<sup>−12</sup> Ω, so that several shorts in parallel have a solution; how they share the current is then a matter of rounding |
| R < 0 | V = R·I: the resistor delivers power. Its thermal noise is 4kT/\|R\| |
| C = 0 | an open circuit |
| L = 0 | a short in every analysis. With an `IC` too its current is that of the circuit. `K` lines do not couple it |
| C < 0, L < 0 | I = C dV/dt and V = L dI/dt with that sign. A `K` line with a negative inductance is an error |

`alter`, `.DC`, `.STEP` and `.MC` may take a value through 0. Negative elements can make a circuit unstable: a
transient then grows without limit, while AC gives a result all the same. `SCALE`, and the resistance of `AC=`,
have to be above 0.

#### Series and parallel elements on one line

A capacitor, an inductor or a voltage source may bring the resistances and other
elements of a real part on its own line, as in LTspice (ngspice-47 has none of
them):

```text
C1 out 0 10u Rser=5m Lser=2n Rpar=1meg
L1 sw out 4.7u Rser=20m Rpar=5k Cpar=8p
V1 in 0 12 Rser=0.1
```

| Name | On | Connection | Default |
| --- | --- | --- | --- |
| `RSER` | `C`, `L`, `V` | in series with the value | 0 |
| `LSER` | `C` | in series with the value | 0 |
| `RLSHUNT` | `C` | across `LSER` | none |
| `RPAR` | `C`, `L` | across the whole element, series elements included | none |
| `CPAR` | `C`, `L`, `V` | across the whole element | 0 |

- They become elements of the circuit named after theirs, `C1#rser`, with
  nodes `C1#rser` and `C1#lser` inside: `.SENS`, `.NOISE` and the lists of nodes show
  them. The resistances make thermal noise and have no temperature coefficient.
- A port of the S-parameters (`PORTNUM`) takes none of them.
- `M` counts all of them. `IC` is the voltage of the capacitance, or the current of
  the inductance, itself.
- `i(C1)` and `i(L1)` are the current of the whole element; `i(V1)` is that of the
  source without `CPAR`.
- LTspice gives an inductor without `RSER` a resistance of 1 mΩ unless it is coupled.
  Here an inductor has only what its line says.
- `mfg`, `pn`, `type`, `V`, `Irms`, `Ipk`, `tol` and `pwr` on the line of an `R`, `C` or `L`
  describe the part and are read over.

### Sources

- The DC value, the AC input and the waveform may come in any order, and
  each may be left out (`V1 a b` alone is an error). `DC` before the value
  is optional; `V1 a b DC` and `V1 a b AC 1` have 0 V DC. Anything else on
  the line is an error.
- As in SPICE (and ngspice-47), the operating point and `.DC` take the DC
  value, or the waveform's value at time 0 when the line has no DC value;
  a transient starts from the waveform at time 0 and follows it; AC takes
  the AC input. `.DC` sweeps the DC value of a source with a waveform too.
- The waveforms, for voltage and current sources alike:

  | Waveform | Arguments | Value |
  | --- | --- | --- |
  | `PULSE` | `V1 V2 [TD [TR [TF [PW [PER [NP]]]]]]`; `TD` 0, `TR` and `TF` `TSTEP`, `PW` and `PER` `TSTOP`, `NP` 0 | `V1` before `TD`, then the rise, `V2` for `PW`, the fall, repeating every `PER`; with a `TR` or `TF` of 0 a corner has the level before it, and the new level follows just after it (ngspice-47 ramps a zero `TR` or `TF` over `TSTEP`). After `NP` pulses it stays at `V1`; 0 is no end |
  | `SIN` or `SINE` | `VO VA [FREQ [TD [THETA [PHASE [NCYCLES]]]]]`; `FREQ` 1/`TSTOP`, the others 0 | `VO + VA sin(PHASE)` before `TD`, then `VO + VA e^(−THETA (t − TD)) sin(2π FREQ (t − TD) + PHASE)`; `PHASE` in degrees. After `NCYCLES` periods it stays at the value of their end; 0 is no end (from LTspice; ngspice-47 does not use this argument) |
  | `EXP` | `V1 V2 [TD1 [TAU1 [TD2 [TAU2]]]]`; `TD1`, `TAU1` and `TAU2` `TSTEP`, `TD2` `TD1` + `TSTEP`, as ngspice-47 takes them | `V1` before `TD1`, then `V1 + (V2 − V1)(1 − e^(−(t − TD1)/TAU1))`, from `TD2` on plus `(V1 − V2)(1 − e^(−(t − TD2)/TAU2))` |
  | `PWL` | `T1 V1 T2 V2 ...` or [`FILE=<path>`](#points-from-a-file), then `R=<time>` and `TD=<delay>` after the points | linear between the points, `V1` before `T1`, the last value after the last point; times must not decrease. With `R`, one of the times but the last, the part from there to the last point repeats for ever (`R=-1`: it does not); `TD` delays all of it. As in ngspice-47, which has both for voltage sources only |
  | `SFFM` | `VO VA [FC [MDI [FS [TD [PHASEM [PHASEC]]]]]]`; `FC` 5/`TSTOP`, `MDI` 90, `FS` 500/`TSTOP` (also for a `FS` of 0), the others 0, as ngspice-47 takes them; `MDI` is kept within 0 and `FC`/`FS`, with a warning | 0 up to `TD`, then `VO + VA sin(2π FC t + PHASEC + MDI sin(2π FS t + PHASEM))` with t = time − `TD`, phases in degrees; so 0 in the operating point of a source without a DC value, as in ngspice-47 |
  | `AM` | `VO VMO [VMA [FM [FC [TD [PHASEM [PHASEC]]]]]]`; `VMA` 1, `FM` 5/`TSTOP`, `FC` 500/`TSTOP`, the others 0, as ngspice-47 takes them (older versions had another order) | 0 up to `TD`, then `VO + (VMO + VMA sin(2π FM t + PHASEM)) sin(2π FC t + PHASEC)` with t = time − `TD`, phases in degrees |
  | `TRNOISE` | `NA NT [NALPHA [NAMP [RTSAM [RTSCAPT [RTSEMT]]]]]`, the others 0 | the DC value plus [noise](#noise-and-random-levels-in-a-transient), 0 at time 0 |
  | `TRRANDOM` | `TYPE TS [TD [PARAM1 [PARAM2]]]`; `TD` 0, `PARAM1` 1, `PARAM2` 0 | the DC value plus `PARAM2` up to `TD`, then plus a [random level](#noise-and-random-levels-in-a-transient) for each time `TS` |

  The arguments are in parentheses, or follow the keyword without them,
  separated by spaces or commas; each may be an expression in braces. An
  argument left out takes the default above, from `TSTEP` and `TSTOP` of
  the netlist's `.TRAN`, which may come after the source; without `.TRAN`,
  `TSTEP` is 0 and `TSTOP` unbounded (an `EXP` then needs its `TAU1` and
  `TAU2`). Too few or too many arguments are an error.

  For `PULSE(0 5 1u 1u 2u 3u 8u)`, the first rise starts at 1 µs and the
  next at 9 µs. `PW` measures the flat top (2 to 5 µs). In the argument
  list `TF` comes before `PW`, although the falling edge follows the flat top.

  ![Pulse from 0 to 5 V with a 1 µs delay, 1 µs rise, 3 µs flat top, 2 µs fall and 8 µs period.](figures/pulse-timing.svg)

  The other waveforms, drawn from runs of the program with the
  arguments above each panel:

  ![SIN is zero until its delay and then a decaying sine. EXP rises from its first delay and falls from its second. PWL joins its points with straight lines and keeps the last value. SFFM is a sine whose frequency swings. PWL with R=0 repeats. AM is a sine whose amplitude swings.](figures/source-waveforms.svg)

- Only a source whose line has `AC` is an input of AC analysis; `AC`
  without a magnitude means 1, and the phase, in degrees, defaults to 0. A
  source without `AC` has magnitude 0. Inside subcircuits the same holds.
- `DISTOF1` and `DISTOF2`, with a magnitude and a phase as after `AC`, make a
  source an input of [`.DISTO`](#small-signal-distortion): at the first tone and
  at the second. No other analysis uses them.
- The current of a voltage source, and of `E`, `H` and voltage-form `B`
  sources, as printed and written, is positive when it flows into the `+`
  terminal. `F` and `H` use that signed current as their control. See
  [current direction and power](FAQ.md#why-is-the-current-of-my-supply-negative).
- `F` and `H` name a voltage source that may appear later in the netlist.

#### Points from a file

`V1 a 0 PWL FILE=load.txt` or `PWL(FILE="load 2.txt")` takes the points from a text
file, as LTspice and PSpice do:

```text
* time  value
0       0
1m      2
2m,     1
```

- Blanks, commas and line ends separate the numbers, which take scale factors; a line
  that starts with `*`, `;` or `#` is a comment.
- A relative path starts at the directory of the file that has the line, as with
  `.INCLUDE`. `FILE=` stands on the same line as `PWL`, not behind a `+`.
- LTspice's relative times (`+1u`) are an error.

#### Noise and random levels in a transient

`TRNOISE` adds noise to a voltage or current source in the transient. It is the
sum of up to three parts, each left out when its amplitude is 0:

| Part | Arguments | What it is | One-sided density |
| --- | --- | --- | --- |
| white | `NA`, `NT` | a normal number of the standard deviation `NA` at each multiple of `NT`, with straight lines between them | `2 NA² NT` well below `1/NT` |
| 1/f | `NALPHA`, `NAMP`, `NT` | normal numbers of the standard deviation `NAMP` through Kasdin's filter for 1/f^`NALPHA`, 0 < `NALPHA` < 2 | `2 NAMP² NT / (2 sin(π f NT))^NALPHA`; for `NALPHA` = 1 about `NAMP²/(π f)` |
| telegraph | `RTSAM`, `RTSCAPT`, `RTSEMT` | 0 and `RTSAM` in turn, starting at 0, for exponentially distributed times with the means `RTSCAPT` (at 0) and `RTSEMT` (at `RTSAM`) | |

For the thermal noise of a resistor `R`, `4kTR`, take
`NA = sqrt(4kTR/(2 NT))`: for 1 kΩ at 27 °C and `NT` = 50 ns that is
12.9 µV. Choose `NT` well below the time constants of the circuit.

`TRRANDOM` holds a new random level for each time `TS`:

| `TYPE` | Distribution | Mean | Standard deviation |
| --- | --- | --- | --- |
| 1 | uniform from `PARAM2` − `PARAM1` to `PARAM2` + `PARAM1` | `PARAM2` | `PARAM1`/√3 |
| 2 | normal | `PARAM2` | `PARAM1` |
| 3 | `PARAM2` plus an exponential number | `PARAM2` + `PARAM1` | `PARAM1` |
| 4 | `PARAM2` plus a Poisson number | `PARAM2` + `PARAM1` | √`PARAM1` |

![White noise jitters about zero from sample to sample. 1/f noise wanders slowly with small jitter on it. The telegraph signal jumps between 0 and 1. TRRANDOM is zero up to its delay and then holds a new level every 0.2 ms.](figures/random-sources.svg)

- The transient sets a time point on each multiple of `NT`, on each change of
  the telegraph signal and at the end of each `TS`, so short times make it slow.
- The numbers come from [`.OPTIONS SEED`](#options) and the name of the source.
  A netlist therefore gives the same waveforms in every run, and another seed
  gives others; each source has its own. In [`.MC`](#directives) every run has a
  seed of its own. ngspice draws other numbers, so only the statistics compare.
- The operating point, `.DC` and AC do not see the noise. `.NOISE` computes the
  noise of the devices themselves; the transient has none but that of these
  sources.

### Ports

A port is a voltage source with a resistance Z<sub>0</sub> inside, as in
ngspice-47: `V1 in 0 PORTNUM 1 Z0 50` (`Z0` is 50 Ω by default; `PORTNUM=1`
is read too), or the line `.PORT 1 in 0 Z=50` for a source of 0 V. The
resistance lies between the source and its nodes **in every analysis**, so
`V(in)` of `V1 in 0 DC 1 PORTNUM 1` is 0.5 V into 50 Ω, and a port at a biased
node takes current from it: couple it through a capacitor to keep the bias.
The resistance makes no noise.

`.SP` drives one port after the other and leaves the others terminated.
With V<sub>i</sub> the voltage at port i for 1 V behind the
Z<sub>0</sub> of port j,

S<sub>ij</sub> = 2 V<sub>i</sub> √(Z<sub>0j</sub> / Z<sub>0i</sub>) − δ<sub>ij</sub>,

so for i ≠ j |S<sub>ij</sub>|² is the power into port i over the power
available at port j, also for unequal Z<sub>0</sub>, and a reciprocal circuit has
S<sub>ij</sub> = S<sub>ji</sub>. The numbers of N ports must be 1 to N, each
once. The AC values of the sources do not matter. The circuit is linearized
at its operating point, which a circuit with linear elements only does not need.

### Behavioural sources

`B` takes the first token that starts with `V=` or `I=`; the expression
is in braces (`V={2*V(in)}`) or, without braces, runs to the end of the
line, blanks and all (`V=V(a) + 1`), as in ngspice.
It can use `V(<node>)` or `v(<node>)`, where the node is named as on an
element line, without regard to case (`V(A)` and `V(a)` are one node, and
`V(n.1)` is a node), `V(<n1>,<n2>)`, which is V(n1) − V(n2) at the top
level and inside subcircuits (either node may be ground),
`TIME`, `HERTZ`, `TEMPER` (the temperature of the circuit in °C), `pi` and `e`, the
[operators and functions](#expressions) of every expression, the time derivative
`ddt(<expr>)`, [integrals and delays](#integrals-and-delays), the functions defined by `.FUNC`, and the global `.PARAM` names, in any case,
as in ngspice-47 (the argument of `V(` stays a node, also one with a
parameter's name), and in a subcircuit body the parameters of the
instance as well, in braces or not (ngspice-45.2 reads `V={g*V(i)}` and
`V=g*V(i)` there alike), and `I(<name>)`, the current of an element,
wherever that element is in the netlist; inside a subcircuit `I(Vs)` is the
body's own `Vs`. For a voltage source or an `E`, `H` or voltage-form `B`
source it is the source's current, with the sign it is printed with
(positive into the `+` terminal). For any other element with terminals it
is the current into the element's first terminal, as in ngspice-45.2: from
the first node to the second of `R`, `C`, `L`, `D` and the current sources,
the collector current of `Q`, the drain current of `M` and `J`, the current
into the first pin of an `X`. The program reads it as ngspice does, through
a 0 V source `v_<name>` that it puts in series with that terminal, between
the terminal's node and a new node `<node>_vmeas_<k>`; the source and the
node are parts of the circuit and appear in the results (`I(v_R1)` and
`V(in_vmeas_0)` for `I(R1)` of `R1 in 0 1k`). `I(K1)` of a `K` line, which
has no terminal, and a name that no element of the top level, or of the
same subcircuit, has are errors. `TIME` is the time of the transient, and 0 in the operating
point (also in the one that starts a transient). `HERTZ` is the frequency
in `.AC`, `.NOISE` and `.SP`, and 0 in the operating point and in every other
analysis; an expression without a finite value there, as `1/sqrt(HERTZ)`, is an
error. An expression that
cannot be compiled, one that calls a `.FUNC` whose body cannot be compiled
where it is called (also in a branch of `? :`, and in the functions that
body calls), and one that fails when it is evaluated once at `TIME` 0 with
every voltage and current 0 (as a `.FUNC` that calls itself) are input
errors at the `B` line, as ngspice-47 stops at the input. An evaluation
that still fails during an analysis stops the run with an error that
names the source, and the program exits with 1. Both forms work in the
operating point, the transient and AC; in AC analysis a `B` source is its
linearization at the operating point, with no AC input of its own. Newton's
method and AC take the derivatives of the expression by central differences.

`ddt(<expr>)` is the change of the expression per second, by the integration
method of the transient, as the current of a capacitor is that of its charge.
It is 0 in an operating point, and jω times the change in AC. The
trapezoidal rule rings where the argument of a `ddt()` jumps, as that of a
`ddt()` inside another does at the start; `.OPTIONS METHOD=gear` damps it.

After the expression, `TC1=<v>` and `TC2=<v>` multiply the value by
1 + TC1 (T − TNOM) + TC2 (T − TNOM)², or divide it with `RECIPROCTC=1`, at the
temperature of the element (`TEMP=`, `DTEMP=`); `M=<n>` puts n current sources
in parallel. An expression that is no number at the first guess of the
operating point, as `V(a)/V(b)` at 0 V, is taken a little beside it there.

### Integrals and delays

The expression of a `B` source, or of another
[element given by an expression](#elements-given-by-an-expression), can look back in time:

| Function | In a transient | In an operating point | In AC |
| --- | --- | --- | --- |
| `sdt(x, ic, a)`, `idt(x, ic, a)` | the integral of x over the time, which starts at `ic` | `ic` | x/(jω) |
| `idtmod(x, ic, m, o)` | the same, folded into the range of width `m` that begins at `o` | `ic`, folded | x/(jω) |
| `delay(x, t, tmax)`, `absdelay(x, t, tmax)` | x as it was a time `t` earlier | x | x·e<sup>−jωt</sup> |

Only x and the `t` of a delay are needed. Without them `ic`, `a` and `o` are 0, and
without `m` nothing is folded.

```spice
B1 saw 0 V=idt(10k, 0, V(saw) > 1)                   ; a sawtooth of 10 kHz
B2 vco 0 V=sin(2*pi*idtmod(1k + 500*V(ctl), 0, 1))   ; the frequency follows V(ctl)
B3 late 0 V=delay(V(saw), 25u)
```

- **`a` takes the integral back to `ic`:** from the point after one at which it is above 0.5,
  until it is no longer. The transient puts a point where `a` passes 0.5, a thousandth of a step
  late at most, and the integral goes back in a very short step. So an integral can reset itself,
  as the sawtooth does: over 19 periods its period is 0.002 % too long with 20 steps in each
  (2026-12-25). Where `a` is above 0.5 at the operating point, the integral has the small signal of
  `ic` in AC.
- **The integration method of the transient** gives the integral, as the voltage of a capacitor, and
  adaptive steps judge its error as they do that of a charge.
- **A delay reads x in straight lines** between the points of the transient. Until `t` has passed it
  gives x at time 0. Where a corner of x arrives, the transient puts a point, as at the end of a
  transmission line. `t` may change with the time; `tmax`, read at time 0, is its largest value.
  A `t` below 0 is an error.
- **Not in** `par('...')`, `.PZ` and `.DISTO`: they are errors there.

The names are those of LTspice, and `SDT(x)` is PSpice's too; ngspice-47 has none of them. PSpice's
manual gives `SDT` for the transient only, and LTspice's help does not say what these functions are in an
operating point, or what a delay is before `t` has passed: whether those values agree is not confirmed.

### Elements given by an expression

| Line | Meaning of the expression |
| --- | --- |
| `E1 a b VALUE={<expr>}`, `E1 a b VOL='<expr>'` | the voltage from `a` to `b`, as `V=` of a `B` |
| `G1 a b VALUE={<expr>}`, `G1 a b CUR='<expr>'` | the current from `a` through the source to `b`, as `I=` of a `B` |
| `E1 a b TABLE {<expr>} = (<x0>,<y0>) (<x1>,<y1>) ...`, `G1 ...` | the value at the expression on straight lines through the points, and that of the end points beyond them |
| `E1 a b LAPLACE {<expr>} {<H>}`, `G1 ...` | the expression after a [transfer function](#transfer-functions) H(s) |
| `E1 a b FREQ {<expr>} = (f0,m0,p0) ...`, `G1 ...` | the expression after a transfer function given by its [values at some frequencies](#transfer-functions-from-a-table) |
| `R1 a b R='<expr>'` | the resistance |
| `C1 a b C='<expr>'` | the capacitance dQ/dV at the present voltages: the current is C·dV/dt |
| `C1 a b Q='<expr>'` | the charge: the current is dQ/dt |
| `L1 a b L='<expr>'` | the inductance dΦ/dI: the voltage is L·dI/dt |

```spice
R1 in out R='1k*(1 + 0.1*V(in,out)^2)'      ; a resistor that depends on its voltage
C1 out 0  C='1p + 0.5p*tanh(V(out))' M=2
L1 a b    L='10u/(1 + (I(L1)/0.5)^2)'       ; saturates with its own current
G1 0 out  TABLE {V(ctl)} = (0,0) (1,1m) (2,1.5m)
R2 in out R='0.1*sqrt(1 + HERTZ/1e5)'       ; the skin effect in .AC, 0.1 ohm in .TRAN
```

- `R`, `C` and `L` are of this kind when the expression, in braces or quotes,
  reads `V(...)`, `I(...)`, `TIME` or `HERTZ`; the value needs no name then
  (`R1 a b '1k*(1+V(c))'`). Any other expression is a number, also one of
  [`TEMPER`](#the-temperature-in-a-value).
- All of them are `B` sources to the program: the expression, `TC1`, `TC2`,
  `TEMP`, `DTEMP` and `M` mean what they mean there. `IC=`, `AC=`, `SCALE=` and
  a `.MODEL` card are named in a warning and not used. Such a resistor makes no
  noise, as in ngspice. Beside `R=` it may name its card, `L` and `W`
  (`R1 a b rm l=2u w=1u r='1k*(1+V(a,b))'`), which change nothing, and give no warning.
- Under `UIC` a capacitor starts from the voltages of `.IC`, and an inductor
  without a current.
- Give a capacitor whose charge you know as `Q=`. Over a closed cycle `C=` keeps
  the charge only as well as the time steps follow it.

#### Transfer functions

```spice
E1 out 0 LAPLACE {V(in)} {5*(s/100+1)/(s^2/42000+s/60+1)}    ; a filter
G1 0 out LAPLACE {V(a)-V(b)} = {gm/(1+s*tau)}                 ; the pole of an amplifier
B1 out 0 V=max(-0.5, min(0.5, laplace(V(in),1/(1+s*1u))))     ; inside an expression
```

`laplace(<x>, <H>)` is the output of a filter with the transfer function H(s)
whose input is `<x>`. Every `B` expression may call it; `LAPLACE` of `E` and
`G` is the short form.

- H is a ratio of polynomials of `s`, written with `+`, `-`, `*`, `/`, brackets
  and whole powers, and with numbers, parameters and functions of them. `<x>`
  is any expression.
- The denominator must have at least the numerator's power of `s`; write a
  derivative as `ddt(<x>)`. `exp(-s*T)` is an error: use a
  [`T` element](#elements) for a delay.
- The operating point has the gain H(0). An integrator, `1/s`, has none: it needs
  a feedback loop around it, and the matrix is singular without one. Under
  `.TRAN ... UIC` it starts from 0.
- Each power of `s` in the denominator adds a node, named as `e1#laplace1_1`,
  that the results show. The transient solves them as it does an RC circuit of
  the same response, and `.PZ` finds the poles and zeros.
- ngspice-47 does not read this form of `E` and `G`; its code model `s_xfer` has
  the same response.

#### Transfer functions from a table

```spice
E1 out 0 FREQ {V(in)} = (0,0,0) (1k,-3,-45) (1meg,-60,-90)    ; Hz, dB, degrees
G1 0 out FREQ {V(a)*gm} = MAG RAD (0,1,0) (1meg,0.5,-0.8) DELAY=2n
E2 out 0 FREQ {V(in)} = R_I (0,1,0) (1meg,0.5,-0.5)           ; real and imaginary part
```

`FREQ` gives the output of a filter whose gain and phase are known at some
frequencies, from a measurement or a data sheet. `<expr>` is any expression. The
sign, the brackets and the commas may be left out.

| Word | Meaning of the three numbers |
| --- | --- |
| none, `DB`, `DEG` | frequency [Hz], gain [dB], phase [degrees] |
| `MAG` | the gain as a factor, at least 0 |
| `RAD` | the phase in radians |
| `R_I` | frequency, real part, imaginary part |

- **Between two entries** the gain in dB and the phase are linear in the
  frequency. The phase is taken as written: after −170 write −190 and not 170,
  as the straight line between those passes 0. With `R_I` it takes the shorter
  way. Beside a gain of 0, which has no dB, the gain itself is linear.
- **Outside the table** the value of its end holds, with a warning.
- `DELAY=<t>` adds a delay: it takes 360·f·t degrees off each phase.
- **The operating point** and `.DC` have the real part of the value at 0 Hz.
  Begin the table there, or the first value stands for it, with the warning.
- **`.AC`, `.NOISE` and `.SP`** use the table. `.PZ` is an error, as a table has no
  poles: write the filter with `LAPLACE` for it.
- **`.TRAN`** uses the response in time that belongs to the table
  ([below](#a-table-in-the-transient)).
- The input and the output are the nodes `e1#freq_in` and `e1#freq_out` of the
  results.
- The syntax is that of PSpice's reference manual. ngspice's manual names it for
  AC, but ngspice-47 read none of the lines tried (2026-12-25). Its code model
  `xfer` has the same values at the entries and beyond the ends. Between them its
  real and imaginary parts are linear: with a gain of −3 dB at both entries and
  90 degrees between them it falls to 0.50, where it is 0.71 here.

##### A table in the transient

The transient takes the simplest filter that has the values of the table: the one
with the fewest poles, and a delay where the phase shows one. It advances that
filter without an integration error where the input is straight between two points.

- **It aims at 0.1 % of each value,** or of the largest value where that is out of
  reach. Values below 10<sup>−6</sup> of the largest count less.
- **`DELAY` is the delay of that filter,** and the poles are those of the values
  before it: `(0,1,0) (1g,1,0) DELAY=0.47n` is a pure delay. The phase decides only
  where no filter has the values with this delay, or where another delay needs
  fewer poles, as the entries hold more delay. A `DELAY` that turns the phase of the
  last entry by less than 0.06 degrees is left out, as it changes no value by
  0.1 %.
- **Between the entries it follows the filter,** and not the straight lines of `.AC`. A
  warning names the frequency where the two differ by more than 10 % of the
  largest value. More entries there bring them together.
- **When no such filter exists,** it takes the nearest one to the table with its
  straight lines, of up to 64 poles. Above 1 % of the largest value a warning tells
  the difference, and above 10 % the run stops.
- **Such a table often needs `DELAY`.** A steep filter without a delay, or the same
  phase at every frequency, has an output before its input.
- **A phase within ±180 degrees,** as instruments write it, is read as one that goes
  on. `.AC` still takes the straight line between the values as written, so the
  warning above comes.
- **The start** is the steady state of the operating point, and with `UIC` rest: an
  input of 0 before time 0.
- **The step** is no longer than a delay that has been taken out, so a `DELAY` far
  below the step of `.TRAN` makes the run longer. A corner of the
  input gets a point where it arrives, as on a
  [transmission line](TRANSIENT_ANALYSIS.md#waves-on-transmission-lines).

| Table (run on 2026-12-25) | Poles | Largest difference at the entries, of the largest value |
| --- | --- | --- |
| RC low-pass, 10 entries a decade | 1 | 9·10<sup>−8</sup> |
| Butterworth of order 5 with a delay of 1 ms, 100 a decade | 5, and the delay | 4·10<sup>−7</sup> |
| amplifier of 100 dB with 3 poles, 10 a decade | 3 | 9·10<sup>−8</sup> |
| band-pass of order 2, each value with an error of up to 1 % | 2 | 0.8 % |
| `(0,0,0) (5k,0,0) (6k,-60,0) DELAY=3.2ms`, the example of PSpice's manual | 64 | 5.5 %, with a warning |
| the same without `DELAY` | – | an error |

What PSpice does for the same tables is not confirmed.

### Switches

`S` and `W` are resistances with two values, as in SPICE. A switch is on (`RON`)
while its control, V(nc+) − V(nc−) or the current of `<Vcontrol>`, is above the
upper threshold, and off (`ROFF`) while it is below the lower one.

| Parameter of `SW`, `CSW` | Default | Meaning |
| --- | --- | --- |
| `VT`, `IT` | 0 | Middle of the band [V, A] |
| `VH`, `IH` | 0 | Half the width of the band |
| `RON` | 1 Ω | Resistance when on, above 0 |
| `ROFF` | 1/`GMIN` | Resistance when off, above 0 |

- **Between VT − VH and VT + VH** the switch keeps its state (hysteresis). The
  first solution takes the state of the line there, `OFF` without a word.
- **With a negative `VH`** it changes as the control enters the band from
  either side: on at VT − |VH| on the way up, off at VT + |VH| on the way down.
- **A transient ends a step where a switch turns**, on fixed and on adaptive
  steps, and starts the integration again there, as at a corner of a `PULSE`.
  The extra points lie between those of the grid.
- `.DC` goes from point to point with the state of the switch, so a sweep up and
  one down show the hysteresis. `.OP` and each inner sweep begin with the state
  of the line.
- `.AC` and `.NOISE` see the resistance of the operating point, with its
  thermal noise.

The states of sweeps with positive, zero and negative `VH`, the defaults and
the noise agree with ngspice-47 (run 2026-12-24).

### Parameters of the simpler devices

These are the parameters the parser reads; any other parameter in the
element line or the `.MODEL` card of `D`, `Q`, `Z`, `J` and level-1 `M`, or in
the line of an SCR or a TRIAC, is not used and is named in a warning: a card's
once per card, an element line's once at that line, however many instances of a
subcircuit read it. An instance parameter overrides the model's.

| Element | Parameters (default) |
| --- | --- |
| `D` | [Diode cards](#diode-cards); on the element line `AREA`, `PJ` or `PERIM`, `IS` and `N`, which replace the card's |
| `Q` | [Bipolar cards](#bipolar-cards); on the element line `AREA`, `AREAB` and `AREAC`, and every parameter of the card, which it replaces |
| `M`, level 1 | with a card, the defaults of ngspice-47: `KP` (2e-5 A/V²), `W`, `L` (100 µm), `VTO` or `VTH` on the card and `VTH` on the element line, with the device's sign (0; a positive one makes a depletion PMOS), `GAMMA` (0, the body effect), `PHI` (0.6 V), `LAMBDA` (0), `TNOM` (°C), `TOX` (none; Cox = 3.9 ε₀/`TOX`), `U0` or `UO` (600 cm²/Vs; a card without `KP` takes `KP` = `U0`·Cox when it gives `TOX`), noise `KF` (0), `AF` (1, the exponent of the frequency), as in ngspice-45.2; `TOX` also gives the gate capacitance; see below for it, gate overlaps, bulk junction currents and depletion capacitances. The line's `NMOS` or `PMOS` without a card gives `W` 10 µm, `L` 1 µm and `VTH` ±0.7 V |
| `J` | `NJF` or `PJF`. `LEVEL` is 1, the default, or 2, [the model of Parker and Skellern](#jfet-cards-of-level-2); 0 is level 1, and any other is an error, as in ngspice-47. Level 1 is ngspice's (Shichman and Hodges, in both directions of the channel), as ngspice-45.2 gives it: `VTO` (−2 V, for both polarities), `BETA` (1e-4 A/V²), `LAMBDA` (0), `IS` (1e-14 A) and `N` (1) of each gate junction, with GMIN in parallel, `CGS` and `CGD` (0), depletion capacitances C0/√(1 − V/`PB`) continued linearly above `FC`·`PB`, `PB` (1 V), `FC` (0.5), `RD` and `RS` (0 Ω, resistors in series with the drain and the source, divided by the area), `TNOM` (27 °C), `EG` (1.11 eV, in IS(T) = IS exp((T/TNOM − 1) EG/(N Vt))); with the temperature T, `VTO` moves by `VTOTC`·(T − TNOM), or by −`TCV`·(T − TNOM) on a card without `VTOTC`, `BETA` is `BETA`·1.01^(`BETATCE`·(T − TNOM)), or `BETA`·(T/TNOM)^`BEX` on a card without `BETATCE` (all four 0; one given as 0 counts as given), and `PB`, `CGS` and `CGD` follow the diode's law for VJ and CJO with M = 0.5; `B` sets the doping tail (default 1). `KF` and `AF` set flicker noise. Other parameters trigger a warning ([known issues](../KNOWN_ISSUES.md#device-models)) |
| `Z` | `LEVEL`/`MODEL` (1, the default and the only level, as ngspice-47's: Statz, β v<sub>ov</sub><sup>2</sup>/(1 + B v<sub>ov</sub>) (1 + λ V<sub>DS</sub>) (1 − (1 − α V<sub>DS</sub>/3)<sup>3</sup>) below V<sub>DS</sub> = 3/α; another `LEVEL` is an error; [known issues](../KNOWN_ISSUES.md#device-models)), `BETA` (0.0025), `VTO` (both `NMF` and `PMF` model cards use the N-channel frame, instance overrides use the device sign), `AREA`, `M`, `RD`, `RS`, `LAMBDA` (0), `ALPHA` (2), `B` (0.3), `CGS`, `CGD` (0), `PB` (1 V, above 0.5 V), the defaults of ngspice-45.2, `IS` (model card, 1e-14 A), `CDS` (0), `KF`, `AF`, `EF`, `TNOM` (27 °C) |
| `S` with three nodes | `VBF` (400 V), `IGT` (20 mA), `IH` (10 mA), `IL` (30 mA), `VGT` (1 V), `RON` (0.1 Ω), `VTM` (1.5 V), `DV_DT` (10), `TNOM` (27 °C) |
| `Y` | `VBO` (400 V), `IGT` (20 mA), `IH` (10 mA), `VGT` (1 V), `RON` (0.1 Ω), `VTM` (1.5 V), `DV_DT` or `DVDT` (10), `TNOM` (27 °C) |

- In a Statz MESFET, the gate–source and gate–drain Schottky junctions
  each use `IS × AREA × M` and a parallel conductance of `GMIN × M`.
  Their thermal voltage is fixed at its 27 °C value. DC and transient
  analysis use the junction currents. AC and `.PZ` use their slopes at
  the operating point. Setting `IS=0` leaves the parallel conductance.
- `CGS`, `CGD` and `PB` of the Statz MESFET give the charge of the gate by
  Statz's equation, as in ngspice. `CGS` belongs to the junction with the
  higher voltage, the source's in normal use, and follows its depletion
  layer: it falls to 0 below `VTO`, and above 0.5 V it stays constant. `CGD`
  belongs to the other junction. The two change places smoothly, over
  1/`ALPHA`, around V<sub>DS</sub> = 0.
- The level-1 MOSFET is SPICE's: `Id = KP/2 W/L (VGS − Vth)² (1 + LAMBDA
  VDS)` in saturation and `KP W/L ((VGS − Vth) VDS − VDS²/2) (1 + LAMBDA
  VDS)` in the linear region, with `Vth = VTO + GAMMA (√(PHI − VBS) −
  √PHI)`, and `√PHI − VBS/(2√PHI)` in place of the root for a forward
  biased body, as ngspice-47 gives. Its channel thermal noise is
  4kT (2/3) gm and its flicker noise `KF`·gm²/(Cox·W·L·f<sup>`AF`</sup>),
  ngspice-45.2's by default, with Cox of `TOX` or of 100 nm. Transient analysis
  includes gate overlaps from `CGSO`, `CGDO` and `CGBO`, Meyer's gate
  capacitances when the card gives `TOX` (Cox·W·L shared among source, drain
  and bulk as in level 3), and the bulk junction depletion charges. The bottom capacitances are `CBD` and `CBS`, defaulting
  to `CJ` times `AD` and `AS` respectively. The sidewall capacitances are
  `CJSW` times `PD` and `PS` (checked in the code at `bbf12e0`). With
  temperature, KP, PHI and VTO follow SPICE's level-1 laws through the
  band gap of silicon (KP ∝ (T/TNOM)<sup>−1.5</sup>; PHI(T) and the
  built-in voltage, from which VTO(T) follows). The card can set `TNOM`.
- Since v0.0.1, each level-1 bulk junction uses the card's saturation current `IS` (default 1e-14 A). If the density `JS` (A/m²) and both instance areas `AD` and `AS` (m²) are positive, the drain and source junctions use `JS × AD` and `JS × AS` respectively. If either area is zero or omitted, both use `IS`. The model scales the saturation currents from `TNOM` to the operating temperature and multiplies the physical current by the instance multiplier `M`. Each junction has one parallel `GMIN` shunt independent of `M`. DC and transient analysis evaluate the junction current. AC and `.PZ` use its slope at the operating point.
- An SCR and a TRIAC take parameters only on the element line: `.MODEL` has no
  SCR or TRIAC type, so a model name on their line is an error
  (`Undefined SCR model`, `Undefined TRIAC model`).
- With three terminals, `M` ties the bulk to the source. The parser treats
  a line as four-terminal when its sixth token starts with `NMOS` or
  `PMOS` or names a model of the netlist.

## Models

```text
.MODEL <NAME> <type>(<param>=<value> ...)
.MODEL <NAME> <type> <param>=<value> ...
.MODEL <NAME> AKO:<OTHER> [<type>] (<param>=<value> ...)
```

- `<type>` is `R` (or `RES`), `C`, `L`, `NPN`, `PNP`, `D` (or `DIODE`),
  `NMOS`, `PMOS`, `VDMOS`, `NMF`, `PMF`, `NJF`, `PJF`, `SW`, `CSW` or `LTRA`, or, for `A`
  elements, `ADC_BRIDGE` or `DAC_BRIDGE`, in any case. Any other type is an error.
- Parameter names are not case-sensitive; `NAME = value` with spaces is
  accepted; values may be expressions in braces.
- `AKO:`, "a kind of", is that of PSpice (and of ngspice in its PSpice mode): the card
  has the type and the parameters of the model `<OTHER>`, but for those it gives itself.
  With `.model d1 d(is=1f rs=2)`, the card `.model d2 AKO:d1 (rs=5)` means
  `d(is=1f rs=5)`. The other card is one of the same `.SUBCKT` or a global one, before or
  after this one, and may have an `AKO:` too (`write_out_like_cards`).
- `TNOM` is the temperature in °C at which the model parameters were measured.
  A card's own `TNOM` takes precedence over the top-level `.OPTIONS TNOM`
  wherever the option appears. The default is 27 °C. For example, with
  `.OPTIONS TEMP=80 TNOM=40`, the devices operate at 80 °C and a card
  without `TNOM` supplies parameters measured at 40 °C.
  The `TNOM` of `S`, `Y` and `Z` is read and
  changes nothing in an analysis: these devices have no
  temperature model, and their noise sources take the circuit's
  temperature.
- Model names are compared without regard to case. A `.MODEL` inside a
  `.SUBCKT` is local to that subcircuit's body, and its braces see the
  parameters of each instance. There it hides a model of
  its name from the top level, and is not found outside it; one at the
  top level is seen everywhere. Of two `.MODEL` lines of a name in one
  scope, in any case, the first is used and the second is named in a
  warning, as in ngspice-47.
- A `.MODEL` line applies to the whole netlist: a `D`, `Q`, `M`, `Z`, `J`
  or `A` element may come before its model. An element whose model is not
  defined anywhere is an error
  (`Undefined diode model`, `Undefined BJT model`, `Undefined MESFET
  model`, `Undefined MOSFET model`, `Undefined JFET model`, `Undefined
  bridge model`), given at the element's line. The
  words `NPN`, `PNP`, `NMOS`, `PMOS`, `NMF` and `PMF` on an element line
  name a card when the netlist has one of that name where the line can
  see it, before or after the line, as in ngspice-45.2; without such a
  card they stand for the type with its defaults.

For `NMOS` and `PMOS`, `LEVEL` selects the device; the cards of type `VDMOS` are in
[Power MOSFET cards](#power-mosfet-cards):

| `LEVEL` | Device | Unknown card parameters | Element-line parameters |
| --- | --- | --- | --- |
| 1 (default) | level 1 (square law) | warning, once per card | `KP`, `W`, `L`, `VTH`, `KF`, `AF`, `M`, `AD`, `AS`, `PD`, `PS`, `NRD`, `NRS`. Other names draw a warning. |
| 3 | SPICE level 3 | warning | `W`, `L` (default 100 µm), `M` (default 1), `AD`, `AS`, `PD`, `PS` (default 0), `NRD`, `NRS` (default 1). Others named in a warning. Omitted `RD` and `RS` use `RSH` times the corresponding diffusion square count. |
| 8, 49 | BSIM3v3.3 ([known issues](../KNOWN_ISSUES.md#device-models); a model card with another `VERSION` gives a warning) | warning, once per card | `W`, `L` (5 µm), `M`, `AS`, `AD`, `PS`, `PD` (0), `NRD`, `NRS` (1); others named in a warning |
| 14, 54 | BSIM4 (a model card with a `VERSION` other than 4.8.3 or 4.83 gives a warning) | warning, once per card | `W` (the width of all `NF` fingers), `L` (5 µm), `NF`, `MIN`, `M`, `AS`, `AD`, `PS`, `PD`, `NRD`, `NRS`, `SA`, `SB`, `SD`, `SC`, `SCA`, `SCB`, `SCC`, `DELVTO`, `MULU0` ([layout](#layout-of-bsim4-transistors)), `GEOMOD`, `RGEOMOD`, `RGATEMOD`, `NGCON`, `XGW`, `RBODYMOD`, `RBPB`, `RBPS`, `RBPD`, `RBSB`, `RBDB` ([resistances](#gate-and-substrate-resistances-of-bsim4)), `TRNQSMOD`, `ACNQSMOD` ([delay](#the-delay-of-bsim4s-channel-charge)), `MULT_I`, `MULT_Q` (scales all charges and capacitances), `MULT_FN`; others named in a warning |
| 10 | SiC MOSFET | warning | all, by name |
| 11 | GaN HEMT (`VTO` with the device's sign, as for the other levels: −2 V for N and +2 V for P by default; `KT1`, `KT2` move the threshold of the N-like voltages; above `VBD` the drain adds 1 mS × (V<sub>DS</sub> − `VBD`), with the channel on or off) | warning | all, by name |
| 12 | FinFET | warning | `L` only; others named in a warning |
| 20 | a simple VDMOS; the model of ngspice and LTspice has [cards of its own](#power-mosfet-cards) | warning | all, by name |
| 21 | IGBT (`M` terminals are collector, gate, emitter; in the transient the collector carries the larger of the channel current and the stored-carrier current, which follows the channel current with the lifetime `TAU`, so it decays as exp(−t/`TAU`) after a turn-off) | warning | all, by name |

Any other `LEVEL` is an error at the `.MODEL` line, as in ngspice-47,
and so are `LEVEL=9`, ngspice's MOS9, and `LEVEL=4`, its BSIM1, which
this program does not have.
At level 12, other names on the element line, `AD`, `AS`,
`PD`, `PS`, `NRD`, `NRS` and `M` among them, are named in a warning and
not used.

The parameter names of levels 3, 8/49 and 14/54 follow the respective
Berkeley model manuals. Level 3 computes SPICE's level 3 equations with
TOX, NSUB, NSS, TPG, XJ, LD, WD, VTO, PHI, GAMMA, UO, KP, THETA, VMAX,
ETA, KAPPA, DELTA and NFS; PHI, GAMMA and VTO that the card does not give
follow from NSUB (and TPG, NSS). As in SPICE, RD and RS of a level 3
card, when positive, lie between the drain and the source and the
internal nodes `<name>#drain` and `<name>#source`, where the channel is.
Its channel noise has the formulas of level 1, with KF (0) and AF (1) of
the card and the effective W and L. M on the element line stands for M
devices in parallel: the currents, the capacitances, the noise powers and
the conductances of RD and RS are M times those of one, and the `GMIN` of
the junctions stays. LAMBDA on a level 3 card is named in a warning and
not used ([known issues](../KNOWN_ISSUES.md#netlist-input)).

Each bulk junction of a level 3 MOSFET has a diode and depletion charge.
The saturation current is `JS × AD` or `JS × AS` when `JS`, `AD` and `AS`
are all positive, and `IS` (default 1e-14 A) for both otherwise. The bottom
capacitance is `CBD` or `CBS`, or without them `CJ × AD` or `CJ × AS`. The
sidewall adds `CJSW × PD` or `CJSW × PS` to either. `PB` (0.8 V), `MJ`
(0.5), `MJSW` (0.33; 0.5 at level 1) and `FC` (0.5) shape them. The
currents and capacitances follow the temperature from `TNOM`. The gate has
Meyer's capacitances from `TOX` (default 100 nm), W and L, and the overlaps
`CGSO`, `CGDO` and `CGBO`.

The parameter
lists are in `parse_mosfet_device` in `src/parser/semiconductors.cpp`, and
for BSIM4 in `bsim4_params_from_model` in
`src/devices/mosfet_bsim4_params.cpp`. Levels 10, 11, 12, 20 and 21 start
from the device's own defaults, those of its polarity, and take the
parameters of the card and then of the element line by name.

### What each device model includes

Every device takes part in the operating point, the DC sweep, the transient
and AC. The table shows what it contributes beyond its DC current. "—"
means nothing. [Device models in pictures](DEVICE_MODELS.md) shows the curves. The table was made by running each
device in a small circuit and reading its class; the last two columns were run again with v0.0.3 on 2026-12-26.

| Device | Charge or capacitance | Noise | Follows temperature | Parameters in `.SENS` | `.PZ` |
| --- | --- | --- | --- | --- | --- |
| `R` | — | thermal, flicker by `KF` | yes, by `TC1`, `TC2` and `TCE` | resistance | yes |
| `C`, `L` | the element itself | — | yes, by `TC1` and `TC2` | capacitance, inductance (AC) | yes |
| `K` | coupled flux | — | — | — | yes |
| `V`, `I` | — | — | — | `DC`, and in AC `ACMAG`, `ACPHASE` | yes |
| `E`, `F`, `G`, `H` | — | — | — | — | yes |
| `B` | — | — | — | — | yes |
| `D` | junction (`CJO`), sidewall (`CJP`), diffusion (`TT`) | shot, flicker, thermal of `RS` | yes | `IS`, `N`, `CJ0` | yes |
| `Q` | junctions, transit charge, excess phase, the layer of the quasi-saturation (`QCO`) | shot, flicker, thermal of the resistances | yes | `IS`, `BF`, `NF`, `BR`, `NR`, `VAF`, `VAR`, `IKF`, `IKR`; `RCO`, `VO` and `GAMMA` of `<name>#rco` | yes |
| `J` level 1 | both gate junctions | channel thermal, flicker | junctions always, `VTO` and `BETA` by their coefficients | — | yes |
| `J` level 2 | a gate charge of `CGS` and `CGD`, a constant `CDS`; the averages over `TAUG` and `TAUD` | channel thermal, flicker | the junctions | — | yes |
| `Z` | the gate charge of `CGS`, `CGD` and `PB`, a constant `CDS` | channel thermal, flicker | no | `VTO`, `BETA`, `ALPHA`, `LAMBDA`, `VP`, `CGS`, `CGD`, `CDS` | yes |
| `M` level 1 | gate (Meyer, with `TOX`), gate overlaps, bulk junctions | channel thermal, flicker | yes | `VTO`, `KP`, `W`, `L` | yes |
| `M` level 3 | gate (Meyer), gate overlaps, bulk junctions | channel thermal, flicker | yes | `VTO`, `UO`, `W`, `L`, `GAMMA`, `THETA` | yes |
| `M` BSIM3 | terminal charges, overlaps, fringes, junctions | channel thermal, flicker | yes | `VTH0`, `U0`, `TOX`, `VSAT`, `W`, `L` | yes |
| `M` BSIM4 | terminal charges, overlaps, fringes, junctions | channel thermal, flicker, induced gate, shot of the gate tunnelling | yes | — | yes |
| `M` SiC MOSFET | gate overlaps `CGSO`, `CGDO` | channel thermal, flicker | yes | `VTO`, `KP`, `W`, `L`, `THETA`, `RDRIFT` | yes |
| `M` GaN HEMT | constant `CGS`, `CGD`, `CDS` | channel thermal, flicker | yes | `vth`, `beta`, `lambda` | yes |
| `M` FinFET | constant `CGS`, `CGD` | channel thermal, flicker | threshold and mobility | `VTH`, `HFIN`, `U0` | yes |
| `M` with a `VDMOS` card | `CGS`, `CGD` between `CGDMAX` and `CGDMIN`, those of the body diode | channel thermal, flicker, thermal of the resistances, shot of the body diode | yes | `VTO`, `KP`, `LAMBDA`, `THETA`, `MTRIODE`, `KSUBTHRES`; `RD`, `RQ` and `VQ` of `<name>#rd`; those of `<name>#body` | yes |
| `M` VDMOS, `LEVEL=20` | `CGS`, `CDS`, and a `CGD` between `CGDMAX` and `CGDMIN` | channel thermal, flicker | yes | `VTO`, `KP`, `RDS`, `VBD`, `LAMBDA` | yes |
| `M` IGBT | `CGE`, `CCE`, stored-carrier current | channel thermal, flicker | yes | `VGE_TH`, `KP`, `AREA`, `VCE_SAT`, `TAU` | yes |
| `S`, `W` switches | — (the state is their history) | thermal of the present resistance | no | `RON`, `ROFF` | yes |
| `S` (SCR), `Y` | — (the latch is their history) | thermal of `RON` when on | no | `RON`, `IGT`, `IH`, `VBF` or `VBO` | yes |
| `T`, `O` | delay of the line | — | — | — | no |

A series resistance that a card sets, such as `RS` of a diode, is a
resistor of its own, `<name>#rs`, with its own noise and `.SENS` row.
`.SENS` leaves out a parameter whose value is 0. Which integration formula
each charge follows is in the [device table](TRANSIENT_ANALYSIS.md#device-model-limits),
and how far each model can be trusted in
[KNOWN_ISSUES](../KNOWN_ISSUES.md#device-models).

### Diode cards

A `D` card without parameters is an ideal junction of 10<sup>−14</sup> A. The
names, their defaults and the equations are those of ngspice (section 7.2 of
its manual); five more come from PSpice.
[Diodes in ngspice and PSpice](#diodes-in-ngspice-and-pspice) lists where the
three programs differ.

![Left: forward current of a card with ISR, IS, IKF and RS, four regions of different slope, against the straight line of IS alone. Right: reverse current with the breakdown at −12 V, and with the leakage of IBVL and of JTUN added.](figures/device-diode-regions.svg)

| Part | Parameters (default) |
| --- | --- |
| Ideal diode | `IS` or `JS` (1e-14 A), `N` (1) |
| Recombination, at low forward voltage; in reverse, the leakage | `ISR` (0 A), `NR` (2), with `VJ` and `M` |
| High injection, at high current | `IKF` or `IK` (none), forward; `IKR` (none), reverse |
| Series resistance | `RS` (0 Ω) |
| Breakdown | `BV`, `VB`, `VRB` or `VAR` (none), `IBV` or `IB` (1 mA), `NBV` or `NZ` (`N`); PSpice's soft knee before it, `IBVL` (0 A), `NBVL` (1) |
| Tunnelling | `JTUN` (0 A), `NTUN` (30) |
| Junction capacitance | `CJO`, `CJ0` or `CJ` (0 F), `VJ` or `PB` (1 V), `M` or `MJ` (0.5), `FC` (0.5, below 1) |
| Diffusion charge | `TT` (0 s), `VP` (0, at most 1) for a soft recovery |
| Sidewall, by the perimeter `PJ` | `JSW` or `ISW` (0 A), `NS` (`N`), `IKP` (none), `JTUNSW` (0 A), `RSW` (0 Ω), `CJP` or `CJSW` (0 F), `PHP` or `VJSW` (1 V), `MJSW` (0.33), `FCS` (0.5, below 1) |
| Size | `AREA` (1), `PJ` (0), for elements whose line gives none; `LEVEL=3` with `XW` (0 m), [below](#diodes-by-width-and-length) |
| Noise | `KF` (0), `AF` (1) |
| Temperature | `TNOM` or `TREF` (27 °C); the others [below](#diode-temperature) |

The current of the junction at the voltage V is

> I<sub>0</sub> = `IS` (e<sup>V/(N·Vt)</sup> − 1)
> + `ISR` (e<sup>V/(NR·Vt)</sup> − 1) ((1 − V/`VJ`)² + 0.005)<sup>M/2</sup>
> − `IBV` e<sup>−(BV + V)/(NBV·Vt)</sup> − `IBVL` e<sup>−(BV + V)/(NBVL·Vt)</sup>
> − `JTUN` (e<sup>−V/(NTUN·Vt)</sup> − 1)
>
> I = I<sub>0</sub> / (1 + √(|I<sub>0</sub>|/IK)), with `IKF` as IK for I<sub>0</sub> above 0 and `IKR` below

- **A term is there when its parameter is.** An `IKF`, `IKR`, `IKP` or `BV` of 0
  means none. `IBV` = 0 is taken as 1 mA.
- **The charge** is that of the depletion layer plus `TT`·I. The junction
  capacitance is `CJO`·(1 − V/`VJ`)<sup>−`M`</sup> below `FC`·`VJ`, and from
  there on the straight line that leaves that curve with its slope.
- **Soft recovery.** With `VP` and `TT` above 0 the diffusion charge Q follows the
  current with a delay: Q + `VP`·`TT` dQ/dt = `TT`·I, and the diode carries
  I + (1 − `VP`) dQ/dt in place of I + `TT` dI/dt (K. J. Tseng and S. Pan, Electronics Letters 32,
  1996, as in ngspice). After the diode has turned off, its reverse current falls with the
  time constant `VP`·`TT`. The internal node `<name>#qp` has the voltage Q/`TT`, 1 V
  for 1 A. [Figure](DEVICE_MODELS.md#diode)
- **`RS`** lies between the anode and the internal node `<name>#internal`, as in
  SPICE, and the junction between that node and the cathode.
- **The sidewall** has the same equations with its own parameters, without
  recombination, breakdown and `TT`. Its current and charge add to those of the bottom.
  With `RSW` it is a diode of its own, `<name>#sw`, behind the resistor
  `<name>#rsw`, from the same anode to the same cathode.
- **`GMIN`** (10<sup>−12</sup> S by default) is in parallel with the junction in
  every analysis.
- **The noise** is the shot noise 2q·|I| and the flicker noise
  `KF`·|I|<sup>`AF`</sup>/f, with I the current through the junction and its
  GMIN, in either direction.

`AREA` multiplies `IS`, `ISR`, `IKF`, `IKR`, `IBV`, `IBVL`, `JTUN` and `CJO` and
divides `RS`. `PJ` does the same to `JSW`, `IKP`, `JTUNSW` and `CJP`, and to
`RSW`. A sidewall needs a `PJ`, on the line or on the card.

<a id="diodes-by-width-and-length"></a>
**By width and length.** With `LEVEL=3` on the card, `W` and `L` of the line give both,
in place of `AREA` and `PJ`:

| Value | From `W`, `L` and the card's `XW` |
| --- | --- |
| area | (`W` + `XW`)(`L` + `XW`) |
| perimeter | 2 (`W` + `L` + 2 `XW`) |

`D1 a 0 DX W=2u L=3u` with `.MODEL DX D(LEVEL=3 IS=1m)` has an `IS` of 6 fA. Without `W`
and `L` it is the diode of level 1. The overlap capacitances of ngspice's level 3 (`LM`, `WM`,
`LP`, `WP`, `XOM`, `XOI`, `XM`, `XP`) are named in a warning and not used.

```spice
Regions of a diode
V1 a 0 0
D1 a 0 DM AREA=2 PJ=6
.model DM D(IS=1e-14 ISR=1e-10 NR=2 IKF=1m RS=0.5 BV=12 IBV=1m NBV=2
+           CJO=2p VJ=0.7 M=0.4 JSW=1e-15 CJSW=0.2p)
.dc V1 -12.5 1 0.05
.end
```

#### Diode temperature

With ΔT = T − `TNOM`:

| Quantity | Law | Parameters (default) |
| --- | --- | --- |
| `IS`, `JSW`, `ISR` | × (T/`TNOM`)<sup>XTI/n</sup> e<sup>(T/TNOM − 1)·EG/(n·Vt)</sup>, with n = `N`, `NS` or `NR` | `XTI` (3), `EG` (1.11 eV) |
| `JTUN`, `JTUNSW` | the same with `XTITUN` for `XTI`, `KEG`·`EG` for `EG` and n = `NTUN` | `XTITUN` (3), `KEG` (1) |
| `VJ`, `PHP`, `CJO`, `CJP` | SPICE's, with the band gap of silicon, whatever `EG` is | |
| the same with `TLEVC=1` | `VJ` − `TPB`·ΔT, `CJO` (1 + `CTA`·ΔT); `PHP` − `TPHP`·ΔT, `CJP` (1 + `CTP`·ΔT) | `TPB` or `TVJ`, `CTA` or `CTC`, `TPHP`, `CTP` (0) |
| `RS`, `RSW` | × (1 + `TRS1`·ΔT + `TRS2`·ΔT²) | `TRS1` or `TRS`, `TRS2` (0) |
| `M` | × (1 + `TM1`·ΔT + `TM2`·ΔT²) | `TM1`, `TM2` (0) |
| `TT` | × (1 + `TTT1`·ΔT + `TTT2`·ΔT²) | `TTT1`, `TTT2` (0) |
| `BV` | `BV` (1 + `TBV1`·ΔT + `TBV2`·ΔT²) − `TCV`·ΔT; with `TLEV` 1 or 2, `TCV`·`BV`·ΔT is taken off | `TBV1`, `TBV2` (PSpice's), `TCV` (0) |
| `IKF` | × (1 + `TIKF`·ΔT) | `TIKF` (PSpice's, 0) |

With `TLEV=2` the card has its own band gap, `EG` − `GAP1`·T²/(T + `GAP2`)
(1.16 eV, 7.02e-4 eV/K, 1108 K), which the saturation currents, `VJ` and `CJO`
follow.

#### Diodes in ngspice and PSpice

ngspice-47 and kirimaspice agree within 3·10<sup>−5</sup> on the current, the
conductance and the capacitance of 34 cards from −12 to 0.95 V at 27 and 85 °C
(run 2026-12-25), but for these cases:

| Case | kirimaspice | ngspice-47 |
| --- | --- | --- |
| `IS` below −3 `N`·Vt | the exponential | an approximation, up to 0.4 % off, with another slope |
| `ISR` in reverse | grows with the depletion layer, as PSpice's does | stays at its value at −3 `N`·Vt |
| `ISR` in AC | the slope of the current | a slope without the factor 1/`VJ` |
| `IKR` | acts from 0 V on | acts below −3 `N`·Vt only, with a step there |
| `IBV` with `AREA` | `IBV`·`AREA`, as in ngspice's manual | `IBV` for every area |
| `IBV` below `IS`·`BV`/Vt, or 0 | `IBV` at −`BV`; 1 mA for 0 | the saturation current at −`BV` |
| `TBV1` | PSpice's: above 0 it raises `BV` | another name of `TCV`: above 0 it lowers `BV` |
| `TBV2`, `TIKF`, `IBVL`, `NBVL` | PSpice's | not used |
| `JSW` without `NS` | `NS` = `N` everywhere | `N` in the current, 1 in its temperature law; with `RSW`, 1 in both |
| `JSW` without `NS` and `RSW`, with `BV` | `IBV` at −`BV` | the sidewall's part of it is lost |
| `JTUNSW` with `RSW` | the voltage behind `RSW` | the voltage behind `RS` |
| `TLEV=2` with `GAP1` or `GAP2` | `CJO` by equation 7.14 of its manual | the band gap of silicon in one place |
| `.DISTO` with `VP` | the Fourier components of a transient with a small signal | other values; without `VP` the two agree |

PSpice's equations are those of its Reference Guide (OrCAD, section "Diode");
the program itself was not run. A card written for it gives other currents here, as in ngspice, where

- **it has an `IKF`.** PSpice multiplies the current of `IS` by
  √(`IKF`/(`IKF` + I)): 71 % is left at I = `IKF`, and 50 % here.
- **it gives `BV` without `IBV` or `NBV`.** PSpice's defaults are 10<sup>−10</sup> A
  and 1, those here 1 mA and `N`.

`RTH0` and `CTH0` act with `THERMAL` on the element line
([Self-heating](#self-heating-of-power-devices)). The limits `FV_MAX`,
`BV_MAX`, `ID_MAX`, `PD_MAX` and `TE_MAX`, and `LEVEL=3` with its layout
parameters are not implemented. The program names them in a warning and does
not use them.

#### Diodes of straight lines

A `D` card with `RON`, `ROFF`, `VFWD`, `VREV` or `RREV` is not a junction but three
straight lines, as in LTspice and in ngspice's code model `sidiode`:

```spice
Half-wave rectifier
V1 in 0 SIN(0 10 50)
D1 in out DM
R1 out 0 100
.model DM D(Ron=0.1 Roff=1Meg Vfwd=0.5 Epsilon=0.1)
.tran 50u 40m
.end
```

| Parameter | Meaning | Default |
| --- | --- | --- |
| `RON` | resistance of the diode when it conducts | 1 Ω |
| `ROFF` | resistance when it is off | 1/`GMIN` |
| `VFWD` | forward voltage from which it conducts | 0 V |
| `VREV` | breakdown voltage, a positive number | no breakdown |
| `RREV` | resistance in the breakdown | `RON` |
| `ILIMIT`, `REVILIMIT` | largest forward and breakdown current | no limit |
| `EPSILON`, `REVEPSILON` | width of the transition from off to on, and to the breakdown | 0 V |

The current at the voltage V is

> I = V/`ROFF` + f(V − `VFWD`) − f<sub>rev</sub>(−V − `VREV`)

With g = 1/`RON` − 1/`ROFF` and ε = `EPSILON`, f(x) is 0 for x below 0, g·x²/(2ε) up to ε
and g·(x − ε/2) from there on. A limit makes it `ILIMIT`·tanh(f/`ILIMIT`). f<sub>rev</sub> has
`RREV`, `REVEPSILON` and `REVILIMIT` in the same places.
[Figure](DEVICE_MODELS.md#diode)

- The diode has no capacitance, no temperature and no noise. `.OP` and `@d1[id]` give
  `id`, `vd` and `gd`.
- `M` counts diodes in parallel. `AREA`, `THERMAL` (an error) and the parameters of a junction on
  the same card do not act; a warning names them.
- LTspice was not run. Its help describes the parabola and the tanh without their
  equations, so the current within the transition and near a limit may differ there.
- In ngspice-47 (run 2026-12-25) the parabola begins at `VFWD` too. Behind it the current jumps to
  the line through `VFWD`, with `RON` = 0.1 Ω and `EPSILON` = 0.2 V from 1 A to 2 A; here it goes on without a
  step. `sidiode` has `ROFF` = `RON` as the default.

### Bipolar cards

`NPN` and `PNP` cards are of SPICE's Gummel–Poon model. The names, their
defaults and the equations are those of ngspice (section 7.3.3 of its manual),
and those of PSpice for the quasi-saturation.
[Bipolar transistors in ngspice and PSpice](#bipolar-transistors-in-ngspice-and-pspice)
lists where the three programs differ.

![Left: collector current over the collector voltage for four base currents; with RCO the curves rise slowly over up to 4 V, without it they are flat from 0.3 V on. Right: current gain over the collector current for NKF 0.35, 0.5 and 0.65, falling above IKF.](figures/device-bjt-quasi-saturation.svg)

| Part | Parameters (default) |
| --- | --- |
| Transport current | `IS` (1e-16 A), `NF` or `N` (1), `NR` (1); `IBE` and `IBC`, which replace `IS` in the base–emitter and the base–collector junction and act only together |
| Base current | `BF` (100), `BR` (1); recombination `ISE` (0 A), `NE` (1.5), `ISC` (0 A), `NC` (2), or `C2`, `C4` as multiples of `IS` |
| Early effect | `VAF` or `VA`, `VAR` or `VB` (infinite) |
| High injection | `IKF` or `IK`, `IKR` (infinite), `NKF` or `NK` (0.5) |
| Quasi-saturation, with `RCO` | `RCO` (none), `VO` (10 V), `GAMMA` (1e-11), `QCO` (0 C) |
| Resistances | `RC`, `RE` (0 Ω); `RB` (0 Ω), `RBM` (`RB`), `IRB` (infinite) |
| Junction capacitances | `CJE` (0 F), `VJE` or `PE` (0.75 V), `MJE` or `ME` (0.33); `CJC` (0 F), `VJC` or `PC` (0.75 V), `MJC` or `MC` (0.33); `XCJC` (1), the part of `CJC` at the inner end of `RB`; `FC` (0.5, at most 0.9999) |
| Transit times | `TF`, `TR` (0 s); `XTF`, `ITF` (0), `VTF` (infinite); `PTF` (0°) |
| Substrate junction | `ISS` (0 A), `NS` (1), `CJS`, `CCS` or `CSUB` (0 F), `VJS` or `PS` (0.75 V), `MJS` or `MS` (0); `SUBS`: 1 vertical, at the collector, −1 lateral, at the base (`NPN` 1, `PNP` −1) |
| Noise | `KF` (0), `AF` (1), `FF` (1) |
| Temperature | `TNOM` or `TREF` (27 °C); the others [below](#bipolar-temperature) |

With I<sub>F</sub> = `IBE` (e<sup>Vbe/(NF·Vt)</sup> − 1) and
I<sub>R</sub> = `IBC` (e<sup>Vbc/(NR·Vt)</sup> − 1), both of `IS` on a card
without `IBE` and `IBC`:

> I<sub>C</sub> = (I<sub>F</sub> − I<sub>R</sub>)/q<sub>b</sub>
> − I<sub>R</sub>/`BR` − `ISC` (e<sup>Vbc/(NC·Vt)</sup> − 1)
>
> I<sub>B</sub> = I<sub>F</sub>/`BF` + `ISE` (e<sup>Vbe/(NE·Vt)</sup> − 1)
> + I<sub>R</sub>/`BR` + `ISC` (e<sup>Vbc/(NC·Vt)</sup> − 1)
>
> q<sub>b</sub> = (1 + (1 + 4 (I<sub>F</sub>/`IKF` + I<sub>R</sub>/`IKR`))<sup>`NKF`</sup>)
> / (2 (1 − Vbc/`VAF` − Vbe/`VAR`))

- **`RC` and `RE`** lie between the terminals and the internal nodes
  `<name>#collector` and `<name>#emitter`, and `RB` between the base and
  `<name>#base`. `RB` falls to `RBM` at high current: with 1/q<sub>b</sub>, or
  by the crowding of the emitter when `IRB` is given.
- **Quasi-saturation.** At high current the voltage over the lightly doped
  layer of the collector saturates the inner transistor while the collector
  voltage is still some volts. With a positive `RCO` this layer lies between
  `RC` and `<name>#collector`, as the element `<name>#rco`; the node on its
  outer side is `<name>#collcx`. With
  K(v) = √(1 + `GAMMA` e<sup>v/Vt</sup>), Vbw the voltage from the inner base to that
  node and V = Vbc − Vbw its current is

> I = (V + Vt (K(Vbc) − K(Vbw) − ln((1 + K(Vbc))/(1 + K(Vbw))))) / (`RCO` (1 + |V|/`VO`))

  and at its two ends lie the charges `QCO`·(K(Vbc) − 1) and
  `QCO`·(K(Vbw) − 1). The layer has no noise of its own, as in ngspice and
  PSpice.
- **`GMIN`** (10<sup>−12</sup> S by default) is in parallel with each junction,
  that of the substrate included. A transistor of three terminals has its
  substrate at ground.
- **The areas.** `AREA` multiplies the currents and the capacitances and divides
  the resistances. `AREAB` and `AREAC` of the element line (each `AREA` when it
  is not given) replace it in two places: `IBC`, `ISC` and `CJC` have `AREAB` in a
  vertical transistor and `AREAC` in a lateral one, and `CJS`, and beside `IBE` and
  `IBC` also `ISS`, the other of the two. `RCO` and `QCO` have `AREA`.

```spice
A power transistor in quasi-saturation
VC c 0 0
IB 0 b 0.9m
Q1 c b 0 QP
.model QP NPN(IS=1e-14 BF=100 VAF=100 IKF=0.5 ISE=1e-13 NE=1.6 RC=0.2
+             RCO=25 VO=8 GAMMA=1e-8)
.dc VC 0 10 0.1
.end
```

#### Bipolar temperature

With ΔT = T − `TNOM`, r = T/`TNOM` and f = (r − 1)·`EG`/Vt + `XTI` ln r:

| Quantity | Law | Parameters (default) |
| --- | --- | --- |
| `IS`, `ISS` | × e<sup>f</sup> | `EG` (1.11 eV), `XTI` (3) |
| `IBE`, `IBC` | × e<sup>f/NF</sup>, e<sup>f/NR</sup> | |
| `ISE`, `ISC` | × e<sup>f/NE</sup>/b, e<sup>f/NC</sup>/b | |
| `BF`, `BR` | × b, with b = r<sup>XTB</sup>, or 1 + `XTB`·ΔT with `TLEV=1`; with `TBF1` or `TBF2`, or `TBR1` or `TBR2`, those instead | `XTB` (0), `TLEV` (0) |
| the currents with `TLEV=3` | `IS`<sup>1 + TIS1·ΔT + TIS2·ΔT²</sup> with the number of `IS` in A, and so on; b = 1 | `TIS1`, `TIS2` (also for `IBE` and `IBC`), `TISE1`, `TISE2`, `TISC1`, `TISC2`, `TISS1`, `TISS2` (0) |
| `VJE`, `VJC`, `VJS`, `CJE`, `CJC`, `CJS` | SPICE's, with the band gap of silicon | |
| the same with `TLEVC=1` | `VJE` − `TVJE`·ΔT, `CJE` (1 + `CTE`·ΔT), and so on | `TVJE`, `TVJC`, `TVJS`, `CTE`, `CTC`, `CTS` (0) |
| `RCO`, `VO`, `GAMMA` with `QUASIMOD=1` | × r<sup>CN</sup>, r<sup>CN − D</sup>, r³ e<sup>(r − 1)·VG/Vt</sup> | `CN` (`NPN` 2.42, `PNP` 2.2), `D` (0.87, 0.52), `VG` (1.206 V), `QUASIMOD` (0) |

Each of these parameters is multiplied by 1 + T1·ΔT + T2·ΔT², with T1 and T2
its two coefficients (0): `BF` (`TBF1`, `TBF2`), `BR` (`TBR1`, `TBR2`), `VAF` (`TVAF1`,
`TVAF2`), `VAR` (`TVAR1`, `TVAR2`), `IKF` (`TIKF1`, `TIKF2`), `IKR` (`TIKR1`,
`TIKR2`), `NF` (`TNF1`, `TNF2`), `NR` (`TNR1`, `TNR2`), `NE` (`TNE1`, `TNE2`), `NC`
(`TNC1`, `TNC2`), `NS` (`TNS1`, `TNS2`), `RB` (`TRB1` or `TRB`, `TRB2`), `RBM` (`TRM1` or
`TRBM1`, `TRM2` or `TRBM2`), `IRB` (`TIRB1`, `TIRB2`), `RE` (`TRE1` or `TRE`,
`TRE2`), `RC` (`TRC1` or `TRC`, `TRC2`), `TF` (`TTF1`, `TTF2`), `ITF` (`TITF1`,
`TITF2`), `TR` (`TTR1`, `TTR2`), `MJE` (`TMJE1`, `TMJE2`), `MJC` (`TMJC1`, `TMJC2`)
and `MJS` (`TMJS1`, `TMJS2`). A temperature at which one of them is not above 0 any more
is an error.

#### Bipolar transistors in ngspice and PSpice

ngspice-47 and kirimaspice agree within 10<sup>−4</sup> on the DC and the AC
currents (1 MHz) of 33 cards, `NPN` and `PNP`, at 14 bias points and at 27 and
85 °C (run 2026-12-25). An AC current that is left where larger ones cancel
differs by up to 0.7 %. These cases differ by more:

| Case | kirimaspice | ngspice-47 |
| --- | --- | --- |
| `AREA` on a card without `IBC` | `IS`·`AREA` in both junctions | `IS`·`AREA`·`AREAB` in the base–collector junction (`AREAC` in a lateral one): four times the current for `AREA=2` |
| `ISS(T)` on a card with `IBE` and `IBC` | × e<sup>f</sup> | × e<sup>f/NR</sup> |
| AC, noise, `.TF` and poles with an `RBM` other than `RB` | the slope of the DC current, which has that of the base resistance | without the slope of the base resistance, against the slope of its own DC current ([example](../KNOWN_ISSUES.md)) |
| `RCO` and `QCO` with `AREA` | `RCO`/`AREA`, as in its manual, and `QCO`·`AREA`, as in PSpice | the values of the card for every area |
| the layer of `RCO` with a current towards the collector terminal | the same equation as in the other direction, as PSpice's | `RCO` alone, without a charge; the charge jumps where the current changes its sign |
| AC with `RCO` | the slope of the DC current | another one: 14 % more at 85 °C in one case, against the slope of its own DC current |
| the transient with `QCO` | | stopped with "Timestep too small" in the switching stage that was tried; without `QCO` the two agree |
| `VO` with `QUASIMOD=1` | × r<sup>CN − D</sup>, as PSpice's | × r<sup>D</sup> |
| `GAMMA` with `QUASIMOD=1` | × r³ …, as PSpice's | × r<sup>XTI</sup> … |

PSpice's equations are those of its Reference Guide (OrCAD, section "Bipolar
transistor"); the program itself was not run. A card written for it differs in
these points:

- **A `PNP` of PSpice is vertical,** with its substrate junction at the
  collector. Here and in ngspice it is lateral: write `SUBS=1` on its card. PSpice's type
  `LPNP`, the lateral one, is `PNP` here.
- `ISE` and `ISC` above 1 are multiples of `IS` in PSpice. Here they are
  amperes; `C2` and `C4` are the multiples.
- `XCJC2` and `XCJS` are not implemented. The program names them in a warning
  and does not use them.

`LEVEL` is 1 or 2, which are the same model, as in ngspice-47; any other is an
error. VBIC (`LEVEL` 4 and 9) and HICUM (`LEVEL=8`) are not implemented.

### JFET cards of level 2

An `NJF` or `PJF` card with `LEVEL=2` has the model of A. E. Parker and D. J. Skellern (IEEE Transactions on Microwave
Theory and Techniques 45, 1997), made for GaAs MESFETs and for JFETs. Beyond level 1 it has

- an exponent of its own for the current in saturation (`Q`) and in the linear region (`P`), and a smooth knee between them (`Z`);
- the saturation of the carriers' velocity (`XI`, `MXI`);
- a current that falls exponentially below `VTO` (`VST`, `MVST`);
- a threshold that moves with the voltages of the gate, for slow signals in another way than for fast ones (`LFGAM`,
  `HFGAM`, `TAUG` and those related);
- a current that falls as the power heats the channel (`DELTA`, `TAUD`).

The output conductance of a GaAs transistor is higher for fast signals than for slow ones. `TAUG` sets where it changes:

```spice
Output conductance of a JFET with a slow threshold
VD d 0 DC 5 AC 1
VG g 0 -1
J1 d g 0 jp
.model jp NJF(LEVEL=2 VTO=-2 BETA=1m Q=1.8 LAMBDA=0.01 LFGAM=0.02 HFGAM=0.08 TAUG=10u)
.op
.ac dec 1 100 10meg
.print ac ir(VD)
.end
```

The drain current is 1.287 mA. The output conductance is 0.054 mS at 100 Hz, as `gds` of the operating point says,
0.089 mS at 10 kHz and 0.178 mS at 1 MHz. ngspice-47 gives the same (run 2026-12-27).

| Parameters | Default | Meaning |
| --- | --- | --- |
| `BETA`, `VTO` or `VT0`, `LAMBDA` | 1e-4 A/V<sup>Q</sup>, −2 V, 0 | As in level 1; `VTO` has the sign of an N channel for both polarities |
| `Q`, `P` | 2, 2 | The exponents of the saturated current and of the linear region |
| `VBI` or `PB` | 1 V | The potential of the gate junctions, which the channel reads too |
| `Z` | 1 | The width of the knee between the linear region and saturation; 0 makes it sharp |
| `XI`, `MXI` | 1000, 0 | The saturation of the velocity. A small `XI` lowers the voltage of the knee |
| `VST`, `MVST` | 0 V, 0 1/V | The slope of the current below `VTO`, and how it changes with V<sub>DS</sub>. With `VST=0` the current ends at `VTO` |
| `LFGAM`, `LFG1`, `LFG2` | 0 | How far V<sub>GD</sub> moves the threshold for slow signals, and how this depends on the voltages |
| `HFGAM`, `HFG1`, `HFG2` | `LFGAM`, 0, 0 | The same for fast signals |
| `HFETA`, `HFE1`, `HFE2` | 0 | How far V<sub>GS</sub> moves it for fast signals |
| `TAUG` | 0 s | The time between slow and fast. With 0 every signal is slow |
| `DELTA`, `TAUD` | 0 1/W, 0 s | The current is divided by 1 + `DELTA`·I·V<sub>DS</sub> for area 1. The power is averaged over `TAUD` |
| `IS`, `N` | 1e-14 A, 1 | The two gate junctions, each with `GMIN` in parallel |
| `IBD`, `VBD` | 0 A, 1 V | Their breakdown, a reverse current `IBD` exp(−V/`VBD`) |
| `CGS`, `CGD`, `CDS` | 0 F | The gate's capacitances at 0 V, and a constant one from drain to source |
| `FC`, `XC`, `ACGAM` | 0.5, 0, 0 | Where the depletion charge becomes linear, the part of `CGS` left below `VTO`, and how V<sub>DS</sub> moves the gate charge |
| `KF`, `AF` | 0, 1 | Flicker noise, `KF`·I<sub>D</sub><sup>`AF`</sup>/f |
| `RD`, `RS` | 0 Ω | Resistors in series with the drain and the source |
| `TNOM` | 27 °C | The temperature of the values |

- **The averages are nodes.** `<name>#vgs` and `<name>#vgd` have the averages of the two gate voltages over `TAUG`,
  `<name>#power` has `DELTA`·I·V<sub>DS</sub> averaged over `TAUD` (1 V stands for 1). A card that does
  not need them has none. In the operating point they equal the present values. A transient
  with `UIC` begins with 0 in them, as in ngspice-47.
- **The `gm` and `gds` of the operating point** are those of slow signals. The channel's thermal noise, 8/3 kT·gm, takes the same `gm`.
- **With the temperature** `IS`, `VBI`, `CGS` and `CGD` move, by the laws of level 1 with an energy gap of 1.11 eV. The other
  parameters do not.
- `VER` is read and has no effect. Other names, such as `RG`, `LG` and `CDSS`, are named in a warning and not used, as those of
  level 1 that the model does not have: `B`, `VTOTC`, `BETATCE`.
- The equations are written out in [jfet_level2.hpp](../include/kirimaspice/devices/jfet_level2.hpp). Where the publication and ngspice-47
  differ (the defaults of `Z` and `HFGAM`), or where it says nothing (`LAMBDA`, `MXI`, `CDS`),
  the program follows ngspice-47. For 300 random cards at −40, 27 and 100 °C, the drain currents agree within 3 × 10<sup>−7</sup> while the gate does not conduct
  (2 × 10<sup>−5</sup> when it does), and the small signals within 3 × 10<sup>−5</sup>, but for [one case](../KNOWN_ISSUES.md#device-models).

### Power MOSFET cards

A card of type `VDMOS` describes a vertical power MOSFET, as ngspice (section 7.7
of its manual) and LTspice have it. The names, the defaults and the equations
are those of ngspice-47. `NMOS` or `PMOS` with `LEVEL=20` is another, simpler model
of this program.

![Left: drain current over the drain voltage for four gate voltages. With RQ and VQ the curves rise slowly and lie close together, without them they turn flat below 10 V. Right: gate voltage over the gate charge for supplies of 20 and 80 V. Both stand still at 4.9 V while the drain voltage falls, longer for 80 V.](figures/device-power-mosfet.svg)

```text
M<name> <drain> <gate> <source> <model> [M=<copies>] [TEMP=<°C>] [DTEMP=<°C>]
M<name> <drain> <gate> <source> [<tj> <tc>] <model> THERMAL [M=<copies>] ...
```

The bulk is at the source. A fourth node before the model, as LTspice's
schematics write it, must be the source. With `THERMAL` the transistor
[heats itself](#self-heating-of-power-devices).

| Part | Parameters (default) |
| --- | --- |
| Polarity | the word `PCHAN` on the card makes a P channel, `NCHAN` (the default) an N channel; also as the type `VDMOSP` or `VDMOSN` |
| Channel | `VTO` or `VTH0` (3 V; P channel −3 V, with the sign of the device), `KP` (20 A/V²; P channel 10), `LAMBDA` (0), `THETA` (0), `MTRIODE` (1) |
| Weak inversion | `KSUBTHRES` (0.1 V), `SUBSHIFT` (0 V) |
| Resistances | `RD`, `RS`, `RG` (0 Ω); `RDS` between the terminals drain and source (none) |
| Quasi-saturation | `RQ` and `VQ` (none), only together and with `RD` |
| Gate capacitances | `CGS` (1.4 nF), `CGDMAX` (2 nF), `CGDMIN` (20 pF), `A` (1 V<sup>−1</sup>) |
| Body diode | `IS` (1e-14 A), `N` (1), `RB` (0 Ω), `BV` (none), `IBV` (1e-10 A), `NBV` (1), `CJO` (0.5 nF), `VJ` (0.8 V), `M` (0.5), `FC` (0.5), `TT` (0 s), `VP` (0) |
| Noise | `KF` (0), `AF` (1) |
| Temperature | `TNOM` (27 °C), and those in the table below |
| What the card tells its reader | `MFG`, `VDS`, `RON`, `QG`: read and not used |

With V<sub>GS</sub> and V<sub>DS</sub> of the inner transistor, V<sub>DS</sub> ≥ 0:

> V = `KSUBTHRES` ln(1 + e<sup>(VGS − VTO − SUBSHIFT)/KSUBTHRES</sup>)
>
> β = `KP` (1 + `LAMBDA` V<sub>DS</sub>) / (1 + `THETA` max(V<sub>GS</sub> − `VTO`, 0)),
> U = `MTRIODE` V<sub>DS</sub>
>
> I<sub>D</sub> = β/2 V² for V ≤ U, and β U (V − U/2) for V > U

- **Above the threshold** V is V<sub>GS</sub> − `VTO`, and this is the level 1
  MOSFET with W/L = 1. Far below it the current falls by e² for each `KSUBTHRES`.
  For V<sub>DS</sub> < 0 the drain and the source change places.
- **Quasi-saturation.** The drain resistance is
  `RD` + `RQ` V/(V + |`VQ`|), with V the voltage between the terminals drain and
  source, and `RD` alone for a negative one.
- **The gate.** `CGS` is constant. `CGD` goes from `CGDMIN` for a drain far above the
  gate to `CGDMAX` for a gate far above the drain. With
  S = (`CGDMAX` − `CGDMIN`)/(1 + π/2) it is `CGDMAX` − S + S tanh(`A` V<sub>GD</sub>) for a
  positive V<sub>GD</sub>, and with atan in place of tanh for a negative one.
- **The body diode** lies between the terminals source and drain, outside `RS` and `RD`.
  Its equations are those of the [diode](#diode-cards).
- **The parts.** Each part is an element of its own, which `.SENS` and `.NOISE`
  name: the channel `<name>` between the nodes `<name>#drain`, `<name>#gate` and
  `<name>#source`, the resistances `<name>#rd`, `<name>#rg`, `<name>#rs`,
  `<name>#rds` and `<name>#rb`, and the diode `<name>#body`.
- **`M`** stands for that number of transistors in parallel. A resistance below 0 is named in
  a warning and not used.

With ΔT = T − `TNOM` and r = T/`TNOM` in kelvin:

| Quantity | Law | Parameters (default) |
| --- | --- | --- |
| `VTO` | + `TCVTH`·ΔT, on the value as the card has it: a positive one raises the threshold of an N channel and lowers that of a P channel | `TCVTH` or `VTOTC` (0) |
| `KP` | × r<sup>MU</sup> | `MU` or `BEX` (−1.5) |
| `KSUBTHRES` | × (1 + `TKSUBTHRES1`·ΔT + `TKSUBTHRES2`·ΔT²) | `TKSUBTHRES1`, `TKSUBTHRES2` (0) |
| `RD` | × (1 + `TRD1`·ΔT + `TRD2`·ΔT²), or × r<sup>TEXP0</sup> on a card with `TEXP0` | `TRD1`, `TRD2` (0), `TEXP0` (none) |
| `RQ` | × r<sup>TEXP1</sup> | `TEXP1` (0.3) |
| `RS`, `RG`, `RB` | × (1 + `TRS1`·ΔT + `TRS2`·ΔT²), and so on | `TRS1`, `TRS2`, `TRG1`, `TRG2`, `TRB1`, `TRB2` (0) |
| the body diode | as the diode's `IS`, `VJ` and `CJO` | `EG` (1.11 eV), `XTI` (3) |

This netlist gives the curve for 80 V of the figure: 10 mA flow into the gate while the
load holds the drain current at 10 A. The gate reaches 10 V after 3.98 µs, so
that the gate charge at 10 V is 39.8 nC.

```spice
Gate charge of a power MOSFET
IG 0 g PWL(0 0 1n 10m)
RG g 0 1meg
M1 d g 0 QM
.model QM VDMOS(VTO=4 KP=30 RD=20m RS=5m RG=3 RB=10m CGS=1.5n
+               CGDMAX=1.5n CGDMIN=60p A=0.4 CJO=1n IS=50p)
VDD dd 0 80
IL dd d 10
D1 d dd DF
.model DF D(IS=1p N=0.5)
.tran 5n 4u
.measure tran T10 WHEN V(g)=10
.end
```

#### Power MOSFETs in ngspice and LTspice

ngspice-47 and kirimaspice agree within 3·10<sup>−5</sup> on the DC and the AC currents (1 MHz)
of 23 cards, N and P channel, at 21 bias points and at 27 and 85 °C (run
2026-12-25), but for these cases:

| Case | kirimaspice | ngspice-47 |
| --- | --- | --- |
| `LAMBDA` with V<sub>DS</sub> < 0 | 1 + `LAMBDA` \|V<sub>DS</sub>\|, the same channel in both directions | 1 + `LAMBDA` V<sub>DS</sub>, which falls below 1: 2.6 % less current in one case |
| AC with `RQ` and `VQ` | the slope of the DC current | without the change of the resistance with the voltage: twice the slope of its own DC current in one case |
| AC with `THETA` around the threshold | the slope of the DC current | 0.5 % from the slope of its own DC current in one case |
| Body diode far below `BV` | the current of the breakdown fades as e<sup>(V − BV)/(NBV·Vt)</sup> | without it: 1.3 % less leakage 2 V below `BV` in one case |
| Noise of `RG` and `RDS` | thermal noise | none: 50 Ω of `RG` raise the output noise of a stage 21 times here and not at all there |
| Flicker noise with `M` | M independent transistors | `KF` I<sup>AF</sup> with the current of all of them |

LTspice was not run. By its help
([a copy of an older version](https://ltwiki.org/LTspiceHelp/LTspiceHelp/M_MOSFET.htm), read
2026-12-25) a card written for it differs in these points:

- **Its defaults are others:** `VTO` 0 V, `KP` 1 A/V², `CGS`, `CGDMAX`, `CGDMIN` and
  `CJO` 0 F, `VJ` 1 V. Write each of them on a card that leaves it out.
- `SUBTHRES`, `PHI`, and `L` and `W`, on the card or on the element line, are named in a
  warning and not used.

The limits such as `VGS_MAX` are not implemented and are named in a warning.
`RTHJC`, `RTHCA` and `CTHJ` act only with `THERMAL`.

### Self-heating of power devices

With the word `THERMAL` on its line a power MOSFET with a `VDMOS` card, or a diode,
heats itself, as in ngspice (sections 7.2 and 7.7 of its manual). The temperature is
the voltage of a node, and the power flows into that node, 1 A for 1 W.

![Left: drain current over the drain voltage for five gate voltages. With THERMAL the currents of 6, 7 and 8 V fall with the drain voltage, where without it they are flat. Right: a switched load. The temperature of the junction rises by 12 to 15 K in each pulse and falls again; that of the case rises slowly to 52 °C.](figures/device-self-heating.svg)

```text
M<name> <drain> <gate> <source> [<tj> <tc>] <model> THERMAL
D<name> <anode> <cathode> [<tj>] <model> THERMAL
```

| | `VDMOS` | Diode |
| --- | --- | --- |
| Nodes | `<tj>` and `<tc>`, the temperatures of the junction and of the case in °C | `<tj>`, the temperature of the junction in K above that of the circuit |
| Their names, when the line has none | `<name>#tj`, `<name>#tc` | `<name>#tj` |
| Thermal resistances [K/W] | `RTHJC` from the junction to the case (needed), `RTHCA` from the case to the ambient (23) | `RTH0` from the junction to the ambient (needed) |
| Heat capacity of the junction [J/K] | `CTHJ` (10<sup>−5</sup>) | `CTH0` (10<sup>−5</sup>) |

- **The ambient** has the temperature of the circuit, or that of `TEMP` or `DTEMP` on the line.
- **The power** is the sum of V·I over all parts of the device, its resistances and the body
  diode too. The currents that charge its capacitances bring no heat.
- **Every part** has the temperature of the junction. The temperature
  laws are those of the [diode](#diode-temperature) and of the [power MOSFET](#power-mosfet-cards):
  without `TCVTH`, `TRD1` and the like on the card, only `KP`, `RQ` and the body diode follow it.
- **The nodes take other elements.** A capacitor from `<tc>` to ground is the heat capacity of
  the case, a resistor to a voltage source a cooler of that temperature,
  and a resistor between the `<tc>` of two transistors a common heat sink. A voltage source at `<tj>`
  holds the temperature.
- **`M`** stands for that number of devices, each with its own way for the heat:
  the temperature stays the same, and `M` times the power flows. `AREA` makes one larger
  diode on the same `RTH0`.
- **Under `UIC`** the nodes start at 0 V as any other, which is 0 °C for a `VDMOS`. Write
  `.ic V(tj)=27 V(tc)=27`.
- **At the operating point** the devices warm up from the ambient
  ([how](SOLVER_ALGORITHMS.md#operating-point)). When the power grows faster with the temperature than
  the heat can leave, there is none, and the program ends with an error that names a
  thermal runaway.
- **AC, `.NOISE` and the other small-signal analyses** take the device at its temperature and
  let the signal move it.

```spice
A heated switch with a heat sink
VG g0 0 PULSE(0 10 1m 1u 1u 1m 2m)
RG g0 g 10
VDD dd 0 60
RL dd d 6
M1 d g 0 tj tc QM THERMAL
CC tc 0 10m
.model QM VDMOS(VTO=3 KP=0.5 RD=0.1 RS=20m TCVTH=-5m TRD1=6m
+               CGS=0.3n CGDMAX=0.3n CGDMIN=10p CJO=0.2n
+               RTHJC=0.5 RTHCA=1 CTHJ=2m)
.tran 10u 40m
.measure tran TMAX MAX V(tj)
.end
```

The operating points of seven `VDMOS` cards (N and P channel, eight bias points) and of
three diode cards agree with ngspice-47 within 2·10<sup>−5</sup> (run 2026-12-25), but for the cases
of the two tables above and these:

| Case | kirimaspice | ngspice-47 |
| --- | --- | --- |
| `RTHJC` or `RTH0` missing | an error | the device stays cold, without a message |
| `RTHCA` missing | 23 K/W | the same; its manual says 1000 |
| The heat of `RG` and `RDS` | part of the power | left out |
| A diode with `M` | `M` diodes, each with its `RTH0` | one `RTH0` for all: a rise of 85.5 K in place of 48.2 K with `M=2` in one case |
| AC | at low frequency the slope of the operating points | another value: −1.38 where its own operating points give −1.24, as here |
| Several operating points, as with diodes in parallel | the one that the devices reach from the ambient | one of them: another diode carried the current in one case |


### BSIM3 (`LEVEL=8` or `49`)

The equations and the parameter names are those of Berkeley's BSIM3v3.3
manual, for every `VERSION`. On a card without `VTH0` the threshold follows
from `VFB`, and `K1` and `K2` follow from the doping when both are left out,
so that an empty card has a threshold of about 1.8 V, as in ngspice-47. Four
parameters select a model:

| Parameter | Default | Values |
| --- | --- | --- |
| `MOBMOD` | 1 | mobility: 1 by the threshold and the gate voltage, 2 by the gate voltage alone (for depletion devices), 3 as 1 with a stronger effect of the bulk |
| `CAPMOD` | 3 | charges: 0 long channel, 1 and 2 one equation for short channels, 3 with the finite thickness of the charge layer |
| `NOIMOD` | 1 | flicker by `KF` and `AF` (1, 4, 5) or by `NOIA`, `NOIB` and `NOIC` (2, 3, 6); thermal by the conductances (1, 3), the same with a smooth linear region (5, 6) or by the channel charge (2, 4) |
| `BINUNIT` | 1 | unit of the size in the [binning parameters](#binning-of-bsim3-and-bsim4-cards): 1 micrometres, otherwise metres |

`XPART` divides the channel charge in saturation between drain and source as
for BSIM4. The sheet resistance `RSH` times `NRD` and `NRS` gives resistors of
their own, `<name>#rd` and `<name>#rs`. `ALPHA0`, `ALPHA1` and `BETA0` set the
impact ionization current from the drain to the bulk.
[Known issues](../KNOWN_ISSUES.md#device-models) says what is missing.

### Binning of BSIM3 and BSIM4 cards

A process often comes with one card for each range of sizes, named `nch.1`,
`nch.2` and so on. A transistor line that names `nch` takes the one whose
`LMIN`, `LMAX`, `WMIN` and `WMAX` hold its `L` and `W`:

```spice
M1 d g 0 0 nch W=5u L=3u
.model nch.1 NMOS(LEVEL=54 VERSION=4.8.3 LMIN=1u LMAX=2u WMIN=1u WMAX=10u VTH0=0.42)
.model nch.2 NMOS(LEVEL=54 VERSION=4.8.3 LMIN=2u LMAX=4u WMIN=1u WMAX=10u VTH0=0.40)
```

The choice is that of ngspice-47 (runs of 2026-12-25 and 2027-01-02):

- A card named just `nch` goes first, whatever the size. A line that names
  `nch.2` takes that card for any size.
- The limits belong to the range, and a size up to 1 nm outside is still in it.
- Where several cards hold the size, as at a common limit, the last one of the
  netlist is taken. The numbers in the names do not matter.
- A size without a card, a line without `L` or `W`, and cards without all four
  limits are errors.
- `W` is the width of all `NF` fingers. With `.OPTIONS WNFLAG=1`, `W/NF` is
  compared instead. `M` does not count.
- The cards of a `.SUBCKT`, `nch` or `nch.<number>`, hide all of those of the
  netlist with that name.

Within one card, a parameter can depend on the size too. `LVTH0`,
`WVTH0` and `PVTH0` do this for `VTH0`, and the same three letters stand
before the name of most other parameters:

`P = P0 + LP / Leff + WP / Weff + PP / (Leff Weff)`

`Leff` and `Weff` are the effective length and the effective width of one
finger, in micrometres with `BINUNIT=1` (the default) and in metres otherwise.
The parameters that take these terms are those of Berkeley's BSIM3v3.3 manual
(appendix D) and of the BSIM4 4.8.3 code; a term of a parameter that the
model does not use, such as `LTOXE` for BSIM4, is named in a warning. A value
that the model cannot take after the terms are added is an error. The dopings
`NCH` and `NGATE` of BSIM3 are per cm³, or per m³ above 1e20 and 1e23; the
same holds for each of their terms by itself, as in ngspice-47.
For BSIM4:

- The terms of `AIGSD`, `BIGSD` and `CIGSD` count for source and drain. Those of
  `AIGS` and `AIGD` count instead when the card gives `AIGS` or `AIGD` and no
  `AIGSD`; the ones that do not count are named in a warning.
- A term of a GISL parameter that the card leaves out, such as `LAGISL`, is
  that of GIDL (`LAGIDL`).
- A term has the unit of its parameter: with `U0` above 1, in cm²/Vs, `LU0` is
  in cm²/Vs times the unit of length too.
- `VTH0`, `K1`, `K2` and `VFB` that the card leaves out follow from other
  parameters, and their terms change nothing.

### Checks of BSIM4 cards

A BSIM4 card is completed and checked by the rules of the BSIM4 4.8.3 code,
for each transistor after the binning terms are added:

| On the card | What is used |
| --- | --- |
| only one of `TOXE` and `TOXP` | the other follows from `TOXE` = `TOXP` + `DTOX`. With both, `DTOX` is not used |
| `GAMMA1` and no `NDEP` | `NDEP` = (`GAMMA1` C<sub>oxe</sub>)² / (2 q ε<sub>Si</sub>) |
| `A2` below 0.01 | 0.01 |
| `A2` above 1 | `A2` = 1 and `A1` = 0 |
| `CKAPPAS` or `CKAPPAD` below 0.02 | 0.02 |
| a negative `PRWG`, `RDSW`, `RDSWMIN`, `CGSO`, `CGDO`, `CGBO`, `EU` or `UCS`, or with `TNOIMOD=1` `TNOIA`, `TNOIB`, `RNOIA` or `RNOIB` | 0 |

Each correction is named in a warning, once for the same value. With
`PARAMCHK=0` only those of `EU`, `UCS`, `CKAPPAS` and `CKAPPAD` are made.
ngspice-47 corrects `A2` and some others for the first analysis only, and its
`.AC` after an `.OP` takes the value of the card (run 2026-12-25); here every
analysis takes the corrected one.

Values for which the equations have no meaning are errors: `TOXE`, `TOXP`,
`TOXM`, `EPSROX`, `NDEP`, `NSD`, `NSUB`, `XJ`, `U0` or `VSAT` that is not
positive (the last two also at the operating temperature); a negative `DVT1`,
`DVT1W`, `DSUB`, `DROUT`, `DELTA`, `PCLM`, `FPROUT`, `PDITS`, `PDITSL`, `CLC` or
`NGATE`; `LPE0` or `LPEB` below −L<sub>eff</sub>; and `NF` below 1. `PCLM=0` is
accepted and means no channel-length modulation; ngspice stops there.

### BSIM4 gate-induced leakage (`LEVEL=14` or `54`)

A high voltage between drain and gate makes a current tunnel from the drain
to the bulk (GIDL), also when the transistor is off, and in the same way from
the source (GISL). It flows when the card gives `AGIDL` or `AGISL`, which are
0 by default, and enters in every analysis. The fourth panel of
[this figure](DEVICE_MODELS.md#mosfet-four-effects-of-bsim4) shows it.

| Parameter | Default | Meaning |
| --- | --- | --- |
| `GIDLMOD` | 0 | 0 for the original equation; 1 for that of BSIM4.7, which uses `RGIDL`, `KGIDL` and `FGIDL` |
| `AGIDL` | 0 | coefficient of the current (S) |
| `BGIDL` | 2.3e9 | coefficient in the exponential (V/m) |
| `CGIDL` | 0.5 | body-bias coefficient (V³) of `GIDLMOD=0`; in `GIDLMOD=1` only a negative value counts, which turns the current off |
| `EGIDL` | 0.8 | band bending at which the current starts (V) |
| `RGIDL` | 1 | factor of V<sub>GS</sub> |
| `KGIDL`, `FGIDL` | 0, 1 | body-bias coefficient and offset (V) |
| `GIDLCLAMP` | −1e-5 | upper limit (V) of V<sub>BD</sub> − `FGIDL` |
| `AGISL`, `BGISL`, `CGISL`, `EGISL`, `RGISL`, `KGISL`, `FGISL` | those of GIDL | the same for the source |

### Further effects of BSIM4 (`LEVEL=14` or `54`)

These are off unless the card gives their parameters. Drain, gate and bulk
currents in DC and AC agree with ngspice-47 (runs of 2026-12-25), except for
the AC with `VTL`
([known difference](../KNOWN_ISSUES.md#device-models)).

| Effect | Parameters (default) |
| --- | --- |
| Impact ionization: electrons that the field near the drain accelerates make a current from the drain to the bulk, (`ALPHA0` + `ALPHA1` L<sub>eff</sub>)/L<sub>eff</sub> · V · exp(−`BETA0`/V) times the channel current, with V = V<sub>DS</sub> − V<sub>DSeff</sub> | `ALPHA0` (0 m/V), `ALPHA1` (0 V<sup>−1</sup>), `BETA0` (0 V); no current unless `BETA0` is positive |
| Channel width at the bias: W<sub>eff</sub> − 2 (`DWG` V<sub>gsteff</sub> + `DWB` (√Φ<sub>s</sub> − √Φ<sub>s0</sub>)), kept above 10 nm by a smooth limit | `DWG` (0 m/V), `DWB` (0 m/V<sup>1/2</sup>) |
| Velocity overshoot: in a short channel the carriers exceed the saturation velocity where the field rises steeply, which counts as a higher saturation field behind V<sub>DSeff</sub> | `LAMBDA` (0 m³/(V s)); on where the card's `LAMBDA` is positive |
| Limit of the velocity at the source end: I<sub>D</sub> is divided by (1 + (v/v<sub>max</sub>)<sup>6</sup>)<sup>1/6</sup>, where v is the carriers' velocity at the source and v<sub>max</sub> = `VTL` (1 − r)/(1 + r), r = L<sub>eff</sub>/(`XN` L<sub>eff</sub> + `LC`) | `VTL` (none, m/s), `XN` (3), `LC` (5e-9 m); on where the card gives a positive `VTL` |
| Bulk charge factor of the charges with its own body-bias coefficient | `KETAC` (`KETA`, 1/V) |

### Layout of BSIM4 transistors

What surrounds a transistor changes it: the shallow trench isolation at the
ends of the diffusion presses on the channel, and the edge of the well has a
higher doping. The element line gives the distances, and the card says how
strong the effects are. All lengths are drawn ones, in metres.

![A transistor with two gates from above: SA and SB from the outer gates to the ends of the diffusion, SD between the gates, SC from the channel to the edge of the well.](figures/transistor-layout.svg)

| On the element line | Meaning |
| --- | --- |
| `SA`, `SB` | From the outer gates to the ends of the diffusion. Both must be positive for the stress to count |
| `SD` | Between neighbouring gates; needed for `NF` > 1 |
| `SC` | From the end of the channel to the edge of the well |
| `SCA`, `SCB`, `SCC` | The three integrals over the doping at the well's edge, as a layout extractor writes them. With one of them, `SC` does not count |
| `DELVTO` (or `DELVT0`) | Added to `VTH0` and to the flat-band voltage [V] |
| `MULU0` | Factor of the mobility (1) |

The stress is the mean over the fingers of 1/(`SA` + L/2) + 1/(`SB` + L/2),
less the same for the card's `SAREF` and `SBREF` (1 µm each). It shifts the
threshold voltage by `KVTH0`, K2 by `STK2` and ETA0 by `STETA0` times this
difference, and changes the mobility and the saturation velocity by the
factor (1 + `KU0` S)/(1 + `KU0` S<sub>ref</sub>), for the velocity with `KVSAT`
`KU0` (`KVSAT` from −1 to 1). `KU0` depends on the temperature by `TKU0`, and
`KU0` and `KVTH0` on the size by `LKU0`, `WKU0`, `PKU0`, `LLODKU0`, `WLODKU0`,
`LKVTH0`, `WKVTH0`, `PKVTH0`, `LLODVTH`, `WLODVTH` and `WLOD`, and the shifts
of K2 and ETA0 by `LODK2` and `LODETA0` as well.

The well counts with `WPEMOD=1`: with P = `SCA` + `WEB` `SCB` + `WEC` `SCC`,
the threshold voltage shifts by `KVTH0WE` P, K2 by `K2WE` P, and the mobility
is multiplied by 1 + `KU0WE` P. The distance `SC` gives the three integrals
through `SCREF` (1 µm).

```spice
* two fingers, 0.3 um and 0.6 um from the ends of the diffusion
M1 d g s b nch W=2u L=0.13u NF=2 SA=0.3u SB=0.6u SD=0.2u SC=0.5u
.MODEL nch NMOS (LEVEL=54 VERSION=4.8.3 VTH0=0.4 KU0=2e-7 KVTH0=5e-9 WPEMOD=1 KVTH0WE=0.01)
```

These equations are those of the BSIM4 4.8.3 code. The shifts agree with
ngspice-47 (runs of 2026-12-25); it leaves the change of the mobility by `KU0`
and `KU0WE` out, and agrees when `U0`, `VSAT` and `AT` of its card have the
factors above.

### Gate and substrate resistances of BSIM4

At high frequencies the resistances of the gate and of the substrate below the
transistor count, and they add thermal noise. Both are off by default.
`RGATEMOD` and `RBODYMOD` select them, on the card or on the element line.

| `RGATEMOD` | Resistance of the gate |
| --- | --- |
| 0 | none |
| 1 | the electrode: `RSHG` (`XGW` + W/(3 `NGCON`)) / (`NGCON` (L + `XL` − `XGL`) `NF`), with the width W of a finger |
| 2 | the electrode, and in series with it the resistance of the channel for the gate's charge, which follows the bias (`XRCRG1`, `XRCRG2`) |
| 3 | as 2, but the overlap capacitances are at the electrode, before the resistance of the channel |

`RSHG` is 0.1 Ω a square, `XRCRG1` 12 and `XRCRG2` 1. `NGCON` is 1 for a gate
with a contact at one end and 2 for contacts at both.

With `RBODYMOD` 1 or 2, five resistances connect the substrate below the
channel and at the two junctions to the bulk terminal:

![The junctions of source and drain end at two nodes of the substrate, and the body below the channel at a third. RBPS and RBPD connect the third to the other two; RBSB, RBPB and RBDB connect the three to the bulk terminal.](figures/substrate-network.svg)

| `RBODYMOD` | The resistances |
| --- | --- |
| 0 | none; all three nodes are the bulk terminal |
| 1 | `RBPB`, `RBPS`, `RBPD`, `RBSB` and `RBDB`, 50 Ω each by default, from the element line or the card |
| 2 | by the size, from the card only |

They are those of the whole transistor with all its fingers; `M` devices in
parallel have 1/`M` of them. A resistance below 1 mΩ is taken as 1 mΩ, and
`GBMIN` (1e-12 S) is in parallel with each other one. The voltages of the inner
nodes are `V(M1#body)`, `V(M1#source_body)` and `V(M1#drain_body)`.

With `RBODYMOD=2` each resistance is R0 L<sup>a</sup> W<sup>b</sup>
`NF`<sup>c</sup>, with the effective length and width of a finger in µm:

| Resistance | R0 | Exponents a, b, c (0 each) |
| --- | --- | --- |
| `RBPS` | `RBPS0` | `RBPSL`, `RBPSW`, `RBPSNF` |
| `RBPD` | `RBPD0` | `RBPDL`, `RBPDW`, `RBPDNF` |
| `RBPB`, two in parallel | `RBPBX0` (100 Ω) | `RBPBXL`, `RBPBXW`, `RBPBXNF` |
| | `RBPBY0` (100 Ω) | `RBPBYL`, `RBPBYW`, `RBPBYNF` |
| `RBSB` and `RBDB`, two in parallel each | `RBSBX0`, `RBDBX0` | `RBSDBXL`, `RBSDBXW`, `RBSDBXNF` |
| | `RBSBY0`, `RBDBY0` | `RBSDBYL`, `RBSDBYW`, `RBSDBYNF` |

What the card gives selects the network:

- without `RBPS0` or without `RBPD0`, `RBPB` alone, with 1 mΩ to the junctions;
- with both, but with neither of `RBSBX0` and `RBSBY0`, or with neither of
  `RBDBX0` and `RBDBY0`: `RBPB`, `RBPS` and `RBPD`;
- else all five, where a missing one of a pair is 100 Ω.

```spice
* the substrate as one resistance to the bulk contact
M1 d g s b nch W=10u L=0.13u NF=5 RGATEMOD=1
.MODEL nch NMOS (LEVEL=54 VERSION=4.8.3 VTH0=0.4 RSHG=8 RBODYMOD=2 RBPBX0=300 RBPBXNF=-1)
```

The equations are those of the BSIM4 manual, section 9.3, and of the BSIM4
4.8.3 code. With the substrate resistances the DC and AC currents, the noise and
the transient agree with ngspice-47 (runs of 2026-12-25).

### The delay of BSIM4's channel charge

The charge of a channel comes from the source and the drain, and needs time to
get there. BSIM4 describes it by one relaxation time τ. By default the charge
follows the voltages at once. Two selectors, on the card or on the element line,
switch the delay on:

| Selector | Analyses | With the value 1 |
| --- | --- | --- |
| `ACNQSMOD` | `.AC`, `.NOISE`, `.SP`, `.PZ` | the current of the channel and its charges at the drain and the source take the factor 1/(1 + jωτ) |
| `TRNQSMOD` | `.TRAN` | the charge q of the channel follows its value q<sub>e</sub> in equilibrium with dq/dt = (q<sub>e</sub> − q)/τ. The gate gives this current, and the drain and the source take it in the ratio of their charges |

![Two diagrams of a transistor 1 µm long. The gate current for an edge of 20 ps ends with the edge without the delay, and flows for another 20 ps with it. The drain current for a signal at the gate rises at high frequencies, much less with the delay.](figures/channel-delay.svg)

τ is the oxide capacitance of the gate, `W`·`L`·C<sub>ox</sub>, times the
resistance R of the channel for this charge, 1/R = `XRCRG1` (I<sub>D</sub>/V<sub>DS,eff</sub>
+ `XRCRG2` μ C<sub>ox</sub> (`W`/`L`) kT/q). It falls about with the square of the length.
For the transistor of the figure:

| L | 1 µm | 0.3 µm | 0.1 µm | 0.05 µm |
| --- | --- | --- | --- | --- |
| τ | 4.9 ps | 0.47 ps | 0.052 ps | 0.0096 ps |

- **It counts for long channels and very high frequencies.** At a tenth of
  1/(2πτ), 3.2 GHz for 1 µm, the factor is 0.995 with a phase of −5.7 degrees.
- **Set both selectors** where a circuit has a transient and an AC analysis. They
  are two models, as in the BSIM4 manual: the transient delays the charge only, AC
  also the current of the channel.
- **With `TRNQSMOD=1` the charge of the depletion layer has no current,** as in the
  BSIM4 4.8.3 code. Below the threshold the gate then has the capacitance of the
  overlaps only: this is the lower step at the start of the edge in the figure.
- **Below the threshold τ is long.** A transistor that turns off fast keeps a part of
  its charge for a while.
- **`RGATEMOD` 2 and 3 have the same resistance of the channel** in the path of
  the gate. A warning names a transistor that has both.

The equations are those of the BSIM4 manual, section 9.1. The AC currents of 15
cards at 6 bias points agree with ngspice-47 to 10<sup>−9</sup> from 10 MHz to 1 THz,
and the transient ones of 4 cards to 2·10<sup>−5</sup> of their peak with steps of 0.1 ps
(runs of 2026-12-25).

### High-k dielectrics, metal gates and other substrates of BSIM4

`MTRLMOD=1` on the card replaces the oxide of `TOXE`, the poly-silicon gate and the
silicon substrate by materials of the card:

```spice
.MODEL hkmg NMOS (LEVEL=54 VERSION=4.8.3 VTH0=0.4 K1=0.4 K2=-0.01
+ MTRLMOD=1 EOT=1n TOXM=1n EPSRGATE=0 PHIG=4.3)
```

| Part | Parameters | Default |
| --- | --- | --- |
| Gate dielectric | `EOT`: the thickness of SiO<sub>2</sub> with the same capacitance, measured at the gate voltage `VDDEOT` and `TEMPEOT` (in kelvin) on a transistor of `LEFFEOT` and `WEFFEOT` | 1.5 nm, 1.5 V (PMOS −1.5 V), 300.15 K, a long and wide one |
| Gate | `PHIG`: its work function; `EPSRGATE`: its dielectric constant, 0 for a metal | 4.05 eV, 11.7 |
| Substrate | `EASUB`: electron affinity; `EPSRSUB`: dielectric constant; `NI0SUB`: intrinsic carrier density at 300.15 K, per cm³; `BG0SUB`, `TBGASUB`, `TBGBSUB`: the band gap E<sub>g</sub> = `BG0SUB` − `TBGASUB` T²/(T + `TBGBSUB`) | silicon: 4.05 eV, 11.7, 1.45e10, 1.16 eV, 7.02e-4 eV/K, 1108 K |

- **Give `TOXM` too.** `K1` and `K2` count for the thickness `TOXM`, whose default is
  `TOXE` (3 nm) and not `EOT`. For W/L = 1 µm / 0.1 µm at V<sub>GS</sub> = 1.2 V and
  V<sub>DS</sub> = 1 V, the card above gives 0.67 mA without `PHIG`, and 1.48 mA
  without `PHIG` and `TOXM`.
- **`TOXP` follows from `EOT`:** the charge layer in the substrate at `VDDEOT` takes
  its part of `EOT` away. A `TOXP`, `DTOX` or `EPSROX` on the card is named in a
  warning. With `MTRLCOMPATMOD=1` they count, by `EOT`·`EPSROX`/3.9 = `TOXP` + `DTOX`,
  and the mobility does not depend on `PHIG`.
- **A metal gate has no depleted layer,** whatever `NGATE` is. With
  `NGATE=1e20` and `EPSRGATE=11.7` the 0.67 mA above become 0.30 mA.
- **`PHIG` does not shift a threshold voltage that the card gives.** It sets it
  when the card has `PHIG` and `NSUB` but neither `VTH0` nor `VFB`. In any case it
  counts in the mobility with `MOBMOD` 0, 1, 4 and 5, in the leakage of
  `AGIDL` and `AGISL`, in the tunnelling through the overlaps and in the
  resistances of `RDSMOD=1`.
- **Give `VTH0` for a PMOS.** The BSIM4 4.8.3 code takes the difference of the
  work functions with the same sign for both polarities, so that a larger `PHIG`
  makes the threshold voltage of a PMOS more negative. In a real transistor
  it becomes less negative. kirimaspice and ngspice-47 follow the code.

Without `MTRLMOD=1` these parameters do nothing, and a warning names them. The
equations are those of the BSIM4 manual, chapter 8, except that the field of the
mobility has no factor 3.9/`EPSRSUB`, as in the BSIM4 4.8.3 code. The DC and AC
currents of 36 cards, NMOS and PMOS, at 6 bias points and at −40, 27 and 85 °C agree
with ngspice-47 to 10<sup>−7</sup>, except for the differences in
[KNOWN_ISSUES](../KNOWN_ISSUES.md) that are there without `MTRLMOD=1` as well (runs of
2026-12-25).

### BSIM4 gate tunnelling current (`LEVEL=14` or `54`)

A current tunnels from the gate through a thin oxide, and grows by decades
for each nanometre less. `IGCMOD` and `IGBMOD` select its parts, and both are
0 by default, for no gate current. The currents enter in every analysis, and each adds its shot noise.
They follow the BSIM4 4.8.3 code. [This figure](DEVICE_MODELS.md#mosfet-tunnelling-through-the-gate-of-bsim4)
shows their size.

| Current | From the gate to | Selected by | Parameters |
| --- | --- | --- | --- |
| Igc | the channel, and from there to source and drain | `IGCMOD` 1 or 2 | `AIGC`, `BIGC`, `CIGC`, `NIGC`, `PIGCD` |
| Igs, Igd | the overlaps with source and drain | the same, and `DLCIG` above 0 | `AIGS` to `CIGD`, `DLCIG`, `DLCIGD`, `POXEDGE`, `VFBSDOFF` |
| Igb | the bulk | `IGBMOD=1` | `AIGBACC` to `NIGBACC`, `AIGBINV` to `NIGBINV` |

| Parameter | Default | Meaning |
| --- | --- | --- |
| `IGCMOD` | 0 | 1 starts Igc at `VTH0`, 2 at the threshold with the body and drain effects; another value is read as 0 with a warning |
| `IGBMOD` | 0 | 1 for Igb; another value is read as 0 with a warning |
| `AIGC`, `BIGC`, `CIGC` | N: 1.36e-2, 1.71e-3, 0.075; P: 9.8e-3, 7.59e-4, 0.03 | the barrier of the oxide for Igc |
| `AIGS`, `BIGS`, `CIGS`, `AIGD`, `BIGD`, `CIGD` | those of `AIGC`, `BIGC`, `CIGC` by default | the barrier for Igs and Igd; `AIGSD`, `BIGSD` and `CIGSD` set both ends and go before them |
| `NIGC` | 1 | swing factor of Igc below the threshold |
| `PIGCD` | from the bias | how fast Igc falls along the channel (1/V), see below |
| `DLCIG`, `DLCIGD` | `LINT`, `DLCIG` | length (m) of the overlaps that carry Igs and Igd; a negative length is 0 |
| `POXEDGE` | 1 | oxide thickness of the overlaps over `TOXE` |
| `VFBSDOFF`, `TVFBSDOFF` | 0, 0 | offset (V) of the flat-band voltage of the overlaps, and its temperature coefficient (1/K) |
| `AIGBACC`, `BIGBACC`, `CIGBACC`, `NIGBACC` | 1.36e-2, 1.71e-3, 0.075, 1 | barrier and swing factor of Igb in accumulation |
| `AIGBINV`, `BIGBINV`, `CIGBINV`, `NIGBINV` | 1.11e-2, 9.49e-4, 0.006, 3 | the same in inversion |
| `EIGBINV` | 1.1 | oxide voltage (V) at which Igb in inversion starts |
| `TOXREF`, `NTOX` | 3e-9, 1 | the currents are proportional to (`TOXREF`/`TOXE`)<sup>`NTOX`</sup>/`TOXE`² |

`NIGC`, `POXEDGE`, `PIGCD`, `NIGBACC`, `NIGBINV` and `TOXREF` must be
positive when their current is selected; the program stops otherwise.

Give `PIGCD` when the gate current matters with a voltage at the drain.
Without it, the BSIM4 code derives a value from `TOXE` and the bias that is
between 1000 and 2000 per volt in the example of the figure. Igc then falls from 2.98 µA
at V<sub>DS</sub> = 0 to 35 nA at 0.05 V and 4.3 nA at 1.2 V. With `PIGCD=1`
it is 2.17 µA at 1.2 V. ngspice-47 gives the same currents.

### BSIM4 poly-gate depletion (`LEVEL=14` or `54`)

A gate of poly-silicon depletes at its oxide when the transistor is on, and
the depleted layer takes a part of the gate voltage. `NGATE` is the doping of
the gate (cm<sup>−3</sup>; a value above 1e23 is read as m<sup>−3</sup>). The
channel current, the charges, the gate-induced leakage and the gate
tunnelling current then follow from the gate voltage that is left. As in the BSIM4 code, there is no depletion
without `NGATE` (default 0), and none for a doping of 1e18 cm<sup>−3</sup>
or less. The third panel of
[this figure](DEVICE_MODELS.md#mosfet-four-effects-of-bsim4) shows two dopings.

### BSIM4 capacitances (`LEVEL=14` or `54`)

The default model-card setting `CAPMOD=2` uses four terminal charges in
transient analysis. AC uses the derivatives of the same charges with
respect to the terminal voltages. `XPART` selects the drain/source charge
split in saturation. It is 40/60 for `0 <= XPART < 0.5` (default 0), 50/50 at
0.5 and 0/100 above 0.5. A negative value disables intrinsic charge.
`CAPMOD=0` and `1` also compute terminal charges using their respective models.
[A figure](DEVICE_MODELS.md#mosfet-gate-capacitances) compares `CAPMOD=2`
with Meyer's capacitances of level 1.

`CF` adds outer fringing capacitance at both gate edges. The model
derives it from `TOXE` and `EPSROX` when omitted. Set `CF=0` to disable
that contribution. For the supported default diffusion geometry, omitted
`PS` and `PD` are derived from the finger layout. `PERMOD` determines
whether a supplied perimeter includes the gate edge (default 1).

### FinFET (`LEVEL=12`)

`LEVEL=12` selects the built-in simplified FinFET (`src/devices/finfet.cpp`).
To use [BSIM-CMG 112.1.0](notes/verilog-a-osdi-plan.md#linux-x86-64-verification), load it separately as an `N` element with `--osdi`.
The built-in model uses drain, gate and source. It accepts a bulk node on the `M` line and ignores it. Every
parameter of the `.MODEL` card goes to the device, and one that the FinFET
does not have, or a value out of range, gives a warning and is ignored. Of
the element line's parameters only `L` is read; it overrides the card.

| Parameter | Meaning | NMOS default | PMOS default |
| --- | --- | --- | --- |
| `NFIN` | number of fins | 1 | 1 |
| `HFIN` | fin height [m] | 30e-9 | 30e-9 |
| `TFIN` | fin thickness [m] | 7e-9 | 7e-9 |
| `L` | gate length [m] | 1e-6 | 1e-6 |
| `VTH`, `VTH0` or `VTO` | threshold [V], with its sign | 0.4 | −0.4 |
| `U0` | low-field mobility [m²/Vs] | 0.03 | 0.025 |
| `VSAT` | saturation velocity [m/s] | 1e5 | 8e4 |
| `SS` | subthreshold swing [V/decade] | 0.07 | 0.075 |
| `DIBL` | threshold lowering per volt of V<sub>DS</sub> [V/V] | 0.05 | 0.06 |
| `TOX` | gate oxide thickness [m] | 1e-9 | 1e-9 |
| `CGS`, `CGD` | gate–source and gate–drain capacitance [F] | 1e-15, 1e-16 | 1e-15, 1e-16 |
| `KF`, `AF` | flicker noise coefficient and exponent | 0, 1 | 0, 1 |
| `KT1` | temperature coefficient of the threshold, with its sign [V/K] | −1e-3 | 1e-3 |
| `TNOM` | nominal temperature [°C] | 27 | 27 |

The current from drain to source of an NMOS, with V<sub>GS</sub> and
V<sub>DS</sub>; a PMOS has the same equations in V<sub>SG</sub> and
V<sub>SD</sub>, with its current from source to drain:

- W<sub>eff</sub> = `NFIN`·(2·`HFIN` + `TFIN`), the two sides and the top
  of each fin; C<sub>ox</sub> = 3.9 ε<sub>0</sub>/`TOX`;
  µ = `U0`·(`TNOM`/T)<sup>1.5</sup>.
- V<sub>ov</sub> = V<sub>GS</sub> − V<sub>th</sub>(T) + `DIBL`·V<sub>DS</sub>,
  where V<sub>th</sub>(T) = `VTH` + `KT1`·(T − `TNOM`), its magnitude for a
  PMOS.
- F(v) = 2·s·ln(1 + exp(v/(2·s))) with s = `SS`/ln 10, the interpolation
  function of the EKV model (Enz, Krummenacher and Vittoz, 1995).
  F<sub>S</sub> = F(V<sub>ov</sub>) at the source and
  F<sub>D</sub> = F(V<sub>ov</sub> − V<sub>DS</sub>) at the drain.
- I = W<sub>eff</sub>·C<sub>ox</sub>·F<sub>S</sub>·v/(1 + v/`VSAT`), with the
  velocity v = µ/(2·`L`)·(F<sub>S</sub><sup>2</sup> −
  F<sub>D</sub><sup>2</sup>)/F<sub>S</sub>.
- For V<sub>DS</sub> < 0 the drain is the source of these equations.

One equation holds in every region, so the current and its derivatives have
no jump at the threshold. Its limits, with β = µ·C<sub>ox</sub>·W<sub>eff</sub>/`L`:

| Region | Current |
| --- | --- |
| Above the threshold, V<sub>DS</sub> < V<sub>ov</sub>, slow carriers | β (V<sub>ov</sub> V<sub>DS</sub> − V<sub>DS</sub><sup>2</sup>/2) |
| Saturation | (β/2)·V<sub>ov</sub><sup>2</sup>/(1 + µ·V<sub>ov</sub>/(2·`VSAT`·`L`)), at most W<sub>eff</sub>·C<sub>ox</sub>·`VSAT`·V<sub>ov</sub> |
| Below the threshold | 2·β·s<sup>2</sup>·exp(V<sub>ov</sub>/s)·(1 − exp(−V<sub>DS</sub>/s)): one decade per `SS` of gate voltage |

- 10<sup>−12</sup> S lies between drain and source. `CGS` and `CGD` are
  constant, and the transient integrates them by its method. The noise
  sources are 4kT·(2/3)·g<sub>m</sub> and `KF`·|I<sub>D</sub>|<sup>`AF`</sup>/f.

[KNOWN_ISSUES](../KNOWN_ISSUES.md#device-models) lists what this model
leaves out.

## Directives

"Used" means the program acts on the directive. "Read only" means the
parser stores it, but the program does not use it (the library can).

| Directive | Syntax | Status |
| --- | --- | --- |
| `.OP` | `.OP` | used: operating point (see [below](#how-the-program-chooses-analyses)), with the [operating values](#operating-values-of-transistors-and-diodes) of the transistors and diodes |
| `.DC` | `.DC <src> <start> <stop> <step> [<src2> <start2> <stop2> <step2>]`; `.DC DEC\|OCT <src> <start> <stop> <points>`; `.DC <src> LIST <value> ...` | used; `<src>` is a voltage or current source, a resistor (the resistance as on its line), `TEMP`, the temperature of the circuit in °C, or `PARAM <name>`, a global parameter ([sweeps of `.DC`](#sweeps-of-dc)), and is swept for each value of `<src2>`; as in SPICE, each point starts from the solution of the one before it, and each inner sweep anew; a zero step is an error; so is a sweep of more than 4 294 967 295 values, as with `.STEP`; so is a line with values behind the second sweep, or with a sweep that lacks some (fewer than four values and none of the words above: skipped with a warning; ngspice-47 ignores a ninth value) |
| `.PSS` | `.PSS <period> <step> [MAXITER=n]` | [Driven periodic steady state](PERIODIC_ANALYSIS.md) as the only analysis. Give both times in seconds. The default allows 12 corrections. Saves one verified period. |
| `.TRAN` | `.TRAN <tstep> <tstop> [<tstart> [<tmax>]] [UIC]`, or `.TRAN <tstop>` as in LTspice; without a `tstep`, or with one of 0, it is `tstop`/1000 | used; the program steps by `tstep`, or by `tmax` when it is shorter (with `.OPTIONS ADAPTIVE_STEP=1`, by steps chosen from the truncation error, up to `tmax`), and onto every breakpoint of a source (the corners of `PULSE` and `PWL`, the delays of `SIN` and `EXP`); as in SPICE, the simulation runs from 0 and keeps the points from `tstart` on, with a point on `tstart`; `tstart` must be less than `tstop`, a `tmax` of 0 is not given, and a negative `tmax` is an error |
| `.AC` | `.AC DEC\|OCT\|LIN <n> <fstart> <fstop>` | used; `DEC`, `OCT`: from `<fstart>` up by a fixed ratio while at most `<fstop>` + ratio × `<fstop>` × `RELTOL`, as ngspice-47: `OCT` by 2<sup>1/n</sup>; `DEC` by 10<sup>1/n</sup> when `<fstop>` is less than a decade above `<fstart>` (`.AC DEC 3 10 50` gives 10, 21.54, 46.42 Hz), and otherwise by the ratio that reaches `<fstop>` in floor(`<n>` × the number of decades) steps (`.AC DEC 2 1 50` gives 1, 3.684, 13.57, 50 Hz); `LIN`: `<n>` points in all, both ends included ([known issues](../KNOWN_ISSUES.md#analyses)); `<n>` is a whole number of at least 1, and another is an error |
| `.TEMP` | `.TEMP <t1> [<t2> ...]` (°C) | each temperature must be finite and above −273.15 °C. One value is `.OPTIONS TEMP=<t1>` (as in ngspice-47, which takes one value only); with several, every analysis runs at each value (see [below](#how-the-program-chooses-analyses)) |
| `.OPTIONS`, `.OPTION` | `.OPTIONS <name>=<value> ...` | used; see [Options](#options) |
| `.IC` | `.IC V(<node>)=<value> ...` | used by a transient: with `UIC` it starts from these values, without `UIC` its operating point holds the nodes at them; `V` in either case |
| `.NODESET` | `.NODESET V(<node>)=<value> ...` | used as in SPICE: the operating point is first solved with these nodes held at their values, then the hold is released and the solve goes on from there (with source or gmin stepping or continuation, the values are only the initial guess); `V` in either case |
| `.PARAM`, `.PARAMS` | `.PARAM <name>=<value> ...` or `.PARAM <name>(<a>, ...)=<expr>` | the second form is a `.FUNC` and stands alone on its line; the global lines are read before every other line, as in ngspice-47: an element may use a parameter defined after it, of two definitions of a name the last is used, and an expression takes the other parameters' final values; a definition that cannot be solved is an error |
| `.FUNC` | `.FUNC <name>([<a>[,<b>]...]) {<expr>}` | used in every expression in braces and in the [expressions of elements](#elements-given-by-an-expression), wherever the line is; up to 20 arguments; takes the place of a built-in function of its name; the last definition of a name holds. The body sees its arguments, ExprTk's constants and `e`, the parameters where it is called (in a subcircuit the instance's) and the other functions, as in ngspice-45.2; an argument hides a parameter of its name. In the expression of an element the body may also have `V()`, `I()`, `TIME`, `TEMPER` and `ddt()`, with the nodes of the place that calls it; the name in `V()` is a node, not an argument (ngspice-47). More than 100 nested calls, as of a function that calls itself without an end, are an error |
| `.MODEL` | see [Models](#models) | used |
| `.SUBCKT` / `.ENDS` | `.SUBCKT <name> <pins...> [PARAMS:] [NAME=<default> ...]` | used; a definition may stand in the body of another, and is known there only: it sees the models and parameters around it, not the nodes; `PARAMS:` is optional, on `X` lines too; a `.SUBCKT` without `.ENDS` is an error. A default may be an expression of the other parameters (`q={2*r}` or `q=2*r`), which each instance that gives no value evaluates with its own values. A name that the body does not define is that of the instance around the `X` line, then outwards, and last the global one. The `.PARAM` lines of the body are in no order: the last definition of a name counts, and every line and default sees the final values. A value on the `X` line comes before both, as in ngspice-42 (run 2026-12-18) |
| `.GLOBAL` | `.GLOBAL <node> ...` | used in subcircuit expansion |
| `.INCLUDE`, `.INC` | `.INCLUDE <file>` | used; relative to the directory of the file that includes it |
| `.LIB` / `.ENDL` | `.LIB <file> [<section>]` | used; without a section, the whole file. Blanks or tabs separate the two; a file name in quotes may hold blanks |
| `.IF` / `.ELIF` / `.ELSE` / `.ENDIF` | `.IF (<expr>)` or `.IF(<expr>)`; `.ELSEIF` for `.ELIF` | conditions use the final global `.PARAM` values. In a `.SUBCKT` each instance decides with its own parameters, and `.PARAM` and `.MODEL` lines of a branch count only where it is taken ([rules](spec/MODEL_LIBRARIES.md#2-conditions-in-a-subcircuit)). A condition that cannot be evaluated is a parse error. Use `.ELSEIF` for ngspice-47 compatibility |
| `.END` | `.END` | ignored; lines after it are read, as in ngspice-47 |
| `.PRINT`, `.SAVE` | `.PRINT OP\|DC\|TRAN\|AC\|DISTO\|NOISE <signals>`, `.SAVE <signals>` | `.PRINT DC`, `.PRINT TRAN`, `.PRINT AC` and `.PRINT DISTO` used: their signals are the table of their analysis on standard output (below); `.PRINT OP` prints one line for each signal behind each operating point; `.PRINT NOISE` is read, and the table of `.NOISE` has both spectra without it; `all` stands for every node voltage and branch current; `.SAVE` selects [signals](#output-signals) for operating point, DC sweep, transient, AC and periodic steady-state raw files (ASCII and binary). Node names alone work. Multiple lines combine. Both noise plots are independent of `.SAVE`. `.SAVE all` holds everything, and a signal that names nothing is left out with a warning; the WAV and AC CSV files are not changed. The command `save <signals>` of a `.control` block adds to them for the analyses after it, up to a `reset`; the commands still read every signal |
| `.PROBE` | `.PROBE <signals>`, `.PROBE ALLI` | used, as in ngspice-47: adds the [currents of elements](#output-signals) to the output files, and to the signals of `.SAVE` where there is one. `i(Q1)` without a terminal is every terminal of the element, `ALLI` every terminal of every element of the top level. [`.OPTIONS SAVECURRENTS`](#save-the-currents-of-all-elements) takes the elements in instances too. `@m1[gm]` adds an [operating value](#operating-values-of-transistors-and-diodes); ngspice-47 records the currents of `m1` for it (run 2026-12-28). `p(...)` and `vd(...)` are named in a warning and left out |
| `.FOUR`, `.FOURIER` | `.FOUR <frequency> <signal> ...`, each an [output signal](#output-signals) or an [expression](#expressions-of-signals) | used with `.TRAN`: prints the harmonics and the THD of the last period of each signal after the transient; the phase of each harmonic is that of a sine from the start of that period, as ngspice-47 prints it. If any signal fails, the program processes the other signals, writes the requested transient table, measurements and waveform files, then exits with code 1 before later analyses or temperatures |
| `.STEP` | `.STEP [DEC\|OCT] PARAM <name> <start> <stop> <step>`, `.STEP PARAM <name> LIST <values>` | used: every analysis runs once per value, the netlist read again with the parameter given that value; the parameter needs no `.PARAM` line, since an element, a `.PARAM` or an `.IF` may take it from the `.STEP` line alone; the first `.STEP` line only, a second named in a warning (below) |
| `.TF` | `.TF v(<node>[,<node>])\|i(<element>) <source>`, `v` and `i` in either case (an [output signal](#output-signals)) | used: at the operating point, the small-signal DC gain from the source (an independent voltage or current source) to the output, the input resistance seen by the source and the output resistance at the output, as ngspice-45.2 gives them; printed under `=== Transfer Function ===` after the operating point; for a current output, the gain is that of the current into the terminal and the output resistance 1e20, as ngspice-45.2 prints it; a gain or a resistance that is not finite (`inf` or `nan`, for a gain beyond the range of a number) fails the analysis with exit code 1, where ngspice-45.2 prints `inf` or `nan` |
| `.SENS`, `.SENSITIVITY` | `.SENS <output> [<output> ...] [DC]`, each `v(<node>[,<node>])` or `i(<element>)` (an [output signal](#output-signals)) | used: at the operating point, the derivative of each output by each parameter a device exposes and by the value of each independent source (`DC`), from the circuit linearized there; printed under `=== Sensitivity of <output> ===` as the output's value and one row per parameter (element, parameter, value, sensitivity, and the normalized sensitivity (d output / output) / (d P / P)), the largest normalized sensitivity first. A parameter whose value is 0, or of which the device takes no stepped value (a count such as `NFIN`), has no row and is named in a line `Not computed (...)`. ngspice-45.2 takes one output, gives the same derivatives (`r1`, `v1`, `d1:is`) and prints nothing in batch mode (see [KNOWN_ISSUES.md](../KNOWN_ISSUES.md#netlist-input)) |
| `.SENS` with AC | `.SENS <outputs> AC <LIN/DEC/OCT> <points> <start> <stop>` | Each request sets its own sweep. The table gives frequency, element, parameter, parameter value and the real and imaginary parts of the derivative per unit of parameter. |
| `.PZ` | `.PZ in+ in- out+ out- VOL/CUR POL/ZER/PZ` or `.PZ out+ out- source POL/ZER/PZ` | Prints the DC transfer gain and the requested finite roots in s⁻¹, each as often as its multiplicity, for circuits of any size. Nonlinear devices count with their small signal at the operating point, a resistor with its `AC=` value; a transmission line is an error. `VOL` drives the input pair with a voltage, `CUR` with a current. A voltage source between the input terminals may give the bias and is then the input of `VOL`. |
| `.SP` | `.SP DEC\|OCT\|LIN <n> <fstart> <fstop> [<donoise>]` | used: the S-parameters between the ports, over the frequencies of `.AC` with the same numbers, as in ngspice-47; written to a [Touchstone file](#touchstone-sp). The last `.SP` line counts. The noise parameters that a `<donoise>` of 1 asks for are not computed, with a warning. See [Ports](#ports) |
| `.PORT` | `.PORT <number> <n+> <n-> [Z=<Z0>]` | used: a port, short for the source `Vport<number> <n+> <n-> 0 PORTNUM <number> Z0 <Z0>`; `Z` is 50 Ω by default. Not inside a `.SUBCKT` |
| `.MC`, `.MONTECARLO` | `.MC <runs> DC\|AC\|TRAN [DC\|AC\|TRAN ...] [SEED=<n>]` | used: after the analyses with nominal values, the netlist is read and run `<runs>` times with new numbers of its [random functions](#random-functions). The words name the analyses to repeat: `DC` the operating point and the sweep. The statistics of each `.MEASURE` and of the operating point (the signals of `.SAVE`, if there is one) are printed under `=== Monte Carlo Analysis ===`: mean, standard deviation (over n − 1), minimum, 5 % point, median, 95 % point and maximum; the values are in a [CSV file](#monte-carlo-csv-mc). `SEED` gives the same runs again; without it, or with 0, the seed is random and printed. A run that fails is named in a warning and left out; if all fail, the exit code is 1. Runs again for each value of `.STEP` and `.TEMP`, with the same numbers if `SEED` is given. With a `.CONTROL` block it is not run, with a warning |
| `.WCASE` | `.WCASE DC\|TRAN\|AC <output> MAX\|MIN VAR=<parameter>:<deviation>%[,...] ...` | used: after the analyses with nominal values, the output with every combination of the nominal, the lowest and the highest value of each [parameter](#worst-case-and-optimization). Printed under `=== Worst-Case Analysis ===`: the output and the parameters of the nominal case, of the worst (the `MAX` or the `MIN`) and of the best (the other end). n parameters take 3<sup>n</sup> runs, and n is at most 10. A case that fails is named in a warning and left out; if all fail, the exit code is 1. Runs again for each value of `.STEP` and `.TEMP`. With a `.CONTROL` block it is not run, with a warning |
| `.OPTIMIZE` | `.OPTIMIZE COBYLA\|BOBYQA\|SLSQP\|NELDERMEAD OBJECTIVE=<output> MIN\|MAX\|TARGET=<value> PARAM=<parameter>:<initial>:<lower>:<upper> ... [CONSTRAINT=<output>:<lower>:<upper> ...] [TOL=<x>]` | used: after the analyses with nominal values, the search for the [parameters](#worst-case-and-optimization) within their bounds that give the smallest or the largest output, or the one nearest to `TARGET`. Printed under `=== Optimization ===`: the output, the parameters and the constraints with their bounds. The exit code is 1 if no values meet the constraints. Repeated by `.STEP` and `.TEMP`, and not run with a `.CONTROL` block, as `.WCASE` |
| `.DISTO` | `.DISTO DEC\|OCT\|LIN <n> <fstart> <fstop> [<f2overf1>]` | used: the [distortion of small signals](#small-signal-distortion) that the sources apply with `DISTOF1` and `DISTOF2`; the frequencies are those of `.AC` with the same numbers. The results are the tables of `.PRINT DISTO` and a [CSV file](#distortion-csv). SPICE2's form `.DISTO <rload> <inter>` is an error |
| `.CONTROL` / `.ENDC` | | Runs `op`, `dc`, `tran`, `ac`, `disto`, `tf`, `sens`, `pz`, `noise` and `sp`, whose [results](#results-of-noise-tf-pz-sens-sp-and-disto-in-a-control-block) the commands after them can read. An `alter` applies to subsequent requests, and `altermod` and `alterparam` with `reset` [change a model card or a parameter](#other-parameter-values-in-a-control-block). `set`, `define`, `continue`, `goto` and others [steer the block](#variables-and-functions-in-a-control-block); `quit` or `exit` ends the block. Conditions and `let` take the comparison words `gt`, `lt`, `ge`, `le`, `eq` and `ne` beside the symbols, as in ngspice. [Order and output](#how-the-program-chooses-analyses) |
| `.NOISE` | `.NOISE V(<out>[,<ref>]) <source> DEC\|OCT\|LIN <points> <fstart> <fstop> [<points per summary>]` | used: at each frequency the output noise at V(out, ref), either node of which may be ground, and the input-referred noise, the output noise over the gain from the source (an independent voltage or current source), as ngspice-45.2 gives `onoise_spectrum` and `inoise_spectrum`; a gain below 1e-10 is taken as 1e-10, so that the input-referred noise stays finite where the gain is 0, as ngspice-47 gives it (run 2026-12-06); then `onoise_total` and `inoise_total`, the square root of the integral of the noise power over the sweep, taken as a power of the frequency between points; printed under `=== Noise Analysis ===` after AC. With a number behind `<fstop>`, whatever its value, the [plot of the totals](#results-of-noise-tf-pz-sens-sp-and-disto-in-a-control-block) in a `.control` block lists the part of each element |
| `.MEASURE`, `.MEAS` | `.MEASURE TRAN\|DC\|AC <name> <measure>`, with `<t>` a time, a value of the swept source or a frequency, and `<measure>` one of: `TRIG <signal> VAL=<v> [TD=<t>] [RISE\|FALL\|CROSS=<n>\|LAST] TARG <signal> VAL=<v> ...` (either side may be `AT=<t>`); `FIND <signal> AT=<t>`; `FIND <signal> WHEN <signal>=<v> ...`; `WHEN <signal>=<v> [RISE\|FALL\|CROSS=<n>\|LAST] [TD=<t>] [FROM=<t>] [TO=<t>]`, where `<v>` may be a second signal or a waveform expression such as `par('v(in)-0.25')` or `par({v(in)-0.25})`; `MAX\|MIN\|MAX_AT\|MIN_AT\|PP\|AVG\|RMS\|INTEG <signal> [FROM=<t>] [TO=<t>]`, where `MAX_AT` and `MIN_AT` give the `<t>` of the maximum and the minimum; `PARAM=<expression>` | used after its analysis: each measure is printed under `=== Measurements for Transient Analysis ===` (or `DC`, `AC`) as `<name> = <value>`, followed by `targ=` and `trig=`, `at=` or `from=` and `to=`, as ngspice-45.2 prints them. A signal is `v(<node>)`, `v(<node>,<node>)`, a [current](#output-signals) or an [expression of signals](#expressions-of-signals) `par('...')`, and a value a number, a parameter or an expression of parameters (`VAL={half}`, `AT='tmid'`, `AT=tmid`). In AC the letters after `v` or `i` name a part, as for `.PRINT AC` (`vdb`, `vm`, `vp` in radians, `vr`, `vi`), and `v(<node>)` alone is the real part, as in ngspice-45.2. Between two points of the analysis a waveform is the straight line through them; a crossing on `TD`, `FROM` or `TO` counts; `WHEN <signal>=<signal>` is where the two cross, with `RISE` and `FALL` those of the left signal less the right one. A bare AC signal on the right may name its own part (`vdb(a)=vdb(b)`). A `par` expression in AC uses the small-signal response at the operating point and the part named on the left; `TRIG`/`TARG` gives the target less the trigger (negative when the target comes first); `MAX`, `MIN` and `PP` count the ends of `FROM`..`TO`, and `at=` is the last x of an extreme the waveform has more than once; `AVG`, `RMS` and `INTEG` integrate by the trapezoidal rule. A measure that cannot be evaluated (no such crossing, a time outside the run, an unknown signal) is printed as `<name> failed: <reason>`, the others are printed, and the exit code stays 0, as in ngspice-45.2. A DC sweep whose values fall is measured on its points in their order: `RISE` and `FALL` are those of the points as swept, `TRIG`/`TARG` and `INTEG` come out negative, `FROM` and `TO` name the two ends of an interval in either order, and `TD` is where the count of crossings starts on the way down. A nested sweep is measured once for each value of its outer source, on the inner sweep of the first source at that value, each group printed under `<outer source> = <value>:`, and a `PARAM` names the measures of its own group. `PARAM=<expression>` (in quotes, in braces or bare) (also `PARAM <expression>`) is an expression of measures, the global parameters and the `.FUNC` functions, evaluated after the other measures in the order of the netlist, as in ngspice-45.2: it may name a measure that stands after it and a `PARAM` before it, a measure hides a parameter of its name, and it fails when it names a measure that failed or a `PARAM` after it. A `PARAM` that names a measure of another analysis is evaluated after all analyses and printed under `=== Measurements of Several Analyses ===`; a name that its own analysis and another have is that of its own. `GOAL`, `MINVAL` and `WEIGHT`, for the optimizers of other simulators, are left out with a warning: [`.OPTIMIZE`](#worst-case-and-optimization) has `TARGET`. A value behind `=` in `WHEN`, `VAL` and the `AT` of `FIND` may be an expression with measures that stand before it, `WHEN vm(out)=top/sqrt(2)`, and such a measure is evaluated in the order of the `PARAM`s; `TRIG v(a)=0.5` stands for `TRIG v(a) VAL=0.5`. As in LTspice, `FROM 0 TO 1m` stands for `FROM=0 TO=1m` (so for `AT`, `VAL`, `TD` and the edges), `AVG V(a)*I(R1)` for `AVG par('V(a)*I(R1)')`, and the analysis may be left out in a netlist with only one of `.TRAN`, `.DC` and `.AC`. A line of another analysis (`SP`, `NOISE`) or of another form (`DERIV`) is named in a warning and not evaluated, and so is a measure in a netlist without its analysis. The `meas` command of a `.control` block is read as this directive, and takes `sp` too, by the rules of AC (see [KNOWN_ISSUES.md](../KNOWN_ISSUES.md#netlist-input)) |
| `.TITLE`, others | | ignored; each name in one warning |

### Output signals

The outputs of a netlist are the voltages of nodes, `v(<node>)`, `v(<n1>,<n2>)`, and
the currents into the terminals of elements. This holds for `.PRINT`, `.SAVE`, `.PROBE`,
`.MEASURE`, `.FOUR`, `.TF`, `.SENS`, `.WCASE`, `.OPTIMIZE` and `.MC`, and for the
commands `print`, `meas`, `tf` and `sens` of a `.control` block:

```spice
.print tran v(out) i(R1) id(M1) ic(X1.Q3) ix(X1:vdd)
.meas tran peak max id(M1) from=1u to=5u
```

| Written | The current |
| --- | --- |
| `i(R1)` | into the first terminal: from the first node to the second of `R`, `L`, `C`, `D`, `B`, `G`, `F`, `I`, `S`, `W` and voltage sources; into the collector of `Q`, the drain of `M`, `J` and `Z`, the first pin of `X` |
| `i(M1,3)`, `i(M1,s)`, `i(M1:s)`, `is(M1)` | into the terminal of that number on the element's line, or of that letter: `d`, `g`, `s`, `b` of `M`, `J` and `Z`; `c`, `b`, `e`, `s` of `Q` |
| `i(X1:out)`, `ix(X1:out)`, `i(X1,2)` | into a pin of a subcircuit, by its name on the `.SUBCKT` line or by its number |
| `i(X1.R1)`, `id(X1.X2.M3)` | of an element inside an instance |
| `@m1[id]`, `@r1[i]`, `@m.x1.m1[id]` | the same currents, as ngspice writes them |

- **The [operating values](#operating-values-of-transistors-and-diodes) of transistors and
  diodes** are outputs too, `@m1[gm]`, `@m.x1.m1[vth]`, `@d1[gd]`: in `.PRINT DC` and `TRAN`,
  `.MEASURE DC` and `TRAN`, `.FOUR`, `.SAVE` and `par('...')`. So `par('@m1[gm]/@m1[id]')` over
  a `.DC` sweep gives gm/ID. They are taken at each point with the temperature that the device has
  there. The output files hold those that `.SAVE` or `.PROBE` names.
- **In AC the letters of a part come before the bracket,** `im(C1)`, `idb(Q1,b)`,
  `ip(M1:s)`: `r`, `i`, `m`, `p` and `db`. The terminal goes behind the name of the element.
- **A current is positive into the terminal,** so that of a battery that
  delivers power is negative, and the currents of all terminals of an element add up to 0. In
  the transient they include the charging currents.
- **The names in the results** are those of ngspice-47's raw files: `i(R1)`,
  `i(M1:d)`, `i(Q1:b)`, `i(X1:out)`; the files have them in lower case.
- **How it works:** a 0 V source goes in series with the terminal, as with
  ngspice's `.probe`. The voltages of the circuit do not change. The
  currents stand in the tables, in the raw files and in the measures, but
  the sources and the nodes between them and the elements do not.
- **An element in an instance with `M=2`** stands for its copies, and its current
  is the sum of theirs.
- **A name that is no element, terminal or value** is left as it is, and its line names it
  in a warning or an error. A `K` and an `A` element have no currents.

ngspice-47 reads such currents of elements other than voltage sources only on `.probe`
lines, and those of elements in instances not at all (run 2026-12-25), but for the vectors
`@r.x1.r1[i]` of its option `SAVECURRENTS`. The `I(...)` of a
[`B` expression](#behavioural-sources) reads the first terminal of an element of its own level.

#### Save the currents of all elements

`.OPTIONS SAVECURRENTS` puts the current into every terminal of every element in the
output files, those of elements inside subcircuits too, as in ngspice:

```spice
.options savecurrents
.save v(out)
```

- **Where the currents appear.** Raw files for operating points, DC sweeps, transients, AC and periodic
  steady state include the currents alongside the signals selected by `.SAVE` or, by default, all node voltages.
  Both noise plots are unchanged. The operating point on standard output also includes the currents.
  The tables printed by `.PRINT` stay the same. To include currents in the AC table, name them in `.PRINT AC`.
- **The names** are those above, `i(r1)`, `i(m1:d)`, `i(x1.r1)`. ngspice-47 writes `i(@r1[i])`,
  `i(@m1[id])`, `i(@r.x1.r1[i])` for the same currents, with the same signs (run 2026-12-26). A
  bipolar transistor with a current into its substrate is the exception: there ngspice's `@q1[is]` has the
  other sign, and `@q1[ic]` and `@q1[ie]` are not the currents of the wires. Voltage sources in the wires show,
  in both programs, the values that `i(q1:c)`, `i(q1:e)` and `i(q1:s)` have here.
- **The pins of an `X` line** are not among them; `.PROBE` adds them. `.PROBE ALLI` takes the
  elements of the top level and these pins.
- **`SAVECURRENTS=0`** turns it off. In ngspice-47 it is on also then.
- **`SAVECURRENTS_MOS1`, `_BSIM3` and `_BSIM4`** do the same here, with a warning: ngspice adds the inner
  currents of these transistors, such as `@m1[ibd]`, which are no outputs here.
- **The cost:** each current is one more unknown of the circuit. A transient with 4000 elements took
  0.42 s instead of 0.14 s, and its raw file was 4.5 times as long. In a large circuit name the
  currents you need in `.PROBE` or `.SAVE`.

#### Expressions of signals

`.PRINT DC`, `TRAN` and `AC`, `.FOUR` and `.MEASURE` also take an expression of signals, in
`par('...')` or `par({...})`. So the power in a transistor and the energy of a pulse need no
extra elements:

```spice
.print tran v(d) par('v(d,s)*id(M1)')
.meas tran pavg avg par('v(d,s)*id(M1)') from=1m to=2m
.meas tran eon integ par('v(d,s)*id(M1)') from=1u to=1.2u
```

- **It may hold** voltages, currents, `TIME`, the global `.PARAM` values, the `.FUNC`
  functions and the functions of [expressions](#expressions). `TEMPER`, `ddt()`,
  integrals and delays are errors.
- **In AC it is the small-signal response** of the expression at the operating point, a
  complex number like a voltage. So `par('v(a)*i(R1)')` is V·i + I·v, with the DC values V and I,
  not the product of the two phasors. ngspice-47 gives the same (run 2026-12-25). A measure takes
  its real part, or in `WHEN` the part that the signal on the left names.
- **An expression that cannot be evaluated** is left out of the table with a warning, and
  its measure fails with the reason.
- `.PRINT DISTO`, `.SAVE`, `.TF` and `.SENS` do not take it.
- **`.PRINT DC`, `TRAN` and `OP`, `print` and `wrdata` also take the bare form** `v(a)-v(b)`,
  without blanks but in `print` and `wrdata`. `.PRINT AC` does not. The commands do in AC too, and compute with
  the phasors as ngspice does: `print v(a)*i(R1)` is their product, another value than `par('...')`.
  [Waveforms in the commands](#waveforms-in-the-commands-of-a-control-block)

### Operating values of transistors and diodes

After the voltages and currents, `.OP` prints how each transistor and diode is biased. For
[mos_amplifier.sp](../examples/mos_amplifier.sp), in columns separated by tabs:

```text
=== Device Operating Points ===
Device  id           vgs  vds      vbs  vth  vdsat  gm           gds       gmb  cgs  cgd  cgb
M1      4.79707e-05  1    1.32029  0    0.7  0.3    0.000319804  2.25e-06  0    0    0    0
```

| Devices | Values |
| --- | --- |
| `M` of level 1, 3, 8/49, 14/54 | `id` `vgs` `vds` `vbs` `vth` `vdsat` `gm` `gds` `gmb` `cgs` `cgd` `cgb` |
| `J`, `Z`, and `M` with a `VDMOS` card | `id` `vgs` `vds` `vth` `gm` `gds` `cgs` `cgd` |
| `M` of level 10, 11 | `id` `vgs` `vds` `vth` `gm` `gds` |
| `M` of level 12, 20, 21 | `id` `vgs` `vds` `gm` `gds` |
| `Q` | `ic` `ib` `vbe` `vbc` `vce` `gm` `gpi` `gmu` `go` `cpi` `cmu` |
| `D` | `id` `vd` `gd` `cd` |

| Value | Meaning |
| --- | --- |
| `id`, `ic`, `ib` [A] | the current of the channel into the drain, and those into the collector and the base |
| `vgs`, `vds`, `vbs`, `vbe`, `vbc`, `vce`, `vd` [V] | the voltages between the terminals of the inner device, behind its series resistances |
| `vth` [V] | the threshold voltage at this bias, with body effect and DIBL where the model has them; the pinch-off voltage of `J` and `Z` |
| `vdsat` [V] | the drain voltage at which the channel saturates |
| `gm`, `gds`, `gmb` [S] | the change of `id` with `vgs`, `vds` and `vbs` |
| `gm`, `gpi`, `gmu`, `go` [S] | of a `Q`, the hybrid-π circuit: `gm` and `go` from collector to emitter, `gpi` from base to emitter, `gmu` from base to collector |
| `cgs`, `cgd`, `cgb` [F] | the change of the gate's charge with the voltage of source, drain and bulk, the overlaps included |
| `cpi`, `cmu`, `cd` [F] | the capacitances of base–emitter, base–collector and of the diode: depletion and diffusion |

- **The signs are those at the terminals.** In a P device that conducts, `id`, `vgs`,
  `vds`, `vth` and `vdsat` are negative, as `ic` and `vbe` of a PNP. The conductances and
  capacitances are positive. ngspice-47 lists most of these values of a P device as those of an
  N device.
- With `M=<n>` the currents, conductances and capacitances are those of all copies.
- `MV#body` is the body diode of the power MOSFET `MV`.
- The values come from the same functions as the analyses
  (`Device::operating_values`). For the levels 1, 3, 8 and 14, compared at one bias, `id`, `gm`,
  `gds`, `gmb`, `vth` and `vdsat` agree with ngspice-47 in every digit it prints (run
  2026-12-25). Its capacitances of BSIM4 leave out the overlaps.
- `IGBT`s, `SCR`s, `TRIAC`s and switches have no such values.
- `@m1[gm]` is the same value at each point of a DC sweep or a transient
  ([output signals](#output-signals)).

### Small-signal distortion

`.DISTO` gives the harmonics and the intermodulation products that the curved
characteristics of the devices make of small sine waves:

```spice
V1 in 0 DC 0.65 DISTOF1 1m DISTOF2 1m
.DISTO DEC 10 1k 100meg         ; one tone: 2f1 and 3f1
.DISTO DEC 10 1k 100meg 0.9     ; two tones: f1+f2, f1-f2 and 2f1-f2
.PRINT DISTO v(out)
```

| Line | Tones | Products, and their ratios to the response at f1 |
| --- | --- | --- |
| without `<f2overf1>` | f1, the frequency of the sweep, with the amplitudes of `DISTOF1` | 2f1 (`HD2`) and 3f1 (`HD3`) |
| with `<f2overf1>`, above 0 and below 1 | f1, and f2 = `<f2overf1>` × `<fstart>`, which stays there, with the amplitudes of `DISTOF2` | f1+f2 and f1−f2 (`IM2`), 2f1−f2 (`IM3`) |

- **The values are phasors with the peak amplitudes** for the amplitudes that the
  sources give, as in ngspice. The second-order products (2f1, f1±f2) go with the
  square of the amplitudes, the third-order ones (3f1, 2f1−f2) with the cube.
- **The amplitudes must be small,** so that the terms after the third order do not
  matter: well below 26 mV across a junction. For larger ones use the harmonics
  of a transient (`.FOUR`).
- **The method** is the Volterra series around the operating point up to the
  third order, as in ngspice. The second and third derivatives of every device
  come from its AC stamps at voltages beside the operating point. So `.DISTO`
  works for every nonlinear device, also for BSIM4 and `B` sources.
- **Two components can fall on one frequency:** at f1 = 2·f2 the product f1−f2
  has the frequency of f2 itself. The program gives each product for itself; in the
  circuit they add up. An `<f2overf1>` such as 0.49 instead of 0.5 keeps them apart.
- **Errors:** no source has `DISTOF1`; `<f2overf1>` is given, but no source has
  `DISTOF2`; a `B` source is not linear in its `ddt()`, as with a product of two,
  `abs(ddt(V(a)))` or one inside another, or it has an
  [integral or a delay](#integrals-and-delays); a BSIM4 transistor has
  [`ACNQSMOD=1`](#the-delay-of-bsim4s-channel-charge).
- **A corner of an equation at the operating point,** as that of `abs(V(a))` at
  0 V, has no series. A warning names the device.
- **Approximations:** the excess phase `PTF` of a bipolar transistor counts to
  its first order in the frequency. Switches stay as they are at the operating
  point.

### How the program chooses analyses

- Use [`.PSS`](PERIODIC_ANALYSIS.md) on its own. It finds the periodic steady state of a driven circuit and returns one period.
- The program runs the analyses that the parser has read: the operating
  point for `.OP`, the DC sweep for a complete `.DC` line, the transient
  for a complete `.TRAN` line, AC for `.AC`, the transfer function for
  `.TF`, the poles and zeros for `.PZ`, the sensitivities for `.SENS`,
  the S-parameters for `.SP`, distortion for `.DISTO` and noise for `.NOISE`,
  in the order shown below.
- The commands of a `.control` block that its branches and loops select come
  before the lines, each in its place, as in ngspice. An assignment such as
  `alter R1=3k` or `alter @V1[dc]=2` applies from the next command onward, and
  so to the lines, up to a [`reset`](#other-parameter-values-in-a-control-block). `run` runs all the lines where it stands, as often as the
  block has it; they do not follow the block then (ngspice-47 runs them once
  more). `print` adds signals to the named table (for example `print tran v(b)`)
  or to that of the analysis before it when the type is omitted.
  After `op` it prints the values, as `.PRINT OP` does. `meas` uses the syntax of `.MEASURE`.
  [`v(b)[3]`, `let x=v(b)[3]` and `echo`](#numbers-from-the-results-in-a-control-block) take single numbers from the results,
  and [`let p=v(a)*i(V1)`](#waveforms-in-the-commands-of-a-control-block) computes a waveform.
  `wrdata` writes signals of the analysis before it to a [table in a file](#table-files-wrdata), and `write` to a
  [raw file](#raw-files-of-a-control-block-write).
  `setplot tran1` turns `print`, `wrdata` and `write` to an earlier analysis, by the name that ngspice
  gives its result, and [`load`](#raw-files-as-a-reference-load) reads the results in a raw file. The results of
  [`noise`, `tf`, `pz`, `sens`, `sp` and `disto`](#results-of-noise-tf-pz-sens-sp-and-disto-in-a-control-block) have names of their own.
  [`linearize`, `fft`, `psd`, `spec` and `fourier`](#spectra-in-a-control-block) make even times and spectra of a transient,
  and [`save`](#directives) adds signals to those of `.SAVE`. `option` and `set` [change the options](#other-options-in-a-control-block), such as `temp`, for the analyses
  after them. [Variables, functions and jumps](#variables-and-functions-in-a-control-block) and
  [plots and text files](#plots-and-text-files-in-a-control-block) have sections of their own. `plot` is logged and not executed.
- An analysis line counts as every other directive
  does: joined to its `+` continuation lines, in the text of `.INCLUDE`
  and `.LIB` files, in the branch of `.IF` that is taken; a comment never
  counts, and `.OPTIONS` is no analysis line. With both `.OP` and `.DC`,
  both run, as in ngspice-45.2 (run 2026-11-28).
- Of several `.DC`, `.TRAN`, `.AC` or `.DISTO` lines each is run, in the order of the
  lines (ngspice-47 begins with the last), with all signals of `.PRINT` and all measures of its analysis. The raw
  files hold every plot; the WAV and CSV files hold the last. The same
  goes for `.TF`, `.PZ`, `.SENS`, `.NOISE`, `.WCASE` and `.OPTIMIZE`. Of `.SP` and
  `.MC` only the last line is run, with a warning. `.MC`, `.WCASE` and
  `.OPTIMIZE` repeat the last `.DC`, `.TRAN` and `.AC` line, with a warning, and
  so does a [session](MIXED_SIGNAL.md) with a host. Commands `dc`, `tran`, `ac`,
  `disto`, `op` and `sp` in a `.control` block without `run` take the place of the lines
  of their analysis.
- With no analysis line, the program runs the operating point as for
  `.OP`: it prints the voltages and currents and writes the output files.
- With a `.TEMP` list of several values, all of this runs once per value,
  after a line `=== Temperature <t> °C ===`. The raw files hold the plots
  of every run, one after another; the WAV, CSV and Touchstone files of a run
  carry its temperature before their extension (`out_27C.wav`,
  `out_ac_27C.csv`).

```mermaid
flowchart TD
  I[netlist] --> B{".PSS?"}
  B -- yes --> PS["periodic steady state only"]
  B -- no --> N["select other analyses"]
  N --> P{"parser: complete .DC?"}
  P -- yes --> SW["DC sweep"]
  N --> S{"parser: .OP, or no analysis line at all?"}
  S -- yes --> OP["operating point"]
  N --> Z{".PZ?"}
  Z -- yes --> PZ["poles and zeros"]
  N --> F{"parser: .TF?"}
  F -- yes --> TF["transfer function"]
  N --> E{"parser: .SENS?"}
  E -- yes --> SE["sensitivity"]
  N --> TS{"parser: complete .TRAN?"}
  TS -- yes --> TR["transient, then .FOUR"]
  N --> A{"parser: .AC?"}
  A -- yes --> AC["AC"]
  N --> SP{"parser: .SP?"}
  SP -- yes --> SM["S-parameters"]
  N --> D{"parser: .DISTO?"}
  D -- yes --> DI["distortion"]
  N --> Q{"parser: .NOISE?"}
  Q -- yes --> NO["noise"]
```

The lines run in this order: DC sweep, operating point, poles and zeros, transfer
function, sensitivity, transient, AC, S-parameters, distortion, noise. What each run prints and writes:

| Run | Standard output | `--raw-out`, `--raw-binary-out` | `--wav-out` | AC CSV |
| --- | --- | --- | --- | --- |
| DC sweep | a summary, then the table of `.PRINT DC`, then the measures of `.MEASURE DC` | yes | — | — |
| operating point | voltages and currents | yes | — | — |
| poles and zeros | the DC transfer gain and the requested roots | — | — | — |
| transfer function | the gain, and the input and output resistances | — | — | — |
| sensitivity | DC output and parameter derivatives, or complex AC derivatives per parameter and frequency | — | — | — |
| periodic steady state | points, corrections, periods evaluated, steps, iterations, residual ratio and elapsed time | yes | — | — |
| transient | the results of `.FOUR`, then the table of `.PRINT TRAN`, then the measures of `.MEASURE TRAN` | yes | yes | — |
| AC | the table of `.PRINT AC`, then the measures of `.MEASURE AC` | complex plot | — | always, named after `-o` or the netlist |
| S-parameters | — (the results are in the [Touchstone file](#touchstone-sp)) | — | — | — |
| distortion | the tables of `.PRINT DISTO` | — | — | — (always its own [CSV file](#distortion-csv)) |
| noise | the output noise and the input-referred noise at each frequency, then their totals over the sweep | yes, two plots | — | — |

The `PARAM` measures of several analyses come last.

### Sweeps of `.DC`

A sweep of `.DC` moves a source, a resistor, the temperature or a parameter of the netlist:

```spice
Which load takes the most power
.param rload=1k
V1 in 0 5
R1 in out 1k
R2 out 0 {rload}
.dc param rload 100 10k 100                       ; from 100 to 10k in steps of 100
.print dc v(out) par('v(out)^2/rload')
.measure dc pmax MAX par('v(out)^2/rload')
.measure dc rbest MAX_AT par('v(out)^2/rload')
.end
```

This finds the load that takes the most power: 6.25 mW at 1 kΩ.

| Form | Values |
| --- | --- |
| `.DC V1 0 5 0.1`, `.DC LIN V1 0 5 0.1` | from 0 to 5 in steps of 0.1 |
| `.DC DEC R1 100 100k 10`, `.DC OCT ...` | 10 points per decade, or per octave, both ends included; the ends are above 0 |
| `.DC TEMP LIST -40 27 125` | these, in this order; they may go up and down again, but a `.MEASURE DC` needs values that only rise or only fall |
| `.DC PARAM rload 1k 10k 1k` | a parameter, with each of the forms above |
| `.DC V1 0 5 0.1 PARAM rload LIST 1k 3k` | two sweeps: `V1` from 0 to 5 for each value of `rload` |

The command `dc` of a `.control` block takes the same forms. `DEC`, `OCT`, `LIST` and `PARAM` are those of
PSpice's `.DC`; ngspice-47 has none of them. Against PSpice itself the results are not confirmed.

**A swept parameter** is a global one, of a `.PARAM` line. The program reads the netlist again for each value:

- Everything computed from it follows: elements, models, subcircuits, other parameters and `.IF`. An `.IF` that gives
  the circuit other nodes or voltage sources is an error.
- In the expressions of `.PRINT DC` and `.MEASURE DC`, as above, the parameters have the values of each point.
- The circuit temperature, the options of the solver and the lines of the analyses keep the values that they have
  without the sweep.
- Each point starts from the solution of the one before it, and a [switch](#switches) keeps its state, as with a swept source.
- The sweep stands above the values of `.STEP` and `alterparam`, and ends with the analysis. What `alter` has changed stays so
  during the sweep.
- A value with which the netlist cannot be read, such as a `SCALE` of 0, is an error that names it.
- To sweep a parameter of a model, write it as a parameter on the card: `.model dm D(IS={is0})` with `.dc dec param is0 1f 1p 5`.
  PSpice's `.DC NPN QFAST(IS) ...` is not read.

For a large circuit such a sweep takes longer than one of a source, which reads the netlist once: 50 points of a
circuit of 4000 elements took 3.7 s and 0.1 s (one computer, 2026-12-26).

### Numbers from the results in a `.control` block

The commands `let`, `if`, `while`, `alter`, `print` and `echo` compute with the results of the
analysis before them: one point of a waveform, and the measures of `meas`.

```spice
.control
foreach r 1k 2k 5k
  alter R1 = $r
  tran 10n 20u
  meas tran t50 when v(out)=0.5
  let f = 1/t50
  if f > 500k
    print f v(out)[length(v(out))-1]
    echo fast with R1 = $r: $&t50 s
  end
end
.endc
```

| Written | The number |
| --- | --- |
| `v(b)[3]`, `v(a,b)[3]`, `i(V1)[3]`, `@m1[gm][3]` | the signal at point 3; the first point is `[0]` |
| `(v(a)-v(b))[3]`, `abs(v(b))[3]` | an expression of signals at that point |
| `time[3]`, `frequency[3]` | the time in a transient, the frequency in AC |
| `length(v(b))` | how many points the analysis has |
| `t50` | a measure of this analysis, by `meas` or a `.MEASURE` line |
| `v(b)` | after `op`, which has one point, the signal itself |
| `b[3]`, `v1#branch[3]` | ngspice's names of `v(b)[3]` and `i(V1)[3]` |

- **The number of the point** is an expression too, `v(b)[i+1]`, and goes to the nearest whole number. Outside
  the points the first or the last one is taken, with a warning. In a nested DC sweep the points of
  one inner sweep follow those of the one before.
- **In AC a voltage is complex.** `print v(b)[1]` prints the real and the imaginary part, `0.5,-0.003`, and
  `let x = v(b)[1]` is a [complex number](#complex-numbers-in-the-commands) too. For a real one take
  `vm(b)[1]`, `vdb(b)[1]`, `vp(b)[1]`, `vr(b)[1]` or `vi(b)[1]`.
- **`print`** writes a number as a line, `v(b)[3] = 1.5`, behind the output of the analysis. Waveforms go to
  its table as before.
- **A node's name alone is its voltage:** `print b`, `let p = b*2`, `wrdata f.txt b` and `meas tran t when b=1` read `v(b)`, and
  `tran1.b` and `x1.in` work too. A variable, a measure and `time` come before a node of the same name, and a node
  before `e` and `pi`. In an expression a parameter of the netlist also comes before the node, with
  a warning; ngspice does not read parameters there. Alone, `print vdd` is the node.
- **`echo`** writes its text there too, with `$&x` for a variable or a measure and `$r` for a word of `foreach` or
  [`set`](#variables-and-functions-in-a-control-block). Quotes keep blanks, and `echo -n` does not end the line. `echo x > file` writes
  to a [file](#plots-and-text-files-in-a-control-block), and so does `print`.
- **How long a variable lives:** `$&x` knows one that was set behind an analysis up to the next analysis, as in
  ngspice, and one that was set before the first analysis to the end. A bare `x` in an expression keeps its
  value in both cases; in ngspice it does not.
- **A measure with the name of a variable** takes its place. A variable from before the first analysis gets the
  measured value and keeps it, so that `let worst = 0` and then `meas tran worst max v(b)` in a loop leave the
  last one. Any other variable ends there, and behind the next analysis its bare name is unknown. While a
  failed measure stands for the name, reading it is an error, where ngspice-47 gives the old value; behind the
  next analysis the variable has that value here too.
- **Another analysis:** `tran1.v(b)[3]`, `tran1.t50` or `tran1.x`, or `setplot tran1` before the command.
- **A transient has other points here than in ngspice,** so `v(b)[3]` there is the value at another time. For
  a given time use `meas tran x find v(b) at=2u`.
- `v(b)[2,4]` is a [part of the waveform](#ranges-points-and-rows-in-a-control-block).
- The program goes through all the commands first and writes the output then. Up to there it keeps the
  results that commands have read, so that a loop over many large transients needs memory for all of them.

Where the list names no difference, these rules are those of ngspice-47 (run 2026-12-26). It does not know the
measures of `.MEASURE` lines in the block.

### Waveforms in the commands of a `.control` block

Where the value of `let` is a waveform, the variable holds all its points:

```spice
.control
tran 10n 20u
let p = -v(in)*i(V1)
let e = integ(p)
print p e
print vecmax(p) e[length(e)-1]
ac dec 20 1k 10Meg
let gain = v(out)/v(in)
let g = db(gain)
print g 180/pi*cph(gain)
meas ac fc when g=-3
.endc
```

`p` is the power that `V1` delivers, `e` the energy up to each time, and `fc` the corner frequency. A waveform
variable stands in `print` (a column of the table), `wrdata`, `meas`, other expressions of `let`, `p[3]` and
`length(p)`.

| Function | Value |
| --- | --- |
| `mean(p)` | one number: the mean of the points. For the mean over time, whose points lie at unequal distances, take `meas tran x avg p` |
| `vecmax(p)`, `maximum(p)`, `vecmin(p)`, `minimum(p)` | the largest and the smallest value |
| `stddev(p)` | the standard deviation of the points, over their number less one |
| `avg(p)` | a waveform: at each point the mean of the points up to it |
| `norm(p)` | a waveform: `p` over its largest magnitude; an error where `p` is 0 at every point |
| `integ(p)` | a waveform: the integral over the time, the frequency or the swept value by trapezoids, from 0 on |
| `deriv(p)` | the slope at each point, of the parabola through it and its neighbours |
| `abs(p)`, `sqrt(p)`, `exp(p)` ... | the function at each point |
| `mag(h)`, `db(h)`, `ph(h)`, `real(h)`, `imag(h)` | in AC the magnitude, 20 log10 of it, the phase in radians, and the two parts. `magnitude`, `phase`, `re` and `im` are other names |
| `cph(h)` | the phase without jumps of 2π |
| `group_delay(h)` | the group delay in seconds, −dφ/dω: `print group_delay(v(out))` |
| `conj(h)`, `j(h)` | the conjugate, and i times h |

- **The numbers in the expression** are those at the `let`: `let p = k*v(a)` stays as it is when `k` changes.
- **It belongs to its analysis.** Behind the next one it is `tran1.p`, and `setplot tran1` turns back to it. So
  `let d = v(b) - tran1.v(b)` compares two runs. The two waveforms need the same number of points; ngspice-47
  goes on with the last value of the shorter one.
- **A name from before the first analysis,** `let p = 0`, stays to the end with a waveform too: behind the next analysis
  `p` is what it was, with its own times.
- **In AC the numbers are complex,** with `+ - * / ^`, the functions of the table, `sqrt`, `exp`, `ln`, `log` and
  `log10`. `print` and `wrdata` write the real and the imaginary part, also when such a waveform
  belongs to another analysis, `let q = v(a)*ac1.x` behind `dc`. `meas`, `vecmax()` and the comparisons
  need a real waveform: `vecmax(mag(gain))`. `mean()` takes a complex one. `im(V1)` with the bare name of an element is the
  magnitude of its current; for a variable write `imag(h)`.
- **`if`, `while` and `alter` need one number:** `if vecmax(p) > 1`. ngspice-47 takes a waveform there, and it is
  true when one of its points is not 0.
- In a nested DC sweep `integ` and `deriv` begin anew with each inner sweep; in ngspice-47 `deriv` goes on over the jump.
- **A function of `.FUNC`** comes before one of the table that has its name.
- **`fft()` of `let` is not there,** and gives an error: take the command [`fft`](#spectra-in-a-control-block). The files of `--raw-out` and `--raw-binary-out` have the signals of the circuit, and no variables: write these with `write` or `wrdata`.

Where the list names no difference, the rules are those of ngspice-47 (run 2026-12-26).

### Spectra in a `.control` block

`fft` computes the spectra of a transient, and `linearize` first gives it the even times that they need:

```spice
The harmonics of a clipped sine
V1 in 0 SIN(0 2 1k)
R1 in out 1k
D1 out 0 dd
.model dd D(IS=1e-14)
.control
tran 5u 9.995m
linearize
set specwindow=none
fft out in
print db(out)[10] db(out)[20] db(out)[30]
wrdata spectrum.txt db(out)
setplot tran2
fourier 1k v(out)
.endc
.end
```

The harmonics at 1, 2 and 3 kHz have 3.0, −9.1 and −19.4 dB, relative to 1 V.

| Command | What it does |
| --- | --- |
| `linearize`, `linearize v(b) p` | the transient before it at the times TSTART, TSTART + TSTEP ... up to TSTOP, interpolated linearly: all signals and the waveforms of `let`, or those named |
| `fft v(b) p v(a)-v(b)` | the spectra of signals, variables and expressions |
| `psd 5 v(b)` | the power density in V²/Hz, each value the mean of 5 lines; prints the total power and its root |
| `spec 0 5k 50 v(b)` | the spectrum at the frequencies 0, 50 Hz ... 5 kHz |
| `fourier 1k v(b)` | prints the harmonics of 1 kHz over the last period, as [`.FOUR`](#directives) does |
| `set specwindow=blackman` | the window of the next `fft`, `psd` or `spec` (below) |
| `set nfreqs=20` | the lines of the next `fourier`, with the mean: 19 harmonics. Without it there are 10 |

- **Each result is a new plot,** and the commands after it read this one: `linearize` makes `tran2` of `tran1`, and `fft`
  then `sp2`. `setplot tran1` turns back, and `tran1.v(b)` reads from there.
- **A spectrum** has N/2 + 1 lines from 0 Hz on for N points, 1/(N·TSTEP) apart. Each value is complex, with
  the peak amplitude and the phase of a cosine: `SIN(0 2 1k)` gives 2 at −π/2. The line at 0 Hz is the mean. `print`, `let`, `wrdata` and `write` take it like a result of
  AC: `mag(b)`, `db(b)`, `ph(b)`, `vdb(b)`, `frequency`. A spectrum has only the signals that `fft` named.
- **`psd`** squares the lines of `fft`: their sum times the distance of the lines is the mean square of the waveform times the window. So
  `psd 1` of a sine of 2 V gives 2 V² with the window `none`. ngspice-47 sets its lines one part in N too far apart, so that its values
  differ, by 1 to 3 % for 100 points and by more in the first lines of a mean, and writes them as complex numbers.
- **`spec`** takes any step that is no less than one over the length of the transient, and integrates over that length by trapezoids. For frequencies
  between the lines of `fft`, or a few of them. It starts where it is told to and has the phase of `fft`; ngspice-47 begins at a multiple of the step
  and gives the phase with the other sign. The amplitudes are the same.
- **Measures:** `meas sp fmax max_at vm(b)` reads such a plot like one of `sp`.
- **Whole periods** put a harmonic on a line. The points from 0 to 9.995 ms above are 10 periods of 1 kHz; up to 10 ms
  they would be one too many, and part of each harmonic would fall on the lines beside it. A window makes this part small.
- **Uneven times give no spectrum,** neither with `psd` and `spec`, but a warning that names `linearize`. A transient with fixed steps can have them too, because
  the edges of its sources get points of their own. ngspice-47 takes any times for even ones, without a message.
- **Other times for `linearize`:** `let lin-tstart=1m`, `let lin-tstop=5m` and `let lin-tstep=2u` before it take
  the place of those of the `tran`. No point lies behind TSTOP; ngspice-47 rounds the number of steps and may give one.
- The program prints the tables and measures that the commands ask of such a plot. The files of `--raw-binary-out`, `--raw-out` and
  `--wav-out` have the transient alone; `write` writes the plots.
- **Not there:** the variable `polydegree` of `fourier`.

| Window (`specwindow`) | Use |
| --- | --- |
| `hanning` (also `hann`, `cosine`), without a `set` | any signal |
| `none` (also `rectangular`) | whole periods: each harmonic on one line |
| `hamming`, `bartlet` (also `bartlett`, `triangle`) | as `hanning`, with other sides |
| `blackman`, `blackmanharris` | small lines beside a large one |
| `flattop` | the amplitude of a line between two frequencies |
| `gaussian` | with its order `set specwindoworder=3`, from 2 on; 2 without it. Its amplitudes are 0.7 % too small at order 2 and up to 4 % too large above |

A window keeps the amplitude of a line and spreads it over its neighbours. Where the list names no difference, values, windows and
names of the plots are those of ngspice-47 (run 2026-12-27).

### Results of `noise`, `tf`, `pz`, `sens`, `sp` and `disto` in a `.control` block

These analyses give results with names of their own. `print`, `let`, `if`, `echo $&x`, `display`, `wrdata` and `write` read them:

```spice
Noise and gain of an amplifier
V1 in 0 DC 0.65 AC 1
VCC vcc 0 5
R1 in b 1k
RC vcc out 1k
Q1 out b 0 npn
.model npn NPN(IS=1e-15 BF=100 CJC=2p CJE=5p TF=0.3n)
.control
tf v(out) V1
print transfer_function
noise v(out) V1 dec 10 10 100k 1
let share = (onoise_total_r1/onoise_total)^2
echo input noise $&inoise_total V, and R1 makes $&share of its power
pz in 0 out 0 vol pol
let corner = -real(pole(1))/(2*pi)
echo first pole at $&corner Hz
.endc
.end
```

The gain is −2.984, the input noise 1.468 µV, of whose power R1 makes 0.769, and the first pole lies at 230 MHz.

| Command | Plot | Results |
| --- | --- | --- |
| `noise v(out) V1 dec 10 10 100k` | `noise1` | the densities `onoise_spectrum` and `inoise_spectrum` over `frequency` |
| | `noise2` | the totals `onoise_total` and `inoise_total`. This is the current plot; the densities are found from it too |
| `tf v(out) V1` | `tf1` | `transfer_function`, `output_impedance_at_v(out)`, `v1#input_impedance` |
| `pz in 0 out 0 vol pz` | `pz1` | `pole(1)`, `pole(2)` ..., `zero(1)` ..., complex, in s⁻¹ |
| `sens v(out)` | `sens1`, one for each output | the derivative by each value and parameter: `r1`, `v1`, `q1:bf`, `m1_w` |
| `sens v(out) ac dec 10 1 1k` | `sens1` | the same over `frequency`, complex, and `v1_acmag` and `v1_acphase` of the sources |
| `sp dec 10 1Meg 1G` | `sp1` | `S_2_1`, `Y_2_1` and `Z_2_1` for each pair of ports, over `frequency`, complex |
| `disto dec 10 1k 1Meg` | `disto1`, `disto2` | `v(out)`, `i(V1)` ... at the 2nd and at the 3rd harmonic. With an `f2overf1` there are three plots, for f1+f2, f1−f2 and 2f1−f2 |

- **The part of one element in a noise** is `onoise_r1` or `inoise_r1` among the densities and `onoise_total_r1` among the totals; the
  parts in a transistor are `onoise_total_q1_ic`, `_ib` and `_1overf`. The squares of the parts have the sum of the square of the whole. They
  are always there by their names, and `display` and `all` list them when the command has a number at its end: `noise v(out) V1 dec 10 10 100k 1`.
- **S-parameters** are read as AC results are: `db(S_2_1)`, `vdb(S_2_1)`, `ph(S_1_1)`, `group_delay(S_2_1)`. `meas sp` measures them by the rules of AC:

  ```text
  sp dec 50 10Meg 1G
  let loss = db(S_2_1)
  meas sp fc when loss=-3
  ```
- **A name goes with its plot.** Behind another analysis it is `tf1.transfer_function`, or `setplot tf1` turns back to it.
- **Each `sp` command is run,** and the Touchstone file has the last one. `wrs2p` [writes each](#touchstone-sp).
- **Differences from ngspice-47:** the totals of a noise are the exact integral of the power between the points, as after a line `.NOISE`; those of ngspice-47
  differ, `inoise_total` by 26 % in [one example](../KNOWN_ISSUES.md#analyses) where the gain changes with the frequency. `sens` has the parameters of its table here. `sp` gives no noise parameters (`NF`) and no voltages.

The names and the values are else those of ngspice-47 (run 2026-12-27).

### Ranges, points and rows in a `.control` block

```spice
The peak at the output for three loads
V1 in 0 PULSE(0 5 0 1n 1n 10u 1)
R1 in out 1k
C1 out 0 10n
RL out 0 1k
.control
let peak = unitvec(3)
let k = 0
foreach r 500 1k 2k
  alter RL = $r
  tran 0.1u 20u
  let peak[k] = vecmax(v(out))
  let k = k + 1
end
print peak
let q = integ(v(out)[[10u,20u]])/2k
print mean(v(out)[[5u,10u]]) q[length(q)-1]
.endc
.end
```

`peak` gathers a number of each analysis, and `print` writes it as a table. `q` is the charge that flows
through `RL` in the second half of the transient.

| Written | Meaning |
| --- | --- |
| `v(b)[2,4]` | the points 2 to 4, with both ends; `[4,2]` is the same backwards |
| `v(b)[[5u,10u]]` | the points with a time from 5 µs to 10 µs; in AC the frequency and in `dc` the swept value. `[[10u,5u]]` is backwards |
| `let p[1] = 7` | point 1 of a variable gets another value |
| `let p[1:2] = v(b)[3,4]` | several points get as many values |
| `vector(5)`, `unitvec(5)` | rows of numbers: 0 1 2 3 4, and 1 1 1 1 1 |

- **A range is a waveform** of an expression, a variable or another range, `p[2,9][0,1]`. The numbers of its points
  follow the rules of [`v(b)[3]`](#numbers-from-the-results-in-a-control-block). Where only one point is left, it is a
  number. When no point lies in `[[ ]]`, it is an error.
- **A range keeps its times,** so `integ(v(b)[2,4])` is the integral between them. In ngspice-47 the
  range begins at the start of the scale: with uneven steps its integral is another, and `print` writes the
  values beside the first times.
- **`print` writes a table for each scale,** behind the output of the analysis. In `wrdata` a range has its own
  scale, and all columns of a file need the same number of points; ngspice-47 fills up the shorter ones with stray numbers.
  `meas` takes no range: give it `from=` and `to=`.
- **Two ranges are computed point by point** and need the same number of points. The result has the times of
  the first: `(v(b)[1,9]-v(b)[0,8])`.
- **Assigning** needs a variable that has the point; one outside is an error, not the last one. `let x[0]=9`
  works for a number. A complex value needs a complex variable. What `print` and `wrdata` have taken before stays.
- **The results of an analysis stay as they are:** `let v(b)[2]=55` is an error, and ngspice-47 overwrites the result.
  Write `let p=v(b)` first.
- **A row from before the first analysis outlasts every analysis;** one from behind an analysis belongs to it as other
  variables do. The scale of a row is the number of the point. Computed with a waveform, `vector(length(v(b)))*v(b)`, it
  takes the scale of that. A row has 1 to 100 million points; ngspice-47 takes `vector(-3)` for `vector(3)`.

Where the list names no difference, the rules are those of ngspice-47 (run 2026-12-26).

### Complex numbers in the commands

A variable of `let` can hold one complex number:

```spice
.control
ac lin 1 100k 100k
let zin = -v(in)/i(V1)
let zref = (50,10)
let refl = (zin-zref)/(zin+zref)
print zin refl mag(refl)
echo the input impedance is $&zin
.endc
```

`print` and `echo` write the two parts: for 1 kΩ in series with 1 nF `zin = 1000,-1591.55`.

| Written | The number |
| --- | --- |
| `h[3]`, `mean(h)`, `ac1.x` | a point or the mean of a complex waveform, a variable of another analysis |
| `v(b)/v(a)` behind `ac lin 1 ...` | at one frequency, which has one point, the expression itself |
| `(3,4)` | 3 + 4i; the parts may be expressions |
| `50+20*i` | `i` is the imaginary unit, unless a variable or a parameter has this name |

- It goes into the expressions and functions of [waveforms](#waveforms-in-the-commands-of-a-control-block) in AC, and it
  outlasts its analysis by its bare name as a real number does.
- **Where one real number is needed it is an error,** in `if`, `while`, `alter`, as the number of a point and in
  `meas`: take `mag(x)`, `real(x)` or another part. ngspice-47 takes `if x > 0`.
- **`$&x` stands for both parts in `echo`,** and is an error in the other commands, where the comma would begin
  another value: write `x` there. ngspice-47 takes the real part, without a message.
- `sqrt(-4)` is an error as in every other expression, and `sqrt((-4,0))` is 2i. ngspice-47 gives 2i for both.

### Other parameter values in a `.control` block

`alterparam` gives a `.PARAM` another value, and `reset` reads the netlist again with it. Everything
that is computed from the parameter follows: elements, models, other parameters, `.IF`, the times of `.TRAN`
and `.TEMP`. `altermod` changes a parameter of a model card.

```spice
.param rload=1k tstop={rload*5u}
.tran 10n {tstop}
.control
foreach r 1k 2k 5k
  alterparam rload = $r
  reset
  run
  wrdata out_{$r}.txt v(out)
end
.endc
```

| Command | Effect |
| --- | --- |
| `alterparam <name>=<value>` | another value for the global parameter, from the next `reset` on |
| `alterparam <subcircuit> <name>=<value>` | the same for a parameter of the `.SUBCKT` line or of a `.PARAM` line in the body, in every instance, also in one whose `X` line gives the parameter a value |
| `altermod <model> <name>=<value> ...` | other values in the `.MODEL` card, from the next command on: `altermod nm vto=0.6 kp=200u`. It needs no `reset` |
| `altermod <instance>:<model> <name>=<value> ...` | the same for the card in a subcircuit, for this instance: `x1:nm`, or `x1.xa:nm` for one inside another |
| `reset` | reads the netlist again: what `alter` and `altermod` changed has its value of the netlist again, and what `alterparam` changed keeps the new one |

- **The value** is one word (`2k`, `$r`, `$&x`), or an expression in braces or quotes. The `reset`
  evaluates it, so that `alterparam r={2*q}` sees the new value of `q`. A value that cannot be evaluated is
  an error (exit code 2).
- **A parameter, or a subcircuit, that the netlist does not have** is named in a warning, and the command is skipped.
- **`altermod` changes every value of its line;** ngspice-47 takes the first one and drops the others without a message. `altermod @nm[vto]=0.6` is
  another form. `LEVEL`, `VERSION` and values from a file (`file=`) are refused with a message, and so is a model that the netlist does not have.
- **The names for `altermod` are those of the card,** and of two names for one parameter the new value counts: `vto` and `vth0` with `LEVEL=3`, BSIM3
  and BSIM4, `vto` and `vth` with `LEVEL=1`. A name that the model does not take is reported as not used, and the card keeps its values.
- **What stays over a `reset`:** the variables of `let`, `set` and `foreach`, and the results: `print`, `meas` and
  `wrdata` after it still belong to the analysis before it, and `setplot tran1` finds it.
- **Lines of analyses** that run after the block, because it has no `run`, run once, with the values of the last `reset`.
- A `PARAM` measure over several analyses takes those between two `reset`, or [`option`](#other-options-in-a-control-block).
- The [random functions](#random-functions) keep their nominal values. ngspice draws new numbers at each `reset`;
  here [`.MC`](#directives) does that.
- `alterparam` stands above the value of a `.STEP`.

These rules are those of ngspice-47 (run 2026-12-26), but for the random numbers and `.STEP`. For one element, `alter` is enough
and needs no `reset`.

### Other options in a `.control` block

`option` changes the [options](#options) and the temperature for the analyses after it:

```spice
.control
foreach t -40 27 125
  option temp = $t
  op
  print v(out)
end
option temp=27 reltol=1e-5
tran 10n 1m
.endc
```

- **It acts from the next analysis until a `reset`,** also on the lines of analyses that run after the block. It stands above
  `.OPTIONS` and `.TEMP`: a list of `.TEMP` is only for the analyses before it.
- **`set temp=125` does the same.** The two commands are one, and take names and values as `.OPTIONS` does, with the same
  warnings. `options` is another name for `option`. The variables that shape the files of [`wrdata`](#table-files-wrdata) and
  [`write`](#raw-files-of-a-control-block-write), such as `numdgt`, and those of [`fft` and `fourier`](#spectra-in-a-control-block)
  may stand in either. Another variable of `set` is a [word or a list](#variables-and-functions-in-a-control-block) for the commands.
- **A value** is a word (`125`, `$t`, `$&x`) or an expression in braces, `option temp={t0+50}`, which ngspice-47 does not
  take. `option temp 125`, without the `=`, changes nothing and gives a warning.
- What `alter` changed and the variables of `let` stay. A new value of `alterparam` still waits for the `reset`.
- `option` alone, which lists the settings in ngspice, gives a message only. `unset temp` changes nothing; ngspice-47 stops
  there, or goes on at 0 °C.

The other rules are those of ngspice-47 (run 2026-12-27).

### Variables and functions in a `.control` block

`set` keeps words and lists, `define` makes a function, and `continue` leaves a pass of a loop:

```spice
.control
set corners = ( 500 1k 2k )
define last(x) x[length(x)-1]
foreach r $corners
  alter R1 = $r
  tran 10n 2u
  let end = last(v(out))
  if end > 0.9
    continue
  end
  echo with R1 = $r the output is at $&end V at the end of $curplot
end
.endc
```

| Written | Meaning |
| --- | --- |
| `set x = 2k`, `set v = ( 500 1k 2k )`, `set t = "two words"` | keeps a word or a list; `unset x` forgets it |
| `$x`, `{$x}` | the word in any command; the braces are for a letter behind it, `out_{$x}k.txt`. A list gives one argument for each word |
| `$v[2]`, `$#v` | the second word (the first is 1), and the number of words |
| `$?x` | 1 if `x` is set, and 0 if not |
| `$curplot`, `$curplotname`, `$curplottitle`, `$plots` | the name, the kind and the title of the current [plot](#plots-and-text-files-in-a-control-block), and the names of all |
| `strcmp s $x abc` | sets `s` to 0 if the two texts are the same, else to -1 or 1 by their order |
| `define f(a,b) a+2*b`, `undefine f` | makes a function and takes it back; `define` alone lists them |
| `continue`, `continue 2` | goes on with the next pass of the loop, or of the one around it |
| `label again`, `goto again` | goes on at the label, before or behind the `goto` |
| `compose r values 1 2 5` | a variable with these numbers, as `let r = vector(3)` and three assignments |
| `compose r start=1k stop=10k dec=4` | a range: `step=`, or a number of points `lin=`, or points per decade `dec=` or octave `oct=`. `center=` and `span=` may take the place of `start=` and `stop=` |
| `compose r gauss=100 mean=1k sd=50` | 100 random numbers of a normal distribution; `unif=100 start=0 stop=2` uniform ones |
| `sgauss(x)`, `sunif(x)` | a random number: normal with mean 0 and standard deviation 1, uniform from -1 to 1. The value of `x` does not matter |
| `rnd(x)`, `poisson(x)`, `exponential(x)` | a whole number from 0 to `x`-1; a number of the Poisson and of the exponential distribution with mean `x` |
| `setseed 7` | the seed of the random numbers, a whole number from 1 |
| `set units=degrees` | angles in degrees: the argument of `sin()`, `cos()`, `tan()`, the value of `atan()` and its like, `ph()`, `cph()` and `vp()`. `radians` turns back |

- **A number in `set` is a number:** after `set x = 2k`, `$x` is 2000. Calculations use all its digits, and `echo` shows 6;
  ngspice-47 calculates with the 6 digits too. A word that is no number, such as `2N2222` or `1k5`, stays as it is.
- **An unknown `$x` is an error,** and so is a word outside the list; the command is left out and the block goes on.
- **`define`** puts the arguments into the expression where the function is called, so that they may be waveforms. Two functions of one name may have
  different numbers of arguments. A function serves in every command with an expression, `meas` and `wrdata` included. A name
  of the program, such as `sin` or `vm`, is refused; `min`, `max` and the functions of `.FUNC` may be replaced.
- **`goto` to a label that is not there** gives an error, leaves the loops and goes on behind them. Jumps back end after 10000, as `while` does.
- **`continue` in an `if` of an inner loop** belongs to the inner loop. ngspice-47 goes on with the outer one.
- **Random numbers are the same in each run,** also without `setseed`, but not those of ngspice. Each value of the argument gets a number of its
  own: `sunif(vector(20))` has 20. For the random functions of the netlist and the statistics of measures take [`.MC`](#directives).
- **Degrees are for the commands.** `.PRINT` and `.MEASURE` lines of the netlist keep radians, with a message; ngspice-47 gives them degrees too.
- **Constants:** `pi`, `e`, `c`, `i`, `kelvin`, `echarge`, `boltz`, `planck`, `yes`, `no`, `true`, `false`. The physical ones are those of CODATA 2019, where
  ngspice-47 has older digits. A variable, a parameter or a node of that name comes first.
- **`compose` refuses what is not clear:** `span=` with `start=` or `stop=`, and a number of points that is not whole.
- **`shell` and backquotes are not there,** and `shell` gives a warning. They run programs, and you may have the netlist from someone else.

Where the list names no difference, the rules are those of ngspice-47 (run 2026-12-27).

### Plots and text files in a `.control` block

Each analysis makes a plot, `tran1`, `tran2` and so on. `setplot new` makes one for variables alone, which
stays the same while the analyses come and go. This loop is a Monte Carlo analysis:

```spice
.control
define tol(x,t) x*(1+t*sunif(0))
setplot new
set all = $curplot
let t50 = vector(20)
let k = 0
while k < 20
  alter R1 = tol(1k, 0.1)
  tran 10n 5u
  meas tran t when v(out)=0.5
  let {$all}.t50[{$all}.k] = t
  destroy $curplot
  setplot $all
  let k = k+1
end
print mean(t50) stddev(t50)
print line t50 > t50.txt
.endc
```

| Command | Effect |
| --- | --- |
| `setplot new` | makes a plot for variables, `unknown1`, and turns to it |
| `setplot tran1`, `setplot previous`, `setplot next`, `setplot const` | turns to another plot; `const` has the variables from before the first analysis. `setplot` alone lists the plots, and `set curplot = tran1` does the same as `setplot tran1` |
| `let {$p}.x = 1`, `let {$p}.r[k] = t` | assigns in the plot whose name is in `$p` |
| `print unknown1.all`, `print tran1.all` | every variable of that plot; every signal of that analysis |
| `set curplottitle = "R1 = 1k"`, `set curplotname = Corners` | the title and the kind of the plot, also in the files of [`write`](#raw-files-of-a-control-block-write) |
| `display` | lists the signals and the variables of the plot, with their lengths |
| `setscale p` | puts `p` in place of the time, the frequency or the swept value of the plot; `setscale time` takes it back, and `setscale` alone prints the name |
| `settype power p` | what `display` and `write` call `p`: `voltage`, `current`, `power`, `decibel`, `impedance`, `time` and others, which the warning for an unknown one lists |
| `print line v(out) t50` | one line for each: `t50 = ( 6.9e-07 7.2e-07 )` |
| `print col v(out) i(V1)` | a table, one column for each |
| `echo text > notes.txt`, `print v(out) >> notes.txt` | writes to a file, or adds to it; `display` can do so too |
| `unlet x` | forgets a variable |
| `destroy tran1`, `destroy all` | forgets the results of an analysis and its variables; alone, those of the current plot |

- **A waveform keeps its own times** in a plot of variables, so that `let {$p}.r{$k} = v(out)` in a loop gathers runs of different lengths.
  `write` gives each scale a plot of its own in the raw file. `wrdata` and `write` from such a plot need an analysis before them.
- **After `setscale v(in)`** the first column of `print` and `wrdata` is `v(in)`, and so is the first variable of `write`. `meas ... when v(out)=1` gives the
  value of `v(in)` there, `deriv(v(out))` is the slope over `v(in)`, and `integ()` and the ranges `v(out)[[0.5,1]]` go by it too. `fft`, `psd`, `spec`,
  `fourier` and `linearize` stay with the time. The scale is real and has as many points as the plot; for `meas` it must rise or fall all the way.
  In ngspice-47 `from=` and `to=` of `meas` go by the old scale.
- **`destroy` and `unlet` do not take back output:** the tables and files of the analysis are written all the same. `unlet`
  takes variables only; ngspice-47 takes the signals of an analysis too.
- **Files of `>` follow the rules of [`wrdata`](#table-files-wrdata):** they lie in the folder where the program was started, or below it, and
  runs of `.TEMP` and `.STEP` add their endings.
- **A `>` in quotes, in brackets or before a number is no file:** `echo "a > b"`, `print (v(b) > y)`, `print v(b)>1` and
  `print v(b)>500mV` are text and comparisons. The number may have a scale factor and one of the [units](#numbers).
  ngspice-47 writes files named `1` and `500mV` for the last two.
- `display` has the names of kirimaspice, `v(out)` and `i(V1)`, where ngspice-47 has `out` and `v1#branch`.

The other rules are those of ngspice-47 (run 2026-12-27), but the layout of the numbers is that of kirimaspice.

## Options

Each option is `<name>=<value>`; names are not case-sensitive. A switch, with
the default 0 or 1 in the table, may stand without its value: `ADAPTIVE_STEP`
is `ADAPTIVE_STEP=1`. So do the [flags of other
simulators](#flags-of-other-simulators). A value is a
number, read as an element value is, with a scale factor and a unit
(`RELTOL=10m` is 0.01, `ITL1=1k` is 1000, as ngspice-45.2 reads them),
unless the table gives names; an iteration limit, a count or a switch
takes a whole number. An unknown option, a missing value, a value that is not a
number and a fraction for a whole number give a warning and are ignored.

| Option | Default | Meaning |
| --- | --- | --- |
| `TEMP` | 27 | operating temperature in °C, also without `.TEMP`. A value at or below −273.15 °C is an input error |
| `TNOM` | 27 | model reference temperature in °C, set at the top level. A model card can override it. |
| `GMIN` | 1e-12 | parallel conductance (S) of each semiconductor junction: the diode, the gate junctions of the JFET and the Statz MESFET, the junctions of the bipolar transistor, and the bulk junctions of levels 1 and 3 and BSIM4; the MESFET and BSIM4 have one per parallel copy. Also the lower bound of the dynamic Gmin convergence aid. Other devices keep a fixed 1e-12 S between terminals where they have one |
| `SCALE` | 1 | the unit (m) of the sizes on element lines: `W`, `L`, `PD`, `PS` of `M`, `L`, `W` of `R` and `C`, and `W`, `L` of a diode with `LEVEL=3`; `AD` and `AS` are in its square. Sizes that a line omits and those on cards stay in metres, but for the diode's `XW`. Above 0; set at the top level |
| `WNFLAG` | 0 | 1 compares `W/NF`, not `W`, with the `WMIN` and `WMAX` of [binned model cards](#binning-of-bsim3-and-bsim4-cards); set at the top level |
| `CSHUNT` | 0 | capacitance (F) from every node of the netlist to ground, those inside subcircuits included, as in ngspice; 0 adds none. The internal nodes of a device get none, nor does the node behind a [probe](#output-signals) of a current. It acts in every analysis as capacitors named `cshunt#<node>` do. For transients that stop at a node without capacitance ([FAQ](FAQ.md#what-can-i-do-when-a-transient-stops-with-newton-iteration-limit)) |
| `SEED` | 1 | a positive integer from which the random waveforms of sources, [`TRNOISE` and `TRRANDOM`](#noise-and-random-levels-in-a-transient), draw their numbers. The numbers of `.MC` have a seed of their own, on its line |
| `ABSTOL` | 1e-12 | absolute current tolerance (DC and transient) |
| `RELTOL` | 1e-3 | relative tolerance (DC and transient) |
| `VNTOL` | 1e-6 | voltage tolerance (DC and transient) |
| `ITL1` | 100 | DC iteration limit |
| `ITL2` | 0 (use `ITL1`) | iteration limit per DC sweep point |
| `ITL4` | 20 | Newton iteration limit per transient solve, applied separately to each TR-BDF2 stage and each error-estimation solve |
| `ITL5` | ten times `TSTOP`/`TSTEP` (or `/TMAX` when it is shorter), at least 100000 and at most 10<sup>7</sup> | Limit on accepted transient steps, including those before `TSTART`; 0 for no limit. Internal stages, rejected trials and steps that end where a wave arrives on a line `T` or `O` do not count. |
| `ITL6` | 0 (use `ITL1`) | iteration limit per source-stepping step |
| `METHOD` | `auto` | `trap`/`trapezoidal`, `euler`/`be`/`bdf1`, `gear`/`gear2`/`bdf2`, `gear3`/`bdf3`, `ndf2`, `tr_bdf2`/`trbdf2`/`tr-bdf2`. Omitted or `auto` selects `trap` on fixed steps and automatic order on adaptive steps. See the [device table](TRANSIENT_ANALYSIS.md#device-model-limits) for the terms that follow this selection and states that use their own update rules. |
| `ADAPTIVE_STEP` | 0 | 1 chooses the step size from local truncation error up to `tmax`. A named method is used after [startup](TRANSIENT_ANALYSIS.md#integration-methods). |
| `MAXORD`, `MAXORDER` | 2 | Highest automatic order (`ADAPTIVE_STEP=1` without a named `METHOD`): 1 for BE, 2 for BDF2, 3 to add BDF3, which errs less with about as many steps. Accepts 1 to 6; orders above 3 act as 3. BDF3 can feed a [weakly damped resonance](SOLVER_ALGORITHMS.md#estimate-the-error-and-decide-on-a-step). |
| `TRTOL` | 7 | a step is accepted when its estimate, in units of the tolerances below, is at most `TRTOL`; the next step aims at 1, or at `TRTOL` when that is smaller (only with `ADAPTIVE_STEP=1`) |
| `CHGTOL` | 1e-14 | smallest charge (C) or flux (Wb) that the relative tolerance `LTE_RELTOL` of a charge uses; a smaller value gives small charges more points ([rule](SOLVER_ALGORITHMS.md#estimate-the-error-and-decide-on-a-step), only with `ADAPTIVE_STEP=1`) |
| `LTE_ABSTOL`, `LTE_RELTOL` | 1e-6, 1e-3 | local truncation error tolerances of the node voltages; `LTE_RELTOL` is that of the charges and fluxes too (only with `ADAPTIVE_STEP=1`) |
| `ERROR_EST`, `ERRMETHOD` | `pc` | how the error of the node voltages is estimated: `predictor_corrector`/`pc`/`dvdt` as the error of the formula in use, `physical`/`charge`/`embedded` as the difference from a second solution of lower order (more points and twice the work per step), `combined`/`both` as the larger ([comparison](SOLVER_ALGORITHMS.md#estimate-the-error-and-decide-on-a-step), only with `ADAPTIVE_STEP=1`) |
| `GMIN_STEPPING` | 0 | 1 turns gmin stepping on; it ends with a solve without its conductance |
| `GMIN_STEPS`, `GMIN_START`, `GMIN_END` | 5, 1e-6, 1e-12 | its steps and range. Where a step fails, smaller ones are put in |
| `SOURCE_STEPPING` | 0 | 1 turns source stepping on |
| `SOURCE_STEPS`, `SOURCE_START` | 10, 0.01 | its steps and starting fraction |
| `DYN_GMIN` | 0 | 1 turns dynamic gmin on; once converged, it removes its conductance and solves again |
| `DYN_GMIN_START`, `DYN_GMIN_MIN`, `DYN_GMIN_MAX` | 1e-12, 1e-12, 1e-3 | its range |
| `DYN_GMIN_INC`, `DYN_GMIN_DEC` | 10, 0.2 | its factors |
| `DYN_GMIN_STALL`, `DYN_GMIN_IMPROVE`, `DYN_GMIN_TARGET` | 4, 0.1, 1e-9 | its control |
| `CONTINUATION` | 0 | 1 turns continuation on |
| `CONTINUATION_STEPS`, `CONTINUATION_START` | 8, 0.05 | its steps and starting value |
| `PSEUDO_TRANSIENT` | 0 | 1 tries the pseudo-transient right after Newton's method, before the other aids: the circuit with a capacitor from every node to ground, followed in time until it is at rest |
| `PSEUDO_DT`, `PSEUDO_STEPS`, `PSEUDO_CAP` | 1e-9, 200, 1e-12 | its first step (s), the most steps, and the capacitance (F). A step is ten times as long as the one before, or as short where it does not converge; after the most steps the circuit is solved without the capacitors |
| `OP_FALLBACK` | 1 | when Newton's method alone does not reach an operating point (also at a DC sweep point and before a transient), Gmin stepping and then source stepping are tried, with the settings above, and then, when the iteration does not settle, Gmin stepping from 10 mS with a step per decade and last the pseudo-transient; 0 leaves the failure. `GMIN_STEPPING=1` or `SOURCE_STEPPING=1` runs that method alone instead |
| `SAVECURRENTS` | 0 | 1, or the name alone, puts the [currents of all elements](#save-the-currents-of-all-elements) in the output files, as in ngspice |
| `VOLTAGE_LIMITING` | 1 | limiting of the junction, gate and drain voltages between iterations; 0 turns it off |

The options marked "only with `ADAPTIVE_STEP=1`" act on the variable
time step alone. Without it, the transient steps by the shorter of
`tstep` and `tmax`, and onto the breakpoints of the sources; with it, the
step starts at the smaller of `tstep` and `tmax`, grows no longer than `tmax` (`tstep` when `tmax`
is not given), and also stops on the breakpoints. The transient session
of the C interface takes fixed steps only and refuses `ADAPTIVE_STEP=1`. How each method is applied when the operating point does not
converge is in `src/solvers/dc_solver.cpp`; this manual does not describe
it.

### Flags of other simulators

ngspice, PSpice and LTspice have options that are on when they are named,
`.OPTIONS NOACCT`. Here they are read, also as `NOACCT=1`:

| Flags | Here |
| --- | --- |
| `ACCT` `NOACCT` `NOINIT` `LIST` `NOMOD` `NOPAGE` `NODE` `NOREFVALUE` `OPTS` `SEEDINFO` `KEEPOPINFO` (ngspice), `EXPAND` `LIBRARY` `NOBIAS` `NOECHO` `NOOUTMSG` `NOPRBMSG` `NOREUSE` (PSpice), `DEBUGTRAN` `FASTACCESS` `LOGOPINFO` `LOGPARAMS` `NOMARCH` `NO_CARET_WARNING` (LTspice) | No effect and no warning: they choose what is printed, logged or kept, not the results. The listings that `ACCT`, `LIST`, `NODE`, `OPTS` and others ask for are not written. |
| `KLU` `SPARSE` `BADMOS3` (ngspice), `STEPGMIN` (PSpice) | No effect and no warning: KLU always solves the equations, the level 3 MOSFET follows the published equations that ngspice computes with `BADMOS3`, and Gmin stepping comes before source stepping by [`OP_FALLBACK`](#options). |
| `AUTOSTOP` `INTERP` `NOOPITER` `NOOPAC` `TRYTOCOMPACT` (ngspice), `NOICTRANSLATE` (PSpice), `ALLOW_AMBIGUOUS_MODELS` `FLAGLOADS` `REJECT_NUMBER_TAILS` (LTspice) | A warning says that the option is not supported and is ignored: it would change the computation, the values that are kept, or which netlists are read. With `=0` it is off, as here, and there is no warning. |

## Output formats

### Standard output

Only results are written to standard output; the log lines go to
standard error as `kirimaspice: <level>: <text>`, after standard output
has been flushed, and `--log-level` chooses the lowest level shown. The
results are:

- operating point: `=== DC Operating Point ===`, then `V(0) = 0 V`, one
  `V(<node>) = <value> V` per node and one `I(<source>) = <value> A` per
  voltage, `E`, `H` and voltage-form `B` source; then, under `=== Device Operating
  Points ===`, the [operating values](#operating-values-of-transistors-and-diodes) of the
  transistors and diodes, one tab-separated table for each kind of device;
- DC sweep: a summary, then, with `.PRINT DC <signals>`, `=== DC Sweep
  Table ===` and a table with a column of the swept source (two for a
  nested sweep) and one per signal, as for the transient;
- transient: the results of `.FOUR`, if the netlist has it, then, with
  `.PRINT TRAN <signals>`, `=== Transient Analysis
  Results ===` and a tab-separated table with a `Time (s)` column and one
  column per [signal](#output-signals), `v(<node>)` or `i(<element>)` as written on
  the `.PRINT` line, one row per time point; a signal that names no node
  or source is left out with a warning. Without either, nothing;
- AC: with `.PRINT AC <signals>`, `=== AC Analysis Table ===` and a table
  with a `Frequency (Hz)` column; `v(<node>)` and `i(<source>)` give two
  columns, `_real` and `_imag`, as the AC CSV file names them, and `vr`,
  `vi`, `vm`, `vp` (radians), `vdb` and `ir`, `ii`, `im`, `ip`, `idb` one
  each, as ngspice-45.2 takes them. `db(v(<node>))`, `mag()`, `ph()`, `real()` and `imag()` are
  other ways to write these. Without `.PRINT AC`, nothing;
- transfer function, sensitivity and the measures of `.MEASURE`: under
  the headings that the [directive table](#directives) gives;
- distortion: with `.PRINT DISTO <signals>`, for each product a table
  `=== Distortion Product 2f1 ===` with a column `f1 (Hz)` and the signals as
  for AC, then `=== Distortion Ratios to f1 (%) ===`, the magnitude of each
  product over that of the response at f1: `HD2 v(out)` and `HD3 v(out)`, or
  `IM2 f1+f2 v(out)`, `IM2 f1-f2 v(out)` and `IM3 2f1-f2 v(out)`; `inf` or
  `nan` where the response at f1 is 0. Without it, nothing;
- noise: `=== Noise Analysis ===`, then a tab-separated table with the
  columns `Frequency (Hz)`, `onoise (V/sqrt(Hz))` and `inoise`, in
  V/sqrt(Hz) for a voltage source and A/sqrt(Hz) for a current source,
  then the lines `onoise_total = <value> V` and `inoise_total = <value>
  V` (or `A`).

With `.STEP`, each step's results follow a line `=== Step <name> =
<value> ===`, its plots are added to the raw files, and its WAV,
CSV and Touchstone files carry `_<name>_<value>` before their extension
(`out_rl_1000.wav`); under `.TEMP` as well, the steps are the outer loop
(`out_rl_1000_27C.wav`). `<name>` is written as on the `.STEP` line, and
`<value>`, as the temperatures of `.TEMP`, in the form of C's `%g` with
six significant digits, or with as many more as it takes to give the
value exactly (`0.1234567`, `1e+06`), so that two values never share a
name. ngspice has no `.STEP`; this follows the `.TEMP`
runs.

Under a `.TEMP` list of several values, each run's results follow a line
`=== Temperature <t> °C ===`.

### SPICE3 raw, ASCII (`--raw-out`)

The header has `Title` (`kirimaspice <plot name>`, and for a DC sweep
`kirimaspice <source> sweep`; not the netlist's title), `Date`, `Plotname`, `Flags` (`complex` for AC, `real` otherwise), `No. Variables`, `No. Points`
and `Variables`, followed by `Values`.

| Analysis | `Plotname` | Variables |
| --- | --- | --- |
| operating point | `DC Operating Point` | `v(<node>)`, then `i(<source>)` and the other [currents](#output-signals) the netlist names |
| DC sweep | `DC Sweep` or, with two sources, `DC Sweep (2D)` | the swept source(s) (type `sweep`), `v(<node>)`, `i(<source>)` |
| AC | `AC Analysis` | `frequency` in Hz, then selected node voltages and branch currents |
| periodic steady state | `Periodic Steady-State Analysis` | `time`, voltages and currents for one period |
| transient | `Transient Analysis` | `time`, `v(<node>)`, `i(<source>)` |
| noise | `Noise Spectral Density Curves` | `frequency`, `onoise_spectrum`, `inoise_spectrum` |
| | `Integrated Noise` | `v(onoise_total)` and `v(inoise_total)`, or `i(inoise_total)` for a current source as the input |

The names of nodes and sources are in lower case, as ngspice-47 writes
them (`v(out)`, `i(v1)`); a sweep variable keeps the source's name as
written (`V1`). Ground (the node `0`) is not a variable. With `.SAVE`,
the nodes and sources are those it names. Each analysis run appends its plot
to the same file, a noise analysis its two. Each point holds one value per variable, the first on the
line with the point index.

Each AC sweep has its own plot. Each value is a pair `real,imaginary`, including the frequency with zero imaginary part.
As for `write all` in AC, `.SAVE` and `.PROBE` select voltages and currents. Device operating values are omitted.
With `.SAVE none` only the frequency remains. The separate CSV still holds the last sweep of each run.
Give the two raw files, `--result` and `--wav-out` distinct paths. Keep raw output separate from
the netlist and its included files, the AC, distortion and Monte Carlo CSV files, and Touchstone files.
A collision with a raw file gives exit code 2. The check includes hard links and the file names
generated for `.STEP` and `.TEMP`. If a `.control` command would write over an included file, the
program issues a warning and skips that write.

The plots of a noise analysis have the names and quantities (`voltage-density`) of ngspice-47 (run 2026-12-28), and with
`<points per summary>` on the `.NOISE` line also the part of each element (`onoise_r1`, `onoise_r1_thermal`), without the kinds of
noise that the element does not have here. `.SAVE` leaves them whole; ngspice-47 does not run the analysis when
`.SAVE` names other signals only.

### SPICE3 raw, binary (`--raw-binary-out`)

The same header and names, then `Binary:` and the values as 8-byte IEEE doubles in the byte order of
the machine (little-endian on x86-64 and arm64), point after point. Each AC value takes two doubles, real part first. For a
DC sweep the binary file's title is `kirimaspice DC Sweep Analysis`.

With [`--control`](RUN_CONTROL.md#the-waveforms-while-they-grow), the plot of a transient grows in the file while it runs.

ngspice-47 loads both raw files: on 2026-11-14 its `load` command read a
transient plot of 502 points written by kirimaspice, ASCII and binary,
with the same values. On 2026-12-30 it read both encodings of the [RC filter](spec/AC_RAW.md).
At cutoff it gave `0.5 - 0.5j` V at the output and `-0.5 - 0.5j` mA into the source.
Other plots and other readers are not confirmed.

### AC CSV

The file `<base>_ac.csv`, where `<base>` is the `-o` path, or the netlist
path, without the extension of its last component (`_ac_<t>C.csv` under a
`.TEMP` list, `_ac_<name>_<value>.csv` under `.STEP`, and
`_ac_<name>_<value>_<t>C.csv` under both). Lines that start with `#` give
`AC Analysis Result`, the title, date, simulator, analysis type, number of
points and nodes, frequency range, status, number of linear solves and
time. Then a header and one row per
frequency:

```text
frequency,v(<node>)_real,v(<node>)_imag,v(<node>)_mag_dB,v(<node>)_phase_deg,...
```

Phases are in degrees; magnitudes in dB are 20·log₁₀|V|. Branch currents
are not written.

### Distortion CSV

The file `<base>_disto.csv`, with `<base>` as for the AC CSV and the same
endings under `.TEMP` and `.STEP`, holds the result of `.DISTO` at every node.
Lines that start with `#` give the title, the simulator and, for two tones, f2.
Each row begins with f1. A node has the four columns of the AC CSV for the
response at f1 and for each product, and a product a fifth, its ratio to the
response at f1 in %:

```text
frequency,f1:v(<node>)_real,...,2f1:v(<node>)_real,2f1:v(<node>)_imag,2f1:v(<node>)_mag_dB,2f1:v(<node>)_phase_deg,2f1:v(<node>)_percent,...
```

### Table files (`wrdata`)

The command `wrdata <file> <signal> ...` of a `.control` block writes signals of the analysis
before it as columns of numbers, for a plotting program or a script:

```spice
.control
tran 10n 1m
wrdata step.txt v(out) i(V1) v(in)-v(out)
ac dec 20 10 1Meg
wrdata gain.txt vdb(out) v(out)/v(in)
.endc
```

```text
 <time>  <v(out)>  <time>  <i(V1)>  <time>  <v(in)-v(out)>
```

- **The form is that of ngspice-47.** Each signal has two columns, the scale (time, frequency or
  swept value) and its value, and a complex one three, with the real and the imaginary part. `set wr_singlescale`
  writes the scale once, `set wr_vecnames` a first line with the names, `set numdgt=<n>` n digits behind
  the point in place of 8, and `set appendwrite` adds to a file that is there.
- **The file must lie in the folder where the program was started, or below it.** An absolute path, `..`,
  a hidden name (`.x`), a symbolic link that leads out and the netlist itself are refused with a warning, and
  the run goes on. For it is the netlist that names this file, and you may have it from someone else.
  ngspice-47 writes anywhere. A folder must exist. A file of that name is overwritten.
- `wrdata` follows any analysis, and `run`, after which it takes the last analysis in the
  order of ngspice: AC, DC, operating point, transient, noise. For another, put `setplot ac1` before it.
- After `noise` the signals are `onoise_spectrum` and `inoise_spectrum`, or `onoise_total` and `inoise_total`
  in a file of their own. ngspice needs `setplot noise1` for the first two.
- The scale of an operating point and of the noise totals is 0; ngspice-47 repeats the first value there.
- With a signal that the analysis does not have, the file is not written, as in ngspice-47.
- [Ranges and rows](#ranges-points-and-rows-in-a-control-block) have their own scale. The columns of a file need the same
  number of points, and with `wr_singlescale` the same scale; else it is not written.
- `.TEMP` and `.STEP` runs add their endings to the name (`step_27C.txt`).
  A line that `echo` or `print` writes before the first analysis is in the file of each temperature.

### Raw files of a control block (`write`)

The command `write <file> <signal> ...` of a `.control` block writes signals of the analysis before it to a
SPICE3 raw file, for a waveform viewer, the command [`load`](#raw-files-as-a-reference-load) here or in ngspice, or a script:

```spice
.control
tran 10n 1m
let p = v(in)*i(V1)
write all.raw
write power.raw v(out) v(in)-v(out) p
ac dec 20 10 1Meg
write both.raw v(out) tran1.v(out)
.endc
```

- **Without signals, `write` writes them all;** with a `.SAVE`, those that it names. `write` alone writes the
  file `rawspice.raw`. A signal may be an expression or a waveform of `let`.
- The file is binary; after `set filetype=ascii` it is text, with 15 digits behind the point.
- **The plots and the names and quantities of signals are those of ngspice-47** (run 2026-12-27), and so differ from the files of
  `--raw-out`: `Title` is the netlist's title, the first variable of a DC sweep is `v(v-sweep)`, `i(i-sweep)`,
  `res-sweep`, `temp-sweep` or the name of the parameter, and AC values are complex. The plots are `Operating Point`,
  `DC transfer characteristic`, `Transient Analysis`, `AC Analysis`, `Noise Spectral Density Curves`,
  `Integrated Noise`, `Transfer Function`, `Pole-Zero Analysis`, `Sensitivity Analysis`, `SP Analysis`, `DISTORTION - 2nd harmonic` and such, and behind
  `linearize`, `fft` and `psd` `Transient Analysis (linearized)`, `Spectrum` and `PSD`. ngspice-47 loads the files.
- **Expressions and variables of `let` have the quantity `notype`,** and a variable keeps its name. ngspice-47 derives both: `let g = db(v(out))` is a
  `decibel`, `v(in)*i(V1)` a `power`, and `let u = v(in)` becomes `v(u)`, a `voltage`. `db(v(out))` is written as the signal `vdb(out)` here. The values are the same.
- **Signals of several analyses** make a plot for each, in the order of the analyses.
  `set appendwrite` adds the plots to a file that is there.
- The signals of one plot need the same points, so a [range](#ranges-points-and-rows-in-a-control-block) goes with
  others of its points; else the file is not written, nor with a single number of `let`, which `print` writes.
  ngspice-47 fills a shorter signal with zeros.
- After `noise`, `write` alone takes the totals; the densities follow `setplot noise1`, or are named (`onoise_spectrum`).
- Where the file may lie, the analyses that `write` follows, a signal that is not there and the endings of
  `.TEMP` and `.STEP` runs: as for [`wrdata`](#table-files-wrdata). The file of `--raw-out` or `--raw-binary-out`
  is refused too. Before the first analysis nothing is written; ngspice-47 writes its constants.

### Raw files as a reference (`load`)

The command `load <file> ...` of a `.control` block reads raw files, those of `write`, `--raw-out`, `--raw-binary-out` or ngspice, so
that the commands can compare the circuit with an earlier one or with measured values:

```spice
.control
load ref.raw
tran 10n 1m
let d = v(out) - tran1.v(out)
let worst = vecmax(abs(d))
echo the largest difference is $&worst V
.endc
```

- **Each plot of the file becomes a plot,** with the name that ngspice-47 gives it: `tran1` for a `Transient Analysis`, `ac2` for an `AC Analysis`. A line
  in the output tells it, `load ref.raw: tran1 is Transient Analysis, 1001 points`. The last one is the current plot.
- **The signals have the names in the file,** whatever the circuit has. `v(out)`, `out`, `vdb(out)`, `v(out,in)`, `time` and expressions of them work as for an
  analysis, and so do `display`, `meas`, `setscale`, `wrdata`, `write`, `fft`, `psd`, `spec` and `fourier`. `linearize` takes a transient of the netlist only.
- **`v(out) - tran1.v(out)` needs the same number of points,** so write the reference with the same steps, or behind `linearize`.
- **A file that this run writes cannot be read in it,** as the program writes the files behind all commands. The warning names the plot that has the same
  signals. ngspice-47 writes at once.
- A file that is no raw file, or is cut off, gives a warning, and the commands go on. Files of LTspice are in another form and are refused.
- With `load` and no analysis in the netlist, the program runs none: a netlist can only read a file and print from it.

### Touchstone (`.SP`)

The file `<base>.s<N>p` for N ports, such as `circuit.s2p`, with `<base>`
as for the AC CSV and the same endings under `.TEMP` and `.STEP`
(`circuit_27C.s2p`). Frequencies are in Hz and each S<sub>ij</sub> is its
real and imaginary part (`# Hz S RI R <Z0>`). Two ports give one line per
frequency in the order S11, S21, S12, S22; more ports give the matrix row by
row. With one Z0 for all ports the file is of version 1 of the format. Ports
with different Z0 need version 2.0, whose `[Reference]` line has one
resistance per port; not every tool may read it.

The command `wrs2p <file>` of a `.control` block writes such a file for the `sp` before it, with two ports; without a name it is `s_param.s2p`. The file
may lie where those of [`wrdata`](#table-files-wrdata) may. The reference resistance is that of the ports; ngspice-47 takes the variable `Rbase` for it.

### Monte Carlo CSV (`.MC`)

The file `<base>_mc.csv`, with `<base>` as for the AC CSV and the same endings
under `.TEMP` and `.STEP`. After a line of comment with the seed, there is a
header and one row per run, with 17 digits:

```text
run,v(<node>),i(<source>),<measure>,...
```

The columns are those of the table that the program prints. A measure of a nested
sweep has one column for each value of the outer source, `gain (V2 = 3)`, with as many
digits as tell the values apart. A name that measures of several analyses have gets the
analysis, `gain (DC)` and `gain (TRAN)`, and one given twice in an analysis a number, `gain #2`. A
field is empty where a run or its measure failed.

### WAV (`--wav-out`)

PCM, one channel per node (ground excluded). The transient result is
interpolated linearly at the sample rate. A voltage of ±1 V is full scale
and larger values are clipped. 8-bit samples are unsigned; 16-, 24- and
32-bit samples are signed integers.

## Build options

| CMake option | Default | Effect |
| --- | --- | --- |
| `CMAKE_CXX_STANDARD` | 26 | 26 (CMake 3.30+) or 23 (CMake 3.25+). Other values are rejected |
| `BUILD_TESTS` | ON | Build the tests. On `main`, CMake checks for Python 3.12 or later at configure time. |
| `BUILD_BENCHMARKS` | OFF | build the benchmarks |
| `ENABLE_COVERAGE` | OFF | add `--coverage` (GCC and Clang) |
| `SANITIZE_ADDRESS` | OFF | build with AddressSanitizer (GCC and Clang) |
| `KIRIMASPICE_WITH_OSDI` | OFF | enable experimental [OSDI models](notes/verilog-a-osdi-plan.md#run) and `--osdi` |
| `KIRIMASPICE_WITH_HDF5` | OFF | enable [`--hdf5-out`](notes/hdf5-output.md) using the HDF5 C library with Shuffle and DEFLATE |
| `KIRIMASPICE_WITH_SUNDIALS` | OFF | sets a macro only |
| `KIRIMASPICE_SOLVER` | `KLU` | default backend name |

`cmake --install build` installs the program `kirimaspice` alone, to
`bin/` under the prefix (the CTest test `install_program_only` checks
this). The install omits the C++ library, its headers and its dependencies.
There is no C++ package configuration yet. [CMake](../CMakeLists.txt) links
`kirimaspice_lib` to OpenMP only when it finds OpenMP.

The build also makes `kirimaspice_c`, a shared library with the C
interface of the library's transient session, which a mixed-signal host
drives ([MIXED_SIGNAL.md](MIXED_SIGNAL.md)).
`cmake --install build --component transient-api` installs it to `lib/`
under the prefix, with its header `include/kirimaspice/transient.h`; at
run time the loader must find it and KLU
([User Manual](USER_MANUAL.md#embed-a-transient-session)).

## C interface

`include/kirimaspice/transient.h` declares the C interface of a
fixed-step transient session, and `kirimaspice_c` exports it. These
tables were written on 2026-12-14 from `src/solvers/transient_c.cpp` and
`src/solvers/transient_session.cpp`; the C test `transient_c_api` runs
most of the calls. The
[User Manual](USER_MANUAL.md#embed-a-transient-session) draws the states
of a session that the second column names: the committed point, tentative
points after `advance`, and a failed step.

| Function | Allowed in | What it does |
| --- | --- | --- |
| `kirimaspice_set_log` | while no other thread is in the library | Chooses the messages from a level on, and where they go: to a callback, or to standard error. Holds for all sessions |
| `kirimaspice_transient_begin` | — | Parses netlist text, solves the operating point at time 0 and returns a session at that committed point |
| `kirimaspice_transient_begin_file` | — | The same for a file; `.INCLUDE` is resolved relative to it |
| `kirimaspice_transient_begin_with_inputs`, `…_begin_file_with_inputs` | — | Also take the values of D/A inputs for the operating point; an input not given starts at X |
| `kirimaspice_transient_begin_file_with_reader` | — | Asks a callback for the value of each D/A input, once per input, before the operating point |
| `kirimaspice_transient_begin_configured`, `…_begin_file_configured` | — | Take a zero-initialized `kirimaspice_session_inputs`: D/A values (which take precedence over the reader), a reader, and DC voltages of independent voltage sources |
| `kirimaspice_transient_advance` | any | Takes one step that ends no later than `limit`; repeat until the point's time is `limit`. A limit off the step grid inserts a step at that time; a limit at the current time does nothing |
| `kirimaspice_transient_commit` | committed, tentative | Makes the current point final |
| `kirimaspice_transient_rollback` | any | Returns to the committed point with the device history |
| `kirimaspice_transient_drive` | committed | Sets a D/A input (`dac_bridge`) to 0, 1, X or Z |
| `kirimaspice_transient_drive_voltage` | committed | Sets a constant independent voltage source, in volts |
| `kirimaspice_transient_point` | any | The current point: its time, the node voltages without ground and the branch currents. The arrays are borrowed until the next `advance`, `rollback` or `end` |
| `kirimaspice_transient_node_name`, `…_branch_name` | any | The names, in the order of the point's arrays; NULL past the end. Valid until `end` |
| `kirimaspice_transient_input_name`, `…_output_name` | any | The names of the D/A inputs and A/D outputs; NULL past the end |
| `kirimaspice_transient_sample` | any | An A/D output at the current point, tentative or not: 0, 1 or X, the time of its last crossing and its transport delay, which the host applies after commit |
| `kirimaspice_transient_stop_time` | any | `TSTOP` of the `.TRAN` |
| `kirimaspice_transient_end` | any | Releases the session, tentative points included; accepts NULL |

A changed drive restarts integration at the next step, as a source
breakpoint does ([Transient analysis](TRANSIENT_ANALYSIS.md#integration-methods)).
The functions that take a `kirimaspice_error*` write a message into it
when they fail and clear it when they succeed; it may be NULL.

Besides the results the library has messages, such as the warning about a
directive that it does not know. It writes none of them to standard output.
Unless `kirimaspice_set_log` says otherwise, those of the levels
`KIRIMASPICE_LOG_WARNING` and `KIRIMASPICE_LOG_ERROR` go to standard error.

| Status | Returned when |
| --- | --- |
| `KIRIMASPICE_OK` | The call did what it says |
| `KIRIMASPICE_INVALID_ARGUMENT` | A NULL handle or pointer; an unknown log level; an unknown D/A input; a source that is not a constant independent voltage source, or a voltage that is not finite; an `advance` limit outside the rest of the run; a reader that returns nonzero; a netlist the session cannot run, which needs one `.TRAN` with fixed steps (no `.OPTIONS ADAPTIVE_STEP=1`, no `.STEP`, at most one `.TEMP` value) |
| `KIRIMASPICE_INPUT_ERROR` | `begin…`: the netlist cannot be read or parsed, or its circuit cannot be built |
| `KIRIMASPICE_SOLVE_FAILED` | `begin…`: the operating point at time 0 failed; `advance`: the step failed. A `B` expression that fails during either counts. After a failed step `advance` returns it again until `rollback` |
| `KIRIMASPICE_INVALID_STATE` | `commit` after a failed step; `drive` or `drive_voltage` while tentative points exist |
| `KIRIMASPICE_INTERNAL_ERROR` | Any other exception |

## Source files

- The command line: `src/main.cpp`.
- The netlist parser: `src/parser/`; numbers:
  `include/kirimaspice/util/units.hpp`; defaults:
  `SimulationConfig` in `include/kirimaspice/core/types.hpp`.
- Subcircuit expansion: `src/circuit/circuit_graph.cpp`.
- Output writers: `src/output/`.
- The transient session and its C interface: `src/solvers/transient_session.cpp`,
  `src/solvers/transient_c.cpp` and `include/kirimaspice/transient.h`.

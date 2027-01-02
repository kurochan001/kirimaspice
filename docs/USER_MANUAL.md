# kirimaspice User Manual

[日本語](USER_MANUAL.ja.md) · This English text is the main version; the Japanese version follows it, and where they differ, this text holds.

This manual covers building kirimaspice, writing a netlist, running the
analyses the program offers and reading the results. It was reviewed on
**2026-12-06** against commit `60c52d5`, built on macOS 27.2.1 (arm64)
with GCC 16.2.0; the program reported `kirimaspice v0.0.0`, and the values
its examples show were checked by running that build. On 2026-12-29 all seven complete netlists in this manual ran successfully
with both the v0.0.5 release and development build `60f1a7ae`.
All seven also ran successfully at `94cf1ba8` on 2026-12-31.

For lookup by option, element, directive or output format, use the
[Reference Manual](REFERENCE_MANUAL.md). For what is known to be wrong or
missing, see [KNOWN_ISSUES.md](../KNOWN_ISSUES.md); this manual points to it
where a rule below exists only to avoid one of those problems.

## Contents

- [Build](#build)
- [Run your first simulation](#run-your-first-simulation)
- [Write a netlist](#write-a-netlist)
- [Choose the analyses](#choose-the-analyses)
- [Save the results](#save-the-results)
- [Use the Python tools](#use-the-python-tools)
- [Reuse parts of a netlist](#reuse-parts-of-a-netlist)
- [Help the operating point converge](#help-the-operating-point-converge)
- [Interpret exit codes and messages](#interpret-exit-codes-and-messages)
- [Troubleshoot](#troubleshoot)
- [Report a problem](#report-a-problem)

## Build

These commands target `main`. For the v0.0.6 release, see the [build requirements by version](../README.md#building).
The default C++26 build needs CMake 3.30 or later, a compiler with C++26 support, Ninja, Git and
the SuiteSparse development files (KLU 2.3.2 or later, available in SuiteSparse 7.6.1).
The tests are enabled by default and require Python 3.12 or later.
The first configure needs network access to fetch the pinned dependencies.

On Ubuntu 24.04, select GCC 14. If the system CMake predates 3.30, use a virtual
environment as shown below. Install ngspice to run the full test suite.

```sh
sudo apt install build-essential g++-14 cmake ninja-build python3-venv libsuitesparse-dev git ngspice
python3 -m venv build-venv
. build-venv/bin/activate
python3 -m pip install cmake==3.31.6
export CC=gcc-14 CXX=g++-14
```

For C++23, pass `-DCMAKE_CXX_STANDARD=23` with CMake 3.25 or later and a C++23
compiler. Use separate build directories when changing standards or compilers.
[Testing and comparing both modes](DEVELOPMENT.md#compare-standards)

From the source tree, run

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

- The build directory may be anywhere; the commands here use `build/`.
- If SuiteSparse is installed somewhere CMake does not search, add
  `-DCMAKE_PREFIX_PATH=<its prefix>` to the first command.
- `python3 tools/local_ci.py` builds the project, runs the tests and reports
  failures, skips and disabled cases. See the [README status](../README.md#status)
  for the latest measured totals.

The program is `build/kirimaspice`; `build/kirimaspice --version` prints
its version, for example `kirimaspice 0.0.7-dev (1234abcd)`, and the first line it logs
in a run gives it too. `-dev` marks a build between releases, and the hash is the commit
that was built, followed by `-dirty` if its files had been changed. A build of a source archive has no hash.
Keep this version with any result you want to reproduce.

### Embed a transient session

A C++ caller can give a parsed netlist to `TransientSession`, or lend it an
expanded circuit for the duration of a run. The C API accepts netlist text
or a file. Build and install its shared library and C header with:

```sh
cmake --build build --target kirimaspice_c
cmake --install build --prefix "$PWD/install" --component transient-api
```

Include `<kirimaspice/transient.h>` and link with `-lkirimaspice_c`.
The runtime loader must be able to find that library and SuiteSparse.
Each handle solves one fixed-step transient on its caller's thread.
`begin` returns the point at time zero. `advance(limit)` takes one
accepted step, so repeat it to reach the limit. An event between grid
points inserts a shorter integration step. `commit` makes the current
point final. `rollback` restores the last final point, including device
history. Copy any waveform arrays you need to retain before advancing or
rolling back. End each session when finished. The
[C test](../tests/unit/test_transient_c.c) shows the complete call sequence.

![Begin leaves a committed point at time 0. Advance adds tentative points; commit makes the last one final and rollback returns to the committed point. A failed step stays until rollback, and drives are accepted only at the committed point.](figures/transient-session-states.svg)

The library writes nothing to the standard output of its host. Warnings and
errors go to standard error, one line each that begins with `kirimaspice: `. To
take the messages yourself, pass a function and the lowest level that you want
to `kirimaspice_set_log` before the first session:

```c
static void take(void* context, kirimaspice_log_level level, const char* message) {
    fprintf((FILE*)context, "%d %s\n", (int)level, message);
}

kirimaspice_set_log(KIRIMASPICE_LOG_INFO, take, my_log_file);
```

`KIRIMASPICE_LOG_OFF` switches all messages off. The function gets one message
at a time, perhaps on a thread of the library, and must not call the library.
A C++ host uses the default logger of spdlog, which writes to standard output
unless the host sets another, as `src/main.cpp` does.

Both interfaces read a netlist alike in every locale that the host has set:
the decimal point is a point, and the letters are those of ASCII.

The [C interface reference](REFERENCE_MANUAL.md#c-interface) lists every
function, the state in which it may be called and the status it returns.

A host can set the DC value of an independent voltage source in the initial
operating point, then change its voltage at a committed time. Supply the
source name and volts as `kirimaspice_source_voltage` entries in a
zero-initialized `kirimaspice_session_inputs`, then pass it to
`kirimaspice_transient_begin_configured` (text) or
`kirimaspice_transient_begin_file_configured` (file). Call
`kirimaspice_transient_drive_voltage` for subsequent changes. Values are
held between changes. The first step after a change restarts integration
history. A source with its own transient waveform cannot also take a host
voltage.

`A` elements of the `dac_bridge` and `adc_bridge` models connect a session
to the logic signals of its host: `kirimaspice_transient_drive` drives a
logic input and `kirimaspice_transient_sample` reads a logic output.
[Mixed-signal simulation](MIXED_SIGNAL.md) shows them with kirimasim. The
program alone does not run such a netlist: it stops with
`<name> requires a mixed-signal session` and exit code 2.

## Run your first simulation

The repository has a small voltage divider in
`examples/test_simple_divider.sp`:

```spice
* Simple voltage divider test
* Expected: V(n2) = 1.65V (half of 3.3V)

.title Simple Voltage Divider

VDD n1 0 DC 3.3
R1 n1 n2 1k
R2 n2 0 1k

.op

.end
```

![VDD connects n1 to ground. The midpoint n2 between the two 1 kΩ resistors is at 1.65 V. The arrow into the positive supply terminal defines positive I(VDD).](figures/voltage-divider.svg)

Run it:

```sh
build/kirimaspice examples/test_simple_divider.sp
```

The program writes the result to standard output:

```text
=== DC Operating Point ===
V(0) = 0 V
V(n1) = 3.3 V
V(n2) = 1.65 V
I(VDD) = -0.00165 A
```

Its log lines, `kirimaspice: info: ...` and the like, go to standard
error, so `build/kirimaspice examples/test_simple_divider.sp > out.txt`
keeps the result alone; `--log-level warning` leaves out the `info`
lines.

`I(VDD)` is negative because the source delivers current to the circuit:
as in SPICE, the current of a voltage source is positive when it flows
into its `+` terminal through the source.

More netlists, each with its analytic solution and the result the program
gives, are in [examples/](../examples/README.md).

## Write a netlist

A netlist is a text file. Each line has one job:

![An RC netlist with notes. The first line is the title, a line with an asterisk is a comment, V1, R1 and C1 give a name, their nodes and a value, and lines with a dot ask for a transient analysis and a measurement.](figures/netlist-anatomy.svg)

Run as it stands, this netlist prints `t50 = 0.000693202`: the output
reaches half of its final value after 0.693 ms, which is RC·ln 2.

The rules below are the ones that most often
surprise someone who has used another SPICE simulator; the
[Reference Manual](REFERENCE_MANUAL.md#netlist-syntax) has the full list.

- **The first line is the title**, whatever it contains, also when it is
  empty, as in ngspice: a netlist that starts with an empty line has an
  empty title, and its second line is read as a line of the circuit.
  `.title` is ignored with a warning.
- **Comments** run from a leading `*` or any `;` to the end of the line.
  A `;` works even inside an expression or quotes. Outside braces and
  single or double quotes, write `$ load` or `//load` at the start of a
  line or after whitespace. Follow `$` with whitespace or the end of the line.
- **Continuations** start with `+` and may follow blank lines or comment
  lines. A comment on the previous line ends before the continuation.
- **Ground is `0`,** and a node named `gnd` in any case is ground too.
- **Names are not case-sensitive:** `OUT` and `out` are one node, and node
  names are written in lower case. Element names, model names, keywords
  such as `DC`, `AC`, `PULSE` and directive names are not case-sensitive
  either.
- **Numbers** take the scale factors `T`, `G`, `MEG`, `K`, `MIL`, `M`, `U`,
  `N`, `P`, `F` and `A` in either case, as in ngspice. **`M` is milli
  whatever its case**: write `1MEG` for 10⁶. Letters after a number or a
  scale factor are ignored, so `10mA` is 0.01, `1kHz` is 1000, and `10MHz`
  is 0.01 and `1A` is 10⁻¹⁸. A scale factor or `R` may stand for the
  decimal point: `4k7` is 4700 and `4R7` is 4.7. Anything else after a
  number is an error (`2*1k`, `1.5.3k`). Expressions (`{2*1k}` is 2000) and `.OPTIONS`
  values (`ITL1=1k` is 1000) take scale factors too.
- **A `.MODEL` line may stand anywhere** in the netlist, before or after
  the elements that use it.
- **A source takes a DC value, an AC input and a waveform** (`PULSE`,
  `SIN`, `EXP`, `PWL`, `SFFM`, `AM`, `TRNOISE` or `TRRANDOM`), each optional:
  `V1 in 0 DC 0 AC 1 PULSE(0 1 0 1n 1n 1 2)`. For `PULSE(0 1)`, the delay
  defaults to zero, both edge times to `TSTEP`, and the width and period to
  `TSTOP`. The [Reference Manual](REFERENCE_MANUAL.md#sources) illustrates
  all five intervals.
- `.END` does not end the file: lines after it are read too.

A transient example, an RC circuit charged through a step:

```spice
RC step response
V1 in 0 DC 0 PULSE(0 1 0 1n 1n 1 2)
R1 in out 1k
C1 out 0 1u
.tran 10u 5m
.end
```

### Try a compiled Verilog-A model

In v0.0.6, enable `-DKIRIMASPICE_WITH_OSDI=ON` and follow the [divider instructions](notes/verilog-a-osdi-plan.md#run)
to compile the example models for your platform. **Use only a trusted library. Opening it can execute native code.**
With the binary and library in `build/external`, run

```sh
build/external/kirimaspice --osdi "$PWD/build/external/devices.osdi" examples/osdi_divider.sp
```

In [the netlist](../examples/osdi_divider.sp), `N1 high out k_resistor r=500 scale=2` gives a 1 kΩ resistor.
Together with `R2` it divides 3.3 V in half. Check for `V(out) = 1.65 V`.

## Choose the analyses

Choose the main question first; the detailed syntax and the directives
for temperature runs and harmonics follow below.

| What do you want to inspect? | Main analysis |
| --- | --- |
| Bias voltages and currents, and `gm`, `gds` and `vth` of the [transistors](REFERENCE_MANUAL.md#operating-values-of-transistors-and-diodes) | operating point: `.OP` |
| Response to a changing source value, resistance or temperature | DC sweep: `.DC` |
| A waveform over time | transient: `.TRAN` |
| Small-signal magnitude and phase over frequency | AC: `.AC` |

The figure asks one amplifier these four questions
([the example](../examples/README.md#one-amplifier-five-analyses)).

![Four panels for one common-source amplifier: the circuit with its bias point, the transfer curve with the slope at that point, the sine at gate and drain over time, and the gain over frequency.](figures/four-analyses.svg)

More questions have an analysis of their own, each with an example to run:

| What do you want to know? | Write | Example |
| --- | --- | --- |
| How does the result change with a component's value? | `.STEP PARAM` | [Three capacitors in one run](../examples/README.md#three-capacitors-in-one-run) |
| How long is a delay, how high is a peak? | `.MEASURE` | [CMOS inverter](../examples/README.md#cmos-inverter) |
| Which harmonics does a waveform have? | `.FOUR` | [Harmonics of a square wave](../examples/README.md#harmonics-of-a-square-wave) |
| Which frequencies does it hold? | `.control` with `linearize` and `fft` | [The spectrum of a square wave](FAQ.md#how-do-i-get-the-spectrum-of-a-waveform) |
| What are `gm` and `vth` of a transistor, and how wide should it be? | `.OP`, `@m1[gm]` | [The width from gm/ID](../examples/README.md#the-width-of-a-transistor-from-gmid) |
| How much noise is there, and from which part? | `.NOISE`; `noise` in `.control` | [Thermal noise of a filter](../examples/README.md#thermal-noise-of-a-filter), [parts](REFERENCE_MANUAL.md#results-of-noise-tf-pz-sens-sp-and-disto-in-a-control-block) |
| How much does an amplifier distort? | `.DISTO` | [Distortion of an amplifier](../examples/README.md#distortion-of-an-amplifier) |
| Does the circuit ring, and how fast? | `.PZ` | [RLC step response](../examples/README.md#rlc-step-response) |
| What is the power, the mean or the largest value, and for which part? | `.control` with `let` | [Compute with the results](#compute-with-the-results) |
| Which model should a transistor have? | `.MODEL` | [Device models in pictures](DEVICE_MODELS.md#choose-a-model) |

The program runs these analyses:

| You write | The program runs |
| --- | --- |
| `.op` (or nothing) | DC operating point |
| `.DC <source> <start> <stop> <step>` | DC sweep of a source |
| `.DC <src1> ... <src2> <start2> <stop2> <step2>` | nested sweep; the first source is swept for each value of the second |
| `.DC R1 1k 10k 1k`, `.DC TEMP -40 125 5`, `.DC PARAM rv 1k 10k 1k` | the same sweep of a resistor, the temperature or a parameter, also by `DEC`, `OCT` and `LIST` ([forms](REFERENCE_MANUAL.md#sweeps-of-dc)) |
| `.TRAN <tstep> <tstop> [<tstart> [<tmax>]] [UIC]` | transient |
| `.AC DEC\|OCT\|LIN <n> <fstart> <fstop>` | small-signal AC |
| `.TF v(<node>) <source>` | the small-signal DC gain from the source to the output, and the input and output resistances |
| `.SENS v(<node>)` | DC sensitivity at the operating point |
| `.SENS v(out) AC DEC 10 1k 100k` | complex AC sensitivity from 1 kHz to 100 kHz, with ten points per decade |
| `.NOISE V(<out>) <source> DEC\|OCT\|LIN <n> <fstart> <fstop>` | the output noise and the input-referred noise over frequency |
| `.DISTO DEC\|OCT\|LIN <n> <fstart> <fstop> [<f2overf1>]` | the harmonics, or the products of two tones, of small signals |
| `.PSS <period> <step> [MAXITER=n]` | [One steady-state period](PERIODIC_ANALYSIS.md) of a driven circuit in v0.0.6. Specify both times in seconds and run `.PSS` alone. |
| `.TEMP <t1> <t2> ...` (°C) | every analysis at each temperature (see below) |
| `.STEP PARAM <name> <start> <stop> <step>`, `.STEP PARAM <name> LIST <values>` | every analysis once for each value of the parameter (see below) |
| `.FOUR <f> v(<node>) ...` | the harmonics of each signal, after the transient |

Apart from `.PSS`, a netlist can request several analyses. They run in the order DC sweep,
operating point, transfer function, sensitivity, transient, AC, distortion, noise. With both `.OP` and `.DC`, both run, as
in ngspice. A netlist that asks for none runs the operating point as for `.OP`:
it prints the voltages and currents and writes the output files.

The program runs the analyses the parser read. An analysis line counts
after its `+` continuation lines are joined, in the text of `.INCLUDE` and
`.LIB` files, and in the branch of `.IF` that is taken, never in a
comment; `.OPTIONS` is no analysis line.

A `.control` block can request `op`, `dc`, `tran`, `ac`, `tf`, `sens`, `pz`,
`noise` and `disto` repeatedly, and `sp`, of which the last counts. Each request uses the settings in effect at that command.
The divider below first uses two 1 kΩ resistors, then 3 kΩ and 1 kΩ.
For a 2 V supply, `V(out)` is 1 V and then 0.5 V.

```spice
Divider with two operating points
V1 in 0 2
R1 in out 1k
R2 out 0 1k
.control
op
alter R1=3k
op
.endc
.end
```

The results stand in the order of the commands. `run` runs the analysis lines
of the netlist, as `.tran`, where it stands; without it they follow the block.
Use `print` to add signals to an analysis table. More is in the
[reference manual](REFERENCE_MANUAL.md#how-the-program-chooses-analyses).

### Compute with the results

The commands of a `.control` block read the results of the analyses before them.
This one tries three loads and gives the power that each takes at the end, and
the time at which its voltage passes 1 V:

```spice
Which load takes the most power
V1 in 0 PULSE(0 5 0 1n 1n 1 2)
R1 in out 1k
C1 out 0 100n
RL out 0 1k
.control
foreach r 500 1k 2k
  alter RL = $r
  tran 1u 1m
  let p = v(out)^2/$r
  let last = p[length(p)-1]
  meas tran t1 when v(out)=1
  echo RL = $r: $&last W and 1 V after $&t1 s
end
.endc
.end
```

Beside the measures it prints these lines:

```text
RL = 500: 0.00555556 W and 1 V after 3.05592e-05 s
RL = 1k: 0.00625 W and 1 V after 2.55528e-05 s
RL = 2k: 0.00555555 W and 1 V after 2.37866e-05 s
```

The load equal to `R1` takes the most, (5 V)²/(4 × 1 kΩ) = 6.25 mW, and its voltage
passes 1 V after 50 µs × ln(1/0.6) = 25.54 µs. ngspice-47 reads the same netlist.

| To | Write |
| --- | --- |
| name a number or a whole waveform | `let x = v(out)[3]`, `let p = v(out)*i(V1)` |
| take the mean, the largest value, the integral | `mean(p)`, `vecmax(p)`, `integ(p)` |
| take a part of a waveform, by its points or by the time | `v(out)[0,9]`, `mean(v(out)[[5u,10u]])` |
| gather a number of each run of a loop | `let r = unitvec(3)` before the first analysis, `let r[k] = last`, `print r` |
| gather waveforms of several runs | `setplot new`, `set p = $curplot`, and in the loop `let {$p}.r{$k} = v(out)` |
| keep a word or a list | `set v = ( 500 1k 2k )`, `foreach r $v`, `$v[2]` |
| make a function of your own | `define last(x) x[length(x)-1]` |
| draw random part values | `alter R1 = 1k*(1+0.05*sgauss(0))` |
| get a gain in dB in AC | `print db(v(out)/v(in))` |
| get the harmonics or the spectrum of a transient | `fourier 1k v(out)`; `linearize`, `fft v(out)`, `print db(v(out))`; `psd 1 v(out)` for the power density |
| get the noise, the gain, a pole or an S-parameter as a number | `noise`, `tf`, `pz` or `sp`, and then `inoise_total`, `transfer_function`, `pole(1)`, `db(S_2_1)` |
| get the bandwidth of a two-port | `let g = db(S_2_1)`, `meas sp fc when g=-3` |
| compare with an earlier or a measured result | `load ref.raw`, and behind the analysis `v(out) - tran1.v(out)` |
| draw one signal over another | `setscale v(in)`, `print v(out)` |
| decide and repeat | `if x > 1`, `while`, `repeat 5`, `foreach r 1k 2k` |
| change an element, a model card, or a parameter of the netlist | `alter R1 = 2k`; `altermod nm vto=0.6`; `alterparam rv=2k` and then `reset` |
| change the temperature or another option | `option temp=125 reltol=1e-4` |
| read an analysis before the last one | `tran1.v(out)`, or `setplot tran1` |
| write a line, or a table or a raw file | `echo x is $&x`, `wrdata out.txt v(out) p`, `write out.raw v(out) p` |
| write lines to a text file | `echo $&x >> log.txt`, `print line p > p.txt` |

The rules are in the Reference Manual: [numbers](REFERENCE_MANUAL.md#numbers-from-the-results-in-a-control-block),
[waveforms](REFERENCE_MANUAL.md#waveforms-in-the-commands-of-a-control-block),
[ranges and rows](REFERENCE_MANUAL.md#ranges-points-and-rows-in-a-control-block),
[spectra](REFERENCE_MANUAL.md#spectra-in-a-control-block),
[complex numbers](REFERENCE_MANUAL.md#complex-numbers-in-the-commands),
[other parameter values](REFERENCE_MANUAL.md#other-parameter-values-in-a-control-block),
[other options](REFERENCE_MANUAL.md#other-options-in-a-control-block),
[variables and functions](REFERENCE_MANUAL.md#variables-and-functions-in-a-control-block),
[plots and text files](REFERENCE_MANUAL.md#plots-and-text-files-in-a-control-block),
[table files](REFERENCE_MANUAL.md#table-files-wrdata) and [raw files](REFERENCE_MANUAL.md#raw-files-of-a-control-block-write), [`load`](REFERENCE_MANUAL.md#raw-files-as-a-reference-load),
[noise, gain and S-parameters](REFERENCE_MANUAL.md#results-of-noise-tf-pz-sens-sp-and-disto-in-a-control-block).

### Repeat every analysis

`.TEMP` with one value means `.OPTIONS TEMP` with that value. With several
values, every analysis runs at each of them, each run after a line
`=== Temperature <t> °C ===`, and its WAV, AC CSV and Touchstone files carry the
temperature in their names (see [Save the results](#save-the-results)). A
value may depend on the temperature: `R1 a b '1k*(1+3.9m*(TEMPER-25))'`
([the temperature in a value](REFERENCE_MANUAL.md#the-temperature-in-a-value)).

`.STEP PARAM <name> ...` runs every analysis once for each value of the
parameter; the netlist is read again with that value. Each run follows a
line `=== Step <name> = <value> ===`, and its WAV, AC CSV and Touchstone files
carry `_<name>_<value>` in their names. Only the first `.STEP` line is
run; another is named in a warning.

`.TF <output> <source>` prints the small-signal DC gain from the source to
`v(<node>)`, `v(<node>,<node>)` or `i(<element>)` and the input and
output resistances,
under `=== Transfer Function ===`.
`.SENS <output> [<output> ...]` prints, for each output (`v(<node>)`,
`v(<node>,<node>)` or `i(<element>)`) under
`=== Sensitivity of <output> ===`, the output at the operating point and
one row per parameter: the element, the parameter (`DC` is a source's
value), its value, the sensitivity (the change of the output per unit of
the parameter) and the normalized sensitivity (the relative change of the
output per relative change of the parameter). The rows with the largest
normalized sensitivity come first, and a parameter without a row (its
value is 0, or its device takes no step of it) is named in a line that
begins `Not computed`.

For a voltage transfer, `.PZ in 0 out 0 VOL PZ` prints its DC gain,
poles and zeros. `CUR` drives a unit current into the positive input
terminal. Use `POL` or `ZER` to request just the poles or just the zeros.
A series 1 kΩ resistor driving a 1 µF capacitor to ground has one pole
at −1000 s⁻¹ and DC gain 1 at the capacitor. A voltage source between the
input terminals may give the bias; it is then the input. Transistors, diodes
and other nonlinear devices count with their conductances and capacitances at
the operating point, so an amplifier shows its poles at once.

An AC sensitivity sweep uses the sources’ AC excitations. For example,
`.sens v(out) ac lin 3 100 300` prints derivatives at 100, 200 and 300 Hz.
The columns `dRe/dP` and `dIm/dP` are the real and imaginary parts of the
change in the output phasor per unit change in the named parameter.
For sources, `DC` varies the bias, `ACMAG` varies the AC amplitude and
`ACPHASE` varies the phase in degrees. Inside a `.control` block, write
`sens` with the same arguments.
`.SP` computes the S-parameters between ports and writes them to a
Touchstone file, which RF tools read:

```spice
* Low-pass filter, 1 GHz, 50 ohm
.port 1 in 0 Z=50
.port 2 out 0 Z=50
C1 in 0 3.1831p
L1 in out 15.9155n
C2 out 0 3.1831p
.sp lin 40 100meg 4g
.end
```

`circuit.cir` gives `circuit.s2p` next to it, with S11, S21, S12 and S22 at 40
frequencies; at 1 GHz |S21| is 0.7071 (−3 dB). A port has its resistance in
series in every analysis, so couple it to a biased node through a capacitor
([Ports](REFERENCE_MANUAL.md#ports)). ngspice's
`V1 in 0 portnum 1 z0 50` is read too.

`.MC` shows how the tolerances of the parts spread the results. It repeats the
analyses with new random values and prints the statistics of each `.MEASURE`:

```spice
* RC low-pass whose parts vary
V1 in 0 AC 1
R1 in out {gauss(1k, 0.02, 1)}
C1 out 0 {gauss(100n, 0.05, 1)}
.ac dec 200 1k 3k
.measure ac fc when vdb(out)=-3.0103
.mc 2000 ac seed=1
.end
```

Here 1 kΩ has a standard deviation of 2 % and 100 nF one of 5 %. The cutoff
frequency is 1591.55 Hz with the nominal values and has a standard deviation of
86.1 Hz (5.4 %) in the 2000 runs. The value of each run is in `circuit_mc.csv`. The
[random functions](REFERENCE_MANUAL.md#random-functions) are those of ngspice.

![Histogram of the cutoff frequency in 2000 runs, which follows the normal curve of the linear estimate around 1591.55 Hz.](figures/monte-carlo.svg)

`.WCASE` gives the limits of a result instead of its spread, and `.OPTIMIZE`
looks for the value of a part. Both take the name of a `.PARAM` or of a device's
parameter, such as `R1.resistance`:

```spice
* Limits of a 5 V to 3.3 V divider, and the resistor that sets it
.param r1=5.1k r2=10k
V1 in 0 5
R1 in out {r1}
R2 out 0 {r2}
.wcase dc v(out) max VAR=r1:5%,r2:5%
.optimize bobyqa OBJECTIVE=v(out) TARGET=3.3 PARAM=r1:5.1k:4k:6k
.end
```

```text
=== Worst-Case Analysis ===
Cases: 9, failed: 0, worst: the maximum
Case	v(out)	r1	r2
Nominal	3.31126	5100	10000
Worst	3.42131	4845	10500
Best	3.19758	5355	9500

=== Optimization ===
Set to 3.3: v(out), evaluations: 9, converged
Quantity	Value	Lower bound	Upper bound
v(out)	3.3
r1	5151.52	4000	6000
```

In place of `v(out)` either takes a `.MEASURE`, such as a cutoff frequency or a
delay ([names and algorithms](REFERENCE_MANUAL.md#worst-case-and-optimization)).

`.DISTO` gives the distortion of small signals over frequency, without a
transient. A source is its input with `DISTOF1`, and with `DISTOF2` for a second
tone; `.PRINT DISTO` names the outputs:

```spice
V1 in 0 DC 0.7 DISTOF1 1m
.DISTO DEC 10 1k 100meg
.PRINT DISTO v(out)
```

It prints the second and the third harmonic with their ratios to the signal in %,
and writes them for every node to `<base>_disto.csv`. The
[Reference Manual](REFERENCE_MANUAL.md#small-signal-distortion) has the form for
two tones and the limits.

`.MEASURE TRAN <name> <measure>` (or `.MEAS`) measures the waveforms of the
transient and prints `<name> = <value>` under
`=== Measurements for Transient Analysis ===`; `.MEASURE DC` (once for each value
of the outer source of a nested sweep, under `<source> = <value>:`) and
`.MEASURE AC` do the same over the swept source and over frequency:

```spice
.MEASURE TRAN tdelay TRIG v(in) VAL=0.5 RISE=1 TARG v(out) VAL=0.5 RISE=1
.MEASURE TRAN vmax   MAX v(out) FROM=1m TO=3m
.MEASURE TRAN vat    FIND v(out) AT=1m
.MEASURE TRAN t90    WHEN v(out)=0.9
.MEASURE TRAN tcross WHEN v(out)=par('v(in)-0.25')
.MEASURE DC   vth    WHEN v(out)=2.5
.MEASURE AC   f3db   WHEN vdb(out)=-3
.MEASURE TRAN slew   PARAM='vmax/tdelay'
```

The figure shows where five measures read an RC circuit driven by a pulse
from 1 to 5 ms, with the values that the program printed:

![The input pulse and the capacitor voltage with five marks: the delay between the 0.5 V crossings, 0.6932 ms; the time of 0.9 V, 3.3026 ms; the value at 6 ms, 0.3611 V; the maximum, 0.9817 V; and the average from 0 to 10 ms, 0.3993 V.](figures/measure-anatomy.svg)

The measures are `TRIG`/`TARG`, `FIND ... AT`, `FIND ... WHEN`, `WHEN`,
`MAX`, `MIN`, `MAX_AT`, `MIN_AT`, `PP`, `AVG`, `RMS`, `INTEG` and `PARAM`, an expression of
other measures, also of other analyses, and of parameters; the
[Reference Manual](REFERENCE_MANUAL.md#directives) has their arguments. The
values come from the points of the run, so they are as fine as its
`tstep`, the step of its sweep or its points per decade. A value may be a parameter or an expression of parameters
(`VAL={half}`, `AT='tmid'`), `WHEN v(a)=v(b)` is where two signals cross,
and `WHEN v(out)=par('v(in)-0.25')` finds where the input exceeds the
output by 0.25 V. Such an [expression of signals](REFERENCE_MANUAL.md#expressions-of-signals)
can stand wherever a measure takes a signal, for example for the average power in a
transistor, `AVG par('v(d,s)*id(M1)')`. DC and transient measurements evaluate it
at the saved points. AC measurements linearize it at the operating point. The `meas` command in a
`.control` block accepts the same syntax. A measure that cannot be evaluated is printed as
`<name> failed: <reason>` and the exit code stays 0. A `.MEASURE` line of
another analysis or form, or of an analysis the netlist does not run, is
named in a warning.
`.NOISE V(<out>[,<ref>]) <source> <DEC|OCT|LIN> <points> <fstart> <fstop>`
prints, under `=== Noise Analysis ===`, the output noise and the
input-referred noise at each frequency in V/sqrt(Hz) (A/sqrt(Hz) for a
current source), then `onoise_total` and `inoise_total`, the noise over
the whole sweep, as ngspice names them.

### Operating point

The result is printed: one `V(<node>)` line per node and one `I(<source>)`
line per voltage source (and per `E`, `H` and voltage-form `B` source).

### DC sweep

The program prints a summary (source, range, number of points solved).
With `.PRINT DC v(<node>) i(<element>) ...` it also prints a table: a
column of the swept source (two for a nested sweep) and one column per
signal, one row per point. Every value is written to a raw file when you
add `--raw-out`:

```sh
build/kirimaspice examples/diode_iv.sp --raw-out diode_iv.raw
```

### Transient

Without `.PRINT TRAN` the program prints no table; with `.PRINT TRAN
v(<node>) i(<source>) ...` it prints a `Time (s)` column and one column per
signal, one row per time point. Raw files record the signal traces. WAV resamples node voltages
at the audio sample rate. The program steps by `tstep`, or by `tmax` when that is shorter
(with `.OPTIONS ADAPTIVE_STEP=1`, by steps chosen from the truncation error, up to `tmax`),
and puts a point on each corner of the sources (the breakpoints of
`PULSE`, `PWL`, `SIN` and `EXP`). As in SPICE,
the simulation runs from 0 and the results are kept from `tstart` on, with
a point on `tstart`. With `UIC`,
the transient starts from the values in `.IC` (as in `.IC V(out)=1`) and
the `IC=` of capacitors (a voltage) and inductors (a current) instead of
from an operating point. Without `UIC`, the operating point that starts the
transient holds the `.IC` nodes at their values, and the transient then
releases them, as in ngspice.

For the RC example above, `V(out)` is 0.632105 V at 1 ms. An ideal instantaneous step gives
1 − e⁻¹ ≈ 0.632121 V.

![The voltage across the capacitor rises from 0 V toward 1 V. The points of the program lie on the curve 1 − exp(−t/RC) and pass 0.632105 V at 1 ms.](figures/rc-step-response.svg)

[How small must `tstep` be?](FAQ.md#how-small-must-tstep-be) shows how the
error at 1 ms falls with the step.

### AC

The AC result is always written to a CSV file (see
[Save the results](#save-the-results)). It is printed only for the signals
of `.PRINT AC`: `v(<node>)` and `i(<source>)` give a real and an imaginary
column, and `vdb`, `vm`, `vp` (radians), `vr` and `vi` (and the same with
`i`) give one part. Only the sources written with
`AC [<mag> [<phase>]]` are inputs of the AC analysis; `AC` without a
magnitude means 1. A supply with only a DC value still sets the bias point at which
the solver linearizes nonlinear devices. Its small-signal excitation is zero.

For an RC low-pass filter (1 kΩ, 1 µF) driven with `AC 1`, the program gave
−16.072 dB and −80.96° at 1 kHz. The [worked example](../examples/README.md#rc-low-pass-filter)
shows where this point falls on the gain and phase curves.

## Save the results

For archiving long traces and reading selected samples, see [optional HDF5 output](notes/hdf5-output.md).
Use binary raw for live display and periodic steady-state analysis.

To try a 2 kΩ resistor and record its current without editing the netlist, run

```sh
build/kirimaspice --set R1=2k --probe 'i(R1)' --raw-binary-out step.raw --result step.json examples/rc_step.sp
```

Read the waveforms from `step.raw` and the [run summary](RUN_RESULT.md) from `step.json`.
Both `--set` and `--probe` can be repeated. To inspect the circuit without solving it,
use `build/kirimaspice inspect --format=json examples/rc_step.sp`.

| Option | File |
| --- | --- |
| `--hdf5-out <file>` | New HDF5 archive for operating points, DC sweeps, transients and noise. Requires `-DKIRIMASPICE_WITH_HDF5=ON`. |
| `--raw-out <file>` | SPICE3 raw, ASCII |
| `--raw-binary-out <file>` | SPICE3 raw, binary |
| `-o <path>` | Set the base name of CSV and Touchstone files. The last extension is removed. No waveform is written to the path itself. |
| `--wav-out <file>` | WAV audio |
| `--result <file>` | One JSON summary for the run |
| AC, distortion and Monte Carlo analyses | A separate CSV for each (automatic) |
| S-parameter analysis (`.SP`) | A Touchstone file for the port count (automatic) |
| the command `wrdata <file> <signals>` of a `.control` block | a text table of the signals and expressions that it names ([form](REFERENCE_MANUAL.md#table-files-wrdata)) |
| the command `write <file> <signals>` of a `.control` block | SPICE3 raw, binary or ASCII, of the signals and expressions that it names, or of all ([form](REFERENCE_MANUAL.md#raw-files-of-a-control-block-write)) |

Use separate paths for inputs and outputs. For example, `-o lowpass` on an AC run reserves `lowpass_ac.csv`,
so name the raw file `lowpass.raw`. Batch runs reject a collision with exit code 2.
The check includes files read by `.INCLUDE` and `.LIB`, hard links and names generated for `.STEP` and `.TEMP`.

Not every run writes every file:

| Run | Raw files | WAV | CSV |
| --- | --- | --- | --- |
| operating point | yes | — | — |
| DC sweep | yes | — | — |
| transient | yes | yes | — |
| periodic steady state | one period | — | — |
| AC | complex voltages and currents | — | yes |
| distortion | — | — | yes |
| Monte Carlo (`.MC`) | — | — | yes |
| noise | two plots, densities and integrated noise | — | — |
| transfer function, sensitivity | — | — | — |

A netlist without an analysis line runs the operating point, as if it had
`.OP`. The results of `.TF` and `.SENS` are only printed.

With several temperatures on `.TEMP`, the raw files contain the plots for all temperatures in turn.
WAV and AC CSV names include the temperature before the extension, as in `out_27C.wav`,
`out_100C.wav` and `out_ac_27C.csv`. With `.STEP PARAM` they include the parameter name and value, as in
`out_rv_1000.wav` and `out_ac_rv_1000.csv`.

`.SAVE v(<node>) i(<element>) ...` keeps only those signals in the raw files. `.SAVE all` keeps every one. Both noise plots are independent of `.SAVE`. The WAV file and the AC CSV hold
every node either way.

The files hold the currents of the voltage sources, and of the other elements those that
the netlist names. `i(R1)`, `id(M1)`, `ib(X1.Q2)` and the like can stand on `.PRINT`,
`.SAVE`, `.MEASURE` and every other line with outputs, and
`.PROBE ALLI` adds the currents of all elements
([Output signals](REFERENCE_MANUAL.md#output-signals)).

- The raw file collects the plots in execution order.
- The AC CSV is named by taking the `-o` path, or the netlist path if there
  is no `-o`, removing the extension of its last component, and adding
  `_ac.csv`.
  `circuit.cir` gives `circuit_ac.csv` next to it. The Touchstone file of
  `.SP` is named in the same way, with `.s2p` for two ports, and so is the CSV
  of `.MC`, with `_mc.csv`, and of `.DISTO`, with `_disto.csv`.
- The WAV file has one channel per node. A node voltage of ±1 V is full
  scale, and voltages outside that range are clipped. `--wav-sample-rate`
  (default 44100) and `--wav-bits` (8, 16, 24 or 32; default 16) set the
  format.

The layouts of these files are in the
[Reference Manual](REFERENCE_MANUAL.md#output-formats).

### Read waveforms during a run

On Linux and macOS a host can send JSON requests through [`--control=stdio`](RUN_CONTROL.md)
and read accepted points from `--raw-binary-out`. The first transient pauses at time zero
unless the host has already sent `run` or `step`. Closing stdin ends the run and keeps those points.

Since v0.0.5 a host can pause and change settings. In v0.0.6 a host can also
enable [`retryStep/1`](RUN_CONTROL.md#retrying-a-transient-step-that-did-not-converge) to retry a failed transient step after changing Newton settings.

## Use the Python tools

Three Python 3 scripts in `tools/` run the program for you. They need only
the standard library; pandas, matplotlib and numpy add features when they
are installed. Each looks for the program at `build/kirimaspice` and takes
`--binary <path>` for another place. CTest runs a test of each
(`python_tools_*`).

| Script | For | Reads | Optional |
| --- | --- | --- | --- |
| `kirimaspice_pyapi.py` | running a netlist from Python | a plot of the ASCII raw file | pandas (`to_dataframe`, `--csv`) |
| `kirimaspice_repl.py` | an interactive shell | the raw file of each `run` | matplotlib (`plot`), numpy (`expr`) |
| `ngspice_shim.py` | tools that call `ngspice -b` | — (writes the raw file) | — |

### Run a netlist from Python

`tools/kirimaspice_pyapi.py` runs a netlist with `--raw-out`, writes the
ASCII raw file to a temporary directory and reads it:

```python
from pathlib import Path
from tools.kirimaspice_pyapi import KirimaspiceSession

session = KirimaspiceSession()   # build/kirimaspice, or KirimaspiceSession(Path(...))
result = session.run_file(Path("examples/rc_step.sp"))
time, vout = result.series("time"), result.series("v(out)")
print(vout[time.index(1e-3)])    # 0.6321053249481
```

- Run it from the top of the source tree, or put the tree on `PYTHONPATH`.
- Signal names are in lower case: `time`, `v(out)`, `i(v1)`.
- `run_file(path)` runs the netlist file where it is, so the relative
  paths of its `.INCLUDE` and `.LIB` lines hold, and an AC analysis
  leaves its CSV beside the netlist as when the program runs alone.
- `run_netlist(text)` runs a netlist given as text, from a temporary
  directory, where relative `.INCLUDE` and `.LIB` paths find nothing.
  With `run_netlist(text, base_dir=directory)` the text is written to a
  file in that directory for the run, so such paths start there; the
  file, and the CSV an AC analysis writes beside it, are removed after
  the run.
- Both raise an exception when the program fails. The program's
  own output is not captured: its results go to standard output and its
  log lines to standard error, as when it runs alone.
- By default you get the first plot. With `.op` followed by `.ac`, use
  `session.run_file(path, plot=1)` to read the AC sweep. The same index works
  with `run_netlist` and the command-line option `--plot 1`. Indices start at zero.
- For AC, `result.series("v(out)")` gives complex voltages and `result.series("frequency")`
  gives frequencies with zero imaginary part. To read all the plots of an existing
  ASCII file, iterate over `iter_ascii_raw(Path("waves.raw"))` from the same module.
  Each result has a `plotname` and an `is_complex` flag. The REPL reads the first real plot.
- `result.to_dataframe()` needs pandas.

From the command line, `python3 tools/kirimaspice_pyapi.py <netlist>`
prints the names of the signals and the first samples of the first signal,
and `--csv <file>` (with pandas) writes all of them to a CSV file. The
netlist is run where it is (`run_file`).

### Work interactively

`python3 tools/kirimaspice_repl.py [<netlist>]` starts a small shell:

| Command | Does |
| --- | --- |
| `load <file>` | choose the netlist |
| `run [<options>]` | run the program, adding the options |
| `list` | list the signals of the last run |
| `plot [--x <name>] <signal>...` | plot with matplotlib; without it, print the first ten points |
| `expr <name> = <expression>` | define a waveform from others with numpy |
| `let <name> <value>`, `vars` | set and list variables; `{name}` in the options of a later `run` is replaced by the value |
| `shell <command>`, `open` | run a shell command; edit the netlist in `$EDITOR` |
| `recent` | show the current netlist and raw paths |
| `help` or `?` | list the commands |
| `quit` or `exit` | leave the shell |

The shell writes the results to `bench_out/repl/session.raw` under the
current directory and keeps its command history in `~/.kirimaspice_history`.

### Stand in for ngspice

`tools/ngspice_shim.py` accepts the options `-b`, `-r <raw>` and
`-o <log>` of the ngspice command line and runs each netlist with
`--raw-out`:

```sh
python3 tools/ngspice_shim.py -b -r out.raw circuit.cir
```

- Without `-r`, the raw file takes the netlist's name with `.raw`. With
  `-r` and several netlists, each gets `<raw stem>_<netlist stem>.raw`.
- `-o` collects the program's output in a log file; other options are
  ignored with a message.
- `KIRIMASPICE_BIN` names the program, as `--binary` does.
- The netlists are read by kirimaspice, with its limits: for example,
  the `plot` command of a `.control` block is skipped.
- The script's help says it is meant for KiCad and Qucs-S. Use with them
  is not confirmed.

## Reuse parts of a netlist

### Parameters

```spice
.PARAM RLOAD=2k VIN=4
.FUNC HALF(x) {x/2}
.PARAM VH={HALF(VIN)}
V1 in 0 DC {VH}
R1 in out 1k
R2 out 0 {RLOAD}
```

- A value in braces is an expression. It can use parameters, `pi`, `e`
  and the usual mathematical functions. A `.PARAM` value is an expression
  without braces too (`.param r = 2*1000`). On an element line the name of a
  parameter alone needs no braces either: `R2 out 0 RLOAD`.
- The lines of the analyses and `.OPTIONS` take such values too:
  `.tran {tau/100} {5*tau}` follows the time constant when a value changes.
- The global `.PARAM` lines are read before the other lines, so an
  element may use a parameter defined after it. If a parameter is defined
  twice, the last value is used.
- A function defined with `.FUNC` can be called in any value in braces,
  as in `.PARAM VH={HALF(VIN)}` above or in `R1 in out {HALF(2k)}`, and in
  the expression of a `B` source, wherever its `.FUNC` line is.

### Subcircuits

```spice
.SUBCKT DIV a b RTOP=1k
R1 a b {RTOP}
R2 b 0 1k
.ENDS DIV
X1 in xout DIV RTOP=3k
X2 in yout DIV
```

The first node on each `X` line connects to pin `a` and the second to `b`.
With `V(in) = 2 V` and both outputs unloaded, each instance divides the
input by its own resistor ratio. `R2` is 1 kΩ from `b` to ground in both.

| Instance | Pin `a` | Pin `b` | `R1` between `a` and `b` | Output voltage at `b` |
| --- | --- | --- | --- | --- |
| `X1` | `in` | `xout` | 3 kΩ (from `RTOP=3k`) | 2 V × 1/(3 + 1) = 0.5 V |
| `X2` | `in` | `yout` | 1 kΩ (default) | 2 V × 1/(1 + 1) = 1 V |

The [runnable example](../examples/params_subckt.sp) includes `X1`.

- Default parameter values follow the pins as `NAME=value`; an instance
  overrides them the same way. The keyword `PARAMS:` before them is
  optional, as in ngspice.
- A subcircuit body sees the global `.PARAM` values; the defaults of the
  `.SUBCKT` line and the values on the `X` line come before them. A
  `.PARAM` written inside a `.SUBCKT` is local to the subcircuit and is
  evaluated for each instance. It replaces a default of its name, and the
  `X` line's value replaces both.
- A name on the `X` line that the subcircuit neither declares nor reads is
  named in a warning.
- A default may be an expression of the other parameters, as in
  `.SUBCKT DIV in out RTOP=1k RBOT={2*RTOP}`, and so may the values on a
  `.MODEL` card in the body (`IS={AREA*1e-14}`). Each instance evaluates
  them with its own values.
- Elements inside a subcircuit are read as at the top level, with their
  waveforms and models.
- `.GLOBAL <node> ...` makes a node visible inside every subcircuit.

### Include files and libraries

- `.INCLUDE <file>` reads another file in place. A relative path is taken
  from the directory of the file that holds the `.INCLUDE`.
- `.LIB <file> <section>` reads the part of `<file>` between
  `.LIB <section>` and `.ENDL`. It may hold `.INCLUDE` and `.LIB` lines of its own.
- A condition in `.IF` or `.ELSEIF` can use a global `.PARAM` defined anywhere
  in the netlist. Global definitions are read before branch selection, even
  inside a branch. An undefined name in a condition that is evaluated stops
  the run with a parse error.
- In a `.SUBCKT`, each instance decides its `.IF` blocks with its own parameters.
- For the libraries of open process design kits, see
  [Porting](PORTING.md#model-libraries-of-open-process-design-kits).

## Help the operating point converge

When Newton's method alone does not reach the operating point, the
program tries Gmin stepping, source stepping, Gmin stepping by decades from
10 mS and then a pseudo-transient by itself, and says so in a warning;
`.OPTIONS OP_FALLBACK=0` turns that off. The points of a `.DC` sweep after
the first start from the point before them. The following
`.OPTIONS` choose a method instead. Each takes
`<name>=<value>`; a value is a number, with a scale factor if you like.

![Newton's method comes first. If it fails, Gmin stepping, source stepping, Gmin stepping by decades and a pseudo-transient follow; the first that converges gives the operating point, and if none does the program exits with code 1.](figures/op-fallback.svg)

| Option | Effect |
| --- | --- |
| `GMIN_STEPPING=1` | start with a large conductance to ground and reduce it |
| `SOURCE_STEPPING=1` | ramp the sources up from a fraction of their value |
| `DYN_GMIN=1` | adjust the conductance to ground while iterating |
| `CONTINUATION=1` | homotopy continuation |
| `PSEUDO_TRANSIENT=1` | go straight to the pseudo-transient: small capacitors to ground, followed in time until the circuit is at rest |
| `ITL1=<n>` | the iteration limit (default 100) |

`.NODESET V(<node>)=<value>` gives a starting guess. The tolerances, the
integration method and the other options are listed in the
[Reference Manual](REFERENCE_MANUAL.md#options).

## Interpret exit codes and messages

| Exit code | Meaning |
| --- | --- |
| 0 | analyses completed, a controlled run stopped cleanly, `inspect` succeeded, or the program printed help or its version |
| 1 | an analysis failed, including the default operating point or a `.FOUR` signal after a transient |
| 2 | the command line or the netlist is wrong: no netlist was given, a second netlist, an unknown option or an option without its value, a rejected option value (for example a non-numeric `--wav-sample-rate`), a file that could not be read, a netlist that could not be parsed, a netlist with `A` bridge elements (they need a host), or an output file that could not be written |
| 3 | an internal error of the program |
| other | the program was stopped by a signal |

A parse error names the line, as your editor shows it: `Parse error at line 3: ...`, also in
a subcircuit body. A line of a file that `.INCLUDE` or `.LIB` brings has the
name of the file: `Parse error at line 2 of models/diodes.lib: ...`. Warnings name lines in the
same way.

Warnings start with `kirimaspice: warning:`. Read them: several mistakes (an unknown
`.OPTIONS` name, a value with a suffix where none is allowed, a card
parameter that the device does not use) produce only a warning and the
run continues without that setting or element.

## Troubleshoot

Look for the message first. The sections after the table explain the ones
that need more than a line, and the
[FAQ](FAQ.md#short-answers) answers questions that have no message.

| Message | Meaning | What to do |
| --- | --- | --- |
| `Cannot open file: ...` | The path of the netlist, or of an included file, is wrong | Check it from the directory you run in; `.INCLUDE` starts from the file that holds it |
| `unknown option --...` | The command line has an option the program does not know | `build/kirimaspice --help` lists them |
| `Invalid number format: '1.2k3'` | Something other than a scale factor and a unit follows the number | Write `1.23k`, or [`1k23`](REFERENCE_MANUAL.md#numbers) |
| `insufficient data` from `.FOUR` | Less than one period of saved samples | Save at least one period with `.TRAN`. The transient outputs are available even when `.FOUR` returns exit code 1 |
| `Unknown element letter 'W'` | There is no such element | [Element letters side by side](PORTING.md#side-by-side) |
| `Unknown .MODEL device type: ...` | The card's type is not one of those listed in the message | [Models](REFERENCE_MANUAL.md#models) |
| `LEVEL=... is not implemented` | No MOSFET model has that level | The message lists the levels |
| `Undefined ... model` | No `.MODEL` has that name | [Below](#undefined-diode-model-undefined-bjt-model-or-undefined-mosfet-model) |
| `... is not used` (warning) | A card or line gives a parameter the model does not read | Decide whether it matters for your result |
| `unknown directive ... is ignored` (warning) | The program has no such directive | [Directives](REFERENCE_MANUAL.md#directives) |
| `.OPTIONS ... is not supported and is ignored` (warning) | A flag of another simulator that would change the computation | [Flags of other simulators](REFERENCE_MANUAL.md#flags-of-other-simulators) |
| `Unknown .OPTION parameter` (warning) | A misspelled or unsupported option; the run goes on without it | [Options](REFERENCE_MANUAL.md#options) |
| `no DC path to ground from ...` | Capacitors open, nothing connects the nodes to ground | [Below](#no-dc-path-to-ground-from-nodes-1-tohm-to-ground-added) |
| `singular matrix: check ...` | The circuit equations have no unique solution | [Below](#singular-matrix-check-vnode-or-check-isource) |
| `Newton iteration limit (ITL4=...) reached` | A step of the transient did not converge | [FAQ](FAQ.md#what-can-i-do-when-a-transient-stops-with-newton-iteration-limit) |
| `trying Gmin stepping` (warning) | Newton's method alone failed; the program goes on by itself | Nothing, when the run ends with exit code 0 |
| `unsupported device in pole-zero analysis` | `.PZ` cannot linearize that device | [What each device model includes](REFERENCE_MANUAL.md#what-each-device-model-includes) |
| `requires a mixed-signal session` | The netlist has an `A` element | [Mixed-signal simulation](MIXED_SIGNAL.md) |

### `Undefined diode model`, `Undefined BJT model` or `Undefined MOSFET model`

No `.MODEL` in the netlist has that name. Check the spelling (case does not
matter), and check that the file holding the model is read with
`.INCLUDE` or `.LIB`.
`Undefined JFET model` and `Undefined MESFET model` mean the same for
`J` and `Z` lines.

### `PULSE takes 2 to 7 arguments`

Give both levels, for example `PULSE(0 1)`. Up to five timing arguments
can follow them in order. Check the accepted ranges for other waveforms
in the [Reference Manual](REFERENCE_MANUAL.md#sources).

### `singular matrix: check V(<node>)` or `check I(<source>)`

The message names the unknown where factorization failed. For `V(<node>)`, first check
whether only the output of a `G`, `F` or current-form `B` source and capacitors reach the node.
For `I(<source>)`, look for a
loop of ideal voltage sources, including `E`, `H` and voltage-form `B` sources.
A controlled source can also cancel a conductance. See the [worked example](FAQ.md#singular-example)
before adding a resistor.

`.AC` of a circuit with linear elements only goes on after this message,
with a warning: the small signal of a linear circuit is the same at any
bias. A filter with a node between two capacitors needs no resistor there.

### `no DC path to ground from <nodes>: 1 Tohm to ground added`

With capacitors open, no element connects the named nodes to ground: a node between two
capacitors, the gate of a MOSFET behind a capacitor, or the isolated side of a transformer.
The analysis goes on, and the first of the nodes has 0 V at DC.

- **Check the name first.** A misspelled node in the netlist looks the same.
- **For another voltage,** write `.IC V(<node>)=<value>` for a transient, or a resistor from
  the node to where its voltage comes from.
- In AC and in a transient capacitors hold the nodes, and the 1 TΩ does not discharge them.

`<current> A flows into <nodes>, from where no DC path leads to ground` is an error: a current
source charges a capacitor, so that there is no operating point. Start the transient with
`UIC`, or give the voltage with `.IC`. [Rules](spec/FLOATING_NODES.md)

### `the fixed step of <time> is too long for V(<node>)`

The named node swings up and down in fewer than five time steps each, at least six times in a row.
Its period and its edges are then a matter of the steps, not of the circuit: an oscillator may run
several times too slow or too fast. The results are written as before, and the exit code is 0.

- **Give a shorter `TSTEP`**, or a `TMAX` to keep the points apart as they are. Ten steps for each
  swing leave an error of about 1 % in the period of an LC oscillation.
- **Or let the program choose the steps** with `.OPTIONS ADAPTIVE_STEP=1`.
- If the node alternates at every point however short the step is, it is ringing of the trapezoidal
  rule behind a jump. [Compare `METHOD=tr_bdf2`](TRANSIENT_ANALYSIS.md#choose-a-method-from-the-waveform).

A source that is faster than the steps gives no warning, as its corners have points of their own.
No warning is no proof that the step is short enough: halve it and compare.
[Rules](spec/FIXED_STEPS.md#2-the-warning)

### A `B` source gives `cannot compile the expression`

The expression uses something ExprTk does not know, such as a name that
is neither a parameter nor a function. Scale factors are not a cause:
`V={V(a)*1m}` is read as in ngspice. `I(<name>)` reads the current of any
element with terminals; for a `K` line, or a name that no element has, the
error says so.

### A value is far too small

`M` is milli in either case, as in SPICE: `1M` is 10⁻³. Write `MEG` for
mega. `A` is atto, so write a current of one ampere as `1`, not `1A`.

### Results differ from another simulator

Check the differences listed in [KNOWN_ISSUES.md](../KNOWN_ISSUES.md)
first, in particular the device parameters the parser does not read, and
[NETLIST_CONVENTIONS.md](spec/NETLIST_CONVENTIONS.md) for the points where
kirimaspice follows ngspice. Then compare with an analytic solution where
one exists.

## Report a problem

Open an issue on GitHub with the netlist (as small as you can make it),
the command line, the version line the program logged, the commit you
built, your operating system, compiler and SuiteSparse version, and what
you expected and why. [CONTRIBUTING.md](../CONTRIBUTING.md) says what is
accepted; report a vulnerability as [SECURITY.md](../SECURITY.md) says.

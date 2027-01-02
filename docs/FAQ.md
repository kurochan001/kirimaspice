# FAQ

[Project README](../README.md) · This English text is the main version; the Japanese version follows it, and where they differ, this text holds. · [日本語](FAQ.ja.md)

For a first run, try the [RC circuit](#rc-start) and check the result by hand.
For a missing signal or an error message, start with the [short answers](#short-answers).
Run commands that use `examples/` or `tools/` from the repository root.

<details>
<summary>When the examples were checked</summary>

**Reviewed 2026-12-06** at `60c52d5`, and extended on 2026-12-20: the
netlists, scripts and messages of the answers added then were run with
v0.0.1 (`d7389e3`) on Ubuntu 24.04 (x86-64, GCC 13.3.0). The device
integration paths were checked in the code at `bbf12e0`. On 2026-12-26 the
answers on `.control` blocks, sweeps, waveform files and speed were brought up to date,
and the tables of time steps and methods were run again with v0.0.3. The answer on
spectra was added on 2026-12-27 and run at `5f79260`.
The RC walkthrough and the new output examples were checked on 2026-12-31 at `957ba07a` (v0.0.6).
On 2027-01-01 we checked the RC, current direction and singular matrix examples at `7c84adfe` (macOS arm64, GCC 16.2.0).

</details>

These answers describe what
kirimaspice does today; the [User Manual](USER_MANUAL.md) and the
[Reference Manual](REFERENCE_MANUAL.md) give the details,
[KNOWN_ISSUES](../KNOWN_ISSUES.md) the known problems, and the
[Glossary](GLOSSARY.md) the terms.

- [Short answers](#short-answers)
- [Build and install](#build-and-install)
- [One RC circuit, two analyses](#rc-example)
- [Start and inspect a run](#start-and-inspect-a-run)
- [Files and automation](#files-automation)
- [Netlists and compatibility](#netlists-and-compatibility)
- [Results and accuracy](#results-and-accuracy)
- [Co-simulation with a digital simulator](#co-simulation-with-a-digital-simulator)
- [Platforms and performance](#platforms-and-performance)
- [Development and contributions](#development-and-contributions)

## Short answers

Find the line that describes what you see; the last column gives the
whole answer.

| What you see or want | In short | More |
| --- | --- | --- |
| A first result to check by hand | A 1 kΩ, 1 µF circuit reaches 0.5 V in about 0.693 ms | [Answer](#rc-start) |
| Change one resistor and record its current | `--set R1=2k --probe 'i(R1)'` | [Answer](#rc-probe) |
| Exit code 0 but a missing measurement | Check `measures` in the result JSON for `null` | [Answer](#rc-measure) |
| Read complex AC data in Python | Choose the AC plot and use magnitude and phase | [Answer](#rc-ac) |
| `-o waves.ssf` produces no waveform | Use `--raw-binary-out waves.raw` in v0.0.6 | [Answer](#file-choice) |
| Find a line before running the circuit | `inspect --format=json` | [Answer](#inspect-json) |
| Use a Verilog-A model | Compile externally and load a trusted OSDI library | [Answer](#verilog-a) |
| One period after the startup transient | Use `.PSS` alone for supported driven circuits | [Answer](#pss-choice) |
| Two plots from one `.NOISE` | Read the density and the total over the band separately | [Answer](#noise-plots) |
| The first element is missing from the circuit | The first line is always the title | [Answer](#why-is-my-first-element-missing) |
| `1M` gives a very small value | `M` is milli, `MEG` is mega | [Answer](#why-is-1m-one-milliohm) |
| How do I add an end comment? | Write `; load`, `$ load` or `//load` after a space | [Answer](#how-do-i-write-a-comment-at-the-end-of-a-line) |
| `no DC path to ground from x` | Check the name of `x`. If only capacitors reach it, it has 0 V at DC | [Answer](USER_MANUAL.md#no-dc-path-to-ground-from-nodes-1-tohm-to-ground-added) |
| `the fixed step of 1 us is too long` | `V(x)` swings faster than the steps follow: shorten `TSTEP` or use `ADAPTIVE_STEP=1` | [Answer](USER_MANUAL.md#the-fixed-step-of-time-is-too-long-for-vnode) |
| `singular matrix: check V(x)` | Check the controlled sources at `x` | [Answer](#what-can-i-do-when-the-operating-point-does-not-converge) |
| `no capacitance holds V(x)` | A transient stopped at a node without capacitance; add a load or `.OPTIONS CSHUNT` | [Answer](#what-can-i-do-when-a-transient-stops-with-newton-iteration-limit) |
| `Undefined SCR model` on an `S` line | A switch has four nodes before its model; three nodes make an SCR | [Answer](#how-do-i-write-a-switch) |
| `Undefined MOSFET model: NCH` | The `.MODEL` card is missing | [Answer](#why-does-undefined-bjt-model-or-mosfet-diode-jfet-mesfet-appear) |
| `requires a mixed-signal session` | The netlist has `A` elements, which need a host | [Answer](#why-does-the-program-stop-with-requires-a-mixed-signal-session) |
| −inf dB everywhere in an AC result | Check that the driving source has a nonzero `AC` input | [Answer](#why-does-my-supply-not-appear-in-the-ac-result) |
| A supply current is negative | Current leaves the voltage source’s `+` terminal. Check voltage polarity for power flow. | [Answer](#why-is-the-current-of-my-supply-negative) |
| A sweep or a transient prints nothing | Add `.PRINT`, or write a raw file | [Answer](#why-is-my-dc-sweep-not-printed) |
| A waveform to look at | Python tools, ngspice, a CSV file or a text table | [Answer](#how-do-i-look-at-a-waveform) |
| The harmonics or the spectrum of a waveform | `.FOUR`, or `linearize` and `fft` in a `.control` block | [Answer](#how-do-i-get-the-spectrum-of-a-waveform) |
| Several values of a resistor | `.STEP PARAM`, or a loop in a `.control` block | [Answer](#how-do-i-sweep-a-component-value-or-the-temperature) |
| An analysis for a question, such as a delay or the noise | A table of questions with an example for each | [User Manual](USER_MANUAL.md#choose-the-analyses) |
| A model for a transistor | `LEVEL=1` to learn, `LEVEL=54` for short channels and BSIM4 cards | [Device models](DEVICE_MODELS.md#choose-a-model) |
| A short BSIM4 transistor carries no current | `LPE0` is not 0 by default and raises the threshold | [Device models](DEVICE_MODELS.md#when-a-model-surprises-you) |
| Random variation of the parts | `.MC` with `gauss` or `unif` | [Answer](#how-do-i-run-a-monte-carlo-analysis) |
| The limits of a result, or the value of a part that gives a result | `.WCASE`, `.OPTIMIZE` | [Answer](#how-do-i-find-the-part-value-that-gives-a-wanted-result) |
| A result that differs from ngspice | Check the step, the models and the constants | [Answer](#why-does-a-result-differ-from-ngspice) |

## Build and install

### Is there a program to download?

No. The releases hold source only, so you build it, on Linux or macOS
([README](../README.md#building)). `cmake --install build --prefix <dir>`
copies the program to `<dir>/bin/`, and `--component transient-api` the
shared library `kirimaspice_c` with its header.

### Can I build the program without the tests?

Yes:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTS=OFF
cmake --build build --target kirimaspice
```

| What is built | Build steps | Time | Size of `build/` |
| --- | ---: | ---: | ---: |
| The program | 224 | about 5 min | 1.4 GB |
| The program, the libraries and all tests | 707 | about 14 min | 4.0 GB |

Measured with v0.0.1 on a virtual machine with two CPU cores (2.3 GHz,
Ubuntu 24.04, GCC 13.3.0, 2026-12-20), after a configure step of about a
minute. The 1,826 tests then ran in 22 s. v0.0.3 has 2,424 tests: GitHub's runners need 11 to 20 minutes to configure,
build everything and run them ([CI of v0.0.3](https://github.com/kurochan001/kirimaspice/actions/runs/51963581216) and four runs around it). Without the
tests nothing checks your build: run at least the
[examples](../examples/README.md).

### CMake says `SuiteSparse (KLU) was not found`. What is missing?

The development files of SuiteSparse. On Ubuntu and Debian, install
`libsuitesparse-dev`. For another installation, give its prefix with
`-DCMAKE_PREFIX_PATH=<prefix>`. KLU 2.3.2 is the oldest version accepted;
an older one is named in an error of its own.

### Can I build without a network connection?

After the first configure, yes. That one downloads the dependencies to
`build/_deps/`. To configure another directory from the same files, keep a
copy of `_deps` and pass
`-DFETCHCONTENT_FULLY_DISCONNECTED=ON -DFETCHCONTENT_BASE_DIR=<copy of _deps>`
(checked with the configure step; SuiteSparse comes from the system).

<a id="rc-example"></a>

## One RC circuit, two analyses

<a id="rc-start"></a>

### How can I check the first run with a calculator?

Save this as `check.cir` in an empty working directory. The commands assume `kirimaspice` is on your path.
The same source supplies a 0 to 1 V step for the transient and a unit [AC input](GLOSSARY.md#ac-input) for the frequency sweep.

```spice
RC step and frequency response
V1 in 0 DC 0 AC 1 PULSE(0 1 0 1n 1n 10m 20m)
R1 in out 1k
C1 out 0 1u
.save v(out)
.tran 10u 5m
.measure tran half WHEN v(out)=0.5 RISE=1
.ac dec 10 10 100k
.end
```

```sh
kirimaspice -o check --raw-out check.raw --result check.json check.cir
```

The [time constant](GLOSSARY.md#time-constant) is 1 kΩ × 1 µF = 1 ms. For an ideal step,
`v(out) = 1 − exp(−t/RC)` in volts. Half the final voltage comes at `RC ln(2)`, about **0.693 ms**.
The run gave `half = 0.000693202` in seconds. The source takes 1 ns to rise and the solver uses discrete time steps.

| File | What to look for |
| --- | --- |
| `check.json` | The first rising crossing of 0.5 V in `measures` |
| `check.raw` | Two [plots](GLOSSARY.md#plot) with `v(out)`, first against time and then against frequency |
| `check_ac.csv` | The automatic AC table, including `v(in)` even though `.save` selects only `v(out)` |

<a id="rc-probe"></a>

### How do I change one value and save a current without editing the netlist?

Run the [same circuit](#rc-start) with twice the resistance. Give the files new names so you can compare both runs.

```sh
kirimaspice -o slow --set R1=2k --probe 'i(R1)' --raw-out slow.raw --result slow.json check.cir
```

`half` increases to about **1.386 ms**. Both plots in `slow.raw` contain `v(out)` and `i(r1)`.
Quote the [probe](GLOSSARY.md#probe) so the shell passes the parentheses through.
`--set` accepts a resistor, a constant source or a [supported setting](REFERENCE_MANUAL.md#other-values-than-in-the-netlist).
Here `V1` has a waveform, so `--set V1=2` would fail. To try several values in one invocation, use [`.STEP PARAM`](#component-variation).

<a id="rc-measure"></a>

### Why can a measurement fail with exit code 0?

The solver can finish even if the waveform never crosses the threshold. Try the [RC example](#rc-start) with 10 kΩ.

```sh
kirimaspice -o late --set R1=10k --result late.json check.cir
```

The first crossing would occur near **6.93 ms**. The transient stops at **5 ms**. In `late.json` the
`half` entry has `"value": null` and an `error`. Extend the observation time past the crossing.

```sh
kirimaspice -o longer --set R1=10k --set TSTOP=9m --result longer.json check.cir
```

In a script, check the process exit code first. Then find the requested analysis and name in
[`measures`](RUN_RESULT.md#members). Require a numeric `value`, allowing zero. A missing entry or `null`
needs attention. For a sweep, check each step and temperature separately.

<a id="rc-ac"></a>

### How do I read gain and phase from the AC plot in Python?

Use the ASCII `check.raw` from the [first run](#rc-start). Put the repository's `tools` directory on `PYTHONPATH`.
The transient is plot 0 and AC is plot 1. Select the sample nearest 1 kHz to allow for rounding in the sweep.

```python
from pathlib import Path
import cmath
import math
from kirimaspice_pyapi import read_ascii_plot

ac = read_ascii_plot(Path("check.raw"), plot=1)
point = min(ac.samples, key=lambda p: abs(p["frequency"] - 1000))
v = point["v(out)"]
print(f"{20 * math.log10(abs(v)):.2f} dB, {math.degrees(cmath.phase(v)):.2f}°")
```

The result is **−16.07 dB, −80.96°**. The input is 1 V at 0°, so the output [phasor](GLOSSARY.md#phasor)
also gives the transfer function numerically. For a different drive, save both voltages and use
`v(out) / v(in)` at the same frequency with a nonzero input. The [cutoff](GLOSSARY.md#cutoff) here is about 159 Hz.

## Start and inspect a run

### Can I use kirimaspice on my circuits now?

[v0.0.6](https://github.com/kurochan001/kirimaspice/releases/tag/v0.0.6) is the latest release. Start with a small
circuit whose result you can check analytically. The program runs the [operating point](GLOSSARY.md#operating-point),
[DC sweep](GLOSSARY.md#dc-sweep), [transient](GLOSSARY.md#transient),
[AC](GLOSSARY.md#ac-analysis), [transfer function](GLOSSARY.md#transfer-function),
[sensitivity](GLOSSARY.md#sensitivity) and [noise](GLOSSARY.md#noise-analysis)
analyses of a netlist, with [`.MEASURE`](GLOSSARY.md#measure) and
[`.FOUR`](GLOSSARY.md#fourier) after them, at each temperature of `.TEMP`
and each value of [`.STEP PARAM`](GLOSSARY.md#parameter-step). Several elements and
directives have limits that matter in practice, for example which device
parameters the parser reads; read
[KNOWN_ISSUES](../KNOWN_ISSUES.md) before relying on a result.

### What should I record when a result needs reproducing?

The version (`kirimaspice --version`, or the first line the program logs,
such as `kirimaspice: info: kirimaspice v0.0.7-dev (1234abcd) - SPICE circuit simulator`),
the netlist, the command line, your operating system,
compiler and SuiteSparse version. The hash in parentheses is the commit you built. v0.0.6 and older
versions do not show it, so note it yourself for those.

### Where do the log lines go?

To standard error, as `kirimaspice: <level>: <text>` (`info`, `warning`,
`error`); the results go to standard output, so `> out.txt` keeps the
results alone. `--log-level warning` shows warnings and errors only. Read
the warnings: some mistakes, such as an unknown `.OPTIONS` name, only give
a warning and the run goes on without that setting.

### Where is the result of an AC analysis?

Open `<base>_ac.csv`, where `<base>` is the `-o` path, or the netlist path,
without its extension. With several temperatures on `.TEMP`, or under
`.STEP PARAM`, each run has its own file, for example `out_ac_27C.csv`.
`.PRINT AC vdb(out) vp(out)` also prints those signals as a table. See
[Save the results](USER_MANUAL.md#save-the-results).

Use `--raw-out` or `--raw-binary-out` to save [complex voltages and currents](#rc-ac) in a raw file as well.

### Why is my DC sweep not printed?

Without `.PRINT DC`, the program prints only a summary of a sweep.
`.PRINT DC v(out) i(V1)` prints a table of those signals, and
`--raw-out <file>` writes every value to a raw file. A transient without
`.PRINT TRAN` and an AC analysis without `.PRINT AC` print no table either.

### How do I look at a waveform?

The program has no window of its own. Write a raw file with `--raw-out`
and choose one of these:

| Way | Needs | How |
| --- | --- | --- |
| Interactive shell of the project | Python 3.12+, matplotlib for graphs | `python3 tools/kirimaspice_repl.py circuit.cir`, then `run` and `plot v(out)` |
| Your own script | Python 3.12+ | `KirimaspiceSession().run_file(...)` and `result.series("v(out)")` ([User Manual](USER_MANUAL.md#run-a-netlist-from-python)) |
| ngspice | ngspice | `load out.raw`, then `plot v(out)` |
| A spreadsheet | — | the CSV file of the next answer; the AC result is a CSV file already |

Without matplotlib, `plot` prints the first ten points. ngspice-47 loaded transient and
[AC plots](spec/AC_RAW.md) in both ASCII and binary raw formats. Other plots and other
viewers are not confirmed.

### How do I get a CSV file of a transient?

With pandas installed,
`python3 tools/kirimaspice_pyapi.py circuit.cir --csv out.csv`. Without it,
a few lines do the same. Run them at the top of the source tree:

```python
import csv
from tools.kirimaspice_pyapi import KirimaspiceSession

result = KirimaspiceSession().run_file("examples/rc_step.sp")
names = ["time", "v(in)", "v(out)"]
with open("rc_step.csv", "w", newline="") as out:
    writer = csv.writer(out)
    writer.writerow(names)
    writer.writerows(zip(*(result.series(name) for name in names)))
```

Without Python, a `.control` block in the netlist writes a table whose columns are
separated by blanks:

```spice
.control
tran 10u 5m
set wr_singlescale
set wr_vecnames
wrdata rc_step.txt v(in) v(out)
.endc
```

The first line of the file holds the names, and the others the time and the two voltages
([form](REFERENCE_MANUAL.md#table-files-wrdata)).

### How do I get the spectrum of a waveform?

| You want | Write |
| --- | --- |
| the harmonics of one frequency, and the THD | `.FOUR 1k v(out)`, or `fourier 1k v(out)` in a `.control` block |
| every frequency | `linearize` and then `fft v(out)` in a `.control` block, after `tran` |
| a few frequencies, or some between those of `fft` | `linearize` and then `spec 0 5k 50 v(out)` |
| the power density in V²/Hz | `linearize` and then `psd 1 v(out)` |

This one takes the spectra of a square wave of 1 kHz and of the output of a
filter with its corner at 1 kHz:

```spice
The spectrum of a square wave
V1 in 0 PULSE(0 1 0 1n 1n 0.5m 1m)
R1 in out 1k
C1 out 0 159.155n
.control
tran 5u 14.995m
let lin-tstart = 5m
linearize
set specwindow=none
fft in out
print mag(in)[10] mag(out)[10] mag(in)[30] mag(out)[30]
wrdata spectrum.txt mag(in) mag(out)
.endc
.end
```

It has a line every 100 Hz, so line 10 is 1 kHz and line 30 is 3 kHz:

| Amplitude | Exact | Printed |
| --- | ---: | ---: |
| input, 1 kHz | 2/π = 0.63662 | 0.636646 |
| output, 1 kHz | 2/(π√2) = 0.45016 | 0.45021 |
| input, 3 kHz | 2/(3π) = 0.21221 | 0.212285 |
| output, 3 kHz | 2/(3π√10) = 0.06711 | 0.0671559 |

- `linearize` gives the waveform even times, which `fft` needs. `lin-tstart` leaves out the
  first 5 ms, in which the filter settles.
- From 5 ms to 14.995 ms the waveform has ten whole periods, one point short of the eleventh. When the
  length is not a whole number of periods, leave out `set specwindow=none`: the
  default window, `hanning`, keeps a frequency from spreading over the others.
- `spectrum.txt` holds the columns for a plot. The Python tools do not read spectra.

[Commands, windows and rules](REFERENCE_MANUAL.md#spectra-in-a-control-block)

### Why does Python see the operating point and not the transient?

A raw file holds plots in execution order. Noise contributes two plots, densities and integrated noise.
The Python API reads the first plot by default. If `.op` comes before `.tran`,
select the second plot with `session.run_file(path, plot=1)` or `--plot 1`.
The REPL reads the first real plot.

### Can I run several netlists at the same time?

Yes, as separate processes. Give each run its own output names. An AC
analysis writes `<base>_ac.csv` without being asked, so two runs of one
netlist need different `-o` paths.

<a id="files-automation"></a>

## Files and automation

[File formats](#file-choice) · [Path conflicts](#file-conflict) · [Signal selection](#saved-signals) ·
[Inspect a circuit](#inspect-json) · [Control a run](#run-interfaces) · [Read HDF5](#hdf5-recording)

<a id="file-choice"></a>

### What replaces `-o waves.ssf`?

v0.0.6 removed SSF output. Use `--raw-binary-out waves.raw` for waveforms.
`-o waves.ssf` sets the [base name](GLOSSARY.md#output-base) to `waves`. An AC sweep then produces `waves_ac.csv`.
Keep old files and rerun the original netlist to [migrate from SSF](notes/ssf-migration.md).

| What you need | What to request |
| --- | --- |
| A few columns on screen | `.PRINT TRAN v(out)` for a transient |
| A waveform you can inspect as text | `--raw-out waves.raw` for ASCII raw |
| Compact waveforms, including live control | `--raw-binary-out waves.raw` |
| Measurements and diagnostics for a script | `--result run.json` alongside the waveform option |
| Selected samples from a long recording | [HDF5](#hdf5-recording) for supported analyses |

<a id="file-conflict"></a>

### Why do two outputs “name the same file”?

Check the names the program generates. With `-o check` and `.AC`, the CSV already occupies `check_ac.csv`.
Using that path for `--raw-out` gives exit code 2. Use `--raw-out check.raw` instead.
Reserve a different base for each concurrent run and separate paths for raw, JSON and other outputs.
The batch check also covers included files and hard links. See [saving results](USER_MANUAL.md#save-the-results).

<a id="saved-signals"></a>

### Why is a printed signal missing from the raw file?

`.PRINT` selects the table on standard output. `.SAVE` selects the signals in the waveform.
For the [RC circuit](#rc-start), `.PRINT TRAN v(in)` shows the input, while `.save v(out)` still saves only the output voltage.

- Add `v(in)` to `.SAVE` or use `--probe 'v(in)'` for one run.
- Add `.PROBE i(R1)` to keep one current as well. For all element currents, including those inside subcircuits, use [`.OPTIONS SAVECURRENTS`](REFERENCE_MANUAL.md#save-the-currents-of-all-elements).
- Both noise plots and the automatic AC CSV are independent of `.SAVE`.

<a id="inspect-json"></a>

### Can I locate elements and analyses without running a simulation?

Use [`inspect`](INSPECT.md) on the [RC example](#rc-start). Both commands write the circuit description to standard output.

```sh
kirimaspice inspect --format=json check.cir
kirimaspice inspect --format=json --stdin check.cir < check.cir
```

`circuits` contains the elements. Each entry in `analyses` gives a kind, source text and location.
With `--stdin`, keep the intended path for locations and relative includes, even for unsaved text.
The development build [lists `.PSS` as `pss`](INSPECT.md#analyses). In the v0.0.6 release,
`.PSS` and a netlist without an analysis both give an empty list.
For results after a simulation use [`--result`](RUN_RESULT.md).

<a id="run-interfaces"></a>

### When should I use `.control`, `--control` or `--result`?

| Task | Interface |
| --- | --- |
| Repeat a sweep and calculate with the results in a netlist | A [`.control` block](GLOSSARY.md#control-block) ending with `.endc` |
| Pause a run from a host, inspect its state and advance two steps | [`--control=stdio`](RUN_CONTROL.md) with JSON requests and events. Send `step` with `count` set to 2 during a transient pause |
| Record the outcome of a completed batch job | [`--result run.json`](RUN_RESULT.md) for the exit code, inputs, messages and measures |

For a host that needs to retry a failed step, check [`retryStep/1`](GLOSSARY.md#retry-step) before starting.

<a id="hdf5-recording"></a>

### Can I read just three samples from a long recording?

Build with [`-DKIRIMASPICE_WITH_HDF5=ON`](notes/hdf5-output.md) and use a new file name.
The reader needs `h5py`. From the repository root, select the first plot and samples 10 through 12, counting from zero.

```sh
kirimaspice --hdf5-out step.h5 examples/rc_step.sp
python3 tools/read_hdf5.py step.h5 --plot 0 --signal 'v(out)' --start 10 --count 3
```

Run `python3 tools/read_hdf5.py step.h5` to list the plots first. The archive supports operating points, DC sweeps,
transients and noise in batch mode. For AC or `.PSS` use a [raw file](GLOSSARY.md#raw-file).
When a netlist runs both a transient and AC, only the transient goes into HDF5.

## Netlists and compatibility

### Does kirimaspice read netlists written for ngspice?

It reads SPICE netlists, and where SPICE dialects differ it follows
[ngspice](GLOSSARY.md#ngspice) for scale factors, AC inputs, the sign of
source currents, the order of a nested `.DC` and `gnd`
([NETLIST_CONVENTIONS](spec/NETLIST_CONVENTIONS.md)); each of these was
checked by running ngspice-47. For `PULSE`, an omitted rise or fall time
defaults to `TSTEP`. An explicit zero gives an ideal step in kirimaspice,
while ngspice-47 uses a ramp lasting `TSTEP` (both checked on 2026-12-06).
Other differences concern the fixed time step of the transient, some commands
of a `.control` block, and which device parameters the parser reads. [Moving from ngspice](PORTING.md) and
[KNOWN_ISSUES](../KNOWN_ISSUES.md) list them.

### Does it read netlists written for HSPICE or Spectre?

Not confirmed. Where SPICE dialects differ, kirimaspice follows ngspice
([NETLIST_CONVENTIONS](spec/NETLIST_CONVENTIONS.md)). No commercial
simulator has been used to check compatibility, and none will be (see
[the answer on commercial simulators](#do-you-check-against-commercial-simulators)).

### Why is my first element missing?

SPICE takes the first line as the title, whatever it holds. In this
netlist the source is the title, so nothing drives the divider, and the
program prints 0 V for both nodes without an error:

```spice
V1 in 0 2
R1 in out 1k
R2 out 0 1k
.op
.end
```

Put a title, or a comment, above `V1`. Every example of this project
starts with one.

### How do I write a comment at the end of a line?

A `;` starts a comment anywhere after the title. Outside braces and single
or double quotes, `$` or `//` can start a line or follow whitespace.
A `$` also needs whitespace or the end of the line after it. Use `*` at the
start of a whole comment line. The first line of the main deck is the title.

| Line | Interpretation |
| --- | --- |
| `V1 in 0 2 $ supply` | A 2 V source |
| `.tran 1u 10u //stop` | A transient ending at 10 µs |
| `M1 in in 0 0 MM W=10u $ W=20u` | Width is 10 µm |
| `R1 in 0 1k $load TC1=0.01` | `$load` leaves the temperature coefficient active |
| `alter r1=$r $ next` | Expands `$r` to set the resistance |

### How do I write a switch?

`S` is a switch controlled by a voltage and `W` one controlled by the current
of a voltage source, as in SPICE. The cards `SW` and `CSW` give the threshold,
half the width of the hysteresis, and the two resistances:

```spice
Switches
V1 in 0 DC 5
Vc c 0 PULSE(0 5 1u 10n 10n 2u 10u)
* On when V(c) rises above 3 V, off when it falls below 2 V
S1 in out c 0 sm
R1 out 0 1k
.model sm SW(VT=2.5 VH=0.5 RON=1 ROFF=1G)
* The same by the current of Vm, 3 mA and 2 mA
Vm c d 0
Rm d 0 1k
W1 in o2 Vm wm
R2 o2 0 1k
.model wm CSW(IT=2.5m IH=0.5m RON=1 ROFF=1G)
.tran 100n 5u
.measure tran voff find v(out) at=0.5u
.measure tran von  find v(out) at=2u
.end
```

It gives 5 µV when open and 4.995 V when closed, as the divider with 1 kΩ
says, on both outputs. The steps end where a switch turns, also between two
points of the grid ([rules](REFERENCE_MANUAL.md#switches)).

- **Give `VH`** when the switch acts on its own control, as in an oscillator or
  a regulator. Without it the circuit has no solution at the threshold, and the
  run stops there with `Newton iteration limit` or `Timestep ... failed`.
- For a smooth transition, write a `B` source whose conductance depends on the
  control: `B1 in out I={V(in,out)/(1+1e6*exp(-10*V(c)))}`.
- `S` with three nodes and `NAME=value` parameters is an SCR.

### How do I sweep a component value or the temperature?

| To vary | Write | Result |
| --- | --- | --- |
| A source, in steps | `.DC V1 0 5 0.1` | One sweep; a second source can be nested |
| A component or model value | `.PARAM rv=1k`, `R1 in out {rv}`, `.STEP PARAM rv LIST 1k 2k` | Every analysis once per value |
| A resistor, the temperature or a parameter, in steps | `.DC R1 1k 10k 1k`, `.DC TEMP -40 125 5`, [`.DC PARAM rv 1k 10k 1k`](REFERENCE_MANUAL.md#sweeps-of-dc) | One sweep of the operating point ([example](../examples/README.md#a-voltage-that-does-not-depend-on-the-temperature)) |
| The temperature in every analysis | `.TEMP -40 27 125` | Every analysis once per temperature |
| Two parameters | `.DC PARAM ra 1k 5k 1k PARAM rb LIST 1k 2k`; for other analyses a loop in a `.control` block or in Python | A nested sweep of the operating point, or each analysis of the loop; the program runs the first `.STEP` line only |

For an RC low-pass of 1 µF, the `.STEP` line above with
`.MEASURE TRAN td WHEN v(out)=0.5` gives 0.693202 ms and 1.38632 ms: the
delay doubles with the resistance. Two loops in a `.control` block vary the resistance
and the capacitance:

```spice
Low-pass with two parameters
.param rv=1k cv=1u
V1 in 0 PULSE(0 1 0 1n 1n 1 2)
R1 in out {rv}
C1 out 0 {cv}
.control
foreach r 1k 2k
  foreach c 1u 3u
    alterparam rv=$r
    alterparam cv=$c
    reset
    tran 10u 10m
    meas tran td when v(out)=0.5
    echo $r $c $&td
  end
end
.endc
.end
```

The four lines of `echo` give 0.693202, 2.07946, 1.38632 and 4.15889 ms; the exact values
are RC ln 2, 0.693147 ms for 1 kΩ and 1 µF. `alterparam` acts from the next `reset` on.

From Python, write the netlist as a text with places to fill in:

```python
from tools.kirimaspice_pyapi import KirimaspiceSession

NETLIST = """Divider with two parameters
V1 in 0 2
R1 in out {r1}
R2 out 0 {r2}
.op
.end
"""
session = KirimaspiceSession()
for r1 in (1e3, 2e3):
    for r2 in (1e3, 3e3):
        result = session.run_netlist(NETLIST.format(r1=r1, r2=r2))
        print(f"R1 = {r1:g}, R2 = {r2:g}: {result.series('v(out)')[0]:.4f} V")
```

It prints 1.0000, 1.5000, 0.6667 and 1.2000 V.

### How do I run a Monte Carlo analysis?

Write the variation of the parts with a random function, and add `.MC` with
the number of runs and the analysis to repeat:

```spice
Divider with 1 % resistors
V1 in 0 2
R1 in out {gauss(1k, 0.01, 1)}
R2 out 0 {gauss(1k, 0.01, 1)}
.op
.save v(out)
.mc 200 dc seed=1
.end
```

After the nominal operating point, 1 V, the program prints the statistics:

```text
=== Monte Carlo Analysis ===
Runs: 200, failed: 0, seed: 1
Quantity	Runs	Mean	Std dev	Min	5 %	Median	95 %	Max
v(out)	200	1.0003	0.00745197	0.980437	0.987901	1.00015	1.01099	1.02309
```

The linear estimate of the standard deviation is 7.07 mV (2 V/4 × √2 × 1 %).
With 200 runs a standard deviation is known to about 5 %, so 7.45 mV agrees
with it. For AC and transients, measure what matters with `.MEASURE`; the
table then has one line for each measure. The value of each run is in the
file `<base>_mc.csv`.

Parts that vary together, such as the resistors of one chip, need one number:
name the random parameter in a second one, `.param r=gauss(1k, 0.01, 1)` and
`.param rs={r}`, and use `{rs}`
([which elements share a number](REFERENCE_MANUAL.md#random-functions)). Other
distributions need a loop, for example with the
[Python tools](USER_MANUAL.md#use-the-python-tools).

### How do I find the part value that gives a wanted result?

Measure the result, give the part a `.PARAM`, and let `.OPTIMIZE` search between
two bounds. This filter gets its cutoff at 1 kHz:

```spice
RC low-pass for 1 kHz
.param r=1k
V1 in 0 AC 1
R1 in out {r}
C1 out 0 100n
.ac dec 50 10 100k
.measure ac fc when vdb(out)=-3.0103
.optimize bobyqa OBJECTIVE=fc TARGET=1k PARAM=r:1k:100:10k
.wcase ac fc min VAR=r:1% VAR=C1.capacitance:5%
.end
```

```text
=== Worst-Case Analysis ===
Cases: 9, failed: 0, worst: the minimum
Case	fc	r	C1.capacitance
Nominal	1591.55	1000	1e-07
Worst	1500.75	1010	1.05e-07
Best	1692.24	990	9.5e-08

=== Optimization ===
Set to 1000: fc, evaluations: 14, converged
Quantity	Value	Lower bound	Upper bound
fc	1000
r	1591.55	100	10000
```

The analytic value is 1/(2π × 1 kHz × 100 nF) = 1591.55 Ω. `MIN` and `MAX` in place
of `TARGET=` look for the smallest or the largest result, and
`CONSTRAINT=<output>:<lower>:<upper>` keeps a second one within limits, with
`COBYLA` or `SLSQP`.

`.WCASE` answers the opposite question: how far the result moves when the parts are
at the ends of their tolerances. The two analyses do not see each other: `.WCASE`
starts from the values of the netlist, 1 kΩ, and not from the optimum
([reference](REFERENCE_MANUAL.md#worst-case-and-optimization)).

### Why does `.PZ` fail with `singular small-signal matrix`?

The small-signal circuit has no solution at any frequency. Usually something
else already fixes the voltage of the input pair, such as an `E` source or two
voltage sources in series: take the pair at the real input, or name the source
that drives the circuit, as in `.PZ out 0 V1 PZ`. A single voltage source
across the input pair is no obstacle: it becomes the input. In v0.0.1 it gave
this message too, and there the source must be named.

### Can I use a model file from a component maker or a foundry?

It depends on the syntax and the models of the file. Run it once and read
the warnings: they name each card parameter that is not used, and an
unknown device type or `LEVEL` is an error.

| In the file | Here |
| --- | --- |
| `.SUBCKT`, `.MODEL`, `.PARAM`, `.LIB` sections, `B` sources | Read as ngspice reads them |
| BSIM4 cards (`LEVEL` 14 or 54) | Read, with `MOBMOD` 0 to 6 |
| BSIM3 cards (`LEVEL` 8 or 49) | Read as BSIM3v3.3, whatever their `VERSION` ([known issues](../KNOWN_ISSUES.md#device-models)) |
| BSIM-CMG and other Verilog-A models | In v0.0.6, enable [OSDI 0.5](notes/verilog-a-osdi-plan.md#run) and pass a trusted compiled library to `--osdi`. Tested with BSIM-CMG 112.1.0. Unavailable in v0.0.5. |
| Forms of LTspice that ngspice does not share | [Many are read](PORTING.md#netlists-written-for-ltspice) |
| Syntax of PSPICE, HSPICE or Spectre that ngspice does not share | Not confirmed as a whole; some forms of PSPICE are read, such as `SDT()`, `limit(x,low,high)` in a `B` source and the sweeps of [`.DC`](REFERENCE_MANUAL.md#sweeps-of-dc) |
| Encrypted parts | Not readable |

No foundry file is used to test kirimaspice. Keep such files, and what is
in them, [out of issues](#may-i-include-commercial-simulator-output-in-an-issue).

### May names and comments be in Japanese?

Yes. A UTF-8 netlist with a Japanese file name, title and comment and a
node named `入力` ran and printed `V(入力) = 2 V`. Results are written in
UTF-8 as well. Other encodings are not confirmed.

### Why is `1M` one milliohm?

As in SPICE, `M` is milli whatever its case; mega is `MEG`. In the same
way, `10MHz` is 10 mHz, and `1A` is 10⁻¹⁸ because `A` is atto
([scale factor](GLOSSARY.md#scale-factor)).

### Why is the current of my supply negative?

For a voltage source, positive [branch current](GLOSSARY.md#branch-current) enters the first terminal (`+`).
A negative reading means current leaves that terminal. To check power, multiply the signed voltage
(first terminal relative to the second) by the signed current. Positive power means the source
absorbs energy. Negative power means it supplies energy.

Connect each source to its own 1 kΩ resistor and run `.op`.

```spice
Two supplies with resistive loads
V1 pos 0 5
R1 pos 0 1k
V2 neg 0 -5
R2 neg 0 1k
.op
.end
```

| Source | Voltage | Reported current | Power absorbed (`V × I`) |
| --- | ---: | ---: | ---: |
| `V1` | +5 V | −5 mA | −25 mW |
| `V2` | −5 V | +5 mA | −25 mW |

Each source supplies 25 mW, which its resistor dissipates.

### Why does my supply not appear in the AC result?

Only sources written with `AC` are inputs of an AC analysis. Write
`AC 1` (or `AC` alone) on the source that drives the circuit. When no
source has `AC`, the analysis runs without an error, every voltage is 0,
and the magnitudes are −inf dB.

### Why does `Undefined BJT model` (or MOSFET, diode, JFET, MESFET) appear?

No `.MODEL` in the netlist has that name. Model names are not
case-sensitive, and the `.MODEL` may stand before or after these elements;
check the spelling and that the file with the model is read with
`.INCLUDE` or `.LIB`.

<a id="include-location"></a>

### Which directory does a relative `.INCLUDE` use?

Start at the file containing that line. If `amp/main.cir` reads `.include parts/filter.inc` and
`filter.inc` reads `.include values.inc`, the second file to find is `amp/parts/values.inc`.
Keep that directory structure when moving the deck. For [unsaved input](#inspect-json), pass `amp/main.cir`
as the intended path. A bare `main.cir` would change the base directory.

<a id="verilog-a"></a>

### Can I load a Verilog-A source file directly?

No. v0.0.6 provides experimental [OSDI 0.5](GLOSSARY.md#osdi) support, disabled by default.

1. Build kirimaspice with `-DKIRIMASPICE_WITH_OSDI=ON`.
2. Compile the `.va` file externally. The [divider walkthrough](notes/verilog-a-osdi-plan.md#run) uses OpenVAF.
3. Pass the absolute path to the compiled library with `--osdi` in batch mode. Opening a native library can execute code. Use only trusted libraries.
4. Place the model with an `N` element. In [the divider](../examples/osdi_divider.sp), `N1 high out k_resistor r=500 scale=2` connects a 1 kΩ model above a 1 kΩ resistor. A 3.3 V supply gives **1.65 V** at `out`.

`inspect` can show the connections without loading the library. It cannot confirm that the compiled module matches the instance.

<a id="initial-values"></a>

### How do I start with a charged capacitor?

In [`rc_discharge.sp`](../examples/rc_discharge.sp), `.IC V(out)=1` and `.tran 10u 1m UIC` start the
1 µF capacitor at 1 V. With 1 kΩ across it, after 1 ms the voltage is about **0.368 V** (`1/e` of the initial value).

| Setting | What the solver does |
| --- | --- |
| `.IC` with [`UIC`](GLOSSARY.md#uic) | Starts from the initial conditions and skips the initial operating-point solve |
| `.IC` without `UIC` | Holds the named nodes at their specified voltages while solving the initial operating point |
| `.NODESET` | Guides the operating-point solve. The final DC solution can move away from the suggested voltage |

## Results and accuracy

### How do I know a result is right?

Compare it with an analytic solution where one exists, or with ngspice,
recording its version. The project's own [expected values](GLOSSARY.md#expected-value)
come from model specifications, analytic solutions and recorded reference
runs, never from the implementation itself. The [examples](../examples/README.md)
are netlists with analytic solutions, and CTest checks each of them: for
example an RC low-pass filter at 1 kHz (−16.072 dB, −80.96°) and an RC
charge at 1 ms (0.632105 V against 0.632121 V for an ideal step).

### How small must `tstep` be?

Small enough that halving it no longer changes the figure you need. The
charging RC circuit of the [examples](../examples/rc_step.sp) shows how the
error falls. Its time constant is 1 ms, and the exact value at 1 ms is
0.632121 V:

| `tstep` | Steps per time constant | Points | V(out) at 1 ms [V] | Error [V] |
| ---: | ---: | ---: | ---: | ---: |
| 200 µs | 5 | 26 | 0.6265624 | −5.6e-3 |
| 100 µs | 10 | 51 | 0.6306687 | −1.5e-3 |
| 50 µs | 20 | 102 | 0.6317482 | −3.7e-4 |
| 20 µs | 50 | 252 | 0.6320600 | −6.1e-5 |
| 10 µs | 100 | 502 | 0.6321053 | −1.5e-5 |
| 5 µs | 200 | 1,002 | 0.6321167 | −3.8e-6 |
| 1 µs | 1,000 | 5,002 | 0.6321204 | −1.5e-7 |

Halving the step divides the error by four, as a second-order method
should. At 1 µs the rise time of 1 ns, which the exact value leaves out,
is most of what remains. For an error of 10<sup>−4</sup> in a circuit with
one time constant, about 50 steps per time constant are enough; a circuit
with several needs the step of the fastest one you want to see.

### Which integration method should I use?

Start with the fixed-step default `trap` (trapezoidal). If successive samples
alternate high and low after switching, compare `tr_bdf2` and `gear`.
For an oscillator check amplitude and phase separately. See
[choosing a method from the waveform](TRANSIENT_ANALYSIS.md#choose-a-method-from-the-waveform).

Change only `.OPTIONS METHOD=<name>` in the [RC discharge](../examples/rc_discharge.sp).
With 1 V initially, a 1 ms time constant and a fixed 10 µs step, the exact voltage
at 1 ms is $e^{-1}$ V.

| `METHOD` | Formula | Nominal order | V(out) at 1 ms [V] | Absolute error [V] |
| --- | --- | ---: | ---: | ---: |
| `euler` | BE | 1 | 0.36971121 | 1.83177e-3 |
| `trap` | TRAP | 2 | 0.36789468 | 1.52375e-5 |
| `gear` | BDF2 | 2 | 0.36791326 | 3.38212e-5 |
| `gear3` | BDF3 | 3 | 0.36790544 | 2.60034e-5 |
| `ndf2` | NDF2 | 2 | 0.36790015 | 2.07137e-5 |
| `tr_bdf2` | TR-BDF2 | 2 | 0.36789624 | 1.67985e-5 |

With `ADAPTIVE_STEP=1` a named method still applies after startup. Omitting
`METHOD` or setting it to `auto` on this path starts with BE and goes on with
BDF2. `MAXORD=3` adds BDF3, which errs less where nothing oscillates; leave it out for
circuits with a weakly damped resonance.

### Does every device use the method I select with `METHOD`?

No. `METHOD` selects a formula for the solver. Each model determines which terms use it. For example, `METHOD=gear3`
uses BDF3 after startup for the gate overlaps of level-1 and level-3 MOSFETs.
The intrinsic gate capacitance needs `TOX` on a level-1 card; level 3 takes
100 nm without one. If changing methods
has little effect on a waveform, first check [which capacitances and charges
the model includes](TRANSIENT_ANALYSIS.md#device-model-limits).

### Is the time step adaptive?

By default, or with `.OPTIONS ADAPTIVE_STEP=0`, the program uses fixed steps
of `tstep` or `tmax`, whichever is shorter. It also stops at source breakpoints
([TRANSIENT_ANALYSIS](TRANSIENT_ANALYSIS.md)). With
`.OPTIONS ADAPTIVE_STEP=1` it chooses each step from the
[LTE](GLOSSARY.md#lte), up to `tmax`; give a `tmax` longer than `tstep`
to let the step grow. A warning names waveforms that
[fixed steps are too long for](USER_MANUAL.md#the-fixed-step-of-time-is-too-long-for-vnode). See the [comparison of both modes with ngspice-47](TRANSIENT_ANALYSIS.md#fixed-or-adaptive-steps).

The points of an adaptive run do not fall on round times. Read a value
with `.MEASURE TRAN v1 FIND v(out) AT=1m`, which interpolates between the
points on either side.

| RC charge, `.tran 10u 5m 0 100u` | Points | V(out) at 1 ms [V] | Error [V] |
| --- | ---: | ---: | ---: |
| Fixed step (10 µs) | 502 | 0.632105 | −1.5e-5 |
| `.OPTIONS ADAPTIVE_STEP=1` | 68 | 0.632724 | +6.0e-4 |

### What can I do when the operating point does not converge?

The program has already tried Gmin stepping, source stepping and a
pseudo-transient by itself when it reports the failure:

![Newton's method comes first. If it fails, Gmin stepping, source stepping, Gmin stepping by decades and a pseudo-transient follow; the first that converges gives the operating point, and if none does the program exits with code 1.](figures/op-fallback.svg)

Look **above** the final `DC analysis failed to converge` line for a more specific diagnostic.
A singular matrix means the equations do not determine a unique solution. The message names an
unknown involved in the failed factorization.

| Message | What to check first |
| --- | --- |
| `singular matrix: check V(x)` | Check controlled sources at `x` and their signs, and whether only a `G`, `F` or current-form `B` source and capacitors reach `x`. |
| `1e-06 A flows into x, from where no DC path leads to ground` | A current source charges a capacitor. Start with `UIC`, or give `V(x)` with `.IC`. |
| `singular matrix: check I(V2)` | Look for a loop of ideal voltage sources. Check the specified voltages and whether a real series resistance is missing. |
| Only `DC analysis failed to converge` | Check the Newton iteration warnings as described below. |

<a id="singular-example"></a>

For example, the following circuit has a resistor to ground and still reports `singular matrix: check V(x)`.

```spice
Admittance cancellation
R1 x 0 1k
G1 x 0 x 0 -1m
I1 0 x 1m
.op
.end
```

The [controlled current source](REFERENCE_MANUAL.md#sources) contributes −1 mS, canceling the +1 mS of `R1`.
The node equation becomes `0 S × V(x) = 1 mA`. No voltage satisfies it. Check the sign of `G1`.
Changing `-1m` to `1m` gives a total of 2 mS and `V(x) = 0.5 V`.

When it does not settle, start at the nodes that the first warning names,
those whose voltage still moved most:

```text
warning: DC analysis failed to converge after 100 iterations; V(b) changed most in the last iteration
```

Then, in this order:

1. Check units and polarity. `1M` for a megohm and a `PMOS` drawn upside
   down are common causes.
2. Give a starting point near the answer with
   `.NODESET V(out)=2.5`.
3. Raise the iteration limit with `.OPTIONS ITL1=500`.
4. Choose another method: `DYN_GMIN=1` or `CONTINUATION=1`
   ([User Manual](USER_MANUAL.md#help-the-operating-point-converge)).
5. Cut the circuit down until it converges. If the part that fails is an
   SCR or a TRIAC near its holding current, see
   [KNOWN_ISSUES](../KNOWN_ISSUES.md#device-models).

### What can I do when a transient stops with `Newton iteration limit`?

The message names the node whose voltage still moved most in the last
iteration, and the nodes among those that did not settle that no
capacitance holds:

```text
transient step 21 from t=1.875e-10 s with dt=1e-15 s: Newton iteration limit (ITL4=20) reached; V(s6) changed most in the last iteration; no capacitance holds V(s6) (.OPTIONS CSHUNT adds one to every node)
```

A node without capacitance, such as the output of an inverter without a
load, can change its voltage in no time, and a smaller time step does not
help. Draw the load, give the transistors `CGSO`, `CGDO` or their junction
capacitances, or let the program add a small capacitance to every node:

```spice
.OPTIONS CSHUNT=1e-18
```

With `ADAPTIVE_STEP=1` take a larger one, such as 1e-15. In an example of
six inverters without a load, the edges with 1e-18 F and
with 1e-17 F differ by less than 0.1 ps, except at the last output, by 1 ps.
[Known issues](../KNOWN_ISSUES.md#device-models) describes the case.

When the message names no node without capacitance, look at the node it does
name: check the models and units there, and try `METHOD=gear` or a
different `tstep`.

### Can I continue from the failed step?

v0.0.5 exits on a final convergence failure. With `--result run.json` you may see
[up to three unsettled nodes](RUN_RESULT.md#nodes-that-did-not-settle). Their names alone do not establish the cause.

In v0.0.6 a host can enable [`retryStep/1`](RUN_CONTROL.md#retrying-a-transient-step-that-did-not-converge) before starting.
A transient then pauses if a step exhausts automatic recovery and hits the Newton limit.
For example, raise `ITL4` with `set`, then send `retry` with the same `failureId`.
The solver pauses again after one accepted step. Check the waveform and send `run` to continue.
Operating point failures are outside the scope of retries.

### Why does a result differ from ngspice?

The size of the difference points to the cause:

| Difference | Likely cause | Check |
| --- | --- | --- |
| About 10<sup>−5</sup> relative in a diode or bipolar current | Different values of k and q in the thermal voltage | Nothing to do |
| About 10<sup>−12</sup> A | Where each program adds GMIN | `.OPTIONS GMIN` |
| Differs on the edges of a waveform | ngspice chooses its steps; kirimaspice takes `tstep` | Halve `tstep` |
| A step from `PULSE` with `TR=0` | An ideal step here, a ramp of `TSTEP` in ngspice | Give the rise time |
| A few percent, or more with `VMAX`, in a level-3 MOSFET | ngspice-47 departs from the published equations with `KAPPA`; its `.options badmos3` turns this off | [Known issues](../KNOWN_ISSUES.md#device-models) |
| A quite different circuit | Elements with another meaning (`Y`), parameters not read | The warnings, [Moving from ngspice](PORTING.md) |

[KNOWN_ISSUES](../KNOWN_ISSUES.md) gives the measurement behind each line.
If none fits, [report it](#how-can-i-help).

### Do you check against commercial simulators?

No. The project does not hold licenses for commercial SPICE simulators
such as HSPICE (Synopsys) or Spectre (Cadence). kirimaspice has not been
verified with them, and they will not be run or compared for this project.
Their output, logs, waveforms and diagnostics are also kept out of test
expectations and of decisions on the implementation; keeping such results
private does not by itself make their use permitted. Expected values come
from model specifications, analytic solutions or
[ngspice reference runs](OPEN_SOURCE_TOOLS.md) with a recorded version.

Two public examples of the terms that govern such tools, read on
2026-11-14 without logging in:

- The [Synopsys Cloud Service Agreement 2024](https://www.synopsys.com/cloud/service-agreement.html):
  sections 9.3.2, 9.3.5 and 9.3.7 prohibit reverse engineering a product
  or deriving the algorithms or ideas embodied in it, using a product or
  its output to develop or enhance a product that competes with Synopsys,
  and benchmarking a product or disclosing benchmark results.
- Cadence's [click-through terms for its Design Materials & Cloud Platform](https://www5.cadence.com/rs/070-BII-206/images/SOFTWARE%20LICENSE%20AGREEMENT_FNL.pdf)
  (dated 2020-07-29 in the document): use is for evaluation and
  demonstration only, and not for benchmarking design tools; reverse
  engineering the encrypted portions is prohibited; and benchmarking or
  competitive analysis derived from the materials is Cadence's
  confidential information.

Reading public contract text is separate from holding a product license.
These examples do not mean that the project has entered into these
agreements or that they apply to it, and the license terms of HSPICE and
Spectre themselves were not found in public (not confirmed). Terms vary by
product, contract and jurisdiction, and we do not claim that every ordinary
use is prohibited. Not using commercial simulators is this project's
operating policy. Compatibility with commercial simulators and matching
their results are not confirmed; see the
[posting policy](#may-i-include-commercial-simulator-output-in-an-issue).

### Why are some comparison tests skipped?

`BSIM4ComprehensiveTest.NgspiceComparison` is skipped when ngspice is
not installed. Twenty comparison tests were skipped earlier because they
looked for reference data in a directory where it was not; they now run.
So do the BSIM4 temperature and VDSAT branch tests, against a committed
ngspice-45.2 reference and values verified with ngspice-45.2, and the
BSIM4 inverter-chain transient, against a stored ngspice-47 waveform
([KNOWN_ISSUES](../KNOWN_ISSUES.md#tests)). For v0.0.3, each
[compiler job](https://github.com/kurochan001/kirimaspice/actions/runs/51963581216) skipped one of 2,424 tests, and the
[nightly job](https://github.com/kurochan001/kirimaspice/actions/runs/52013331292) with ngspice 42 passed them all.

<a id="pss-choice"></a>

### Should I use `.TRAN` or `.PSS` for a repeating input?

Use `.TRAN` to see startup, settling or changes from cycle to cycle. Use [`.PSS`](PERIODIC_ANALYSIS.md)
to find one repeatable period of a supported circuit driven at a known period. Run it alone, at one temperature.
It cannot find the unknown period of a free-running oscillator.

```sh
kirimaspice --raw-out periodic.raw examples/periodic_rc.sp
```

The [example](../examples/periodic_rc.sp) uses a 100 µs period and a 1 µs step. Its **101 points** include
both endpoints. `v(out)` is about 0.487509 V at both ends and 0.512491 V at 50 µs.
Compare the [first and steady periods](PERIODIC_ANALYSIS.md#first-period) of the same circuit.
The [residual ratio](GLOSSARY.md#residual-ratio) checks repeatability. Halve the step to check accuracy.
Use a fresh output name and check the exit code before reading the file. A failed run can leave an older file in place.

<a id="noise-plots"></a>

### Why does one noise analysis produce two plots?

One gives the noise at each frequency. The other gives the total over the sweep. In the [noise example](../examples/rc_noise.sp)
the capacitor is **1 pF** and the sweep runs from 1 kHz to 100 GHz.

```sh
kirimaspice --raw-out noise.raw examples/rc_noise.sp
```

| Plot | Output quantity | Value in this example |
| --- | --- | --- |
| `Noise Spectral Density Curves` | `onoise_spectrum` in V/√Hz | About 4.07 nV/√Hz at 1 kHz |
| `Integrated Noise` | `v(onoise_total)` in V RMS | About 64.3 µV over the band |

Square the [density](GLOSSARY.md#noise-density), integrate over frequency, then take the square root.
The `inoise` quantities refer the noise back to the input source. In this low-pass circuit, gain falls at high frequencies,
so the input-referred and output totals can differ considerably.

<a id="read-s21"></a>

### How do I read `S21` in a two-port file?

Use [`.SP`](GLOSSARY.md#s-parameters) when you need transmission between ports with defined reference impedances.
For node voltages use `.AC`. Run the [filter example](../examples/lowpass_sparam.sp) from the repository root.

```sh
kirimaspice -o sweep examples/lowpass_sparam.sp
```

In `sweep.s2p`, `# Hz S RI R 50` indicates hertz, real and imaginary pairs and a 50 Ω reference.
After frequency the pairs are `S11`, **`S21`**, `S12`, `S22` in that order. At 1 GHz the second pair
is about −0.5 and −0.5. Its magnitude is `√(0.5² + 0.5²) ≈ 0.707`, or **−3.01 dB**.
See the [Touchstone layout](REFERENCE_MANUAL.md#touchstone-sp).

<a id="component-variation"></a>

### Should I use `.SENS`, `.STEP` or `.MC` for component tolerances?

| Question | Analysis | How to read it |
| --- | --- | --- |
| Which part has the greatest local effect? | [`.SENS`](GLOSSARY.md#sensitivity) | Compare normalized DC sensitivities for equal percentage changes. AC derivatives are complex and frequency dependent. |
| What happens at 900 Ω, 1 kΩ and 1.1 kΩ? | [`.STEP PARAM`](GLOSSARY.md#parameter-step) | Use `R1 in out {r}` with `.param r=1k` and `.step param r list 900 1k 1.1k`. Compare the three results. |
| How much does the cutoff vary under an assumed distribution? | [`.MC`](../examples/rc_monte_carlo.sp) | Specify the random variations and seed. Check the run count and failures alongside the spread. |

A local derivative approximates small changes. Check large changes by rerunning the circuit at the actual values.

## Co-simulation with a digital simulator

### What do I need for a mixed-signal simulation?

| Part | What it does | Where it is |
| --- | --- | --- |
| `kirimaspice_c` | Solves the analog circuit, one step at a time | The shared library of this repository |
| VPI plugin | Connects signals to nodes and keeps the two times together | [kirimasim-ams](https://github.com/kurochan001/kirimasim-ams) |
| A Verilog simulator with VPI | Runs the digital side and writes the waveform file | kirimasim, or Icarus Verilog |
| A netlist with `adc_bridge` and `dac_bridge` elements | Says which nodes meet which signals | Yours; the [comparator example](MIXED_SIGNAL.md#observe-a-sine-crossing) is a start |

A connection of `real` values needs no bridge element
([choose a signal connection](MIXED_SIGNAL.md#choose-a-signal-connection)).

### Which digital simulators work?

| Simulator | State |
| --- | --- |
| [kirimasim](https://github.com/kurochan001/kirimasim) | Verified on macOS arm64 and Ubuntu aarch64 (2026-12-03), with analog and digital signals in one FST file |
| Icarus Verilog 13.0 | Verified in the same runs; digital events and real voltages agreed with kirimasim's |
| Verilator and others with VPI | Not confirmed. To check, run the [comparator example](MIXED_SIGNAL.md#observe-a-sine-crossing) and compare the two crossing times |
| Commercial simulators | Not confirmed, and [this project does not run them](#do-you-check-against-commercial-simulators) |

### Why does the program stop with `requires a mixed-signal session`?

The netlist has an `A` element. Its digital side needs a host that drives
and reads it, so the command line refuses it with exit code 2. Run it
through the plugin or the [C interface](REFERENCE_MANUAL.md#c-interface), or
replace the bridge with a source for a run of the analog part alone.

### Can a session use adaptive time steps, or several circuits at once?

A session takes fixed steps only and refuses `ADAPTIVE_STEP=1`: the host
must be able to go back to a committed point. Several sessions can exist
side by side in one program. Two RC circuits advanced in turn through the C
interface gave 0.632105 V and 0.393462 V at 1 ms, as each gives alone
(1 − e⁻¹ and 1 − e<sup>−1/2</sup>). The caller uses each session from one
place at a time; sessions on several threads were not tested.

## Platforms and performance

### Which platforms does it run on?

The [test results](../README.md#status) cover `94cf1ba8` on macOS arm64 with GCC 16.2.0 and Apple Clang 21,
and v0.0.6 on Ubuntu 24.04 x86-64 with GCC and Clang. Regular Ubuntu CI now runs the ngspice comparison that it skipped for v0.0.6.
The table identifies runs with ngspice and OSDI. Windows and WSL 2 remain unverified.

### Does it use more than one thread?

When OpenMP is found at configure time, the AC analysis solves its
frequency points in parallel and some vector operations of large systems
run in parallel (read in the code). Apple clang builds without OpenMP. The
speed-up has not been measured.

### How fast is it?

No general benchmark has been run. [KNOWN_ISSUES](../KNOWN_ISSUES.md#analyses)
records the transients of ring oscillators of BSIM3 and BSIM4 inverters, of
chains of them that are mostly at rest and
of a 200-section RC ladder, with the commands to reproduce them. They take 0.4 to
1.0 times as long as in ngspice-47 (2026-12-26).

For a feeling of the size that is practical, these are RC ladders of
100 Ω and 10 pF sections with v0.0.1:

| Sections | Unknowns | Operating point | Transient of 1,000 steps |
| ---: | ---: | ---: | ---: |
| 50 | 52 | 0.003 s | 0.015 s |
| 200 | 202 | 0.003 s | 0.052 s |
| 800 | 802 | 0.006 s | 0.194 s |
| 3,200 | 3,202 | 0.017 s | 1.18 s |

Each is the median of five runs of the whole program after a warm-up, with
`.TRAN 1n 1u` and one saved node, on a virtual machine with two CPU cores
(2.3 GHz, Ubuntu 24.04, GCC 13.3.0, SuiteSparse 7.6.1, 2026-12-20). The
largest used 40 MiB. A ladder is an easy case: its matrix stays sparse and
linear. Transistors cost more per device, above all BSIM4 with its long
equations.

### Do I need Sparse 1.3 for noise analysis?

No. kirimaspice uses KLU for `.NOISE` as well as DC, transient and AC analyses.
The requirement for Sparse 1.3 in ngspice 47 applies to its own noise analysis.
See [why KLU is sufficient for now](notes/klu-and-sparse.md) for the RC noise comparison and when to consider another solver.

## Development and contributions

### Is the code written by AI?

Most of it is generated by AI tools. People decide the specifications, the
expected values and what is published, and approve them; the rules are in
[AI_POLICY](spec/AI_POLICY.md). Commits made with AI carry an
`Assisted-by` trailer.

### May the netlist syntax and the interfaces change?

Yes. During 0.x development the interfaces, the netlist syntax and the
output formats may change; the [release notes](../CHANGELOG.md) name the
changes. Keep the version, the commit and the netlist with a result you
want to repeat.

### Which language of a document holds?

The English one. The Japanese documents follow it, and where the two
differ, the English text holds. Reports of such a difference are welcome.

### How are the figures made?

They are SVG files. Scripts that need only the Python standard library
draw most of them, so that they can be redrawn when a result changes; the
rest are written by hand.

| Script | Draws |
| --- | --- |
| `tools/guide_figures.py` | The figures of the README, the manuals and the examples, in both languages; those with waveforms run the program |
| `tools/device_figures.py` | The figures of [Device models in pictures](DEVICE_MODELS.md); all but the symbols run the program |
| `tools/solver_figures.py` | The figures of [How the circuit solver works](SOLVER_ALGORITHMS.md) |
| `tools/progress_figure.py` | README progress and roadmap figure from the [checklist](../TODO.md) and [development plan](notes/status-plan.md) |

### Can I send a pull request?

Not yet. For now the project accepts issues and specification proposals
only ([CONTRIBUTING](../CONTRIBUTING.md)).

### May I include commercial simulator output in an issue?

No. Keep it out of issue bodies, comments and attachments: output, logs,
screenshots, waveforms and diagnostics, including anonymized excerpts,
summaries and results run by someone else. The same holds for netlists,
models and documents distributed with a commercial tool or under a
non-disclosure agreement, such as foundry model parameters. Do not run a
commercial simulator for a report, and do not ask another contributor to.

Describe the expected behaviour in your own words, with the section of the
model's specification or an analytic solution, a minimal netlist you wrote
yourself and, where it helps, the result and version of an
[open-source simulator approved for that use](OPEN_SOURCE_TOOLS.md).
If someone posts commercial simulator output, do not quote, summarize
or use it. Ask the author or the maintainers to remove it.

All four [issue forms](../.github/ISSUE_TEMPLATE/) show this policy and
require a confirmation before posting, and blank issues are disabled. These
controls do not inspect the content, and they do not cover issues opened
by a maintainer as a blank issue, through the API or the command line, or
later comments and attachments. See
[GitHub's template configuration](https://docs.github.com/en/communities/using-templates-to-encourage-useful-issues-and-pull-requests/configuring-issue-templates-for-your-repository).

### How can I help?

Report a bug with a netlist as small as you can make it, the command, what
you expected and why (a model's specification, an analytic solution, or an
[approved open-source simulator](OPEN_SOURCE_TOOLS.md) with its version),
and what you got. Reports of wrong expected values and proposals for the
documents under `docs/spec/` are
welcome too. Do not paste text from standards, papers or manuals, or
confidential information such as foundry model parameters.

### How do I report a vulnerability?

Privately, through GitHub's private vulnerability reporting, as
[SECURITY](../SECURITY.md) says.

### How is kirimaspice related to kirimasim?

[kirimasim](https://github.com/kurochan001/kirimasim) is its sister project,
a SystemVerilog simulator. A VPI bridge lets it drive and sample a fixed-step
kirimaspice session. The host can record both signal types in one FST file.
[Mixed-signal example and verification](MIXED_SIGNAL.md)

### What is the license, and may I use it at work?

Apache License 2.0 with LLVM Exceptions, which permits commercial use under
its conditions; the [LICENSE](../LICENSE) file is what counts. The files based on the BSIM4 model
code also carry ECL-2.0, and KLU and BTF, linked dynamically from the
system, are LGPL-2.1-or-later ([README](../README.md#license),
[THIRD_PARTY_NOTICES](../THIRD_PARTY_NOTICES.md)).

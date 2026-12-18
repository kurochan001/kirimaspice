# FAQ

[日本語](FAQ.ja.md) · [Project README](../README.md) · This English text is the main version; the Japanese version follows it, and where they differ, this text holds.

**Reviewed 2026-12-06** at `60c52d5`. The device integration paths were checked in the code at `bbf12e0`.
These answers describe what
kirimaspice does today; the [User Manual](USER_MANUAL.md) and the
[Reference Manual](REFERENCE_MANUAL.md) give the details,
[KNOWN_ISSUES](../KNOWN_ISSUES.md) the known problems, and the
[Glossary](GLOSSARY.md) the terms.

- [Start and inspect a run](#start-and-inspect-a-run)
- [Netlists and compatibility](#netlists-and-compatibility)
- [Results and accuracy](#results-and-accuracy)
- [Platforms and performance](#platforms-and-performance)
- [Development and contributions](#development-and-contributions)

## Start and inspect a run

### Can I use kirimaspice on my circuits now?

[v0.0.0](../CHANGELOG.md) is the first technical preview. Start with a small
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
`kirimaspice: info: kirimaspice v0.0.0 - SPICE circuit simulator`), the
commit you built, the netlist, the command line, your operating system,
compiler and SuiteSparse version.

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

### Why is my DC sweep not printed?

Without `.PRINT DC`, the program prints only a summary of a sweep.
`.PRINT DC v(out) i(V1)` prints a table of those signals, and
`--raw-out <file>` writes every value to a raw file.

## Netlists and compatibility

### Does kirimaspice read netlists written for ngspice?

It reads SPICE netlists, and where SPICE dialects differ it follows
[ngspice](GLOSSARY.md#ngspice) for scale factors, AC inputs, the sign of
source currents, the order of a nested `.DC` and `gnd`
([NETLIST_CONVENTIONS](spec/NETLIST_CONVENTIONS.md)); each of these was
checked by running ngspice-47. For `PULSE`, an omitted rise or fall time
defaults to `TSTEP`. An explicit zero gives an ideal step in kirimaspice,
while ngspice-47 uses a ramp lasting `TSTEP` (both checked on 2026-12-06).
Other differences concern the order of the analyses inside `.control`,
the fixed time step of the transient, and which device parameters the
parser reads. [Moving from ngspice](PORTING.md) and
[KNOWN_ISSUES](../KNOWN_ISSUES.md) list them.

### Does it read netlists written for HSPICE or Spectre?

Not confirmed. Where SPICE dialects differ, kirimaspice follows ngspice
([NETLIST_CONVENTIONS](spec/NETLIST_CONVENTIONS.md)). No commercial
simulator has been used to check compatibility, and none will be (see
[the answer on commercial simulators](#do-you-check-against-commercial-simulators)).

### Why is `1M` one milliohm?

As in SPICE, `M` is milli whatever its case; mega is `MEG`. In the same
way, `10MHz` is 10 mHz, and `1A` is 10⁻¹⁸ because `A` is atto
([scale factor](GLOSSARY.md#scale-factor)).

### Why is the current of my supply negative?

The current of a voltage source is positive when it flows into its `+`
terminal through the source, as in SPICE. A supply delivering current
therefore shows a negative current ([branch current](GLOSSARY.md#branch-current)).

### Why does my supply not appear in the AC result?

Only sources written with `AC` are inputs of an AC analysis. Write
`AC 1` (or `AC` alone) on the source that drives the circuit.

### Why does `Undefined BJT model` (or MOSFET, diode, JFET, MESFET) appear?

No `.MODEL` in the netlist has that name. Model names are not
case-sensitive, and the `.MODEL` may stand before or after these elements;
check the spelling and that the file with the model is read with
`.INCLUDE` or `.LIB`. For a
MOSFET with four terminals, the message names the bulk node instead of the
model ([User Manual](USER_MANUAL.md#troubleshoot)).

## Results and accuracy

### How do I know a result is right?

Compare it with an analytic solution where one exists, or with ngspice,
recording its version. The project's own [expected values](GLOSSARY.md#expected-value)
come from model specifications, analytic solutions and recorded reference
runs, never from the implementation itself. The [examples](../examples/README.md)
are netlists with analytic solutions, and CTest checks each of them: for
example an RC low-pass filter at 1 kHz (−16.072 dB, −80.96°) and an RC
charge at 1 ms (0.632105 V against 0.632121 V for an ideal step).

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
`METHOD` or setting it to `auto` on this path selects among BE, BDF2 and BDF3
up to `MAXORD`.

### Does every device use the method I select with `METHOD`?

No. `METHOD` selects a formula for the solver. Each model determines which terms use it. For example, `METHOD=gear3`
uses BDF3 after startup for the gate overlaps of level-1 and level-3 MOSFETs.
Neither model adds intrinsic gate capacitance from `TOX`. If changing methods
has little effect on a waveform, first check [which capacitances and charges
the model includes](TRANSIENT_ANALYSIS.md#device-model-limits).

### Is the time step adaptive?

Not by default: the program steps by `tstep`, or by `tmax` when it is
shorter, and onto the corners of the sources
([TRANSIENT_ANALYSIS](TRANSIENT_ANALYSIS.md)). With
`.OPTIONS ADAPTIVE_STEP=1` it chooses each step from the
[LTE](GLOSSARY.md#lte), up to `tmax`; give a `tmax` longer than `tstep`
to let the step grow. Which of the two is the default waits for a
comparison with ngspice-47.

### Do you check against commercial simulators?

No. The project does not hold licenses for commercial SPICE simulators
such as HSPICE (Synopsys) or Spectre (Cadence). kirimaspice has not been
verified with them, and they will not be run or compared for this project.
Their output, logs, waveforms and diagnostics are also kept out of test
expectations and of decisions on the implementation; keeping such results
private does not by itself make their use permitted. Expected values come
from model specifications, analytic solutions and open-source simulators
run with a recorded version, such as ngspice.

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
([KNOWN_ISSUES](../KNOWN_ISSUES.md#tests)). At `9cd3e40`, each compiler job
skipped one of 1,808 tests. The [nightly job](https://github.com/kurochan001/kirimaspice/actions/runs/50168108329) with ngspice 42 passed all of them.

## Platforms and performance

### Which platforms does it run on?

At commit `60c52d5` it was built and tested on macOS 27.2.1 (arm64) with
GCC 16.2.0, and in CI on Ubuntu 24.04 (x86-64) with GCC 13.3.0 and clang
18.1.3. Homebrew's clang 23.1.4 and Apple clang 21.0.0 gave the same test
results on 2026-11-14; with this commit they are not confirmed (build
with `CMAKE_CXX_COMPILER` set to each and run CTest to check). Windows is
not tested.

### Does it use more than one thread?

When OpenMP is found at configure time, the AC analysis solves its
frequency points in parallel and some vector operations of large systems
run in parallel (read in the code). Apple clang builds without OpenMP. The
speed-up has not been measured.

### How fast is it?

No general benchmark has been run. [KNOWN_ISSUES](../KNOWN_ISSUES.md#analyses)
records one measured case, the transient of a 200-section RC ladder, which
kirimaspice runs more slowly than ngspice-47, with the commands to
reproduce it.

## Development and contributions

### Is the code written by AI?

Most of it is generated by AI tools. People decide the specifications, the
expected values and what is published, and approve them; the rules are in
[AI_POLICY](spec/AI_POLICY.md). Commits made with AI carry an
`Assisted-by` trailer.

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
yourself and, where it helps, the result of an open-source simulator with
its version. If such material is posted, do not quote, summarize or use
it; ask its author or the maintainers to remove it.

All four [issue forms](../.github/ISSUE_TEMPLATE/) show this policy and
require a confirmation before posting, and blank issues are disabled. These
controls do not inspect the content, and they do not cover issues opened
by a maintainer as a blank issue, through the API or the command line, or
later comments and attachments. See
[GitHub's template configuration](https://docs.github.com/en/communities/using-templates-to-encourage-useful-issues-and-pull-requests/configuring-issue-templates-for-your-repository).

### How can I help?

Report a bug with a netlist as small as you can make it, the command, what
you expected and why (a model's specification, an analytic solution, or an
open-source simulator with its version), and what you got. Reports of wrong
expected values and proposals for the documents under `docs/spec/` are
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

### What is the license?

Apache License 2.0 with LLVM Exceptions. The files based on the BSIM4 model
code also carry ECL-2.0, and KLU and BTF, linked dynamically from the
system, are LGPL-2.1-or-later ([README](../README.md#license),
[THIRD_PARTY_NOTICES](../THIRD_PARTY_NOTICES.md)).

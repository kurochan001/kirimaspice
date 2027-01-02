# kirimaspice

We use AI to assist development. People decide specifications and acceptance. [AI policy](AI_POLICY.md)

[日本語](README.ja.md)

[Documentation guide](docs/README.md) · [User manual](docs/USER_MANUAL.md) · [Reference manual](docs/REFERENCE_MANUAL.md) · [How the circuit solver works](docs/SOLVER_ALGORITHMS.md) · [Examples](examples/README.md) · [Device models](docs/DEVICE_MODELS.md) · [Glossary](docs/GLOSSARY.md) · [A history of electronic circuit simulation](docs/CIRCUIT_SIMULATION_HISTORY.md) · [FAQ](docs/FAQ.md) · [Known issues](KNOWN_ISSUES.md) · [Contributing](CONTRIBUTING.md) · [Third-party notices](THIRD_PARTY_NOTICES.md)

[![CI](https://github.com/kurochan001/kirimaspice/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/kurochan001/kirimaspice/actions/workflows/ci.yml?query=branch%3Amain)
[![Nightly](https://github.com/kurochan001/kirimaspice/actions/workflows/nightly.yml/badge.svg?branch=main)](https://github.com/kurochan001/kirimaspice/actions/workflows/nightly.yml?query=branch%3Amain)
[![C++26](https://img.shields.io/badge/C%2B%2B-26-00599C?logo=cplusplus&logoColor=white)](#building)
[![Linux](https://img.shields.io/badge/OS-Linux-FCC624?logo=linux&logoColor=black)](#building)
[![macOS](https://img.shields.io/badge/OS-macOS-000000?logo=apple&logoColor=white)](#building)
[![License: Apache-2.0 WITH LLVM-exception](https://img.shields.io/badge/license-Apache--2.0%20WITH%20LLVM--exception-blue)](LICENSE)

### Use of commercial simulators and other commercial EDA tools

Commercial software licenses may restrict reverse engineering, use of a product to develop competing products, and publication of comparisons and evaluation results.

To avoid license violations, keep development independent and make verification reproducible, this project prohibits the following activities regardless of the license terms of any individual product.

- Running commercial simulators or other commercial electronic design automation (EDA) tools for the purpose of development, investigation, comparison, or verification within this project
- Comparing behavior, performance or results with those of these products
- Reverse engineering these products or investigating how they work internally
- Asking a third party to perform any of the above activities
- Using or posting output or diagnostics from these products

This prohibition also covers third-party results, anonymized excerpts and summaries. Sharing this material through file attachments or external links is also prohibited.

Base implementation and verification on published standards and specifications, minimal examples you create to reproduce the behavior, analytical solutions, independent reference models and [open-source tools approved by the project](docs/OPEN_SOURCE_TOOLS.md).

## Project overview

kirimaspice is an open-source SPICE circuit simulator in early development,
and a sister project of [kirimasim](https://github.com/kurochan001/kirimasim),
the SystemVerilog simulator. It reads a SPICE netlist, runs operating-point,
DC-sweep, transient, AC, noise, transfer-function and sensitivity analyses,
and writes the results as SPICE3 raw files, CSV or WAV. Build from source on Linux or macOS.
Check the [known limitations](KNOWN_ISSUES.md) before using a result for a design decision.

**Upgrading to [v0.0.6](https://github.com/kurochan001/kirimaspice/releases/tag/v0.0.6).** SSF output has been removed.
Use `--raw-binary-out waves.raw` for waveforms. The `-o` option sets the base name for CSV and Touchstone.
[Migration guide](docs/notes/ssf-migration.md) · [Release notes](CHANGELOG.md)

**Experimental Verilog-A support through [OSDI 0.5](docs/notes/verilog-a-osdi-plan.md#run).**
Compile models externally with OpenVAF and load a trusted native library with `--osdi`.
OSDI and [HDF5 output](docs/notes/hdf5-output.md) are [optional build features](#building).

Use [`.PSS`](docs/PERIODIC_ANALYSIS.md) for driven circuits of known period. AC sweeps now save complex voltages
and currents in raw files. Hosts can check the `hello` reply for [`retryStep/1`](docs/RUN_CONTROL.md#retrying-a-transient-step-that-did-not-converge)
to retry a failed transient step after changing solver settings.

AI tools generated most of the code. People are
responsible for the specifications, the tests and the review, under the
[AI policy](docs/spec/AI_POLICY.md).

![A netlist goes into the program kirimaspice, which parses it, stamps the devices into a matrix and solves with Newton's method and KLU; results go to standard output, raw, AC CSV and WAV files. Below, a host program drives kirimaspice_c through the C interface, one point at a time.](docs/figures/overview.svg)

There are two ways in. The program `kirimaspice` takes a netlist and writes
results and files. The shared library `kirimaspice_c` lets another program,
such as the SystemVerilog simulator kirimasim, advance a transient one
point at a time.

| You want to | Go to |
| --- | --- |
| build it and run a first circuit | [Building](#building), [Running](#running) |
| check that your elements and analyses are there | [What it handles](#what-it-handles) |
| learn from small circuits with known answers | [Examples](examples/README.md) |
| trace the origins of SPICE and Spectre and find key references | [A history of electronic circuit simulation](docs/CIRCUIT_SIMULATION_HISTORY.md) · [Books and papers](docs/CIRCUIT_SIMULATION_HISTORY.md#reading) |
| choose a transistor model and see what its parameters do | [Device models in pictures](docs/DEVICE_MODELS.md) |
| try a trusted compiled Verilog-A model | [OSDI divider](docs/notes/verilog-a-osdi-plan.md#run) (experimental) |
| choose between it and another simulator | [Compared with other SPICE simulators](#compared-with-other-spice-simulators) |
| bring a netlist from ngspice | [Moving from ngspice](docs/PORTING.md) |
| solve a problem with a run | [FAQ](docs/FAQ.md), [Troubleshoot](docs/USER_MANUAL.md#troubleshoot) |
| know what is wrong or missing | [KNOWN_ISSUES](KNOWN_ISSUES.md) |

## Status

![Progress by area, verified mixed-signal milestones M1–M5 and completion status for each roadmap step.](docs/figures/development-progress.svg)

Each block in the upper chart represents one TODO item. Filled blocks are complete and outlined blocks are open. [Development tasks](TODO.md) · [Development roadmap](#development-roadmap) · [Mixed-signal milestones](docs/MIXED_SIGNAL.md#verification-results)

On 2027-01-01 the default C++26 build of `7c84adfe` passed all 2,576 tests on macOS arm64.
The OSDI and HDF5 result below is from the earlier build of `94cf1ba8` on 2026-12-31.
The [C++26 migration checks](docs/DEVELOPMENT.md#compare-standards) passed all 2,576 cases in both C++23 and C++26.
The older regular Ubuntu runs skipped the one test that needs ngspice. Regular CI now installs it.

| CTest run | Registered | Passed | Failed | Skipped | Disabled |
| --- | ---: | ---: | ---: | ---: | ---: |
| macOS arm64, GCC 16.2.0, ngspice 47, C++26 default (`7c84adfe`, local) | 2,576 | 2,576 | 0 | 0 | 0 |
| Debian 13 x86-64, GCC 14.2, ngspice 44.2, C++26 default (`0a939818`, local) | 2,576 | 2,576 | 0 | 0 | 0 |
| Debian 13 x86-64, GCC 14.2, ngspice 44.2, C++23 (`0a939818`, local) | 2,576 | 2,576 | 0 | 0 | 0 |
| macOS arm64, GCC 16.2.0, ngspice 47 (`94cf1ba8`, local) | 2,575 | 2,575 | 0 | 0 | 0 |
| macOS arm64, Apple Clang 21, ngspice 47, OSDI and HDF5 (`94cf1ba8`, local) | 2,583 | 2,583 | 0 | 0 | 0 |
| macOS arm64, GCC 16.2.0, ngspice 47 (v0.0.6, local) | 2,575 | 2,575 | 0 | 0 | 0 |
| Ubuntu 24.04, GCC or Clang, per job ([v0.0.6](https://github.com/kurochan001/kirimaspice/actions/runs/52874111165)) | 2,575 | 2,574 | 0 | 1 | 0 |
| Ubuntu 24.04, GCC, ngspice 42 ([`85872dd4`, Nightly](https://github.com/kurochan001/kirimaspice/actions/runs/52863306782)) | 2,575 | 2,575 | 0 | 0 | 0 |
| Ubuntu 24.04, GCC, ngspice 42, OSDI ([`94d725ff`, suite](https://github.com/kurochan001/kirimaspice/actions/runs/52749882765)) | 2,583 | 2,583 | 0 | 0 | 0 |
| Ubuntu 24.04, GCC or Clang, per job ([v0.0.5](https://github.com/kurochan001/kirimaspice/actions/runs/52318526316)) | 2,554 | 2,553 | 0 | 1 | 0 |
| Ubuntu 24.04, GCC or Clang, per job ([v0.0.3](https://github.com/kurochan001/kirimaspice/actions/runs/51963581216)) | 2,424 | 2,423 | 0 | 1 | 0 |
| Ubuntu 24.04, GCC, ngspice 42 ([v0.0.3, nightly](https://github.com/kurochan001/kirimaspice/actions/runs/52013331292)) | 2,424 | 2,424 | 0 | 0 | 0 |
| Debian 13, GCC 14.2, ngspice 44.2 (`13e1dbe`, local) | 1,809 | 1,809 | 0 | 0 | 0 |

The six diode and BJT tests run with the project's own model cards. The
three-stage BSIM4 inverter test checks all three outputs against the stored
ngspice-47 waveforms with a 50 mV limit.
[Reference errors and known issues](KNOWN_ISSUES.md#tests)

The C++ and C APIs let a host advance a fixed-step transient, commit a
point or roll back to it. Mixed-signal runs with kirimasim verified
real-valued voltage drives, bidirectional GPIO and analog and digital
signals in one FST file.
[Embedding guide](docs/USER_MANUAL.md#embed-a-transient-session) · [Mixed-signal connections, timing and results](docs/MIXED_SIGNAL.md)

## Development roadmap

**8 of 8 steps complete** on `main` · 2026-12-30

[Development plan](docs/notes/status-plan.md) **6 of 6 complete** · [OSDI support](docs/notes/verilog-a-osdi-plan.md) **2 of 2 stages verified** (tracked separately)

| # | Task | Progress and result |
| ---: | --- | --- |
| 1 | [Default time step](docs/notes/status-plan.md#step) | **✓ Done** · Fixed steps remain the default. Set `ADAPTIVE_STEP=1` to use adaptive steps. |
| 2 | [SCR and TRIAC operating points](docs/notes/status-plan.md#devices) | **✓ Done** · The model covers the transition below the holding current and commits the latch on acceptance. |
| 3 | [Transient performance](docs/notes/status-plan.md#performance) | **✓ Evaluated** · Sharing integration coefficients slowed the BSIM4 ring and the RC ladder, so we kept the existing implementation. |
| 4 | [Split large files](docs/notes/status-plan.md#files) | **✓ Done** · We split five files by responsibility. Tests and representative circuit outputs agree. |
| 5 | [OSDI module and DC analysis](docs/notes/status-plan.md#osdi-dc) | **✓ Verified** · M0–M3 confirmed the 1.65 V divider output and a diode DC sweep. |
| 6 | [Periodic steady-state analysis (PSS)](docs/notes/status-plan.md#pss) | **✓ Done** · [`.PSS`](docs/PERIODIC_ANALYSIS.md) saves one verified period of a driven circuit with a known period. |
| 7 | [HDF5 output](docs/notes/status-plan.md#hdf5) | **✓ Done** · [Optional HDF5 archives](docs/notes/hdf5-output.md) preserve double precision and support partial reads. |
| 8 | [Extend OSDI support](docs/notes/status-plan.md#osdi-more) | **✓ Verified** · M4–M7 covered AC, transient analysis and session rollback. BSIM-CMG 112.1.0 matched ngspice 47 in DC, AC, transient and noise spectrum tests. |

We verified both OSDI stages on macOS arm64 and [Linux x86-64](docs/notes/verilog-a-osdi-plan.md#linux-x86-64-verification).

[v0.0.6 release notes](CHANGELOG.md) · [Known issues](KNOWN_ISSUES.md)

## What it handles

The parser accepts these elements:

| Letter | Element |
| --- | --- |
| `A` | Mixed-signal bridge (`adc_bridge`, `dac_bridge`) for a transient session driven by a host program; the CLI stops with an input error |
| `R`, `C`, `L` | Resistor, capacitor, inductor |
| `K` | Mutual inductance |
| `V`, `I` | Independent voltage and current sources |
| `E`, `F`, `G`, `H` | Controlled sources (VCVS, CCCS, VCCS, CCVS) |
| `B` | Behavioral source |
| `D` | Diode |
| `Q` | Bipolar transistor (NPN, PNP) |
| `M` | MOSFET and related devices, chosen by the model's `LEVEL` (below) |
| `Z` | MESFET (`NMF`, `PMF`) |
| `J` | JFET (`NJF`, `PJF`; levels 1 and 2) |
| `S`, `W` | Switches controlled by a voltage or a current |
| `S` with three nodes, `Y` | SCR, TRIAC |
| `T`, `O` | Lossless and lossy transmission lines |
| `N` | Compiled Verilog-A model from a trusted [OSDI 0.5 library](docs/notes/verilog-a-osdi-plan.md#run) selected with `--osdi` (experimental, off by default) |
| `X` | Subcircuit instance |

For `M`, the `LEVEL` of the `.model` selects the model: 1 (default), 3,
8 or 49 (BSIM3), 14 or 54 (BSIM4), 10 (SiC MOSFET), 11 (GaN
HEMT), 12 (FinFET), 20 (a simple VDMOS) and 21 (IGBT); a `.model` of type `VDMOS`
is the power MOSFET of ngspice and LTspice. How complete each model is
varies; each has its own tests.
[Device models in pictures](docs/DEVICE_MODELS.md) compares their curves and helps to choose one.

The CLI runs operating-point, DC sweep (including nested sweeps), transient
and AC analyses. It runs the operating point when the netlist has no
analysis line. With both `.OP` and `.DC`, it runs both. `.FOUR` computes
harmonics after a transient, `.MEASURE` measures the waveforms of a transient, a DC sweep or AC,
a `.TEMP` list repeats the analyses at each temperature, and `.STEP PARAM`
repeats them at each value of a parameter.

Directives such as `.MODEL`, `.PARAM` and `.SUBCKT` define the circuit.
The CLI also runs `.TF`, `.SENS`, `.NOISE`, `.DISTO`, `.PZ` and S-parameter analysis (`.SP`).
Run [`.PSS`](docs/PERIODIC_ANALYSIS.md) on its own to save one steady-state period of a driven circuit.
`.MC` repeats the analyses with random part values and gives the statistics of the results,
`.WCASE` gives their limits, and `.OPTIMIZE` searches for the part values that give a wanted result.
A `.control` block runs analyses in loops and conditions, changes the circuit between them (`alter`, `alterparam`),
computes with their results (`let p = v(a)*i(V1)`, `if vecmax(p) > 1`), makes spectra of them (`fft`), and writes them to text tables (`wrdata`) and raw files (`write`).
The CLI names a directive that it skips, such as `.PLOT`, in a warning. See the [directive reference](docs/REFERENCE_MANUAL.md#directives)
and the [list of library analyses](docs/ARCHITECTURE.md#other-analyses-in-the-library).

Voltage and current sources accept DC and AC inputs and the `PULSE`, `SIN`, `EXP`,
`PWL`, `SFFM`, `AM`, `TRNOISE` and `TRRANDOM` waveforms. The linear solver is KLU from SuiteSparse.

## Compared with other SPICE simulators

These tables compare SPICE simulators that are free to use. The kirimaspice
column describes v0.0.6. See the [release notes](CHANGELOG.md)
for differences from [v0.0.5](https://github.com/kurochan001/kirimaspice/releases/tag/v0.0.5).
The other columns summarize the sources below, including older manuals where noted.
"Not confirmed" means support is unknown. A shared directive or
model name does not guarantee the same defaults or results.

| If you need | Look first at | Why |
| --- | --- | --- |
| A schematic editor and a waveform window | LTspice, QSPICE | Both include an editor and viewer. For ngspice, KiCad and Qucs-S provide schematic entry. |
| A mature open-source simulator with many device models | ngspice | BSIM3, BSIM4, SOI and HiSIM models, and Verilog-A through OSDI |
| Very large circuits on a cluster | Xyce | Built for parallel computers with MPI |
| A SystemVerilog simulator and SPICE on one time axis | kirimaspice with [kirimasim](https://github.com/kurochan001/kirimasim) | [kirimasim-ams](https://github.com/kurochan001/kirimasim-ams) connects the two via VPI. kirimasim writes both waveforms to one FST file. |
| To follow how a SPICE simulator solves a circuit | kirimaspice | [How the circuit solver works](docs/SOLVER_ALGORITHMS.md) goes from a netlist to one point on a waveform |
| A result for a design decision today | A simulator you have already verified | kirimaspice is at an early stage: read [KNOWN_ISSUES](KNOWN_ISSUES.md) |

### Project and use

| | kirimaspice | ngspice | Xyce | LTspice | QSPICE | Spice3 | SPICE2 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Developer | The kirimaspice Authors | ngspice contributors | Sandia National Laboratories | Analog Devices (first Linear Technology) | Qorvo | UC Berkeley | UC Berkeley |
| Since | 2026-11-14 | 1999 | 1999; open source since 6.0 (2013) | 1999 | 2023 | 1985 (3A1) | 1975 |
| Release checked | [v0.0.6](https://github.com/kurochan001/kirimaspice/releases/tag/v0.0.6) | 47 (August 2026) | 7.10 (2025) | 26.2.1 (Windows x64, macOS), 26.0.2 (Windows 11 ARM64) | Not confirmed | 3f5 | 2G6 (1983) |
| Development | Active, early stage | Active | Active | Active | Active | Historical release | Ended; 2G6 was the last FORTRAN version |
| Language | C++23 by default in v0.0.6 | C | C++ | Not confirmed | Not confirmed | C | FORTRAN |
| License | Apache-2.0 WITH LLVM-exception | Modified BSD; some files differ | GPL-3.0-or-later | Freeware, closed source | Freeware, closed source; free for commercial use | BSD (today) | Public domain |
| Operating systems | Linux, macOS; Windows not tested | Linux, Windows, macOS, BSD | Windows 11 (serial only), RHEL 8 and 9, macOS | Windows, macOS | Windows 10 (64-bit) and 11 | UNIX, MS-DOS | UNIX, VMS |
| Interface | Command line (batch); C and C++ API for a transient session; Python tools | Command line, interactive or batch; shared library | Command line; C and Python interfaces | Schematic editor and waveform viewer | Schematic editor and waveform viewer | Command line with X Window plots | Text netlist in, line-printer listing out |
| Mixed-signal | kirimasim via VPI and the fixed-step C API (host required for `A` bridges) | XSPICE digital models; Verilog or VHDL through `d_cosim` | `U` digital devices, external coupling via Python or VPI | Ideal logic gates (`A` devices) | Verilog and C++ blocks | Not confirmed | Not confirmed |
| Published test results or suites | [Test results by build](#status) and [test suite](tests/) | Regression circuits, run by `make check` | Regression suite published separately | Not confirmed | Not confirmed | Not confirmed | Not confirmed |
| Build from source | CMake and Ninja | `configure` and `make` | CMake (Autotools deprecated in 7.10) | No source; installer | No source; installer | Not confirmed | Not confirmed |
| Focus | Mixed-signal with kirimasim; documents that follow the solver step by step | General purpose; runs behind KiCad and Qucs-S | Large circuits on parallel computers (MPI) | Analog circuits, with Analog Devices' models | Power and analog circuits | Base of ngspice | The version that made SPICE widely used |

### Analyses

| | kirimaspice | ngspice | Xyce | LTspice | QSPICE | Spice3 | SPICE2 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Operating point | Yes | Yes | Yes | Yes | Yes | Yes | Yes |
| DC sweep | Yes, up to 2 nested; of sources, resistors, the temperature and parameters | Up to two nested sweeps of sources, resistors or temperature | Multiple sources, most device parameters, temperature | Yes, up to 3 sources | Yes | Yes, up to 2 nested sources | Up to two nested sources |
| Transient | Yes | Yes | Yes | Yes | Yes | Yes | Yes |
| Initial conditions | [`.IC`, `UIC`](docs/TRANSIENT_ANALYSIS.md#initial-conditions), `.NODESET` for DC guesses | `.IC`, `UIC`, `.NODESET` | `.IC`, `UIC` or `NOOP`, `.NODESET` | `.IC`, `UIC`, `.NODESET` | `.IC`, `UIC` | `.IC`, `UIC`, `.NODESET` | `.IC`, `UIC`, `.NODESET` |
| Small-signal AC | Yes | Yes | Yes | Yes | Yes | Yes | Yes |
| Noise over frequency | `.NOISE` (device noise) | `.NOISE` with Sparse 1.3 | Yes | Yes | `.NOISE` | Yes | Yes |
| Noise and random stimuli in a transient | Explicit sources only (`TRNOISE`, `TRRANDOM`) | `TRNOISE` and `TRRANDOM` sources | Not confirmed | Not confirmed | Yes, for linear circuits | Not confirmed | Not confirmed |
| Transfer function (`.TF`) | Yes | Yes | Not confirmed | Yes | Not confirmed | Yes | Yes |
| Sensitivity (`.SENS`) | DC and AC | DC and AC | DC, AC and transient | Not confirmed | Not confirmed | DC and AC | DC |
| Poles and zeros (`.PZ`) | Yes, excluding transmission lines | Yes, excluding transmission lines | Not confirmed | Not confirmed | Not confirmed | Yes, excluding transmission lines | Not confirmed |
| Small-signal distortion (`.DISTO`) | Yes | Yes | Not confirmed | Not confirmed | Not confirmed | Yes | Yes |
| Harmonics and spectrum of a transient | `.FOUR`; [`fourier` and `fft`](docs/FAQ.md#how-do-i-get-the-spectrum-of-a-waveform) in a `.control` block | `.FOUR`; `fourier` and `fft` in a `.control` script | `.FOUR`, `.FFT` | `.FOUR` and viewer FFT | `.FOUR` and viewer FFT | `.FOUR` and interactive `fourier` | `.FOUR` |
| S-parameter analysis | `.SP` (no noise parameters) | `.SP` with optional noise analysis | `.LIN` | `.NET` | `.NET` | Not confirmed | Not confirmed |
| Periodic steady state (PSS) | [`.PSS` and C++ API](docs/PERIODIC_ANALYSIS.md) for driven circuits of known period | `.PSS` (experimental shooting method for autonomous circuits) | Harmonic balance (`.HB`) | Not confirmed | Not confirmed | Not confirmed | Not confirmed |
| Parameter sweep | `.STEP PARAM`, one line; `.DC PARAM`; loop in a `.control` block | Loop in a `.control` script | `.STEP` | `.STEP` | `.STEP` | `alter` in a loop | Not confirmed |
| Temperature sweep | `.TEMP` with a list, `.DC TEMP` | `.DC TEMP` | `.STEP TEMP`, `.DC TEMP` | `.TEMP`, `.STEP TEMP` | Yes | Not confirmed | `.TEMP` |
| Monte Carlo | [`.MC`](docs/FAQ.md#how-do-i-run-a-monte-carlo-analysis) | Loop in a `.control` script | `.SAMPLING` | `.STEP` with `mc()` | `.STEP` with `Random()` or `Gauss()` | Not confirmed | Not confirmed |
| Random seeds | `.MC … SEED=n` (positive n), `.OPTIONS SEED` for random sources, `setseed` in `.control` | `setseed` | `SEED` for sampling, overridden by `-randseed` | Repeatable MC sequences, optional clock reseeding | `.OPTION SEED=n` or `SEEDCLOCK` | Not confirmed | Not confirmed |
| Worst-case analysis | [`.WCASE`](docs/REFERENCE_MANUAL.md#worst-case-and-optimization) checks every combination of low, nominal and high values for up to 10 parameters | Enumerate cases with nested `.control` loops | List cases in a table for `.STEP DATA=` | `.STEP` with user-defined functions | `.STEP` with user-defined functions | Not confirmed | Not confirmed |
| Parameter optimization | [`.OPTIMIZE`](docs/REFERENCE_MANUAL.md#worst-case-and-optimization) searches locally within bounds for a minimum, maximum or target | External optimizer such as ASCO | `.MEASURE … ERROR` supplies an error to an external optimizer | Not confirmed | Not confirmed | Not confirmed | Not confirmed |
| Measurements | `.MEASURE` for DC sweeps, transient and AC. The `meas` command also accepts SP | `.MEAS` | `.MEASURE` for DC, transient, AC, noise and FFT | `.MEAS` for AC, DC, OP, transient, TF and noise | `.MEAS` | Not confirmed | Not confirmed |

For two components, `.WCASE` checks nine combinations. Applying the cited LTspice
method to the same two components checks the four corners and the nominal pair.
Both can miss a peak between the sampled values. If a netlist contains a
`.control` block, kirimaspice warns and skips `.MC`, `.WCASE` and `.OPTIMIZE`.

### Device models

| | kirimaspice | ngspice | Xyce | LTspice | QSPICE | Spice3 | SPICE2 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| MOSFET | Levels 1 and 3, BSIM3v3.3, BSIM4 4.8.3 | Levels 1–6 and 9, BSIM3, BSIM4, BSIMSOI, HiSIM2, HiSIM_HV | Most of Spice3's models, the BSIM family, PSP | Levels 1–3, BSIM3, BSIM4, BSIMSOI, EKV (IV guide) | MOS3 and BSIM3 (user examples) | Levels 1–6, with BSIM1 and BSIM2 | Levels 1–3 |
| FinFET | Simplified model (`LEVEL=12`) or BSIM-CMG 112.1.0 through optional OSDI | BSIM-CMG through OSDI | BSIM-CMG | Not confirmed | Not confirmed | No | No |
| Verilog-A models | Experimental [OSDI 0.5](docs/notes/verilog-a-osdi-plan.md#run) for OP, DC, AC, transient and noise analysis | Compiled by OpenVAF, loaded through OSDI | Converted to C++ by ADMS | Not confirmed | Not confirmed | No | No |
| Power devices | VDMOS, IGBT, SiC MOSFET, GaN HEMT, SCR, TRIAC | VDMOS | VDMOS (`LEVEL=18`) | VDMOS, IGBT | SiC and GaN transistors, vertical MOSFET | Not confirmed | Not confirmed |
| Device self-heating (examples) | Diodes and VDMOS with [`THERMAL`](docs/REFERENCE_MANUAL.md#self-heating-of-power-devices) | Diodes, VDMOS, VBIC | MEXTRAM (`LEVEL=505`) | Not confirmed | Not confirmed | Not confirmed | Not confirmed |
| Bipolar transistor | Gummel–Poon | Gummel–Poon, VBIC, HICUM | Spice3's model, VBIC, HICUM, FBH | Modified Gummel–Poon, VBIC | Not confirmed | Gummel–Poon | Modified Gummel–Poon |
| JFET and MESFET | Both (`J` levels 1 and 2, `Z` Statz) | Both | Both | Both | JFET; MESFET not confirmed | Both | JFET |
| Transmission lines | Lossless `T`, lossy `O` | `T`, `O`, `Y`, coupled `P`, RC line `U` | `T`, `O` (use the lumped `YTRANSLINE` approximation for small-signal AC) | `T`, `O`, RC line `U` | Not confirmed | `T`, `O`, RC line `U` | Lossless `T` |
| Switches | [`S`, `W`](docs/FAQ.md#how-do-i-write-a-switch) | `S`, `W` | `S`, `W` and expression-controlled `S` | `S`, `W` | Voltage-controlled switch | `SW`, `CSW` models | Not confirmed |
| Behavioral and polynomial sources | `B`, `POLY` of `E`, `F`, `G`, `H` | `B`, `POLY` via XSPICE | `B`, `POLY` | `B` | `B` | `B` | `POLY` on `E`, `F`, `G`, `H` |

**Check `LEVEL` when moving a model card.** For example,
`LEVEL=10` on a MOSFET selects a SiC MOSFET in kirimaspice and B4SOI in
ngspice 47. Check the [device parameters](docs/REFERENCE_MANUAL.md#models)
before comparing waveforms.

### Numerical methods

| | kirimaspice | ngspice | Xyce | LTspice | QSPICE | Spice3 | SPICE2 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Integration | Trapezoidal (fixed-step default), backward Euler, BDF2, BDF3, NDF2, TR-BDF2 | Trapezoidal (default), backward Euler, Gear orders 2–6 | Backward Euler and trapezoidal (automatic by default), Gear 2 | Trapezoidal (default in 26), modified trapezoidal, Gear | Trapezoidal (default), backward Euler, Gear | Trapezoidal (default), Gear | Trapezoidal (default), Gear orders 2–6 |
| Time step | Fixed grid by default, shorter steps at breakpoints and on retries. `ADAPTIVE_STEP=1` uses local truncation error | Adaptive, limited by `TMAX` | Local truncation error by default, Newton iteration count with `ERROPTION=1` | Adaptive, limited by `dTmax` | Chosen from the error | Variable, limited by `TMAX` | Truncation error by default, iteration count with `LVLTIM=1` for orders 1–2 |
| `TSTEP` in `.TRAN TSTEP TSTOP …` | [Nominal grid or requested initial step](docs/TRANSIENT_ANALYSIS.md#time-and-the-command-line) | Suggested step, also used to set the default `TMAX` | Used to compute the initial step | Initial step estimate (IV guide) | Ignored in Berkeley syntax, use `MAXSTEP` to set a ceiling | Print interval or suggested step | Print interval or suggested step |
| Linear solver | [KLU](docs/notes/klu-and-sparse.md) | Sparse 1.3 (default), KLU (excludes `.NOISE`) | KLU, KSparse, AztecOO, Belos, optional SuperLU and ShyLU | Its own sparse solver, Normal or Alternate | Not confirmed | Sparse 1.3 | Not confirmed |
| Operating-point convergence aids | Automatic Gmin stepping, source stepping, then pseudo-transient | Gmin and source stepping, optional `optran` | Gmin and source stepping, MOSFET continuation, pseudo-transient | Gmin and source stepping, damped pseudo-transient | Gmin and source stepping, pseudo-transient | Not confirmed | Source stepping |
| Parallel work | OpenMP for AC and `.DISTO` frequencies, `.MC` runs, `.WCASE` cases and some vector operations | OpenMP for selected BSIM3, BSIM4 and B4SOI versions | MPI (linear solves with KLU, KSparse or SuperLU remain serial) | CPU threads (`.OPTIONS THREADS=n`) | Not confirmed | Not confirmed | Not confirmed |

For example, `.tran 1u 10m 0 100u` in kirimaspice requests a 1 µs grid by
default. With `ADAPTIVE_STEP=1` it requests a 1 µs initial step and a 100 µs
ceiling. With `METHOD=auto`, adaptive steps use backward Euler and BDF2 by
default. `MAXORD=3` also allows BDF3. Some [device terms](docs/TRANSIENT_ANALYSIS.md#device-model-limits)
use their own integration rule.

These tables do not compare speed. See [How fast is it?](docs/FAQ.md#how-fast-is-it)

### Input and output

| | kirimaspice | ngspice | Xyce | LTspice | QSPICE | Spice3 | SPICE2 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Netlist and model import | Follows ngspice where dialects differ; reads [many forms of LTspice](docs/PORTING.md#netlists-written-for-ltspice); others not confirmed | Modes for PSPICE, LTspice and HSPICE | XDM translates PSpice, HSPICE and a subset of Spectre | Third-party `.MODEL` and `.SUBCKT` files | SPICE netlists and other makers' models | SPICE2 | — |
| Output files | SPICE3 raw (ASCII, binary), WAV, CSV (AC, `.DISTO`, `.MC`), Touchstone, text tables, optional HDF5 | Raw, text tables, WAV | `.prn` text, CSV, raw (ASCII, binary) | Raw (binary, ASCII), WAV | `.qraw`, export at equal time steps | Raw (ASCII, binary) | Printed listing |
| Touchstone export | `.SP` writes `.sNp` (v1 for a common Z0, v2.0 for differing Z0) | `wrs2p` (two ports, v1) | `.LIN` (v1 or v2) | Not confirmed | Not confirmed | Not confirmed | Not confirmed |
| Viewing a waveform | Plot with the [Python tools](docs/USER_MANUAL.md#use-the-python-tools) or follow signals between waveforms and the schematic in VS Code | Built-in plots, `pyplot` with matplotlib | Other programs | Built-in viewer | Built-in viewer | nutmeg | Line-printer plots |
| Signal selection | `.SAVE` for raw files, `.PROBE` for extra currents | `.SAVE`, `.PROBE` | `.PRINT` (`.SAVE` writes bias conditions) | `.SAVE` | `.SAVE` | `.SAVE` | `.PRINT`, `.PLOT` |
| Creating and editing schematics | The development build of kirimasim-vscode generates a schematic from the netlist and lets you edit the netlist from the diagram | With KiCad, Qucs-S or XSCHEM | With gEDA or Qucs-S | Built-in editor | Built-in editor | Not confirmed | No |
| VS Code integration examples | [kirimasim-vscode development build](https://github.com/kurochan001/kirimasim-vscode/blob/b90b03bb928c083525f82abb595570416c47c4bf/README.md#spice-versions) runs netlists and lets you pause a transient, change settings and resume | [DSpice](https://marketplace.visualstudio.com/items?itemName=DSpice-VSCode.dspice-circuit-simulator) for schematic entry, simulation and waveform viewing | Not confirmed | [LTspice for VSCode](https://marketplace.visualstudio.com/items?itemName=whyfz399.vscode-ltspice) for netlist syntax highlighting | Not confirmed | Not confirmed | Not confirmed |
| Automation | Python tools, a subset of `.control` commands, [control over stdio](docs/RUN_CONTROL.md) | `.control` scripts, shared library | C and Python interfaces | Batch mode of the command line | Command line, Python | Commands of nutmeg | Not confirmed |
| Resuming a transient | [Pause and resume](docs/RUN_CONTROL.md) in the same process, [commit and rollback](docs/USER_MANUAL.md#embed-a-transient-session) in a live API session | `snsave` and `snload` snapshots (exclude XSPICE devices and polynomial sources) | `.OPTIONS RESTART` checkpoint files | `.SAVESTATE` and `.LOADSTATE` files (24.1+) | Not confirmed | `resume` after interruption | Not confirmed |

**Using VS Code** · Use kirimaspice v0.0.5 or v0.0.6 with [kirimasim-vscode built from `main`](https://github.com/kurochan001/kirimasim-vscode/blob/b90b03bb928c083525f82abb595570416c47c4bf/README.md#installing).
The published v0.1.0 extension predates SPICE support.
[`kirimaspice inspect`](docs/INSPECT.md) writes circuit connections as JSON. The extension draws the schematic
and can [show voltages and currents on it](https://github.com/kurochan001/kirimasim-vscode/blob/b90b03bb928c083525f82abb595570416c47c4bf/README.md#values-on-the-schematic-s5) after a run.

<details>
<summary>Sources (comparison updated 2026-12-29)</summary>

- kirimaspice: [Status](#status), [platforms in KNOWN_ISSUES](KNOWN_ISSUES.md#platforms), [Mixed-signal simulation](docs/MIXED_SIGNAL.md), the [Reference Manual](docs/REFERENCE_MANUAL.md) and [Other analyses in the library](docs/ARCHITECTURE.md#other-analyses-in-the-library)
- kirimaspice [v0.0.6 reference](docs/REFERENCE_MANUAL.md) (directives, models and file formats) and [transient analysis](docs/TRANSIENT_ANALYSIS.md)
- References checked on 2026-12-29
  - ngspice [release 47](https://ngspice.sourceforge.io/news.html) (WAV, `pyplot`) and [manual 47](https://ngspice.sourceforge.io/docs/ngspice-47-manual.pdf), §§1.2, 4–5, 7.6, 11–13 (analyses, sources, models, solvers, OpenMP, snapshots and `wrs2p`)
  - Xyce [Reference Guide 7.10](https://xyce.sandia.gov/download/2068/?tmstv=1754510749), §§2.1–2.3, 5.1, 6.2 (analyses, restart, output, devices, integration and AC limits) and [XDM 2.7](https://xyce.sandia.gov/files/xyce/XDM_User_Guide_2.7.pdf), §§1, 6 (netlist translation)
  - Analog Devices [quick reference](https://www.analog.com/media/en/news-marketing-collateral/solutions-bulletins-brochures/ltspice-keyboard-shortcuts.pdf), pp. 2–4 (directives, devices, solver defaults), [integration change](https://ez.analog.com/design-tools-and-calculators/ltspice/f/q-a/602383/different-results-with-modified-trap-in-26-0-1), [step size](https://ez.analog.com/design-tools-and-calculators/ltspice/f/q-a/604125/is-it-possible-to-force-a-fixed-internal-time-step-in-ltspice-transient-simulation/599802), [threads](https://ez.analog.com/design-tools-and-calculators/ltspice/f/q-a/592257/option-to-limit-the-maximum-number-of-threads), [random seeds](https://www.analog.com/en/resources/technical-articles/random-numbers-in-ltspice.html) and [third-party models](https://www.analog.com/en/resources/technical-articles/ltspice-how-to-import-third-party-models.html)
  - Qorvo Tech Forum (developer replies and user examples) — [MOSFET models](https://forum.qorvo.com/t/defining-mos-with-attributes-or-model-setting-level/20379), [`.NOISE` and switches](https://forum.qorvo.com/t/noise-analysis-vcsw-issue/16207), [`.NET`](https://forum.qorvo.com/t/net-network-parameters-simulation-with-touchstone-s2p-file/24862), [`.FOUR`](https://forum.qorvo.com/t/fourier-component/16045), [`B` sources](https://forum.qorvo.com/t/behavioral-impedances-r-l-and-c/15098), [`.qraw`](https://forum.qorvo.com/t/file-extensions-used-by-qspice/14296), [`.SAVE`](https://forum.qorvo.com/t/is-there-a-way-to-save-internal-node-voltages-of-an-hierarchical-entry/22263),
  [`.TRAN`](https://forum.qorvo.com/t/data-points-sample-rate/15346), [initial conditions](https://forum.qorvo.com/t/initial-conditions-not-working/14331), [integration](https://forum.qorvo.com/t/solvers-in-qspice/22610), [convergence](https://forum.qorvo.com/t/pseudo-transient-analysis/22323), [tolerances](https://forum.qorvo.com/t/monte-carlo-and-worst-case-analysis/14200), [seeds](https://forum.qorvo.com/t/alternate-version-of-monte-carlo-schematic-capture/25111)
  - Berkeley [release history, UCB/ERL M90/112, Appendix A](https://digicoll.lib.berkeley.edu/nanna/record/137677/files/ERL-90-112.pdf?registerDownload=1&version=1&withMetadata=0&withWatermark=0#page=116), [distributions](https://ptolemy.berkeley.edu/projects/embedded/pubs/downloads/spice/) and [Spice3 platforms](https://ptolemy.berkeley.edu/projects/embedded/pubs/downloads/spice/spice.html). SPICE2G guide [elements](https://www.eecg.utoronto.ca/~ali/spice/part2.html), [control lines](https://www.eecg.utoronto.ca/~ali/spice/part4.html) and [Appendix B](https://www.eecg.utoronto.ca/~ali/spice/appendices.html)
- Additional references checked on 2026-12-27:
  - ngspice [control language tutorial, section 9](https://ngspice.sourceforge.io/ngspice-control-language-tutorial.html) (nested loops), [manual 46](https://ngspice.sourceforge.io/docs/ngspice-46-manual.pdf) (`TRRANDOM`, `setseed`, self-heating) and [manual 44](https://ngspice.sourceforge.io/docs/ngspice-44-manual.pdf) (ASCO)
  - Xyce [Reference Guide 7.9](https://xyce.sandia.gov/files/xyce/Xyce_Reference_Guide_7.9.pdf) (`.STEP DATA`, `.MEASURE`, `TIMEINT`, sampling seeds and MEXTRAM)
  - Analog Devices, [Worst-Case Circuit Analysis with Minimal Simulations Runs](https://www.analog.com/en/resources/technical-articles/ltspice-worst-case-circuit-analysis-with-minimal-simulations-runs.html) (`mc()`, `.STEP` and the corner combinations)
- ngspice: [Wikipedia: Ngspice](https://en.wikipedia.org/wiki/Ngspice) (release 47, language, systems, `d_cosim`, shared library, XSCHEM);
  [release files](https://sourceforge.net/projects/ngspice/files/ng-spice-rework/);
  [FAQ](https://ngspice.sourceforge.io/faq.html) (license);
  [Quality](https://ngspice.sourceforge.io/quality.html) (`make check`);
  [ChangeLog in Debian's source package](https://sources.debian.org/src/ngspice/26-1/doc/ChangeLog) (entries from 1999);
  [Wikipedia: List of free electronics circuit simulators](https://en.wikipedia.org/wiki/List_of_free_electronics_circuit_simulators) (KiCad, Qucs-S);
  the [manual](https://ngspice.sourceforge.io/docs/ngspice-html-manual/manual.xhtml), read as version 42 from Ubuntu's `ngspice-doc` package (analyses 1.2 and 15.3, MOSFET levels 11.2, options 15.1, operating point 15.3.5, OpenMP 16.10, compatibility modes 16.14, Verilog-A 13.2), with the contents of the 47+ manual of March 2026;
  `fourier` and `fft` as run with ngspice-47 on 2026-12-27
- Xyce: [About Xyce](https://xyce.sandia.gov/about-xyce/) (C++, since 1999, MPI, license, device models, ADMS, expressions);
  [Downloads](https://xyce.sandia.gov/downloads/) (systems);
  [News](https://xyce.sandia.gov/news/) (7.10, XDM, HICUM, sampling);
  [Release Notes 7.10](https://www.osti.gov/servlets/purl/2585573) (CMake, Autotools);
  [Users' Guide 7.9](https://www.osti.gov/servlets/purl/2480112) (analyses 7, continuation 8, linear solvers 11.4, output 9, no graphical interface 2.2);
  [slides of the 2014 MOS-AK workshop](https://www.osti.gov/servlets/purl/1319760) (BSIM-CMG);
  [GOMACTech 2019 slides](https://www.osti.gov/servlets/purl/1639584) (first open-source release, 6.0 in 2013);
  [Mixed-signal application note](https://xyce.sandia.gov/files/xyce/AppNote-MixedSignal.pdf);
  [release 7.5 files](https://xyce.sandia.gov/?p=1391) (regression suite);
  [GitHub](https://github.com/Xyce/Xyce) (version 3 or later)
- LTspice: [analog.com/ltspice](https://www.analog.com/en/resources/design-tools-and-calculators/ltspice-simulator.html) (versions, systems, schematic and waveform viewer, models);
  [LTspice commands and shortcuts](https://www.analog.com/en/resources/technical-articles/ltspice-keyboard-shortcuts.html) (analyses, `.STEP`, `.MEAS`, `.NET`, WAV, batch mode, solvers);
  [SPICE Differentiation](https://www.analog.com/cn/resources/technical-articles/spice-differentiation.html) (integration, sparse solver);
  [LTspice IV user guide](https://www.ee.columbia.edu/~dvallancourt/LTspiceIV/LTspice_User_Guide.pdf) (older edition, pp. 97, 127–156 and device entries on transmission lines and switches);
  [Wikipedia: LTspice](https://en.wikipedia.org/wiki/LTspice) (1999, Linear Technology, freeware);
  [An Introduction to Using Logic Gates in LTspice](https://www.allaboutcircuits.com/technical-articles/an-introduction-to-using-logic-gates-in-ltspice/)
- QSPICE: [Qorvo: QSPICE](https://www.qorvo.com/design-hub/calculators-simulation/qspice) (free for commercial use, systems);
  [Qorvo press release, 2023-07-25](https://www.qorvo.com/about/news-events/news-releases/2023/qorvo-qspice-revolutionizes-circuit-simulation-for-power-and-analog-designers);
  [Qorvo news, 2025](https://www.qorvo.com/newsroom/news/2025/qorvo-adds-modeling-capabilities-to-award-winning-qspice-circuit-simulation-software);
  [QSPICE: A Mission to Get SPICE Right](https://www.powersystemsdesign.com/articles/qspice-a-mission-to-get-spice-right/22/22315) (integration, Monte Carlo, FFT, noise over time, SiC and GaN, command line);
  [Electronics For You, 2026-07-21](https://www.electronicsforu.com/technology-trends/qorvo-qspice-a-guide-to-circuit-simulation) (analyses, JFET, Python);
  [Qorvo on the time step](https://www.qorvo.com/design-hub/technical-articles/spicier-spice-free-fast-circuit-simulation-for-mixed-analog-and-digital);
  [Qorvo's forum](https://forum.qorvo.com/c/qspice/9) (`.MEAS`);
  [Hackster.io](https://www.hackster.io/news/qorvo-s-qspice-is-a-free-next-generation-mixed-mode-spice-simulation-tool-bd3222ea0e77) (schematic editor, plots);
  [Hackaday](https://hackaday.com/2023/08/25/qspice-picks-up-where-ltspice-left-us) (Verilog and C++)
- Spice3 and SPICE2: [Wikipedia: SPICE](https://en.wikipedia.org/wiki/SPICE);
  [Spice3f user's manual](https://intra.ece.ucr.edu/~rlake/EE135/SPICE/BerkeleySpice/doc.pdf) (§§1.1.4, 3.2.3, 4 and 5 on analyses, sources, options and interactive commands);
  [SPICE3 Version 3C1 User’s Guide, UCB/ERL M89/46](https://www2.eecs.berkeley.edu/Pubs/TechRpts/1989/Archive/ERL-89-46.pdf) (SPICE2 input);
  [SPICE version 2G user's guide](https://www.eecg.utoronto.ca/~ali/spice/part1.html) (analyses and devices). The Sparse 1.3 solver of Spice3 is named in ngspice's manual, 1.1.2

</details>

## Building

Check which source tree you are building. The [v0.0.6 tag](https://github.com/kurochan001/kirimaspice/tree/v0.0.6)
and `main` have different build defaults. `kirimaspice --version` tells them apart: the release reports `0.0.6`, and `main` reports
`0.0.7-dev` with the commit that was built.

| Source | C++ mode | Minimum CMake | How to select it |
| --- | --- | --- | --- |
| `main` | C++26 | 3.30 | Default |
| `main` | C++23 | 3.25 | Add `-DCMAKE_CXX_STANDARD=23` when configuring |
| v0.0.6 | C++23 | 3.25 | Default |

Use a compiler that supports the selected mode, Ninja, Git and the SuiteSparse development files
(KLU 2.3.2 or newer, as in SuiteSparse 7.6.1). On `main`, tests are enabled by default and require
Python 3.12 or later. [Build just the program](docs/FAQ.md#can-i-build-the-program-without-the-tests) to omit the tests.
The first configure needs network access. CMake downloads a checksum-pinned Boost archive and fixed Git revisions
for the other dependencies.

On Ubuntu 24.04, select GCC 14. If the system CMake predates 3.30, use a virtual
environment as shown below. Install ngspice to run the full test suite.

```sh
sudo apt install build-essential g++-14 cmake ninja-build python3-venv libsuitesparse-dev git ngspice
python3 -m venv build-venv
. build-venv/bin/activate
python3 -m pip install cmake==3.31.6
export CC=gcc-14 CXX=g++-14
```

Use separate build directories when changing standards or compilers.
[Testing and comparing both modes](docs/DEVELOPMENT.md#compare-standards)

From the source tree, run

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

The build directory may be anywhere; `tools/local_ci.py` uses `build/`. If SuiteSparse is installed elsewhere, add
`-DCMAKE_PREFIX_PATH=<its prefix>` to the first command.

Two features in v0.0.6 are off by default. Add the desired flags to the `cmake -S` command and rebuild.

| CMake flag | What it enables |
| --- | --- |
| `-DKIRIMASPICE_WITH_OSDI=ON` | Load one trusted native library with `--osdi`. [Compile and run the divider](docs/notes/verilog-a-osdi-plan.md#run). |
| `-DKIRIMASPICE_WITH_HDF5=ON` | Save [waveform archives](docs/notes/hdf5-output.md) with `--hdf5-out`. Requires the HDF5 C library and headers with Shuffle and DEFLATE support. |

## Running

After building, run the voltage divider from the repository root:

```sh
build/kirimaspice examples/test_simple_divider.sp
```

Two 1 kΩ resistors divide 3.3 V in half, so the program prints
`V(n2) = 1.65 V`. To try another analysis, pass the arguments below to `build/kirimaspice`.

| What to inspect | Example and arguments | Where to read the result |
| --- | --- | --- |
| Operating point (`.OP`) | `examples/test_simple_divider.sp` | Standard output lists node voltages and source currents. |
| Diode I–V curve (`.DC`) | `examples/diode_iv.sp --raw-out diode.raw` | Standard output summarizes the sweep. Read `i(v1)` in `diode.raw` for the source current at each voltage. |
| RC charging curve (`.TRAN`) | `examples/rc_step.sp --raw-out step.raw` | Read `time` and `v(out)` in `step.raw`. |
| RC thermal noise (`.NOISE`) | `examples/rc_noise.sp --raw-out noise.raw` | `noise.raw` contains two plots, the spectral densities and the integrated noise. |
| RC frequency response (`.AC`) | `examples/rc_lowpass_ac.sp -o lowpass --raw-out ac.raw` | Read complex `v(out)` in `ac.raw`, or magnitude in dB and phase in degrees in `lowpass_ac.csv`. |

To see how a netlist becomes these results, read
[How the circuit solver works](docs/SOLVER_ALGORITHMS.md). It follows an RC
circuit with the `R1` and `C1` of the charging example (1 kΩ, 1 µF) from its
netlist to a matrix and then to one point on a waveform, and adds a diode to
show where Newton's method comes in.

For binary raw and WAV output, see [Save the results](docs/USER_MANUAL.md#save-the-results).
Run `build/kirimaspice --help` for all options.

## Documents

The [documentation guide](docs/README.md) helps choose a document by what
you want to do.

- [User Manual](docs/USER_MANUAL.md): building, writing a netlist, running and reading the results, the Python tools
- [Examples](examples/README.md): 20 small netlists with their analytic solutions and figures, checked by CTest
- [Device models in pictures](docs/DEVICE_MODELS.md): which model to choose and which parameter shapes which part of its curve
- [Reference Manual](docs/REFERENCE_MANUAL.md): options, elements, directives, output formats and the C interface
- [How the circuit solver works](docs/SOLVER_ALGORITHMS.md): MNA, device stamps, Newton iteration, integration and error estimation, followed in an RC circuit
- [Is KLU enough for kirimaspice?](docs/notes/klu-and-sparse.md) · RC noise results and when to reconsider Sparse 1.3
- [Mixed-signal simulation](docs/MIXED_SIGNAL.md): connecting SystemVerilog signals in kirimasim to SPICE nodes, with the M1–M5 results
- [The circuit of a netlist as JSON](docs/INSPECT.md): the output of `kirimaspice inspect`, for a program that draws the circuit
- [Follow and control a run from another program](docs/RUN_CONTROL.md): `--control=stdio`, for pauses and for waveforms while they grow
- [The result of a run as JSON](docs/RUN_RESULT.md): `--result`, with the exit code, the files read, measurements, messages and unsettled node names when available
- [Moving from ngspice](docs/PORTING.md): what is the same, and a checklist for a netlist
- [Glossary](docs/GLOSSARY.md): the terms the documents use
- [FAQ](docs/FAQ.md): common questions, from building and running a netlist to co-simulation and contributing, with a table of short answers
- [KNOWN_ISSUES.md](KNOWN_ISSUES.md): known problems
- [Architecture](docs/ARCHITECTURE.md): the parts of the library and the path of a netlist through them
- [Development](docs/DEVELOPMENT.md): building for development, the tests, the checks before a push, CI
- [CONTRIBUTING.md](CONTRIBUTING.md): what is accepted, and how to change the code
- [CLAUDE.md](CLAUDE.md) and [AGENTS.md](AGENTS.md): rules for coding agents (and people)
- [SECURITY.md](SECURITY.md): reporting a vulnerability
- [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md): Contributor Covenant 2.1
- [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md): dependencies and their licenses

## The kirimasim series

This repository is part of the kirimasim series. [kirimasim's README](https://github.com/kurochan001/kirimasim#related-repositories) shows how the repositories relate, and [Revisions run together](https://github.com/kurochan001/kirimasim/blob/main/docs/COMPATIBILITY.md) lists the revisions that have been run with each other.

| Repository | What it is |
| --- | --- |
| [kirimasim](https://github.com/kurochan001/kirimasim) | The SystemVerilog simulator |
| [kirimasim-tests](https://github.com/kurochan001/kirimasim-tests) | Conformance tests of IEEE 1800-2023 for simulators |
| [kirimasim-uvm-tests](https://github.com/kurochan001/kirimasim-uvm-tests) | Conformance tests of IEEE 1800.2-2020 (UVM) for simulators |
| [kirimasim-regress](https://github.com/kurochan001/kirimasim-regress) | Regression testing from a verification plan, with Excel reports |
| [kirimasim-bench](https://github.com/kurochan001/kirimasim-bench) | Speed comparisons of SystemVerilog simulators by one written method |
| [kirimaspice](https://github.com/kurochan001/kirimaspice) | The sister project: a SPICE circuit simulator (this repository) |
| [kirimasim-ams](https://github.com/kurochan001/kirimasim-ams) | The VPI bridge for mixed-signal simulation with kirimaspice |
| [kirimasim-fmi](https://github.com/kurochan001/kirimasim-fmi) | An FMI 3 co-simulation master |
| [lsi-verification-handbook](https://github.com/kurochan001/lsi-verification-handbook) | A handbook of LSI verification whose runnable examples also check kirimasim |
| [kurochan001/slang](https://github.com/kurochan001/slang) | The fork of slang that kirimasim builds its front end from |

## License

kirimaspice is licensed under the Apache License 2.0 with LLVM Exceptions
(`Apache-2.0 WITH LLVM-exception`; see [LICENSE](LICENSE)). Seven files that
are based on the BSIM4 4.8.3 model code are also under ECL-2.0, as their
headers say. KLU and BTF, which are linked dynamically from the system, are
under LGPL-2.1-or-later. [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)
lists every dependency.

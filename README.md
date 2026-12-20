# kirimaspice

[日本語](README.ja.md)

[Documentation guide](docs/README.md) · [User manual](docs/USER_MANUAL.md) · [Reference manual](docs/REFERENCE_MANUAL.md) · [How the circuit solver works](docs/SOLVER_ALGORITHMS.md) · [Examples](examples/README.md) · [Glossary](docs/GLOSSARY.md) · [FAQ](docs/FAQ.md) · [Known issues](KNOWN_ISSUES.md) · [Contributing](CONTRIBUTING.md) · [Third-party notices](THIRD_PARTY_NOTICES.md)

[![CI](https://github.com/kurochan001/kirimaspice/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/kurochan001/kirimaspice/actions/workflows/ci.yml?query=branch%3Amain)
[![Nightly](https://github.com/kurochan001/kirimaspice/actions/workflows/nightly.yml/badge.svg?branch=main)](https://github.com/kurochan001/kirimaspice/actions/workflows/nightly.yml?query=branch%3Amain)
[![C++23](https://img.shields.io/badge/C%2B%2B-23-00599C?logo=cplusplus&logoColor=white)](#building)
[![Linux](https://img.shields.io/badge/OS-Linux-FCC624?logo=linux&logoColor=black)](#building)
[![macOS](https://img.shields.io/badge/OS-macOS-000000?logo=apple&logoColor=white)](#building)
[![License: Apache-2.0 WITH LLVM-exception](https://img.shields.io/badge/license-Apache--2.0%20WITH%20LLVM--exception-blue)](LICENSE)

kirimaspice is an open-source SPICE circuit simulator in early development,
and a sister project of [kirimasim](https://github.com/kurochan001/kirimasim),
the SystemVerilog simulator. It reads a SPICE netlist, runs operating-point,
DC-sweep, transient, AC, noise, transfer-function and sensitivity analyses,
and writes the results as SPICE3 raw files, CSV, SSF or WAV. [v0.0.0](CHANGELOG.md)
is the first technical preview, intended for evaluation from source.
Check the [known limitations](KNOWN_ISSUES.md) before using a result for a design decision.

AI tools generated most of the code. People are
responsible for the specifications, the tests and the review, under the
[AI policy](docs/spec/AI_POLICY.md).

## Status

![Development checklist by area and the five verified mixed-signal milestones.](docs/figures/development-progress.svg)

Each block in the upper chart represents one TODO item. Filled blocks are complete and outlined blocks are open. [Development tasks](TODO.md) · [Mixed-signal milestones](docs/MIXED_SIGNAL.md#verification-results)

On 2026-12-20 the macOS build with the level-1 MOS bulk diode changes passed all 1,826 CTest tests. The Ubuntu runs below tested the published commit `012036c`, before those changes. The [nightly job](https://github.com/kurochan001/kirimaspice/actions/runs/50540500970) ran the live ngspice comparison. The [regular CI](https://github.com/kurochan001/kirimaspice/actions/runs/50290114214) passed the history check and skipped that comparison in each compiler job.

| CTest run | Registered | Passed | Failed | Skipped | Disabled |
| --- | ---: | ---: | ---: | ---: | ---: |
| macOS 27.2.1 arm64, GCC 16.2.0, ngspice 47 (`012036c` plus MOS1 changes) | 1,826 | 1,826 | 0 | 0 | 0 |
| Ubuntu 24.04, GCC, ngspice 42 (`012036c`) | 1,826 | 1,826 | 0 | 0 | 0 |
| Ubuntu 24.04, GCC or Clang, per job (`012036c`) | 1,826 | 1,825 | 0 | 1 | 0 |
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
| `J` | JFET (`NJF`, `PJF`) |
| `S`, `Y` | SCR, TRIAC |
| `T`, `O` | Lossless and lossy transmission lines |
| `X` | Subcircuit instance |

For `M`, the `LEVEL` of the `.model` selects the model: 1 (default), 3,
8 or 49 (BSIM3), 14 or 54 (BSIM4), 10 (SiC MOSFET), 11 (GaN
HEMT), 12 (FinFET), 20 (VDMOS) and 21 (IGBT). How complete each model is
varies; each has its own tests.

The CLI runs operating-point, DC sweep (including nested sweeps), transient
and AC analyses. It runs the operating point when the netlist has no
analysis line. With both `.OP` and `.DC`, it runs both. `.FOUR` computes
harmonics after a transient, `.MEASURE` measures the waveforms of a transient, a DC sweep or AC,
a `.TEMP` list repeats the analyses at each temperature, and `.STEP PARAM`
repeats them at each value of a parameter.

Directives such as `.MODEL`, `.PARAM` and `.SUBCKT` define the circuit.
The CLI runs `.TF`, `.SENS`, `.NOISE` and pole-zero analysis for supported circuits
(`.PZ`). It warns when a parsed directive such as `.MC` or `.DISTO` is skipped. See the [directive reference](docs/REFERENCE_MANUAL.md#directives)
and the [list of library analyses](docs/ARCHITECTURE.md#other-analyses-in-the-library).

Voltage and current sources accept DC and AC inputs and the `PULSE`, `SIN`, `EXP`,
`PWL` and `SFFM` waveforms. The linear solver is KLU from SuiteSparse.

## Compared with other SPICE simulators

The table sets kirimaspice beside SPICE simulators that are free to use;
paid commercial products are left out. The entries for the other programs
were checked on 2026-12-06 against the sources listed under the table.
"Not confirmed" marks what was not checked; their documents can settle it.

| | kirimaspice | ngspice | Xyce | LTspice | QSPICE | Spice3 | SPICE2 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Developer | The kirimaspice Authors | ngspice contributors | Sandia National Laboratories | Analog Devices (first Linear Technology) | Qorvo | UC Berkeley | UC Berkeley |
| Since | 2026 | 1999 | 1999; open source since 6.0 (2013) | 1999 | 2023 | 1989 | 1975 |
| Latest release | [v0.0.0 technical preview](https://github.com/kurochan001/kirimaspice/releases/tag/v0.0.0) | 47 (August 2026) | 7.10 (2025) | 26.1.1 (Windows x64), 26.0.2 (macOS) | Not confirmed | 3f5 (1993) | 2G6 (1983) |
| Development | Active, early stage | Active | Active | Active | Active | No release after 3f5 | Ended; 2G6 was the last FORTRAN version |
| Language | C++23 | C | C++ | Not confirmed | Not confirmed | C | FORTRAN |
| License | Apache-2.0 WITH LLVM-exception | Modified BSD; some files differ | GPL-3.0-or-later | Freeware, closed source | Freeware, closed source; free for commercial use | BSD (today) | Public domain |
| Operating systems | Linux, macOS; Windows not tested | Linux, Windows, macOS, BSD | Windows 11 (serial only), RHEL 8 and 9, macOS | Windows, macOS | Windows 10 (64-bit) and 11 | UNIX workstations | Not confirmed |
| Interface | Command line (batch); C and C++ API for a transient session; Python tools | Command line, interactive or batch; shared library | Command line; C and Python interfaces | Schematic editor and waveform viewer | Schematic editor and waveform viewer | Command line with X Window plots | Text netlist in, line-printer listing out |
| Mixed-signal | With kirimasim, through the C API and a VPI plugin | XSPICE digital models; Verilog or VHDL through `d_cosim` | Coupling through Python or VPI | Ideal logic gates (`A` devices) | Verilog and C++ blocks | Not confirmed | Not confirmed |
| Tests | 1,826 CTest tests passed with ngspice on Ubuntu at `012036c` | Regression circuits, run by `make check` | Regression suite published separately | Not published | Not published | Not confirmed | Not confirmed |
| Build from source | CMake and Ninja | `configure` and `make` | CMake (Autotools deprecated in 7.10) | No source; installer | No source; installer | Not confirmed | Not confirmed |
| Focus | Mixed-signal with kirimasim; documents that follow the solver step by step | General purpose; runs behind KiCad and Qucs-S | Large circuits on parallel computers (MPI) | Analog circuits, with Analog Devices' models | Power and analog circuits | Base of ngspice | The version that made SPICE widely used |

<details>
<summary>Sources (checked 2026-12-06)</summary>

- kirimaspice: [Status](#status), [platforms in KNOWN_ISSUES](KNOWN_ISSUES.md#platforms), [Mixed-signal simulation](docs/MIXED_SIGNAL.md)
- ngspice: [Wikipedia: Ngspice](https://en.wikipedia.org/wiki/Ngspice) (release 47, language, systems, `d_cosim`, shared library);
  [release files](https://sourceforge.net/projects/ngspice/files/ng-spice-rework/);
  [FAQ](https://ngspice.sourceforge.io/faq.html) (license);
  [Quality](https://ngspice.sourceforge.io/quality.html) (`make check`);
  [ChangeLog in Debian's source package](https://sources.debian.org/src/ngspice/26-1/doc/ChangeLog) (entries from 1999);
  [Wikipedia: List of free electronics circuit simulators](https://en.wikipedia.org/wiki/List_of_free_electronics_circuit_simulators) (KiCad, Qucs-S)
- Xyce: [About Xyce](https://xyce.sandia.gov/about-xyce/) (C++, since 1999, MPI, license);
  [Downloads](https://xyce.sandia.gov/downloads/) (systems);
  [News](https://xyce.sandia.gov/news/) (7.10);
  [Release Notes 7.10](https://www.osti.gov/servlets/purl/2585573) (CMake, Autotools);
  [GOMACTech 2019 slides](https://www.osti.gov/servlets/purl/1639584) (first open-source release, 6.0 in 2013);
  [Mixed-signal application note](https://xyce.sandia.gov/files/xyce/AppNote-MixedSignal.pdf);
  [release 7.5 files](https://xyce.sandia.gov/?p=1391) (regression suite);
  [GitHub](https://github.com/Xyce/Xyce) (version 3 or later)
- LTspice: [analog.com/ltspice](https://www.analog.com/ltspice) (versions, systems, schematic and waveform viewer, models);
  [Wikipedia: LTspice](https://en.wikipedia.org/wiki/LTspice) (1999, Linear Technology, freeware);
  [An Introduction to Using Logic Gates in LTspice](https://www.allaboutcircuits.com/technical-articles/an-introduction-to-using-logic-gates-in-ltspice/)
- QSPICE: [Qorvo: QSPICE](https://qorvo.com/design-hub/design-tools/interactive/qspice) (free for commercial use, systems);
  [Qorvo press release, 2023-07-25](https://www.qorvo.com/about/news-events/news-releases/2023/qorvo-qspice-revolutionizes-circuit-simulation-for-power-and-analog-designers);
  [Qorvo news, 2025](https://www.qorvo.com/newsroom/news/2025/qorvo-adds-modeling-capabilities-to-award-winning-qspice-circuit-simulation-software);
  [Hackster.io](https://www.hackster.io/news/qorvo-s-qspice-is-a-free-next-generation-mixed-mode-spice-simulation-tool-bd3222ea0e77) (schematic editor, plots);
  [Hackaday](https://hackaday.com/2023/08/25/qspice-picks-up-where-ltspice-left-us) (Verilog and C++)
- Spice3 and SPICE2: [Wikipedia: SPICE](https://en.wikipedia.org/wiki/SPICE)

</details>

## Building

You need CMake 3.25 or newer, a C++23 compiler, Ninja, Python 3, and the
SuiteSparse development files (KLU 2.3.2 or newer, as in SuiteSparse
7.6.1), and Git. The first configure needs network access. CMake downloads a
checksum-pinned release archive for Boost and fixed Git revisions for the other dependencies.

On Ubuntu 24.04 (the packages CI installs other than Clang, and Git, which
its runners already have):

```sh
sudo apt install build-essential cmake ninja-build python3 libsuitesparse-dev git
```

Then, from the source tree:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

The build directory may be anywhere; `tools/local_ci.py` uses `build/`. If SuiteSparse is installed elsewhere, add
`-DCMAKE_PREFIX_PATH=<its prefix>` to the first command.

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
| RC frequency response (`.AC`) | `examples/rc_lowpass_ac.sp -o lowpass` | Read magnitude in dB and phase in degrees in `lowpass_ac.csv` in the working directory. |

To see how a netlist becomes these results, read
[How the circuit solver works](docs/SOLVER_ALGORITHMS.md). It follows an RC
circuit with the `R1` and `C1` of the charging example (1 kΩ, 1 µF) from its
netlist to a matrix and then to one point on a waveform, and adds a diode to
show where Newton's method comes in.

For binary raw, SSF and WAV output, see [Save the results](docs/USER_MANUAL.md#save-the-results).
Run `build/kirimaspice --help` for all options.

## Documents

The [documentation guide](docs/README.md) helps choose a document by what
you want to do.

- [User Manual](docs/USER_MANUAL.md): building, writing a netlist, running and reading the results, the Python tools
- [Reference Manual](docs/REFERENCE_MANUAL.md): options, elements, directives, output formats and the C interface
- [How the circuit solver works](docs/SOLVER_ALGORITHMS.md): MNA, device stamps, Newton iteration, integration and error estimation, followed in an RC circuit
- [Examples](examples/README.md): small netlists with analytic solutions, checked by CTest
- [Mixed-signal simulation](docs/MIXED_SIGNAL.md): connecting SystemVerilog signals in kirimasim to SPICE nodes, with the M1–M5 results
- [Moving from ngspice](docs/PORTING.md): what is the same, and a checklist for a netlist
- [Glossary](docs/GLOSSARY.md): the terms the documents use
- [FAQ](docs/FAQ.md): common questions, from running a netlist to contributing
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
(`Apache-2.0 WITH LLVM-exception`; see [LICENSE](LICENSE)). Six files that
are based on the BSIM4 4.8.3 model code are also under ECL-2.0, as their
headers say. KLU and BTF, which are linked dynamically from the system, are
under LGPL-2.1-or-later. [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)
lists every dependency.

# Developing kirimaspice

[日本語](DEVELOPMENT.ja.md) · [Project README](../README.md) · This English text is the main version; the Japanese version follows it, and where they differ, this text holds.

**Updated 2026-12-06** for commit `60c52d5`, and with the program since. This guide is for people who
change kirimaspice: how to build it for development, how the tests are laid
out and run, what to check before a push, and how to add a device model or
fix a bug within the project's rules. [CONTRIBUTING](../CONTRIBUTING.md)
says what contributions are accepted, [CLAUDE.md](../CLAUDE.md) holds the
rules that bind people and agents alike, and
[ARCHITECTURE](ARCHITECTURE.md) describes the code.

## Contents

- [Build for development](#build-for-development)
- [Tests](#tests)
- [Before a push](#before-a-push)
- [Continuous integration](#continuous-integration)
- [Versions and releases](#versions-and-releases)
- [Add or change a device model](#add-or-change-a-device-model)
- [Fix a bug](#fix-a-bug)
- [Expected values and reference data](#expected-values-and-reference-data)
- [Benchmarks](#benchmarks)
- [Figures of the documents](#figures-of-the-documents)
- [Debugging aids](#debugging-aids)

## Build for development

The commands are those of the [README](../README.md#building):

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

- The build directory may be anywhere: tests read their data from the
  source tree by its absolute path (`tests/support/source_path.hpp`), and
  the tests that run the program are given the program of the build.
  `tools/local_ci.py` uses `build/`.
- SuiteSparse (KLU) comes from the system. For another installation, pass
  `-DCMAKE_PREFIX_PATH=<prefix>`; `tools/local_ci.py` takes it as
  `--cmake-arg=-DCMAKE_PREFIX_PATH=<prefix>`.
- The CMake options (`BUILD_TESTS`, `BUILD_BENCHMARKS`, `SANITIZE_ADDRESS`,
  `ENABLE_COVERAGE` and others) are listed in the
  [Reference Manual](REFERENCE_MANUAL.md#build-options).
  `-DSANITIZE_ADDRESS=ON` is what the nightly AddressSanitizer job uses.
- On macOS the project is built with Homebrew's GCC
  (`-DCMAKE_C_COMPILER=gcc-16 -DCMAKE_CXX_COMPILER=g++-16`), Homebrew's
  clang or Apple clang. Apple clang builds without OpenMP.
- Format code with the repository's `.clang-format`. Each file of the
  project's own code starts with the copyright line and the SPDX line;
  `python3 tools/check_spdx.py --add` writes them.

<a id="compare-standards"></a>

### Compare C++23 and C++26

Use the same checkout and a compiler that supports both modes. The C++26
default needs CMake 3.30 or later. If CMake cannot select C++26 for your
compiler (for example, some Apple Clang installations), select C++23 or
switch to a supported compiler such as Homebrew GCC. Install ngspice and
start with empty build directories.

```sh
set -e
for std in 23 26; do
    cmake -S . -B "build-$std" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_STANDARD="$std"
    cmake --build "build-$std" --parallel 4
    ctest --test-dir "build-$std" --output-on-failure --no-tests=error --output-junit ctest.xml
done
python3 tools/compare_examples.py build-23/kirimaspice build-26/kirimaspice
```

CTest checks each build against the same expectations. The comparison
script also runs identical example decks with both executables. It compares
binary raw axes and real and complex components bit for bit. It checks
measurements, CSV, Touchstone and standard output at their published
precision, excluding dates and elapsed times. The OSDI example requires
an external model and is excluded.

#### Migration results

We tested `0a939818` on Debian 13 x86-64 with GCC 14.2.0, CMake 3.31.6, KLU 2.3.5,
Python 3.12.16 and ngspice 44.2. Both Release builds used the default feature set,
`-s` at executable link time and one OpenMP thread. All CTest commands matched after accounting for the build directory.
For the 19 display names containing memory addresses, we matched the actual
`--gtest_filter` arguments. The outcomes matched. All 2,575 existing
tests and the new temperature diagnostic test passed in each mode, with no
skips or disabled tests. Four test inputs use six fractional digits to avoid
differences in floating-point `std::to_string`. The step and iteration counts
then agreed for all 120 simulations in the transient current jump test.
All 19 test output files compared also matched after excluding dates and
elapsed times. All three standalone OSDI module tests also passed
in each mode.

| Comparison | Inputs | Matching results |
| --- | --- | --- |
| Examples | 21 files | 1,909,417 doubles in 26 plots, 25 measurements and 6 CSV or Touchstone files |
| Validation and test circuits | 46 files, 49 runs including four BSIM4 biases | 787,486 doubles in 49 plots and 34 auxiliary files |
| Mixed-signal C API | 2 files, 17,009 time points | 665,245 doubles and 128,041 A/D logic values |

On this host the CLI executables were byte-identical, as were the two C API
shared libraries. All 3,362,148 doubles matched bit for bit. This count covers the fixed inputs
above. It excludes unrecorded values inside individual unit tests.
The validation decks run in temporary directories to protect the reference
files. The bridge host connects like-named A/D outputs and D/A inputs with
transport delay. It compares voltages, currents, times, crossing times and
delays at committed points without an external HDL simulator. Run these two
additional comparisons on Linux with libraries you built yourself.

```sh
python3 tools/compare_validation.py build-23/kirimaspice build-26/kirimaspice
python3 tools/compare_bridges.py build-23/libkirimaspice_c.so build-26/libkirimaspice_c.so
```

## Tests

### Layout

| Directory | What is there | Run by CTest |
| --- | --- | --- |
| `tests/unit/` | GoogleTest programs, mostly one per source file, for one class or one function each; `test_transient_c.c`, a C program that drives the C interface of a transient session | yes, every case |
| `tests/integration/` | GoogleTest programs that parse a netlist and run an analysis | yes |
| `tests/validation/` | GoogleTest programs that compare operating points and waveforms with ngspice, mostly with the reference data in `validation/` | yes |
| `tests/scripts/` | Python tests: the command line, the Python tools, the [examples](../examples/README.md), a BSIM4 DC smoke test; and the install check, `check_install.cmake` | yes |
| `tests/netlists/` | netlists that the command-line and Python tests use | — |
| `tests/benchmarks/` | Google Benchmark programs, built only with `BUILD_BENCHMARKS=ON` | no |

GoogleTest programs are registered with `gtest_discover_tests`, so CTest
lists each test case as `Suite.Name`. The command-line tests (`cli_*`,
among them the `.TEMP` runs `cli_temperature_*`), the examples
(`example_*`), the Python tools (`python_tools_*`), `bsim4_dc_smoke`,
`install_program_only`, `transient_c_api` (the C program) and
`MutualInductanceFixTest` are registered with `add_test`, one CTest test
each. The [README status](../README.md#status) gives the measured totals on macOS.

Tests write their files under the build tree, each in a directory of its
own: `<build>/tests/test_output/<Suite.Name>/` for a GoogleTest case and
`<build>/tests/test_output/<test or program>/` otherwise
([tests/support/test_output.hpp](../tests/support/test_output.hpp), which
empties a directory the first time a program asks for it). No test writes
to the source tree or to fixed names in `/tmp`.

### Run a part of the tests

```sh
ctest --test-dir build -R '^example_'          # by regular expression
ctest --test-dir build -R 'BSIM4' -j 8          # in parallel
build/tests/test_parser --gtest_filter='*Ground*' # one GoogleTest program directly
```

The inverter-chain test requires its committed reference waveform and fails
if the file is missing. The live BSIM4 comparison skips when ngspice is
unavailable. [Test details](../KNOWN_ISSUES.md#tests)

### Known failures

`tests/known_failures.txt` lists the tests that fail today, one name per
line, with the reason as a comment. `tools/local_ci.py` and CI fail on any
failure that is not listed, and report a listed test that passes so that
it can be removed. They also fail when CTest could not start a test (for
example, its executable is missing), whether or not the test is listed,
and when the run leaves no readable result or has no tests. Tests that
skip themselves and disabled tests are counted in the summary and do not
fail the run. Adding a name to the list needs the same approval as
changing an expected value (see [below](#expected-values-and-reference-data)).

## Before a push

```sh
python3 tools/local_ci.py
python3 tools/local_ci.py --history   # also scan every commit
```

![tools/local_ci.py builds, runs CTest, compares the failures with the known ones, and runs check_banned.py and check_spdx.py. The same script runs on your machine before a push, in CI with GCC and Clang, and every night with AddressSanitizer and with ngspice.](figures/local-ci.svg)

`tools/local_ci.py` configures, builds and tests in `build/` (Release,
Ninja), compares the failures with `tests/known_failures.txt`, and runs
`tools/check_banned.py` and `tools/check_spdx.py`. It prints a summary and
writes the logs to `build/local-ci/`; attach the summary when you report a
change.

`tools/check_banned.py` looks for what must not be published: paths into a
home directory, e-mail addresses other than GitHub noreply addresses,
names of semiconductor foundries, binary and large files, and, with
`--history`, commit authors without a noreply address. Allowed are GitHub itself
(`noreply@github.com`) as the committer of a merge, and in a commit message the
contact that `CODE_OF_CONDUCT.md` publishes. Names that must not
appear cannot be written in the repository; keep them in an untracked
file, one per line, and pass it with `--private <file>` or the
`KIRIMASPICE_PRIVATE_PATTERNS` environment variable. Its last line, and
the `check_banned` and `check_banned_history` lines of the summary of
`tools/local_ci.py`, say `private patterns: yes` or `no`:
a scan without them passes without having looked for those names, and a
file of comments and blank lines alone counts as no.

## Continuous integration

| Workflow | When | Jobs |
| --- | --- | --- |
| `.github/workflows/ci.yml` | a push to `main`, or by hand | `tools/local_ci.py` on Ubuntu 24.04 with ngspice, GCC 14 (C++23 and C++26) and Clang 18 (C++26). History scan with `tools/check_banned.py --history` |
| `.github/workflows/nightly.yml` | 18:17 UTC every day, or by hand | `tools/local_ci.py` with AddressSanitizer; `tools/local_ci.py` with ngspice installed, so that the ngspice comparisons run |
| [`ai-policy.yml`](../.github/workflows/ai-policy.yml) | pull requests and pushes to `main` | Check policy documents and commit trailers |
| [`osdi.yml`](../.github/workflows/osdi.yml) | manual, [OSDI on Linux](notes/verilog-a-osdi-plan.md#linux-x86-64-verification) | Choose `suite` for standalone and integrated tests, or `bsim-cmg` for compiled Verilog-A circuits and an ngspice 47 comparison |

The workflows run on GitHub's standard runners; they do not use
self-hosted runners, as the public logs of a job name the machine that ran
it. The private patterns of the history scan come from the
`PRIVATE_PATTERNS` repository secret.

## Versions and releases

`CMakeLists.txt` holds the version: the number in `project(... VERSION ...)`, and
`KIRIMASPICE_VERSION_SUFFIX`, which is `-dev` on `main` and empty in the commit
of a release. On `main` the number is that of the next release. Every output
that has the version takes it from there: `--version`, the log, the CSV and HDF5
files, and the JSON of `--result`, `inspect` and `--control`.

`--version` and the first line of the log also name the commit, as in
`0.0.7-dev (1234abcd)`. `tools/write_build_commit.cmake` looks it up at every
build. `-dirty` follows it where files of the repository had been changed.
A build without Git or from a source archive shows none.

To release a version, with the maintainer's approval for each push, tag and
publication:

1. In one commit, set `KIRIMASPICE_VERSION_SUFFIX` to `""`, raise the number if the
   release needs another one, give the "Unreleased" part of both changelogs the
   version and the date, and update the documents that name the latest release.
2. Run `python3 tools/local_ci.py --history`, push the commit and wait for the CI.
3. Tag this commit `v<number>` and publish the release on GitHub.
4. In the next commit, raise the number, set the suffix to `"-dev"` again and
   begin a new "Unreleased" part, so that no later build shows the released version.

## Add or change a device model

A device's equations are written once. Every analysis (operating point, DC
sweep, AC, transient, noise) evaluates a device through the same model
code, so do not add a second copy of a formula for one analysis. The BSIM4
parameter extraction solves a circuit for the same reason.
`tests/unit/test_small_signal_consistency.cpp` checks that a device's AC
gain equals the slope of its DC transfer curve; add a case there for a new
device.

The steps, with the classes and files described in
[ARCHITECTURE](ARCHITECTURE.md#devices):

1. Implement the device in `include/kirimaspice/devices/` and
   `src/devices/`, deriving from the device base class and implementing
   the stamps of the analyses it takes part in.
2. Add it to the circuit (`CircuitGraph` in `src/circuit/`) and, if a
   netlist should reach it, to the parser (`src/parser/`).
   Lines inside a `.SUBCKT` are read by the same element parsers.
3. Write tests whose expected values come from the model's specification
   or an analytic solution, or from an ngspice run with its version
   recorded.
4. Document the element in the [Reference Manual](REFERENCE_MANUAL.md#elements).

The places a new device touches:

| Place | What to add |
| --- | --- |
| `include/kirimaspice/core/types.hpp` | a value of `DeviceType` for each polarity |
| `include/kirimaspice/devices/`, `src/devices/` | the class; an explicit instantiation in the `.cpp` file for a template that is not header-only |
| `CMakeLists.txt` | the `.cpp` file in the sources of `kirimaspice_lib` (they are listed, not globbed) |
| `src/parser/semiconductors.cpp`, `elements.cpp`, `definitions.cpp` | the element or the `LEVEL` of a `.MODEL` card, and its parameters |
| `is_element_letter` (`src/parser/elements.cpp`), `rename_body_line` (`src/parser/netlist_parser.cpp`) | a new element letter, and which of its tokens are nodes or names of other elements, so that it works inside a `.SUBCKT` |
| `apply_temperature_to_devices` (`src/solvers/temperature_utils.cpp`) | a call of the device's `set_temperature`, if it depends on temperature, be it only in the 4kT of a noise source |
| `save_state`, `restore_state` and `checkpoint` of the class, `tests/unit/test_device_state_restore.cpp` | for a device with transient history: all the state its stamps and `accept_solution` change, so that a step given up or a session's rollback leaves none of it; a case in the test |
| `tests/unit/`, `tests/CMakeLists.txt` | the tests and their registration |
| `ECL_FILES` in `tools/check_spdx.py`, [THIRD_PARTY_NOTICES](../THIRD_PARTY_NOTICES.md) | only for code based on BSIM model code |
| [Reference Manual](REFERENCE_MANUAL.md#elements) and its Japanese version | the element, its parameters and their defaults |

Code based on BSIM model code keeps its notice (ECL-2.0), carries the
SPDX expression of `ECL_FILES` in `tools/check_spdx.py`, and is listed in
[THIRD_PARTY_NOTICES](../THIRD_PARTY_NOTICES.md). Do not read or port
source code under the GPL or LGPL; check the license of each ngspice file
before reading it ([CLAUDE.md](../CLAUDE.md#code-under-the-gpl-or-lgpl)).

## Fix a bug

Use the following flow together with the existing rules. A protected
change means a specification, existing expected value, known-failure list,
CI policy, published text, dependency or tool installation covered by
CLAUDE.md; the approval step happens before making that change.

```mermaid
flowchart TD
    R["Minimal reproduction"] --> G["Establish the expected result and its grounds"]
    G --> Q{"Protected change needed?"}
    Q -->|no| I["Fix the shared implementation"]
    Q -->|yes| P["Present the proposal and diff"]
    P --> A{"Human approval?"}
    A -->|revise| P
    A -->|approved| I
    I --> T["Add regression tests for the affected paths"]
    T --> C["Run relevant checks and local CI"]
    C --> V["Review changes and commit by purpose"]
```

Do not make the shape of a symptom a condition: no test circuit, node
name, file name or issue number in an `if`. A commit that fixes a bug
states

1. the rule it broke: the section of the model's specification, or the
   analytic solution;
2. the one place that implements that rule, by function name;
3. the other paths that go through the same place.

The simulator does not change behaviour by file names or paths, and
holds no knowledge of the tests.

## Expected values and reference data

- Expected values come from the model's specification, from analytic
  solutions, or from reference runs of ngspice whose version is recorded.
  They never come from the implementation itself.
- Do not rewrite expected values or tests to make tests pass. When the
  implementation and an expected value disagree, first show a person which
  of them follows the specification or the analytic solution.
- A change that alters, removes or loosens an existing expected value,
  deletes or renames a test, or adds a test to `tests/known_failures.txt`
  goes in its own commit, separate from changes to `src/`, states its
  reason, and needs a person's approval, recorded as an `Approved-by`
  trailer. New tests with their expected values may go with the
  implementation.
- [validation/README.md](../validation/README.md) lists the reference data,
  its decks and the ngspice version that reproduces it;
  `tools/check_references.py` runs the decks and compares. New reference
  data comes with its deck and a line in that list. The scripts in
  `scripts/` run ngspice to make BSIM4 reference data:

  | Script | Writes |
  | --- | --- |
  | `scripts/bench/generate_bsim4_bias_refs.py` | `/tmp/bsim4_bias_refs.json`, 13 bias points |
  | `scripts/bench/generate_bsim4_temperature_refs.py` | `tests/validation/bsim4_temperature_refs.json`, read by `BSIM4TemperatureValidationTest` |
  | `scripts/generate_bsim4_tran_ref.py` | `validation/bsim4_inv_chain_tran_ref.txt`, read by `test_bsim4_transient.cpp` |

- Output, logs and waveforms of commercial simulators are never used
  ([FAQ](FAQ.md#do-you-check-against-commercial-simulators)).

## Benchmarks

```sh
cmake -S . -B build-bench -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_BENCHMARKS=ON
cmake --build build-bench --target bench_device_stamping
```

`BUILD_BENCHMARKS=ON` fetches Google Benchmark and builds the programs of
`tests/benchmarks/`: `bench_large_circuit`, `bench_solver_backends_ac`,
`bench_sparse_refactorize`, `bench_sparse_matrix_zero`,
`bench_device_stamping` and `bench_dc_thread_profile`. CTest does not run
them, CI does not build them, and their results are not published.
`tests/benchmarks/rc_ladder.py` prints a 200-section RC ladder netlist,
`tests/benchmarks/ring_oscillator.py` a ring oscillator of BSIM3 or BSIM4
inverters and `tests/benchmarks/logic_at_rest.py` chains of them of which one
switches. Measure a change of the solver on both kinds, circuits that move and
circuits at rest. Both the program and ngspice run them;
[KNOWN_ISSUES](../KNOWN_ISSUES.md#analyses) records how long each takes
and how to repeat the comparison.

## Figures of the documents

The figures are SVG files in `docs/figures/`. A figure with text has a
Japanese version, `<name>.ja.svg`, where the Japanese document needs one.

| Script | Draws | Needs |
| --- | --- | --- |
| `tools/guide_figures.py` | the figures of the README, the manuals and the examples, in both languages | `build/kirimaspice` for the waveforms |
| `tools/device_figures.py` | the figures of [DEVICE_MODELS](DEVICE_MODELS.md) | `build/kirimaspice` |
| `tools/solver_figures.py` | the figures of [SOLVER_ALGORITHMS](SOLVER_ALGORITHMS.md), except the circuit | `build/kirimaspice` and `build/tests/solver_guide_runs` |
| `tools/progress_figure.py <date>` | README progress and roadmap figures from the English and Japanese [checklists](../TODO.md) and [development plans](notes/status-plan.md) | — |

After changing a script, draw the figures again and look at both languages:
text may run out of its box in one of them. `rsvg-convert` or a browser
shows an SVG file. The scripts print the numbers that the documents quote.

## Debugging aids

- The default log level is `info` for a run and `warning` for `inspect`. `--log-level
  error|warning|info|debug` sets the lowest level shown on standard error
  (`src/main.cpp`). The `trace` messages in the code need a change to
  `main.cpp` to appear.
- `KIRIMASPICE_DEBUG_DUMP`, set to any value, writes the MNA system of
  the second Newton iteration of each DC solve to `debug_coo.txt`,
  `debug_csc.txt`, `debug_b.txt` and `debug_x.txt` in the current
  directory ([Reference Manual](REFERENCE_MANUAL.md#environment-variables));
  a mixed-signal session does not read it.
- `--raw-out` and `--raw-binary-out` write the signals that `.SAVE` selects for operating point, DC sweep, AC, transient and periodic steady state.
  A noise analysis writes separate plots for densities and integrated noise regardless of `.SAVE`.
  The [Python tools](USER_MANUAL.md#use-the-python-tools) let you select an ASCII plot by index. The REPL uses the first real plot.
- Use `--result run.json` to inspect the [final result](RUN_RESULT.md). To check run control and retries, run
  `ctest --test-dir build -R '^cli_(run_control|run_result|nonconvergence|retry_step)$' --output-on-failure`.

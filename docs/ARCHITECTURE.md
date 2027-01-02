# Architecture

[日本語](ARCHITECTURE.ja.md) · [Project README](../README.md) · This English text is the main version; the Japanese version follows it, and where they differ, this text holds.

**Checked CLI analysis selection and output at `94cf1ba8` on 2026-12-31.**
Earlier reviews covered the architecture at `60c52d5` (2026-12-06), the file, class and function names
at `5f79260` (2026-12-27) and the model integration paths at `bbf12e0`.
This document describes how
kirimaspice is built: the parts of the library, the path a netlist takes
through them, and the places where the design is not yet as intended. It
was written by reading the code; what was also run says so. Places are
given by file and function, not by line. For working on the code, see
[DEVELOPMENT](DEVELOPMENT.md); for terms, the [Glossary](GLOSSARY.md).

## Contents

- [Overview](#overview)
- [Directories](#directories)
- [A run of the program](#a-run-of-the-program)
- [Parser](#parser)
- [Circuit](#circuit)
- [Devices](#devices)
- [Equations and linear solvers](#equations-and-linear-solvers)
- [DC analysis](#dc-analysis)
- [Transient analysis](#transient-analysis)
- [AC analysis](#ac-analysis)
- [Other analyses in the library](#other-analyses-in-the-library)
- [Where the design is not yet as intended](#where-the-design-is-not-yet-as-intended)

## Overview

kirimaspice is a static library, `kirimaspice_lib`, and a program,
`kirimaspice`, that reads the command line and calls the library
(`src/main.cpp`). The library parses a netlist into a circuit and a
configuration, builds the equations of modified nodal analysis (MNA) from
the devices, solves them with KLU, and writes the results.

```mermaid
flowchart LR
    N[netlist file] --> P[NetlistParser<br/>parse_file]
    P --> C[CircuitGraph<br/>devices, nodes, branches]
    P --> S[SimulationConfig<br/>analyses, options, models]
    C --> X[expand_all_subcircuits]
    X & S --> M{main.cpp<br/>runs the analyses<br/>the parser read}
    M --> DC[DCSolver]
    M --> PS[PeriodicSolver]
    PS --> TR[TransientSolver]
    M --> TR
    M --> AC[ACSolver]
    DC & TR & AC --> K[KLU through<br/>ISparseLinearSolver]
    DC & TR & AC -->|results| W["main.cpp calls the writers<br/>in src/output"]
```

The program is one of three targets that link the library. The shared
library `kirimaspice_c` gives a host program the C interface of a
transient session, and the test programs link the library directly:

![The static library kirimaspice_lib links the dependencies that CMake fetches and SuiteSparse from the system. The program kirimaspice, the shared library kirimaspice_c and the test programs link it. The Python tools run the program, the kirimasim-ams VPI plugin loads kirimaspice_c, and CTest runs the tests.](figures/build-targets.svg)

## Directories

The headers are in `include/kirimaspice/<directory>/`, the sources in
`src/<directory>/`, and the namespaces are mostly `kirimaspice::<directory>`.
The exceptions: `core/types.hpp` and `core/matrix_types.hpp` are in
`kirimaspice`; `FourierAnalyzer`, `PoleZeroSolver` and
`TransferFunctionSolver` are in `kirimaspice`, not `kirimaspice::solvers`;
the second half of `core/device_utils.hpp` is in
`kirimaspice::device_utils`; and `transient.h`, at the top of
`include/kirimaspice/`, is a C header whose names start with
`kirimaspice_`.

| Directory | Holds |
| --- | --- |
| `parser` | `NetlistParser`: preprocessing, lines, directives, element lines, expressions |
| `circuit` | `CircuitGraph`: nodes, devices, branches; `SubcircuitDefinition` and expansion |
| `devices` | the `Device` base class and the device models |
| `solvers` | DC, transient, AC and the other analyses; `ConvergenceChecker`; the linear-solver interface and KLU |
| `analysis` | Monte Carlo, worst case, optimization with NLopt, BSIM4 parameter extraction |
| `measure` | `MeasureEngine` for `.MEASURE`-style measurements |
| `output` | SPICE3 raw (ASCII and binary, and the plots of the command `write`), CSV of AC, `.DISTO` and `.MC`, the text tables of `wrdata`, Touchstone, WAV and optional HDF5 |
| `core` | types (`SimulationConfig`, `IntegrationMethod`), matrices (`SparseMatrix`, `MNASystem`), constants, device helpers, derivatives (`Dual`) |
| `util` | headers only: string helpers, the constants, `.FUNC` functions and names of expressions, scale factors (`units.hpp`) and source syntax, and `MemoryPool` |

`include/kirimaspice/transient.h` is the C interface of a mixed-signal
transient session (see [Transient analysis](#transient-analysis));
`src/solvers/transient_c.cpp` implements it, and CMake builds it into the
shared library `kirimaspice_c`.

Parts that several places share:

| Part | Does |
| --- | --- |
| `circuit/behavioral_lines` | writes the lines of `B`, `E`, `G`, `R`, `C` and `L` that hold an expression of the solution in one form |
| `circuit/signal_expression` | compiles such an expression, and one in `par('...')`, once and evaluates it at each point |
| `util/time_functions` | the list of the functions over the time: `ddt`, `sdt`, `idt`, `idtmod`, `delay`, `absdelay` |
| `solvers/output_signal` | reads an output such as `v(a,b)`, `i(V1)` or `@M1[gm]` and finds its value in a solution |
| `solvers/operating_point_table` | the operating values of the transistors and diodes |
| `solvers/fourier_analyzer` | the harmonics of a signal and their table, for `.FOUR` and the command `fourier` |
| `solvers/step_check` | looks in the result of a transient for waveforms that its fixed step is too long for (`find_long_steps`); the program warns of them |
| `solvers/spectrum` | even times (`EvenTimes`), windows and spectra (`Spectrum`) for the commands `linearize`, `fft`, `psd` and `spec` |
| `solvers/named_results` | the results of noise, `.TF`, `.PZ`, `.SENS`, `.SP`, `.DISTO` and of a file as signals with names, for the commands (`NamedResults`) |
| `output/raw_plot_reader` | the plots of a raw file, for the command `load` (`read_raw_plots`) |
| `measure/analysis_measures` | the measures of an analysis, for its output and for the commands of a `.control` block |
| `analysis/run_control` | another program that follows and controls a run ([protocol](RUN_CONTROL.md)) |
| `output/run_result` | the file of `--result` ([format](RUN_RESULT.md)) |
| `output/output_paths` | checks for conflicts between input and output paths |
| `output/hdf5_writer` | groups results by run in a single file when built with [HDF5](notes/hdf5-output.md) |
| `devices/osdi_device` and `modules/osdi` | connect external models to the circuit as `N` elements when built with [OSDI](notes/verilog-a-osdi-plan.md) |

## A run of the program

`src/main.cpp` does the following:

1. Installs a logger that writes messages to standard error as
   `kirimaspice: <level>: <text>` after standard output is flushed
   (`StderrAfterStdout`), and reads the options (`-o`, `--raw-out`,
   `--raw-binary-out`, `--osdi`, `--hdf5-out`, `--wav-*`, `--log-level`, `--control`, `--set`, `--probe`, `--result`, `--version`, `--help`).
   An unknown option, a missing value or a second netlist is an error
   with exit code 2. The exit codes are kirimasim's: 0 finished, 1 an
   analysis failed, 2 an error of the command line or the input (an
   output file that cannot be written, `output::OutputFileError`,
   included), 3 an internal error.
   With `inspect` as the first word, the rest is `parser::inspect_netlist`.
   `--osdi` and `--hdf5-out` are batch options and cannot be used with `--control`.
2. If given `--osdi`, opens the trusted library at the absolute path with `open_trusted_osdi`.
   Then calls `NetlistParser::parse_file`, which returns the circuit and a
   `SimulationConfig`. With `.STEP param`, steps 2 to 5 run once for each
   value of the parameter: the netlist is parsed again with that value
   given, and each run's results follow a line `=== Step <name> =
   <value> ===`; of several `.STEP` lines, the first is run. With
   `.TEMP`, the first temperature becomes the base temperature.
3. Calls `CircuitGraph::expand_all_subcircuits`. Expansion is the
   program's step, not the parser's. A netlist with an `A` element (a
   mixed-signal bridge) is then an error with exit code 2: it needs a
   mixed-signal session.
4. Takes the analyses from what the parser recorded in `SimulationConfig`.
   `control_sweeps.order` lists each as an `AnalysisRequest`: the commands of a
   `.control` block, then the lines. What the netlist asks for is in
   `op_requested` (`.OP`), `dc_sweep_enabled` (a complete `.DC`),
   `tran_requested` (a complete `.TRAN`), `ac_requested` (`.AC`),
   `pz.enabled` (`.PZ`), `tf.enabled` (`.TF`), `sensitivity.outputs` and `ac_sensitivity` (`.SENS`),
   `sparam.enabled` (`.SP`), `distortion.enabled` (`.DISTO`) and `noise.enabled` (`.NOISE`).
   The `op`, `dc`, `tran` and `ac` commands of
   a `.control` block set the first four as their directives do. So an
   analysis line counts as every other directive, after continuation
   lines, `.INCLUDE`, `.LIB` and `.IF`; a netlist with none of them runs
   the operating point as for `.OP`. With `.OP` and a DC sweep, both run.
5. If `periodic` is set, `run_analyses` calls `run_periodic`, which uses `solvers::PeriodicSolver`
   to run [`.PSS`](PERIODIC_ANALYSIS.md) alone, and returns. Otherwise it runs the requested
   analyses once per `.TEMP` value with
   that temperature in its `SimulationConfig` (once without `.TEMP`), in
   that order, and writes their results. Where values of the
   netlist read `TEMPER`, the parser sets
   `SimulationConfig::read_at_temperature`: it parses the netlist again, with
   the same random numbers, and gives an expanded circuit for one
   temperature. This step takes the circuit of each value from it, and
   `DCSolver::solve_sweep` that of each point of `.DC TEMP`. A `.DC PARAM`
   takes its circuits from `SimulationConfig::read_with_parameters`, which every
   netlist has: it reads the lines with other values of parameters, without
   running the `.CONTROL` block again, and makes the alterations in force:

| Netlist has | Runs | Standard output | Files |
| --- | --- | --- | --- |
| a complete `.DC` | DC sweep, then the measures of `.MEASURE DC` | a summary, then the table of `.PRINT DC`, then the measures | raw (ASCII, binary), HDF5 |
| `.OP`, or no analysis line | operating point | `V(...)` and `I(...)` | raw (ASCII, binary), HDF5 |
| `.PZ` | poles and zeros | the DC transfer gain and the requested roots | none |
| `.TF` | transfer function | the gain, and the input and output resistances | none |
| `.SENS` | sensitivity | DC output and parameter derivatives, or complex AC derivatives at each frequency | none |
| a complete `.TRAN` | transient, then `.FOUR` for each of its signals and the measures of `.MEASURE TRAN` | the results of `.FOUR`, then the table of `.PRINT TRAN`, then the measures | raw (ASCII, binary), WAV, HDF5 |
| `.PSS` alone | driven periodic steady state | points, corrections, period evaluations, steps, iterations, residual ratio and elapsed time | one period in raw (ASCII, binary) |
| `.AC` | AC, then the measures of `.MEASURE AC` | the table of `.PRINT AC`, then the measures | complex raw (ASCII, binary) and always `<base>_ac.csv` |
| `.SP` | S-parameters | none | always `<base>.s<N>p` for N ports (Touchstone) |
| `.MC` | after all others: the operating point, the DC sweep, the transient and AC again and again (`analysis::run_monte_carlo`) | the statistics of their results | always `<base>_mc.csv` |
| `.WCASE`, `.OPTIMIZE` | after `.MC`: the analyses that give the output, for each set of parameter values (`WCaseAnalyzer`, `CircuitOptimizer`) | the limits; the optimum | |
| `.DISTO` | distortion | the tables of `.PRINT DISTO` | always `<base>_disto.csv` |
| `.NOISE` | noise | the output noise and the input-referred noise at each frequency, then their totals over the sweep | two plots of spectral densities and integrated noise in raw (ASCII, binary) or HDF5 |

Raw, WAV and HDF5 output require explicit paths. Give `--hdf5-out` a new file name.
When several analyses write to one raw file, their plots appear in order. Under a `.TEMP` list of several values
the raw files hold the plots of every run, and the WAV, CSV and Touchstone
names of a run carry its temperature (`out_27C.wav`, `out_ac_27C.csv`);
under `.STEP param` they carry the parameter and its value
(`out_rv_1000.wav`). A `.FOUR` line is evaluated inside the transient
solver, and the command `fourier` with the result that the transient left; both call `FourierAnalyzer`.

With `--control=stdio`, `analysis::RunControl` speaks [the protocol](RUN_CONTROL.md) with another program. It is the
`solvers::TransientMonitor` of the transients: `TransientSolver` hands it each accepted point once it is ready for the next
step, and waits until the call returns. So a pause is a call that takes longer, all on one thread, and the end of a run
is an exception out of it (`solvers::RunStopped`). `RunControl` writes the points into the plot of the binary raw file
(`output::GrowingRawPlot`) as they come. Within the call, `TransientSolver::change` takes new settings and element values: it checks all of them, applies them,
and the loop of the steps plans the rest of the run anew. The names of the settings are those of `.OPTIONS`, from the tables in
`parser/transient_options`, which `.OPTIONS` itself reads. `std::cout` goes through it too, so results are printed with `std::cout` and never with `stdout`.

Since v0.0.6, both fixed and adaptive stepping call `TransientSolver::retry_failed_trial` when
the final trial hits the Newton limit. With [`retryStep/1`](RUN_CONTROL.md#retrying-a-transient-step-that-did-not-converge) enabled,
`RunControl::retry` waits for the host. The failed point never reaches the waveform.
A retry starts at the same time with the same step size and integration formula.
The next accepted point triggers another pause.

The values of `--set` are in one `parser::GivenValues`, which goes to every reading of the netlist. The settings become an `.OPTIONS` line behind
the others, the times stand in for those of the `.TRAN` lines, and the elements get their values once the circuit is built, before a command of
the `.control` block changes it. The signals of `--probe` are there too, as a `.PROBE` line behind the others.

## Parser

| File in `src/parser/` | Content |
| --- | --- |
| `netlist_parser.cpp` | the steps below, the lines of subcircuit bodies, a netlist read again for a temperature, `ExpressionEvaluator` |
| `netlist_text.cpp` | comments, continuation lines, `.INCLUDE`, `.LIB`, `.IF` |
| `directives.cpp`, `option_directives.cpp`, `output_directives.cpp`, `optimization_directives.cpp` | analyses, settings, outputs and objectives |
| `given_values.cpp` | the values of `--set` and the signals of `--probe` |
| `transient_options.cpp` | the options of `.OPTIONS` for a transient, as tables, also for changes during a run |
| `definitions.cpp` | `.MODEL`, `.SUBCKT` |
| `elements.cpp` | the element lines, with `B` and the source waveforms |
| `element_words.cpp` | which words of an element line are its nodes, the elements that it names and its model, for the lines of subcircuit bodies and for `inspect` |
| `inspect.cpp` | the command `inspect`: the circuit as [JSON](INSPECT.md), from the lines of the netlist, with the places in the files that `SourceLines` keeps |
| `semiconductors.cpp` | the lines of diodes, transistors, switches and thyristors |
| `current_probes.cpp` | the 0 V sources that read the current of a terminal, for `B` expressions and for the outputs |
| `binned_models.cpp` | the card of a transistor by its size (`nch.1`, `nch.2`) |
| `control_syntax.cpp`, `control_bindings.cpp`, `control_output.cpp`, `control_commands.cpp`, `control_alterations.cpp` | read a `.CONTROL` block, manage plots, write results and run commands in order |
| `control_words.cpp` | the variables of `set` and the references to them (`$x`, `$v[2]`) |
| `control_functions.cpp` | the functions of `define`, the random numbers and the unit of angles (`CommandFunctions`) |
| `control_results.cpp` | the expressions of commands with results: points of waveforms, measures, and whole waveforms (`ComputedWaveform`) |
| `parse_state.cpp` | `ParseState`, and single values |

`NetlistParser::parse_file` works in steps:

1. Preprocessing of the text: the CR of each CR LF line end is removed
   as a file is read; then `.INCLUDE` (recursive, with cycle
   detection; `.INC` is its short form), `.LIB` sections (nested up to
   10 deep), and continuation lines. Included files are inserted. A
   continuation line that is joined, and each line that step 2 takes out,
   leaves an empty one, so a line of the text keeps its number to the end, also
   in a `.SUBCKT` (`SubcircuitDefinition::add_line`). `SourceLines` has the
   file of each line and its number there. A warning takes them as it writes
   out a `LineNumber`, and an error as it leaves `NetlistParser::parse_file` or the
   reader of the body lines (`SourceLines::placed`).
2. Resolve the global `.PARAM` definitions, keeping any parameter overrides
   supplied by the caller. Use these values to select conditional branches
   and to write the value of each `{...}` into the lines of the analyses, `.OPTIONS` and others
   (`evaluate_directive_values`), write each current of a terminal in the lines with outputs as `i(<label>)` and note its
   terminal (`read_output_probes`), then extract the `.CONTROL` block.
3. Two scans of the text before the elements are read: the elements whose current an
   `I(...)` of a `B` expression reads, which get a 0 V source in series
   (`read_current_probes`; `I(R1)` reads the current of `v_R1`), and the
   `.MODEL` cards that a line cannot be read without: those named like a type
   keyword such as `NPN`, and the cards of one transistor for several sizes
   (`read_model_context`).
4. A PEGTL pass. The grammar only splits the text into a title line and
   other lines; each line goes to `process_line`, where the parsing is
   hand-written tokenising (`util::split_netlist_tokens`). Text that the
   grammar cannot read is a `ParseError`, not dropped.
5. The lines held back because they named a model or a subcircuit
   defined later ("deferred elements", see below), parsed again.
6. The resolution of references between elements: the controlling
   sources of `F` and `H`, the inductors of `K`.
7. Process the `.CONTROL` commands. `ControlAlterations` records each
   successful `alter`, and each `AnalysisRequest` how many come before it.
   `select` undoes or replays the changes between two requests.
   `LineAnalyses` adds the lines of the netlist, where `run` stands or at
   the end. A `reset` runs steps 2 to 6 again with the parameters of `alterparam`,
   and an `option` with its options behind the lines of the netlist and the changes of `alter` made again
   (`ReadingChanges`); the commands go on with the new circuit. The program then runs the
   analyses of each `ControlledNetlist` in turn (`ControlSweeps::before_reset`).
   A command that needs a result, `let x=v(b)[3]`, runs the analysis before it at once
   (`solvers::run_requested_analysis`, on a circuit read again for it), and leaves the result in
   `AnalysisRequest::result`, from which the program writes its output later without computing it again.
   So do `wrdata` and `write`: they leave a `DataFileRequest` with the analysis, and the program writes the table
   (`output::write_data_table`) or the plot (`output::write_raw_plot`) with the other output.
   `linearize`, `fft`, `psd` and `spec` compute a result from such a result (`solvers::EvenTimes`, `solvers::Spectrum`), and leave it as
   a request of its own (`AnalysisRequest::derived`), for which the program runs no analysis.

```mermaid
flowchart TD
  A[FileInsertion] --> C[preprocess_continuations]
  C --> P[read_global_definitions] --> D[preprocess_conditionals] --> E[preprocess_control_blocks]
  E --> R["read_current_probes, read_model_context"]
  R --> G["PEGTL pass: process_line for each line"]
  G -->|directive| H["parse_*_directive"]
  G -->|inside .SUBCKT| I["the body, stored as text"]
  G -->|element| J["parse_*_device"]
  J -->|"UnresolvedDefinition"| K["deferred elements, parsed again"]
  K --> L["resolve the controlling sources of F, H and the inductors of K"]
  L --> N["execute_control_commands"]
```

Directives are handled before the check for a `.SUBCKT` body, so a
`.MODEL` inside a subcircuit is global (a second definition of a model
name is named in a warning); a `.PARAM` there is kept with the
body and is local to each instance. Inside a `.SUBCKT`,
element lines are stored as text and parsed at expansion, by the same
element parsers (see [Circuit](#circuit)). Nested
`.SUBCKT` definitions are an error. A directive the parser does not read
is ignored with one warning (`.TITLE` as not
supported); every directive read is recorded in
`SimulationConfig::directives_read`, from which the program names those
it does not run. An element of a letter outside `ABCDEFGHIJKLMOQRSTVXYZ` is
a `ParseError` (`is_element_letter`).

**Models and subcircuits defined after use.** The parsers of the elements
that name a model (diodes, BJTs, JFETs, MOSFETs, MESFETs, SCRs, TRIACs
and `A` bridges) throw `UnresolvedDefinition` when the model is not known
yet, that of `X` when the subcircuit is not, and a source waveform whose
omitted arguments default from `.TRAN` when no `.TRAN` has been read.
`process_line` stores the line, and after the PEGTL pass the stored lines
are parsed again; a model or subcircuit still missing is then a
`ParseError`, and a waveform in a netlist without `.TRAN` takes TSTEP = 0
and an unbounded TSTOP.

**Expressions** use ExprTk, set up in four places, each with its own
symbol table: element values in braces (`read_element_value` through the
`ExpressionEvaluator`), `.PARAM` (`evaluate_param_value`, with every
`.FUNC`; `read_global_definitions` reads the global `.FUNC` and `.PARAM`
lines before every other line and solves the definitions), subcircuit parameters
(`SubcircuitDefinition::substitute_parameters`, which sees the global
`.PARAM` values below the subcircuit's defaults, the instance values and
the `.PARAM` lines of the body), and `B` sources (`CircuitGraph`).
The first three know the same constants, `pi` and `e`
(`util::kExpressionConstants`), and, as ExprTk, compare names without
case. All four take the `.FUNC` functions from one place,
`util::ExpressionFunctions`, with the parameters of their scope, which a
function's body sees. In a body, a `B` line's expression is not evaluated
there: the instance's parameters are written into it as values
(`util::substitute_parameter_names`), as the top level does with the
global ones, and `substitute_parameters` hands the line on with them.

The result is `NetlistParseResult { std::unique_ptr<CircuitGraph>,
SimulationConfig }`. `SimulationConfig` (`include/kirimaspice/core/types.hpp`)
holds the analyses, the options and the models; `find_model` looks a model
up without regard to case.

## Circuit

`CircuitGraph` (`src/circuit/circuit_graph.cpp`) owns the nodes and devices.
`add_semiconductors.cpp` and `add_elements.cpp` construct the devices.


- Nodes are numbered from 0. Node 0 is ground, named `0`;
  `is_ground_name` also maps `gnd` in any case to it
  ([NETLIST_CONVENTIONS](spec/NETLIST_CONVENTIONS.md), rule 5).
- Node names are folded to lower case in `add_node`, `get_node_id` and
  `has_node`, so they are compared without case; the writers name the
  signals `v(<node>)` and `i(<source>)` in lower case through
  `include/kirimaspice/output/signal_names.hpp`.
- The 0 V source of an output such as `i(M1:s)` goes in when the line of `M1` is read
  (`apply_output_probes`). `label_branch` gives its current the name `M1:s` in
  `branch_names` and `current_branch`, and its node is one of `probe_nodes`, which the
  output files leave out.
- `unknown_name` names the unknown of a row, `V(<node>)` or
  `I(<source>)`; when KLU finds a matrix singular, the solvers report its
  column through `solvers::factorization_failure` as `singular matrix:
  check V(b)`.
- `prepare` numbers the branches for a solver and looks for [nodes without a path to
  ground](spec/FLOATING_NODES.md): each device gives its `current_paths`, at DC and above,
  and `floating_groups` joins them. Only when there is such a group does the circuit get a
  `devices::GroundPath`, its last device, which carries the conductances to ground.
- Devices are held as `std::shared_ptr<Device>`, by name and in order.
- Every device whose current is an unknown of the equations is also kept
  in `voltage_sources_`, and its branch number is its position there:
  independent voltage sources (DC and waveforms, and the 0 V sources of
  `read_current_probes`), voltage-form `B` sources, `E`, `H` and the D/A
  side of an `A` bridge (`DacBridge`). Inductors have no branch: in DC
  they are a conductance of 10⁶ S.
- Node k is row k − 1 of the equations, and branch b is row
  (number of nodes − 1) + b. The size of the system is the number of
  nodes without ground plus the number of branches.
- A Boost.Graph `adjacency_list` receives a vertex per node and edges per
  device, but nothing reads it.

`expand_all_subcircuits` orders the subcircuit definitions, checks them
for cycles (`SubcircuitRegistry`), and expands instances until none is
left, since an expanded `X` line can add more. `expand_subcircuit_instance`
substitutes the parameters, maps the pins to the outer nodes, keeps ground
and global nodes, and names the inner nodes and devices `X1.n` and
`X1.R1`. It hands each body line to the `SubcircuitLineReader` that the
parser attached to the circuit (`BodyLineReader` in the parser):
`rename_body_line` renames the element, its nodes and the elements it
refers to, and `parse_element`, the element parsers of the top level, reads
the line with the models and parameters of the whole netlist. The
expansion then resolves the controls of `F` and `H`, the sources of the
`I(...)` of `B` expressions and the inductors of `K` that it added.

## Devices

Every device derives from `Device` (`include/kirimaspice/devices/device.hpp`):

| Method | Used for |
| --- | --- |
| `nodes()` | the terminals |
| `is_linear()`, `is_dynamic()` | which stamps the solvers call |
| `is_linear()`, `is_static()` | what a transient keeps from step to step: the matrix entries of a linear device may depend only on the step's length and method; a static one has the same entries at every step and no right-hand side |
| `stamp_dc_linear`, `stamp_dc_nonlinear`, `stamp_gmin` | DC: the linear part, the Newton linearisation at the present solution, the gmin conductances |
| `stamp_transient(mna, v, dt, method, ...)` | transient: the companion model of the integration method |
| `stamp_ac`, `linearize_at` | AC: the small-signal stamp at the operating point |
| `save_state`, `restore_state`, `reset_state`, `accept_solution` | the history of a transient, kept or rolled back per step |
| `checkpoint` | a restore point of that history that a mixed-signal session rolls back to, over any number of steps |
| `rhs_rows_covered_by_matrix` | whether every right-hand-side row a stamp writes also has a matrix entry, so that the current-law check can skip the scan of the whole right-hand side |
| `append_charges` | the charges and fluxes that the adaptive step control watches |
| `get_charge`, `get_flux` | the accepted charge or flux |
| `get_noise_sources` | noise |
| `get_parameter`, `set_parameter`, `get_perturbable_parameters` | sensitivity, worst case, optimization |

A stamp writes the linearised companion of the device, so a solver solves
G·x = b for the new solution, not for a correction. Stamps are `const`
methods; the history they need is held in `mutable` members.

Temperature is not part of the interface: models that depend on it have
their own `set_temperature`, and `apply_temperature_to_devices`
(`src/solvers/temperature_utils.cpp`) calls it type by type.
`DCSolver::solve`, `DCSolver::solve_sweep` and `TransientSolver::solve`
call it at their start with `SimulationConfig::temperature`, 27 °C unless
`.TEMP` or `.OPTIONS TEMP` gives another, so every analysis evaluates the
devices at the circuit temperature, also without `.TEMP`; the other
analyses take their operating point from `DCSolver::solve`. The MESFET,
the SCR and the TRIAC have no temperature model: the function gives them
the temperature for their noise sources only. The passive
devices other than the resistor, the sources and the `A` bridges are not
among them, and the function skips them. The diode, the
BJT, the level-1 MOSFET and the resistor keep a parameter set through
`set_parameter` at TNOM and scale it to the present temperature.

| Family | Files |
| --- | --- |
| passive, coupling, lines, switches | resistor, capacitor, inductor, mutual_inductance, tline_lossless, tline_lossy (with line_exponentials, its responses in time), switch |
| sources | voltage_source, current_source (both with a waveform of `waveform.hpp`; random_waveform for `TRNOISE` and `TRRANDOM`), behavioral_source (with frequency_response, the table of `FREQ`, and rational_response, its response in a transient), vcvs, vccs, cccs, ccvs |
| diodes and bipolar | diode, piecewise_diode (a card with `RON`, `ROFF`, `VFWD` and the like), bjt (bjt_npn and bjt_pnp are aliases), epitaxial_layer (a bipolar transistor's layer of `RCO`, `<name>#rco`) |
| MOSFET | mosfet_base, mosfet_level1, mosfet_level3, mosfet_bsim3 (with bsim3_core), mosfet_bsim4 (with bsim4_core and its parameters; bsim_equations has the equations that BSIM3 and BSIM4 share), mosfet_sic, finfet |
| power and others | power_mosfet (cards of type `VDMOS`: the channel, and the drain resistance `<name>#rd`; the body diode is a diode), self_heating (`THERMAL`: `HeatedElement` evaluates one part of a device at the temperature of a node, and `HeatPath`, `<name>#thermal`, carries its heat to the ambient), gan_hemt, vdmos (`LEVEL=20`), igbt, jfet, jfet_level2 (the model of Parker and Skellern), mesfet, scr, triac |
| mixed-signal boundary | bridge (`DacBridge` and `AdcBridge`, the `A` element) |

The MOSFET models are class templates over `Polarity` (`polarity.hpp`).
The GaN HEMT, IGBT, JFET, MESFET, SCR and VDMOS are templates over their
own polarity enums (`GaNPolarity` and so on), in their headers only; level
1, level 3, BSIM3, BSIM4, SiC and FinFET are instantiated
explicitly in their `.cpp` files. Levels 1 and 3 share their bulk
junctions, `MosBulkJunctions` (`mosfet_junctions.hpp`), gate overlaps,
`GateOverlapHistory` (`mosfet_overlap.hpp`), intrinsic gate capacitances,
`meyer_fractions` and `MeyerGateHistory` (`mosfet_meyer.hpp`), and channel
noise, `mos_channel_noise` (`mosfet_noise.hpp`). The bipolar transistor is
`BJT<BJTPolarity>`, instantiated for NPN and PNP in `bjt.cpp`;
`BJT_NPN` and `BJT_PNP` are aliases. Its currents and analytic derivatives
come from `BJT::evaluate` in DC, AC, transient and noise analysis. Its
junction charges give the capacitances. The JFET (`J`, `NJF` and `PJF`
cards) integrates its gate junctions' capacitances as capacitors are
integrated, through `device_utils::CapacitorHistory`. The JFET of level 2,
`JfetLevel2`, is a class of its own. Its channel is evaluated once with
`core::Dual`, which gives the derivatives by the gate voltages and by their
averages. The averages are nodes of the circuit, so AC, `.PZ` and `.DISTO` see them
without code of their own. The MESFET and this JFET split the change of the
gate's charge between source and drain with `device_utils::split_gate_charge`.

The channel equations of BSIM3 (`BSIM3Core`), of BSIM4 (`BSIM4Core`) and of
level 3 (`MOSFET_Level3::evaluate_forward`) are templates of the scalar
type. With `Real` they give the values, such as the currents that BSIM4's
noise takes; with
`core::Dual` (`core/dual.hpp`), a value that carries its derivatives, one
evaluation gives the drain current with g<sub>m</sub>, g<sub>ds</sub> and
g<sub>mb</sub>. A change of an equation changes its derivatives with it.

An iteration needs the currents and charges of a transistor at the same
voltages several times: for the stamps, for the check of Kirchhoff's current
law and for the history of an accepted point. `MOSFET_BSIM3` and
`MOSFET_BSIM4` keep the results of the last voltages (`core::LastResult`,
`core/last_result.hpp`) and forget them when the temperature or a parameter
changes. An AC analysis, whose threads share the devices, does not use them.
In a transient, both also take the tangent at their last evaluation
for voltages very close to it (`evaluation_point`, as far as
`core::TangentReach` allows; the solver passes `RELTOL`
with `Device::set_transient_tolerance`). Where that evaluation was belongs to the
state of the device, which `save_state` and `checkpoint` keep, so that a step
taken again gives the same numbers.

## Equations and linear solvers

- `SparseMatrix` (`include/kirimaspice/core/matrix_types.hpp`) is a list of
  (row, column, value) entries. `add_entry` keeps zeros, so the pattern of
  a circuit stays the same from one iteration to the next. `to_csc` sums
  duplicate entries into the compressed-column form KLU takes.
  `MNASystem` holds G, b and x; `ComplexMNASystem` is its AC counterpart.
- The solvers reach a linear solver through `ISparseLinearSolver`.
  `choose_backend` (`src/solvers/solver_factory.cpp`) takes an override a
  library caller set (`set_cli_backend_override`, which one unit test and
  one benchmark use), then the build default; the program sets none, and
  the environment is not read. KLU is the only
  backend.
  The DC and transient solvers take the backend, parallel stamping and the debug dump of
  `KIRIMASPICE_DEBUG_DUMP` as a `SolverExecution`
  (`default_solver_execution`); a mixed-signal session takes KLU on the
  caller's thread, without the other two.
- While the entries keep their order, `KLUSolver` adds each value at the place
  it had in the last matrix. Otherwise it converts the entries again and
  compares the compressed-column structure. A matching pattern reuses the symbolic analysis across Newton iterations
  and time steps. The numerical factorization then takes the pivots of the matrix
  before, and the solver checks its solution; it chooses new pivots when the solution does not hold.
- `ParallelDeviceStamper` stamps devices on OpenMP threads, each into its
  own system, and merges them. It is used at 10 000 devices or more in
  DC; the transient threshold, 1 000 000, keeps it off in practice.

![A new matrix structure requires analysis, LU factorization and a solve. Changed values in the same positions require factorization and a solve. If only b changes, the solve reuses the LU factors.](figures/klu-factor-reuse.svg)

## DC analysis

The diagram shows the main loop of `solve_standard`. Selection of this
path or a stepping/continuation path is described below; the internal
loops of the other paths are not shown. Step limiting and dynamic gmin
are omitted, but convergence includes the step test and current balance.

```mermaid
flowchart TD
    I["Initial guess x_old"] --> Q{"Iterations left?"}
    Q -->|yes| S["Stamp devices into G and b"]
    Q -->|no| F["MAX_ITERATIONS"]
    S --> L["Factorize and solve G x_new = b"]
    L --> V{"Factorization and solve succeeded?"}
    V -->|no| E["SINGULAR_MATRIX / NUMERICAL_ERROR"]
    V -->|yes| C{"check_convergence"}
    C -->|yes| R["Store solution: SUCCESS"]
    C -->|no| U["x_old = x_new; next iteration"]
    U --> Q
```

`DCSolver::solve` (`src/solvers/dc_solver.cpp`) runs, in this order of
preference, source stepping, gmin stepping or continuation when an option
asks for it, and otherwise `solve_standard`, the Newton loop; with
`PSEUDO_TRANSIENT=1`, the pseudo-transient follows it at once, before the
other aids. When these fail, `solve_with_fallback` tries gmin
stepping and then source stepping, unless `OP_FALLBACK=0`. Where the
iteration still does not settle, it tries gmin stepping by decades from
10 mS, and last the pseudo-transient (`solve_with_pseudo_transient`), each
step of which has to converge. A step of gmin stepping that fails is
halved, from the last one that converged.
Gmin stepping and dynamic gmin end with a solve of the
circuit without their shunt to ground, so a circuit with no path to
ground fails with them as without them.

- **Initial guess.** Zero, and the value of `.NODESET` at the nodes it
  names (`DCSolver::initialize_solution`); nothing is guessed from the
  kinds of the devices or their connections. With `.NODESET`,
  `DCSolver::solve` first solves with those nodes held at their values (as
  `.IC` holds its nodes) and then goes on from that point with the hold
  released, as SPICE does, so a nodeset chooses among the operating points
  of a circuit that has several.
- **Newton loop.** Build the system from the stamps, factorise, solve,
  and check convergence (`DCSolver::check_convergence`).
- **Convergence.** First the step: a node fails only when its change
  exceeds both `vntol` and `reltol` times its value (`abstol` for branch
  currents). Then Kirchhoff's current law at the new solution
  (`KclResidual` in `src/solvers/kcl_residual.hpp`, which
  `kirchhoff_current_law_holds` also uses): each device is stamped there
  into an empty system, its contribution G<sub>d</sub>·x − b<sub>d</sub> is its own
  current, and each row's sum must be below `reltol` times its largest
  contribution plus `abstol` (`vntol` for branch rows), plus 10<sup>−12</sup>
  of the magnitudes of its terms for rounding. The gmin that the iteration
  solved with (gmin stepping, dynamic gmin) and the held nodes are
  contributions too. A contribution may write a right-hand-side row that
  has no matrix entry (a current source does), so the check scans the
  whole right-hand side of each, skipping blocks of zeros, except for the
  resistor, the capacitor, the inductor, the held nodes and the gmin,
  whose rows all have matrix entries (`rhs_rows_covered_by_matrix`). The
  Newton iteration of a transient step takes the
  same test with each device's `stamp_transient` of that step
  (`TransientSolver::check_convergence`), so a stamp must not change the
  device's history; `accept_solution` advances it. The linear devices
  count there with their sum (`LinearStamps::sum_at`), and one by one only
  where the largest contributions of the others do not decide. There it comes first:
  `KclResidual` keeps the entries, which are the system of the next
  iteration if one is needed, and its sums with the factors at hand give the step
  that iteration would take. That step decides
  ([the rule](SOLVER_ALGORITHMS.md#decide-that-the-iteration-has-converged)).
- **Limiting.** The Newton step as a whole is not limited; as in SPICE,
  the devices limit their own voltages. The diode, the bipolar
  transistor (NPN and PNP) and the MOS bulk junctions of levels 1 and 3 limit
  how far a junction voltage moves from one iteration to the next
  (`core::limit_junction_step`, as SPICE does), the IGBT limits its V<sub>CE</sub>
  by SPICE3's rule for a FET's V<sub>DS</sub> (`core::limit_fet_drain_step`),
  and the MOSFETs of levels 1 and 3, BSIM4 and the MESFET limit V<sub>GS</sub> by SPICE3's
  rule for a FET's gate (`core::limit_fet_gate_step`) and V<sub>DS</sub> by the
  drain rule. The JFETs of both levels limit V<sub>GS</sub> and V<sub>GD</sub> by the junction rule, its counterpart
  for reverse bias and the gate rule (`core::limit_jfet_gate_step`). The three MOSFETs share `core::limit_fet_steps`, which limits
  V<sub>GD</sub> in place of V<sub>GS</sub> in reverse mode. Level 3 takes
  V<sub>BS</sub> of its channel from the junction as limited, and evaluates a
  step from above V<sub>DSAT</sub> to below it at its middle, where that is
  still above: with `KAPPA` its current rises there as a square root
  (`limit_saturation_step`). BSIM4 limits only
  its channel, not its junctions. BSIM4 and level 3 do not limit the channel at
  the first evaluation of a new device. An iterate that a limited stamp produced is not accepted as
  converged (`any_device_limited`). The voltages they limit from are part
  of the state that `reset_state`, `save_state` and `restore_state`
  handle.
- **DC sweep.** A nested `.DC` has the first source as the inner loop
  ([NETLIST_CONVENTIONS](spec/NETLIST_CONVENTIONS.md), rule 4). As in
  SPICE, each point starts from the solution of the point before it
  (`DCSolver::solve_sweep_point`) and takes at least two iterations. Where
  that does not converge, it is solved as an operating point is, from the
  initial guess. The first point of each inner sweep starts from the initial
  guess too. So a sweep up and a sweep down show the hysteresis of a Schmitt
  trigger, and `.NODESET` chooses the state of the first point only.
  An option that asks for source stepping, gmin stepping or continuation
  applies to every point, from its own start.

## Transient analysis

`TransientSolver::solve` (`src/solvers/transient_solver.cpp`) applies the
circuit temperature (27 °C by default), finds the starting point, and
steps in time.

- **Start.** With `UIC`, `initialize_uic_mode` starts from `.IC` and the
  `IC=` of capacitors and inductors (`apply_initial_condition`), and
  `solve_initial_point` solves the circuit that holds them for the point at
  time 0;
  otherwise the start is an operating point, solved with the `.IC` nodes
  held at their values (`DCSolver::hold_node_voltages`, a conductance of
  10¹⁰ S each), which the transient then releases.
- **Methods** (`IntegrationMethod`): backward Euler, trapezoidal (the
  default), BDF2 (`gear`, `gear2`, `bdf2`), BDF3 (`gear3`, `bdf3`), NDF2, and
  TR-BDF2, chosen with `.OPTIONS METHOD=`.
  `TransientSolver::stamp_devices_transient` passes the method and step size
  for the current solve to each device's `stamp_transient`, along with BDF
  coefficients or TR-BDF2 stage data as needed. The device combines these
  with its history to form the matrix and right-hand side contributions.
  The linear devices are stamped once per step, before the others
  (`LinearStamps` in `src/solvers/linear_stamps.hpp`). Their matrix entries are kept
  while the step's length, method and coefficients stay the same, and only
  their right-hand side is new; `restart_integration` drops them, since a host may have
  driven an `A` bridge to Z. In a circuit without other devices the LU factors are kept with them.
  Capacitive terms can use `device_utils::capacitor_companion`. Inductors and
  mutual inductances use its dual, `device_utils::inductor_companion`.
  A new model can reuse the [shared history code](../include/kirimaspice/core/device_utils.hpp)
  without implementing six formulas. For example, `MultistepHistory` keeps
  the three past endpoints needed by BDF3 and NDF2 separate from the TR-BDF2
  intermediate point. Restore the pre-trial state on rejection. Check
  [independently updated states](TRANSIENT_ANALYSIS.md#device-model-limits) individually.
- **Fixed steps, the program's default.** The step is the shorter of
  TSTEP and TMAX (`main.cpp`; the parser sets TMAX to TSTEP when it is
  absent or 0). `run_timestepping_loop` ends a segment at each source
  breakpoint (`Waveform::breakpoints`: the corners of `PULSE`, the points
  of `PWL`, the delays of `SIN` and `EXP`), so a point lies on each; the
  steps then return to the grid. `restart_integration` resets the order
  and the step history, and leaves the predictor the breakpoint's values. A switch that turns inside
  a step ends it there in the same way (`retry_at_switching`). BE starts the run (two BE steps for BDF2).
  BDF3 and NDF2 take two BDF2 steps after BE. TR-BDF2 uses SDIRK2 for the
  step after an event. A step that fails is tried again with
  backward Euler, then with the step halved, up to 15 times. The whole step
  behind a halved one grows too much for a multistep formula, and
  `fixed_step_method` gives it another one. There is no control by the
  truncation error.

  ```mermaid
  flowchart LR
    S["step with the method"] -->|converged| OK[accept, next step]
    S -->|failed| B["backward Euler, same step"]
    B -->|converged| OK
    B -->|failed| Q{"15 halvings done, or<br/>the step at its minimum?"}
    Q -->|no| H["halve the step"] --> S
    Q -->|yes| E[the transient fails]
  ```
- **Adaptive steps, with `ADAPTIVE_STEP=1`.** `solve_timestep_adaptive`
  estimates the local error of the formula in use from the distance of the
  new point to the curve through the points before it (`error_factor`), for
  the node voltages and for the charges that the devices report
  (`append_charges`, `charge_error`). `ERROR_EST=physical` compares the
  voltages with a second solution instead.
  A named formula disables automatic order selection. Only `METHOD=auto`
  or an omitted `METHOD` lets the order vary. The transient session takes
  fixed steps only.
- **Accepting a step.** `accept_timestep_solution` passes the node
  voltages, with ground as element 0, to every device's `accept_solution`;
  mutual inductances are accepted last, after their inductors.
- **TR-BDF2** takes a trapezoidal stage over γ·Δt (γ = 2 − √2), with the
  sources at t + γ·Δt, and a BDF2 stage to Δt. The transmission lines
  ignore the first stage. Only accepted endpoints enter the predictor.
  KLU reuses numerical LU factors if both the structure and every value
  of the assembled matrix are unchanged.
- **Sessions, in the library.** `TransientSession`
  (`src/solvers/transient_session.cpp`) runs one fixed-step `.TRAN` for a
  mixed-signal host. `advance` takes at most one step through the same
  `TransientSolver::fixed_step` as the program's path, `commit` makes the
  point final, and `rollback` returns the solver's history and every
  device, through its `checkpoint`, to the last commit. `drive` and
  `drive_voltage` change the inputs of the `A` bridges and the value of a
  constant independent voltage source at a committed point.
  `include/kirimaspice/transient.h`
  gives the same to C ([MIXED_SIGNAL](MIXED_SIGNAL.md)).

## AC analysis

The operating point is shared by all frequencies. The boxed part runs
independently for each frequency; OpenMP can distribute those solves.

```mermaid
flowchart TD
    D["Solve DC operating point"] --> Q{"DC converged?"}
    Q -->|no| E["AC analysis fails"]
    Q -->|yes| L["linearize_at: devices at the DC bias"]
    L --> F["Generate frequency points"]
    subgraph EACH["For each frequency"]
        S["stamp_ac: complex system of size n"]
        S --> C["Convert to a real system of size 2n"]
        C --> K["Solve through ISparseLinearSolver"]
        K --> P["Recover the complex frequency point"]
    end
    F --> S
    P --> R["Collect points and failure status in ACResult"]
```

`ACSolver::solve` (`src/solvers/ac_solver.cpp`) solves an operating point,
linearises the devices there (`linearize_at`), and for each frequency
stamps `stamp_ac` into a complex system. The complex system of size n is
solved as a real system of size 2n, [Re −Im; Im Re], with the real
backend. The frequencies are solved in parallel with OpenMP, each with
its own solver. The inputs are the sources written with `AC`
([NETLIST_CONVENTIONS](spec/NETLIST_CONVENTIONS.md), rule 2).

## Other analyses in the library

| Analysis | Where | Reached from a netlist |
| --- | --- | --- |
| Fourier (`.FOUR`) | `FourierAnalyzer`, called by the transient solver | yes, with `.TRAN` |
| Temperature sweep (`.TEMP`) | `solve_temp_sweep` of the DC and transient solvers | `.TEMP` is, but not through these functions: the program runs the analyses once per `.TEMP` value itself (`run_analyses` in `main.cpp`) |
| Noise | `NoiseSolver`, adjoint method over `get_noise_sources`, at the frequencies of the AC sweep (`solvers::ac_frequency_points`) | yes, `.NOISE`: the input-referred noise over the gain from the input source (`NoiseSolver::solve` with the source's name), the totals by `solvers::integrated_noise` |
| DC sensitivity | `SensitivityAnalyzer`: for each parameter a device exposes (`set_parameter`) and each independent source's value, the small-signal circuit at omega = 0 (`ACSolver::solve_excited`) excited by the derivative of that device's part of the equations (`DCSolver::device_residual`, by a difference) | yes, `.SENS`: `SensitivityAnalyzer::analyze()`, at the operating point it solves |
| AC sensitivity | `SensitivityAnalyzer::analyze_ac` varies each parameter and uses finite differences of complex AC outputs at each frequency | `.SENS <outputs> AC ...` |
| Periodic steady state | `PeriodicSolver` runs `TransientSolver` over one period at a time and checks the initial and final states for agreement | `.PSS` alone |
| Transfer function | `TransferFunctionSolver`, the small-signal circuit at omega = 0 (`ACSolver::solve_excited`) with 1 at the input, then 1 A into the output | yes |
| Pole-zero | `PoleZeroSolver` linearizes at the operating point, the devices by their AC stamps; from five capacitances and inductances on, `pencil_roots` finds the roots as eigenvalues | `.PZ` |
| Distortion | `DistortionSolver`: the Volterra series around the operating point up to the third order. `DeviceCurvature` takes the second and third derivatives of each nonlinear device from differences of its `stamp_ac` over moves of its voltages, and chooses for each the move at which neighbouring estimates agree best. The products are solutions of the small-signal circuit (`ACSolver::solve_excited`) for the currents that these derivatives mix. A `B` source names what its expression reads (`Device::unknowns_read`) and says whether the stamps show all of it (`Device::missing_in_ac_stamps`) | yes, `.DISTO` |
| S-parameters | `SParameterSolver`: the small-signal circuit (`ACSolver::solve_excited`) driven at one port after the other; a port is a `VoltageSource` with its resistance inside, from `PORTNUM` or `.PORT`. `TouchstoneWriter` writes the file | yes, `.SP` |
| Parameter sweep (`.STEP`) | `ParameterSweepExecutor`, which parses the netlist again per point | yes, the first `.STEP` line, by parsing the netlist again in `main.cpp` |
| Monte Carlo | `analysis::run_monte_carlo`: each run reads the netlist again (`analysis::run_netlist`) with random functions (`util::RandomFunction`) that draw from a generator of its own, seeded by `MonteCarloExecutor::run_seed` from the base seed and the run, so the results do not depend on the number of threads. `MonteCarloExecutor` itself varies parameters of devices by its configuration | yes, `.MC`; the latter no |
| Worst case | `WCaseAnalyzer`: every combination of the limits of the parameters, the nominal case first | yes, `.WCASE` |
| Optimization | `CircuitOptimizer`, with NLopt. It and `WCaseAnalyzer` get their values from `analysis::OutputEvaluator`, which gives the outputs for one set of parameter values: of a netlist, read again each time, or of a circuit in memory. It runs the analyses by the same code as `run_netlist` | yes, `.OPTIMIZE` |
| BSIM4 extraction | `BSIM4ParameterExtractor`, with NLopt | no |
| Measurements | `MeasureEngine` (`src/measure`), on waveforms by the name of a signal; `measure::transient_measures`, `dc_sweep_measures` and `ac_measures` give it those of their analyses (`analysis_measures.hpp`) | yes, `.MEASURE TRAN`, `DC` and `AC`, each after its analysis |
| Mixed-signal transient | `TransientSession` with the `A` bridges, and its C interface `transient.h` (see [Transient analysis](#transient-analysis)) | no; the program rejects a netlist with an `A` element, and a host runs it, such as a VPI plugin of an HDL simulator that calls the C interface ([MIXED_SIGNAL](MIXED_SIGNAL.md)) |

These are tested as library calls; [KNOWN_ISSUES](../KNOWN_ISSUES.md#netlist-input)
lists the directives the program parses but does not run.

## Where the design is not yet as intended

- **Temperature is applied type by type** in
  `apply_temperature_to_devices`, which skips the types it does not list
  (see [Devices](#devices)).
- **The Newton loop is written several times**: in `solve_standard`, in
  source and gmin stepping, in the transient step, and in the two
  TR-BDF2 stages.
- **ExprTk is set up four times**, with different symbol tables, so an
  expression sees different names depending on where it is written.
- **Solvers change the devices of a `const CircuitGraph&`**: source values
  in a sweep, temperatures, and the state reset at the start of a
  transient. Analyses that run one after another share that state.
- **Some state is static.** The solver factory keeps the overrides set
  through `set_cli_backend_override` and its siblings in statics.
- **Unused parts.** The Boost.Graph of `CircuitGraph`, the extra internal
  nodes that BSIM4 declares through `extra_node_count` (the solvers take
  none), and `CircuitGraph::add_sin_voltage_source`,
  `add_pulse_voltage_source` and `add_pwl_voltage_source`, which only
  tests call (the parser uses `add_voltage_source_with_waveform`).

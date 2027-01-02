# kirimaspice Documentation Guide

[Project README](../README.md) · This English text is the main version; the Japanese version follows it, and where they differ, this text holds. · [日本語](README.ja.md)

**Updated 2027-01-01 for [v0.0.6](https://github.com/kurochan001/kirimaspice/releases/tag/v0.0.6).**
A host can control a transient, [retry a failed step](RUN_CONTROL.md#retrying-a-transient-step-that-did-not-converge) and read JSON results.
Give the output of `kirimaspice --version` when reporting a result. For a development build it names the commit.
Earlier measurements retain the version or commit used for the run.

In v0.0.6, use [`.PSS`](PERIODIC_ANALYSIS.md) for one period of a driven waveform,
[`--osdi`](notes/verilog-a-osdi-plan.md#run) for compiled Verilog-A models and
[`--hdf5-out`](notes/hdf5-output.md) for compressed archives. The last two options require a build with the feature enabled.
The [release notes](../CHANGELOG.md) cover complex AC raw plots and migration from SSF.

![Five paths from the README. To use it: Examples, User Manual, Reference Manual. From ngspice: Moving from ngspice, Netlist conventions, Known issues. To choose a model: Device models, What each includes, Known issues. To understand it: How the solver works, Transient analysis, Architecture. To connect or change it: Mixed-signal, Development, CLAUDE.md.](figures/documents-map.svg)

| Question | Start here | Then |
| --- | --- | --- |
| Something went wrong, or a result looks odd. What now? | [FAQ: short answers](FAQ.md#short-answers) | [Troubleshoot](USER_MANUAL.md#troubleshoot) |
| How does it compare with ngspice, Xyce, LTspice and others? | [README](../README.md#compared-with-other-spice-simulators) | [FAQ](FAQ.md#why-does-a-result-differ-from-ngspice) |
| How do I build it and run a first netlist? | [User Manual](USER_MANUAL.md) | [Examples](../examples/README.md) |
| What does an option, element, directive or output file mean? | [Reference Manual](REFERENCE_MANUAL.md) | [Glossary](GLOSSARY.md) |
| I have a netlist for ngspice. What do I change? | [Moving from ngspice](PORTING.md) | [NETLIST_CONVENTIONS](spec/NETLIST_CONVENTIONS.md) |
| Is this result right? What is known to be wrong? | [KNOWN_ISSUES](../KNOWN_ISSUES.md) | [FAQ](FAQ.md#results-and-accuracy) |
| How does the solver assemble a circuit matrix and find the next voltage? | [How the circuit solver works](SOLVER_ALGORITHMS.md) | [Architecture](ARCHITECTURE.md) |
| How are SPICE and Spectre related? What are the key references? | [A history of electronic circuit simulation](CIRCUIT_SIMULATION_HISTORY.md) | [Books and papers](CIRCUIT_SIMULATION_HISTORY.md#reading) |
| How do I choose transient settings and check waveform accuracy? | [Transient analysis](TRANSIENT_ANALYSIS.md) (draft) | |
| How do I connect SystemVerilog signals to SPICE nodes? | [Mixed-signal simulation](MIXED_SIGNAL.md) | [Session API](USER_MANUAL.md#embed-a-transient-session) |
| Which diode or transistor model do I need, and what does a parameter do to the curve? | [Device models in pictures](DEVICE_MODELS.md) | [Reference Manual: models](REFERENCE_MANUAL.md#models) |
| Which analysis answers my question? | [Choose the analyses](USER_MANUAL.md#choose-the-analyses) | [One amplifier, five analyses](../examples/README.md#one-amplifier-five-analyses) |
| Does a device model include noise, charge and temperature? | [What each device model includes](REFERENCE_MANUAL.md#what-each-device-model-includes) | [KNOWN_ISSUES](../KNOWN_ISSUES.md#device-models) |
| How do I repeat an analysis and compute with its results in the netlist? | [User Manual: a `.control` block](USER_MANUAL.md#compute-with-the-results) | [Reference Manual](REFERENCE_MANUAL.md#numbers-from-the-results-in-a-control-block) |
| Which harmonics are in a waveform, and what is its spectrum? | [FAQ](FAQ.md#how-do-i-get-the-spectrum-of-a-waveform) | [Reference Manual](REFERENCE_MANUAL.md#spectra-in-a-control-block) |
| How does another program read the circuit of a netlist? | [The circuit as JSON](INSPECT.md) | |
| How does another program pause a transient and draw its waveforms while it runs? | [Follow and control a run](RUN_CONTROL.md) | |
| How can a host change settings and retry a failed step? | [`retryStep/1` in v0.0.6](RUN_CONTROL.md#retrying-a-transient-step-that-did-not-converge) | [Node names in the final result](RUN_RESULT.md#nodes-that-did-not-settle) |
| How does another program read the measures and the reason of a failure? | [The result of a run](RUN_RESULT.md) | |
| How do I drive it from Python? | [User Manual: Python tools](USER_MANUAL.md#use-the-python-tools) | |
| How is the code organised? | [Architecture](ARCHITECTURE.md) | |
| How do I change the code, test it and push? | [Development](DEVELOPMENT.md) | [CONTRIBUTING](../CONTRIBUTING.md), [CLAUDE.md](../CLAUDE.md) |
| Which open-source tools can I use for verification? | [Tools and approved uses](OPEN_SOURCE_TOOLS.md) | [Expected values and reference data](DEVELOPMENT.md#expected-values-and-reference-data) |
| What has been agreed as a rule? | [docs/spec/](spec/) | |

## Use kirimaspice

- [User Manual](USER_MANUAL.md): building, writing a netlist, choosing the
  analyses, computing with the results in a `.control` block, saving and
  reading them, the Python tools, convergence, exit codes and troubleshooting.
- [Examples](../examples/README.md): 20 small netlists with their analytic
  solutions and figures, from a voltage divider to an amplifier, an inverter
  and a reflecting line; CTest checks each of them.
- [Device models in pictures](DEVICE_MODELS.md): choosing a diode or transistor
  model, which parameter shapes which part of a curve, and how closely the
  curves agree with ngspice-47.
- [Reference Manual](REFERENCE_MANUAL.md): the command line, environment
  variables, exit codes, netlist syntax, elements, models, directives,
  options, output formats, build options and the C interface of the
  transient session.
- [How the circuit solver works](SOLVER_ALGORITHMS.md): an RC circuit
  followed from its netlist to a matrix and to a point on a waveform, with
  a diode added to show Newton iteration.
- [Transient analysis](TRANSIENT_ANALYSIS.md) (draft): choosing the
  transient settings and checking the accuracy of a waveform.
- [Mixed-signal simulation](MIXED_SIGNAL.md): connecting SystemVerilog
  signals in kirimasim to SPICE nodes, with the M1–M5 results.
- [The circuit of a netlist as JSON](INSPECT.md): the output of
  `kirimaspice inspect`, for a program that draws the circuit.
- [Follow and control a run from another program](RUN_CONTROL.md):
  `--control=stdio`, for pauses and for waveforms while they grow.
- [The result of a run as JSON](RUN_RESULT.md): `--result`, with the
  exit code, the files read, the measures and the messages.
- [Moving from ngspice](PORTING.md): what is the same, how the commands
  map, and a checklist for a netlist.
- [FAQ](FAQ.md) and [Glossary](GLOSSARY.md): common questions and the
  terms the documents use.
- [KNOWN_ISSUES](../KNOWN_ISSUES.md): what is known to be wrong or
  missing, with the commit at which each was measured.
- The [development checklist](../TODO.md) records all 146 completed items. The [roadmap](../README.md#development-roadmap) also covers OSDI verification.

## Change kirimaspice

- [Development](DEVELOPMENT.md): the build for development, the tests,
  the checks before a push, CI, adding a device model, fixing a bug and
  the rules for expected values.
- [Architecture](ARCHITECTURE.md): the parts of the library and the path
  of a netlist through them.
- [CONTRIBUTING](../CONTRIBUTING.md): what contributions are accepted.
- [CLAUDE.md](../CLAUDE.md) and [AGENTS.md](../AGENTS.md): the rules for
  coding agents, which bind people too.

## Rules and specifications

The documents under [spec/](spec/) are decisions; each gives its status.

- [Driven periodic steady state](PERIODIC_ANALYSIS.md) includes command-line and C++ RC examples and a [specification](spec/PSS.md).
- [Model libraries of process design kits](spec/MODEL_LIBRARIES.md) gives the rules for reading them.
- [Nodes without a DC path to ground](spec/FLOATING_NODES.md) gives their voltages in each analysis.
- [Fixed steps that are too long](spec/FIXED_STEPS.md) gives the rule behind a warning, and where the iterations of a step start.
- [SCR and TRIAC operating regions](spec/THYRISTOR.md) covers breakover, holding and latch history.
- [NETLIST_CONVENTIONS](spec/NETLIST_CONVENTIONS.md): where SPICE dialects
  differ, the rules in which kirimaspice follows ngspice. Rules 1–5 were
  approved on 2026-11-14. Rule 6, on the mixed-signal boundary elements,
  was added on 2026-12-03 and approved on 2026-12-06. Rule 7, on
  end-of-line comments, was added on 2026-12-20 and is approved.
- [AI_POLICY](spec/AI_POLICY.md): how AI tools are used and who approves
  what (approved).

## Plans

The documents under [notes/](notes/) and the validation plan are plans
and proposals; each gives its status, and none of them is a decision until
a person approves it.

- [Results of the six development tasks](notes/status-plan.md) include measurements, decisions and acceptance criteria.
- [Is KLU enough for kirimaspice?](notes/klu-and-sparse.md) compares RC noise results and explains when to reconsider Sparse 1.3.
- [Verilog-A models through OSDI](notes/verilog-a-osdi-plan.md#run) covers the divider, macOS arm64 checks and [Linux x86-64 tests](notes/verilog-a-osdi-plan.md#linux-x86-64-verification) with BSIM-CMG.
- [Moving from SSF](notes/ssf-migration.md) and the [optional HDF5 output and reader](notes/hdf5-output.md).
- [Mixed-signal co-simulation with kirimasim](notes/mixed-signal-cosim-plan.md):
  original design options, M1–M5 acceptance criteria and implementation results.
- [Handoff of 2026-12-07](notes/claude-code-handoff-2026-12-07.md): what the
  review of the kirimasim series left here.
- [Validation improvement plan](VALIDATION_PLAN.md): the priorities for
  validating the existing implementation, with completion criteria
  (working draft).

## Project

- [SECURITY](../SECURITY.md): reporting a vulnerability.
- [CODE_OF_CONDUCT](../CODE_OF_CONDUCT.md): Contributor Covenant 2.1.
- [THIRD_PARTY_NOTICES](../THIRD_PARTY_NOTICES.md): the dependencies and
  their licenses.

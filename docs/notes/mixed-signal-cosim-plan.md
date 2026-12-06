# Mixed-signal co-simulation with kirimasim: plan

[日本語](mixed-signal-cosim-plan.ja.md) · [Documentation guide](../README.md) · This English text is the main version; the Japanese version follows it, and where they differ, this text holds.

The original proposal was written on 2026-12-02 against kirimaspice
`89da8a0` and kirimasim `78813921`. The sections from “Summary” onward record the original proposal and acceptance criteria.
For the implemented signal paths, scheduling and a runnable example, see the
[mixed-signal simulation guide](../MIXED_SIGNAL.md). What a person decided
is in [What was decided](#what-was-decided).

**Progress on 2026-12-03.** M1 and M2 provide fixed-step sessions, rollback,
D/A drives and A/D samples through the C++ and C APIs. The bridge models
were checked against ngspice 47. For M3, a local VPI bridge produced
identical digital transitions on a 1 ps grid in kirimasim 0.4.0
(`042c95bf5648`) and Icarus Verilog 13.0 for the sine comparator, RC
oscillator and three-bit SAR ADC. Both hosts support the six callbacks
and operations listed below, including ending the run with `vpiFinish`.
The time-zero implementation iterates in the writable phase with a limit
of 64 operating-point solves. In M4, native FST doubles for the RC circuit
matched the C session at all 11 committed times, including two early input
changes. A separate run stopped between analog points and recorded the final
voltage. Surfer 0.7.0 loaded the two voltages and digital marker together.
M5 adds a real-valued drive for a constant independent voltage source. A
three-level input drove an RC circuit within 3.51 µV of its analytic
response. A bidirectional GPIO used the digital output enable to separate
the drive from the analog readback. After release, its RC pull-up reached
the Schmitt threshold at 2,687,008 ps in both hosts (analytic 2,687,006.74
ps). Both tests used a 1 ps reporting tick.

## Contents

- [Summary](#summary)
- [Where things stand](#where-things-stand)
- [Ideas taken from elsewhere](#ideas-taken-from-elsewhere)
- [Three ways to connect the two simulators](#three-ways-to-connect-the-two-simulators)
- [How time advances](#how-time-advances)
- [The elements at the boundary](#the-elements-at-the-boundary)
- [Milestones](#milestones)
- [What kirimasim is asked for](#what-kirimasim-is-asked-for)
- [Decisions for a person](#decisions-for-a-person)
  - [What was decided](#what-was-decided)
- [Out of scope](#out-of-scope)
- [Sources](#sources)

## Summary

- **Goal.** Run a circuit in kirimaspice and a SystemVerilog design in
  kirimasim as one simulation with one time: digital outputs drive
  analog nodes, and analog voltages that cross thresholds become digital
  values. A SAR ADC, a comparator with its control logic, or a PLL's
  digital loop are the kind of circuit this is for.
- **Shape recommended.** A bridge library that kirimasim loads with
  `--vpi`. It links kirimaspice's library and advances a transient
  session of it from VPI callbacks. kirimasim stays the main loop, neither
  simulator depends on the other, and only the bridge knows both.
- **The rule of time.** The digital side never goes back in time. The
  analog side may take back what it computed since its last final point,
  which the transient already does for a rejected step.
- **What kirimaspice needs** before the bridge can exist: a transient that
  advances in pieces and can take back the last piece (M1), and elements
  at the boundary, a digital-to-analog source and an analog-to-digital
  threshold (M2). The bridge is M3; one waveform with both sides is M4;
  real-valued connections are M5.

## Where things stand

- **kirimaspice.** The [FAQ](../FAQ.md#how-is-kirimaspice-related-to-kirimasim)
  and the [glossary](../GLOSSARY.md) call co-simulation a goal for later;
  no plan existed. The transient runs in one call,
  `TransientSolver::solve(t_start, t_stop, timestep)`. The program uses
  fixed steps; a source breakpoint ends a segment, and integration
  restarts there with a backward-Euler step. A step that fails is taken
  back through the devices' `save_state` and `restore_state`. The adaptive
  path exists in the library only and is not yet correct
  ([TODO 2](../../TODO.md#2-analyses)). Some state is static and solvers
  change the devices of a `const CircuitGraph&`
  ([Architecture](../ARCHITECTURE.md#where-the-design-is-not-yet-as-intended)),
  and `src/solvers/dc_solver.cpp` reads an environment variable for a
  debug dump during a run. The parser has no `A` element.
- **kirimasim.** Its README puts analog and mixed-signal simulation
  outside its language targets. Its VPI subset today (checked in
  `docs/notes/vpi-execution.md` and `vpi-p1-proposal.md` at `78813921`):
  loading with `--vpi`; `cbAfterDelay` and `cbNextSimTime` in Pre-Active,
  `cbReadWriteSynch` after NBA, `cbReadOnlySynch` in Postponed,
  `cbValueChange` called synchronously after each effective change;
  deposits to variables with no delay, inertial or transport delay;
  `vpi_remove_cb`; real values; `vpi_get_vlog_info`. Selected and delayed
  net writes, `vpiFinish` and more object kinds come in its P5.6.
  Process control from Python is its P9 (proposed, not approved), and
  embedding as a library (`lib-create`) is in its P6.
- **Nobody owns the boundary.** Neither repository has a place for it,
  which is what this plan settles.

## Ideas taken from elsewhere

Only documentation was read; no code. Each idea is used as noted.

- **ngspice manual, version 47 (2026-08-11).** The `d_cosim` code model in
  chapter 8 holds a Verilog simulation, Verilator or Icarus Verilog's
  `libvvp`, inside ngspice, which leads. The manual calls such a
  sub-simulation one that cannot discard time steps, and asks for a
  Verilog time precision small against the transient step. Its bridges:
  `dac_bridge` (8.3.1) with `out_low` 0, `out_high` 1, `out_undef` 0.5,
  `input_load` 1 pF, `t_rise` 1 ns and `t_fall` 1 ns; `adc_bridge` (8.3.2)
  with `in_low` 0.1, `in_high` 0.9, `rise_delay` 1 ns and `fall_delay`
  1 ns. Used here: the digital side as the one that cannot go back, and
  the names and defaults of the bridge parameters (decision D3).
- **SpiceBind** (BSD-3-Clause; its README only). A VPI plugin that embeds
  ngspice in an HDL simulator, tested with Icarus Verilog and Verilator.
  A time barrier keeps either engine from running ahead, and when an HDL
  event falls inside an analog step, the step is repeated so that it ends
  at the event. Used here: the topology of way A and the retaken step.
- **Verilog-AMS LRM 2.4.0** (Accellera, 2014). Connect modules (7.5, 7.6)
  and their automatic insertion (7.8), the transition filter (4.5.8), the
  monitored events `cross`, `above`, `timer` and `absdelta` (5.10), and
  the mixed-signal simulation cycle with its synchronization loop (8.4,
  8.4.4, 8.4.5). Only the titles of clause 8 were read; nothing below
  depends on them, and they are read before M3's specification is
  written. Used here: the A/D and D/A elements as small connect modules,
  and writing analog values only when they move enough (M4).

## Three ways to connect the two simulators

| | A. Bridge in kirimasim's process (VPI) | B. Two processes over a socket | C. kirimaspice hosts kirimasim |
| --- | --- | --- | --- |
| Main loop | kirimasim | a separate driver | kirimaspice |
| What kirimasim needs | its VPI subset of today | P9's control protocol, with a stop on a value change | P6's embedding (`lib-create`) |
| What kirimaspice needs | a session API (M1, M2) | the session API behind a server | the session API |
| Cost of one synchronization | a function call | a round trip over a socket (not measured) | a function call |
| Possible from | M2's completion | P9's approval and implementation | P6's embedding |

**Recommended: A.** It needs nothing of kirimasim that is not there today
(apart from the checks under [What kirimasim is asked for](#what-kirimasim-is-asked-for)),
and the same session API serves B and C later, for crash isolation or a
driver in Python.

## How time advances

Time at the boundary is an integer count of ticks of kirimasim's global
time precision (`vpi_get(vpiTimePrecision, NULL)`); an analog time is that
count times the precision, computed once per point, and every point at
the boundary is a whole tick. The analog session keeps one saved state,
at its last final point, and can take back everything after it.

1. **End of a time slot.** Both sides are at T0: the analog point T0 is
   final, and kirimasim has reached Postponed of slot T0
   (`cbReadOnlySynch`). The bridge reads every D/A signal, applies the
   changes at T0 (each is a breakpoint: a ramp starts and integration
   restarts), and has the session advance from T0. The session stops at
   its own next point (one step by default; how far is the bridge's
   choice), at its breakpoints, or at the first A/D threshold crossing,
   located within the element's time tolerance and rounded up to a tick.
   Call the point it reaches T1. T1 is not final yet.
2. **Pace.** The bridge registers `cbAfterDelay` for T1 − T0 and returns.
   kirimasim runs its slots before T1. The pending callback also keeps
   kirimasim from ending at quiescence while the analog side has time
   left.
3. **No D/A change before T1.** The callback runs in Pre-Active of slot
   T1. The bridge makes T1 final and deposits the A/D values that the
   crossing at T1 gives, so kirimasim's processes see them in slot T1. At
   the end of slot T1, step 1 runs again from T1.
4. **A D/A change at Tx, before T1.** `cbValueChange` marks it, and the
   bridge registers `cbReadOnlySynch` for slot Tx once. At the end of slot
   Tx the bridge removes the callback at T1, takes back the analog side to
   T0, has it advance to exactly Tx, and makes Tx final. Step 1 then runs
   from Tx and applies the change. A crossing that the retaken piece finds
   before Tx, which a shorter step can find where the longer one did not,
   is put at Tx and counted.

```mermaid
sequenceDiagram
    participant K as kirimasim (digital)
    participant B as bridge (VPI library)
    participant S as kirimaspice session (analog)
    Note over K,S: both at T0
    K->>B: end of slot T0 (cbReadOnlySynch)
    B->>S: apply the D/A changes at T0, advance
    S-->>B: reached T1 (its next point, or the first A/D crossing)
    B->>K: register cbAfterDelay at T1
    alt no D/A change before T1
        K->>B: Pre-Active of slot T1
        B->>S: make T1 final
        B->>K: deposit the A/D values at T1
    else a D/A change at Tx before T1
        K->>B: value change, then end of slot Tx
        B->>K: remove the callback at T1
        B->>S: take back to T0, advance to Tx, make Tx final
    end
```

What follows from this loop:

- kirimasim never goes back. The analog side goes back at most to its
  last final point, by keeping there the kind of state it already saves
  for a rejected step.
- Digital activity that does not touch a D/A signal costs the analog side
  nothing: a clock inside the design does not shorten analog steps. A D/A
  signal that toggles every clock period limits the analog steps to that
  period, which no ordering avoids.
- The end of every piece is a kirimasim time slot (the pacing callback);
  with one step per piece, the default, so is every analog point. Analog
  values can therefore be written into SystemVerilog variables at exactly
  those points (M4, M5).
- Several changes of a D/A signal inside one slot reach the analog side as
  the value at the end of the slot; a pulse of zero width does not.
- The result depends only on the inputs: one thread, no wall-clock time.

**Time zero.** The analog operating point needs the D/A values, and the
A/D values come from the operating point. Two ways are open (decision
D6): solve the operating point with the D/A values at the end of slot 0
and deposit the A/D values one tick later; or iterate in slot 0 through
`cbReadWriteSynch`, where writes are allowed, until neither side changes,
with a limit and an error past it.

**The end.** At the analog stop time the bridge stops pacing and ends the
run with `vpi_control(vpiFinish)` once kirimasim has it (P5.6); until then
the SystemVerilog testbench calls `$finish`. When kirimasim finishes first,
`cbEndOfSimulation` makes the bridge finish the analog side at that time
and write its outputs.

## The elements at the boundary

- **D/A, digital to analog.** Drives a node from a value 0, 1, X or Z: 0
  and 1 give `out_low` and `out_high`, X gives `out_undef`, and Z leaves
  the node through a high resistance (its value is decision D5). A change
  is a linear ramp over `t_rise` or `t_fall` from the present value; both
  ends of the ramp are breakpoints. A change during a ramp starts a new
  ramp from where the output is.
- **A/D, analog to digital.** Watches a node voltage: above `in_high` it
  gives 1, below `in_low` 0. Between them it either keeps its value
  (hysteresis) or gives X (decision D5). `rise_delay` and `fall_delay` are
  added before kirimasim sees the value: the bridge deposits it with a
  transport delay once the analog point is final.
- **Form in the netlist** (decision D3). Recommended: ngspice's `A`
  element with `dac_bridge` and `adc_bridge` models, with ngspice's
  parameter names and defaults, as kirimaspice follows ngspice where
  dialects differ ([NETLIST_CONVENTIONS](../spec/NETLIST_CONVENTIONS.md));
  a parameter that ngspice does not have (the crossing's time tolerance,
  the resistance for Z) gets a name of its own. The digital nodes of these
  elements name the SystemVerilog signals (decision D4). Before M2, runs of
  ngspice-47 record what its bridges do between the thresholds and during
  a ramp; their version is recorded with them.

## Milestones

| Milestone | Work | Where | Needs | Done when |
| --- | --- | --- | --- | --- |
| M1 | **Transient session.** Begin, advance to a limit, take back to the last final point, make final, finish. Any number of sessions in one process share no state; no environment variable is read during a run; the session runs on the caller's thread. The fixed-step path first | kirimaspice | nothing | Every transient example and the circuits of the transient tests give the same points and values, bit for bit, in one call, in pieces of seeded random length, and with pieces taken back and retaken; two sessions interleaved give what each gives alone |
| M2 | **Boundary elements.** The D/A and A/D elements, driven and read through the session (C++ and, by decision D2, C) | kirimaspice | M1 | An RC driven by a D/A ramp matches its analytic solution; the A/D crossing of an RC charge lies within its time tolerance of RC·ln(V/(V − V<sub>th</sub>)); the behaviour between thresholds is as decided; the ngspice reference runs are recorded |
| M3 | **The bridge.** A VPI library with the loop above, the names of the signals, the netlist and scope given as plusargs (`vpi_get_vlog_info`) | by decision D1 | M2; kirimasim's VPI of today | A relaxation oscillator (inverter in SystemVerilog, RC in kirimaspice, an A/D that keeps its value between thresholds V<sub>L</sub> and V<sub>H</sub>) has the period RC·[ln((V<sub>DD</sub> − V<sub>L</sub>)/(V<sub>DD</sub> − V<sub>H</sub>)) + ln(V<sub>H</sub>/V<sub>L</sub>)] for ideal D/A edges; a comparator on a sine gives the analytic edge times; a SAR ADC gives the ideal codes for a set of inputs; the same bridge loaded into Icarus Verilog 13.0 gives the same digital outputs to a tick, each difference with a ground; the number of synchronizations and the time of one are measured (no target is set before measuring) |
| M4 | **One waveform.** Chosen analog nodes written into SystemVerilog `real` variables of the bridge's module at each analog point, or only when they move by more than a set amount, so that kirimasim's VCD or FST holds both sides and Surfer (kirimasim's P13) shows them together | the bridge | M3 | The analog values in the FST equal the session's at the same times; the amount option is tested at its edges |
| M5 | **Real-valued and two-way connections.** A SystemVerilog `real` drives a voltage source; a node voltage is sampled into a `real`; `inout` pins | the bridge, kirimaspice | M3 | Tests with analytic solutions as in M2 and M3 |

Later, and not planned here: adaptive analog steps once
[TODO 2](../../TODO.md#2-analyses) is done; letting kirimasim run ahead and
roll back with its P11 snapshots; way B over P9; several analog blocks in
one design.

## What kirimasim is asked for

Nothing changes in kirimasim's repository for M1 to M3. M3 first confirms
these behaviours of its VPI with small probes, and asks for any that is
missing through an issue there, as a VPI test for its P5.6:

1. `cbAfterDelay` registered from a `cbReadOnlySynch` callback for a later
   time (not confirmed).
2. A deposit made in a `cbAfterDelay` callback is seen by the processes
   of the same slot, and a deposit with a transport delay lands at its
   time.
3. `vpi_remove_cb` on a pending `cbAfterDelay`.
4. A pending `cbAfterDelay` keeps the simulation from ending at
   quiescence.
5. `cbValueChange` on the variables and nets of the bridge's module.
6. `vpi_control(vpiFinish)` (its P5.6) for the end of a run.

The bridge writes only variables of its own module, which drive the
design through continuous assignments, so it needs none of the net writes
that kirimasim does not have yet.

## Decisions for a person

| | Decision | Options | Recommended |
| --- | --- | --- | --- |
| D1 | Where the bridge lives | (a) a new repository, kirimasim-ams (a proposed name), under Apache-2.0 WITH LLVM-exception; (b) an optional directory of kirimaspice; (c) kirimasim | (a): it depends on both, and kirimasim keeps analog outside its targets |
| D2 | The boundary of the session API | C with `kirimaspice_` names, as `CLAUDE.md` foresees, over the C++ API; or C++ only | C: a VPI library is C, and Python can call C through `ctypes` |
| D3 | The form of the boundary elements in a netlist | ngspice's `A` element with `dac_bridge` and `adc_bridge`; or a directive of kirimaspice's own | ngspice's form, recorded as an amendment of NETLIST_CONVENTIONS |
| D4 | How a digital node names a SystemVerilog signal | names within one scope given as a plusarg, compared without case (kirimaspice writes node names in lower case), two names that differ only in case an error; or a mapping file | the scope for M3, as it needs no file format and no parser |
| D5 | Values at the boundary | A/D between the thresholds: keep the value or X; the resistance for Z; the default time tolerance of a crossing | after the ngspice reference runs of M2 |
| D6 | Time zero | the A/D values one tick late; or iteration in slot 0 | iteration, with a limit |
| D7 | A netlist with bridge elements run alone by `kirimaspice` | an error; or digital inputs held at a value | an error, which names the bridge |

Other approvals the plan needs: this plan; installing Icarus Verilog in CI
for M3's comparison (a new tool); and, under D1 (a), the new repository.
M1 and M2 add no dependency.

### What was decided

Recorded on 2026-12-06 against `ba1d2f9`: a person approved these as the
code of that commit implements them, and later that day recorded D1 as
the repository that holds the bridge.

| | Taken | Where in this repository |
| --- | --- | --- |
| D1 | (a): [kirimasim-ams](https://github.com/kurochan001/kirimasim-ams), public since 2026-12-02, under Apache-2.0 WITH LLVM-exception | another repository |
| D2 | C over the C++ API | `include/kirimaspice/transient.h`, the library `kirimaspice_c` |
| D3 | ngspice's `A` element with `adc_bridge` and `dac_bridge`, as rule 6 of [NETLIST_CONVENTIONS](../spec/NETLIST_CONVENTIONS.md#6-mixed-signal-boundary-elements) (approved on 2026-12-06) | `src/parser/netlist_parser.cpp`, `src/devices/bridge.cpp` |
| D4 | One scope, given to the bridge as `+ams_scope`. The session compares digital names without case, and two names that differ only in case are an error (`MixedSignal.RejectsMismatchedPortsAndMultipleDrivers`) | `src/solvers/transient_session.cpp` |
| D5 | As rule 6: X between thresholds in their usual order, the last value held when they are reversed; `r_z` 1 TΩ for Z; `cross_tol` 1 ps | `src/devices/bridge.cpp` |
| D6 | Iteration in slot 0, by the bridge, with a limit of 64 operating points (`src/bridge.cpp` of kirimasim-ams). The session applies the initial drives in the operating point | `kirimaspice_transient_begin_with_inputs` |
| D7 | An error that names the bridge: `kirimaspice` prints `A1 requires a mixed-signal session` and exits with 2 | `src/main.cpp` |

Of the other approvals: this repository's CI does not install Icarus
Verilog; kirimasim-ams's CI builds Icarus Verilog 13.0 and runs the
comparisons in both hosts. The new repository of D1 (a) is kirimasim-ams.

## Out of scope

- The Verilog-AMS language, analog behaviour written in an HDL, and the
  automatic insertion of connect modules by discipline.
- VHDL, and simulators other than kirimasim and Icarus Verilog (used only
  for the comparison of M3). No commercial simulator is run or compared.
- A shared waveform format in kirimaspice itself (a raw or FST writer):
  M4 reaches one waveform through kirimasim's writer without a new
  dependency.

## Sources

- ngspice manual, version 47, sections 8.3.1 and 8.3.2 and the `d_cosim`
  model of chapter 8: <https://ngspice.sourceforge.io/docs/ngspice-47-manual.pdf>
- ngspice, "Co-simulation Verilog – ngspice, example SAR ADC" (2024-01-11):
  <https://ngspice.sourceforge.io/docs/others/Verilog-CoSim.pdf>
- SpiceBind README: <https://github.com/themperek/spicebind>
- Verilog-AMS Language Reference Manual 2.4.0 (Accellera, 2014), the copy
  at The Designer's Guide Community:
  <https://designers-guide.org/verilog-ams/VlogAMS-2.4.0.pdf>
- kirimasim: [VPI subset](https://github.com/kurochan001/kirimasim/blob/main/docs/notes/vpi-execution.md),
  [VPI contract](https://github.com/kurochan001/kirimasim/blob/main/docs/notes/vpi-p1-proposal.md),
  [P5 plan](https://github.com/kurochan001/kirimasim/blob/main/docs/notes/p5-plan.md),
  [P9 plan](https://github.com/kurochan001/kirimasim/blob/main/docs/notes/p9-simulation-control-plan.md),
  [P13 plan](https://github.com/kurochan001/kirimasim/blob/main/docs/notes/p13-waveform-viewer-plan.md)

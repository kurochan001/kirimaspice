# Follow and control a run from another program

[日本語](RUN_CONTROL.ja.md) · This English text is the main version; the Japanese version follows it, and where they differ, this text holds.

```sh
kirimaspice --control=stdio --raw-binary-out=out.raw deck.cir
```

With `--control=stdio`, another program sees how far a transient is, reads its
waveforms while they grow, holds it up and lets it go on, changes its settings on the way, and ends it without losing
the points computed so far. It sends requests to standard input and reads replies and events from
standard output. This page describes the protocol `kirimaspice.control/1`, which
is available starting with v0.0.5. For a circuit that takes part in the simulation of another program, there is the
[C interface](REFERENCE_MANUAL.md#c-interface).

**A pause changes no result.** The solver waits between two of its steps and keeps its state.
The values are those of a run without `--control`, bit for bit.

In this v0.0.6 example, the host waits for the initial pause before sending `hello`.
The transcript omits `progress` events and abbreviates `settings`. Check `result.extensions`
for [`retryStep/1`](#retrying-a-transient-step-that-did-not-converge) support, including in development builds.

## An example

An RC circuit, `deck.cir`:

```spice
rc
V1 in 0 PULSE(0 1 0 1n 1n 5u 10u)
R1 in out 1k
C1 out 0 1n
.tran 10n 20u
.measure tran top max v(out)
.end
```

The lines in both directions: `>` is what the other program sends, `<` what kirimaspice writes.

```text
< {"event":"started","analysis":"tran","plot":0,"start":0.0,"stop":2e-05}
< {"event":"paused","reason":"start","time":0.0,"points":1}
> {"id":1,"method":"hello"}
< {"id":1,"result":{"schema":"kirimaspice.control/1","tool":{"name":"kirimaspice","version":"0.0.6"},"methods":["hello","status","run","step","pause","pace","get","set","finish"],"extensions":{"retryStep/1":{"enabled":false,"settings":["ITL4","RELTOL","ABSTOL","VNTOL"]}},"settings":{…}}}
> {"id":2,"method":"run","params":{"until":3e-6}}
< {"id":2,"result":{"state":"running"}}
< {"event":"paused","reason":"until","time":2.9999999999999814e-06,"points":302}
> {"id":3,"method":"step","params":{"count":2}}
< {"id":3,"result":{"state":"running"}}
< {"event":"paused","reason":"step","time":3.0199999999999812e-06,"points":304}
> {"id":4,"method":"run"}
< {"id":4,"result":{"state":"running"}}
< {"event":"output","text":"\n=== Measurements for Transient Analysis ===\ntop = 0.993314 at= 1.5001e-05\n"}
< {"event":"completed","analysis":"tran","plot":0,"time":2e-05,"points":2007}
< {"event":"finished","reason":"end","exit":0}
```

The `settings` of `hello` are [below](#settings-during-a-run). At each `paused`, `out.raw` is a complete raw file with that number of points.

## States

The following behavior is the default. Retrying a step requires explicit opt-in.

```mermaid
stateDiagram-v2
  [*] --> pausing: the program starts
  pausing --> paused: at the next point of a transient
  paused --> running: run, step
  running --> pausing: pause
  running --> paused: until or count is reached
  paused --> [*]: finish
  running --> [*]: finish, or the end of the run
```

- **The first transient pauses at its first point,** at time 0, unless a `run` or `step` has come
  before. A program that does not want this sends `run` first.
- Only transients pause. The other analyses run through, and a `pause` waits for the next transient.
- kirimaspice looks for requests about every millisecond, but only between two steps and before each analysis.
  An answer therefore takes as long as the step or the analysis in progress.

## Messages

Each message is one JSON object on one line, in UTF-8. Lines from kirimaspice have an `event`, or
the `id` of the request that they answer. A reader must accept fields that it does not know.
Messages for people go to standard error, as in every run
([`--log-level`](REFERENCE_MANUAL.md#command-line)).

### Requests

A request has an `id`, an integer or a string, a `method`, and the `params` of the method when it has any. Each one that
is handled gets one answer with its `id`, in the order of the requests: a `result`, or an [`error`](#errors).

| Method | `params` | Effect |
| --- | --- | --- |
| `hello` | optional `enable` in v0.0.6 | returns `schema`, `tool`, `methods`, [`settings`](#settings-during-a-run) and, where supported, [`extensions`](#opting-in) |
| `status` | | gives the `analysis` in progress and its `plot`, the `time` and `points` of a transient, and the `pace`. The raw file then has these points |
| `run` | `until`: a time in seconds | goes on, up to the first point at or after `until`. Without it, to the end |
| `step` | `count`: 1 without it | goes on for this number of steps |
| `pause` | | pauses at the next point |
| `pace` | `rate`: simulated seconds in one second, or `null` | computes no faster than this, so that one can watch. `null`, as at the start: as fast as it can |
| `get` | `elements`: a list of names | gives the present `settings` of the transient, and the present values of these `elements` |
| `set` | `settings`: an object of names and values, `elements`: the same | changes the rest of the transient ([settings](#settings-during-a-run)) |
| `retry` | `failureId` | with `retryStep/1` enabled, retry the failed step after changing Newton settings during a nonconvergence pause |
| `finish` | | ends the run here ([the end](#the-end)) |

- The result of all but `hello` and `finish` has the `state` after the request: `running`, `pausing` or `paused`.
- A new `run` or `step` takes the place of the one before. `until` and `count` end with their transient,
  and the next one of the netlist (`.STEP`, a second `.tran`) runs without a pause.
- **`step` counts the steps of the solver,** which it chooses itself: they become short at an edge and long
  where little happens. With `.tran 10n 20u 7u`, those before 7 µs count too.
- `until` stops at a point that the solver has computed. It adds none, as this would change the result.
- A `pace` that the solver cannot keep is not made up for later.

### Settings during a run

`set` changes a transient at the point where it is, paused or between two steps. What was computed before stays as it is.

```text
> {"id":5,"method":"set","params":{"settings":{"METHOD":"gear2","RELTOL":1e-4},"elements":{"R1":2000}}}
< {"id":5,"result":{"changes":[{"setting":"METHOD","old":"auto","new":"gear2"},{"setting":"RELTOL","old":0.001,"new":0.0001},{"element":"R1","old":1000.0,"new":2000.0}],"restart":true,"time":3.0199999999999812e-06,"points":304,"state":"paused"}}
```

| Setting | Value | From then on |
| --- | --- | --- |
| `METHOD` | a word | the [integration method](TRANSIENT_ANALYSIS.md) |
| `TSTEP`, `TMAX` | seconds, above 0 | the length of the steps, as on the [`.TRAN`](TRANSIENT_ANALYSIS.md) line. A `TSTEP` above the present `TMAX` raises it, unless `TMAX` is set too. The answer has the `TMAX` in use, which a device may keep shorter |
| `TSTOP` | seconds, after the present time and the start of the results | the end of the transient, earlier or later |
| `ADAPTIVE_STEP` | `true` or `false` | adaptive or fixed steps |
| `MAXORD` | 1 to 6 | the highest order of adaptive steps |
| `ERROR_EST` | a word | the estimate of the error of adaptive steps |
| `TRTOL`, `CHGTOL`, `LTE_RELTOL`, `LTE_ABSTOL` | above 0 | the error that adaptive steps allow |
| `RELTOL`, `ABSTOL`, `VNTOL` | above 0, `RELTOL` below 1 | when a solution counts as converged |
| `ITL4` | 1 or more | the most iterations of a step |
| `ITL5` | 0, or more than the steps so far | the most steps; 0: no limit. `get` gives `null` when the netlist has none |

- These are the names and meanings of [`.OPTIONS`](REFERENCE_MANUAL.md#options), in capitals. The `settings` of `hello` give the `type` of each:
  `number`, `integer`, `boolean`, or `word` with its `values`.
- `elements` takes the names of voltage sources, current sources and resistors, and their new values in volts, amperes and ohms.
  An element in a subcircuit is named `X1.R1`. A resistance must be above 0; it is the value on the element's line, and the temperature
  coefficients and `M` still count. A source with a waveform cannot change.
- **A request applies completely or not at all.** When one value is refused, none has changed.
- `changes` lists what has a new value. A value equal to the present one changes nothing.
- `restart` says whether the integration starts again at this point, as after a corner of a source: it does for a new method,
  other steps or an element. Voltages of capacitors and currents of inductors go on without a jump.
  After an element has changed, the next point follows at once, so that the waveforms show the jump there.
- A run with the settings from its first point on, at time 0, gives the values that the netlist with these options gives.
  Only the initial point is already there, and `PULSE` and the other waveforms keep the defaults that they took from the `TSTEP` and `TSTOP` of the netlist.
- With `TRNOISE` or `TRRANDOM`, `TSTOP` cannot move beyond that of the netlist, where the random numbers end.
- **The settings end with their transient.** The next analysis has the options and values of the netlist again. The netlist itself never changes.
  To run again from the start with them, give them with [`--set`](REFERENCE_MANUAL.md#other-values-than-in-the-netlist).

### Events

| Event | When | Fields besides `event` |
| --- | --- | --- |
| `started` | before each analysis | `analysis`: `op`, `dc`, `tran`, `ac`, `noise`, `tf`, `pz`, `sens`, `sp` or `disto`; `plot`; for a transient `start` and `stop`, the times of its results |
| `progress` | while a transient runs, at most about 20 times in a second | `time`, `points`, `step`: the length of the last step in seconds |
| `paused` | at a pause | `time`, `points` and `reason` (`start`, `until`, `step` or `request`). With retries enabled, also [`nonconvergence`](#pausing-on-failure) |
| `output` | when the run prints | `text`: what an ordinary run writes to standard output, in parts of up to 64 KiB: tables, measures, `echo` |
| `completed` | after each analysis | `analysis`, `plot`; for `op`, `dc`, `ac` and `tran` also `points`, and for a transient `time` |
| `finished` | last | `reason`: `end`, `request` or `error`; `exit`: the [exit code](REFERENCE_MANUAL.md#exit-codes); when the run ended within an analysis, also `analysis`, `plot`, `time` and `points` |

- `points` is the number of points in the results. It is 0 before the start time of `.tran`,
  while `time` goes on.
- `plot` is the number of the plot in the binary raw file, from 0. It is there
  only with `--raw-binary-out` and for `op`, `dc`, `ac`, `tran` and `noise`, which have a plot in it. A noise analysis has
  two, the densities and behind them the totals; `plot` is the number of the first.

### Errors

A request that is refused changes nothing, and the run stays as it is.

```json
{"id":7,"error":{"code":"INVALID_PARAMS","message":"until must be after the present time"}}
```

| Code | Meaning |
| --- | --- |
| `INVALID_REQUEST` | not a JSON object on one line, no `id` or `method`, an unknown field, or a line longer than 1 MiB. `id` is `null` when it cannot be read |
| `UNKNOWN_METHOD` | there is no such method |
| `INVALID_PARAMS` | an unknown parameter, or a value that the method cannot take |
| `NO_TRANSIENT` | `get` or `set` while no transient runs or is paused |
| `INVALID_STATE` | first opt-in after `run` or `step`, or a `run` or `step` during a nonconvergence pause |
| `STALE_FAILURE` | the supplied `failureId` does not identify a failure currently awaiting a retry |
| `NO_CHANGE` | the Newton settings still match those at the latest failure |

## Retrying a transient step that did not converge

**Available starting with v0.0.6.** The optional extension `retryStep/1` to `kirimaspice.control/1`
leaves ordinary control, batch runs, the C API and the [result format](https://github.com/kurochan001/kirimaspice/blob/v0.0.5/docs/RUN_RESULT.md) unchanged.

### Opting in

1. Before the first `run` or `step`, send `hello` without parameters. Accept startup events even before its reply.
   Look for `schema` equal to `kirimaspice.control/1` and `result.extensions["retryStep/1"]` in the reply.
   Its value is `{"enabled":false,"settings":["ITL4","RELTOL","ABSTOL","VNTOL"]}`. The types are in the usual
   `result.settings`. The original `methods` list still applies. If the extension is absent, continue as before.
2. Only a host that wants to use it sends `{"id":2,"method":"hello","params":{"enable":["retryStep/1"]}}`.
   Check that the usual reply gives `enabled` as `true` for this extension and includes `retry` in `methods` before proceeding.
   Neither `hello` starts a run. Omit `run` to stay paused at the start.
3. Enabling applies to every transient in this process. Repeating it has the same effect. A plain `hello` never disables it.
   Unknown options give `INVALID_PARAMS`. A first opt-in after accepting `run` or `step` gives `INVALID_STATE`.
   Before opt-in, `retry` gives `UNKNOWN_METHOD`. Without support the host sends no new requests and a failure still ends the run.

### Pausing on failure

Pause only in a controllable transient after its initial point, when the usual means of recovery are exhausted
and the final trial reached the Newton iteration limit (`ITL4`). Both fixed and adaptive steps qualify.
Exclude internal retries, initial bias, `.op`, `ITL5`, singular matrices, numerical errors and failures due
solely to local truncation error or step size limits.

```text
< {"event":"paused","reason":"nonconvergence","analysis":"tran","plot":0,"time":9.999996185302734e-10,"points":13,"failureId":"f1","canRetry":false,"nonconvergence":{"analysis":"tran","phase":"step","time":9.999996185302734e-10,"dt":1e-15,"nodes":["a"]}}
> {"id":4,"method":"set","params":{"failureId":"f1","settings":{"ITL4":50}}}
< {"id":4,"result":{"state":"paused","failureId":"f1","canRetry":true,"time":9.999996185302734e-10,"points":13,"changes":[{"setting":"ITL4","old":1,"new":50}],"restart":false}}
> {"id":5,"method":"retry","params":{"failureId":"f1"}}
< {"id":5,"result":{"state":"running","retryOf":"f1"}}
< {"event":"paused","reason":"step","retryOf":"f1","time":1.0000006185302733e-9,"points":14}
```

The last line illustrates acceptance at the original width.

- Undo the failed trial and flush the accepted raw data before announcing the pause. `time` is the last accepted
  time and `points` the number stored, zero before recording begins. Include `plot` under the usual conditions.
  Neither append a failed point nor rewrite an accepted one. Clear `until` and `count` as for an ordinary pause.
- `failureId` is a string of 1 to 64 ASCII letters or digits, never reused in this process. It is separate from the request `id`.
  During the pause, `status` returns the usual fields with `state:"paused"`, the same reason, identifier, `canRetry`,
  diagnostic and input list when available.
- `nonconvergence` is a live diagnostic. Use the [result](https://github.com/kurochan001/kirimaspice/blob/v0.0.5/docs/RUN_RESULT.md) rules for `tran`, `step`,
  times, width and node names. Both copies of `time` agree. `dt` is the width of the last failed step.
  Half steps used to estimate the error do not count. Include `step` and `temperature` within the diagnostic
  where applicable. Give up to three node names. Only here may the list be empty. A name does not establish the cause.
- Optional `files` identifies all inputs actually read, with paths and SHA-256 as in the result.
  Omit the whole list if incomplete, longer than 1,000 entries or over 512 KiB as a UTF-8 JSON array.
  Keep each line within 1 MiB. Omit overly long node names rather than shortening them.
- The pause alone produces no final error, `completed` or `finished`. The file of `--result` stays in its initial form until the end.

### Changing settings and retrying

- `hello`, `status`, `get`, `pace` and `finish` work as before. `pause` leaves the run paused.
  Only in this pause do `run` and `step` give `INVALID_STATE`.
  After opt-in, `status` also gives `retryOf` from acceptance of a retry until leaving the following pause.
  A host that timed out waiting for a reply can then tell whether the retry is running or paused.
- In this pause `set` takes `failureId` and `settings`. Only the Newton limit and tolerances named by the extension
  may change. Apply the usual value checks and atomicity. Refuse the whole group if it includes step size, method,
  elements or anything else. `get` immediately reflects the changes, which last to the end of this transient.
  `restart` is `false`. `canRetry` is true only while the allowed settings differ from those at the latest failure.
  Reverting them makes it false.
- `retry` takes only `failureId`. With `canRetry:false` it gives `NO_CHANGE`. On acceptance, consume the identifier
  and return `state:"running"` and `retryOf` before computing. This answer does not establish convergence.
  Missing or malformed fields give `INVALID_PARAMS`, an old or mismatched identifier gives `STALE_FAILURE`.
  Outside this pause a `set` with an identifier or a `retry` also gives `STALE_FAILURE`. Refusal changes nothing.
- Start the first trial from the restored accepted solution, device state, integration history, order,
  predictor, random sequence position and breakpoints. Use the exact time, width and formula of the final failed trial.
  Never reconstruct them from displayed values. If this trial again reaches the Newton limit, pause with a new
  identifier without resetting the exhausted automatic retries. Even if it converges, respect any step adjustments
  required by error control or switching. Never force acceptance of the original endpoint.
- On the first accepted step, send one `paused` with `reason:"step"` and the actual `time` and `points` and return
  to an ordinary pause. A step before recording starts counts. Even at the last point wait for `run` to continue.
  Both a success pause and another failure pause carry the consumed identifier in `retryOf`.
  Other errors still end the run as usual.
- `finish` and end of input leave the accepted points intact and give `finished` with `reason:"request"` and exit 0.
  The usual error handling applies to failed writes. Neither success nor cancellation leaves `nonconvergence` in the result.

## The waveforms while they grow

With `--raw-binary-out`, the plot of a transient grows in the
[binary raw file](REFERENCE_MANUAL.md#spice3-raw-binary---raw-binary-out) from its first point on. `No. Points:` in
its header is brought up to date after the points have been written, so the file can be read at any time, also after
the program was killed.

Before each `progress`, `paused`, `completed` and `finished`, the file has at least the `points` that the event names. To
follow a run, read the header once and then, at each event, the points that are new: each
has 8 bytes for each transient variable. When skipping a preceding AC plot, allow 16 bytes per variable per frequency.
The AC completion event reports the number of frequencies in `points`. The plot is in the file once `points` is not 0. Before that, the file may be missing, or
be the one of an earlier run. `.SAVE` chooses the variables, as without `--control`. The number in the header has spaces behind it.
Apart from these and the date, the finished file is the one that an ordinary run writes.

The other files, `--raw-out`, `-o` and `--wav-out`, are written when the transient is complete, as always.

## The end

| What happens | Points in the binary raw file | `finished` | Exit code |
| --- | --- | --- | --- |
| the run comes to its end | all | `end` | 0 |
| `finish` | all up to there | `request` | 0 |
| standard input ends, or nobody reads standard output any more | all up to there | `request` | 0 |
| an analysis fails | all up to there | `error` | 1 |
| an error in the netlist, or a file that cannot be written | those written before | `error` | 2 |
| the program is killed | those of the last event, or more | none | by the signal |

After `finish`, nothing more is computed or printed: no other file of this transient, no measures, no later analysis.
Requests that come too late have no answer. `finished` is always the last line.

## Limits

- A transient whose result a command of the `.control` block reads, such as `meas` or `let` behind
  `tran`, runs while the netlist is read, before the first event. It cannot be paused. Its `started`
  and `completed` come when its results are written. The same transient on a `.tran` line, or without such a command, can be followed.
- The runs of `.MC`, `.WCASE` and `.OPTIMIZE` have no events besides `output`, and requests have no answer meanwhile.
- Only the settings [above](#settings-during-a-run) and the values of sources and resistors can change during a run. Other values, such as a capacitance
  or a parameter, need a new run.
- Linux and macOS only. On another system, `--control` is an error.

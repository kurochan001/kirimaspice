# Follow and control a run from another program

[日本語](RUN_CONTROL.ja.md) · This English text is the main version; the Japanese version follows it, and where they differ, this text holds.

```sh
kirimaspice --control=stdio --raw-binary-out=out.raw deck.cir
```

With `--control=stdio`, another program sees how far a transient is, reads its
waveforms while they grow, holds it up and lets it go on, and ends it without losing
the points computed so far. It sends requests to standard input and reads events from
standard output. This page describes the protocol `kirimaspice.control/1`, which
is new after 0.0.4. For a circuit that takes part in the simulation of another program, there is the
[C interface](REFERENCE_MANUAL.md#c-interface).

**A pause changes no result.** The solver waits between two of its steps and keeps its state.
The values are those of a run without `--control`, bit for bit.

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
< {"event":"started","analysis":"tran","plot":0,"start":0.0,"stop":1.9999999999999998e-05}
> {"id":1,"method":"hello"}
< {"id":1,"result":{"schema":"kirimaspice.control/1","tool":{"name":"kirimaspice","version":"0.0.4"},"methods":["hello","status","run","step","pause","pace","finish"]}}
< {"event":"paused","reason":"start","time":0.0,"points":1}
> {"id":2,"method":"run","params":{"until":3e-6}}
< {"id":2,"result":{"state":"running"}}
< {"event":"progress","time":1e-09,"points":2,"step":1e-09}
< {"event":"paused","reason":"until","time":2.9999999999999814e-06,"points":302}
> {"id":3,"method":"step","params":{"count":2}}
< {"id":3,"result":{"state":"running"}}
< {"event":"paused","reason":"step","time":3.0199999999999812e-06,"points":304}
> {"id":4,"method":"run"}
< {"id":4,"result":{"state":"running"}}
< {"event":"output","text":"\n=== Measurements for Transient Analysis ===\ntop = 0.993314 at= 1.5001e-05\n"}
< {"event":"completed","analysis":"tran","plot":0,"time":1.9999999999999998e-05,"points":2007}
< {"event":"finished","reason":"end","exit":0}
```

At each `paused`, `out.raw` is a complete raw file with that number of points.

## States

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
| `hello` | | gives `schema`, the `tool` with its version, and the `methods` that this version knows |
| `status` | | gives the `analysis` in progress and its `plot`, the `time` and `points` of a transient, and the `pace`. The raw file then has these points |
| `run` | `until`: a time in seconds | goes on, up to the first point at or after `until`. Without it, to the end |
| `step` | `count`: 1 without it | goes on for this number of steps |
| `pause` | | pauses at the next point |
| `pace` | `rate`: simulated seconds in one second, or `null` | computes no faster than this, so that one can watch. `null`, as at the start: as fast as it can |
| `finish` | | ends the run here ([the end](#the-end)) |

- The result of all but `hello` and `finish` has the `state` after the request: `running`, `pausing` or `paused`.
- A new `run` or `step` takes the place of the one before. `until` and `count` end with their transient,
  and the next one of the netlist (`.STEP`, a second `.tran`) runs without a pause.
- **`step` counts the steps of the solver,** which it chooses itself: they become short at an edge and long
  where little happens. With `.tran 10n 20u 7u`, those before 7 µs count too.
- `until` stops at a point that the solver has computed. It adds none, as this would change the result.
- A `pace` that the solver cannot keep is not made up for later.

### Events

| Event | When | Fields besides `event` |
| --- | --- | --- |
| `started` | before each analysis | `analysis`: `op`, `dc`, `tran`, `ac`, `noise`, `tf`, `pz`, `sens`, `sp` or `disto`; `plot`; for a transient `start` and `stop`, the times of its results |
| `progress` | while a transient runs, at most about 20 times in a second | `time`, `points`, `step`: the length of the last step in seconds |
| `paused` | at a pause | `reason`: `start`, `until`, `step` or `request`; `time`, `points` |
| `output` | when the run prints | `text`: what an ordinary run writes to standard output, in parts of up to 64 KiB: tables, measures, `echo` |
| `completed` | after each analysis | `analysis`, `plot`; for `op`, `dc` and `tran` also `points`, and for a transient `time` |
| `finished` | last | `reason`: `end`, `request` or `error`; `exit`: the [exit code](REFERENCE_MANUAL.md#exit-codes); when the run ended within an analysis, also `analysis`, `plot`, `time` and `points` |

- `points` is the number of points in the results. It is 0 before the start time of `.tran`,
  while `time` goes on.
- `plot` is the number of the plot in the binary raw file, from 0. It is there
  only with `--raw-binary-out` and for `op`, `dc`, `tran` and `noise`, which have a plot in it. A noise analysis has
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

## The waveforms while they grow

With `--raw-binary-out`, the plot of a transient grows in the
[binary raw file](REFERENCE_MANUAL.md#spice3-raw-binary---raw-binary-out) from its first point on. `No. Points:` in
its header is brought up to date after the points have been written, so the file can be read at any time, also after
the program was killed.

Before each `progress`, `paused`, `completed` and `finished`, the file has at least the `points` that the event names. To
follow a run, read the header once and then, at each event, the points that are new: each
has 8 bytes for each variable. The plot is in the file once `points` is not 0. Before that, the file may be missing, or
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
- Values of elements cannot be changed during a run.
- Linux and macOS only. On another system, `--control` is an error.

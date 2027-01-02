# The result of a run as JSON

[日本語](RUN_RESULT.ja.md) · This English text is the main version; the Japanese version follows it, and where they differ, this text holds.

```sh
kirimaspice --result=result.json --raw-binary-out=out.raw deck.cir
```

`--result=<file>` writes a summary of the run for another program: how it ended,
which files it read, what it measured and what it reported. The waveforms are in the
[raw files](REFERENCE_MANUAL.md#output-formats). This page describes the format
`kirimaspice.result/1`.

## Example

Save the following circuit as `deck.cir` to run the command above. To reproduce the file hash, use LF line endings and include a final newline after `.end`.

```spice
RC transient
V1 in 0 PULSE(0 1 0 1n 1n 5u 10u)
R1 in out 1k
C1 out 0 1n
.tran 10n 20u
.measure tran half when v(out)=0.5
.measure tran none when v(out)=2
.end
```

In v0.0.6, `half` is about 693 ns. The voltage at `out` never reaches 2 V, so `none` is `null`.
The file contains one line of UTF-8. Line breaks here make it easier to read.

```json
{"schema": "kirimaspice.result/1",
 "tool": {"name": "kirimaspice", "version": "0.0.6"},
 "arguments": ["--result=result.json", "--raw-binary-out=out.raw", "deck.cir"],
 "exitCode": 0,
 "files": [{"path": "deck.cir", "sha256": "cde71604d6f907a991e111ac48d35dec0565b6d5a9f13022da8d81eac111e7e2"}],
 "measures": [
   {"name": "half", "analysis": "tran", "value": 6.931931001128656e-07, "at": 6.931931001128656e-07},
   {"name": "none", "analysis": "tran", "value": null, "error": "No crossing found matching criteria"}],
 "messages": [{"level": "warning", "text": ".MEASURE none failed: No crossing found matching criteria"}]}
```

## Members

| Member | Content |
| --- | --- |
| `schema` | `kirimaspice.result/1`. A later version may add members; a change of the present ones gets another number |
| `tool` | the program and its version, such as `0.0.6`, or `0.0.7-dev` between releases |
| `arguments` | those of the command line, without the name of the program |
| `exitCode` | the [exit code](REFERENCE_MANUAL.md#exit-codes), or `null` when the run has not ended by itself ([below](#when-the-file-is-written)) |
| `files` | the netlist first, then its `.INCLUDE`, `.LIB` and `PWL FILE=` files, each with the SHA-256 of its bytes. They stand as in [`inspect`](INSPECT.md), so that a program can tell whether a result belongs to a file as it is now |
| `measures` | every result of `.MEASURE` and of the command `meas`, in the order in which the program prints them |
| `messages` | the warnings and errors of standard error, `{"level", "text"}`, in order. The reason of a failure is the last `error`. `--log-level error` leaves the warnings out here too |

A measure has these members:

| Member | Content |
| --- | --- |
| `name` | as in the netlist |
| `analysis` | `dc`, `tran`, `ac` or `sp`, or `param` for a `PARAM` of several analyses |
| `value` | the number, or `null` when the measure failed or gave no finite number |
| `error` | why it failed; only then |
| `at`, `with`, `trig`, `targ`, `from`, `to` | the numbers that the program prints behind the value, where it has them |
| `outer` | in a nested `.DC` sweep, the outer source and its value, `{"name", "value"}` |
| `step` | with `.STEP`, the parameter and its value, `{"name", "value"}` |
| `temperature` | with several temperatures of `.TEMP`, the one of the run in °C |

The runs of `.MC`, `.WCASE` and `.OPTIMIZE` are not in the file; their
tables are on standard output, and those of `.MC` in a [CSV file](REFERENCE_MANUAL.md#monte-carlo-csv-mc) too.

## Nodes that did not settle

The optional member `nonconvergence` describes a final Newton iteration failure in an operating point or a transient.
It is present only with `exitCode` 1 and one or more netlist nodes that did not settle. Its contents are independent
of the log level. If a later attempt succeeds, the earlier failure contributes no names.

```json
{"analysis":"op","phase":"bias","nodes":["b"]}
```

- `analysis` is `op` or `tran`. `phase` is `bias` for an operating point, including the start of a transient.
  For a failed transient step, `phase` is `step`, `time` is the last accepted time and `dt` the final attempted step, both in seconds.
- `nodes` lists up to three distinct names as used in the expanded circuit, without `v(...)`. Only changes
  outside tolerance count. They are in decreasing order of absolute voltage change in the last iteration, with ties in matrix row order.
  A node that moved need not be the cause. Ground, internal nodes, probes and branch currents are excluded.
- `step` and `temperature`, when applicable, identify the run as they do for measures. Other failures and
  older versions can have no such member. A reader must allow for its absence.

With [`retryStep/1`](RUN_CONTROL.md#retrying-a-transient-step-that-did-not-converge) enabled in v0.0.6, read the live diagnostic from the `paused` event
or a `status` reply. The file still has `exitCode: null` at this point. A successful retry or a clean stop with
`finish` leaves no record of that failure in `nonconvergence`.

## When the file is written

- **Before the netlist is read,** with `"exitCode": null` and empty lists. So the result of an earlier run is never
  taken for that of this one, and a file that cannot be written is an error (exit code 2) before the analyses.
- **When the run has ended,** also with an error. A program that was killed leaves the first form.
- **A wrong command line** writes no file.
- **Only a result is replaced.** A file that holds something else, such as the netlist, is an error with exit code 2 and stays as it was.
  An empty file may be replaced.
- **With [`--control=stdio`](RUN_CONTROL.md)** the file is the same, and standard output carries replies and events.

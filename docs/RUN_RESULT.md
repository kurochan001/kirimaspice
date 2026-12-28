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

The file is one line of UTF-8. With line breaks added:

```json
{"schema": "kirimaspice.result/1",
 "tool": {"name": "kirimaspice", "version": "0.0.4"},
 "arguments": ["--result=result.json", "deck.cir"],
 "exitCode": 0,
 "files": [{"path": "deck.cir", "sha256": "c4089a87…"}],
 "measures": [
   {"name": "half", "analysis": "tran", "value": 9.19e-07, "at": 9.19e-07},
   {"name": "none", "analysis": "tran", "value": null, "error": "No crossing found matching criteria"}],
 "messages": [{"level": "warning", "text": ".MEASURE none failed: No crossing found matching criteria"}]}
```

## Members

| Member | Content |
| --- | --- |
| `schema` | `kirimaspice.result/1`. A later version may add members; a change of the present ones gets another number |
| `tool` | the program and its version |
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

## When the file is written

- **Before the netlist is read,** with `"exitCode": null` and empty lists. So the result of an earlier run is never
  taken for that of this one, and a file that cannot be written is an error (exit code 2) before the analyses.
- **When the run has ended,** also with an error. A program that was killed leaves the first form.
- **A wrong command line** writes no file.
- **Only a result is replaced.** A file that holds something else, such as the netlist, is an error with exit code 2 and stays as it was.
  An empty file may be replaced.
- **With [`--control=stdio`](RUN_CONTROL.md)** the file is the same, and standard output has only the events.

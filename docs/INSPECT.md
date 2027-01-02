# The circuit of a netlist as JSON

[日本語](INSPECT.ja.md) · This English text is the main version; the Japanese version follows it, and where they differ, this text holds.

```sh
kirimaspice inspect --format=json examples/cmos_inverter.sp
```

`inspect` writes the circuit of a netlist to standard output, for a program that
draws it or leads to its lines. It solves nothing, runs no command of a
`.control` block and writes no file. This page describes the format
`kirimaspice.inspect/1`. [kirimasim-vscode](https://github.com/kurochan001/kirimasim-vscode/blob/main/docs/spice.md)
draws schematics with it.

## Command line

| Argument | Effect |
| --- | --- |
| `inspect` | must be the first word. A netlist of that name is `./inspect` |
| `--format=json` | required; there is no other form yet |
| `--stdin` | read the text of the netlist from standard input ([below](#a-text-that-is-not-saved)) |
| `--log-level <level>` | messages on standard error, as for a run; `warning` without it |
| `<netlist>` | one netlist |

The exit code is 0 when the netlist was read, and 2 when it cannot be read or the
command line is wrong. A netlist that cannot be read still gives a document, with
[`error`](#errors); a wrong command line gives none. The document is one line of UTF-8.

### A text that is not saved

```sh
kirimaspice inspect --format=json --stdin deck.cir < edited-text
```

With `--stdin` the netlist is the text on standard input, up to its end, as an
editor holds it before it is saved. `<netlist>` is still required: it names the text in
`files`, and the names of `.INCLUDE`, `.LIB` and `PWL FILE=` start from its folder. The
file itself is not read and need not exist. The document is the one that a file with
this text would give, and `sha256` is the digest of the text. The files that the netlist
includes are read from the disk. Releases up to 0.0.4 do not know `--stdin`.

## Example

A CMOS inverter, `inverter.sp`:

```spice
inverter
VDD vdd 0 1.8
VIN in 0 PULSE(0 1.8 1n)
MP out in vdd vdd PCH W=5u L=1u
MN out in 0 0 NCH W=2u L=1u
.model NCH NMOS(LEVEL=1)
.model PCH PMOS(LEVEL=1)
.tran 1n 10n
.end
```

Its output, with line breaks added, one of the two models, one of the four elements and one of its four terminals:

```json
{"schema": "kirimaspice.inspect/1",
 "tool": {"name": "kirimaspice", "version": "0.0.6"},
 "files": [{"path": "inverter.sp", "sha256": "…"}],
 "circuits": [{"name": "", "ports": [], "models": [
   {"name": "NCH", "kind": "nmos", "location": {"file": 0, "line": 6, "column": 8},
    "end": {"file": 0, "line": 6, "column": 25}}], "elements": [
   {"name": "MP", "kind": "pmos", "location": {"file": 0, "line": 4, "column": 1},
    "end": {"file": 0, "line": 4, "column": 32},
    "terminals": [{"name": "d", "net": "out", "location": {"file": 0, "line": 4, "column": 4}}],
    "model": {"name": "PCH", "location": {"file": 0, "line": 4, "column": 19}},
    "value": {"text": "W=5u L=1u", "location": {"file": 0, "line": 4, "column": 23},
              "end": {"file": 0, "line": 4, "column": 32}}}]}],
 "instances": [],
 "supplies": [{"net": "vdd", "source": "VDD", "volts": 1.8}],
 "globals": [],
 "analyses": [{"kind": "tran", "text": ".tran 1n 10n", "location": {"file": 0, "line": 8, "column": 1}}],
 "unused": []}
```

## Document

| Field | Content |
| --- | --- |
| `schema` | `kirimaspice.inspect/1`. New fields may join it, and a reader ignores those it does not know. A change that breaks a reader raises the number |
| `tool` | name and version of the program, such as `0.0.6`, or `0.0.7-dev` between releases |
| `files` | every file that was read, in the order of reading: the netlist, those of `.INCLUDE` and `.LIB`, and the points of `PWL FILE=`. `path` is the netlist as given on the command line; the path of an included file is absolute. `sha256` is the digest of the bytes read |
| `circuits` | the top level first, with the name `""`, then the [subcircuits](#circuits) |
| `instances` | every subcircuit instance, also those inside others |
| `supplies` | the nets that a voltage source holds at a constant voltage against ground |
| `globals` | the nets of `.GLOBAL` |
| `analyses` | the lines and the `.control` commands that ask for an analysis, in the order of the netlist |
| `unused` | the names of the subcircuits that `circuits` leaves out |

### Places

`location` is where a word starts. `file` is an index into `files`. `line` and
`column` count from 1, and columns count bytes, as in kirimasim. A place names the
line of the original file, also for a line that `.INCLUDE` or `.LIB` brings in, for a
continuation line and for the body of a subcircuit. `location` is `null` for a word
that does not stand in the file as the program reads it.

`end` is the place behind the last character of something. That of an element, a
`.SUBCKT` or a model card is the end of its last continuation line, without the
comment. A program can therefore replace a line or add one behind it without reading the
netlist itself. Releases up to 0.0.4 give `end` for a value only.

### Circuits

`circuits` holds the subcircuits that the netlist itself defines and those that
they or the top level use. The others, such as the rest of a library, are named in
`unused`.

| Field | Content |
| --- | --- |
| `name` | as written after `.SUBCKT`; of a definition `b` in the body of `a`, `a.b` |
| `location`, `end` | file and line of the `.SUBCKT`, and the [end](#places) of its pins and parameters; the top level has none |
| `ports` | the nets of its pins, in order |
| `models` | the [models](#models) that it defines |
| `elements` | its [elements](#elements) in the order of the lines. Those in a branch of `.IF` that is not taken are left out. In the body of a subcircuit the defaults of its parameters decide; where a condition has no value with them, the elements of every branch are there |

### Models

An entry of `models` is a model that an element line can name. Those of the top level
are for every circuit, and those of a subcircuit only for its own elements and those of
the definitions in its body, where they go first. Releases up to 0.0.4 do not have this list.

| Field | Content |
| --- | --- |
| `name` | as written. The cards for the sizes of a MOSFET, `nch.1`, `nch.2`, … with `LMIN`, `LMAX`, `WMIN` and `WMAX`, are one model `nch` with the place of the first card |
| `kind` | the [kind](#kinds) of the elements that it is for. A card of type `SW` is for a `voltage_switch`, `CSW` for a `current_switch`, `LTRA` for a `lossy_line` |
| `location`, `end` | of its name on the `.MODEL` line, and the end of the card |

Of two cards with one name the first counts, as in the simulation. A card in a branch of
`.IF` that is not taken is left out.

### Elements

| Field | Content |
| --- | --- |
| `name` | as written |
| `kind` | what it is, for its symbol ([below](#kinds)) |
| `location`, `end` | of its name, and the [end](#places) of the element |
| `terminals` | in the order of the line: `name` of the terminal ([below](#kinds)), `net`, and `location` of the word that names the net |
| `elements` | of `F`, `H` and `W` the controlling voltage sources, of `K` the inductors: `name` and `location` |
| `model` | `name` as written, and `location` |
| `value` | what stands behind the nodes and the model: `text` as written, `location`, and `end`, the place behind the last character. Continuation lines are joined by a blank, without their comments. Expressions are not evaluated |
| `circuit` | of an `X` element: the index of its subcircuit in `circuits` |

`elements`, `model`, `value` and `circuit` are left out where the line has none. An
`R`, `C` or `L` line may have its model behind the value; the text of `value` then includes it.

A net has the name under which the results show it: in lower case, and `0` for
ground, also where the netlist says `gnd`. Inside a subcircuit it is the local name.
The net `mid` of the instance `x1.x2` is `x1.x2.mid` in the results; a port is the net
of the instance that stands at its place, and ground and a net of `globals` keep their names.

### Kinds

| Letter | `kind` | Names of the terminals |
| --- | --- | --- |
| `R`, `C`, `L` | `resistor`, `capacitor`, `inductor` | `+`, `-` |
| `K` | `coupling` | none |
| `V`, `I` | `voltage_source`, `current_source` | `+`, `-` |
| `B`; `E`, `G` with an expression | `behavioral_voltage`, `behavioral_current` | `+`, `-` |
| `E`, `G` | `vcvs`, `vccs` | `+`, `-`, `c+`, `c-`; with `POLY(n)` `+`, `-`, `c+1`, `c-1`, `c+2`, … |
| `F`, `H` | `cccs`, `ccvs` | `+`, `-` |
| `D` | `diode` | `a`, `k`, and `tj` with a node for the temperature |
| `Q` | `npn`, `pnp` | `c`, `b`, `e`, `s` |
| `J` | `njf`, `pjf` | `d`, `g`, `s` |
| `Z` | `nmf`, `pmf` | `d`, `g`, `s` |
| `M` | `nmos`, `pmos`; with a `VDMOS` card `power_nmos`, `power_pmos` | `d`, `g`, `s`, `b`; with the nodes of the temperatures `d`, `g`, `s`, `tj`, `tc` |
| `S` | `voltage_switch`, or `scr` with three nodes | `+`, `-`, `c+`, `c-`; `a`, `k`, `g` |
| `W` | `current_switch` | `+`, `-` |
| `Y` | `triac` | `mt2`, `mt1`, `g` |
| `T`, `O` | `transmission_line`, `lossy_line` | `1+`, `1-`, `2+`, `2-` |
| `A` | `dac_bridge`, `adc_bridge` | `in1`, `in2`, …, `out1`, `out2`, … |
| `N` | `osdi` | `1`, `2`, … in connection order. The module is reported as `model`. Inspection never loads a library or validates its interface |
| `X` | `subcircuit` | the pins of the subcircuit |

The type of a transistor is the word on its `.MODEL` card, whatever the `LEVEL`. A
subcircuit that no instance uses may name what the netlist does not define: a
transistor without its card is `bjt`, `jfet`, `mesfet` or `mosfet`, a bridge
`bridge`, the terminals of an `X` without its subcircuit are `1`, `2`, …, and a line that
no element has is `unknown`, without terminals.

### Instances

| Field | Content |
| --- | --- |
| `path` | the names of the instances from the top level on, in lower case and joined by dots, `x1.x2`, as in the names of the results |
| `circuit` | the index of its subcircuit in `circuits` |
| `nets` | the net at each port, by its name in the results |
| `parameters` | the values that its `X` line gives, evaluated |

An instance comes before those inside it.

### Supplies

`net`, the `source` that holds it, and its `volts`. It serves for the symbols of supplies. A
source with a waveform or an AC value is none, and neither is one that a `.DC` line or a
`dc` command sweeps, nor the output of an `A` bridge. A source inside a subcircuit counts, with the names
of its instance: `x1.vb` and `X1.Vb`.

### Analyses

`kind` is `op`, `dc`, `ac`, `tran`, `pss`, `noise`, `disto`, `tf`, `pz`, `sens` or `sp`.
`text` preserves the source spelling and expressions. A `.control` command has no leading dot.
The list includes commands even when a condition may prevent them from running.

[`.PSS`](PERIODIC_ANALYSIS.md) is a top-level directive. With the [periodic RC example](../examples/periodic_rc.sp),
both file input and `--stdin` give this `analyses` array without running the solver.

```json
[
  {
    "kind": "pss",
    "text": ".pss {period} {step}",
    "location": {
      "file": 0,
      "line": 7,
      "column": 1
    }
  }
]
```

With no analysis specified, `analyses` is empty. The v0.0.6 release also returns an empty array
for `.PSS`. The [fix for #12](https://github.com/kurochan001/kirimaspice/issues/12) keeps the
`kirimaspice.inspect/1` schema. Readers that match `kind` values should handle `pss`.

## Errors

```json
{"schema": "kirimaspice.inspect/1", "tool": {"name": "kirimaspice", "version": "0.0.6"},
 "files": [{"path": "deck.cir", "sha256": "…"}, {"path": "/work/parts.inc", "sha256": "…"}],
 "error": {"message": "Error parsing device 'R9': Invalid resistor syntax", "location": {"file": 1, "line": 2}}}
```

`error` stands in place of the circuit. `location` has no column, and it is missing
where the program knows no line. The same message goes to standard error.

## Limits

- The circuit is the one that the lines give. What `alter`, `altermod` and
  `alterparam` change in a `.control` block is not shown. With `.STEP`, a parameter
  that the netlist does not define has its first value.
- The random functions give their nominal values.
- A name that is not UTF-8 gets the replacement character U+FFFD. Its columns still count
  the bytes of the file.
- Results, warnings and a text form are not part of the format.

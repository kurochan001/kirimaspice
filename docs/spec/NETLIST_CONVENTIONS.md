# NETLIST_CONVENTIONS: where kirimaspice follows ngspice

[日本語](NETLIST_CONVENTIONS.ja.md) · This English text is the main version; the Japanese version follows it, and where they differ, this text holds.

Status: **approved (2026-11-14)**; rule 6 approved on 2026-12-06; rule 7,
added on 2026-12-20, approved (confirmed on 2026-12-23); rule 8, added on
2027-01-02 for [#13](https://github.com/kurochan001/kirimaspice/issues/13) on
Claude Code's recommendation, under the maintainer's advance approval of
recommended options.

kirimaspice reads netlists written for SPICE simulators, which differ in a
few conventions. These rules describe shared conventions and deliberate
differences. Each of rules 1–5
gives the rule, the section of the ngspice User's Manual where ngspice
describes it (the HTML manual of version 47+, development version, read on
2026-11-14), and the result of running ngspice-47 (Homebrew, macOS arm64)
on a small netlist on the same day. The manual is summarized, not quoted.

## 1. Scale factors

- **Rule:** a number may be followed by one of these scale factors, in any
  case: `T` (10¹²), `G` (10⁹), `MEG` (10⁶), `K` (10³), `MIL` (25.4×10⁻⁶),
  `M` (10⁻³), `U` (10⁻⁶), `N` (10⁻⁹), `P` (10⁻¹²), `F` (10⁻¹⁵), `A`
  (10⁻¹⁸). Letters after a number that are not a scale factor, and letters
  after a scale factor, are ignored. So `M` and `m` are both milli,
  `10MHz` is 10×10⁻³, and `1A` is 10⁻¹⁸. Between two whole numbers a scale
  factor, or `R` for 1, also stands for the decimal point: `4k7` is 4700 and
  `4R7` is 4.7, in expressions too.
- **ngspice:** sections 2.1.3.2 (table 2.1) and 2.1.3.3. A resistor of `1M`
  was 1 mΩ; `1MEG` was 1 MΩ. A resistor of `4k7` was 4 kΩ, and 4.7 kΩ in the
  LT mode (section 12.11.6), which LTspice's help gives for its numbers; this
  rule follows the latter two.
- **Before:** upper-case `M`, and `M` followed by `H`, `O`, `V`, `W`, `S`
  or `F`, was 10⁶; `MIL` and `A` were not scale factors. `4k7` was an
  error, and 40007 in an expression.

## 2. Inputs of AC analysis

- **Rule:** an independent source takes part in AC analysis only if its
  line has the keyword `AC`. `AC` without a magnitude means magnitude 1;
  the phase defaults to 0. A source without `AC` has magnitude 0 in AC
  analysis.
- **ngspice:** section 4.1. In a run, a voltage source written `DC 5`
  without `AC` gave 0 V in AC analysis, and one written `DC 0 AC` without a
  magnitude gave 1 V.
- **Before:** a voltage source without `AC` had magnitude 1. Current
  sources already had magnitude 0.

## 3. Current of a branch defined by a voltage

- **Rule:** the current of a voltage source, and of `E`, `H` and
  voltage-form `B` sources, is positive when it flows into the `+`
  terminal, through the source, and out of the `−` terminal. This is the
  current printed and written as `I(<source>)`, and the current that `F`
  and `H` use as their control. A source that delivers current to the
  circuit therefore has a negative current. Current sources are not
  changed: a positive value drives current from `n+` through the source
  into `n−`, as in ngspice.
- **ngspice:** section 4.1. In a run with `V1 in 0 DC 1` across 1 kΩ:
  `i(V1)` = −1 mA, `F1 0 f V1 3` into 1 kΩ gave `v(f)` = −3 V, and
  `H1 h 0 V1 100` gave `v(h)` = −0.1 V. `i(E1)` of `E1 e 0 in 0 2` into
  1 kΩ was −2 mA, `i(H1)` of an `H` source driving 1 V into 1 kΩ was
  −1 mA, and `i(B1)` of `B1 b 0 V=2*V(in)` into 1 kΩ was −2 mA.
- **Before:** the opposite sign, so `F` and `H` also gave the opposite
  result.

## 4. Nested DC sweep

Order of the example `.dc V1 0 1 0.5 V2 0 1 1` used below:

| Point | V2, outer loop (V) | V1, inner loop (V) |
| --- | --- | --- |
| 1 | 0 | 0 |
| 2 | 0 | 0.5 |
| 3 | 0 | 1 |
| 4 | 1 | 0 |
| 5 | 1 | 0.5 |
| 6 | 1 | 1 |

- **Rule:** in `.DC src1 start1 stop1 step1 src2 start2 stop2 step2`,
  `src1` is swept over its range for each value of `src2`: `src1` is the
  inner loop. Points are computed and written in that order.
- **ngspice:** section 11.3.2. A run of `.dc V1 0 1 0.5 V2 0 1 1` gave
  `V1` = 0, 0.5, 1 with `V2` = 0, then the same with `V2` = 1.
- **Before:** `src2` was the inner loop.

## 5. Ground

- **Rule:** the node `0` is ground. A node named `gnd`, in any case, is
  ground too, at the top level as inside subcircuits.
- **ngspice:** section 2.1.3.5 (ngspice treats `gnd` as a global node and
  converts it to `0`; its switch `no_auto_gnd` is not provided here). In a
  run, `V1 a gnd DC 1` with `R1 a GND 1k` gave `v(a)` = 1 V.
- **Before:** `GND` was ground only inside subcircuits.

## 6. Mixed-signal boundary elements

A session reads `Aname [inputs] [outputs] model` for the voltage form of
`adc_bridge` and `dac_bridge`. The vectors have equal nonzero lengths and
pair in order. Digital names are case-insensitive and separate from the
analog nodes. The standalone program reports an input error naming the
bridge. An embedding program supplies the digital inputs to the session.

- A D/A 0 or 1 drives `out_low` or `out_high` (defaults 0 and 1 V). X
  drives `out_undef`, which defaults to their midpoint. A full upward or
  downward transition takes `t_rise` or `t_fall` (both default to 1 ns).
  A partial or interrupted transition uses the same slope from the
  present voltage. The digital pin's `input_load` defaults to 1 pF.
- An A/D gives 1 at or above `in_high` (default 0.9 V), 0 at or below
  `in_low` (default 0.1 V), and X in the open interval. At equal
  thresholds equality gives 1. Reversing the thresholds selects Schmitt
  behaviour. The upper and lower thresholds switch the output to 1 and 0
  respectively. Between them the previous value is held (initially 0).
  The session reports the change at the
  analog crossing and supplies the transport delay for the digital
  scheduler. The defaults of `rise_delay` and `fall_delay` are 1 ns.
- kirimaspice extensions are `cross_tol` for the time bracket of
  a detected transition (default 1 ps), and `r_z` for the resistance
  of a Z output to ground (default 1 TΩ).
- ngspice-47, run on 2026-12-03 and again on 2026-12-06, gave 0, U and 1
  at 0.5, 0.75 and 1 V with thresholds 0.5 and 1 V. With 0.2 and 1.2 V
  end levels the unknown level was 0.7 V.
  See the [reference circuit and measured ramp](../../tests/validation/ngspice/bridge_levels_and_edges.cir)
  and the [defaults and hysteresis reference](../../tests/validation/ngspice/bridge_defaults_and_hysteresis.cir).
  See [ngspice 47 manual, sections 8.3.1 and 8.3.2](https://ngspice.sourceforge.io/docs/ngspice-47-manual.pdf#page=240).

## 7. End-of-line comments

- Preserve the first line of the main deck as the title, including comment
  characters. Apply the rules below from the first line of an included file
  or library.
- `;` starts a comment even inside braces or quotes. Recognize `$` and `//`
  outside braces and single or double quotes at the start of a line or
  immediately after whitespace, including a tab. A `$` must also be followed
  by whitespace or the end of the line. Any text may follow `//`.
  This also applies in `.control`, where `$name` and `$&name` remain variables.
- A comment ends at the physical line break. Keep that break before joining
  continuations. Thus `R1 in 0 $ note` followed by `+ 1k` gives 1 kΩ, even
  with a comment line between them.

The comparison uses the [ngspice 47 manual, sections 2.4.4 and 2.4.5](https://ngspice.sourceforge.io/docs/ngspice-47-manual.pdf#page=54)
and `ngspice -b` version 47 on macOS arm64 on 2026-12-20 with no compatibility mode selected.

| Input | kirimaspice | ngspice 47 |
| --- | --- | --- |
| `1k $ load`, `1k // load`, `1k //load` | 1 kΩ, ignores later assignments | Same |
| `1k $load`, `1k//load` | Neither starts a comment | Both discard a following `M=2` |
| `1k$load M=2` | Invalid resistance | Applies `M=2`, giving −4 mA through the 2 V source |
| `$ load` and `// load` at the start of a line | Comments | Skips both, warns about `$ load` even on the first line of an included file |
| Nodes `a$b` and `$a` | Both valid | Accepts `a$b`, reports missing arguments for `V1 $a 0 2` |
| `{1k // x}` and `'1k // x'` | Both expressions give 1 kΩ | Both fail, with a missing closing brace in the first case |
| `{1k $ x}` and `'1k $ x'` | Expression errors | Both fail |
| `.include inc//r.inc` connecting 1 kΩ | −2 mA at 2 V with or without quotes | 0 A without quotes, −2 mA with quotes |
| `W=10u $ W=20u` and `IS=1e-14 $ IS=1e-12` | 10 µm and 10⁻¹⁴ A | Same |
| `alter r1 = 2k $ note` followed by `op // note` in `.control` | −1 mA at 2 V | Same. `echo $undefined` reports an undefined variable |

## 8. Names of nodes

- **Rule:** the name of a node has no comma: such a name on an element line is
  an input error with the number of the line. Blanks separate the nodes. A
  comma does so only in a pair of controlling nodes, `E1 out 0 (a,b) 2`.
- **Why:** `v(a,b)` is the voltage between the nodes `a` and `b` in every
  output and expression, so that no output could name a node `a,b`.
- **ngspice:** it reads the comma as a blank (version 47, run on 2027-01-02).
  `R1 in a,b 1k` has the nodes `in` and `a` there and stops with
  `unknown parameter (b)`; `V1 in, 0 1` is accepted. Here both are errors.
- **Before:** the comma was part of the name. An AC raw file had V(a) − V(b)
  under the name of the node `a,b`, and `V1 in, 0 1` left the node `in`
  without its source, without a message.

## Not decided here

- ngspice treats node names without regard to case in batch mode
  (section 2.1.3.4). kirimaspice does so too since `8364a9c` (decided on
  2026-11-21, outside this document), and writes them in lower case.
- ngspice lets the DC value be omitted when it is zero, so
  `V1 in 0 PULSE(...)` is accepted (section 4.1). kirimaspice accepts it
  too since `aef9135`; as in ngspice-47, the operating point takes the
  waveform's value at time 0 (0.3 V for `PULSE(0.3 2 ...)`, run on
  2026-11-21).
- ngspice can sweep a resistor or the temperature with `.DC`
  (section 11.3.2). kirimaspice does so too since 2026-12-24.

## Tests whose expected values change

Following these rules changes the expected values of existing tests. Those
changes go in commits of their own, separate from the implementation, and
carry `Approved-by`:

- rule 1: `UnitsParse.MixedCaseAndFollowedUnits` (`10MHz`);
- rule 3: `DCSolver.MultipleVoltageSources`, `DCSolver.NODESETInitialGuess`,
  `DCSolver.SingleResistor`, `DCSolver.VoltageDivider`,
  `DCSweepTest.BranchCurrentExtraction`,
  `LargeScale100.DC_ResistorMesh_100Devices`,
  `LargeScale300.DC_ResistorMesh_300Devices`,
  `LargeScale1000.DC_ResistorMesh_1000Devices`,
  `LargeScale3000.DC_ResistorMesh_3000Devices`,
  `TransferFunctionSolver.InputResistanceCheck`,
  `TransientSolver.DCCircuitSteadyState` and `cli_op_gnd_is_a_node`
  (measured by changing the sign of voltage sources only; `E`, `H` and `B`
  may add more);
- rule 4: `DCSweepTest.TwoDimensionalSweep_BasicStructure`;
- rule 5: `cli_op_gnd_is_a_node`;
- rule 2: none.

`cli_op_gnd_is_a_node` was renamed `cli_op_gnd_is_ground` when its
expected value was changed (commit `e147d5c`).

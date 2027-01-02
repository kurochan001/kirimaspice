# FLOATING_NODES: nodes without a DC path to ground

[日本語](FLOATING_NODES.ja.md) · This English text is the main version; the Japanese version follows it, and where they differ, this text holds.

Status: **approved (2027-01-02).**

With capacitors open, a node between two capacitors, a floating gate or the
isolated side of a transformer has no connection to ground, and its DC voltage is
not determined. Until v0.0.6 kirimaspice stopped there with `singular matrix: check V(x)`.
These rules let the analysis go on. "ngspice" below is what ngspice-47 (Homebrew, macOS
arm64) did with small netlists written for this document on 2027-01-02.

## 1. Which nodes float

- Terminals of one element are connected at DC when a direct current can flow
  between them: both ends of `R`, `L`, `V`, `D`, a switch, and of the outputs
  of `E`, `G`, `F`, `H` and `B`; the junctions and channels of `Q`, `J`, `Z`
  and `M`; the conductors of a line, on which a current goes to the other end and
  comes back. All terminals of a [Verilog-A model](OSDI.md) count as connected.
- Not connected: the ends of `C`, also of one with an expression; the gate of a
  MOSFET and its other terminals, unless `IGCMOD` or `IGBMOD` gives BSIM4 a gate
  current; the two windings of a `K`; the controlling nodes of `E`, `G`, `B` and a switch.
- A group of connected nodes without ground floats. It is found from the
  elements before the analysis, not from a failed factorization: with rounding
  errors a floating group may pass the factorization with an arbitrary voltage.

## 2. What happens to them

- One node of each floating group, the first in the order of the netlist, gets a
  conductance of 1 pS (1 TΩ) to ground. The value does not depend on `GMIN`.
  Without a current into the group this node has 0 V.
- Any other conductance gives the same voltages unless a current source feeds the
  group. 1 S is computed there, since 1 pS would be lost in the rounding beside
  large conductances of the group.
- One warning names the nodes:
  `no DC path to ground from x1, x2 and 3 others: 1 Tohm to ground added`.
- Circuits without a floating group are computed as before, bit by bit.

## 3. In which analyses

| Analysis | Connected |
| --- | --- |
| operating point, `.DC`, `.TF`, `.SENS` | as in rule 1 |
| `.AC`, `.NOISE`, `.DISTO`, `.SP`, transient, `.PSS`, poles and zeros | as in rule 1, and through capacitors, also those of devices |

- So 1 TΩ does not act on a node that a capacitor holds in a transient or in AC,
  and the charge of a floating gate stays. Only nodes without any capacitor, such
  as those of an isolated winding, keep the 1 TΩ there.
- So a pole at 0, as of a capacitor that only a current source feeds, stays at 0.
- With `UIC`, and at a node that `.IC` holds, the start is as before.

## 4. What is an error

- A current into a floating group, as of a current source that charges a
  capacitor, has no operating point. When the 1 TΩ carries more than 1 nA
  (1 kV), a message names the node and the current, and points to `UIC` and `.IC`.
  The analysis ends there as where the operating point does not converge: a `.DC` goes on
  with its other points, and the `.AC` of a linear circuit needs none.
  ngspice goes on with 10 mV for 1 µA into 1 nF.
- `.PSS` of a circuit with a node that only capacitors hold. Such a node keeps
  whatever charge it has, so that the periodic solution is not unique. A resistor to
  ground, such as 1 GΩ, makes it so.
- Loops of voltage sources, controlled sources that cancel a conductance, and a
  node that only the output of a `G`, `F` or current-form `B` source and capacitors reach:
  `singular matrix`, as before.

## Results with these rules

V1 is 1 V DC with a sine of 1 V at 1 kHz.

| Circuit | Value | Before | Now | ngspice |
| --- | --- | --- | --- | --- |
| R from V1 to o, R to ground, and C from o to x alone | V(x), operating point | stops | 0 V | 0.5 V |
| | V(x) at 1 kHz | 0.5 | 0.5 | 0.5 |
| V1, two capacitors of 1 µF in series, 1 kΩ | V between them | stops | 0 V | 0.990 V |
| | the same at 1 kHz | 0.964884 | 0.964884 | 0.964884 |
| Level 1 MOSFET, gate behind 1 nF from V1 | drain | stops | 5 V (off) | 5 V |
| BSIM4, gate behind 10 fF from V1 | drain | stops | 1 V (off) | 0.0889 V (on) |
| V1 behind 10 Ω at 1 mH, and an isolated winding of 1 mH (`K` 0.99) with 1 kΩ | V of the winding at 1 kHz | stops | 0.525 | 0.525 |
| Resistor between two nodes of its own | V | stops | 0 V | 0 V |
| `E` with an open controlling node | output | stops | 0 V | stops |
| 5 V source and 1 kΩ without ground | V of the source | stops | 5 V | stops |

Where ngspice gives another operating point, it seems to be that of a short
transient from uncharged capacitors. With `UIC`, V between the two capacitors is
1 V at the start, 0.990099 V after 10 µs, which is ngspice's operating point, and
0.5 V after 20 ms. That it is computed so is not confirmed.

## Decisions

1. **0 V, not the voltages of uncharged capacitors.** It is what a
   resistor of 1 TΩ gives, it does not depend on capacitors, and another
   value can be chosen (`.IC` for a transient, or an own resistor). The other way
   is nearer to ngspice (`x` above has 0.5 V, the BSIM4 transistor is on), but it
   needs the capacitances of all devices at the operating point.
2. **A warning, not an error.** A misspelled node, which the error found, is
   found by the warning only.

## Not included

- `.OPTIONS RSHUNT`, a resistor from every node to ground.

# Device models in pictures

[日本語](DEVICE_MODELS.ja.md) · [Project README](../README.md) · This English text is the main version; the Japanese version follows it, and where they differ, this text holds.

**Written 2026-12-23** for commit `c8575ad`, and updated with the program since. This guide shows what each
semiconductor model of kirimaspice does, which parameter causes which part
of a curve, and which model to choose. Every curve is a run of the program,
drawn by `tools/device_figures.py`, and the card that gave it stands in the
figure or beside it. The cards are examples made up for this page; they
describe no product and no process.

For the syntax, every parameter and its default, see the
[Reference Manual](REFERENCE_MANUAL.md#elements). For what is wrong or
missing in a model, see [KNOWN_ISSUES](../KNOWN_ISSUES.md#device-models).

## Contents

- [Choose a model](#choose-a-model)
- [Terminals and signs](#terminals-and-signs)
- [Diode](#diode)
- [Bipolar transistor](#bipolar-transistor)
- [MOSFET: which level](#mosfet-which-level)
- [MOSFET: gate capacitances](#mosfet-gate-capacitances)
- [MOSFET: four effects of BSIM4](#mosfet-four-effects-of-bsim4)
- [MOSFET: tunnelling through the gate of BSIM4](#mosfet-tunnelling-through-the-gate-of-bsim4)
- [MOSFET: temperature](#mosfet-temperature)
- [MOSFET: noise](#mosfet-noise)
- [JFET and MESFET](#jfet-and-mesfet)
- [Power devices](#power-devices)
- [Compared with ngspice-47](#compared-with-ngspice-47)
- [When a model surprises you](#when-a-model-surprises-you)
- [Where the equations are](#where-the-equations-are)

## Choose a model

| You have | Write | Start with |
| --- | --- | --- |
| A diode, a rectifier, a clamp | `D`, `.MODEL ... D` | `IS`, `N`, `RS`; `CJO` and `TT` when it switches |
| A bipolar transistor | `Q`, `.MODEL ... NPN` or `PNP` | `IS`, `BF`, `VAF`; `CJE`, `CJC`, `TF` for speed |
| A MOSFET, to learn or to check by hand | `M`, `LEVEL=1` | `VTO`, `KP`, `LAMBDA` |
| An older MOSFET card with `LEVEL=3` | `M`, `LEVEL=3` | the card as it is |
| A MOSFET below about 1 µm, or any card made for BSIM4 | `M`, `LEVEL=54` | the card as it is |
| A card made for BSIM3 | `M`, `LEVEL=49` | the equations are those of version 3.3 ([what is missing](../KNOWN_ISSUES.md#device-models)) |
| A junction FET | `J`, `.MODEL ... NJF` or `PJF` | `VTO`, `BETA`, `LAMBDA` |
| A GaAs MESFET | `Z`, `.MODEL ... NMF` or `PMF` | `VTO`, `BETA`, `ALPHA`, `B` |
| A power MOSFET, an IGBT, a SiC MOSFET, a GaN HEMT | `M`, `LEVEL=20`, `21`, `10`, `11` | the parameters by name; each is kirimaspice's own simplified model |
| An ideal switch or a relay | `S` or `W`, `.MODEL ... SW` or `CSW` | `VT` and `VH` (`IT`, `IH`), `RON`, `ROFF` ([rules](REFERENCE_MANUAL.md#switches)) |
| A thyristor or a triac | `S` with three nodes, or `Y` | `VTM`, `IGT`, `IH` on the element line; there is no card |

[What each device model includes](REFERENCE_MANUAL.md#what-each-device-model-includes)
says for each of them whether it has charge, noise, temperature,
sensitivities and `.PZ`.

## Terminals and signs

![Fifteen symbols with numbered terminals in the order of the netlist line and an arrow for the positive current: R, C, L, V, I, E, D, NPN, PNP, JFET and MESFET, NMOS, PMOS, SCR, TRIAC and T.](figures/device-symbols.svg)

- The numbers are the order of the nodes on the element line. A MOSFET is
  drain, gate, source, bulk; a bipolar transistor is collector, base,
  emitter.
- The green arrow is the current that `I(<name>)` gives in a `B`
  expression. It enters the first terminal of every element. A supply that
  delivers current is therefore negative, and so are the collector current
  of a PNP and the drain current of a PMOS that conduct.
- A PMOS card has a negative `VTO`: `VTO=-0.7`. A positive one makes a
  transistor that conducts at V<sub>GS</sub> = 0.

## Diode

![Left: forward current at −40, 27 and 125 °C on a logarithmic scale, straight lines that bend at the top. Right: junction capacitance from −10 to 0.5 V, 0.67 pF at −10 V and 2 pF at 0 V.](figures/device-diode.svg)

| Part of the curve | Set by | In the figure |
| --- | --- | --- |
| Height of the straight line | `IS` | 39 µA at 0.6 V and 27 °C |
| Slope of the straight line | `N` and the temperature | A decade every 62.5 mV at 27 °C, N·V<sub>T</sub>·ln 10; 49.2 mV at −40 °C and 83.8 mV at 125 °C |
| Bend at high current | `RS` | 94 mA at 1 V, where the 2 Ω take 0.19 V |
| Shift with temperature | `XTI`, `EG` | From 27 to 125 °C, 160 times the current at 0.6 V |
| Capacitance in reverse | `CJO`, `VJ`, `M` | CJO (1 − V/VJ)<sup>−M</sup>: 2 pF at 0 V, 0.67 pF at −10 V |
| Capacitance in forward | `FC`, `TT` | A straight line above `FC`·`VJ` = 0.35 V; `TT`, 0 here, adds the diffusion capacitance |
| Breakdown | `BV`, `IBV` | At −12 V, outside the figure |

A run that sweeps the voltage at three temperatures:

```spice
Diode at three temperatures
V1 a 0 0
D1 a 0 DM
.model DM D(IS=1e-14 N=1.05 RS=2 CJO=2p VJ=0.7 M=0.4 BV=12)
.dc V1 0 1 0.01
.temp -40 27 125
.end
```

With `--raw-out`, the raw file holds one plot for each temperature.

Real diodes leave the straight line of `IS` at both ends, and leak in reverse.
The cards of manufacturers describe this with more parameters:

![Left: forward current of a card with ISR, IS, IKF and RS, four regions of different slope, against the straight line of IS alone. Right: reverse current with the breakdown at −12 V, and with the leakage of IBVL and of JTUN added.](figures/device-diode-regions.svg)

| Region | Set by | In the figure |
| --- | --- | --- |
| Low forward voltage | `ISR`, `NR` | 27 nA at 0.3 V, where `IS` alone gives 1.1 nA; a decade every 120 mV |
| Middle | `IS`, `N` | From about 0.45 V on; 17 µA at 0.55 V |
| High current | `IKF` | Half the current of `IS` at `IKF` = 1 mA, and half its slope above |
| Top | `RS` | 62 mA at 0.9 V, where the 0.5 Ω take 31 mV |
| Reverse, before the breakdown | `ISR` | 0.14 nA at −1 V and 0.30 nA at −10 V: the depletion layer grows |
| The same with a leakage | `JTUN`, `NTUN` | 63 nA at −10 V |
| Soft knee | `IBVL`, `NBVL` | 40 nA at −11 V instead of 0.31 nA |
| Breakdown | `BV`, `IBV`, `NBV` | `IBV` = 1 mA at −12 V |

A diode does not stop conducting when its current is 0. The charge `TT`·I must leave first:

![Left: current of a diode that is turned off through an inductor. It falls to −6.4 A and stops at once with VP = 0; with 0.1 and 0.4 it turns earlier and returns exponentially. Right: its voltage, which falls at once with VP = 0 and more slowly with 0.4.](figures/device-diode-recovery.svg)

- **`TT`** sets the charge and with it how long the reverse current flows. With `TT` alone it stops at
  once, a hard recovery, which makes voltage peaks and ringing in a power circuit.
- **`VP`** makes the recovery soft: the figure's current turns at −3.9 A with `VP` = 0.4,
  and then falls with the time constant `VP`·`TT` = 12 ns.

For the first look at a rectifier or a converter, a card with `RON`, `ROFF`, `VFWD`, `VREV` or
`RREV` takes straight lines in place of all this, as in LTspice:
`.model DM D(Ron=0.1 Vfwd=0.5)`.

![Left: forward current. With RON and VFWD alone it is 0 up to 0.5 V and then a straight line of 0.1 Ω; EPSILON rounds the corner over 0.4 V; ILIMIT bends the line towards 5 A. Right: the same for the breakdown at −10 V with RREV, REVEPSILON and REVILIMIT.](figures/device-diode-straight.svg)

It has no charge, no temperature and no noise.

All parameters, the equations and the differences from ngspice and PSpice are
in the reference manual, [Diode cards](REFERENCE_MANUAL.md#diode-cards) and
[Diodes of straight lines](REFERENCE_MANUAL.md#diodes-of-straight-lines).

## Bipolar transistor

![Left: Gummel plot, collector and base current over V(b), with the current gain marked at three points: 34, 96 and 27. Right: collector current over V(c) for base currents of 10 to 50 µA, slightly rising lines.](figures/device-bjt.svg)

The distance between the two lines of the Gummel plot is the current gain.
It is not one number:

| Region | Gain in the figure | Limited by |
| --- | --- | --- |
| Low current, 25 nA | 34 | `ISE`, `NE`: recombination adds to the base current |
| Middle, 0.2 mA | 99, the largest | `BF` = 100 |
| High current, 55 mA | 27 | `IKF`: high injection |

- **`VAF`** gives the output curves their slope. With I<sub>B</sub> = 30 µA the
  collector current is 2.70 mA at 2 V and 2.86 mA at 5 V. The line through
  the two meets zero at −49 V, close to −`VAF`.
- **`RC`, `RE` and `RB`** take voltage at high current: they bend both lines
  at the top right of the Gummel plot, and set how early a transistor
  saturates.
- The charges come from `CJE`, `CJC`, `TF` and `TR`, all 0 without a value:
  a transistor whose card has none of them switches without delay.

Power transistors need two more effects:

![Left: collector current over the collector voltage for four base currents; with RCO the curves rise slowly over up to 4 V, without it they are flat from 0.3 V on. Right: current gain over the collector current for NKF 0.35, 0.5 and 0.65, falling above IKF.](figures/device-bjt-quasi-saturation.svg)

- **`RCO`, `VO` and `GAMMA`** describe the lightly doped layer of the collector.
  At I<sub>B</sub> = 1.2 mA the figure's transistor carries 99 mA at 1 V without the
  layer and 51 mA with it: the layer takes the voltage, and the inner transistor
  is saturated. This is the quasi-saturation. `QCO` is the charge that the layer
  stores then, which slows down switching off.
- **`NKF`** sets how fast the gain falls above `IKF`. At 2 A, four times `IKF`,
  it is 46, 21 and 4 for `NKF` = 0.35, 0.5 and 0.65.

All parameters, the equations and the differences from ngspice and PSpice are
in the reference manual, [Bipolar cards](REFERENCE_MANUAL.md#bipolar-cards).

## MOSFET: which level

![Left: drain current over V(d) for LEVEL=1, 3 and 54. At V(g) = 1.8 V level 1 reaches 12.6 mA and the other two about 4.5 mA. Right: drain current over V(g) on a logarithmic scale. Level 1 drops at once to 2 pA at 0.45 V; level 3 and BSIM4 fall as straight lines.](figures/device-mos-levels.svg)

The three cards share the oxide (4 nm), the low-field mobility (350 cm²/Vs)
and the threshold (0.45 V), and the transistor is W = 10 µm, L = 0.25 µm:

```spice
One transistor in three levels
VD d 0 1.8
VG g 0 0
V1 d d1 0
V3 d d3 0
V4 d d4 0
M1 d1 g 0 0 N1 W=10u L=0.25u
M3 d3 g 0 0 N3 W=10u L=0.25u
M4 d4 g 0 0 N4 W=10u L=0.25u
.model N1 NMOS(LEVEL=1 VTO=0.45 KP=302u LAMBDA=0.08 GAMMA=0.5 PHI=0.85 TOX=4n)
.model N3 NMOS(LEVEL=3 VTO=0.45 UO=350 TOX=4n NSUB=2e17 GAMMA=0.5 VMAX=1e5 THETA=0.15
+ ETA=0.003 KAPPA=0.3 XJ=0.05u NFS=2e11)
.model N4 NMOS(LEVEL=54 VERSION=4.8.3 VTH0=0.45 U0=0.035 TOXE=4n NDEP=2e17 VSAT=1e5
+ LPE0=0 DVT0=1 ETA0=0.02)
.dc VG 0 1.8 0.02
.print dc i(V1) i(V3) i(V4)
.end
```

| | `LEVEL=1` | `LEVEL=3` | `LEVEL=54`, BSIM4 |
| --- | --- | --- | --- |
| Current at V(g) = V(d) = 1.8 V | 12.59 mA | 4.54 mA | 4.44 mA |
| Current at V(g) = 0.9 V, V(d) = 1.8 V | 1.40 mA | 1.16 mA | 0.86 mA |
| Below the threshold | None, only `GMIN`: 1.8 pA | A decade per 75 mV, with `NFS` | A decade per 71 mV |
| Velocity saturation | No | `VMAX` | `VSAT` |
| Mobility falls with the gate voltage | No | `THETA` | `UA`, `UB`, `UC`, `EU` |
| Threshold falls with the drain voltage | No | `ETA` | `ETA0`, `ETAB`, `DSUB` |
| Length and width change the threshold | No | `XJ`, `DELTA` | `DVT0` to `DVT2W`, `LPE0`, `K3`, `W0` |
| Gate leakage by tunnelling | No | No | `IGCMOD`, `IGBMOD` ([figure](#mosfet-tunnelling-through-the-gate-of-bsim4)) |
| Good for | Learning, estimates by hand | Older cards, channels of some micrometres | Cards made for BSIM4 |

Level 1 is not wrong in this figure. It answers another question: what a
transistor with a long channel would do. For L = 0.25 µm it overstates the
current 2.8 times.

## MOSFET: gate capacitances

![Gate–source, gate–drain and gate–bulk capacitance over the gate voltage, for level 1 on the left and BSIM4 on the right, as fractions of Cox W L.](figures/device-mos-capacitance.svg)

The gate of a MOSFET is a capacitor, and where its other plate is depends on
the region of operation. With V(d) = 1 V:

| Gate voltage | Region | To the bulk | To the source | To the drain |
| --- | --- | ---: | ---: | ---: |
| −1 V | Off, holes under the oxide | 1 | 0 | 0 |
| 1 V | Saturation | 0 | 2/3 | 0 |
| 3 V | Linear | 0 | 0.57 | 0.41 |
| Far above V(d) + V<sub>th</sub> | Linear | 0 | 1/2 | 1/2 |

These are the fractions of Meyer's model, which levels 1 and 3 use once the
oxide thickness is known. **A level 1 card without `TOX` has no gate
capacitance at all**, only the overlaps `CGSO`, `CGDO` and `CGBO`. Level 3
takes 100 nm without `TOX`.

BSIM4 computes the charges of the four terminals instead. The curves have a
similar shape without the corners. The capacitance to the bulk is 0.72 at
−1 V, not 1, because `CAPMOD=2` counts the thickness of the charge layer;
`CAPMOD=0` gives 1.00. The charge is conserved over a cycle, which Meyer's capacitances do not guarantee
([KNOWN_ISSUES](../KNOWN_ISSUES.md#device-models)). `CAPMOD` selects the
charge model and `XPART` how drain and source share the channel charge
([Reference Manual](REFERENCE_MANUAL.md#bsim4-capacitances-level14-or-54)).

## MOSFET: four effects of BSIM4

![Four panels of drain current over gate voltage: the body effect, the lowering of the threshold by the drain voltage, poly-gate depletion with NGATE, and gate-induced drain leakage with AGIDL.](figures/device-bsim4-effects.svg)

| Effect | What happens | Parameters | In the figure |
| --- | --- | --- | --- |
| Body effect | A bulk below the source raises the threshold | `K1`, `K2` | 1 µA flows at V(g) = 0.404 V with V(b) = 0, at 0.496 V with −0.6 V, at 0.568 V with −1.2 V |
| Drain-induced barrier lowering (DIBL) | A high drain voltage lowers the threshold | `ETA0`, `ETAB`, `DSUB` | 1 µA flows at V(g) = 0.404 V with V(d) = 0.05 V, at 0.361 V with 1.2 V |
| Poly-gate depletion | The gate itself depletes and takes part of the voltage | `NGATE` | At 1.2 V, 0.549 mA without `NGATE`, 0.469 mA with 1e20, 0.354 mA with 3e19 |
| Gate-induced drain leakage (GIDL) | Current tunnels from the drain to the bulk when the gate is low | `AGIDL`, `BGIDL`, `CGIDL`, `EGIDL` | At V(g) = −1.2 V, 23 nA instead of 1.2 pA |

The last two are off unless the card gives `NGATE` and `AGIDL`. The Reference
Manual has their parameters:
[leakage](REFERENCE_MANUAL.md#bsim4-gate-induced-leakage-level14-or-54),
[depletion](REFERENCE_MANUAL.md#bsim4-poly-gate-depletion-level14-or-54).

## MOSFET: tunnelling through the gate of BSIM4

![Size of the gate current. Left, over the gate voltage for oxides of 1.5, 2 and 3 nm: at 1.2 V it is 3 µA, 11 nA and 0.26 pA. Right, over the drain voltage: without PIGCD it falls by almost two decades within 0.05 V, with PIGCD = 1 by a quarter up to 1.2 V.](figures/device-bsim4-tunnelling.svg)

The gate of a transistor takes no direct current unless the card says so.
With `IGCMOD` and `IGBMOD` BSIM4 computes the current that tunnels through
the oxide.

| `TOXE` | Gate current at V(g) = 1.2 V | At −1.2 V |
| --- | --- | --- |
| 1.5 nm | 3.07 µA | 0.78 µA |
| 2 nm | 11.4 nA | 2.4 nA |
| 3 nm | 0.26 pA | 0.036 pA |

- It matters for a node that must hold its charge, such as a sampling
  capacitor or a dynamic gate, and for the leakage of a large circuit.
- The right panel shows a trap: a card without `PIGCD` has almost no gate
  current once the drain has a voltage. That is the default of the BSIM4 code,
  and ngspice-47 does the same.

The Reference Manual has the
[parameters](REFERENCE_MANUAL.md#bsim4-gate-tunnelling-current-level14-or-54).

## MOSFET: temperature

![Drain current at −40, 27 and 125 °C. On a linear scale the curves cross near 0.53 V and the cold transistor carries most at 1.8 V. On a logarithmic scale the hot transistor leaks most.](figures/device-mos-temperature.svg)

Heat acts in two ways that oppose each other: the threshold falls, which
raises the current, and so does the mobility, which lowers it.

| V(g) | −40 °C | 27 °C | 125 °C | Which wins |
| --- | ---: | ---: | ---: | --- |
| 0.2 V | 0.26 nA | 4.2 nA | 44 nA | The threshold: more current when hot |
| 0.53 V | 47 µA | 47 µA | 44 µA | Neither: the curves cross |
| 1.8 V | 5.75 mA | 4.44 mA | 3.21 mA | The mobility: less current when hot |

`.TEMP` or `.OPTIONS TEMP` sets the temperature of the circuit; `TNOM` on the
card says at which temperature its parameters were measured
([Reference Manual](REFERENCE_MANUAL.md#models)). The MESFET, the SCR and the
TRIAC do not change with temperature.

## MOSFET: noise

![Input-referred noise density of a common-source stage over frequency: a line that falls as one over the square root of the frequency meets a constant floor of 7.1 nV/√Hz near 200 kHz.](figures/device-mos-noise.svg)

- **Flicker noise** comes from `KF` and `AF` and rules at low frequency. It
  is 0 without `KF`.
- **Thermal noise** is there without any parameter. In this stage the
  channel and the drain resistor together give 7.1 nV/√Hz at the input.
- The two are equal at the corner, near 200 kHz here. `KF` moves it.

```spice
Noise of a common-source stage
VDD vdd 0 1.8
VIN g 0 DC 1 AC 1
RD vdd d 10k
M1 d g 0 0 N W=10u L=1u
.model N NMOS(LEVEL=1 VTO=0.7 KP=100u LAMBDA=0.05 TOX=10n KF=3e-25 AF=1)
.noise v(d) VIN dec 10 10 100meg
.end
```

BSIM4 has its own noise parameters and models, which `FNOIMOD` and `TNOIMOD`
select ([KNOWN_ISSUES](../KNOWN_ISSUES.md#device-models) says what the tests
cover).

## JFET and MESFET

![Output curves for gate voltages of 0, −0.5, −1 and −1.5 V. The dots mark where the current saturates: at V(g) − VTO for the JFET, at 1.5 V for every curve of the MESFET.](figures/device-jfet-mesfet.svg)

Both conduct at V(g) = 0 and turn off at `VTO`, −2 V here. They differ in
where the current saturates. In the JFET the channel pinches off at
V<sub>GS</sub> − `VTO`, so the knee moves with the gate. In Statz's MESFET it
lies at 3/`ALPHA`, whatever the gate voltage.

| | JFET (`J`) | MESFET (`Z`) |
| --- | --- | --- |
| Current in saturation | `BETA` (V<sub>GS</sub> − `VTO`)² (1 + `LAMBDA` V<sub>DS</sub>) | the same, divided by 1 + `B` (V<sub>GS</sub> − `VTO`) |
| At V(g) = 0, V(d) = 5 V | 4.40 mA | 2.75 mA |
| Gate | A junction to source and drain, `IS` and `N` | A Schottky junction to source and drain, `IS` |
| Capacitance | Follows the voltage, `CGS`, `CGD`, `PB` | The same, by Statz's gate charge; a constant `CDS` |
| Temperature | Yes | No |

The table is for `LEVEL=1`. A JFET card with `LEVEL=2` has the model of Parker and Skellern, for GaAs transistors whose
threshold and output conductance differ between slow and fast signals
([its parameters, with an example](REFERENCE_MANUAL.md#jfet-cards-of-level-2)).

In normal use the gate junctions are reverse biased. A gate above about
0.6 V conducts, in the circuit as in the model.

## Power devices

![Left: a 20 V, 50 Hz sine and the voltage on a load behind an SCR, which follows the sine from the gate pulse at 4 ms to the zero crossing. Right: the collector current of an IGBT decays exponentially after the gate goes low.](figures/device-switching.svg)

**The SCR (`S`) and the TRIAC (`Y`)** latch when they turn on and carry at
least `IH`. Below `IH`, a gate current of at least `IGT` can maintain conduction
while the main voltage in the conducting direction exceeds `VTM`. Without gate
drive, [the model](spec/THYRISTOR.md) allows a transition between breakover
and holding. In the figure the load gets the sine less the on-voltage of
1.25 V (18.75 V of the 20 V) and turns off at 9.8 ms, just before the source
crosses zero. An SCR blocks the negative half; a TRIAC conducts in both
directions.

```spice
SCR phase control
V1 a 0 SIN(0 20 50)
S1 a k g VBF=400 IGT=5m IH=10m RON=0.05 VTM=1.2 VGT=0.8
RL k 0 20
IG k g PULSE(0 20m 4m 1u 1u 200u 20m)
RG g k 1k
.tran 20u 40m
.end
```

**The power MOSFET with a card of type `VDMOS`** is the one of these with the model of
ngspice and LTspice, so that the cards of manufacturers for those programs can be used:

![Left: drain current over the drain voltage for four gate voltages. With RQ and VQ the curves rise slowly and lie close together, without them they turn flat below 10 V. Right: gate voltage over the gate charge for supplies of 20 and 80 V. Both stand still at 4.9 V while the drain voltage falls, longer for 80 V.](figures/device-power-mosfet.svg)

- **`RQ` and `VQ`** make the resistance of the drain grow with its voltage. At
  5 V the figure's transistor carries 146 A at a gate voltage of 9 V without them and
  51 A with them, hardly more than at 7 V.
- **`CGDMAX`, `CGDMIN` and `A`** set the flat part of the right curve: while the drain
  voltage falls, all of the gate current goes into `CGD`, and the gate voltage
  stands still. This part sets how fast the transistor switches.
- **The body diode** from the source to the drain is on the same card, with `IS`, `RB`, `CJO`, `TT`, `VP` and `BV`.
- **`THERMAL`** on the element line lets the transistor heat itself. The nodes `tj` and `tc` have the
  temperatures of the junction and of the case:

![Left: drain current over the drain voltage for five gate voltages. With THERMAL the currents of 6, 7 and 8 V fall with the drain voltage, where without it they are flat. Right: a switched load. The temperature of the junction rises by 12 to 15 K in each pulse and falls again; that of the case rises slowly to 52 °C.](figures/device-self-heating.svg)

At a gate voltage of 8 V and 20 V on the drain this transistor reaches 161 °C, and carries 4.5 A in place of
6.0 A: `KP` falls and `RD` grows. At 4 V it carries a little more than when cold, as the threshold falls
too. There a transistor that is kept partly on can run away.
[Self-heating of power devices](REFERENCE_MANUAL.md#self-heating-of-power-devices)

All parameters, the equations and the differences from the other programs are in the reference manual,
[Power MOSFET cards](REFERENCE_MANUAL.md#power-mosfet-cards).

**The IGBT (`LEVEL=21`)** keeps conducting after its gate goes low: the
stored carriers leave with the lifetime `TAU`. The current falls to 37 %,
e<sup>−1</sup>, in each `TAU`, and this tail is what makes an IGBT lose
energy at turn-off.

| Device | `LEVEL` | What sets it apart from a level 1 MOSFET |
| --- | --- | --- |
| SiC MOSFET | 10 | A drift resistance, `RDRIFT`, in the drain |
| GaN HEMT | 11 | A constant `CGS`, `CGD` and `CDS`, extra current above `VBD` |
| VDMOS, simple | 20 | A `CGD` that moves between `CGDMAX` and `CGDMIN` with the voltage |
| IGBT | 21 | The tail current of `TAU`; the terminals are collector, gate, emitter |

These four are kirimaspice's own simplified models, so a manufacturer's model
card cannot be used for them as it is. Compare the result with the data sheet
before you rely on it.

## Compared with ngspice-47

The cards of this page, run in both programs on 2026-12-23 at 27 and 125 °C.
The number is the largest relative difference of the current over the sweep,
for currents above 1 nA.

| Device | Sweep | Largest difference |
| --- | --- | ---: |
| Diode | 0.02 to 1 V | 1.1×10<sup>−5</sup> |
| Bipolar transistor | V(b) 0.3 to 1 V | 1.3×10<sup>−5</sup> |
| MOSFET level 1 | V(g) 0 to 1.8 V | 3.6×10<sup>−6</sup> |
| MOSFET level 3 | V(g) 0 to 1.8 V | **8.5×10<sup>−2</sup>**; 3.2×10<sup>−3</sup> with `.options badmos3` in ngspice |
| BSIM4, L = 0.25 µm | V(g) 0 to 1.8 V | 3.8×10<sup>−6</sup> |
| BSIM4, L = 0.1 µm, also with `NGATE` and with `AGIDL` | V(g) 0 to 1.2 V, from −1.2 V with `AGIDL` | 3.8×10<sup>−6</sup> |
| JFET | V(d) 0.1 to 5 V | 1.3×10<sup>−6</sup> |
| MESFET | V(d) 0.1 to 5 V | 3.2×10<sup>−6</sup> |

Level 3 differs because ngspice-47 departs from the published equations in
the channel-length modulation; [KNOWN_ISSUES](../KNOWN_ISSUES.md#device-models)
describes it. The remaining 3.2×10<sup>−3</sup> lies below the threshold, near
V(g) = 0.3 V; its cause is not confirmed. The numbers hold for these cards and
sweeps. They say nothing about other parameters.

## When a model surprises you

| What you see | Likely cause | What to do |
| --- | --- | --- |
| A short BSIM4 transistor carries no current, though `VTH0` is low | `LPE0` is 1.74×10<sup>−7</sup> m by default and raises the threshold as L shrinks. With `VTH0=0.4`, `NDEP=1e18` and L = 0.1 µm nothing flows at 1.2 V, here and in ngspice-47 | Give `LPE0` (0 turns it off), and `K1` and `K2` |
| No current at all below the threshold | Level 1 has none | Use level 3 with `NFS`, or BSIM4 |
| Far too much current in a short transistor | Level 1 has no velocity saturation | Use level 3 with `VMAX`, or BSIM4 |
| A current far smaller than expected | `L` was left out: 100 µm at levels 1 and 3, 5 µm for BSIM3 and BSIM4 | Write `W` and `L` on the element line |
| An edge without any delay | No capacitance on the card: `TOX` at level 1, `CJO`, `CJE`, `TF` … | Give the capacitances |
| A transient stops with `no capacitance holds V(x)` | A node between level 1 or level 3 MOSFETs has none | Add the load, or `.OPTIONS CSHUNT` ([FAQ](FAQ.md#what-can-i-do-when-a-transient-stops-with-newton-iteration-limit)) |
| An SCR turns off when the gate pulse ends | The load current is below `IH` | Check the load line against the [holding point](spec/THYRISTOR.md) |
| A warning names a parameter as not used | The model does not have it; the run goes on without it | Compare the list in the [Reference Manual](REFERENCE_MANUAL.md#models) |
| A current that differs from ngspice | A `LEVEL` that means another device, level 3 | [Side by side](PORTING.md#side-by-side) |

## Where the equations are

[Architecture](ARCHITECTURE.md#devices) lists the source files of every
device. For the equations themselves, read the FinFET in the
[Reference Manual](REFERENCE_MANUAL.md#finfet-level12), and the published
sources for the others: Berkeley's manual for BSIM4 4.8.3, and the SPICE
literature for levels 1 and 3, the bipolar transistor and the diode. How a
device enters the matrix is in
[How the circuit solver works](SOLVER_ALGORITHMS.md#add-the-device-stamps).

# Examples

[日本語](README.ja.md) · [Project README](../README.md) · This English text is the main version; the Japanese version follows it, and where they differ, this text holds.

Each netlist in the table illustrates a feature. CTest runs these circuits and compares each result
with the analytic solution using the tolerance in the last column
(`tests/scripts/test_examples.py`, tests `example_*`). Unless labelled otherwise, the measurements of the first
six examples are from `60c52d5` on 2026-12-06, those of the next seven from
`c8575ad` on 2026-12-23, those of the next three from 2026-12-24 and those of the last two from 2026-12-25; CTest checks them against the analytic values, not these
digits. Run the examples from the top of the source tree after
[building](../docs/USER_MANUAL.md#build).

| File | Shows | Analysis | Checked quantity | Analytic value | Program | CTest tolerance |
| --- | --- | --- | --- | --- | --- | --- |
| [test_simple_divider.sp](test_simple_divider.sp) | the first run of the [User Manual](../docs/USER_MANUAL.md#run-your-first-simulation) | operating point | V(n2) | 1.65 V | 1.65 V | 1e-6 V |
| [params_subckt.sp](params_subckt.sp) | `.PARAM`, `.FUNC` and a subcircuit with a parameter | operating point | V(out) | 1.33333 V | 1.33333 V | 1e-5 V |
| [diode_iv.sp](diode_iv.sp) | a `.MODEL`, a DC sweep and the sign of a source current | DC sweep | i(v1) at 0.6 V | −1.18719×10⁻⁴ A | −1.18719×10⁻⁴ A | 1e-6 relative |
| [rc_step.sp](rc_step.sp) | a `PULSE` source and the raw output | transient | V(out) at 1 ms | 0.632121 | 0.632105 | 5e-5 |
| [rc_discharge.sp](rc_discharge.sp) | `.IC` with `UIC`, and the integration methods | transient | V(out) at 1 ms | 0.367879 | 0.367895 (trap) | 5e-5 (trap), 1e-4 (gear), 3e-3 (euler) |
| [rc_lowpass_ac.sp](rc_lowpass_ac.sp) | an AC input and the AC CSV | AC | \|V(out)\| at 1 kHz | −16.0722 dB | −16.0722 dB | 1e-6 dB |
| [rlc_step.sp](rlc_step.sp) | an overshoot, `.MEASURE` and `.PZ` | transient, poles | peak of V(out) | 1.526621 V | 1.526567 V | 3e-4 V |
| [rc_step_param.sp](rc_step_param.sp) | `.STEP` over three capacitors | transient | t50 at 1 µF | 0.693147 ms | 0.693161 ms | 5e-8 s |
| [square_fourier.sp](square_fourier.sp) | `.FOUR`, harmonics and THD | transient | V(out), third harmonic | 0.067106 V | 0.067108 V | 3e-5 V |
| [rc_noise.sp](rc_noise.sp) | `.NOISE`, density and total | noise | V(out), 1 kHz to 100 GHz | 64.341 µV | 64.3235 µV | 1e-3 relative |
| [tline_reflection.sp](tline_reflection.sp) | a lossless line `T` without matching | transient | V(far) at 15 ns | 1 V | 1 V | 1e-9 V |
| [mos_amplifier.sp](mos_amplifier.sp) | one circuit in five analyses | `.OP`, `.TF`, `.DC`, `.TRAN`, `.AC` | gain | −3.12767 | −3.12767 | 1e-5 relative |
| [cmos_inverter.sp](cmos_inverter.sp) | NMOS and PMOS, delay with `.MEASURE` | `.DC`, transient | switching point | 0.9 V | 0.9 V | 1e-6 V |
| [lowpass_sparam.sp](lowpass_sparam.sp) | `.SP`, `.PORT` and the Touchstone file | S-parameters | \|S21\| at 1 GHz | 0.707107 | 0.707106 | 2e-6 |
| [rc_monte_carlo.sp](rc_monte_carlo.sp) | `.MC`, `gauss` and the CSV of the runs | AC, 2000 times | standard deviation of the cutoff | 85.7 Hz (linear estimate) | 86.1 Hz | 5 Hz |
| [divider_worst_case.sp](divider_worst_case.sp) | `.WCASE`, `.OPTIMIZE` and `.PARAM` | operating point, 9 cases and a search | largest V(out) with 5 % parts | 3.42131 V | 3.42131 V | 1e-5 V |
| [bandgap_reference.sp](bandgap_reference.sp) | `.DC TEMP` and `M=` | DC sweep of the temperature | V(p) − V(e) at 125 °C | 71.3455 mV | 71.3454 mV | 1e-6 V |
| [bjt_distortion.sp](bjt_distortion.sp) | `.DISTO`, `DISTOF1` and `.PRINT DISTO` | distortion | HD2 of V(c1) at 1 kHz | 0.966503 % | 0.966503 % | 1e-5 relative |
| [buck_converter.sp](buck_converter.sp) | a power MOSFET, currents of elements, `par('...')` for powers and a diode that heats itself | transient | load and losses together | 9.4036 W, what the sources deliver | 9.4034 W | 1e-3 W |
| [gm_over_id.sp](gm_over_id.sp) | operating values as outputs, `@m1[gm]`, and `.MEASURE` over them | DC sweep | gm at gm/ID = 15 /V with the width it finds | 1 mS | 0.99955 mS | 2e-6 S |

## Additional examples on `main`

- [`periodic_rc.sp`](periodic_rc.sp) uses [`.PSS`](../docs/PERIODIC_ANALYSIS.md) to save one period of the RC response to a square wave. A 100 µs period at 1 µs intervals gives 101 samples including both endpoints.
- [`osdi_divider.sp`](osdi_divider.sp) replaces one 1 kΩ resistor with a compiled Verilog-A model. Follow the [OSDI build and run instructions](../docs/notes/verilog-a-osdi-plan.md#run) and check for 1.65 V at `out`.

## Voltage divider

![VDD connects n1 to ground. The midpoint n2 between the two 1 kΩ resistors is at 1.65 V. The arrow into the positive supply terminal defines positive I(VDD).](../docs/figures/voltage-divider.svg)

```sh
build/kirimaspice examples/test_simple_divider.sp
```

Two 1 kΩ resistors across 3.3 V: `V(n2) = 1.65 V`, and `I(VDD) =
-0.00165 A`. The current of a voltage source is positive into its `+`
terminal, so a source that delivers current shows a negative value
([NETLIST_CONVENTIONS](../docs/spec/NETLIST_CONVENTIONS.md), rule 3).

## Parameters, a function and a subcircuit

![V1 gives 2 V. R1 of 1 kΩ and R2 of 2 kΩ divide it, so out is 1.33333 V. The instance X1 of the subcircuit DIV divides the same 2 V with 3 kΩ and 1 kΩ, so xout is 0.5 V.](../docs/figures/params-subckt.svg)

```sh
build/kirimaspice examples/params_subckt.sp
```

`VH = HALF(VIN) = 2 V` drives a 1 kΩ / 2 kΩ divider, so `V(out) =
1.33333 V`. `X1` is the subcircuit `DIV` with `RTOP=3k`, a 3 kΩ / 1 kΩ
divider, so `V(xout) = 0.5 V`. `V1` delivers 2/3 mA + 1/2 mA, so `I(V1) =
-0.00116667 A`. A parameter given on the `X` line replaces the default of
the `.SUBCKT` line.

## Diode I–V curve

```sh
build/kirimaspice examples/diode_iv.sp --raw-out diode_iv.raw
```

![Current of the diode from 0.05 to 0.8 V on a logarithmic scale. The points of the program lie on the analytic curve, which rises by a decade every 59.6 mV. Below 0.1 V the GMIN shunt carries about as much as the junction.](../docs/figures/diode-iv.svg)

The program prints only a summary of a sweep; the values are in the raw
file. With `IS=1e-14` and `N=1` at 27 °C the current follows
I = IS·(exp(V/V<sub>T</sub>) − 1) + GMIN·V, V<sub>T</sub> = kT/q = 25.865 mV,
with SPICE's GMIN of 10⁻¹² S in parallel with the junction, and
`i(v1)` is −I. The program agrees with this to better than one part in a
million at every point of the sweep, for example −1.18719×10⁻⁴ A at 0.6 V
and −0.270827 A at 0.8 V. ngspice-47 gives −1.18720×10⁻⁴ A and −0.270830 A,
up to 1.1×10⁻⁵ apart relative to the value from 0.1 V up; whether that comes from its values of k and q is not
confirmed. At 0.05 V, where the current is about 10⁻¹³ A, ngspice-47's sweep
gives −6.93×10⁻¹⁴ A with its default options and −1.09110×10⁻¹³ A, as the
program does, with `.OPTIONS ABSTOL=1e-20` (run on 2026-12-06). Above about 0.73 V
the Newton iteration limits how far the junction voltage moves per step,
as SPICE does; the converged result is still that of the equation.

## RC step response

```sh
build/kirimaspice examples/rc_step.sp --raw-out rc_step.raw
```

![The voltage across the capacitor rises from 0 V toward 1 V. The points of the program lie on the curve 1 − exp(−t/RC) and pass 0.632105 V at 1 ms.](../docs/figures/rc-step-response.svg)

1 kΩ and 1 µF (RC = 1 ms) driven by a 0-to-1 V step. For an ideal instantaneous step,
the value at 1 ms is 1 − e⁻¹ ≈ 0.632121 V. The example has a 1 ns rise
time and gives 0.632105 V with the default trapezoidal rule and `tstep` = 10 µs.

## RC discharge and the integration methods

```sh
build/kirimaspice examples/rc_discharge.sp --raw-out rc_discharge.raw
```

The capacitor starts at 1 V from `.IC V(out)=1`; `UIC` on the `.TRAN` line
makes the transient start from `.IC` instead of from an operating point.
Without `UIC`, the operating point that starts the transient holds V(out)
at 1 V and the transient releases it, as in SPICE, so the result is the
same (CTest checks both).

Change only `METHOD` on the `.OPTIONS` line. The example specifies `trap`.
These measurements with v0.0.3 use a fixed 10 µs step. The errors against
the exact $e^{-1}$ V at 1 ms were calculated before rounding for display.

| `METHOD` | Formula | Nominal order | V(out) at 1 ms [V] | Absolute error [V] |
| --- | --- | ---: | ---: | ---: |
| `euler` | BE | 1 | 0.36971121 | 1.83177e-3 |
| `trap` | TRAP | 2 | 0.36789468 | 1.52375e-5 |
| `gear` | BDF2 | 2 | 0.36791326 | 3.38212e-5 |
| `gear3` | BDF3 | 3 | 0.36790544 | 2.60034e-5 |
| `ndf2` | NDF2 | 2 | 0.36790015 | 2.07137e-5 |
| `tr_bdf2` | TR-BDF2 | 2 | 0.36789624 | 1.67985e-5 |

The tolerances in the overview apply to the cases CTest checks for this example.
Compare all six methods in the [step-halving study](../docs/TRANSIENT_ANALYSIS.md#reproducible-discharge-study).

## RC low-pass filter

```sh
build/kirimaspice examples/rc_lowpass_ac.sp -o rc_lowpass
```

Open `rc_lowpass_ac.csv`. With a unit input (`AC 1`), compare `v(out)_mag_dB`
with the gain in the upper plot and `v(out)_phase_deg` with the phase in the
lower plot. The AC solver adds no conductance from the nodes to ground, so
the CSV agrees with the ideal RC filter to rounding.

![RC low-pass gain and phase from 10 Hz to 100 kHz. Both decrease with frequency. At the cutoff near 159 Hz the gain is −3.01 dB and the phase is −45°.](../docs/figures/rc-lowpass-bode.svg)

The solid curves show the analytic response of the ideal RC filter. The circles
show every fifth point in the AC CSV, starting at 10 Hz.

| Frequency | Gain | Phase | Where to find it |
| --- | ---: | ---: | --- |
| Cutoff ≈ 159.15 Hz | −3.010 dB | −45° | The vertical dashed line. This frequency, $1/(2\pi RC)$, lies between sweep points. |
| 1 kHz | −16.072 dB | −80.96° | The CSV row with `frequency` equal to 1000 Hz. CTest checks both gain and phase. |

## RLC step response

```sh
build/kirimaspice examples/rlc_step.sp --raw-out rlc_step.raw
```

![Left: v(out) overshoots to 1.5266 V at 101.5 µs and rings down to 1 V between two exponential envelopes. Right: the two poles at −6325 ± j30984 per second.](../docs/figures/rlc-step.svg)

A resistor, an inductor and a capacitor in series ring when the resistor is
small. Two numbers describe it: ω<sub>0</sub> = 1/√(LC) = 31623 /s, the speed, and
ζ = (R/2)√(C/L) = 0.2, the damping.

| Quantity | Formula | Analytic | Program |
| --- | --- | ---: | ---: |
| Peak | 1 + exp(−πζ/√(1 − ζ²)) | 1.526621 V | 1.526567 V |
| Time of the peak | π/(ω<sub>0</sub>√(1 − ζ²)) | 101.39 µs | 101.5 µs, a point of the 0.5 µs grid |
| Poles | −ζω<sub>0</sub> ± jω<sub>0</sub>√(1 − ζ²) | −6324.56 ± j30983.87 /s | −6324.555 ± j30983.87 /s |

The two halves of the figure say the same. The real part of the poles is how
fast the envelope decays, and the imaginary part is the angular frequency of
the ringing.

## Three capacitors in one run

```sh
build/kirimaspice examples/rc_step_param.sp --raw-out rc_step_param.raw
```

![v(out) for 0.5, 1 and 2 µF. The curves pass 0.5 V at 0.3466, 0.6932 and 1.3863 ms.](../docs/figures/rc-step-param.svg)

`.STEP param CVAL list 0.5u 1u 2u` runs the netlist once for each value, and
`.MEASURE` gives one result per run. V(out) reaches half of the step at RC·ln 2:

| C | RC·ln 2 | `t50` |
| ---: | ---: | ---: |
| 0.5 µF | 0.346574 ms | 0.346601 ms |
| 1 µF | 0.693147 ms | 0.693161 ms |
| 2 µF | 1.386294 ms | 1.386300 ms |

The raw file holds one plot per value.

## Harmonics of a square wave

```sh
build/kirimaspice examples/square_fourier.sp
```

![Left: the square wave v(in) and the rounded v(out). Right: the amplitudes of harmonics 1, 3, 5, 7 and 9; the filter reduces the higher ones more.](../docs/figures/square-fourier.svg)

A square wave between 0 and 1 V is the sum of its mean and of odd harmonics of
amplitude 2/(πn). The RC filter has its cutoff at the fundamental, 1 kHz, and
multiplies harmonic n by 1/√(1 + n²). `.FOUR 1k v(in) v(out)` reads both from
the last period of the transient:

| Harmonic | V(in), 2/(πn) | V(in), program | V(out), analytic | V(out), program |
| ---: | ---: | ---: | ---: | ---: |
| 1 | 0.636620 | 0.636618 | 0.450158 | 0.450160 |
| 3 | 0.212207 | 0.212200 | 0.067106 | 0.067108 |
| 5 | 0.127324 | 0.127313 | 0.024970 | 0.024972 |
| 7 | 0.090946 | 0.090931 | 0.012862 | 0.012864 |
| 9 | 0.070736 | 0.070717 | 0.007811 | 0.007814 |

The total harmonic distortion falls from 42.88 % to 16.25 %. The program counts
harmonics 2 to 9; the whole square wave has 48.34 %.

## Thermal noise of a filter

```sh
build/kirimaspice examples/rc_noise.sp --raw-out noise.raw
```

The first plot in `noise.raw` gives the spectral densities by frequency. The second gives the noise integrated over the band.

![Noise density at the output for 1, 10 and 100 kΩ with 1 pF. A larger resistor starts higher and falls earlier; the totals are all about 64.3 µV.](../docs/figures/rc-noise.svg)

A resistor of 1 kΩ makes √(4kTR) = 4.0714 nV/√Hz at 27 °C, and the program
gives 4.07137. Added up over all frequencies, the noise on the capacitor is
√(kT/C) = 64.374 µV, and **R does not appear in it**: a larger R makes more
noise in a narrower band. The figure shows this for three resistors. The
program adds up the range of the sweep only, 1 kHz to 100 GHz.

## Distortion of an amplifier

```sh
build/kirimaspice examples/bjt_distortion.sp
```

![Left: the second and the third harmonic against gm times RE; both fall as RE grows, and the third vanishes at one half. Right: both over frequency; above 159 kHz the second falls to a half and the third to a third.](../docs/figures/bjt-distortion.svg)

A sine of 1 mV at the base of a bipolar transistor makes harmonics, because its
current is an exponential of the voltage. The netlist has two stages with 1 mA
each, the second with a resistor RE = 25.865 Ω in the emitter, so that
gm·RE = 1. For the amplitude A and VT = 25.865 mV:

| At 1 kHz | Formula | Without RE | gm·RE = 1 |
| --- | --- | ---: | ---: |
| HD2 | A/(4·VT) / (1 + gm·RE)² | 0.9665 % | 0.2416 % |
| HD3 | A²/(24·VT²) × \|1 − 2·gm·RE\| / (1 + gm·RE)⁴ | 0.006227 % | 0.0003892 % |

**The resistor costs half of the gain and takes away three quarters of the second
harmonic.** The loads of 1 kΩ and 1 nF damp the harmonics more than the signal, so
that both ratios fall above 159 kHz. HD2 grows with the amplitude and HD3 with its
square, as long as the signal is small: at 10 mV this stage has terms of higher
orders too, and `.FOUR` after a transient counts them.

## Reflections on a line

```sh
build/kirimaspice examples/tline_reflection.sp --raw-out tline.raw
```

![The circuit, a 25 Ω source, a 50 Ω line of 10 ns and a 150 Ω load; the wave that travels between the ends with its amplitude at each pass; and the voltages at both ends, which step toward 0.857 V.](../docs/figures/tline-reflection.svg)

The source sends 50/(25 + 50) = 2/3 V into the line. At each end a part of the
wave comes back: (R − Z0)/(R + Z0), which is 1/2 at the load and −1/3 at the
source. The voltage at an end changes when a wave arrives and stays until the
next one, 20 ns later:

| Wave arrivals at the end | V(near) | V(far) |
| --- | ---: | ---: |
| Before the first | 0 V | 0 V until 10 ns |
| First | 0.666667 V from 0 ns | 1 V from 10 ns |
| Second | 0.888889 V from 20 ns | 0.833333 V from 30 ns |
| Third | 0.851852 V from 40 ns | 0.861111 V from 50 ns |
| Fourth | 0.858025 V from 60 ns | 0.856481 V from 70 ns |
| In the end | 0.857143 V | 0.857143 V, that is 150/175 |

A load of 50 Ω ends the reflections. Digital lines are matched for this reason.

## One amplifier, five analyses

```sh
build/kirimaspice examples/mos_amplifier.sp -o mos_amplifier --raw-out mos_amplifier.raw
```

![Four panels: the circuit with its bias point, the transfer curve with a slope of −3.13 at 1 V, the sine at gate and drain, and the gain over frequency, which falls from 3.128 at 16.3 MHz.](../docs/figures/four-analyses.svg)

Each analysis asks the same circuit another question:

| Analysis | Question | Answer | By hand |
| --- | --- | --- | --- |
| `.OP` | Where does it rest? | V(d) = 1.32029 V, 47.97 µA | V(d) = 1.8 − R<sub>D</sub>·I<sub>D</sub> with the square law |
| `.TF` | How much does it amplify? | −3.12767, output resistance 9.78 kΩ | −g<sub>m</sub>(R<sub>D</sub> ∥ r<sub>o</sub>) |
| `.DC` | Over which range? | The slope at 1 V is that gain; below 0.7 V the transistor is off | the threshold `VTO` |
| `.TRAN` | What does a signal look like? | 10 mV at the gate give −31.7 to +30.7 mV at the drain | ±31.2 mV, if the curve were straight |
| `.AC` | Up to which frequency? | −3 dB at 16.27 MHz | 1/(2π·9.78 kΩ·1 pF) |

The two half waves of the sine differ because the square law is curved. AC
analysis does not show this: it takes the slope at the bias point.

## CMOS inverter

```sh
build/kirimaspice examples/cmos_inverter.sp --raw-out cmos_inverter.raw
```

![Left: the transfer curve of the inverter crosses v(out) = v(in) at 0.9 V. Right: the input pulse and the inverted output, which switches with a delay of 127 ps.](../docs/figures/cmos-inverter.svg)

The PMOS has 2.5 times the width because its `KP` is 2.5 times smaller. Both
transistors are then equally strong, and three results follow from this symmetry:

| Measurement | Result | Why |
| --- | ---: | --- |
| `vm`, where V(out) = V(in) | 0.9 V | Half of the supply |
| `tphl` and `tplh`, the delays of the two edges | 127.19 ps each | The same current charges and discharges `CL` |
| Largest supply current of the sweep | 16.72 µA at 0.9 V | Both conduct; outside the two thresholds one is off |

`.MEASURE ... TRIG ... TARG` takes the time between two crossings
([User Manual](../docs/USER_MANUAL.md#choose-the-analyses)).

## S-parameters of a filter

```sh
build/kirimaspice examples/lowpass_sparam.sp -o lowpass
```

The two `.port` lines put a source behind 50 Ω at each end of a third-order
Butterworth low-pass filter, and `.sp` writes `lowpass.s2p`, a Touchstone file with
S11, S21, S12 and S22 at each frequency:

| Frequency | \|S21\| = 1/√(1 + (f / 1 GHz)⁶) | \|S11\| | What it says |
| --- | ---: | ---: | --- |
| 100 MHz | 1.0000 (0.0 dB) | 0.0010 | Almost all power passes |
| 1 GHz | 0.7071 (−3.0 dB) | 0.7071 | Half of it passes, half comes back |
| 2 GHz | 0.1240 (−18.1 dB) | 0.9923 | 1.5 % of it passes |

A filter without resistors loses no power, so |S11|² + |S21|² = 1 at every
frequency, and as it has no direction, S12 = S21. CTest checks both.

## Tolerances of the parts

```sh
build/kirimaspice examples/rc_monte_carlo.sp -o tolerance
```

R1 and C1 have standard deviations of 2 % and 5 %, written with `gauss`.
`.mc 2000 ac seed=1` repeats the AC analysis with 2000 pairs of values and
prints the statistics of the measure `fc`:

![Histogram of the cutoff frequency in 2000 runs, which follows the normal curve of the linear estimate around 1591.55 Hz.](../docs/figures/monte-carlo.svg)

| Quantity | Result | Estimate |
| --- | ---: | --- |
| Nominal cutoff | 1591.55 Hz | 1/(2πRC) |
| Mean | 1594.4 Hz | 1591.55 × (1 + 0.02² + 0.05²) = 1596.2 Hz, ± 1.9 Hz with 2000 runs |
| Standard deviation | 86.1 Hz | 1591.55 × √(0.02² + 0.05²) = 85.7 Hz, ± 1.4 Hz |

The capacitor dominates: without the variation of R, 79.6 Hz would remain. The
file `tolerance_mc.csv` holds the cutoff of each run.

## Limits and the right value

```sh
build/kirimaspice examples/divider_worst_case.sp
```

A divider makes 3.3 V from 5 V with resistors of 5 %. `.wcase` tries each resistor at its
lower limit, its nominal value and its upper limit, nine cases in all:

| Case | R1 | R2 | V(out) = 5 V × R2/(R1 + R2) |
| --- | ---: | ---: | ---: |
| Nominal | 5.1 kΩ | 10 kΩ | 3.31126 V |
| Worst, the maximum | 4.845 kΩ | 10.5 kΩ | 3.42131 V |
| Best, the minimum | 5.355 kΩ | 9.5 kΩ | 3.19758 V |

`.optimize` then searches for the R1 that gives 3.3 V exactly. It finds 5151.52 Ω after
nine evaluations, and R2 × (5/3.3 − 1) is the same value.

## A voltage that does not depend on the temperature

![Left: from −40 to 125 °C the junction voltage falls from 0.80 to 0.53 V, and 9.2 times the difference of two junction voltages rises from 0.38 to 0.66 V. Right: their sum stays within 2.95 mV and is largest, 1.191 V, near 40 °C.](../docs/figures/bandgap.svg)

```sh
build/kirimaspice examples/bandgap_reference.sp
```

`.dc TEMP -40 125 5` sweeps the temperature of the circuit. This is the principle
of a bandgap reference:

- `Q1` carries 50 µA. Its junction voltage V(p) falls by about 1.65 mV per degree.
- `Q2` carries the same current, but `M=8` makes it eight transistors in parallel, so
  that each has an eighth. The difference of the two junction voltages is
  (kT/q) ln 8, which rises by 0.179 mV per degree.
- `E1` adds 9.2 times the difference to V(p). The slopes cancel, and `vmax` and
  `vmin` are 1.19113 V and 1.18818 V. The rest is the curvature of V(p).

## Where the power of a converter goes

```sh
build/kirimaspice examples/buck_converter.sp
```

![Left: the switched node is near 12 V for 4.2 of 10 µs and a little below 0 V for the rest; the current of the inductor flows through the transistor in the first part and through the diode in the second. Right: the losses, 0.399 W in the diode, 0.177 W in the wire of the inductor and 0.064 W in the transistor.](../docs/figures/buck-converter.svg)

A buck converter lowers a voltage without a resistor that burns the difference. `M1`
connects the inductor to 12 V for 4.167 µs of each 10 µs, and for the rest the diode
`D1` carries its current. The mean voltage of an inductor is 0 in the steady state,
and from this follows nearly everything:

| Measurement | By hand | Program |
| --- | --- | ---: |
| `vout` | 0.4167 × (12 V − 0.06 V) − 0.5833 × 0.366 V − 0.094 V = 4.668 V, less by the 10 ns that `M1` conducts longer | 4.680 V |
| `ripple` of `i(L1)` | (12 V − 0.06 V − 4.68 V − 0.094 V) × 4.167 µs / 47 µH = 0.635 A | 0.637 A |
| `prl`, the loss in `RL` | 50 mΩ × ((1.872 A)² + (0.637 A)²/12) = 0.1769 W | 0.1770 W |
| `pd1`, the loss in `D1` | 0.366 V × 1.872 A × 0.5833 = 0.400 W | 0.399 W |
| `pm1`, the loss in `M1` and `RG` | 0.047 W while it conducts; the rest is lost at the edges | 0.064 W |
| `warmer`, the temperature rise of `D1` | 60 K/W × 0.399 W = 23.96 K | 23.96 K |
| `eff` | 8.763 W / 9.404 W | 93.2 % |

- **The powers are measured, not estimated:** `.measure tran pd1 avg par('v(0,sw)*i(D1)')`
  is the mean of voltage times current. Load and losses together are the power of the
  two sources within 0.3 mW, a good check of any such run.
- `D1 0 sw tj DS THERMAL` has a third node, whose voltage is the temperature rise in
  kelvin. `CTH0` is far smaller than that of a real part, so that the diode is
  warm after 1 ms.
- `.options adaptive_step=1` takes short steps at the edges only. With fixed steps of
  2 ns the run takes about ten times as long, and all values but `pgate` agree
  within 0.2 %.
- ngspice-47 gives the same values within 0.01 %, but for `pm1` (0.0647 W) and `pgate`
  (run 2026-12-25 with 0 V sources in the place of the currents of the elements).

## The width of a transistor from gm/ID

```sh
build/kirimaspice examples/gm_over_id.sp
```

![Left: gm/ID of a transistor against its gate voltage; it is 34.5 per volt at 0.2 V, below the limit of 38.7, passes 15 at 0.582 V and falls to 2.0 at 1.2 V. Right: the same values against the current per micrometre of width; at 15 per volt it is 8.49 microampere per micrometre.](../docs/figures/gm-over-id.svg)

How much transconductance does a transistor give for its current? `@m1[gm]` is the gm of
`M1` at each point of the sweep, and `par('@m1[gm]/id(M1)')` divides it by the current:

- In **weak inversion**, on the left, gm/ID is high and nearly constant. The slope of
  ln(ID) cannot exceed q/kT = 38.7 per volt.
- In **strong inversion**, on the right, it falls below 2/(VGS − VTH): much current for
  little gm, but a small and fast transistor.

gm and ID both grow with the width, so gm/ID depends on the current per width, and the
sweep of one transistor is enough to size others. For gm = 1 mS at 15 per volt:

| Step | Measurement | Value |
| --- | --- | ---: |
| The current needed, 1 mS / 15 | `current` | 66.7 µA |
| The current of the 10 µm transistor where gm/ID is 15 | `idrain` | 84.9 µA |
| The width, 10 µm × 66.7 / 84.9 | `width` | 7.85 µm |
| Its gate voltage | `vgs` | 0.582 V |
| Its gain gm/gds | `gain` | 81.2 |

With `W=7.85u` the run finds `current` and `idrain` equal within 0.05 %. The rest is the
threshold voltage, which BSIM4 raises by 3 mV for the narrower transistor.

## What to change next

Each line changes one thing in an example and has a result you can work out
first. The values were run with v0.0.3 on 2026-12-26.

| Start from | Change | Expect |
| --- | --- | --- |
| `test_simple_divider.sp` | `R2 n2 0 2k` | V(n2) = 3.3 × 2/3 = 2.2 V |
| `params_subckt.sp` | `X1 in xout DIV` without `RTOP=3k` | The default of 1 kΩ: V(xout) = 1 V |
| `diode_iv.sp` | Add `.TEMP 27 100` | Two sweeps; with a fixed `IS` at 27 °C, the hot diode carries more at the same voltage |
| `rc_step.sp` | Add `.MEASURE TRAN t50 WHEN v(out)=0.5` | RC·ln 2 = 0.693147 ms; the program gives 0.693202 ms |
| `rc_step.sp` | `.tran 100u 5m` | The error at 1 ms grows about a hundredfold ([table](../docs/FAQ.md#how-small-must-tstep-be)) |
| `rc_lowpass_ac.sp` | Add `.MEASURE AC f3db WHEN vdb(out)=-3.0103` | 1/(2πRC) = 159.15 Hz, read between two points of the sweep |
| `rlc_step.sp` | `R1 in a 63.2455532` | ζ = 1: no overshoot, `vpeak` = 1 V |
| `square_fourier.sp` | `0.249999m` for the pulse width | A quarter of the period: the even harmonics appear, except 4 and 8; the second is 1/π = 0.31831 V |
| `rc_noise.sp` | `C1 out 0 2p` | √(kT/C) = 45.52 µV; up to 100 GHz the program gives 45.50 µV |
| `tline_reflection.sp` | `RL far 0 50` | No reflection: both ends go to 2/3 V and stay |
| `mos_amplifier.sp` | `RD vdd d 5k` | V(d) = 1.55748 V and a gain of −1.59882 |
| `cmos_inverter.sp` | `W=2u` for `MP` | A weaker PMOS: `vm` = 0.811 V, and the rising edge takes 279 ps instead of 127 ps |
| `lowpass_sparam.sp` | `Z=100` at both ports | \|S21\| = 2/√5 = 0.8944 at 1 GHz: the filter no longer fits its ports |
| `rc_monte_carlo.sp` | `unif(100n, 0.05)` for C1 | A uniform distribution within 5 % is narrower: 1591.55 × √(0.02² + 0.05²/3) = 55.9 Hz; the program gives 55.8 Hz |
| `divider_worst_case.sp` | `VAR=r1:1%,r2:1%` | A fifth of the tolerance gives about a fifth of the range: 3.28882 V to 3.33355 V |
| `bandgap_reference.sp` | `M=16` and a gain of 6.9 | The same V(ref): 6.9 × ln 16 = 9.2 × ln 8 |
| `bjt_distortion.sp` | `RE e2 x 12.9325` | gm·RE = 1/2: the third harmonic of v(c2) all but vanishes |
| `gm_over_id.sp` | `ratio=25` | 1 mS / 25 = 40 µA are enough, but the transistor becomes four times as wide, 31.6 µm |
| `buck_converter.sp` | `L1 sw lr 94u` | Half of the ripple, 0.318 A; the output voltage and the losses hardly change |

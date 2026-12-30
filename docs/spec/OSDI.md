# Experimental OSDI interface

[日本語](OSDI.ja.md) · The English version takes precedence.

## Trusted libraries

Only an explicit request by the host may open a trusted native library at
an absolute path. Code can run at open time. A netlist cannot grant trust
or cause a search, download, compilation or load. Support is off by default.

Target OpenVAF-Reloaded v24.0.3mob, ABI 0.5. Check both version exports
before other symbols. Use the exported descriptor size to locate successive
records, reading only the compatible prefix. Reject invalid sizes, missing
exports, empty tables and duplicate model names. Keep each library's models
local to its owner. Match identifiers ignoring ASCII case. List terminals in
declaration order and distinguish instance and model parameters, including
aliases. The separate 0.3 probe only checks scalar exports and table presence.

## Standalone evaluation

Use the [public draft](https://openvaf.github.io/osdi/osdi_v0p3.pdf),
sections 2–6, with the [0.5 migration notes](https://github.com/OpenVAF/OpenVAF-Reloaded).
Give each device separate model and instance storage. Accept finite real
scalar overrides in the declared scope and a positive temperature in kelvin.
Reject invalid setup. Initially use stateless electrical devices with all
terminals connected. Report unsupported features explicitly.

Evaluate current and charge leaving each local node and both Jacobians
at the supplied potentials. Keep charge in coulombs and its derivative
in farads. Limit indications prevent convergence. A fatal indication aborts
evaluation. Stop and finish requests apply only at convergence.

Compare original two-terminal models with their equations. Use Ohm's law,
`Q = C V` and `I = Is (exp(V / (k T / q)) - 1)` with the SI constants
for Boltzmann's constant and elementary charge. Include reverse bias and
forward bias, temperature changes, analytic slopes, opposite terminal signs
and alternating calls to independent instances. For each scalar require
absolute error at most `a + 1e-9 |reference|`, with `a` equal to 1e-15 A,
1e-15 S, 1e-20 C or 1e-20 F according to the quantity.

## Operating point and DC sweep

Enable the `N` element only when the host has explicitly opened one
trusted library, through the parser API or `--osdi <absolute-path>`.
Use `Nname node... module [parameter=value ...]` with all terminals in
declaration order. The module name selects a descriptor in the opened
library. Resolve each override in its declared scope. Each element owns
its own model defaults. Use SPICE values and braced expressions.
Reject unknown names, repeated parameters, invalid terminal counts and
unsupported analyses. Opening a library cannot be requested in the deck.

Begin with batch `.OP` and independent source `.DC`. Use the circuit
temperature for setup. Map uncollapsed internal electrical nodes to
separate unknowns. Merge collapsed nodes with each other, a terminal or
ground. Reject a short between distinct external nodes or a topology
change after allocation. Form the Newton matrix from the current
derivatives and the right-hand side from their product with the present
voltages minus the current leaving each node. A ground row is omitted.

For a 3.3 V source and two 1 kΩ resistors, check 1.65 V at the midpoint
and −1.65 mA through the source from its positive terminal. Include a
series resistance of 0 Ω and a nonzero value with the same total.
Sweep a voltage source across a diode from −0.2 V to 0.6 V and compare
its signed current with the negative of the diode equation above.
For these circuit checks use absolute error at most
`a + 1e-6 |reference|`, with `a` of 1e-8 V or 1e-11 A.

## Small-signal AC

For `.AC`, evaluate the same current and charge derivatives at the DC
operating point with the AC analysis flag. Stamp `G + j 2π f C` using
the DC node mapping. Here G and C are the Jacobians of current and charge.
Include neither a DC offset nor a second copy of the charge term.

For 1 kΩ in series and 1 µF to ground, compare the complex voltage gain
with `1 / (1 + j 2π f R C)` below, at and above the cutoff. At cutoff
expect 0.5 − 0.5j. For a diode biased through a 1 kΩ resistor, compare
gain at 1 Hz with the DC slope using a centered 10 µV perturbation.
For the RC check require absolute error at most 1e-6 in each component.
For the diode use 1e-5 for the real component and 1e-8 for the imaginary
component, whose reference is zero.

## Transient analysis of charge models

Start `.TRAN` from the DC operating point. Use the transient flag and
current simulation time during a trial. Support stateless models whose
dynamics are expressed as charge. Initially reject UIC, explicit internal
state slots and model-defined step bounds. Use the solver's existing
breakpoints, startup rules, multistep coefficients and error control.

For each local equation integrate charge as `dQ/dt = a Q + h`, where
`h` depends on accepted history. At a Newton iterate `v`, assemble
`J = G + a C` and `J v - I - a Q - h`. Keep the previous Newton
iterate separate from the latest accepted charge. Use the same stage
for both terms. A TR-BDF2 intermediate point supplies its second stage
only. Discard trial history on a rejected step.

Compare both polarities of 1 µF to ground with the built-in capacitor
in a 1 kΩ low-pass filter. For fixed steps at 10 and 5 µs compare
backward Euler, trapezoidal, BDF2, BDF3, NDF2 and TR-BDF2 on a 1 V
step with a 1 ns rise. Check that halving the step reduces peak voltage
error against the exponential response after the edge. Exercise adaptive
stepping, breakpoints and rejected trials. At common times require
`|error| <= a + 1e-6 |reference|` with `a` of 1e-7 V, 1e-10 A or
1e-13 C. Allow 1e-12 s for matching fixed timestamps.

## Comparisons with an external compact model

Test a locally compiled BSIM-CMG 112.1.0 n-channel device with the
same library and settings in ngspice. Use L = 30 nm, NFIN = 2, ground
source, substrate and thermal terminals, and keep all other model and
device defaults. Do not ship a model, a parameter card or reference output.

Sweep gate bias from 0 to 0.8 V at drain biases 0.05 V and 0.5 V at
26.85 °C and 100 °C. Compare drain and gate currents at each voltage.
Use a common-source stage with a 1 kΩ drain load to 0.8 V, 1 pF to ground
and 0.5 V gate bias to compare complex AC gain from 1 kHz to 1 GHz and a
transient response to a 100 MHz sinusoid of amplitude 0.15 V at 26.85 °C.
Use the same bias and temperature for corresponding runs.

For DC allow 1e-11 A plus 1e-6 times the reference magnitude. For complex
gain use 1e-8 plus 1e-6 times its magnitude. For transients interpolate
the reference at the simulator's output times. Allow 1e-5 V or 1e-8 A
plus 1e-4 times the reference magnitude for drain voltage and supply
current. Record step sizes, peak differences and any failing sample.
Check the analyses independently. This comparison tests integration
with the host, not a fit to measured devices.

## Noise analysis

For `.NOISE` use the small-signal matrix at the operating point. Request
noise arguments at that bias before loading densities. Treat electrical
sources as independent current power spectral densities in A²/Hz.
Map each pair of terminals through the same collapse and ground map as
for DC. An absent second terminal denotes ground. Preserve separate
contributions when source names are absent or repeated. Reject missing
callbacks for declared sources, invalid node indices, negative or
nonfinite densities and nonpositive frequencies.

For a 1 kΩ series resistor with 1 nF from output to ground, check
1 Hz through 1 MHz at 26.85 °C and 100 °C. The current power density
is `4 k T / R + K / f` for the test model. Check both K = 0 and
K = 1e-20 A². The input-referred voltage amplitude density is R times
the square root of the current power density. Multiply that result by
`|1 / (1 + j 2π f R C)|` for the output. Use absolute tolerance 1e-16
V/√Hz plus 1e-6 times the reference magnitude. Compare the compact
model separately with ngspice at the same bias and frequency points.
Use 1e-16 V/√Hz plus 1e-4 times the reference magnitude for that comparison.

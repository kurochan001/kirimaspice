# Driven periodic steady state

[日本語](PSS.ja.md) · The English version takes precedence.

## Initial library interface

Given a finite period `T > 0` and integration step `0 < h < T`, find a
solution that repeats every `T` starting at source phase zero. Use fixed
backward Euler with the transient solver's source breakpoints and retries.
The period and step are in seconds. The library requires an expanded
circuit reserved for the analysis, at one temperature.

At least one independent voltage or current source must have an unbounded
zero-delay pulse train or an undamped, unbounded zero-delay sine. Each
waveform must complete a positive integer number of cycles in `T`.
Constant independent sources are allowed. Begin with resistors, capacitors,
uncoupled inductors, diodes, the VDMOS power model and their thermal paths.
Refuse other devices and waveforms, and nodes that only capacitors
connect ([FLOATING_NODES](FLOATING_NODES.md), rule 4). Autonomous oscillations are out of scope.

## Netlist and command line

Use one top-level `.PSS <period> <step> [MAXITER=n]` as the only analysis.
Times accept SPICE scale factors and braced expressions. The optional
unsigned decimal integer (0 through 4294967295) limits shooting corrections.
Zero still tests the initial guess and verifies it if it passes. Use one
temperature. Reject sweeps, `.CONTROL`, measurements, `.FOUR`, `.PRINT`,
WAV and live control. The fixed method and step above apply even if the
transient options request a different method or adaptive stepping.

On success report the verified point count, corrections, periods evaluated,
accepted steps, transient Newton iterations, residual ratio and elapsed time.
Both raw formats use the plot name `Periodic Steady-State Analysis` and the
time scale from zero through the period. Select signals with `.SAVE` as for
transients, including currents of uncoupled inductors as `i(Lname)`.
Return exit code 2 for invalid input or unsupported circuits, 1 for a
failed integration or exhausted corrections. Neither failure writes a plot.

## One-period map

Take the end of one ordinary transient period as the first guess.
For subsequent periods, the initial vector `x` contains node voltages
(including internal and thermal nodes), branch currents and individual
inductor currents. Recreate the charge histories from those node voltages.
Backward Euler requires only one accepted endpoint. Start each trial at
time zero with the same source phase. Do not carry Newton trial history
or a rejected period into the next evaluation.

Let `F(x)` be the vector after one period. Correct the shooting residual
`r = F(x) − x` by solving `(I − dF/dx) Δx = r` with finite differences.
Reduce the correction if necessary. A direct update to `F(x)` is also
permitted. Count shooting corrections separately from transient Newton
iterations, accepted steps, and period evaluations.

For every component require
`abs(F(x) − x) ≤ a + rtol max(abs(x), abs(F(x)))`.
Defaults are `rtol = 1e-6`, `a = 1e-7 V` for voltages and `a = 1e-9 A`
for currents. All tolerances must be finite, absolute tolerances positive
and the relative tolerance nonnegative. The default correction limit is 12.
Confirm convergence with another full period starting from the computed
endpoint. Return only this verified period. Report invalid input, unsupported
circuits, transient failure and exhausted corrections separately. A failure
has no periodic waveform.

## Reference checks

For an RC driven from zero to `V` for half a period and back to zero,
let `b = exp(−T/(2RC))`. The minimum is `V b/(1+b)` and the maximum
`V/(1+b)`. With `N` identical backward Euler steps per half period,
replace `b` by `(1+h/(RC))^(-N)`. An RL circuit driven by the same source
has the same current formulas with amplitude `V/R` and time constant `L/R`.
Check both endpoints and the half period. Compare the buck converter
separately with a long transient at the same drive phase.

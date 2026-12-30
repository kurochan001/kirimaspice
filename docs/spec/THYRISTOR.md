# SCR and TRIAC operating regions

[日本語](THYRISTOR.ja.md) · The English version takes precedence.

This is a static, piecewise-linear model. It describes an operating point,
including one on a negative differential resistance segment. It does not
predict the stability of that point, switching time or stored charge.

## Terminal equations

Let `v` be the voltage at the first main terminal relative to the second.
The direction `s` is +1 for an SCR and +1 or −1 for a TRIAC. Write `u = s v`
and `j = s i`, where `i` enters the first terminal. Let `B` be `VBF` or `VBO`
and `H = VTM + RON IH`. The gate models are unchanged. Positive gate
current at least `IGT` fires an SCR. Either sign suffices for a TRIAC.

| Region | Equation | Selection |
| --- | --- | --- |
| Blocking | `j = 0` | Start here unless the last accepted point held the latch. |
| On | `j = (u − VTM) / RON` | Try after breakover at `u ≥ B` or gate drive with `u > VTM`. Hold the latch at `u ≥ H`. A sustained gate can supply drive below `H` while `u > VTM`, without latching. |
| Transition | `j = IH (B − u) / (B − H)` | Only for `B > H` when blocking reaches breakover and the on solution falls below the holding point without gate drive. Require `H < u ≤ B`. This region does not latch. |

The transition is the line through `(B, 0)` and `(H, IH)`. For a 5 V source
and series resistance `R`, its intersection with the load line gives
`j = (5 − B) / (R − (B − H) / IH)`. With `B = 3 V`, `VTM = 1.5 V`,
`RON = 0.1 Ω` and `IH = 10 mA`, 340 Ω gives 10.2911 mA on the on branch,
349.9 Ω gives 10 mA and 360 Ω gives 9.51928 mA on the transition.
AC uses the slope of the selected region. The thermal noise of `RON`
applies only on the on branch.

## Latch history

Hold the region fixed through a Newton solve. Reconsider it at a converged
candidate, solving again if the region changes. A held device that drops
below `IH` without gate drive tries blocking first. Check both directions
after a TRIAC turns off. A failed solve cannot establish a latch.

DC accepts a stable region at the operating point. A transient commits
the trial state when it accepts the point. Rejection restores the previous
state, including the direction, before retrying. Intermediate integration
stages are provisional until the whole step succeeds.

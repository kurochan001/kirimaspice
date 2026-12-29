# Is KLU enough for kirimaspice?

[日本語](klu-and-sparse.ja.md) · [Documentation guide](../README.md) · [Development plan](status-plan.md)

**Recommendation · 2026-12-29** Keep KLU as the only sparse linear solver for now.
Give numerical stability and the [current development priorities](status-plan.md) precedence over adding Sparse 1.3.
Adding Sparse 1.3 would require building, validating and maintaining both solvers.

## How kirimaspice runs `.NOISE` with KLU

[SuiteSparse KLU](https://people.engr.tamu.edu/davis/suitesparse.html) is designed for sparse systems such as circuit equations.
In kirimaspice, [the linear solver](../SOLVER_ALGORITHMS.md#solve-the-linear-system) reuses the analysis of the matrix structure
across Newton iterations and time steps. If a solve with reused pivots fails its residual check, it selects new pivots.

The [ngspice 47 manual, `11.1.1](https://ngspice.sourceforge.io/docs/ngspice-47-manual.pdf#page=320)
lists Sparse 1.3 as the default and requires it for [noise analysis (`11.3.4)](https://ngspice.sourceforge.io/docs/ngspice-47-manual.pdf#page=331).
That restriction is specific to ngspice 47. In kirimaspice, [NoiseSolver](../../src/solvers/noise_solver.cpp)
forms the complex adjoint equations at each frequency, converts them to a real system and solves it with KLU.

## Check against a thermal noise calculation

We ran the [RC low-pass filter](../../examples/rc_noise.sp) at 27 °C with 1 kΩ and 1 pF.
The sweep covered 1 kHz to 100 GHz at 20 points per decade (161 frequencies).
The kirimaspice build used [`336ef99b`](https://github.com/kurochan001/kirimaspice/commit/336ef99b1a54739f3872b9e55fff3d9fce060d5f)
and KLU 2.3.3 on macOS arm64. The ngspice 47 log confirmed Sparse 1.3.

| Integrated RMS noise | Analytic value | kirimaspice with KLU | ngspice 47 with Sparse 1.3 |
|---|---:|---:|---:|
| Output (`onoise_total`) | 64.341298 µV | 64.323523 µV | 64.323512 µV |
| Input-referred (`inoise_total`) | 1.287481 mV | 1.287481 mV | 1.363576 mV |

For the analytic values, integrate the one-sided voltage noise power density over the sweep band and take the square root.
The density is `4kTR` at the input and `4kTR / (1 + (2πfRC)²)` at the output, with `T = 300.15 K`.

The two output totals differ by about 0.000017% relative to ngspice. Both are about 0.028% below the analytic value.
The input-referred spectra agree within 0.000018% at every frequency, but their integrals differ.
The kirimaspice input total matches the analytic value to the digits shown.
[Known issues](../../KNOWN_ISSUES.md#analyses) records another case with frequency-dependent gain.
This comparison covers two complete simulators on one circuit. It cannot isolate the effect of the linear solver or rank the two solvers by speed.

## When to reconsider Sparse 1.3

- **Accuracy or convergence.** First reproduce a large residual or a factorization failure on a well-posed system.
  A nonlinear circuit can lack an operating point even when each linear solve succeeds.
  See the [SCR and TRIAC case](status-plan.md#devices).
- **Performance.** Profile representative circuits. In the [BSIM4 ring measurements](../../KNOWN_ISSUES.md#analyses),
  factorization, solution and residual checks together took about one sixth of the run.
  The ngspice manual favors KLU for large MOS circuits and Sparse for behavioral models. The choice depends on the workload.
- **Comparison.** If linear solves limit performance or accuracy, use [`ISparseLinearSolver`](../../include/kirimaspice/solvers/isparse_solver.hpp)
  to compare candidates on identical matrices and right-hand sides. Check residuals, circuit waveforms, time and peak memory.
  For large circuits, include parallel solvers if measurements justify it.

## Reproduce the check

From the repository root after a [Release build](../../README.md#building), run the following with ngspice 47 installed.
The last plot in each ASCII raw file gives the two totals in volts. The selected 86 tests passed at the revision above.

```sh
out=$(mktemp -d)
build/kirimaspice examples/rc_noise.sp --raw-out "$out/klu.raw"
awk '/^\.noise/ {print ".options sparse"} {print}' examples/rc_noise.sp > "$out/sparse.sp"
SPICE_ASCIIRAWFILE=1 ngspice -n -b -r "$out/sparse.raw" "$out/sparse.sp"
tail -n 3 "$out/klu.raw" "$out/sparse.raw"
ctest --test-dir build --output-on-failure -R '([Nn][Oo][Ii][Ss][Ee]|[Kk][Ll][Uu]|SingularMatrixReport|Repivot|Refactoriz)'
```

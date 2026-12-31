# Driven periodic steady state

[日本語](PERIODIC_ANALYSIS.ja.md) · [Specification](spec/PSS.md) · [Source](../src/solvers/periodic_solver.cpp)

Use `PeriodicSolver` to find the waveform of a driven circuit after its initial
transient has died away. Run it from the command line or use the C++ interface in `kirimaspice_lib`.

## Save one period from the command line

Run the [RC example](../examples/periodic_rc.sp).

```sh
build/kirimaspice examples/periodic_rc.sp --raw-out rc.raw --raw-binary-out rc-bin.raw
```

```spice
.param period=100u step=1u
.save v(out)
.pss {period} {step}
```

In `.PSS <period> <step> [MAXITER=n]`, give the period first and both times
in seconds. The default allows 12 corrections. Set the limit to 0 to test
the initial guess without correcting it. Each file holds one plot named
`Periodic Steady-State Analysis`. At 0, 50 and 100 µs expect about 0.487509,
0.512491 and 0.487509 V at the output. For an inductor use `.SAVE i(L1)`.

Use one temperature and only the `.PSS` analysis. Sweeps, `.CONTROL`,
`.MEASURE`, `.FOUR`, `.PRINT`, WAV and live control are unsupported. Check
the exit code before reading the file. Invalid input or unsupported circuits
return 2. Integration failure or an exhausted correction limit returns 1.
Failure writes no waveform and an older file may still be present.

<a id="first-period"></a>

## A square wave and a capacitor

The source switches between 0 and 1 V every 50 µs. The time constant is 1 ms.
The initial guess comes from an ordinary transient. Shooting adjusts the initial
state until a full period reproduces it. The solver then checks one more period
from the computed endpoint and returns that period, with both endpoints.

![First and steady periods. The output goes from 0 to 46.37 mV on the first cycle. In steady state both endpoints are 487.51 mV.](figures/periodic-rc.svg)

Both plots use backward Euler with a 1 µs step (`7c84adfe`, macOS arm64, GCC 16.2.0).
The vertical axes span 60 mV each, with different origins.
The dashed horizontal line marks the final voltage. On the left the capacitor still holds extra charge
at the end of the first cycle. On the right it returns to its starting voltage within tolerance.
In `.PSS`, time zero marks the source phase of the verified period.

To reproduce the left plot, replace the `.pss` line in a copy of the [example](../examples/periodic_rc.sp)
with the following two lines and run that copy with a different raw output name.

```spice
.options method=euler
.tran {step} {period}
```

### Run the periodic analysis from C++

```cpp
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/periodic_solver.hpp"
#include <iostream>

int main() {
    using namespace kirimaspice;
    auto input = parser::NetlistParser().parse_string(R"(Periodic RC
V1 in 0 PULSE(0 1 0 0 0 50u 100u)
R1 in out 1k
C1 out 0 1u
.end
)");
    auto& circuit = *input.circuit;
    circuit.expand_all_subcircuits();
    const auto row = circuit.get_node_id("out") - 1;
    solvers::PeriodicSolver solver(circuit, input.config);
    auto run = solver.solve({.period = 100e-6, .step = 1e-6});
    if (run.status != solvers::PeriodicStatus::success) {
        std::cerr << run.diagnostic << '\n';
        return 1;
    }
    for (const auto& point : run.timepoints)
        std::cout << point.time << ' ' << point.node_voltages.at(row) << '\n';
}
```

The output is time and V(out). At 0, 50 and 100 µs the example gives 0.487509,
0.512491 and 0.487509 V. The [RC and RL tests](../tests/unit/test_periodic_solver.cpp)
compare with the exact recurrence of backward Euler. Halving the RC step reduces
the difference from the continuous solution.

## Interpreting the result

- Check `status` before reading any waveform. Invalid input, unsupported circuits,
  transient failures and exhausted corrections have different statuses and an
  empty waveform. `diagnostic` explains the failure.
- `residual_ratio` is the largest endpoint difference divided by the allowed
  difference for that component. Success requires at most 1 in the verification
  period as well. This measures repeatability. Check integration accuracy
  separately by shortening the step.
- `inductor_currents[k][j]` is the current in amperes at `timepoints[k]` for
  `inductor_names[j]`, from the first terminal to the second.
- `corrections` counts shooting updates. `period_evaluations`, `accepted_steps`,
  `transient_iterations` and `elapsed_seconds` include trial periods. Each Newton
  correction can take one additional period per state variable to estimate the
  Jacobian. This approach is intended for small circuits.

Reserve the expanded circuit for one call. The solver uses fixed backward Euler
even when the transient settings request adaptive stepping. The supported
sources are constant drives, repeating zero-delay pulses and undamped,
unbounded zero-delay sines. Include at least one periodic source. The
[specification](spec/PSS.md) lists the supported elements and tolerances.
The solver does not determine the period of a free-running oscillator.

## Buck converter check

For the [100 kHz buck converter](../examples/buck_converter.sp), use
`{.period = 10e-6, .step = 10e-9}`. The test integrates V(out) over time
and subtracts the minimum L1 current from its maximum. It compares the same
phase of the last of 200 adaptive transient periods with the verified period.
On macOS arm64 with Apple Clang 21 on 2026-12-30 the results were as follows.

| Quantity | Long transient | Shooting | Test tolerance relative to transient |
|---|---:|---:|---:|
| Mean V(out) | 4.680501 V | 4.679524 V | 0.1% |
| Peak-to-peak L1 current | 0.637166 A | 0.637241 A | 0.5% |

The run took 3 corrections, 81 period evaluations, 81,405 accepted steps and
93,178 transient iterations in about 0.30 s. Run the checks with
`ctest --test-dir build -R 'DrivenPeriodic|cli_pss' --output-on-failure`.

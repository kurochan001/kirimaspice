# Development plan for Verilog-A models through OSDI

[日本語](verilog-a-osdi-plan.ja.md) · [Project README](../../README.md) · [Documentation guide](../README.md)

**Development plan · 2026-12-30 · M0–M7 on macOS arm64 · Linux x86-64 verification**
The English version takes precedence if the two versions differ.
The optional module can use externally compiled models for operating points, DC sweeps, AC, transient and noise analysis.
Track progress separately from the [existing development plan](status-plan.md).

The first test replaces one resistor in the [voltage divider](../../examples/test_simple_divider.sp)
with a resistor written in Verilog-A and obtains the same 1.65 V.
Compile the model in advance with an external compiler.
kirimaspice loads the shared library at run time through the Open Source Device Interface (OSDI).
Users can try new models without rebuilding kirimaspice.

## 1. Module boundary

Give `modules/osdi/` its own CMake target, `kirimaspice_osdi`.
The dependency runs one way. The simulator's `OsdiDevice` calls the module.
Building a compiler, processing Verilog-AMS and changing how the simulators synchronize time
are outside the scope of this plan.

```mermaid
flowchart TD
    VA["Verilog-A source"] --> CC["External compiler"]
    CC --> LIB[".osdi for the target platform"]
    subgraph CORE["Extractable module · modules/osdi"]
        LOAD["Check version and register models"] --> EVAL["Evaluate each device"]
    end
    LIB --> LOAD
    subgraph HOST["kirimaspice"]
        NET["Netlist and circuit"] --> DEV["OsdiDevice"]
        DEV --> MNA["Assemble matrix and right-hand side"]
        BUILT["Built-in devices"] --> MNA
        MNA --> SOLVE["Newton iteration and KLU"]
        SOLVE --> STEP["Accept or reject step"]
        STEP --> DEV
    end
    DEV -->|"Terminal voltages, time, trial state"| EVAL
    EVAL -->|"Currents, charges, partial derivatives, status flags"| DEV
```

The arrows show data flow. The module uses its own types throughout, including for return values.

| Proposed location | Responsibilities | Independent checks |
| --- | --- | --- |
| `include/` and `src/` under `modules/osdi/` | Library lifetime, ABI for each version, descriptors, parameters, models and instances, evaluation and diagnostics | Check terminals, units, currents, charges and partial derivatives without solving a circuit |
| `modules/osdi/tests/` | Original minimal models, error cases and a small external program using only the public headers | Build and test without the simulator source or KLU |
| Simulator's `src/parser/`, `src/circuit/` and `src/devices/osdi_device.cpp` | Model selection, node allocation, integration with [Device](../../include/kirimaspice/devices/device.hpp), stamping and history | Mix models with built-in devices, use subcircuits, change the temperature and repeat analyses |
| Simulator's `src/solvers/` and `tests/` | Integration coefficients, convergence tests, error estimates, step acceptance and session rollback | Compare with analytic solutions, built-in devices and a recorded version of ngspice |

Use model and instance handles, terminal and parameter metadata, arrays indexed by device-local numbers,
evaluation settings and diagnostics in the public API.
Hide raw OSDI structures and function pointers into shared libraries inside the module.
The module must have no dependencies on simulator headers, `CircuitGraph`, `MNASystem`, KLU or the logger.
Keep the library loaded while any model or instance exists. Give each session its own trial state and evaluation workspace.
Serialize evaluations of the same library until it has been verified for concurrent use.

## 2. Milestones and acceptance criteria

**M0 verification.** On 2026-12-30, macOS arm64, Release, a copy of `modules/osdi/` alone
built and passed its test with Apple Clang 21. The standalone test also passed with GCC 16.
In separate builds of the simulator, all 2,557 tests passed with the default off (GCC 16)
and all 2,558 passed with the option on (Apple Clang 21).

```sh
cmake -S modules/osdi -B build/osdi -DCMAKE_BUILD_TYPE=Release
cmake --build build/osdi
ctest --test-dir build/osdi --output-on-failure
```

**M1 and M2 on macOS arm64.** On 2026-12-30 we compiled the
[three original models](../../modules/osdi/tests/devices.va) using the
[OpenVAF-Reloaded v24.0.3mob distribution](https://github.com/OpenVAF/OpenVAF-Reloaded/releases/tag/v24.0.3mob).
The executable reports `unknown` for its version. The library exported OSDI 0.5,
three descriptors and a 400-byte stride. [Catalog](../../modules/osdi/include/kirimaspice/osdi/catalog.hpp)
reads model names, terminals and parameters. The separate 0.3 probe checks scalar
exports and table presence only. A netlist cannot open either kind of library.

[Instance](../../modules/osdi/include/kirimaspice/osdi/instance.hpp) evaluates stateless
electrical devices at specified potentials. Each has its own model and instance
storage. Calls into the models are serialized. The standalone Release builds
(Apple Clang 21 and GCC 16) passed all three tests and the following manual
[equation check](../../modules/osdi/tests/equations.cpp), using the
[specified tolerances](../spec/OSDI.md). Checks covered 1 kΩ and 500 Ω × 3,
2.2 nF and a diode with 250 fA saturation current at 250, 300 and 373.15 K.
All four quantities passed for seven voltages from −1.5 V to 0.7 V.

Only run the next commands with a trusted compiler, input and output directory.
Opening a native file can execute code immediately. No compiler is required by CTest.

```sh
openvaf-r -o build/osdi/devices.osdi modules/osdi/tests/devices.va
build/osdi/tests/test_osdi_equations "$PWD/build/osdi/devices.osdi"
```

**Limits.** State variables, flow unknowns
and built-in limit callbacks are unsupported. With
AddressSanitizer on both host and test libraries on macOS, unloading and loading
different fixtures triggered duplicate-global reports. The instrumented host
passed with ordinary libraries. Instrumenting both also passed when keeping the
fixtures loaded throughout each test. Apple Clang 21.0.0 also reported a
bounds error in a separate loader with two arrays of different sizes
when a second image reused the first one's address. With Homebrew Clang
23.1.4, all three standalone tests passed ten consecutive runs with
`-fsanitize=address,undefined` on both host and test libraries.

<a id="run"></a>

### M3. Run a divider

Enable the experimental module in a separate [build](../../README.md#building).
Use the [specification](../spec/OSDI.md) and compile the trusted sources above
on the same platform. A library is native code. **Only pass a trusted absolute
path to `--osdi`.** The C++ equivalent is `NetlistParser::open_trusted_osdi`.
The default build rejects this option. A netlist cannot open or compile a library.

```sh
cmake -S . -B build/external -DKIRIMASPICE_WITH_OSDI=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build/external --target kirimaspice
openvaf-r -o build/external/devices.osdi modules/osdi/tests/devices.va
build/external/kirimaspice --osdi "$PWD/build/external/devices.osdi" examples/osdi_divider.sp

openvaf-r -o build/external/internal.osdi modules/osdi/tests/internal.va
python3 -B tests/scripts/test_cli_osdi.py --binary build/external/kirimaspice \
    --library build/external/devices.osdi --series build/external/internal.osdi
```

The [example](../../examples/osdi_divider.sp) connects
`N1 high out k_resistor r=500 scale=2`. The module name follows its
terminals. The two settings give 500 Ω × 2 = 1 kΩ. Together with the built-in
1 kΩ resistor this gave 1.65 V at `out` and −1.65 mA through V1 on macOS arm64.
The [test](../../tests/scripts/test_cli_osdi.py) also swaps the lower resistor
for a second instance, exercises a subcircuit, checks active and collapsed
internal nodes and verifies both raw formats. The diode sweep converged
at all nine voltages from −0.2 to 0.6 V at both 26.85 and 100 °C.
A persistent limit indication prevented convergence. A fatal indication
aborted the analysis. Stop and finish requests ended it after convergence.

Start with `.OP` and single independent-source `.DC` sweeps. Use one
library, all terminals, and finite real scalar settings. Unsupported analyses
and `.CONTROL` are rejected. See M4–M7 for other supported analyses.

### M4. Check small-signal gain

Use `.AC` with the same library option. For example, replace the two
passive elements of the [RC filter](../../examples/rc_lowpass_ac.sp) with
`N1 in out k_resistor r=1k` and `N2 out 0 k_capacitor c=1u`.
The test above sweeps 101 frequencies from half to one and a half times
cutoff. At 159.154943 Hz the result was −3.010300 dB and −45°.
Frequency workers share read-only copies of the derivatives at the bias.

A 0.55 V source drove the diode through a 1 kΩ resistor. The 1 Hz gain
was 0.2455072173. The centered DC difference agreed to within 1e-8.
This check used `.options reltol=1e-9 vntol=1e-12 abstol=1e-15` because
the two output voltages are subtracted and divided by only 20 µV.
With default solver tolerances the difference in gain was about 0.0014.

### M5. Charge and discharge a capacitor

In [rc_step.sp](../../examples/rc_step.sp) replace `C1 out 0 1u` with
`N1 out 0 k_capacitor c=1u` and use the same `--osdi` option. For a
fixed step add `.options method=trap adaptive_step=0`. Start from the
operating point. UIC, explicit state slots and model step bounds are
unsupported. The solver integrates terminal charge and uses its derivative
to linearize the current at each Newton iterate.

The test above compares both polarities with the built-in capacitor for
BE, trapezoidal, BDF2, BDF3, NDF2 and TR-BDF2. Halving the fixed step from
10 to 5 µs reduced the peak error against the exponential in every case.
The largest voltage difference from the built-in model was 4.14e-14 V
or less at 4.745 ms (NDF2). With the piecewise linear input and adaptive
steps it was 1.22e-13 V or less at 3.210 ms (BE). Both models rejected
8, 9, 10, 9, 10 and 10 steps respectively. No sample exceeded tolerance.
A separate [test](../../tests/unit/test_device_state_restore.cpp) uses
cubic charge and discards an intermediate stage before retrying.

### M6. Roll back a transient session

For a fixed-step [C++ session](../MIXED_SIGNAL.md), open the trusted
library on the parser before parsing the deck. Pass the parsed result
to `TransientSession`. Each checkpoint keeps the terminal charge and
integration history, the saved trial state, time and limiting status.
The C interface has no library option.

The [session tests](../../tests/unit/test_transient_session.cpp) compared
390 points per method with uninterrupted runs, including a nonzero initial
voltage and off-grid breakpoints. For all six methods the time, every node
voltage and every branch current matched bit for bit on replay. A second
test interleaved two sessions with 1 nF and 2 nF, rolled them back at
different times and checked the digital output crossing and delay.
These checks cover the charge models of M5. Explicit model state slots
remain unsupported.

### M7. Compare a compact model

The University of California, Berkeley developed
[BSIM-CMG](https://www.bsim.berkeley.edu/models/bsimcmg/). This check
used the 112.1.0 release of 2026-04-28. Its archive contains `LICENSE.txt`
(ECL-2.0) and `NOTICE.txt`. Review the terms before use. The model and
its documentation are external. The SHA-256 of the tested archive was
`9c70a7c9fcfafe66fb1582655bbfd36714b90ecba137a9dd83c76b3a0bd9e50a`.

Set `CMG_DIR` to the extracted directory and compile the unmodified `code/bsimcmg.va`
with the same compiler as above. From the project root, run the
[comparison](../../tests/scripts/compare_osdi_cmg.py). Both simulators
execute the library. Use a trusted local build and trusted executables.

```sh
openvaf-r -o build/external/cmg.osdi "$CMG_DIR/code/bsimcmg.va"
python3 -B tests/scripts/compare_osdi_cmg.py --binary build/external/kirimaspice \
    --library build/external/cmg.osdi --ngspice "$(command -v ngspice)"
```

On macOS arm64, OpenVAF-Reloaded exported `bsimcmg_va` with terminals
`d g s e t`. The [test conditions](../spec/OSDI.md) use a 30 nm gate,
two fins, grounded source, substrate and temperature terminals, and
default model settings. Both hosts used `reltol=1e-8 vntol=1e-11 abstol=1e-14`.
No point exceeded tolerance against ngspice 47.

| Analysis | Points | Largest observed difference |
| --- | ---: | --- |
| DC, 2 temperatures × 2 drain biases | 68 | 4.58e-20 A or less at 0.6 V gate bias (26.85 °C, drain 0.5 V). Both gate currents were zero. |
| AC, 1 kHz to 1 GHz | 25 | Complex gain within 1.12e-16 at 17.783 MHz |
| Transient, trapezoidal, 5 ps step | 2,001 | At 5 ps, within 7.66e-8 V and 7.66e-11 A. The reference used at most 5 ps and its 2,008 points were interpolated linearly. |

These are host comparisons for one configuration. They do not establish
accuracy against measurements, foundry parameters or other model options.

### M7. Check the noise spectrum

Compile the original [noise models](../../modules/osdi/tests/noise.va)
and use the earlier libraries to run the full circuit checks.

```sh
openvaf-r -o build/external/noise.osdi modules/osdi/tests/noise.va
python3 -B tests/scripts/test_cli_osdi.py --binary build/external/kirimaspice \
    --library build/external/devices.osdi --series build/external/internal.osdi \
    --noise build/external/noise.osdi
```

The [noise checks](../spec/OSDI.md) use independent current sources.
They cover white and 1/f noise at 25 frequencies from 1 Hz to 1 MHz,
two temperatures, both pin orders and a single terminal referenced to
ground. All samples met the analytic tolerances. To list contributions,
append `1` to the noise sweep. For N1, `onoise_n1_osdi0` denotes its
first source, `onoise_n1_osdi1` its second and `onoise_n1` their combined
density. The index distinguishes repeated or missing labels. Integrate
[power per source](../spec/NOISE.md) to obtain band totals.

The BSIM-CMG comparison above also checks the common-source noise spectrum
over this band with ngspice 47. At 1 MHz the largest output and input
differences were within 6.76e-16 and 9.32e-15 V/√Hz respectively. All
25 points passed. The integrated input totals differed by about 0.00025%
(64.76036 versus 64.76053 µV). See the [known difference](../../KNOWN_ISSUES.md)
when gain varies with frequency. Table-based spectra, explicit source
correlations and model settings outside these tests remain unverified.

| Milestone | Work | Acceptance tests |
| --- | --- | --- |
| M0 Standalone build | Support standalone and in-tree builds. Default `KIRIMASPICE_WITH_OSDI` to `OFF` | Build the module alone and the simulator with the option off and on in separate builds. With the option off, pass existing regression tests without an external model compiler or model files |
| M1 Loading | Choose one target ABI, open a library and enumerate models, terminals and parameters | Identify multiple valid models. Distinguish unsupported versions, missing required symbols and name collisions. Leave no registrations from a failed load |
| M2 Standalone evaluation | Write original resistor, capacitor and diode models. Set temperature, model parameters and instance parameters | Compare resistor current and slope, capacitor charge and slope, and the diode I–V curve with their equations. Alternate evaluations of two instances and check for interference |
| M3 Operating point and DC | Select models from the netlist. Map internal nodes, ground and collapsed nodes to the simulator | A 3.3 V divider with two 1 kΩ resistors gives 1.65 V and a branch current of 1.65 mA in magnitude. Check current direction and convergence in a diode DC sweep |
| M4 AC | Evaluate the partial derivatives of current and charge at the operating point and assemble the small-signal matrix | Compare the slope of the DC curve with the low-frequency gain. Add a point at the cutoff frequency (about 159.155 Hz) of the [RC low-pass filter](../../examples/rc_lowpass_ac.sp) and check for approximately −3.01 dB gain and −45° phase |
| M5 Transient analysis | Solve the [RC charging circuit](../../examples/rc_step.sp) first with fixed-step backward Euler. Extend to the trapezoidal rule, BDF2, BDF3, NDF2, TR-BDF2 and adaptive steps | Compare each method with the built-in capacitor. Check the error when halving the step, breakpoints, retries after rejection and the intermediate point of the two-stage method |
| M6 Mixed-signal simulation and reproducibility | Include model state in [transient session](../MIXED_SIGNAL.md) checkpoints | With the same inputs and steps, compare uninterrupted execution with a replay after rolling back across several accepted points. Times, voltages and currents must match. Run two sessions independently |
| M7 Practical models and noise | Choose one model such as BSIM-CMG after checking its terms of use and parameters. Evaluate each analysis separately, including a separate assessment of noise | Compare with ngspice using the same model and conditions. For noise, first compare the resistor's thermal noise density with its formula. Document supported noise sources, frequency range and remaining gaps |

M3 completes the first working example. M4 and M5 can proceed in parallel after M3.
M6 depends on state restoration in M5. DC comparisons for M7 can start at M3.
Record separate pass or fail results for AC, transient and noise analyses.

### Linux x86-64 verification

On 2026-12-30 we ran both checks on Ubuntu 24.04.5 LTS x86-64 with GCC 13.3.0.
To repeat a check, select [OSDI on Linux](../../.github/workflows/osdi.yml) in GitHub Actions and choose a test.
The push and Nightly builds keep OSDI off. Each manual run executes only the selected job.
The following commands start separate runs. The second downloads the compiler, model and reference binary.

```sh
gh workflow run osdi.yml --ref main -f test=suite
gh workflow run osdi.yml --ref main -f test=bsim-cmg
```

- [`suite`](https://github.com/kurochan001/kirimaspice/actions/runs/52747575872) at `bce8df6c` used CMake 3.31.6
  and ngspice 42. All three standalone tests passed. The simulator build with
  `KIRIMASPICE_WITH_OSDI=ON` passed all 2,583 tests, including those three and the CLI,
  small-signal, charge rollback and session tests. None were skipped or disabled.
  [`94d725ff`](https://github.com/kurochan001/kirimaspice/actions/runs/52749882765) passed the same suite after the output path checks changed.
- [`bsim-cmg`](https://github.com/kurochan001/kirimaspice/actions/runs/52748288577) at `2b47b5b6` checked the
  SHA-256 digests of the OpenVAF-Reloaded v24.0.3mob, BSIM-CMG 112.1.0 and ngspice 47
  downloads before extracting them on the runner. The compiler printed `unknown` for its version.
  The two simulators loaded the same locally compiled OSDI 0.5 library. All points met the M7 tolerances.
- [`bsim-cmg` at `9743a7fc`](https://github.com/kurochan001/kirimaspice/actions/runs/52753734383) also compiled `devices.va`, `internal.va` and `noise.va`
  from [the project tests](../../modules/osdi/tests). All nine [CLI tests](../../tests/scripts/test_cli_osdi.py) passed,
  covering library selection, inspection, the diode sweep at 26.85 and 100 °C, internal nodes, AC, transient and noise.
  The BSIM-CMG comparison passed again.

| Quantity | Points | Maximum absolute difference |
| --- | ---: | ---: |
| DC drain supply current | 68 | 4.40457e-20 A |
| Complex AC gain, CSV and raw | 25 | 1.53638e-16 |
| Transient drain voltage | 2,001 | 7.65288e-8 V |
| Output noise density | 25 | 6.75092e-16 V/√Hz |
| Input-referred noise density | 25 | 9.31559e-15 V/√Hz |

## 3. Implementation constraints

- **Loading** — Treat `.osdi` files as native code. Open only trusted files that the user explicitly selects.
  Report an error and stop if a request needs OSDI in a disabled build or names an unavailable model.
  Reading a netlist alone must never trigger a search, download, compilation or load.
  Code can execute as soon as a library opens. The ABI check establishes compatibility only.
- **Versions and setup** — Start with sections 2–4 of the [OSDI 0.3 public draft](https://openvaf.github.io/osdi/osdi_v0p3.pdf).
  Version 0.5 changes how descriptor sizes are handled, as described by
  [OpenVAF-Reloaded](https://github.com/OpenVAF/OpenVAF-Reloaded).
  In M1, check the version and required symbols in the actual compiler output and confirm the format
  before reading descriptors. Compatibility across versions is unconfirmed.
  Test each version with a library containing multiple descriptors.
- **Circuit connections** — Set the temperature and parameters before mapping device-local indices to matrix rows
  and columns. If node collapse changes during a sweep, rebuild the mapping or stop with an explanation
  if the change is unsupported. Discard stale write locations after reallocating the matrix.
- **Evaluation and convergence** — Use the same model evaluation for every analysis.
  Under section 6.6 of the 0.3 draft, an iteration with `LIM` set cannot converge.
  Abort the analysis on `FATAL`. Let the simulator handle `FINISH` and `STOP` only at convergence.
  Never substitute zero for an unsupported analysis.
- **Charge and history** — For the approach in sections 3.11 and 3.14 of the 0.3 draft, use the simulator's
  [integration method](../TRANSIENT_ANALYSIS.md) to compute the time derivative of charge.
  Include its contribution exactly once on the right-hand side. Use the same stage coefficients in the Jacobian.
  Keep the previous Newton iterate, internal model state and accepted charge history separate.
  Keep the TR-BDF2 intermediate point out of the endpoint history. On rejection, discard only the trial data.

## 4. Verification records and criteria for a separate repository

Follow the [development process](../DEVELOPMENT.md) and [AI policy](../spec/AI_POLICY.md).
First decide on the compiler and target ABI, how users authorize libraries, the netlist syntax and the tolerances for each test.
Base the implementation on public specifications and observed behavior. Keep external compiler source and other projects’ tests out of the implementation.
This proposal leaves dependencies, existing expected values and CI settings unchanged.

- On Linux x86-64 and macOS arm64, record the compiler, ABI, model, parameters, analysis conditions
  and reference tool version. Check compilation and loading separately.
  Distinguish tests that have yet to run from unsupported cases and failures.
- Set absolute and relative tolerances in advance for voltage, current and charge in their respective units.
  Compare transient waveforms at the same observation times. Record the maximum error and its time,
  the first point outside tolerance and the number of rejected steps.
  Check redistribution terms for external models and parameters.
- Add cases to the existing tests for [small-signal consistency](../../tests/unit/test_small_signal_consistency.cpp),
  [state restoration](../../tests/unit/test_device_state_restore.cpp) and
  [sessions](../../tests/unit/test_transient_session.cpp). Keep standalone module tests independent of the simulator's test environment.

**Criteria for extraction** — From M0 onward, copy only `modules/osdi/` to an empty directory and build and unit-test it there.
After M6, when a second consumer such as a standalone model checker needs the module, also link the simulator
against an external package. Define the versioning and compatibility policy for the public API.
Once both the bundled and external packages pass the same integration tests, decide whether to move the module,
its unit tests and its API documentation to a separate repository.
Keep `OsdiDevice`, integration methods and circuit comparison tests in kirimaspice.

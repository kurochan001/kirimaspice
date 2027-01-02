# Glossary

[日本語](GLOSSARY.ja.md) · [Project README](../README.md) · This English text is the main version; the Japanese version follows it, and where they differ, this text holds.

Terms used in the [README](../README.md), the [User Manual](USER_MANUAL.md),
the [Reference Manual](REFERENCE_MANUAL.md) and the other documents, with
what they mean in kirimaspice. **Updated 2026-12-31** for v0.0.6.
For practical questions see the [FAQ](FAQ.md).

- [Netlists](#netlists) · [Sources and devices](#sources-and-devices) ·
  [Analyses](#analyses) · [Numerical methods](#numerical-methods) ·
  [Output](#output) · [Mixed-signal simulation](#mixed-signal-simulation) · [Project and the way of working](#project-and-the-way-of-working)


**Follow a result from the netlist to the plot**

- [RC step](FAQ.md#rc-start) · [time constant](#time-constant) · [crossing](#crossing) · [measurement window](#measurement-window)
- [AC sweep](#frequency-sweep) · [phasor](#phasor) · [decibel](#decibel) · [cutoff](#cutoff) · [Python example](FAQ.md#rc-ac)
- [Noise density](#noise-density) · [integrated noise](#integrated-noise) · [input-referred noise](#input-noise)
- [Signal selection](#print-save) · [probe](#probe) · [raw plot](#raw-file) · [run summary](#result-json)
## Netlists

| Term | Meaning |
| --- | --- |
| <a id="netlist"></a>netlist | The text file that describes a circuit and the analyses to run. kirimaspice reads SPICE netlists and follows ngspice where SPICE dialects differ ([NETLIST_CONVENTIONS](spec/NETLIST_CONVENTIONS.md)) |
| title line | The first line of a netlist, whatever it contains, also when it is empty |
| element | A line that places a device, named by its first letter: `R1`, `V1`, `M3`, `X2`. Element names are not case-sensitive |
| <a id="directive"></a>directive | A line that starts with `.`: `.MODEL`, `.TRAN`, `.PARAM`. Some are read but not used by the program ([Reference Manual](REFERENCE_MANUAL.md#directives)) |
| <a id="node"></a>node | A connection point named on element lines. Node names are not case-sensitive, and are written in lower case |
| <a id="ground"></a>ground | The reference node, 0 V: `0`, or `gnd` in any case. Inside kirimaspice it is node 0, `NODE_GND` |
| <a id="floating-node"></a>floating node | A node whose voltage the circuit fails to determine. A node connected only through capacitors floats at DC. Without a path to [ground](#ground) it gets [0 V and a warning](spec/FLOATING_NODES.md). |
| continuation line | A line that starts with `+` and continues the line before it |
| <a id="include"></a>`.INCLUDE`, `.INC` | Reads lines from another file. Resolve each relative path from the directory containing the line that requests it. [Nested example](FAQ.md#include-location) |
| <a id="model-card"></a>model card | A `.MODEL` line: a named set of device parameters. Its name is not case-sensitive, and it may stand after the `D`, `Q`, `M`, `J`, `Z` and `A` elements that use it |
| `LEVEL` | The model-card parameter that selects the MOSFET model: 1, 3, BSIM3, BSIM4 and others ([Reference Manual](REFERENCE_MANUAL.md#models)) |
| <a id="subcircuit"></a>subcircuit | A circuit defined between `.SUBCKT` and `.ENDS` and placed with an `X` element. Its name is not case-sensitive. Its internal nodes and elements get names such as `x1.n1` and `X1.R1` ([Reference Manual](REFERENCE_MANUAL.md#elements)) |
| <a id="instance-path"></a>instance path | Identifies one copy of a device. In `--set X1.R1=4.7k`, `X1.R1` means resistor `R1` inside subcircuit instance `X1`. |
| <a id="parameter"></a>parameter | A name defined with `.PARAM`, used in `{...}` expressions. The global `.PARAM` lines are read before the others, and of two definitions of a name the last is used. `.FUNC` defines a function for `{...}` expressions and `B` sources |
| expression | A value in braces, `{...}`, evaluated with the ExprTk library; its numbers take scale factors, as in ngspice |
| <a id="control-block"></a>control block | The lines between `.CONTROL` and `.ENDC`, ngspice's commands. The program takes its `op`, `dc`, `tran`, `ac`, `tf`, `sens`, `pz`, `noise`, `disto` and `sp` as the directives, `print` as `.PRINT` and `meas` as `.MEASURE`, in the order of the block; other commands change the circuit, repeat, and compute with the results ([User Manual](USER_MANUAL.md#compute-with-the-results)) |
| <a id="run-control"></a>run control | A host sends JSON requests and receives replies and events during a run through [`--control=stdio`](RUN_CONTROL.md) |
| <a id="retry-step"></a>`retryStep/1` | Optional [run control](#run-control) extension. A host opts in before starting, changes Newton settings at a nonconvergence pause and requests a retry of that step. [Protocol](RUN_CONTROL.md#retrying-a-transient-step-that-did-not-converge) |
| <a id="plot"></a>plot | A set of results. A noise analysis writes separate plots for densities and integrated noise. In a control block each has a name, such as `op1`, `dc1`, `tran1`, `ac1` or `sp2` for a spectrum, by which commands read it later: `tran1.v(out)`, `setplot tran1`. `load` makes plots of those in a raw file. `setplot new` makes one for variables alone, `unknown1` |
| <a id="control-variable"></a>variable of a control block | A name that `let` gives a real or complex number or a whole waveform. It belongs to the plot of the analysis before it ([Reference Manual](REFERENCE_MANUAL.md#numbers-from-the-results-in-a-control-block)) |
| <a id="scale-factor"></a>scale factor | A suffix that scales a number, in any case: `T`, `G`, `MEG`, `K`, `MIL`, `M` (milli), `U`, `N`, `P`, `F`, `A` (atto). Mega is `MEG` |

## Sources and devices

| Term | Meaning |
| --- | --- |
| independent source | A voltage (`V`) or current (`I`) source whose value does not depend on the circuit. It has a DC value and may have an AC input and a transient waveform (`PULSE`, `SIN`, `EXP`, `PWL`, `SFFM`, `AM`, `TRNOISE`, `TRRANDOM`) ([Reference Manual](REFERENCE_MANUAL.md#sources)) |
| <a id="ac-input"></a>AC input | A source whose line has `AC [<magnitude> [<phase>]]`; only such sources drive an AC analysis |
| <a id="waveform-source"></a>`PULSE` and `PWL` | `PULSE` describes a pulse by its levels and timing. `PWL` joins specified time and value pairs by straight lines. Both describe transient excitation. Use [`AC`](#ac-input) for a small-signal sweep. |
| controlled source | A source whose value depends on a voltage (`E` gives a voltage, `G` a current) or on the current of a voltage source (`H` gives a voltage, `F` a current). In the `POLY(<n>)` form the value is a polynomial of the controls |
| <a id="behavioural-source"></a>behavioural source | A `B` element whose voltage or current is an expression of node voltages, element currents (`I(<name>)`), parameters, `.FUNC` functions, `TIME`, the time of the transient, and `TEMPER`, the temperature. `E`, `G`, `R`, `C` and `L` with such an expression are read as one |
| <a id="branch-current"></a>branch current | The current of a voltage source, `E`, `H` or voltage-form `B` source, solved as its own unknown. Positive current enters the `+` terminal. [Power flow](FAQ.md#why-is-the-current-of-my-supply-negative) also depends on voltage polarity. |
| <a id="differential-voltage"></a>differential voltage | `v(a,b)` is `v(a) − v(b)`. Reversing the nodes reverses the sign. `v(a)` uses ground as the second node. |
| <a id="transconductance"></a>transconductance (`gm`) | At a MOSFET operating point, the change in drain current per small change in gate-to-source voltage, holding the other terminal voltages fixed. Measured in siemens (A/V). Probe it with `@m1[gm]`. |
| level-1 MOSFET | SPICE's square-law MOSFET model (Shichman–Hodges): parameters `KP`, `W`, `L`, `VTO`, `GAMMA` (body effect), `PHI`, `LAMBDA` (channel-length modulation), `TOX` and `U0` (which give `KP` when the card has none) and noise parameters, with the defaults of ngspice-47 |
| BSIM3, BSIM4 | The Berkeley short-channel MOSFET models. BSIM3 is written from the manual of BSIM3v3.3; the BSIM4 code is based on BSIM4 4.8.3 and keeps its ECL-2.0 notice ([THIRD_PARTY_NOTICES](../THIRD_PARTY_NOTICES.md)) |
| <a id="threshold"></a>threshold voltage | The gate voltage above which a MOSFET conducts well: `VTO` or `VTH0` on the card, moved by the body effect, the drain voltage, the size and the temperature |
| <a id="subthreshold-swing"></a>subthreshold swing | How many millivolts of gate voltage change the current of a MOSFET tenfold below its threshold; at 27 °C at least 60 mV. Level 1 has no such current ([figure](DEVICE_MODELS.md#mosfet-which-level)) |
| <a id="velocity-saturation"></a>velocity saturation | In a short channel the carriers stop getting faster with the field, so the current saturates earlier and lower than by the square law: `VMAX` at level 3, `VSAT` in BSIM4 |
| <a id="body-effect"></a>body effect | A bulk below the source raises the threshold of an NMOS: `GAMMA` at levels 1 and 3, `K1` and `K2` in BSIM4 |
| <a id="dibl"></a>DIBL | Drain-induced barrier lowering: a high drain voltage lowers the threshold of a short channel: `ETA` at level 3, `ETA0`, `ETAB` and `DSUB` in BSIM4 |
| <a id="gidl"></a>GIDL, GISL | Gate-induced leakage from the drain, or from the source, to the bulk while the gate is low: `AGIDL`, `AGISL` ([Reference Manual](REFERENCE_MANUAL.md#bsim4-gate-induced-leakage-level14-or-54)) |
| <a id="poly-depletion"></a>poly-gate depletion | The layer of a poly-silicon gate next to the oxide loses its carriers and takes a part of the gate voltage: `NGATE` ([Reference Manual](REFERENCE_MANUAL.md#bsim4-poly-gate-depletion-level14-or-54)) |
| <a id="meyer"></a>Meyer capacitances | The gate capacitances of MOSFET levels 1 and 3: three capacitors from the gate to source, drain and bulk that follow the operating region ([figure](DEVICE_MODELS.md#mosfet-gate-capacitances)) |
| <a id="gummel-plot"></a>Gummel plot | Collector and base current over the base voltage on a logarithmic scale; the distance of the two lines is the current gain ([figure](DEVICE_MODELS.md#bipolar-transistor)) |
| <a id="tail-current"></a>tail current | The collector current that an IGBT carries on after its gate goes low, while the stored carriers leave with the lifetime `TAU` |
| <a id="jfet"></a>JFET | A `J` element with an `NJF` or `PJF` card: the junction field-effect transistor, with ngspice's level 1 (Shichman–Hodges) or, with `LEVEL=2`, the model of Parker and Skellern |
| <a id="mesfet"></a>MESFET | A `Z` element with an `NMF` or `PMF` card. `LEVEL=1`, the default, is Statz's model, as in ngspice; other levels are errors |
| <a id="mutual-inductance"></a>mutual inductance | A `K` element coupling two inductors with coefficient k, so that M = k·√(L1·L2) |
| <a id="lossless-line"></a>lossless line | A `T` element: a transmission line with characteristic impedance `Z0` and delay `TD`, simulated by the method of characteristics |
| <a id="reflection"></a>reflection | The part of a wave that returns from the end of a line, (R − Z0)/(R + Z0); none when the line ends in R = Z0 ([example](../examples/README.md#reflections-on-a-line)) |
| lossy line | An `O` element: a transmission line with resistance, inductance, capacitance and conductance per unit length |
| <a id="verilog-a"></a>Verilog-A | A language for describing analog device equations. Compile the model externally and use an `N` element with the optional [OSDI](#osdi) interface. [Divider example](FAQ.md#verilog-a) |
| <a id="osdi"></a>OSDI | An interface for loading externally compiled Verilog-A models. With experimental [OSDI 0.5 support](notes/verilog-a-osdi-plan.md), `--osdi` loads a trusted library and `N` elements use its models |

## Analyses

| Term | Meaning |
| --- | --- |
| <a id="operating-point"></a>operating point | The DC solution of the circuit, with capacitors open and inductors shorted (`.op`) |
| <a id="bias"></a>bias and small signal | Bias sets the DC voltages and currents. The small-signal model describes how the circuit responds to small changes around that [operating point](#operating-point). |
| <a id="dc-sweep"></a>DC sweep | Operating points while a source, a resistor, the temperature or a parameter steps through a range (`.DC`). With two of them, the first is swept for each value of the second |
| <a id="transient"></a>transient analysis | The solution over time (`.TRAN`), from an operating point or, with `UIC`, from the values of `.IC` |
| <a id="time-constant"></a>time constant (`τ`) | For a first-order RC circuit, `τ = RC`. In one time constant the distance to the final voltage falls to `1/e` of the initial distance. The [1 kΩ, 1 µF example](FAQ.md#rc-start) has `τ = 1 ms`. |
| <a id="pss"></a>periodic steady-state analysis | Finds a waveform whose initial and final states agree within tolerance over one period of a driven circuit ([`.PSS`](PERIODIC_ANALYSIS.md)) |
| <a id="shooting"></a>shooting method | The [periodic solver](#pss) integrates over one period and corrects the starting state to bring the endpoint back to it. A further period verifies the result. |
| <a id="residual-ratio"></a>residual ratio (`.PSS`) | For each state component, divide the absolute difference between its start and end values by its tolerance. Take the largest of these ratios. Verification requires a ratio at most 1. [Check the step size separately](FAQ.md#pss-choice). |
| <a id="ac-analysis"></a>AC analysis | The small-signal response over frequency (`.AC`), linearized at the operating point and driven by the AC inputs |
| <a id="frequency-sweep"></a>frequency sweep (`LIN`, `DEC`, `OCT`) | `LIN` gives the number of evenly spaced points. `DEC` gives points per factor of 10 in frequency and `OCT` per factor of 2. [`.ac dec 10 10 100k`](FAQ.md#rc-start) covers four decades in 41 points including both ends. |
| <a id="phasor"></a>phasor | A complex number describing magnitude and phase at one frequency. For `a + jb`, the magnitude is `√(a² + b²)` and the phase is `atan2(b, a)`. [Python example](FAQ.md#rc-ac) |
| <a id="decibel"></a>decibel (dB) | For a voltage transfer ratio of magnitude `A`, gain in dB is `20 log₁₀(A)`. Doubling the amplitude gives about +6.02 dB. For a power ratio use `10 log₁₀`. |
| <a id="cutoff"></a>cutoff frequency | For a first-order RC low-pass, `1/(2πRC)`. Gain falls to `1/√2` of the low-frequency magnitude (about −3.01 dB relative to it) and phase reaches −45°. |
| <a id="s-parameters"></a>S-parameters (`.SP`) | Ratios of outgoing waves to an incident wave with the other ports matched. `S11` describes reflection at port 1 and `S21` transmission from port 1 to port 2. [Read a two-port file](FAQ.md#read-s21). |
| <a id="reference-impedance"></a>reference impedance (`Z0`) | Impedance used to define port waves. The default for `.PORT` is 50 Ω. A port’s series resistance also affects the bias circuit. |
| <a id="transfer-function"></a>transfer function | The small-signal DC gain from a source to an output, with the input and output resistances, at the operating point (`.TF`) |
| <a id="sensitivity"></a>sensitivity analysis | How an output varies with a parameter (`.SENS`). At the operating point it gives DC derivatives and normalized sensitivities. In AC it gives the derivative of the complex output at each frequency |
| <a id="normalized-sensitivity"></a>normalized sensitivity | For nonzero output `y` and parameter `p`, `(p/y) × dy/dp`. A DC sensitivity of −0.5 after normalization predicts about −0.5% in the output for a +1% change in the parameter. [When to sweep](FAQ.md#component-variation) |
| <a id="noise-analysis"></a>noise analysis | The output noise and the input-referred noise over frequency, from the noise sources of the devices at the operating point (`.NOISE`) |
| <a id="noise-density"></a>amplitude spectral density | Noise amplitude per square root of bandwidth at a given frequency. Voltage noise uses V/√Hz. Squaring it gives a power spectral density in V²/Hz. [Noise plots](FAQ.md#noise-plots) |
| <a id="integrated-noise"></a>integrated noise | Total RMS noise over a band. For a flat density of 4 nV/√Hz over 10 kHz, multiply by `√10000` to get 400 nV RMS. For varying density, integrate its square first. |
| <a id="input-noise"></a>input-referred noise | Equivalent noise at the named input source. For voltage input and output, divide the output density by the magnitude of the voltage gain at each frequency where it is nonzero. |
| <a id="thermal-noise"></a>thermal noise | The noise of every resistor and channel, equally strong at all frequencies: √(4kTR) for a resistor ([example](../examples/README.md#thermal-noise-of-a-filter)) |
| <a id="flicker-noise"></a>flicker noise | Noise whose power falls as 1/f, set by `KF` and `AF`; it rules below the corner frequency, where it equals the thermal noise ([figure](DEVICE_MODELS.md#mosfet-noise)) |
| <a id="measure"></a>measure | A value taken from the result of a transient, a DC sweep or an AC analysis, such as a delay, a crossing, an extreme or an average (`.MEASURE`), printed after the analysis |
| <a id="crossing"></a>threshold crossing | A waveform passes through a specified level. `RISE=1` selects the first upward crossing, `FALL=2` the second downward one and `CROSS=2` the second in either direction. |
| <a id="measurement-window"></a>measurement window | Range over which a measurement is evaluated. In `.measure tran peak MAX v(out) FROM=1m TO=2m` only the interval from 1 to 2 ms contributes. [Missing measurements](FAQ.md#rc-measure) |
| <a id="rms"></a>root mean square (RMS) | Square root of the mean of the squared signal. A sine wave centered at zero with a 1 V peak has 2 V peak-to-peak and about 0.707 V RMS over a whole period. |
| temperature sweep | Every analysis at each temperature of a `.TEMP` list; one value is `.OPTIONS TEMP` ([Reference Manual](REFERENCE_MANUAL.md#directives)) |
| <a id="parameter-step"></a>parameter step | Every analysis once for each value of a parameter (`.STEP PARAM`), the netlist read again with that value |
| <a id="fourier"></a>Fourier analysis | The harmonics and the THD of a signal over the last period of a transient (`.FOUR`, or the command `fourier`), printed after the transient |
| <a id="spectrum"></a>spectrum | The amplitude and the phase of a waveform at each frequency, from 0 Hz up in steps of one over its length: the commands `linearize` and `fft` ([example](FAQ.md#how-do-i-get-the-spectrum-of-a-waveform)) |
| <a id="power-density"></a>power density | The power of a waveform in each hertz of a spectrum, in V²/Hz: the command `psd` ([rules](REFERENCE_MANUAL.md#spectra-in-a-control-block)) |
| <a id="window"></a>window | A weight that falls towards both ends of a waveform before its spectrum is computed, so that a frequency without a whole number of periods spreads less over the others (`set specwindow=`, [list](REFERENCE_MANUAL.md#spectra-in-a-control-block)) |
| <a id="uic"></a>`UIC` | "Use initial conditions": on a `.TRAN` line, start the transient from the `.IC` values instead of from an operating point. Without `UIC`, the operating point holds the `.IC` nodes at their values |
| <a id="initial-condition"></a>initial condition (`.IC`) | Specifies starting node voltages for a transient. `.IC V(out)=1` sets `out` to 1 V at startup. See the [capacitor discharge example](FAQ.md#initial-values) for the effect of `UIC`. |
| <a id="nodeset"></a>`.NODESET` | A suggested voltage for finding an operating point. The solver can settle at a different voltage. Useful when a circuit has several possible DC solutions. |
| <a id="pole-zero"></a>poles and zeros | The complex frequencies at which a linearized transfer function grows without limit (poles) or vanishes (zeros), in s⁻¹ (`.PZ`). An RC low-pass has one pole at −1/(RC) |
| THD | Total harmonic distortion: the size of the harmonics of a signal relative to its fundamental, printed by `.FOUR` and `fourier` |
| small-signal distortion | The harmonics and the products of two tones that the curvature of the characteristics makes of signals so small that only the second and the third order count (`.DISTO`, [reference](REFERENCE_MANUAL.md#small-signal-distortion)) |
| <a id="monte-carlo"></a>Monte Carlo analysis | Many runs of one netlist with random values of its parts, to see how far the tolerances spread the results (`.MC`, [example](USER_MANUAL.md#choose-the-analyses)) |
| <a id="random-seed"></a>random seed | Starting value for a pseudorandom sequence. Keep the seed, netlist, run count and program version together when reproducing a [Monte Carlo run](../examples/rc_monte_carlo.sp). |
| worst-case analysis | The largest and the smallest result with every part at a limit of its tolerance (`.WCASE`, [example](USER_MANUAL.md#choose-the-analyses)) |
| library-only analysis | The BSIM4 parameter extraction: implemented in the library and its tests, not run by the program ([Architecture](ARCHITECTURE.md#other-analyses-in-the-library)) |

## Numerical methods

| Term | Meaning |
| --- | --- |
| <a id="mna"></a>MNA | Modified nodal analysis: the system of equations with one unknown per node and one per [branch current](#branch-current) |
| <a id="stamp"></a>stamp | What a device writes into the MNA equations for the present solution: conductances into the matrix and currents into the right-hand side. Each analysis has its stamp method (`stamp_dc_nonlinear`, `stamp_transient`, `stamp_ac`), and all of them evaluate the same model code ([Architecture](ARCHITECTURE.md#devices)) |
| Newton-Raphson iteration | Solving a nonlinear circuit by repeatedly linearizing it at the latest guess; `RELTOL`, `ABSTOL` and `VNTOL` decide when it has converged, and `ITL1` and `ITL4` limit it |
| <a id="solver-tolerances"></a>`RELTOL`, `VNTOL`, `ABSTOL` | Relative tolerance, absolute voltage tolerance (V) and absolute current tolerance (A) in DC and transient convergence checks. Near zero the absolute terms matter most. [Options](REFERENCE_MANUAL.md#options) |
| <a id="iteration-limits"></a>`ITL1` and `ITL4` | Limits on Newton iterations for a DC solve (`ITL1`) and each transient solve (`ITL4`). A single time step can require multiple solves, for example the two stages of TR-BDF2. |
| `GMIN` | Small parallel conductance across a semiconductor junction, typically 10⁻¹² S. The option sets it for diodes, JFETs, MESFETs, bipolar transistors, and level-1, level-3 and BSIM4 MOSFETs. It also sets a lower bound for dynamic Gmin during operating-point convergence. [Reference manual](REFERENCE_MANUAL.md) |
| convergence aids | Gmin stepping, source stepping, dynamic gmin, continuation and pseudo-transient: ways to find an operating point when plain iteration fails. Gmin stepping, source stepping, Gmin stepping by decades and then a pseudo-transient are tried when it fails, unless `.OPTIONS OP_FALLBACK=0`; each can also be chosen with `.OPTIONS` |
| <a id="gmin-stepping"></a>Gmin stepping | Solving the circuit with a conductance from every node to ground, and again with less of it each time, until it can be left out |
| <a id="source-stepping"></a>source stepping | Solving the circuit with all sources at a small part of their value, and raising them to the full value in steps |
| singular matrix | A square matrix with linearly dependent rows. The equations can have no solution or infinitely many. See [an example with a controlled source](FAQ.md#singular-example). |
| KCL check | Kirchhoff's current law at each node, tested at the new solution before an iteration counts as converged |
| <a id="klu"></a>KLU | The sparse LU solver of SuiteSparse that solves the linear system at each iteration; taken from the system and linked dynamically |
| <a id="integration-method"></a>integration method | How a transient step turns the derivatives of capacitors and inductors into equations. The choices are backward Euler, trapezoidal (`trap`), BDF2 (`gear`), BDF3 (`gear3`), NDF2 and TR-BDF2. See [startup and method selection](TRANSIENT_ANALYSIS.md#integration-methods). |
| companion model | A capacitor or inductor replaced, for one time step, by a conductance and a current source that follow from the integration method |
| <a id="lte"></a>LTE | Local truncation error: the error one step adds, estimated from the charge of capacitors and the flux of inductors (for coupled inductors, their coupled fluxes) |
| breakpoint | A time at which a source changes its course, such as a corner of `PULSE` or `PWL`. The transient puts a point on each and restarts its integration there |
| <a id="time-step"></a>fixed and adaptive time step | By default the program steps by `tstep`, or `tmax` when it is shorter, and onto the corners of the sources. With `.OPTIONS ADAPTIVE_STEP=1` it chooses each step from the LTE, up to `tmax` |
| <a id="tran-times"></a>`TSTEP`, `TSTOP`, `TSTART`, `TMAX` | The times in `.TRAN 10u 5m 1m 2u` specify a nominal step of 10 µs, stop at 5 ms, recording from 1 ms and a maximum step of 2 µs. The solver still starts at time zero. |

## Output

| Term | Meaning |
| --- | --- |
| <a id="output-base"></a>output base name (`-o`) | Path used to form CSV and Touchstone names after dropping the last extension. `-o test.out` gives `test_ac.csv` for AC. [Choose a separate waveform path](FAQ.md#file-choice). |
| <a id="raw-file"></a>SPICE3 raw file | The waveform file of SPICE3 and ngspice, in ASCII (`--raw-out`) or binary (`--raw-binary-out`). Each [plot](#plot) has a header listing the variables followed by one value per variable for each point |
| <a id="hdf5"></a>HDF5 | An [optional file format](notes/hdf5-output.md) that groups operating point, DC sweep, transient and noise results by run (`--hdf5-out`) |
| scale variable | The first variable of a plot, against which the others are given: `time`, `frequency`, or the swept source. In a control block `setscale` [puts another one there](REFERENCE_MANUAL.md#plots-and-text-files-in-a-control-block) |
| <a id="print-save"></a>`.PRINT`, `.SAVE` | `.PRINT DC`, `TRAN`, `AC` or `DISTO` prints a table of its signals after that analysis. `.SAVE` selects signals for operating point, DC sweep, transient, AC and periodic steady-state raw files. Both noise plots are independent of `.SAVE` ([User Manual](USER_MANUAL.md#save-the-results)) |
| <a id="probe"></a>probe (`.PROBE`, `--probe`) | Adds signals to the saved selection. `.PROBE i(R1)` records current into the first terminal of `R1`. For one run use [`--probe 'i(R1)'`](FAQ.md#rc-probe). |
| AC CSV | The text file of an AC analysis, `<base>_ac.csv`: real part, imaginary part, magnitude in dB and phase of each node voltage per frequency |
| <a id="touchstone"></a>Touchstone file | The text file of `.SP`, `<base>.s2p` for two ports: the S-parameters at each frequency ([Reference Manual](REFERENCE_MANUAL.md#touchstone-sp)) |
| WAV output | A transient result written as audio (`--wav-out`), one channel per node, ±1 V full scale |
| <a id="inspect-json"></a>circuit description (`kirimaspice.inspect/1`) | JSON returned by [`inspect`](FAQ.md#inspect-json) without running a simulation. Its locations connect elements and analyses to lines of the input files. |
| <a id="result-json"></a>run summary (`kirimaspice.result/1`) | JSON written by [`--result`](RUN_RESULT.md) with inputs, exit code, messages and measurements. Waveforms go to separate files. [Check each measurement](FAQ.md#rc-measure). |

## Mixed-signal simulation

| Term | Meaning |
| --- | --- |
| co-simulation | Two simulators that solve one system together and exchange values at agreed times. Here one solves the circuit and the other runs the SystemVerilog |
| host | The program that drives a kirimaspice session: a SystemVerilog simulator with the plugin, or your own code |
| <a id="session"></a>session | One transient that a host advances point by point through the C or C++ interface ([User Manual](USER_MANUAL.md#embed-a-transient-session)) |
| commit, rollback | Making the current point final, or going back to the last final point with the history of every device |
| <a id="bridge"></a>bridge | An `A` element that joins a logic signal and a node: `dac_bridge` turns 0, 1, X and Z into a voltage, `adc_bridge` a voltage into 0, 1 and X |
| VPI | The C interface of IEEE 1800 through which a plugin reads and drives the signals of a SystemVerilog simulator |
| FST | The waveform file that the host writes; analog and digital signals share it |

## Project and the way of working

| Term | Meaning |
| --- | --- |
| kirimasim | The sister project, a SystemVerilog simulator. Its VPI plugins can connect a kirimaspice transient session and expose analog voltages to its waveform writer. [Mixed-signal simulation](MIXED_SIGNAL.md) |
| <a id="ngspice"></a>ngspice | The open-source SPICE simulator that kirimaspice follows where SPICE dialects differ and may run for reference, recording its version (ngspice-47 for [NETLIST_CONVENTIONS](spec/NETLIST_CONVENTIONS.md)) |
| <a id="expected-value"></a>expected value | The value a test checks. It comes from a model's specification, an analytic solution or a recorded reference run, and changing an existing one needs its own commit and a person's approval ([AI_POLICY](spec/AI_POLICY.md)) |
| <a id="known-failures"></a>known failures | `tests/known_failures.txt`: the tests that fail today. `tools/local_ci.py` fails on other failures, and on any test that could not start |
| `local_ci.py` | The script that configures, builds and tests in `build/`, compares the failures with the known failures, and runs `check_banned.py` and `check_spdx.py` |
| `check_banned.py` | The check that tracked files (and, with `--history`, every commit's patch, message and author) hold no home-directory paths, e-mail addresses other than noreply ones, foundry names, binary files or files over 5 MB, and none of the private names given with `--private` |
| `check_spdx.py` | The check that every file of the project's own code starts with the copyright line and the SPDX license line |
| `Assisted-by`, `Approved-by`, `Reviewed-by` | Commit trailers: an AI tool helped; a person approved a specification or expected value; a person read the commit before it was pushed ([AI_POLICY](spec/AI_POLICY.md)) |
| clean room | The rule that code under the GPL or LGPL is neither read nor ported; KLU and BTF are used only through their public API |

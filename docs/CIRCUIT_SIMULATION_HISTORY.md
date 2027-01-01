# A history of electronic circuit simulation

[日本語](CIRCUIT_SIMULATION_HISTORY.ja.md) · [Documentation guide](README.md) · [Project README](../README.md)

A resistor and a capacitor give a discharge curve you can calculate on paper. Add one transistor.
Now the current depends on the voltages you are trying to find. Rewire the circuit and you need new equations.
A short switching event may also share the waveform with a long, slow discharge.
How much of this work can a program take over? That question shaped the history of circuit simulation.

**How are SPICE and Spectre related?** Berkeley produced two strands of research. SPICE aimed at general IC analysis.
The research program Spectre tackled steady state in microwave circuits. Cadence Spectre grew out of that second
line of work and also drew on numerical methods from SPICE, implemented afresh.
[Ken Kundert’s account in Chapter 1, section 1.1][chapter] explains where the two histories meet.

This timeline shows the main events covered here. Each section gives the sources.

![A timeline from 1950 to 2020 in six lanes: before SPICE, Berkeley SPICE, Spectre, numerical methods, industry and standards, and open source. At Berkeley, CANCER, SPICE, SPICE2 and SPICE3 follow one another from 1969 to 1989. The Spectre lane runs from the 1986 paper to Spectre X in 2019.](figures/history-overview.svg)

[Before SPICE](#early) · [Berkeley timeline](#berkeley) · [Circuit equations and Gear methods](#gear) ·
[The Spectre family](#spectre) · [Commercial development](#industry) · [Books and papers](#reading)

<a id="early"></a>

## From solving equations to entering circuits

In the early 1950s, researchers programmed a relay computer to solve the simultaneous equations
of a linear network in sinusoidal steady state. Repeated solutions let engineers vary component values
and investigate how parasitic elements affected a design. Donald O. Pederson describes these early
problems in his [1984 historical review][pederson].

By the 1960s, programs such as IBM’s ECAP and SCEPTRE let engineers describe circuit elements and connections.
The earlier SCEPTRE and Berkeley’s later [Spectre](#spectre) are distinct programs.
At Berkeley, BIAS addressed the DC bias of transistor circuits. Consider a diode. Start with a voltage estimate,
calculate the current and its slope there, solve the linearized circuit and update the voltage. Repeating this
process to find the operating point is Newton’s method. [Pederson’s review][pederson] ·
[Follow a diode through Newton iteration in kirimaspice](SOLVER_ALGORITHMS.md#add-a-diode-and-solve-with-newtons-method)

Building semiconductor models into the program was another turning point. A designer could specify a device,
its connections and a set of parameters. This spared each user the task of writing a transistor routine.
[Laurence W. Nagel recalls][nagel] how CANCER followed BIAS, SLIC and TIME at Berkeley,
combining built-in models, sparse linear algebra and implicit time integration.

<a id="berkeley"></a>

## When did Berkeley SPICE begin?

**1971 marks limited distribution, 1972 the public release and 1973 the first public conference presentation.**
The distinction comes from [Nagel’s recollections][nagel], his [50th anniversary talk abstract][fifty]
and T. M. Kelessoglou’s [UCB/ERL M90/112, Appendix A, printed pages 103–104][history].

![Limited distribution in autumn 1971, public release in May 1972 and the first conference presentation in April 1973, marked on an axis from 1969 to 1990. Below it the periods of CANCER, SPICE, SPICE2 and SPICE3 form a staircase.](figures/history-berkeley.svg)

The table gives the details and the sources.

| Date | Development and distribution |
| --- | --- |
| Academic year 1969–70 | Students in Ronald A. Rohrer’s class developed CANCER. DC and AC analysis came first. By autumn 1970 Nagel had added nonlinear transient analysis. [Nagel and Rohrer’s 1971 paper][cancer] |
| 1971 | Nagel began work on SPICE under Donald O. Pederson. A small group received the program that autumn. [Nagel’s account][nagel] |
| May 1972 | The first public release in [Berkeley’s chronology][history]. Source availability helped other groups port and extend the program. [Kundert’s history][chapter] |
| April 1973 | Pederson [presented SPICE at the Midwest Symposium on Circuit Theory on April 12][nagel]. That month Nagel and Pederson described SPICE in [UCB/ERL M382][spice1]. The name expands to *Simulation Program with Integrated Circuit Emphasis*. The program included models for diodes, BJTs, JFETs and MOSFETs. |
| 1975 | Nagel’s [SPICE2 report M520][spice2] appeared in May and SPICE2A.1 followed in July. The report examined how to formulate equations, iterate to a solution and decide when to change the time step. [Release history][history] |
| 1980–83 | Release 2F ran under Unix on a VAX. Release 2G.0 included source stepping. The final public FORTRAN release, 2G.6, followed in 1983. Ellis Cohen played a central role in developing the 2 series. [Chronology][history] · [Nagel’s account][nagel] |
| 1983–89 | Thomas Quarles prototyped SPICE3 in RATFOR in December 1983. The move to a modular design in C made adding devices and analyses easier. Quarles wrote the core and Wayne Christopher developed Nutmeg for interaction and postprocessing. Release 3a1 appeared in March 1985 and 3c1 in April 1989. [Chronology][history] · [SPICE3 implementation guide M89/44][spice3] |

As SPICE spread, groups extended the same basic notation with different model parameters and control commands.
When moving a circuit today, check separately that the file parses, the intended models are selected
and the analysis conditions agree. See [Moving from ngspice](PORTING.md) for examples.

<a id="gear"></a>

## Choosing the equations and advancing time

Much of the research on circuit equations and time integration dates from the years in which Berkeley developed CANCER and SPICE.

![A timeline from 1950 to 1977. Time integration: early work on BDFs in 1952, Gear in 1967 and 1971, Shichman in 1970. Circuit equations: the sparse tableau in 1971, ASTAP in 1973 and modified nodal analysis in 1975. The lowest lane shows the periods of CANCER, SPICE and SPICE2.](figures/history-methods.svg)

### Why add a voltage source’s current to the unknowns?

A resistor’s terminal voltages determine its current. An ideal voltage source specifies the voltage difference
across its terminals, while the surrounding circuit determines its current. Add the current to the unknowns
and the specified voltage difference to the equations. This is the starting point for modified nodal analysis (MNA).
Most nodes connect directly to only a few others. Many matrix entries are consequently zero, making sparse
linear solvers important.

The [1971 sparse tableau paper by Hachtel, Brayton and Gustavson][tableau] explicitly represents branch
voltages, branch currents and network connections. Read the [1973 paper on IBM’s ASTAP][astap] alongside
[Ho, Ruehli and Brennan’s 1975 MNA paper][mna] to see how the choice of variables changes the matrix.
From [Nagel’s M520, section 3.7][mna520], follow the [three equations in kirimaspice](SOLVER_ALGORITHMS.md#turn-the-circuit-into-three-equations)
to see how schematic connections become rows of a linear system.

### How Gear methods entered circuit simulation

The current through a capacitor depends on a voltage derivative. The equation for an ideal voltage source
constrains voltages directly at each instant. A system combining derivatives with algebraic constraints is a
**differential-algebraic equation (DAE)**. Another difficulty arises when a rapidly decaying mode forces an
integrator to take tiny steps for stability even while the response of interest changes slowly.
This is **stiffness**. One term describes the form of the equations, the other a difficulty in integrating them.
[Gear on DAEs][geardae] · [Multistep methods for stiff problems][hairer]

Backward differentiation formulas (BDFs) have a precedent in [Curtiss and Hirschfelder’s work in 1952][curtiss].
C. William Gear studied [multistep methods][gear67] and [automatic integration][gearauto] and published his
[book on initial value problems][gearbook] in 1971. In [M520, section 6.11, p. 186][gear2sec], Nagel credits
[Shichman’s 1970 paper][shichman] with the first reported use of Gear’s second-order method in a circuit simulator.
Gear later wrote a short [account of BDFs and their history][bdf].

For example, let $v$ be the voltage across a capacitor and $h$ a constant time step.
The [second-order BDF in M520, Table 6.1][tab61] approximates the current by

$$
i_{n+1} \approx C\,\frac{3v_{n+1}-4v_n+v_{n-1}}{2h}.
$$

The coefficient $3C/(2h)$ of the unknown voltage goes into the matrix. The terms from the two known voltages
can move to the right-hand side. This is where the integration formula becomes a circuit equation.
At startup the history is incomplete, and with unequal steps the coefficients change.
[Deriving the coefficients](SOLVER_ALGORITHMS.md#where-the-bdf-coefficients-come-from) ·
[Choosing an integration method](TRANSIENT_ANALYSIS.md#integration-methods)

### Check a discharge against the exact solution

The [discharge example](../examples/rc_discharge.sp) starts a 1 µF capacitor at 1 V and discharges it
through 1 kΩ. The time constant is 1 ms. From the repository root, run these commands and read the last
`v(out)` sample in each raw file.

```sh
build/kirimaspice --set METHOD=trap --raw-out trap.raw examples/rc_discharge.sp
build/kirimaspice --set METHOD=gear2 --raw-out gear2.raw examples/rc_discharge.sp
```

At 1 ms the exact voltage is $e^{-1}$ V, about 0.367879 V. Add `--set TSTEP=5u` to each command to halve
the step. The table shows the final voltage and its absolute error against the unrounded solution
(kirimaspice `957ba07a`, macOS arm64, GCC 16.2.0). Each error is about a quarter of its previous value.

| Step | Trapezoidal | Absolute error | Gear 2 | Absolute error |
| ---: | ---: | ---: | ---: | ---: |
| 10 µs | 0.367895 V | 15.24 µV | 0.367913 V | 33.82 µV |
| 5 µs | 0.367883 V | 3.82 µV | 0.367888 V | 8.44 µV |

What changes when the circuit has widely separated time constants? A component with time constant $\tau$
much shorter than the step $h$ should almost disappear in one step. The trapezoidal multiplier
$(2\tau-h)/(2\tau+h)$ approaches $-1$, leaving a numerical oscillation that changes sign on every step.
Gear 2 strongly damps this fast component, one reason designers choose it for stiff problems.
Vary the step to check for unwanted damping of the waveform of interest.
See [Stiffness and numerical stability](SOLVER_ALGORITHMS.md#stiffness-and-numerical-stability).

<a id="spectre"></a>

## How are SPICE and Spectre related?

Solid arrows show the development of programs and research projects. The dashed arrow indicates the influence of
numerical methods. The diagram makes no claims about how much code is shared or which input files are compatible.

![Solid arrows lead from CANCER to Berkeley SPICE, SPICE2, SPICE3 and ngspice, from Berkeley Spectre, which uses harmonic balance, to HP MNS and Cadence Spectre, and from Cadence Spectre to SpectreRF. A dashed arrow from SPICE2 to Cadence Spectre stands for the numerical methods of SPICE, implemented afresh.](figures/history-lineage.svg)

### Two questions at the same university

Transient analysis follows a waveform from the moment a switch closes. In a nonlinear circuit such as a mixer,
a designer may want the frequencies present in steady state when two inputs interact. For example,
multiplying sinusoids at 1 GHz and 999 MHz gives a difference at 1 MHz and a sum at 1.999 GHz.
In the time it takes to observe one cycle at the difference frequency, the faster input completes 1,000 cycles.

**Harmonic balance** takes the Fourier coefficients of a steady waveform as unknowns and enforces the
circuit equations at each frequency. This allows nonlinear mixing. Ordinary small-signal AC analysis
linearizes the circuit about a fixed operating point. [Kundert and Alberto Sangiovanni-Vincentelli’s 1986 paper][hb]
and [Kundert’s 1989 doctoral work, M89/63][kthesis] document this research and Berkeley Spectre.

### Berkeley Spectre, HP MNS and Cadence Spectre

[According to Kundert (section 1.1, pp. 2–3)][chapter], the research program developed in two directions.
At Hewlett-Packard it became the Microwave Nonlinear Simulator (MNS). At Cadence it evolved into Spectre,
with an emphasis on transient analysis. Kundert describes choosing standard SPICE numerical algorithms
and implementing them afresh at Cadence. Labeling Cadence Spectre as the next release of Berkeley SPICE3
would obscure both the microwave research and the new implementation. The [Computer History Museum’s profile][chm]
dates his time at Cadence to 1989–2005, when he led development of the Spectre family.

### Finding steady state directly in the time domain

For a circuit driven with period $T$, let $F_T(x)$ be the state reached after one period from an initial state $x$.
One can solve $F_T(x)-x=0$. This is **shooting**. Its unknowns describe the state at the start of the period.
In harmonic balance the unknowns describe the frequency components.
[A 1995 paper by Telichevesky, Kundert and White][krylov] brought Krylov subspace methods to large
steady-state problems. [Kundert’s lecture notes][rftalk] date the release of SpectreRF to 1996.
His [1999 tutorial on RF simulation][rf] organizes the analyses by the questions a designer can ask.

Try [`.PSS` in kirimaspice](PERIODIC_ANALYSIS.md) on a driven circuit of known period.
Compare the [first and steady periods](PERIODIC_ANALYSIS.md#first-period) of the [RC example](../examples/periodic_rc.sp).
This illustrates the distinction between following power-up and finding a repeating state.
The example covers this one periodicity condition within the wider field of RF analysis.

<a id="industry"></a>

## How commercial development broadened the applications

Different design tasks placed new demands on the programs distributed by universities.
The milestones below come from published histories, standards records and product announcements.

| Period | Design problem and development |
| --- | --- |
| HSPICE in the 1980s | Meta-Software commercialized a simulator based on Berkeley SPICE. HSPICE later became part of Synopsys. Alongside transistor-level verification, designers characterized standard cells by varying loads and input transition times to build timing libraries for digital design. [Synopsys history][hspice] |
| PSpice in the 1980s | MicroSim brought simulation to personal computers. Designers could iterate between schematic entry, simulation and waveform viewing at their desks. MicroSim merged with OrCAD, which Cadence later acquired. [ROHM history][pspice] |
| RF design in the 1990s | Designers needed steady responses of circuits such as mixers and the small-signal response around a periodically varying operating point. SpectreRF grew out of this work. [Kundert’s tutorial][rf] |
| Model standardization in 1996 | SEMATECH adopted Berkeley’s BSIM3v3 MOSFET model as an industry standard. The circuit solver, the equations describing a device and the parameters for a manufacturing process each serve a distinct purpose. [Berkeley BSIM group][bsim] |
| Large circuits from 1999 through the 2000s | Nassda released HSIM in July 1999. Demand for transistor-level analysis of large memories and entire chips drove FastSPICE development. The 2007 Synopsys Discovery AMS announcement describes HSIM, NanoSim and integration with digital verification. [Nassda annual report][hsim] · [Synopsys announcement][ams] |
| Parallel simulation in 2019 | Cadence announced Spectre X, a massively parallel circuit simulator. Parallelizing one large analog analysis poses a different problem from distributing many independent design conditions across workers. [Cadence Q2 2019 announcement][spectrex] |

Standardization took several forms. **BSIM** is a family of compact models for device characteristics.
**Verilog-A** is a language for describing analog models. **OSDI** is an interface between a compiled model and a simulator.
See [Accellera’s Verilog-AMS standards][verilog] and the [voltage divider using experimental OSDI 0.5 support in kirimaspice](notes/verilog-a-osdi-plan.md#run).

### Two paths in open-source simulation

[ngspice][ng] grew from Spice3f5, XSPICE and CIDER. Sandia began work on [Xyce][xyce] in 1999 as an
independently developed SPICE-compatible simulator for large parallel computers.
It helps to ask four questions about the name SPICE. Where did the code come from? Which input dialect
does it accept? What models does it include? Which numerical methods does it use?
For kirimaspice, see [Netlist conventions](spec/NETLIST_CONVENTIONS.md), [Device models](DEVICE_MODELS.md)
and [How the circuit solver works](SOLVER_ALGORITHMS.md).

<a id="reading"></a>

## Books and papers

For a first pass, start with Pederson for history, Gear and Nagel for time integration, or Kundert for RF. The links lead to publisher records, DOIs or university archives. Some full texts require library access.

<a id="books"></a>

### Six books and where to start

- C. William Gear, *[Numerical Initial Value Problems in Ordinary Differential Equations][gearbook]*. Prentice-Hall, 1971. ISBN 0-13-626606-1.
  Start with stability of multistep methods and the choice of step size and order. Follow with [M520, sections 6.10–6.11][spice2pdf] for the circuit application.
- Andrei Vladimirescu, *[The SPICE Book][vlad]*. Wiley, 1994.
  Read from the circuit designer’s side. How do you express a circuit and ask for the analysis you need?
- Kenneth S. Kundert, *[The Designer’s Guide to SPICE and Spectre][guide]*. Kluwer, 1995 (original edition).
  Start with [Chapter 1, section 1.1][chapter] for the history, then read about the numerical difficulties behind a simulation.
- Farid N. Najm, *[Circuit Simulation][najm]*. Wiley, 2010.
  Follow a circuit from formulation through linear and nonlinear solution to transient analysis. Section 3.5 covers sparse matrices.
- Ernst Hairer and Gerhard Wanner, *[Solving Ordinary Differential Equations II: Stiff and Differential-Algebraic Problems][hairer]*. 2nd ed., Springer, 1996.
  Chapter V explains the stability of multistep methods on stiff problems. Continue to the treatment of DAEs.
- Kenneth S. Kundert, Jacob K. White and Alberto Sangiovanni-Vincentelli, *[Steady-State Methods for Simulating Analog and Microwave Circuits][ssbook]*. Kluwer, 1990.
  Compare the unknowns and convergence conditions of time-domain and frequency-domain steady-state methods.

<a id="papers"></a>

### Selected papers and reports

#### History, circuit equations and sparse solvers

- D. O. Pederson, [A Historical Review of Circuit Simulation][pederson]. IEEE Trans. Circuits Syst. 31, 103–111 (1984).
  Start here for the programs and engineering problems that preceded SPICE.
- L. W. Nagel and R. A. Rohrer, [Computer Analysis of Nonlinear Circuits, Excluding Radiation (CANCER)][cancer]. IEEE J. Solid-State Circuits 6, 166–182 (1971).
  Compare the analyses and device models with [the 1973 SPICE report][spice1].
- L. W. Nagel, [SPICE2: A Computer Program to Simulate Semiconductor Circuits][spice2]. UC Berkeley, ERL-M520 (1975).
  Read section 3.7 on formulation and Chapter 6 on time integration. For the next generation see [The SPICE3 Implementation Guide][spice3].
- C.-W. Ho, A. E. Ruehli and P. A. Brennan, [The Modified Nodal Approach to Network Analysis][mna]. IEEE Trans. Circuits Syst. 22, 504–509 (1975).
  Track which branch currents are retained in addition to node voltages.
- T. A. Davis and E. Palamadai Natarajan, [Algorithm 907: KLU, A Direct Sparse Solver for Circuit Simulation Problems][klu]. ACM Trans. Math. Softw. 37(3) (2010).
  Connect the structure of a circuit matrix with the choice of sparse factorization.

#### Stiff equations, automatic integration and DAEs

- C. F. Curtiss and J. O. Hirschfelder, [Integration of Stiff Equations][curtiss]. PNAS 38, 235–243 (1952).
  Read alongside [Gear’s 2007 review][bdf] for the early history of BDFs.
- C. W. Gear, [The Numerical Integration of Ordinary Differential Equations][gear67]. Math. Comp. 21, 146–156 (1967).
  Study how to represent the history needed by a multistep method.
- H. Shichman, [Integration System of a Nonlinear Transient Network-Analysis Program][shichman]. IEEE Trans. Circuit Theory 17, 378–386 (1970).
  See how integration and step control fit into a nonlinear circuit analysis.
- C. W. Gear, [The Automatic Integration of Ordinary Differential Equations][gearauto]. Commun. ACM 14, 176–179 (1971).
  Follow the decisions an automatic integrator makes about step size and order.
- C. W. Gear, [Simultaneous Numerical Solution of Differential-Algebraic Equations][geardae]. IEEE Trans. Circuit Theory 18, 89–95 (1971).
  See how to handle derivatives and algebraic constraints in one solve.

#### Steady state and radio frequency circuits

- K. S. Kundert and A. Sangiovanni-Vincentelli, [Simulation of Nonlinear Circuits in the Frequency Domain][hb]. IEEE Trans. CAD 5, 521–535 (1986).
  Follow the construction of a nonlinear system in the frequency domain.
- R. Telichevesky, K. S. Kundert and J. K. White, [Efficient Steady-State Analysis Based on Matrix-Free Krylov-Subspace Methods][krylov]. DAC, 480–484 (1995).
  Ask how to perform an iteration without forming the full matrix of sensitivities over a period.
- K. S. Kundert, [Introduction to RF Simulation and Its Application][rf]. IEEE J. Solid-State Circuits 34, 1298–1319 (1999).
  Choose an analysis for problems such as frequency conversion in mixers.

[pederson]: https://doi.org/10.1109/TCS.1984.1085422
[nagel]: https://www.omega-enterprises.net/The%20Origins%20of%20SPICE.html
[fifty]: https://resourcecenter.cas.ieee.org/conferences/mwscas-2023/cas2023mwscas0010
[cancer]: https://doi.org/10.1109/JSSC.1971.1050166
[history]: https://digicoll.lib.berkeley.edu/nanna/record/137677/files/ERL-90-112.pdf?registerDownload=1&version=1&withMetadata=0&withWatermark=0#page=115
[spice1]: https://www2.eecs.berkeley.edu/Pubs/TechRpts/1973/22871.html
[spice2]: https://www2.eecs.berkeley.edu/Pubs/TechRpts/1975/9602.html
[mna520]: https://www2.eecs.berkeley.edu/Pubs/TechRpts/1975/ERL-520.pdf#page=75
[spice2pdf]: https://www2.eecs.berkeley.edu/Pubs/TechRpts/1975/ERL-520.pdf#page=193
[tab61]: https://www2.eecs.berkeley.edu/Pubs/TechRpts/1975/ERL-520.pdf#page=197
[gear2sec]: https://www2.eecs.berkeley.edu/Pubs/TechRpts/1975/ERL-520.pdf#page=199
[spice3]: https://www2.eecs.berkeley.edu/Pubs/TechRpts/1989/1218.html
[tableau]: https://doi.org/10.1109/TCT.1971.1083223
[astap]: https://doi.org/10.1109/TCT.1973.1083755
[mna]: https://doi.org/10.1109/TCS.1975.1084079
[curtiss]: https://doi.org/10.1073/pnas.38.3.235
[bdf]: https://doi.org/10.4249/scholarpedia.3162
[gear67]: https://doi.org/10.1090/S0025-5718-1967-0225494-5
[gearbook]: https://books.google.com/books?id=e9QQAQAAIAAJ
[gearauto]: https://doi.org/10.1145/362566.362571
[geardae]: https://doi.org/10.1109/TCT.1971.1083221
[shichman]: https://doi.org/10.1109/TCT.1970.1083133
[hairer]: https://doi.org/10.1007/978-3-642-05221-7
[klu]: https://doi.org/10.1145/1824801.1824814
[hb]: https://doi.org/10.1109/TCAD.1986.1270223
[kthesis]: https://www2.eecs.berkeley.edu/Pubs/TechRpts/1989/1243.html
[ssbook]: https://doi.org/10.1007/978-1-4757-2081-5
[guide]: https://doi.org/10.1007/b101824
[chapter]: https://designers-guide.org/analysis/dg-spice/ch1.pdf
[chm]: https://computerhistory.org/profile/ken-kundert/
[krylov]: https://doi.org/10.1145/217474.217574
[rf]: https://doi.org/10.1109/4.782091
[rftalk]: https://kenkundert.com/docs/rfic05-handout.pdf#page=1
[hspice]: https://www.synopsys.com/blogs/chip-design/celebrating-40-years-of-hspice.html
[pspice]: https://techweb.rohm.com/product/circuit-design/simulation/7688/
[bsim]: https://bsim.berkeley.edu/models/bsim3/
[hsim]: https://www.sec.gov/Archives/edgar/data/1157624/000101287002004740/d10k.htm
[ams]: https://news.synopsys.com/home?item=122789
[spectrex]: https://www.sec.gov/Archives/edgar/data/813672/000081367219000020/cdns7222019ex9901.htm
[verilog]: https://www.accellera.org/downloads/standards/v-ams
[ng]: https://ngspice.sourceforge.io/presentation.html
[xyce]: https://xyce.sandia.gov/about-xyce/
[vlad]: https://www.wiley.com/en-gb/the-spice-book-p-9780471609261
[najm]: https://doi.org/10.1002/9780470561218

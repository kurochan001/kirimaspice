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

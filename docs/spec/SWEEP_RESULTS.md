# Sweep results and solver reuse

[日本語](SWEEP_RESULTS.ja.md) · The English version takes precedence.

For a DC or transient sweep, `all_converged()` requires a successful
run and success at every point. DC source and parameter sweeps require
at least one point. An empty temperature list requests no work, as in
`TemperatureSweepTest.EmptyTemperatureList`. It succeeds with zero points
and no cached branch current. A failure at a point may leave
diagnostic records. Only use values from successful points.

Start each sweep with fresh output. After a failed DC analysis or
sweep, `get_branch_current` must not expose a solution from an earlier
run or an intermediate point. Restore temporary changes to the source
and temperature, including when evaluation throws. A subsequent valid
run on the same solver must give the same result as a fresh one.

Validate the entire list of `solve_temp_sweep` before starting the first
point. Require each temperature
to be finite and positive in kelvin. One point is valid. Invalid lists
give `NUMERICAL_ERROR` and an empty result. The same physical bound
applies to temperatures given in degrees Celsius by `.TEMP` and
`.OPTIONS TEMP`. A temperature at or below absolute zero gives exit
code 2. Missing and nonnumeric option values follow the usual warning
and ignore rule of `.OPTIONS`.

A 2 V source in parallel with a 1 kΩ resistor draws −2 mA into the
source. A subsequent sweep of a missing source has no branch current.
A fresh sweep at 1 V gives −1 mA, and solving the original circuit
again gives −2 mA. Check both current and voltage to within 1e−12 in SI units.

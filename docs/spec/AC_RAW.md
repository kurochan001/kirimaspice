# AC analysis in raw output

[日本語](AC_RAW.ja.md) · The English version takes precedence.

For `--raw-out` and `--raw-binary-out`, append one `AC Analysis` plot
per successful AC sweep in execution order. Keep the AC CSV output
unchanged. Keep HDF5 1.0 limited to the supported real plots.

Use the complex representation of the `write` command. First write
frequency in Hz with zero imaginary part. Then write the selected node
voltages in volts and branch currents in amperes in circuit order.
Apply the same `.SAVE` and `.PROBE` selection as `write all` in AC.
Omit operating values of devices. With no signals selected keep the
frequency column alone. Write each complex value as real,imaginary in
ASCII and as two consecutive native-endian binary64 values in binary.

In run control, report the zero-based binary plot index on AC start and
completion, and the frequency count on completion. Later plots must
account for all preceding AC sweeps. Preserve existing point counts
and signal selection for real analyses.

Check a 1 kΩ, 1 µF low-pass filter driven by a 1 V AC source. At
`1 / (2 π R C)` the output is `0.5 - 0.5j` V and the source current
is `-0.5 - 0.5j` mA, positive into the source. Use 1e-10 V and 1e-13 A
absolute tolerance in each component. Verify multiple sweeps, mixed
real and complex plots, empty selection and the execution order.

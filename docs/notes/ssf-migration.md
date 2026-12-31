# Removing SSF output and migrating existing runs

[日本語](ssf-migration.ja.md) · [Save the results](../USER_MANUAL.md#save-the-results) · [HDF5 output](hdf5-output.md)

**Upgrading from v0.0.5 to v0.0.6.** The simulator no longer writes SSF files.
The published v0.0.5 release and existing files are unchanged. Migration can proceed independently of HDF5.

## Changing a command

| Goal | Options in v0.0.6 |
|---|---|
| Save operating points, DC sweeps, AC, transients, periodic steady state and noise | `--raw-binary-out waves.raw` |
| Inspect waveforms as text | `--raw-out waves.raw` |
| Set a base name for AC, distortion and Monte Carlo CSV or Touchstone | `-o waves` |
| Keep both waveforms and a CSV base name | `--raw-binary-out waves.raw -o waves` |

The old `-o waves.ssf` argument no longer saves waveforms. The path without its last extension sets
the base name of derived files. A `.ssf` path passed to `-o` without a raw option triggers a warning.
An existing SSF file can belong to an earlier run.

```sh
# Transient waveforms
build/kirimaspice --raw-binary-out waves.raw examples/rc_step.sp
# Save complex AC values in ac.raw alongside waves_ac.csv
build/kirimaspice -o waves --raw-out ac.raw examples/rc_lowpass_ac.sp
```

Legacy SSF can round −50 pA to 0 A and collapse times less than 1 ns apart.
Keep existing data. For full precision repeat the analysis using the original netlist, models and settings,
and save raw under a new name. Changing a file extension cannot convert the data.
There is no SSF reader or automatic converter.

## Migration checklist

1. **Simulator.** The SSF writer, public header, build targets, dedicated tests and Zstandard dependency
   were removed together. C++ users of `SSFWriter` must adapt calls to the `RawBinaryWriter` API.
   Tests still cover `.SAVE` selection, `.STEP` and `.TEMP` outputs, multiple analyses, WAV and control mode.
2. **Extension.** The current kirimasim-vscode arguments `--raw-binary-out=waves.raw -o waves.ssf`
   still produce `waves.raw` and any applicable files such as `waves_ac.csv`. The viewer uses raw.
   These arguments can remain while supporting older versions. Passing `-o waves` to an older binary
   can create an SSF file named `waves`. Check supported versions and the validation of historical run records
   before changing this argument.
3. **Before release.** Check the two examples, legacy arguments, preservation of existing files, signal filtering,
   descending and nested DC sweeps, parameter and temperature sweeps, and pause and resume in control mode.
   Check help and both languages of the documentation. Record local and GitHub CI results.
   Build [v0.0.5](https://github.com/kurochan001/kirimaspice/releases/tag/v0.0.5) from source to reproduce prior behavior.
4. **Optional HDF5 output.** For archiving long traces see [HDF5](hdf5-output.md).
   Continue using binary raw for live display.

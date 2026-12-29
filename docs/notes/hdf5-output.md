# HDF5 output proposal 1.0

[日本語](hdf5-output.ja.md) · [Moving from SSF](ssf-migration.md) · [Development plan](status-plan.md#hdf5)

**Draft · 2026-12-29 · Awaiting approval and implementation.** The English version takes precedence.
The options below are unavailable today. This proposal defines the kirimaspice layout within the
[open HDF5 format](https://www.ogc.org/standards/hdf5/). Its identifier and layout differ from the
`plot0000` prototype.

## 1. Scope and invocation

```sh
# Proposed invocation
kirimaspice --raw-binary-out waves.raw --hdf5-out waves.h5 examples/rc_step.sp
```

- Default `KIRIMASPICE_WITH_HDF5` to `OFF`. Only when enabled, find the system HDF5 C library
  and check that it can write losslessly with Shuffle and DEFLATE. Do not download dependencies automatically.
- Accept `--hdf5-out PATH` or `--hdf5-out=PATH` once per batch invocation. Write one file at the exact path.
  Omitting the option preserves current outputs. The `-o` path supplies the CSV and Touchstone base name.
- Keep binary raw for live display and `--control=stdio`. Reject the combination with control mode in 1.0.
  Reject use on a disabled build, duplicate options, empty paths, collisions with inputs or other outputs,
  and existing destinations before writing.
- Cover the plots supported by binary raw for operating points, DC sweeps, transients and noise.
  If there are no eligible analyses, explain why and exit 2. In mixed runs store only eligible plots.
  Keep current CSV or JSON output for AC, distortion, Monte Carlo statistics and measures.
  Complex plots, the interactive shell, `write` command output and concurrent readers are outside version 1.0.

## 2. File structure

Attribute and dataset names are case-sensitive. Use UTF-8 strings, unsigned little-endian integers
and little-endian IEEE 754 binary64 real values. Preserve the recorded precision of every value including time.
Do not resample the data.

| Location | Required content |
|---|---|
| Root attributes | `format="kirimaspice.waveforms"`, `schema_major=1` and `schema_minor=0` (uint16 each), `generator` (product and version), `plot_count` (uint64) |
| `/plots/0` through `/plots/N-1` | Groups in execution order, decimal indices without leading zeros, `N=plot_count`. Iterate numerically |
| Plot attributes | `kind` and `title` (strings), `run_index` (uint64, zero-based execution number), `temperature_C` (real), `axis_count` (uint16) |
| `values` in each plot | Shape `[C,P]`. First `axis_count` rows are axes, then signal rows. `P` is the point count, `C` counts axes and signals together |
| `names`, `quantities`, `units` | Three string arrays of length `C`. The row index identifies each entry. Keep signal names out of object paths |

For `.STEP PARAM` add both `step_name` (string) and `step_value` (real) as plot attributes.
Assign consecutive run indices to successive executions under `.STEP`, `.TEMP` and `reset`.
Several analyses within one execution share an index. Use the same signal naming, order,
`.SAVE` and `.PROBE` processing as raw. Retain plots that have only axes.

| `kind` | Axes | Recording rule |
|---|---|---|
| `op` | None | One point |
| `dc` | One or two | Inner sweep then outer. Keep both actual coordinates at each point, including descending sweeps, repeats and nesting |
| `tran` | `time` in seconds | Keep accepted, recorded times in order. Exclude rejected trials |
| `noise_density` | `frequency` in Hz | Output and input-referred noise, independent of `.SAVE` |
| `noise_total` | None | One point with the integrals of the immediately preceding noise spectrum, independent of `.SAVE` |

Use quantities such as `time`, `voltage`, `current` and `frequency`. Units include `s`, `V`, `A`, `Hz`,
`S`, `F`, `V/sqrt(Hz)` and `A/sqrt(Hz)`. Use `1` for dimensionless values and an empty string for an unknown unit.

## 3. Compression, compatibility and failure

- Compress rows of `values` independently. The recommended layout uses `[1,min(P,4096)]` chunks with
  Shuffle followed by DEFLATE level 1. Store empty arrays uncompressed. Readers must not assume a chunk length or
  compression level. [HDF5 filters](https://support.hdfgroup.org/documentation/hdf5/latest/_h5_z__u_g.html)
- Readers verify the identifier, major version, point counts and array shapes. Reject an unknown major version.
  Additional optional attributes in the same major version may be ignored. Change the major version for
  a change to required fields or the meaning of a row.
- Close a temporary file in the destination directory before publishing it at an unused final name.
  Never replace another file. Exit 2 on I/O failure and preserve existing exit codes on analysis failure.
  Leave no incomplete file under the requested name. On error clean up only the temporary file created by this writer.
  Preserve existing raw and JSON behavior.

## 4. Acceptance

1. Test enabled and disabled builds, including a disabled build without HDF5 installed.
2. Use an independent reader to compare every axis and signal bit for bit with binary raw. Include −50 pA,
   0.3 ns intervals, adaptive steps, descending and nested DC sweeps, temperature lists, parameter sweeps,
   signal selection and both noise plots.
3. Exercise reads across chunk boundaries, write failures, file collisions, unknown major versions and missing arrays.
4. With identical circuits and signals, measure file size, write time, reading 1,024 samples of one signal plus time,
   and peak memory. The Python prototype used 9.34 MB for the 18-signal buck converter compared with 14.60 MB
   for raw. Small circuits can grow. These measurements do not set acceptance thresholds.

The specification, dependency, existing tests and CI changes each require approval before implementation.

# HDF5 waveform format 1.0

[日本語](hdf5-output.ja.md) · [Moving from SSF](ssf-migration.md) · [Development plan](status-plan.md#hdf5)

**Development builds · 2026-12-30.** The English version takes precedence.
This optional output compresses long recordings by signal. It is off by default.
Keep binary raw for live display and `.PSS`. The layout below uses the
[open HDF5 format](https://www.ogc.org/standards/hdf5/). Its identifier and layout differ from the
`plot0000` prototype.

## 1. Scope and invocation

```sh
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

### Enable and read an archive

Provide the HDF5 C library and headers. Set `HDF5_ROOT` to the installation
prefix if it is outside CMake's search path. The optional Python reader
also needs `h5py`. Use a fresh filename on a filesystem that supports hard links.

```sh
cmake -S . -B build-h5 -G Ninja -DCMAKE_BUILD_TYPE=Release -DKIRIMASPICE_WITH_HDF5=ON
cmake --build build-h5
build-h5/kirimaspice examples/buck_converter.sp --hdf5-out buck.h5
python3 tools/read_hdf5.py buck.h5
python3 tools/read_hdf5.py buck.h5 --plot 0 --signal 'v(out)' --start 4000 --count 1024
```

The first reader command lists plot indices, types, point counts and names.
The second writes CSV to standard output, taking time and V(out) from up to
1,024 points starting at zero-based index 4,000. It checks the required arrays
and the version before loading the selected rows and range.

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

## 4. Verification

Ran `ctest` with the option on and off. The following extra check uses h5py and NumPy.

```sh
python3 tests/scripts/test_cli_hdf5.py --binary build-h5/kirimaspice --enabled 1 --read-back
```

Compared all axes and signals bit for bit with binary raw for −50 pA,
0.3 ns steps, adaptive steps, descending and nested DC sweeps, temperatures,
parameter sweeps, `reset`, signal selection and both noise plots. Checked
reads across a 4,096-point boundary, an unknown major version, a missing array,
name collisions, failed analysis and short writes under a file size limit.

Measured on 2026-12-30 with macOS arm64, Apple Clang 21 Release, HDF5 1.14.6
and h5py 3.15.1. Write times and peak resident memory are medians of seven
alternating trials after one warm-up. Both writers received the same precomputed
waveforms. Peak memory includes those waveforms. Reads took time and V(out)
from open files using a memory map for raw and h5py for HDF5. The table gives
the median of 100 warm reads.

| Circuit | Format | Bytes | Write ms | Peak RSS bytes | Samples read | Read µs |
|---|---|---:|---:|---:|---:|---:|
| Buck, 18 signals, 96,082 points | raw | 14,604,984 | 4.94 | 35,225,600 | 1,024 | 4.00 |
| Buck | HDF5 | 9,360,121 | 105.44 | 40,583,168 | 1,024 | 5.29 |
| RC, 3 signals, 502 points | raw | 16,291 | 0.80 | 3,080,192 | 502 | 3.08 |
| RC | HDF5 | 23,553 | 1.35 | 6,897,664 | 502 | 3.79 |

The buck archive used about 36% less space. The short RC trace grew, and both
writes took longer. Use this option for storing long traces or selecting
signals in Python.

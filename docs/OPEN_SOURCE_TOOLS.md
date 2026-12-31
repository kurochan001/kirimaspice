# Open-source tools and their approved uses in kirimaspice

[日本語](OPEN_SOURCE_TOOLS.ja.md) · [Documentation guide](README.md) · [AI policy](../AI_POLICY.md)

**kirimaspice uses ngspice as its reference simulator for circuit calculations.**
Base [expected test values](DEVELOPMENT.md#expected-values-and-reference-data) on a model specification, an analytic solution or an ngspice run with its version recorded.
The tables give the approved uses of each tool. Version numbers identify recorded examples unless a minimum is stated.

## Circuit verification and integration

| Tool | Use in kirimaspice | Evidence and limits |
| --- | --- | --- |
| **ngspice** | Check operating points and waveforms, and generate reference data. | Record the version, netlist and run conditions. The [reference data](../validation/README.md) distinguishes the original runs from later checks, including the check with ngspice 47. |
| OpenVAF-Reloaded (`openvaf-r`) | Compile Verilog-A models for the experimental OSDI interface. | The [OSDI workflow](../.github/workflows/osdi.yml) uses v24.0.3mob. Load only [trusted native libraries](spec/OSDI.md). The BSIM-CMG comparison uses ngspice 47 as its reference. |
| kirimasim and kirimasim-ams | Run the digital side of a mixed-signal circuit and connect it to the kirimaspice C API through the VPI bridge. | [Mixed-signal guide](MIXED_SIGNAL.md) and [host checks](MIXED_SIGNAL.md#verification-results) with kirimasim `e8812898f6c5`. |
| Icarus Verilog | Check the timing of digital events and the analog values passed across the bridge with a second HDL host. | [Host checks with 13.0](MIXED_SIGNAL.md#verification-results). Both hosts use kirimaspice for the analog solution. |
| Surfer | View analog and digital signals together in an FST file. | [Waveform example with 0.7.0](notes/mixed-signal-cosim-plan.md). |
| kirimasim-vscode | Draw schematics from the JSON that `kirimaspice inspect` produces. | [Circuit inspection](INSPECT.md) runs no analysis. |

To check the stored RC low-pass response from the repository root with ngspice installed, run the following command.
It reports the ngspice version and compares the results in a temporary directory. The stored values stay unchanged.

```sh
python3 tools/check_references.py rc_lowpass_ac
```

## Development tools and libraries

These tools build, test or display results. Their output alone cannot establish a circuit's expected values.

| Tools or libraries | Use | Where to check |
| --- | --- | --- |
| Git, CMake, Ninja, GCC, Clang | Fetch dependencies and build. CMake 3.30+ for the default C++26 build, 3.25+ for C++23. | [Build instructions](../README.md#building) · [CI](../.github/workflows/ci.yml) |
| Python 3.12+, CTest, GoogleTest | Run the test suite and project checks. | [Test configuration](../tests/CMakeLists.txt) · [Local CI](../tools/local_ci.py) |
| AddressSanitizer, Google Benchmark | Check memory accesses in nightly tests and measure performance in separate benchmark builds. | [Nightly](../.github/workflows/nightly.yml) · [Benchmarks](DEVELOPMENT.md#benchmarks) |
| clang-format, Doxygen | Format source files and generate API documentation when Doxygen is available. | [Formatting rules](../.clang-format) · [CMake targets](../CMakeLists.txt) |
| SuiteSparse (KLU, BTF, AMD, COLAMD, SuiteSparse_config) | Solve sparse linear systems with the system libraries. Use KLU and BTF through their public APIs only. | [Build configuration](../CMakeLists.txt) · [Clean room](spec/AI_POLICY.md#clean-room) |
| PEGTL, ExprTk, Boost.Graph, NLopt | Parse netlists, evaluate expressions, represent circuits and optimize parameters. Keep `NLOPT_LUKSAN=OFF`. | [Architecture](ARCHITECTURE.md) · [Dependency versions](../THIRD_PARTY_NOTICES.md) |
| {fmt}, spdlog, nlohmann/json | Format text, log messages and handle JSON. | [Third-party notices](../THIRD_PARTY_NOTICES.md) |
| OpenMP, HDF5 C library | Use OpenMP for parallel execution when available. Enable HDF5 at build time to write waveform archives. | [Build configuration](../CMakeLists.txt) · [HDF5 output](notes/hdf5-output.md) |
| h5py, NumPy, pandas, Matplotlib | Read HDF5 archives, calculate waveform expressions, work with tables and plot signals. The packages needed depend on the feature. | [HDF5 reader](../tools/read_hdf5.py) · [Python tools](USER_MANUAL.md#use-the-python-tools) |

## Other tools and uses

If a tool or use is missing, you can [ask the maintainers](https://github.com/kurochan001/kirimaspice/issues/new/choose) whether it is suitable. Include the tool name, version and intended use.
A mention in a comparison table does not establish approval. The [commercial EDA policy](../AI_POLICY.md#use-of-commercial-simulators-and-other-commercial-eda-tools) applies throughout.

Permission to run a tool is separate from permission to read its source. Follow the [source rules](../CLAUDE.md#code-under-the-gpl-or-lgpl).
Check the license of each ngspice file before reading it. Do not read or port GPL or LGPL source for implementation.

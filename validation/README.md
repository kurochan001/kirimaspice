# Reference data

[日本語](README.ja.md) · This English text is the main version.

The files here and in `tests/validation/` hold results of ngspice that the
tests compare with. Each comes from a deck that is kept beside it.
`tools/check_references.py` runs the decks with the installed ngspice in a
temporary directory and compares:

```sh
python3 tools/check_references.py               # every file of the first table
python3 tools/check_references.py rlc_resonance # decks with this in their path
python3 tools/check_references.py --write NAME  # replace files that differ
```

On 2026-12-24 ngspice-47 (macOS, arm64) gave every file of the first table
again. "Difference" is the largest one found, relative to the largest value
of its column, and in volts for the meshes. Most files are older than
that run, and the version that first wrote them is not recorded; a comment
in `mosfet_2stage_amplifier_ac.cir` names ngspice-45.2 for its file. A
replaced file is a changed expected value: it goes in its own commit with
its reason ([rules](../docs/DEVELOPMENT.md#expected-values-and-reference-data)).

Most decks end with the command `wrdata`, which writes the reference file itself.
kirimaspice runs it too since v0.0.3. At the top of the source tree its result
would take the place of ngspice's: run a deck in another folder that has an
empty folder `validation/`.

| File | Deck | Difference | Read by |
| --- | --- | --- | --- |
| `rc_lowpass_ac_ngspice.csv` | `rc_lowpass_ac.cir` | none | `test_rc_ac_validation` |
| `rc_highpass_ac_`, `rlc_bandpass_ac_`, `rlc_bandstop_ac_ngspice.csv` | the same names with `.cir` | none | `test_filter_ac_validation` |
| `bjt_amplifier_ac_`, `mosfet_amplifier_ac_ngspice.csv` | the same names with `.cir` | none | `test_device_ac_validation` |
| `bjt_2stage_amplifier_ac_`, `bjt_darlington_ac_`, `mosfet_2stage_amplifier_ac_ngspice.csv` | the same names with `.cir` | none | `test_multistage_amplifier_ac_validation` |
| `diode_ac_ngspice.csv` | `tests/validation/diode_ac.cir` | 3·10<sup>−8</sup> | `test_device_ac_validation` |
| `diode_rectifier_ngspice.txt` | `diode_rectifier.cir` | 2·10<sup>−9</sup> | `test_transient_ngspice` |
| `bjt_amplifier_ngspice.txt` | `bjt_amplifier.cir` | 2·10<sup>−7</sup> | `test_transient_ngspice` |
| `rlc_resonance_ngspice_ref.txt` | `rlc_resonance_trap.cir` | 7·10<sup>−8</sup> | `test_rlc_high_q_final` |
| `rlc_resonance_bdf2_`, `rlc_resonance_bdf3_ngspice_ref.txt` | the same names with `.cir` | 7·10<sup>−8</sup> | `test_rlc_high_q_*`, `test_rlc_bdf*_qsweep` |
| `rlc_resonance_R5_bdf2_`, `rlc_resonance_R5_bdf3_ngspice_ref.txt` | the same names with `.cir` | 9·10<sup>−8</sup> | `test_rlc_bdf*_qsweep` |
| `rlc_resonance_R20_bdf2_`, `rlc_resonance_R20_bdf3_ngspice_ref.txt` | the same names with `.cir` | 3·10<sup>−6</sup> | `test_rlc_bdf*_qsweep` |
| `xfmr_step_ngspice.txt` | `xfmr_step.cir` | written by this run | `test_mutual_inductance` |
| `resistor_mesh_*_dc.csv` | `tests/validation/resistor_mesh_*.cir` | 5·10<sup>−7</sup> V | `test_large_scale_validation` |
| `tests/validation/results/tline_*_ngspice.txt` | `tests/validation/ngspice/tline_*.cir` | none | `test_tline_ngspice` |

The `bdf3` files are equal to the `bdf2` files, byte for byte, although their
decks ask for `maxord=3`: in these circuits ngspice-47 gives the same waveform
for both. They are therefore no reference for a third-order method.

`tools/check_references.py` does not run these:

| File | Made by | Version |
| --- | --- | --- |
| `bsim4_inv_chain_tran_ref.txt` | `scripts/generate_bsim4_tran_ref.py`, from `bsim4_inv_chain.cir` | ngspice-47 |
| `tests/validation/bsim4_temperature_refs.json` | `scripts/bench/generate_bsim4_temperature_refs.py` | ngspice-45.2 |
| values in `test_bsim4_comprehensive.cpp` | `bsim4_vdsat_branch.cir` | ngspice-45.2 and ngspice-47 |

The decks `rlc_resonance.cir` and `tests/validation/circuits/*.cir` have no
reference data; tests of the transient session and the solver read them.

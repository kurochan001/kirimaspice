#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""HDF5 command line and publication rules. Run --read-back with h5py as an independent check."""

import argparse
from pathlib import Path
import subprocess
import signal
import sys
import tempfile
import unittest

from test_raw_plots import plots

OP = """Resistive load
V1 n 0 1
R1 n 0 20g
"""
CIRCUIT = """Two swept sources
V1 a 0 DC 0 AC 1
V2 b 0 1
R1 a out 1k
R2 out b 2k
C1 out 0 1n
"""
ARCHIVE = "--hdf5-out=waves.h5"


class Files(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.work = Path(tmp.name)
        self.file = self.work / "waves.h5"

    def run_deck(self, deck, *args, code=0):
        (self.work / "deck.sp").write_text(deck + ".end\n")
        run = subprocess.run([BINARY, "deck.sp", "--log-level", "warning", *args], cwd=self.work,
                             stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=45)
        log = run.stdout + run.stderr
        self.assertEqual(run.returncode, code, log)
        self.assertEqual(list(self.work.glob(".kirimaspice-*.tmp")), [])
        return log


class CommandLine(Files):
    def test_build_option(self):
        if not ENABLED:
            self.assertIn("KIRIMASPICE_WITH_HDF5", self.run_deck(OP, ARCHIVE, code=2))
            self.assertFalse(self.file.exists())
            return
        self.run_deck(OP, "--hdf5-out", self.file.name)
        before = self.file.read_bytes()
        self.assertEqual(before[:8], b"\x89HDF\r\n\x1a\n")
        self.run_deck(OP, ARCHIVE, code=2)
        self.assertEqual(self.file.read_bytes(), before)

    def test_argument_errors_do_not_write(self):
        for args in [(ARCHIVE, ARCHIVE), ("--hdf5-out=",), (ARCHIVE, "--control=stdio"),
                     (ARCHIVE, "--raw-binary-out", "./waves.h5"), (ARCHIVE, "--result", self.file.name),
                     (ARCHIVE, "--raw-out", self.file.name), ("--hdf5-out", "missing/file.h5")]:
            with self.subTest(args=args):
                self.run_deck(OP, *args, code=2)
                self.assertFalse(self.file.exists())
        self.run_deck(OP, "--hdf5-out", "deck.sp", code=2)
        self.assertEqual((self.work / "deck.sp").read_text(), OP + ".end\n")


class Publication(Files):
    def test_failed_run_does_not_publish_its_successful_first_plot(self):
        deck = OP + ".op\n.options itl5=1\n.tran 1n 1u\n"
        self.run_deck(deck, ARCHIVE, code=1)
        self.assertFalse(self.file.exists())

    def test_ineligible_and_conflicting_outputs(self):
        ac = CIRCUIT + ".ac lin 3 1 10\n"
        self.assertIn("--hdf5-out", self.run_deck(ac, ARCHIVE, code=2))
        self.assertFalse(self.file.exists())
        self.run_deck(ac + ".op\n", "--hdf5-out", "other_ac.csv", "-o", "other", code=2)
        self.assertFalse((self.work / "other_ac.csv").exists())
        self.run_deck(OP + ".control\nop\nwrdata waves.h5 v(n)\n.endc\n", ARCHIVE, code=2)
        self.assertFalse(self.file.exists())

    @unittest.skipUnless(hasattr(signal, "SIGXFSZ"), "requires a POSIX file size limit")
    def test_short_write_during_creation_or_flush(self):
        import resource

        (self.work / "deck.sp").write_text(OP + ".tran 0.3n 1.8u\n.end\n")
        for limit in (1, 4096):
            def restrict_output():
                signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
                resource.setrlimit(resource.RLIMIT_FSIZE, (limit, limit))

            with self.subTest(bytes=limit):
                run = subprocess.run([BINARY, "deck.sp", ARCHIVE], cwd=self.work, preexec_fn=restrict_output,
                                     capture_output=True, text=True, timeout=20)
                self.assertEqual(run.returncode, 2, run.stderr)
                self.assertNotIn("infinite loop", run.stderr)
                self.assertEqual([file.name for file in self.work.iterdir()], ["deck.sp"])

    def test_unused_name_must_not_be_a_dangling_link(self):
        try:
            self.file.symlink_to("missing.h5")
        except OSError:
            self.skipTest("symbolic links unavailable")
        self.run_deck(OP, ARCHIVE, code=2)
        self.assertTrue(self.file.is_symlink())
        self.assertFalse((self.work / "missing.h5").exists())


class ReadBack(Files):
    def compare(self, deck, ac_plots=0):
        self.run_deck(deck, ARCHIVE, "--raw-binary-out", "ref.raw")
        raw = plots(self.work / "ref.raw")
        # Schema 1.0 contains real plots only. Check the additional AC plots
        # explicitly, then compare every real plot just as before.
        expected = [(title, signals) for title, signals in raw if title != "AC Analysis"]
        self.assertEqual(len(raw) - len(expected), ac_plots)
        h = h5py.File(self.file, "r")
        self.addCleanup(h.close)
        self.assertEqual(h.attrs["format"], "kirimaspice.waveforms")
        self.assertEqual((h.attrs["schema_major"], h.attrs["schema_minor"]), (1, 0))
        self.assertTrue(h.attrs["generator"].startswith("kirimaspice "))
        self.assertEqual(h.attrs["plot_count"], len(expected))
        self.assertEqual(len(h["plots"]), len(expected))
        result = read_hdf5.read_plots(h)
        for i, (title, signals) in enumerate(expected):
            group = result[i]
            self.assertEqual(group.attrs["title"], title)
            self.assertEqual(list(group["names"].asstr()[:]), list(signals))
            self.assertEqual(list(group["quantities"].asstr()[:]), [q for q, _ in signals.values()])
            self.assertEqual(group["units"].shape, (len(signals),))
            values = group["values"]
            data = np.asarray([v for _, v in signals.values()], dtype="<f8")
            self.assertEqual(values.dtype.str, "<f8")
            self.assertEqual(values.shape, data.shape)
            self.assertEqual(values[:].tobytes(), data.tobytes())
            self.assertEqual(values.chunks, (1, min(values.shape[1], 4096)))
            self.assertTrue(values.shuffle)
            self.assertEqual((values.compression, values.compression_opts), ("gzip", 1))
            self.assertEqual(values[:, 4000:5024].tobytes(), data[:, 4000:5024].tobytes())
        return result

    def test_mixed_plots(self):
        groups = self.compare(CIRCUIT + """.save v(out)
.op
.dc V1 1 0 -0.5 V2 1 2 1
.tran 1n 10n
.ac lin 3 10 100
.noise v(out) V1 dec 2 1k 100k 1
""", ac_plots=1)
        self.assertEqual([g.attrs["kind"] for g in groups], ["dc", "op", "tran", "noise_density", "noise_total"])
        self.assertEqual([g.attrs["axis_count"] for g in groups], [2, 0, 1, 1, 0])
        self.assertEqual([g.attrs["run_index"] for g in groups], [0] * 5)
        self.assertEqual(list(groups[0]["values"][0]), [1, 0.5, 0] * 2)
        self.assertEqual(list(groups[0]["values"][1]), [1] * 3 + [2] * 3)
        self.assertEqual(list(groups[3]["units"].asstr()[:3]), ["Hz", "V/sqrt(Hz)", "V/sqrt(Hz)"])

    def test_subnano_steps_and_picoamps_across_chunks(self):
        [g] = self.compare(OP + ".save i(V1)\n.tran 0.3n 1.8u\n")
        self.assertGreater(g["values"].shape[1], 5024)
        self.assertEqual(list(g["units"].asstr()[:]), ["s", "A"])
        self.assertAlmostEqual(g["values"][0, 1], 0.3e-9, delta=1e-24)
        self.assertAlmostEqual(g["values"][1, 0], -50e-12, delta=1e-18)
        names, chunk = read_hdf5.extract(g, "i(v1)", 4000, 1024)
        self.assertEqual(names, ["time", "i(v1)"])
        self.assertEqual(chunk.T.tobytes(), g["values"][:, 4000:5024].tobytes())

    def test_reader_rejects_an_unknown_version_and_incomplete_plots(self):
        self.run_deck(OP, ARCHIVE)
        with h5py.File(self.file, "r+") as h:
            h.attrs.modify("schema_major", 2)
            with self.assertRaisesRegex(ValueError, "major version"):
                read_hdf5.read_plots(h)
            h.attrs.modify("schema_major", 1)
            h.attrs.modify("schema_minor", 99)
            self.assertEqual(len(read_hdf5.read_plots(h)), 1)
            del h["plots/0/units"]
            with self.assertRaisesRegex(ValueError, "units"):
                read_hdf5.read_plots(h)

    def test_temperature_and_parameter(self):
        groups = self.compare("Sweeps\nV1 n 0 1\nR1 n 0 {r}\n.step param r list 1k 2k\n.temp 10 20\n.op\n")
        self.assertEqual([g.attrs["run_index"] for g in groups], list(range(4)))
        self.assertEqual([g.attrs["temperature_C"] for g in groups], [10, 20] * 2)
        self.assertEqual([g.attrs["step_value"] for g in groups], [1000, 1000, 2000, 2000])
        self.assertTrue(all(g.attrs["step_name"].lower() == "r" for g in groups))

    def test_reset(self):
        groups = self.compare(OP + ".control\nop\nreset\nop\n.endc\n")
        self.assertEqual([g.attrs["run_index"] for g in groups], [0, 1])

    def test_an_empty_operating_point_keeps_its_single_sample(self):
        self.run_deck(OP + ".save none\n.op\n", ARCHIVE)
        with h5py.File(self.file) as h:
            [g] = read_hdf5.read_plots(h)
            self.assertEqual(g["values"].shape, (0, 1))
            self.assertIsNone(g["values"].compression)

    def test_current_probe_and_current_noise_units(self):
        groups = self.compare(CIRCUIT + "I1 out 0 0 AC 1\n.probe i(R1)\n.op\n.noise v(out) I1 dec 2 1k 100k\n")
        op, spectrum, totals = groups
        self.assertIn("i(r1)", op["names"].asstr()[:])
        self.assertEqual(list(spectrum["units"].asstr()[:]), ["Hz", "V/sqrt(Hz)", "A/sqrt(Hz)"])
        self.assertEqual(list(totals["units"].asstr()[:]), ["V", "A"])

    def test_only_time_and_adaptive_steps(self):
        [g] = self.compare(CIRCUIT + ".save none\n.options adaptive_step=1\n.tran 1n 1u 0 50n\n")
        self.assertEqual(list(g["names"].asstr()[:]), ["time"])
        self.assertGreater(np.ptp(np.diff(g["values"][0])), 1e-12)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", required=True)
    parser.add_argument("--enabled", type=int, choices=(0, 1), required=True)
    parser.add_argument("--read-back", action="store_true")
    args, rest = parser.parse_known_args()
    BINARY = Path(args.binary).resolve()
    ENABLED = args.enabled
    if not ENABLED:
        del Publication
    if args.read_back:
        if not ENABLED:
            parser.error("--read-back requires an enabled build")
        sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
        import read_hdf5
        import h5py
        import numpy as np
    else:
        del ReadBack
    unittest.main(argv=[sys.argv[0], *rest])

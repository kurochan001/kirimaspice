#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""The command line (src/main.cpp): options anywhere, each value as
"<option> <value>" or "<option>=<value>", one netlist; an unknown option,
an option without its value and a second netlist are errors (exit 2), not
ignored; --version prints the version. The exit codes are kirimasim's."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

BINARY = None
DECK = "t\nV1 in 0 1\nR1 in 0 1k\n.op\n.end\n"


class CliOptions(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.directory = Path(self.tmp.name)
        (self.directory / "deck.cir").write_text(DECK)

    def run_cli(self, *args):
        return subprocess.run([str(BINARY), *args], cwd=self.directory,
                              capture_output=True, text=True, timeout=60)

    def assert_rejected(self, result, text):
        self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
        self.assertIn(text, result.stdout + result.stderr)

    def test_outputs_cannot_replace_included_files(self):
        # Include the same parameter definitions twice through a nested file.
        nested = self.directory / "parts"
        nested.mkdir()
        params = nested / "values.inc"
        values = ".param resistance=2k\n"
        params.write_text(values)
        (nested / "load.inc").write_text(".include values.inc\nRload in 0 {resistance}\n")
        deck = self.directory / "deck.cir"
        deck.write_text("Nested inputs\nV1 in 0 1\n.include parts/values.inc\n.include parts/load.inc\n.op\n.end\n")
        alias = self.directory / "alias"
        os.link(params, alias)
        for option in ("--raw-out", "--raw-binary-out"):
            for name in ("parts/values.inc", "alias", "parts/load.inc"):
                with self.subTest(option=option, name=name):
                    target = self.directory / name
                    old = target.read_bytes()
                    try:
                        self.assert_rejected(self.run_cli(deck, option, name), "name the same file")
                        self.assertEqual(target.read_bytes(), old)
                    finally:
                        target.write_bytes(old)
        result = self.run_cli(deck, "--raw-out", "separate.raw")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("Operating Point", (self.directory / "separate.raw").read_text())

    def test_automatic_outputs_do_not_share_raw_paths(self):
        port = "R1 a 0 100\n.port 1 a 0\n"
        drive = "V1 a 0 0 DISTOF1\nR1 a 0 1k\n"
        for circuit, name, label in (
                (port + ".op\n.sp lin 3 10k 1meg", "out.s1p", "Touchstone"),
                (port + ".port 2 b 0\nR2 b 0 20\n.op\n.sp lin 3 10k 1meg\n.temp 25 50",
                 "out_50C.s2p", "Touchstone"),
                ("I1 0 n 1m\nR1 n 0 {unif(1k,0.1)}\n.op\n.mc 2 dc seed=7", "out_mc.csv", "Monte Carlo"),
                (drive + ".op\n.disto lin 3 10k 1meg", "out_disto.csv", "DISTO"),
                (drive + ".op\n.disto lin 3 10k 1meg\n.step param r list 1 2",
                 "out_disto_r_2.csv", "DISTO")):
            deck = self.directory / "deck.cir"
            deck.write_text("Reserved outputs\n" + circuit + "\n.end\n")
            target = self.directory / name
            for option in ("--raw-out", "--raw-binary-out"):
                with self.subTest(option=option, name=name):
                    target.write_text("previous run")
                    self.assert_rejected(self.run_cli(deck, "-o", "out.sp", option, "./" + name), label)
                    self.assertEqual(target.read_text(), "previous run")
            target.unlink()
        self.assertEqual(list(self.directory.glob("out*")), [])

    @unittest.skipIf(os.name == "nt", "creating a symlink can require privileges on Windows")
    def test_generated_output_cannot_follow_a_link_to_an_included_file(self):
        included = self.directory / "parts.inc"
        original = "R1 a 0 2k\n"
        (self.directory / "deck.cir").write_text(
            "Linked output\n.include parts.inc\nV1 a 0 1 AC 1\n.ac lin 3 10 100\n.end\n")
        (self.directory / "deck_ac.csv").symlink_to(included.name)
        included.write_text(original)
        self.assert_rejected(self.run_cli("deck.cir", "--raw-out", "new.raw"), "AC CSV")
        self.assertEqual(included.read_text(), original)
        self.assertFalse((self.directory / "new.raw").exists())

    def test_control_cannot_write_over_an_included_file(self):
        included = self.directory / "parts.inc"
        original = "R1 in 0 1k\n"
        included.write_text(original)
        (self.directory / "deck.cir").write_text(
            "Control output\nV1 in 0 1\n.include parts.inc\n.control\necho text > parts.inc\nop\n.endc\n.end\n")
        result = self.run_cli("deck.cir", "--log-level", "warning")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("not written", result.stderr + result.stdout)
        self.assertEqual(included.read_text(), original)

    def test_raw_output_cannot_overwrite_the_input_or_another_output(self):
        original = self.directory / "deck.cir"
        alias = self.directory / "linked.cir"
        os.link(original, alias)
        for option in ("--raw-out", "--raw-binary-out"):
            for name in ("./deck.cir", alias.name):
                with self.subTest(option=option, name=name):
                    self.assert_rejected(self.run_cli(original, option, name), "name the same file")
                    self.assertEqual(original.read_text(), DECK)
            for other in ("--result", "--wav-out"):
                with self.subTest(option=option, other=other):
                    self.assert_rejected(self.run_cli(original, option, "x", other, "./x"), "name the same file")
                    self.assertFalse((self.directory / "x").exists())
        self.assert_rejected(self.run_cli(original, "--raw-out", "x", "--raw-binary-out", "./x"), "name the same file")
        self.assertFalse((self.directory / "x").exists())

    @unittest.skipIf(os.name == "nt", "creating a symlink can require privileges on Windows")
    def test_two_output_names_for_a_future_file(self):
        (self.directory / "link").symlink_to("new.raw")
        self.assert_rejected(self.run_cli("deck.cir", "--raw-out", "link", "--raw-binary-out", "new.raw"),
                             "name the same file")
        self.assertFalse((self.directory / "new.raw").exists())

    def test_raw_output_cannot_replace_an_ac_csv_even_on_a_later_step(self):
        for commands, name in ((".ac lin 2 1 2", "out_ac.csv"),
                               (".control\nop\nac lin 2 1 2\n.endc", "out_ac.csv"),
                               (".ac lin 2 1 2\n.temp 0 75", "out_ac_75C.csv"),
                               (".ac lin 2 1 2\n.step param r list 1 2", "out_ac_r_2.csv")):
            (self.directory / "deck.cir").write_text(DECK.replace(".end", commands + "\n.end"))
            target = self.directory / name
            target.write_text("previous run")
            for option in ("--raw-out", "--raw-binary-out"):
                with self.subTest(commands=commands, option=option):
                    self.assert_rejected(self.run_cli("deck.cir", "-o", "out.sp", option, "./" + name), "AC CSV")
                    self.assertEqual(target.read_text(), "previous run")
            target.unlink()
        self.assertEqual(list(self.directory.glob("*.csv")), [])

    def test_invalid_temperatures_fail_before_the_first_plot(self):
        for line in (".temp -273.15", ".temp 27 -273.15", ".options temp=-280", ".options temp=-273.15"):
            with self.subTest(line=line):
                (self.directory / "deck.cir").write_text(DECK.replace(".op", line + "\n.op"))
                self.assert_rejected(self.run_cli("deck.cir", "--raw-out", "bad.raw"), "above absolute zero")
                self.assertFalse((self.directory / "bad.raw").exists())

    def test_unknown_option_is_an_error(self):
        self.assert_rejected(self.run_cli("deck.cir", "--bogus"), "unknown option --bogus")

    def test_option_without_value_is_an_error(self):
        self.assert_rejected(self.run_cli("deck.cir", "-o"), "-o requires a value")
        self.assert_rejected(self.run_cli("deck.cir", "--raw-out="), "--raw-out requires a value")

    def test_second_netlist_is_an_error(self):
        self.assert_rejected(self.run_cli("deck.cir", "deck.cir"), "more than one netlist")

    def test_no_netlist_is_an_error(self):
        self.assert_rejected(self.run_cli("--raw-out", "x.raw"), "no netlist given")

    def test_options_before_the_netlist_and_with_equals(self):
        result = self.run_cli("--raw-out=a.raw", "--raw-binary-out", "b.raw", "deck.cir")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertTrue((self.directory / "a.raw").exists())
        self.assertTrue((self.directory / "b.raw").exists())

    def test_backend_options_are_gone(self):
        # KLU is the one working solver; the program has no option for another
        for option in ["--solver-backend=KLU", "--strict-backend", "--superlu-dist-grid=2x2"]:
            self.assert_rejected(self.run_cli("deck.cir", option), "unknown option " + option)

    def test_environment_does_not_choose_the_solver(self):
        env = dict(os.environ, KIRIMASPICE_SOLVER_BACKEND="SUPERLU_DIST", KIRIMASPICE_SOLVER_STRICT="1")
        result = subprocess.run([str(BINARY), "deck.cir"], cwd=self.directory, env=env,
                                capture_output=True, text=True, timeout=60)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_results_on_stdout_and_messages_on_stderr(self):
        result = self.run_cli("deck.cir")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("V(in) = 1 V", result.stdout)
        self.assertNotIn("kirimaspice: ", result.stdout)
        self.assertIn("kirimaspice: info: ", result.stderr)
        self.assertNotIn("V(in) = 1 V", result.stderr)

    def test_log_level_leaves_out_lower_levels(self):
        result = self.run_cli("--log-level", "warning", "deck.cir")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertNotIn("kirimaspice: info: ", result.stderr)
        self.assertIn("V(in) = 1 V", result.stdout)
        self.assert_rejected(self.run_cli("--log-level=loud", "deck.cir"), "--log-level must be")

    def test_exit_codes_are_those_of_kirimasim(self):
        # 0 finished, 1 an analysis failed, 2 an error of the command line
        # or the input, 3 an internal error (kirimasim's docs/spec/CLI.md 5)
        (self.directory / "parse.cir").write_text("t\nV1 a 0 1\nU1 a 0 1k\n.end\n")
        (self.directory / "fails.cir").write_text("t\nV1 in 0 1\nV2 in 0 2\nR1 in 0 1k\n.end\n")
        cases = [
            ((), 0),
            (("--bogus",), 2),
            (("missing.cir",), 2),
            (("parse.cir",), 2),
            (("--raw-out", str(self.directory / "no" / "such" / "dir.raw")), 2),
            (("fails.cir",), 1),
        ]
        for args, code in cases:
            with self.subTest(args=args):
                cli = [*args] if args and args[0].endswith(".cir") else ["deck.cir", *args]
                result = self.run_cli(*cli)
                self.assertEqual(result.returncode, code, result.stdout + result.stderr)

    def test_version(self):
        result = self.run_cli("--version")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        # -dev between releases, and the commit where the source tree has one
        self.assertRegex(result.stdout, r"\Akirimaspice \d+\.\d+\.\d+(-dev)?( \([0-9a-f]{8,40}(-dirty)?\))?\n\Z")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", required=True)
    args, rest = parser.parse_known_args()
    BINARY = Path(args.binary).resolve()
    unittest.main(argv=[sys.argv[0], *rest])

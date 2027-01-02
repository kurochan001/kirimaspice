#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Exercise command failures, result freshness, and repository scanning."""
import argparse
import contextlib
import io
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from tools import check_banned, kirimaspice_pyapi, kirimaspice_repl, local_ci

RAW = "No. Variables: 2\nNo. Points: 1\nVariables:\n0 time time\n1 v(out) voltage\nValues:\n0 0\n2\n"
BINARY = None


class ToolEdgeCases(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.directory = Path(self.tmp.name)

    def deck(self, analysis=".op"):
        path = self.directory / "circuit.cir"
        path.write_text("Boundary conditions\nV1 in 0 DC 1 AC 1\nR1 in 0 1k\n" + analysis + "\n.end\n")
        return path

    def run_cli(self, analysis=".op", *args):
        env = os.environ.copy()
        env["OMP_NUM_THREADS"] = "2"
        return subprocess.run([str(BINARY), str(self.deck(analysis)), *args],
                              cwd=self.directory, env=env, capture_output=True, text=True, timeout=30)

    def test_invalid_wav_options_return_an_error_without_aborting(self):
        for args in [("--wav-sample-rate", "bad"), ("--wav-sample-rate=0",),
                     ("--wav-sample-rate=123junk",), ("--wav-sample-rate=4294967296",),
                     ("--wav-bits=65552",), ("--wav-bits=12",),
                     ("--wav-bits",), ("--wav-sample-rate",)]:
            with self.subTest(args=args):
                result = self.run_cli(".op", *args)
                self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
                self.assertIn("Invalid command-line option", result.stdout + result.stderr)

    def test_failed_analyses_return_failure_without_sweep_output(self):
        for analysis in [".options itl1=0", ".dc V1 0 1 0.5\n.options itl1=0",
                         ".op\n.options source_stepping=1 source_steps=0",
                         ".op\n.options gmin_stepping=1 gmin_steps=0"]:
            with self.subTest(analysis=analysis):
                result = self.run_cli(analysis)
                self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
                self.assertFalse(list(self.directory.glob("*_dc.csv")))

    def test_single_ac_frequency_and_metadata(self):
        result = self.run_cli(".ac lin 1 10 100")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        csv = next(self.directory.glob("*_ac.csv")).read_text()
        data = [line for line in csv.splitlines() if not line.startswith("#")]
        self.assertEqual(float(data[-1].split(",")[0]), 10.0)
        simulator = next(line.removeprefix("# Simulator: ") for line in csv.splitlines()
                         if line.startswith("# Simulator: "))
        # The log names the commit too, where the source tree has one
        self.assertRegex(result.stderr, re.escape(simulator) + r"( \([0-9a-f]+(-dirty)?\))? - SPICE circuit simulator")

    def test_failed_default_operating_point_returns_failure(self):
        # Contradictory ideal voltage sources have no operating point.
        deck = self.directory / "inconsistent.cir"
        deck.write_text("Default analysis\nV1 in 0 1\nV2 in 0 2\nR1 in 0 1k\n.end\n")
        result = subprocess.run([str(BINARY), str(deck)], cwd=self.directory,
                                capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("No analysis specified", result.stderr)

    def included_deck(self):
        """A deck whose resistor value comes from a file beside it."""
        (self.directory / "parts").mkdir()
        (self.directory / "parts" / "values.inc").write_text(".param rload=3k\n")
        text = ("Divider with an included value\nV1 in 0 DC 4 AC 1\nR1 in out 1k\nR2 out 0 {rload}\n"
                ".include parts/values.inc\n.dc V1 4 4 1\n.ac lin 1 1k 1k\n.end\n")
        path = self.directory / "divider.cir"
        path.write_text(text)
        return path, text

    def test_python_api_runs_a_file_with_a_relative_include(self):
        path, _ = self.included_deck()
        session = kirimaspice_pyapi.KirimaspiceSession(BINARY)
        result = session.run_file(path, ["--log-level", "error"])
        # 4 V over 1 kohm and the included 3 kohm
        self.assertAlmostEqual(result.series("v(out)")[-1], 3.0, places=9)
        # As when the program runs alone, the AC CSV lies beside the netlist
        self.assertTrue((self.directory / "divider_ac.csv").exists())

    def test_python_api_runs_text_with_a_relative_include_from_its_directory(self):
        path, text = self.included_deck()
        before = sorted(p.name for p in self.directory.iterdir())
        session = kirimaspice_pyapi.KirimaspiceSession(BINARY)
        result = session.run_netlist(text, ["--log-level", "error"], base_dir=self.directory)
        self.assertAlmostEqual(result.series("v(out)")[-1], 3.0, places=9)
        # The file written for the run is gone, and the AC CSV beside it
        self.assertEqual(sorted(p.name for p in self.directory.iterdir()), before)

    def test_python_api_text_without_a_directory_does_not_find_the_include(self):
        _, text = self.included_deck()
        session = kirimaspice_pyapi.KirimaspiceSession(BINARY)
        with contextlib.redirect_stderr(io.StringIO()):
            with self.assertRaises(RuntimeError):
                session.run_netlist(text, ["--log-level", "error"])

    def test_python_api_complex_ac_and_later_plots(self):
        # At the RC pole the magnitude is 1/sqrt(2), the phase -45 degrees.
        deck = ("RC\nV1 in 0 DC 2 AC 1\nR1 in out 1k\nC1 out 0 1u\n"
                ".control\nop\nac lin 1 159.15494309189535 159.15494309189535\nop\n.endc\n.end\n")
        session = kirimaspice_pyapi.KirimaspiceSession(BINARY)
        path = self.directory / "mixed.cir"
        path.write_text(deck)
        quiet = ["--log-level", "error"]
        self.assertEqual(session.run_file(path, quiet).plotname, "DC Operating Point")
        ac = session.run_netlist(deck, quiet, base_dir=self.directory, plot=1)
        self.assertTrue(ac.is_complex)
        self.assertEqual(ac.plotname, "AC Analysis")
        self.assertAlmostEqual(ac.series("frequency")[0], 159.15494309189535 + 0j, delta=1e-10)
        self.assertAlmostEqual(ac.series("v(out)")[0], 0.5 - 0.5j, delta=1e-10)
        self.assertAlmostEqual(ac.series("i(v1)")[0], -0.0005 - 0.0005j, delta=1e-13)
        last = session.run_file(path, quiet, plot=2)
        self.assertFalse(last.is_complex)
        self.assertAlmostEqual(last.series("v(out)")[0], 2.0, delta=1e-9)
        with self.assertRaises(IndexError):
            session.run_netlist(deck, quiet, plot=3)

    def test_ascii_iterator_respects_flags_and_plot_boundaries(self):
        raw = self.directory / "waves.raw"
        pair = ("Flags: complex\n" + RAW.replace("time time", "frequency frequency")
                .replace("0 0\n2\n", "0 5,0\n2,-3\n"))
        raw.write_text(pair + RAW)
        first, last = kirimaspice_pyapi.iter_ascii_raw(raw)
        self.assertEqual(first.series("v(out)"), [2 - 3j])
        self.assertEqual(kirimaspice_repl.parse_ascii_raw(raw), last.samples)
        for malformed in (pair.replace("2,-3", "2"), pair.replace("5,0", "5,0,0"),
                          pair + RAW.rstrip()[:-1], pair.replace("Values:", "Binary:")):
            raw.write_text(malformed)
            with self.assertRaises(ValueError):
                list(kirimaspice_pyapi.iter_ascii_raw(raw))

    def test_raw_parser_rejects_truncated_or_complex_data(self):
        raw = self.directory / "data.raw"
        for content in [RAW.replace("Points: 1", "Points: 2"), RAW.rsplit("2\n", 1)[0],
                        RAW.replace("Variables: 2", "Variables: 3"), RAW.replace("0 0\n2", "0 0\n2,3")]:
            raw.write_text(content)
            for parser in [kirimaspice_pyapi.parse_ascii_raw, kirimaspice_repl.parse_ascii_raw]:
                with self.subTest(content=content, parser=parser):
                    with self.assertRaises(ValueError):
                        parser(raw)

    def repl(self):
        with patch.object(kirimaspice_repl, "DEFAULT_SESSION_DIR", self.directory):
            repl = kirimaspice_repl.KirimaspiceRepl(Path("simulator"))
        repl.state.netlist = self.deck()
        repl.state.raw_path = self.directory / "old.raw"
        repl.state.raw_path.write_text(RAW.replace("\n2\n", "\n99\n"))
        repl.state.last_results = [{"v(out)": 99.0}]
        repl.state.derived = {"old": [99.0]}
        return repl

    def test_repl_reads_the_requested_raw_path(self):
        for equals_form in [False, True]:
            repl = self.repl()
            raw = self.directory / "requested data.raw"
            def simulate(*args, **kwargs):
                raw.write_text(RAW)
                return subprocess.CompletedProcess(args[0], 0)
            extra = "--raw-out" + ("=" if equals_form else " ") + shlex.quote(str(raw))
            with patch.object(kirimaspice_repl.subprocess, "run", side_effect=simulate):
                with contextlib.redirect_stdout(io.StringIO()):
                    repl.run_command(extra)
            self.assertEqual(repl.get_series("v(out)"), [2.0])
            self.assertEqual(repl.state.derived, {})

    def test_repl_drops_previous_results_after_failure_or_unchanged_output(self):
        for exit_code in [0, 1]:
            repl = self.repl()
            with patch.object(kirimaspice_repl.subprocess, "run", return_value=subprocess.CompletedProcess([], exit_code)):
                with contextlib.redirect_stdout(io.StringIO()):
                    repl.run_command("")
            self.assertIsNone(repl.state.last_results)
            self.assertEqual(repl.state.derived, {})

    def test_loading_a_deck_clears_previous_results(self):
        repl = self.repl()
        with contextlib.redirect_stdout(io.StringIO()):
            repl.cmd_load(str(self.deck()))
        self.assertIsNone(repl.state.last_results)
        self.assertEqual(repl.state.derived, {})


def git_test_environment(home):
    env = {key: value for key, value in os.environ.items() if not key.startswith("GIT_")}
    env.update(HOME=str(home), XDG_CONFIG_HOME=str(home), GIT_CONFIG_NOSYSTEM="1")
    return env


class HistoryScannerTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        # Git can follow inherited repository paths even with cwd set. Isolate
        # setup, the merge and check_banned's reads for the whole test.
        environment = patch.dict(os.environ, git_test_environment(self.root), clear=True)
        environment.start()
        self.addCleanup(environment.stop)
        self.git("init", "-b", "main")
        self.git("config", "user.name", "Test Author")
        self.git("config", "user.email", "test@users.noreply.github.com")
        self.git("config", "commit.gpgsign", "false")
        self.git("config", "core.hooksPath", str(self.root / "no-hooks"))

    def git(self, *args):
        return subprocess.run(["git", *args], cwd=self.root, check=True, capture_output=True)

    def commit(self, message):
        self.git("add", "-A")
        self.git("commit", "--allow-empty", "-m", message)

    def test_history_finds_deleted_binary_and_large_files(self):
        (self.root / "deleted.bin").write_bytes(b"sample\0data")
        (self.root / "oversize.txt").write_bytes(b"x" * 33)
        self.commit("Add files")
        (self.root / "deleted.bin").unlink()
        (self.root / "oversize.txt").unlink()
        self.commit("Remove files")
        findings = []
        with patch.object(check_banned, "MAX_BYTES", 32):
            check_banned.scan_history(self.root, [], findings)
        self.assertTrue(any("deleted.bin:0: binary" in item for item in findings), findings)
        self.assertTrue(any("oversize.txt:0: large" in item for item in findings), findings)

    def test_history_finds_content_introduced_by_a_merge(self):
        (self.root / "file.txt").write_text("base\n")
        self.commit("Base")
        self.git("checkout", "-b", "side")
        (self.root / "file.txt").write_text("side\n")
        self.commit("Side")
        self.git("checkout", "main")
        (self.root / "file.txt").write_text("main\n")
        self.commit("Main")
        merge = subprocess.run(["git", "merge", "--no-commit", "side"], cwd=self.root, capture_output=True)
        self.assertEqual(merge.returncode, 1)
        (self.root / "file.txt").write_text("confidential-model\n")
        self.commit("Resolve merge")
        findings = []
        check_banned.scan_history(self.root, ["confidential-model"], findings)
        self.assertTrue(any("file.txt:1: private pattern 1" in item for item in findings), findings)

    def scan(self, private=()):
        findings = []
        check_banned.scan_history(self.root, private, findings)
        return [item.split(":", 1)[1] for item in findings]

    def test_message_may_name_the_contact_of_its_own_code_of_conduct(self):
        contact, other = "conduct@" + "mail.test", "someone@" + "mail.test"
        conduct = self.root / "CODE_OF_CONDUCT.md"
        self.commit(f"Name {contact} before it is published")
        self.assertEqual(self.scan(), ["1: email"])
        conduct.write_text(f"Write to {contact}.\n")
        self.commit(f"Publish the contact\n\nReports go to {contact}.")
        self.assertEqual(self.scan(), ["1: email"])
        self.assertEqual(self.scan([contact]), ["1: email", "1: private pattern 1"])
        for address in (other, "my." + contact):
            self.commit(f"Name {contact} and {address}")
        self.assertEqual(self.scan(), ["1: email"] * 3)
        (self.root / "notes.txt").write_text(f"{contact}\n")
        self.commit("Name the contact in another file")
        self.assertEqual(len(self.scan()), 4)

    def test_committer_may_be_github_itself(self):
        github, other = "noreply@github.com", "someone@" + "mail.test"
        for author, committer, found in ((None, github, 0), (github, None, 1), (None, other, 1), (other, github, 1),
                                         (None, "my." + github, 1)):
            with self.subTest(author=author, committer=committer):
                before = len(self.scan())
                env = {key: value for key, value in (("GIT_AUTHOR_EMAIL", author), ("GIT_COMMITTER_EMAIL", committer)) if value}
                with patch.dict(os.environ, env):
                    self.commit("Merge")
                self.assertEqual(len(self.scan()) - before, found)

    def test_foundry_check_ignores_case(self):
        findings = []
        check_banned.check_text("model.txt", 1, "t" + "Sm" + "c", [], findings)
        self.assertEqual(findings, ["model.txt:1: foundry"])


class HistoryScannerIsolationTests(unittest.TestCase):
    def test_history_tests_leave_the_calling_repository_untouched(self):
        with tempfile.TemporaryDirectory() as tmp:
            caller = Path(tmp).resolve() / "caller"
            caller.mkdir()
            env = git_test_environment(tmp)

            def git(*args):
                subprocess.run(["git", *args], cwd=caller, env=env, check=True, capture_output=True)

            git("init", "--template=", "-b", "main")
            file = caller / "tracked.txt"
            file.write_text("committed\n")
            git("add", file.name)
            git("-c", "user.name=Caller", "-c", "user.email=caller@example.org", "commit", "-m", "Initial")
            file.write_text("staged\n")
            git("add", file.name)
            file.write_text("unstaged\n")

            # Include HEAD, refs, config and index as well as the working files.
            def snapshot():
                return {p.relative_to(caller): p.read_bytes() for p in caller.rglob("*") if p.is_file()}

            before = snapshot()
            env.update(GIT_DIR=str(caller / ".git"), GIT_WORK_TREE=str(caller),
                       GIT_INDEX_FILE=str(caller / ".git" / "index"))
            result = subprocess.run(
                [sys.executable, "-B", str(Path(__file__).resolve()), "--binary", str(BINARY), "HistoryScannerTests"],
                cwd=tmp, env=env, capture_output=True, text=True, timeout=60)
            after = snapshot()
            changed = sorted(str(p) for p in before.keys() | after.keys() if before.get(p) != after.get(p))
            self.assertEqual(changed, [])
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


class LocalCiClassification(unittest.TestCase):
    """The forms below are those CTest 4.2.1 writes with --output-junit."""

    CASES = {
        "ok": '<testcase name="ok" status="run"/>',
        "bad": '<testcase name="bad" status="fail"><failure message="Failed"/></testcase>',
        "listed": '<testcase name="listed" status="fail"><failure message="Failed"/></testcase>',
        "skip_output": '<testcase name="skip_output" status="notrun">'
                       '<skipped message="SKIP_REGULAR_EXPRESSION_MATCHED"/></testcase>',
        "skip_code": '<testcase name="skip_code" status="notrun">'
                     '<skipped message="SKIP_RETURN_CODE=77"/></testcase>',
        "off": '<testcase name="off" status="disabled"/>',
        "no_exe": '<testcase name="no_exe" status="notrun">'
                  '<skipped message="Unable to find executable"/></testcase>',
        "no_file": '<testcase name="no_file" status="notrun">'
                   '<skipped message="Required Files Missing"/></testcase>',
        "odd": '<testcase name="odd" status="other"/>',
    }

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.junit = Path(self.tmp.name) / "ctest.xml"

    def judge(self, *names, known=("listed",)):
        self.junit.write_text('<?xml version="1.0"?>\n<testsuite name="(empty)">'
                              + "".join(self.CASES[name] for name in names) + "</testsuite>\n")
        return local_ci.judge_tests(self.junit, set(known))

    def test_skipped_disabled_and_known_failures_do_not_fail_the_run(self):
        ok, detail = self.judge("ok", "listed", "skip_output", "skip_code", "off")
        self.assertTrue(ok, detail)
        self.assertIn("1 passed, 1 failed, 1 of them known, 2 skipped, 1 disabled", detail)

    def test_a_failure_that_is_not_listed_fails_the_run(self):
        ok, detail = self.judge("ok", "bad", "listed")
        self.assertFalse(ok)
        self.assertIn("new: bad", detail)

    def test_a_test_that_could_not_start_fails_the_run(self):
        for name in ("no_exe", "no_file", "odd"):
            with self.subTest(name=name):
                ok, detail = self.judge("ok", name)
                self.assertFalse(ok, detail)
                self.assertIn("did not run: " + name, detail)

    def test_a_listed_test_that_could_not_start_is_not_excused(self):
        ok, detail = self.judge("ok", "no_exe", known=("no_exe",))
        self.assertFalse(ok, detail)

    def test_a_listed_test_that_passes_is_reported(self):
        ok, detail = self.judge("ok", known=("ok",))
        self.assertTrue(ok, detail)
        self.assertIn("listed but passing: ok", detail)

    def test_a_missing_unreadable_or_empty_result_fails_the_run(self):
        self.assertFalse(local_ci.judge_tests(self.junit, set())[0])
        self.junit.write_text("<testsuite><testcase")
        self.assertFalse(local_ci.judge_tests(self.junit, set())[0])
        self.junit.write_text("<other/>")
        self.assertFalse(local_ci.judge_tests(self.junit, set())[0])
        self.assertEqual(self.judge(), (False, "no tests ran"))


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", required=True, type=Path)
    args, remaining = parser.parse_known_args()
    BINARY = args.binary.resolve()
    unittest.main(argv=[sys.argv[0], *remaining])

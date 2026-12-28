#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""--result <file>: what a run read, measured and reported, and how it ended
(docs/RUN_RESULT.md)."""

import argparse
import hashlib
import json
import signal
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

BINARY = ""

DIVIDER = """A divider
.param r=1k
V1 a 0 dc 1 ac 1 PULSE(0 1 0 1u 1u 1 2)
R1 a b {r}
.include parts/load.inc
"""
LOAD = "R2 b 0 1k tc1=1m\n"


class RunResult(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name).resolve()
        (self.folder / "parts").mkdir()
        (self.folder / "parts/load.inc").write_text(LOAD, encoding="utf-8")

    def start(self, *arguments, **more):
        return subprocess.run([BINARY, *arguments], cwd=self.folder, stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=120, check=False, **more)

    def run_deck(self, text, *options, code=0):
        (self.folder / "x.sp").write_text(text + ".end\n", encoding="utf-8")
        run = self.start("--log-level=warning", "--result=r.json", *options, "x.sp")
        self.assertEqual(run.returncode, code, run.stderr)
        text = (self.folder / "r.json").read_text(encoding="utf-8")
        self.assertEqual(text.count("\n"), 1)
        result = json.loads(text)
        self.assertEqual(list(result), ["schema", "tool", "arguments", "exitCode", "files", "measures", "messages"])
        self.assertEqual((result["schema"], result["exitCode"]), ("kirimaspice.result/1", code))
        # The messages are those of standard error
        shown = [line.removeprefix("kirimaspice: ") for line in run.stderr.splitlines()]
        self.assertEqual([f"{message['level']}: {message['text']}" for message in result["messages"]], shown)
        return result

    def test_what_was_read(self):
        result = self.run_deck(DIVIDER + ".op\n.step param r list 1k 2k\n", "--set=R2=3k")
        version = self.start("--version").stdout.split()[1]
        self.assertEqual(result["tool"], {"name": "kirimaspice", "version": version})
        self.assertEqual(result["arguments"], ["--log-level=warning", "--result=r.json", "--set=R2=3k", "x.sp"])
        self.assertEqual([(self.folder / file["path"], file["sha256"]) for file in result["files"]],
                         [(path, hashlib.sha256(path.read_bytes()).hexdigest()) for path in (self.folder / "x.sp", self.folder / "parts/load.inc")])
        self.assertEqual((result["measures"], result["messages"]), ([], []))
        # inspect names the same files in the same way
        inspected = json.loads(self.start("inspect", "--format=json", "x.sp").stdout)
        self.assertEqual(result["files"], inspected["files"])

    def test_measures(self):
        lines = (".dc V1 0 2 1\n.tran 0.1u 10u\n.ac lin 1 1k 1k\n.measure dc top max v(b)\n.measure tran half when v(b)=0.25\n"
                 ".measure tran mean avg v(b) from=2u to=9u\n.measure tran none when v(b)=9\n.measure ac gain find vm(b) at=1k\n"
                 ".measure tran rise trig v(b) val=0.1 rise=1 targ v(b) val=0.4 rise=1\n.measure ac both param='gain/top'\n")
        result = self.run_deck(DIVIDER + lines)
        measures = {measure.pop("name"): measure for measure in result["measures"]}
        self.assertEqual(len(measures), len(result["measures"]))
        self.assertEqual({name: measure["analysis"] for name, measure in measures.items()},
                         {"top": "dc", "half": "tran", "mean": "tran", "none": "tran", "rise": "tran", "gain": "ac", "both": "param"})
        for name, expected in (("top", {"value": 1, "at": 2, "from": 0, "to": 2}), ("half", {"value": 0.5e-6, "at": 0.5e-6}), ("mean", {"value": 0.5, "from": 2e-6, "to": 9e-6}),
                               ("rise", {"value": 0.6e-6, "trig": 0.2e-6, "targ": 0.8e-6}), ("gain", {"value": 0.5, "at": 1e3}), ("both", {"value": 0.5})):
            with self.subTest(name):
                self.assertEqual(set(measures[name]) - {"analysis"}, set(expected))
                for key, value in expected.items():
                    self.assertAlmostEqual(measures[name][key] / (value or 1), 1 if value else 0, delta=1e-5)
        self.assertEqual(measures["none"], {"analysis": "tran", "value": None, "error": "No crossing found matching criteria"})
        self.assertEqual([message["level"] for message in result["messages"]], ["warning"])

    def test_the_runs_that_measures_belong_to(self):
        result = self.run_deck(DIVIDER + "I1 b 0 0\n.dc V1 0 2 1 I1 0 1m 1m\n.measure dc top max v(b)\n.step param r list 1k 3k\n.temp 27 127\n")
        found = [(measure["step"], measure["temperature"], measure["outer"]) for measure in result["measures"]]
        self.assertEqual(found, [({"name": "r", "value": r}, celsius, {"name": "I1", "value": i}) for r in (1000, 3000) for celsius in (27, 127) for i in (0, 1e-3)])
        for measure in result["measures"]:
            r1, r2, i = measure["step"]["value"], 1000 * (1 + (measure["temperature"] - 27) * 1e-3), measure["outer"]["value"]
            self.assertAlmostEqual(measure["value"], (2 / r1 - i) / (1 / r1 + 1 / r2), delta=1e-6)

    def test_the_command_meas(self):
        result = self.run_deck(DIVIDER + ".control\ndc V1 0 2 1\nmeas dc top max v(b)\ntran 0.1u 10u\nmeas tran half when v(b)=0.25\n.endc\n")
        self.assertEqual([(measure["name"], measure["analysis"]) for measure in result["measures"]], [("top", "dc"), ("half", "tran")])
        self.assertAlmostEqual(result["measures"][0]["value"], 1, delta=1e-9)

    def test_runs_that_fail(self):
        # The line of the message is in the text, and the files read so far are listed
        wrong = self.run_deck(DIVIDER + "R9 a\n.op\n", code=2)
        self.assertEqual([message["level"] for message in wrong["messages"]], ["error"])
        self.assertIn("line 6", wrong["messages"][0]["text"])
        self.assertEqual(len(wrong["files"]), 2)
        missing = self.run_deck(DIVIDER + ".include parts/none.inc\n.op\n", code=2)
        self.assertEqual(len(missing["files"]), 2)
        self.assertIn("none.inc", missing["messages"][0]["text"])
        failed = self.run_deck(DIVIDER + "V2 a 0 2\n.op\n", code=1)
        self.assertEqual(failed["messages"][-1]["level"], "error")
        # Without the netlist there is a result too
        self.assertEqual(self.start("--result=n.json", "none.sp").returncode, 2)
        none = json.loads((self.folder / "n.json").read_text(encoding="utf-8"))
        self.assertEqual((none["exitCode"], none["files"]), (2, []))

    def test_a_run_that_another_program_controls(self):
        (self.folder / "x.sp").write_text(DIVIDER + ".tran 1u 10u\n.measure tran half when v(b)=0.25\n.end\n", encoding="utf-8")
        run = self.start("--control=stdio", "--result=r.json", "--log-level=warning", "x.sp")
        self.assertEqual(run.returncode, 0, run.stderr)
        self.assertNotIn("kirimaspice.result", run.stdout)
        self.assertEqual(json.loads((self.folder / "r.json").read_text(encoding="utf-8"))["exitCode"], 0)

    def test_a_run_that_was_killed_has_no_exit_code(self):
        (self.folder / "r.json").write_text('{"schema":"kirimaspice.result/1","exitCode":0}\n', encoding="utf-8")
        (self.folder / "x.sp").write_text(DIVIDER + "C1 b 0 1n\n.tran 1n 1\n.end\n", encoding="utf-8")
        with subprocess.Popen([BINARY, "--log-level=info", "--result=r.json", "x.sp"], cwd=self.folder, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                              stderr=subprocess.PIPE, text=True) as process:
            while "Time-stepping" not in process.stderr.readline():
                self.assertIsNone(process.poll())
            process.send_signal(signal.SIGKILL)
        self.assertIsNone(json.loads((self.folder / "r.json").read_text(encoding="utf-8"))["exitCode"])

    def test_files_that_it_must_not_replace(self):
        for path, text in (("x.sp", DIVIDER + ".op\n.end\n"), ("notes.json", '{"schema":"other/1"}\n')):
            (self.folder / path).write_text(text, encoding="utf-8")
        for path in ("x.sp", "parts/load.inc", "notes.json", "parts", "none/r.json"):
            with self.subTest(path):
                before = (self.folder / path).read_bytes() if (self.folder / path).is_file() else None
                run = self.start(f"--result={path}", "x.sp")
                self.assertEqual((run.returncode, run.stdout), (2, ""))
                self.assertEqual((self.folder / path).read_bytes() if (self.folder / path).is_file() else None, before)
        self.assertIn("name the same file", self.start("--result=x.raw", "--raw-out=x.raw", "x.sp").stderr)
        # An empty file and an earlier result are replaced; a command of the netlist does not write there
        (self.folder / "r.json").write_text("", encoding="utf-8")
        for _ in range(2):
            result = self.run_deck(DIVIDER + ".control\nop\nwrdata r.json v(b)\necho text > r.json\n.endc\n")
            self.assertEqual([message["text"].rsplit(": ", 1)[1] for message in result["messages"]], ["it is the file of --result"] * 2)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", required=True)
    known, rest = parser.parse_known_args()
    BINARY = str(Path(known.binary).resolve())
    unittest.main(argv=[sys.argv[0], *rest])

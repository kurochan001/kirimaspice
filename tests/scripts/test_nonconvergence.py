#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Node names describe only a final Newton failure (docs/RUN_RESULT.md)."""

import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

BINARY = Path(sys.argv.pop(1)).resolve()
# The 1 ohm resistor requires b = 1 + b^2, which has no real solution.
NO_BIAS = "Rb b 0 1\nB1 0 b I=1+V(b)*V(b)\n"
RECOVERS = """V1 in 0 5
R1 in g 10
J1 0 g 0 JM
.model JM NJF(IS=1e-14 N=1)
.options voltage_limiting=0
"""


class Diagnostics(unittest.TestCase):
    def simulate(self, deck, code=1, *, controlled=False, level="error", options=()):
        with tempfile.TemporaryDirectory() as directory:
            base = Path(directory)
            (base / "x.sp").write_text("Newton diagnostics\n" + deck + ".end\n", encoding="utf8")
            args = ["--control=stdio", "--raw-binary-out=x.raw"] if controlled else []
            # In control mode EOF is a request to stop, so keep the writer open.
            reader, writer = os.pipe()
            with os.fdopen(reader) as stream, os.fdopen(writer, "w") as control:
                if controlled:
                    print('{"id":1,"method":"run"}', file=control, flush=True)
                run = subprocess.run([BINARY, "--result=r.json", "--log-level=" + level, *args, *options, "x.sp"],
                                     stdin=stream, cwd=directory, capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, code, run.stderr)
            result = json.loads((base / "r.json").read_text())
            self.assertEqual(result["exitCode"], code)
            if controlled:
                event = json.loads(run.stdout.splitlines()[-1])
                self.assertEqual((event["event"], event["exit"]), ("finished", code))
                if result.get("nonconvergence", {}).get("phase") == "step":
                    self.assertEqual(event["time"], result["nonconvergence"]["time"])
            return result

    def test_bias(self):
        for analysis, line in (("op", ""), ("op", ".op\n"), ("tran", ".tran 1n 2n\n")):
            with self.subTest(analysis=line):
                result = self.simulate(NO_BIAS + ".options op_fallback=0\n" + line)
                self.assertEqual(result["nonconvergence"], {"analysis": analysis, "phase": "bias", "nodes": ["b"]})
                self.assertFalse(any(m["level"] == "warning" for m in result["messages"]))

    def test_hierarchy_and_sweep(self):
        deck = "X1 p sub\nV1 p 0 1\n.subckt sub port\n" + NO_BIAS + ".ends\n"
        deck += ".param k=1\n.step param k list 2 3\n.temp 30 40\n.op\n"
        node = self.simulate(deck)["nonconvergence"]
        self.assertEqual(node["nodes"], ["x1.b"])
        self.assertEqual(node["step"], {"name": "k", "value": 2})
        self.assertEqual(node["temperature"], 30)

    def test_largest_changes_and_ties(self):
        # From zero, the first Newton iterate of x = c + x^2 is c.
        deck = "".join(f"R{i} {name} 0 1\nB{i} 0 {name} I={c}+V({name})^2\n"
                       for i, (name, c) in enumerate(zip(("aa", "bb", "cc", "dd"), (1, 2, 3, 3)), 1))
        deck += ".options op_fallback=0 itl1=1\n.op\n"
        for options in ((), ("--probe=i(r3)",)):
            self.assertEqual(self.simulate(deck, options=options)["nonconvergence"]["nodes"], ["cc", "dd", "bb"])

    def test_recovery(self):
        result = self.simulate(RECOVERS + ".op\n", code=0, level="warning")
        self.assertTrue(any("V(g)" in m["text"] for m in result["messages"]))
        self.assertNotIn("nonconvergence", result)

    def test_other_failures(self):
        for deck in ("V1 a 0 1\nV2 a 0 2\n.op\n", RECOVERS + ".op\n.options itl5=1\n.tran 1n 10n\n"):
            self.assertNotIn("nonconvergence", self.simulate(deck))
        self.assertNotIn("nonconvergence", self.simulate("R1 a\n.op\n", code=2))

    def test_failed_step(self):
        deck = "B1 0 a I=time>1n?1m:0\nR1 a 0 100k\nB3 a 0 I=1u*v(a)^3\n"
        for adaptive in (0, 1):
            lines = deck + f".options itl4=1 adaptive_step={adaptive}\n.tran 0.3n 3n\n"
            failure = self.simulate(lines, controlled=True)["nonconvergence"]
            self.assertEqual(failure, self.simulate(lines)["nonconvergence"])
            self.assertEqual((failure["analysis"], failure["phase"], failure["nodes"]), ("tran", "step", ["a"]))
            self.assertGreater(failure["dt"], 0)
            self.assertLessEqual(failure["time"], 1e-9)
            self.assertGreater(failure["time"] + failure["dt"], 1e-9)


if __name__ == "__main__":
    unittest.main()

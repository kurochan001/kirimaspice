#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
"""Run control: trial rollback, opt-in and normal termination (SPICE-10)."""

import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

BINARY = Path(sys.argv.pop(1)).resolve()
DECK = """Trial at a discontinuity
B1 0 a I=time>1n?1m:0
R1 a 0 100k
B3 a 0 I=1u*v(a)^3
.options itl4=1 adaptive_step={adaptive}
.tran 0.3n 3n {start}
.end
"""


class Session:
    def __init__(self, folder, deck):
        self.path = Path(folder)
        (self.path / "test.sp").write_text(deck)
        self.proc = subprocess.Popen([BINARY, "--control=stdio", "--result=result.json",
                                      "--raw-binary-out=x.raw", "--log-level=error", "test.sp"],
                                     stdin=subprocess.PIPE, stdout=subprocess.PIPE, cwd=folder, text=True)
        self.number = 0

    def close(self):
        if self.proc.poll() is None:
            self.proc.kill()
        self.proc.wait()
        self.proc.stdin.close()
        self.proc.stdout.close()

    def result(self):
        return json.loads((self.path / "result.json").read_text())

    def message(self):
        while True:
            line = self.proc.stdout.readline()
            if not line:
                raise AssertionError("unexpected end of control output")
            item = json.loads(line)
            if item.get("event") not in ("progress", "output"):
                return item

    def ask(self, method, error=None, **params):
        self.number += 1
        print(json.dumps(dict(id=self.number, method=method, params=params)), file=self.proc.stdin, flush=True)
        item = self.message()
        if item.get("id") != self.number or item.get("error", {}).get("code") != error:
            raise AssertionError((method, item, error))
        return item.get("result")


class Retry(unittest.TestCase):
    def session(self, adaptive=0, start=0, deck=None):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        s = Session(tmp.name, deck or DECK.format(adaptive=adaptive, start=start))
        self.addCleanup(s.close)
        self.assertEqual(s.message()["event"], "started")
        self.assertEqual(s.message()["reason"], "start")
        return s

    def enable(self, s):
        before = s.ask("hello")
        self.assertNotIn("retry", before["methods"])
        self.assertFalse(before["extensions"]["retryStep/1"]["enabled"])
        s.ask("hello", "INVALID_PARAMS", enable=["unknown"])
        s.ask("retry", "UNKNOWN_METHOD", failureId="f1")
        self.assertIn("retry", s.ask("hello", enable=["retryStep/1"])["methods"])
        self.assertTrue(s.ask("hello")["extensions"]["retryStep/1"]["enabled"])

    def fail_at_step(self, s):
        self.enable(s)
        s.ask("run", until=2.9e-9)
        e = s.message()
        self.assertEqual((e["event"], e["reason"]), ("paused", "nonconvergence"))
        f = e["nonconvergence"]
        self.assertEqual((f["time"], f["nodes"], f["phase"]), (e["time"], ["a"], "step"))
        self.assertLessEqual(e["time"], 1e-9)
        self.assertGreater(e["time"] + f["dt"], 1e-9)
        self.assertEqual(e["files"][0]["path"], "test.sp")
        self.assertIsNone(s.result()["exitCode"])
        self.assertNotIn("nonconvergence", s.result())
        return e

    def test_retry(self):
        for adaptive in (0, 1):
            for start in (0, "2n"):
                with self.subTest(adaptive=adaptive, start=start):
                    s = self.session(adaptive, start)
                    event = self.fail_at_step(s)
                    token = event["failureId"]
                    before = event["points"]
                    raw = s.path / "x.raw"
                    prefix = raw.read_bytes().split(b"Binary:\n")[1] if before else b""
                    self.assertEqual(before, 0 if start else 13)
                    status = s.ask("status")
                    for field in ("reason", "failureId", "nonconvergence", "time", "points", "files"):
                        self.assertEqual(status[field], event[field])
                    for method in ("step", "run"):
                        s.ask(method, "INVALID_STATE")
                    s.ask("set", "INVALID_PARAMS", settings={"ITL4": 50})
                    s.ask("set", "INVALID_PARAMS", failureId=token, settings={"ITL4": 50, "TSTOP": 1})
                    self.assertEqual(s.ask("get")["settings"]["ITL4"], 1)
                    s.ask("retry", "STALE_FAILURE", failureId="other")
                    s.ask("retry", "NO_CHANGE", failureId=token)
                    self.assertEqual(s.ask("status"), status)
                    for limit in (50, 1, 50):
                        answer = s.ask("set", failureId=token, settings={"ITL4": limit})
                        self.assertEqual(answer["canRetry"], limit != 1)
                        self.assertFalse(answer["restart"])
                    self.assertEqual(s.ask("retry", failureId=token), {"state": "running", "retryOf": token})
                    point = s.message()
                    self.assertEqual((point["event"], point["reason"], point["retryOf"]), ("paused", "step", token))
                    self.assertEqual(point["time"], event["time"] + event["nonconvergence"]["dt"])
                    self.assertEqual(point["points"], 0 if start else before + 1)
                    if before:
                        data = raw.read_bytes().split(b"Binary:\n")[1]
                        self.assertTrue(data.startswith(prefix))
                        self.assertEqual(len(data) * before, len(prefix) * (before + 1))
                    s.ask("retry", "STALE_FAILURE", failureId=token)
                    s.ask("set", "STALE_FAILURE", failureId=token, settings={"ITL4": 2})
                    s.ask("run")
                    self.assertEqual(s.message()["event"], "completed")
                    self.assertEqual(s.message()["reason"], "end")
                    self.assertEqual(s.proc.wait(), 0)
                    self.assertNotIn("nonconvergence", s.result())
                    self.assertEqual(s.result()["messages"], [])

    def test_repeat_and_stop(self):
        for eof in (False, True):
            s = self.session()
            first = self.fail_at_step(s)
            token = first["failureId"]
            s.ask("set", failureId=token, settings={"ITL4": 2})
            s.ask("retry", failureId=token)
            second = s.message()
            self.assertEqual(second["reason"], "nonconvergence")
            self.assertEqual(second["retryOf"], token)
            self.assertNotEqual(second["failureId"], token)
            self.assertFalse(second["canRetry"])
            self.assertEqual(second["time"], first["time"])
            self.assertEqual(second["nonconvergence"]["dt"], first["nonconvergence"]["dt"])
            s.ask("retry", "STALE_FAILURE", failureId=token)
            if eof:
                s.proc.stdin.close()
            else:
                s.ask("finish")
            end = s.message()
            self.assertEqual((end["reason"], end["exit"], end["points"]), ("request", 0, first["points"]))
            self.assertEqual(s.proc.wait(), 0)
            self.assertNotIn("nonconvergence", s.result())

    def test_an_extra_failed_trial_does_not_change_the_waveform(self):
        # An additional rejected Newton trial may not advance the state of
        # devices, the history of a delay line or a random source.
        pulse = "V2 b 0 pulse(0 1 1.2n 0.1n 0.1n 1n 4n)\n"
        for adaptive in (0, 1):
            for extra in (pulse + "R2 b c 1k\nC2 c 0 0.2p",
                          pulse + "R2 b c 50\nT2 c 0 d 0 Z0=50 TD=0.5n\nR3 d 0 100",
                          pulse + "V3 q 0 1\nR2 q c 1k\nS2 c 0 b 0 sw1\n.model sw1 SW(RON=5 ROFF=1meg VT=0.5)",
                          ".options seed=123\nV2 b 0 TRRANDOM(1 0.2n 1.2n 2 0)\nR2 b 0 1k"):
                with self.subTest(adaptive=adaptive, extra=extra):
                    deck = DECK.format(adaptive=adaptive, start=0).replace(".tran", extra + "\n.tran")
                    data = []
                    for limits in ((50,), (2, 50)):
                        s = self.session(deck=deck)
                        event = self.fail_at_step(s)
                        for limit in limits:
                            token = event["failureId"]
                            s.ask("set", failureId=token, settings={"ITL4": limit})
                            s.ask("retry", failureId=token)
                            event = s.message()
                        self.assertEqual(event["reason"], "step")
                        s.ask("run")
                        self.assertEqual(s.message()["event"], "completed")
                        self.assertEqual(s.message()["exit"], 0)
                        self.assertEqual(s.proc.wait(), 0)
                        data.append((s.path / "x.raw").read_bytes().split(b"Binary:\n")[1])
                    self.assertEqual(*data)

    def test_step_and_temperature_do_not_share_settings_or_ids(self):
        deck = DECK.format(adaptive=1, start=0).replace(".end", ".param k=1\n.step param k list 2 3\n.temp 30 40\n.end")
        s = self.session(deck=deck)
        self.enable(s)
        s.ask("run")
        seen = set()
        for value in (2, 3):
            for degrees in (30, 40):
                if seen:
                    self.assertEqual(s.message()["event"], "started")
                paused = s.message()
                self.assertEqual(paused["reason"], "nonconvergence")
                self.assertEqual(paused["nonconvergence"]["step"]["value"], value)
                self.assertEqual(paused["nonconvergence"]["temperature"], degrees)
                self.assertEqual(s.ask("get")["settings"]["ITL4"], 1)
                self.assertNotIn(paused["failureId"], seen)
                seen.add(paused["failureId"])
                s.ask("set", failureId=paused["failureId"], settings={"ITL4": 50})
                s.ask("retry", failureId=paused["failureId"])
                self.assertEqual(s.message()["reason"], "step")
                s.ask("run")
                self.assertEqual(s.message()["event"], "completed")
        self.assertEqual(s.message()["reason"], "end")
        self.assertEqual(s.proc.wait(), 0)

    def test_disabled_or_too_late(self):
        s = self.session()
        s.ask("step")
        self.assertEqual(s.message()["reason"], "step")
        s.ask("hello", "INVALID_STATE", enable=["retryStep/1"])
        s.ask("run")
        self.assertEqual(s.message()["exit"], 1)
        self.assertEqual(s.proc.wait(), 1)
        self.assertEqual(s.result()["nonconvergence"]["nodes"], ["a"])

    def test_step_limit_is_not_a_newton_failure(self):
        s = self.session(deck="limit\nV1 a 0 1\nR1 a 0 1k\n.options itl5=1\n.tran 1n 10n\n.end\n")
        self.enable(s)
        s.ask("run")
        self.assertEqual(s.message()["exit"], 1)
        self.assertEqual(s.proc.wait(), 1)
        self.assertNotIn("nonconvergence", s.result())


if __name__ == "__main__":
    unittest.main()

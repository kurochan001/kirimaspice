#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""A run that another program follows and controls, --control=stdio
(docs/RUN_CONTROL.md). What a controlled run writes is compared with what the
same netlist writes without it, bit for bit."""

import argparse
import json
import os
import random
import re
import signal
import struct
import subprocess
import sys
import tempfile
import time
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

BINARY = ""
LONG = 120  # seconds, for a computer that has much to do

RC = "V1 in 0 PULSE(0 1 0 1n 1n 5u 10u)\nR1 in out 1k\nC1 out 0 1n\n"
RECTIFIER = "V1 in 0 SIN(0 5 1k)\nD1 in out dd\nC1 out 0 1u\nR1 out 0 1k\n.model dd d(is=1e-14 rs=1 cjo=2p tt=5n)\n"
OSCILLATOR = ("VDD vdd 0 1.8\n" + "".join(
    f"MP{k} n{(k + 1) % 5} n{k} vdd vdd pp W=4u L=0.5u\nMN{k} n{(k + 1) % 5} n{k} 0 0 nn W=2u L=0.5u\nC{k} n{k} 0 20f\n" for k in range(5))
    + ".model nn nmos(vto=0.5 kp=120u lambda=0.05)\n.model pp pmos(vto=-0.5 kp=40u lambda=0.05)\n.ic v(n0)=0 v(n1)=1.8\n")
LINE = "V1 a 0 PULSE(0 1 1n 0.1n 0.1n 4n 10n)\nR1 a b 50\nT1 b 0 c 0 Z0=50 TD=2n\nR2 c 0 100\n"
# Name: elements, and the rest with the integration method and the kind of steps
CIRCUITS = {
    "fixed trapezoidal": (RC, ".tran 10n 20u"),
    "adaptive trapezoidal": (RECTIFIER, ".options adaptive_step=1\n.tran 10u 3m"),
    "adaptive gear": (OSCILLATOR, ".options adaptive_step=1 method=gear\n.tran 20p 5n uic"),
    "fixed gear2": (OSCILLATOR, ".options method=gear2\n.tran 10p 4n"),
    "fixed tr-bdf2": (RECTIFIER, ".options method=trbdf2\n.tran 5u 3m"),
    "transmission line": (LINE, ".tran 0.1n 30n"),
    "late start": (RC, ".tran 10n 20u 7u"),
    "initial conditions": (RC, ".ic v(out)=0.5\n.tran 10n 20u uic"),
    "saved signals": (RC, ".save v(out) i(v1)\n.tran 10n 20u"),
    "currents": (RECTIFIER, ".options savecurrents\n.tran 5u 2m"),
}


def netlist(elements, lines):
    return f"a circuit\n{elements}{lines}\n.end\n"


def plots(path):
    """The plots of a binary raw file: name, variables, promised points and the bytes of the points"""
    data, at, found = path.read_bytes(), 0, []
    while at < len(data):
        end = data.index(b"Binary:\n", at) + 8
        head = data[at:end].decode()
        count, points = (int(re.search(rf"No\. {what}: *(\d+) *\n", head)[1]) for what in ("Variables", "Points"))
        variables = [line.split()[1:] for line in head[head.index("Variables:\n") + 11:].splitlines()[:count]]
        at = end + 8 * count * points
        found.append((re.search("Plotname: (.*)", head)[1], variables, points, data[end:at]))
    return found


def times(plot):
    _, variables, _, data = plot
    return [struct.unpack_from("=d", data, k)[0] for k in range(0, len(data), 8 * len(variables))]


class Session:
    """The other program"""

    def __init__(self, folder, text, *options, start=None):
        self.folder, self.id = Path(folder), 0
        (self.folder / "x.sp").write_text(text)
        self.raw = self.folder / "x.raw"
        # The first requests are there before it starts
        requests, self.requests = os.pipe()
        for method, params in start or []:
            self.send(method, **params)
        self.process = subprocess.Popen([BINARY, "--control=stdio", "--log-level=warning", f"--raw-binary-out={self.raw}", *options, "x.sp"],
                                        cwd=folder, stdin=requests, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.guard = subprocess.Popen([sys.executable, "-c", f"import time, os; time.sleep({LONG}); os.kill({self.process.pid}, 9)"])
        os.close(requests)
        self.events = []

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.guard.kill()
        self.guard.wait()
        self.process.kill()
        self.process.wait()
        self.process.stdout.close()
        self.process.stderr.close()
        self.close()

    def close(self):
        """The end of the requests"""
        if self.requests is not None:
            os.close(self.requests)
        self.requests = None

    def write(self, line):
        text = line.encode() + b"\n"
        try:
            while text:
                text = text[os.write(self.requests, text):]
        except BrokenPipeError:
            pass  # It has ended, and what it wrote before says so

    def send(self, method, **params):
        self.id += 1
        self.write(json.dumps({"id": self.id, "method": method, **({"params": params} if params else {})}))
        return self.id

    def read(self):
        line = self.process.stdout.readline()
        if not line:
            raise AssertionError(f"no more lines after {self.events[-3:]}: {self.process.stderr.read()!r}")
        message = json.loads(line)
        if "event" in message:
            self.events.append(message)
        return message

    def ask(self, method, **params):
        """The answer. The events before it are in self.events"""
        number = self.send(method, **params)
        while (message := self.read()).get("id") != number:
            pass
        return message

    def until(self, *names):
        while (message := self.read()).get("event") not in names:
            pass
        return message

    def rest(self):
        """The last event and the exit code"""
        last = self.until("finished")
        if self.process.stdout.read():
            raise AssertionError("something follows the last event")
        return last, self.process.wait()

    def text(self):
        return "".join(event["text"] for event in self.events if event["event"] == "output")


def batch(folder, text, *options, code=0):
    folder = Path(folder)
    (folder / "x.sp").write_text(text)
    done = subprocess.run([BINARY, "--log-level=warning", f"--raw-binary-out={folder / 'x.raw'}", *options, "x.sp"], cwd=folder,
                          capture_output=True, timeout=LONG, check=False)
    if done.returncode != code:
        raise AssertionError(f"exit code {done.returncode}: {done.stderr!r}")
    return done.stdout.decode()


class Case(unittest.TestCase):
    def setUp(self):
        for name in ("folder", "other"):
            folder = tempfile.TemporaryDirectory()
            self.addCleanup(folder.cleanup)
            setattr(self, name, Path(folder.name))

    def session(self, text, *options, start=None):
        run = Session(self.folder, text, *options, start=start)
        self.addCleanup(run.__exit__)
        return run


class PausesTests(Case):
    def test_no_pause_changes_a_value(self):
        def check(item):
            name, (elements, lines) = item
            text, chance = netlist(elements, lines), random.Random(name)
            with tempfile.TemporaryDirectory() as plain, tempfile.TemporaryDirectory() as paused:
                batch(plain, text)
                expected, = plots(Path(plain) / "x.raw")
                instants = times(expected)
                with Session(paused, text) as run:
                    where = [run.until("paused")]
                    while where[-1]["event"] == "paused":
                        # Half of them by a number of steps, the others by a time
                        if chance.random() < 0.5:
                            run.send("step", count=chance.randint(1, max(1, len(instants) // 40)))
                        else:
                            after = where[-1]["time"]
                            run.send("run", until=after + chance.random() * instants[-1] / 20)
                        where.append(run.until("paused", "completed"))
                        whole = plots(run.raw)[0] if run.raw.exists() else None
                        # The file has every point that the event counts
                        if where[-1]["points"] and (whole[2] != where[-1]["points"] or times(whole)[-1] != where[-1]["time"]):
                            return f"{name}: the file has {whole[2]} points after {where[-1]}"
                    last, code = run.rest()
                    if (last["reason"], code, plots(run.raw)) != ("end", 0, [expected]):
                        return f"{name}: {last}, exit code {code}, or other values"
                    if len(where) < 40:
                        return f"{name}: only {len(where)} pauses"
            return None

        with ThreadPoolExecutor(5) as pool:
            self.assertEqual([wrong for wrong in pool.map(check, CIRCUITS.items()) if wrong], [])

    def test_pauses_on_request_while_it_computes(self):
        text = netlist(OSCILLATOR, ".tran 0.5p 10n")
        batch(self.other, text)
        run = self.session(text, start=[("run", {})])
        chance, reasons = random.Random(5), []
        while True:
            time.sleep(chance.random() / 100)
            run.send("pause")
            stop = run.until("paused", "completed")
            if stop["event"] == "completed":
                break
            reasons.append(stop["reason"])
            self.assertEqual(run.ask("status")["result"], {"analysis": "tran", "plot": 0, "time": stop["time"], "points": stop["points"],
                                                           "pace": None, "state": "paused"})
            self.assertEqual(run.ask("pause")["result"], {"state": "paused"}, "a second one changes nothing")
            run.send("run")
        self.assertEqual(set(reasons), {"request"})
        self.assertEqual(run.rest()[1], 0)
        self.assertEqual(plots(run.raw), plots(self.other / "x.raw"))

    def test_a_run_begins_paused_unless_it_is_told_to_go(self):
        run = self.session(netlist(RC, ".op\n.tran 10n 20u"))
        first = run.until("paused")
        self.assertEqual(first, {"event": "paused", "reason": "start", "time": 0.0, "points": 1})
        self.assertEqual([e["event"] for e in run.events if e["event"] not in ("output", "progress")],
                         ["started", "completed", "started", "paused"])
        self.assertEqual(run.events[0], {"event": "started", "analysis": "op", "plot": 0})
        self.assertEqual(plots(run.raw)[1][2], 1, "the point at time 0 can be read already")
        self.assertEqual(run.ask("run")["result"], {"state": "running"})
        self.assertEqual(run.rest(), ({"event": "finished", "reason": "end", "exit": 0}, 0))
        with Session(self.other, netlist(RC, ".tran 10n 20u"), start=[("step", {"count": 3})]) as run:
            self.assertEqual(run.until("paused")["points"], 4, "the initial point is no step")
        with Session(self.other, netlist(RC, ".tran 10n 20u"), start=[("run", {})]) as run:
            self.assertEqual(run.rest()[1], 0)
            self.assertNotIn("paused", [e["event"] for e in run.events])

    def test_it_stops_at_the_first_point_from_a_time_on(self):
        # An instant of the grid counts although the steps up to it have been rounded
        run = self.session(netlist(RC, ".tran 10n 20u"))
        run.until("paused")
        for until, expected in ((3e-6, 3e-6), (3.004e-6, 3.01e-6), (1.2e-5, 1.2e-5), (1.99999e-5, 2e-5)):
            run.send("run", until=until)
            stop = run.until("paused")
            self.assertEqual(stop["reason"], "until")
            self.assertAlmostEqual(stop["time"], expected, delta=1e-14)
        # The end is a point like the others
        run.send("run")
        self.assertEqual(run.until("completed")["time"], stop["time"])

    def test_points_before_the_start_of_the_results(self):
        run = self.session(netlist(RC, ".tran 10n 20u 7u"))
        self.assertEqual(run.until("started"), {"event": "started", "analysis": "tran", "plot": 0, "start": 7e-6, "stop": 2e-5} | {
            key: run.events[-1][key] for key in ("start", "stop")})
        run.until("paused")
        run.send("step", count=5)
        stop = run.until("paused")
        self.assertEqual((stop["reason"], stop["points"], stop["time"] < 7e-6), ("step", 0, True))
        run.send("run", until=7e-6)
        stop = run.until("paused")
        self.assertEqual(stop["points"], 1)
        self.assertAlmostEqual(stop["time"], 7e-6, delta=1e-15)


class FileTests(Case):
    def test_everything_else_is_that_of_an_ordinary_run(self):
        text = netlist(RC, ".op\n.dc V1 0 1 0.1\n.tran 10n 20u\n.ac dec 5 1k 1meg\n.tran 20n 10u\n.print tran v(out)\n.print dc v(out)\n"
                           ".measure tran top max v(out)\n.four 100k v(out)")
        options = ("--raw-out=t.raw", "-o", "x.ssf")
        printed = batch(self.other, text, *options)
        run = self.session(text, *options, start=[("run", {})])
        self.assertEqual(run.rest()[1], 0)
        self.assertEqual(run.text(), printed)
        self.assertEqual(plots(run.raw), plots(self.other / "x.raw"))
        self.assertEqual([p[0] for p in plots(run.raw)], ["DC Sweep", "DC Operating Point", "Transient Analysis", "Transient Analysis"])
        self.assertEqual({p.name for p in self.folder.iterdir()}, {p.name for p in self.other.iterdir()})
        for name in ("t.raw", "x_ac.csv"):
            here, there = ([line for line in (folder / name).read_text().splitlines() if "Date" not in line and "Time:" not in line] for folder in (self.folder, self.other))
            self.assertEqual(here, there, name)
        named = [(e["event"], e["analysis"], e.get("plot"), e.get("points")) for e in run.events if e["event"] in ("started", "completed")]
        points = [p[2] for p in plots(run.raw)]
        self.assertEqual(named, [("started", "dc", 0, None), ("completed", "dc", 0, points[0]), ("started", "op", 1, None), ("completed", "op", 1, 1),
                                 ("started", "tran", 2, None), ("completed", "tran", 2, points[2]), ("started", "tran", 3, None),
                                 ("completed", "tran", 3, points[3]), ("started", "ac", None, None), ("completed", "ac", None, None)])

    def test_the_plots_of_a_noise_analysis_are_counted(self):
        text = netlist(RC.replace("V1 in 0", "V1 in 0 AC 1"), ".op\n.noise v(out) V1 dec 2 1k 1meg\n.noise v(out) V1 dec 5 1k 1meg")
        printed = batch(self.other, text)
        run = self.session(text, start=[("run", {})])
        self.assertEqual(run.rest()[1], 0)
        self.assertEqual(run.text(), printed)
        self.assertEqual(plots(run.raw), plots(self.other / "x.raw"))
        numbers = [(e["analysis"], e["plot"]) for e in run.events if e["event"] == "completed"]
        self.assertEqual(numbers, [("op", 0), ("noise", 1), ("noise", 3)])
        found = plots(run.raw)
        self.assertEqual([(found[k][0], found[k][2]) for k in (1, 3)], [("Noise Spectral Density Curves", 7), ("Noise Spectral Density Curves", 16)])

    def test_long_results_come_in_parts(self):
        # A line longer than one part, with characters of three bytes
        word = "\u4e2d" * 30_000
        text = netlist(RC, f".control\ntran 10n 200u\necho a{word}\n.endc").replace(".control\n", ".print tran v(in) v(out)\n.control\n")
        printed = batch(self.other, text)
        run = self.session(text, start=[("run", {})])
        self.assertEqual(run.rest()[1], 0)
        parts = [e["text"] for e in run.events if e["event"] == "output"]
        self.assertGreater(len(printed.encode()), 400_000)
        self.assertLessEqual(max(len(part.encode()) for part in parts), 65536)
        self.assertEqual("".join(parts), printed)

    def test_the_file_is_whole_after_a_kill(self):
        text = netlist(OSCILLATOR, ".tran 0.2p 20n")
        run = self.session(text, start=[("run", {})])
        while (seen := run.until("progress"))["points"] < 2000:
            pass
        run.process.send_signal(signal.SIGKILL)
        run.process.wait()
        plot, = plots(run.raw)
        self.assertGreaterEqual(plot[2], seen["points"])
        instants = times(plot)
        self.assertEqual((len(instants), instants), (plot[2], sorted(instants)))

    def test_several_transients_of_a_netlist(self):
        text = netlist(RC.replace("1k", "{r}"), ".param r=1k\n.step param r list 500 1k 2k\n.tran 10n 20u")
        batch(self.other, text)
        run = self.session(text)
        run.until("paused")
        run.send("run", until=5e-6)
        run.until("paused")
        # Later than the end of this transient. It does not reach into the next one
        run.send("run", until=1.0)
        last, code = run.rest()
        self.assertEqual((last["reason"], code), ("end", 0))
        self.assertEqual([e["event"] for e in run.events].count("paused"), 2)
        self.assertEqual([e["plot"] for e in run.events if e["event"] == "completed"], [0, 1, 2])
        self.assertEqual(plots(run.raw), plots(self.other / "x.raw"))

    def test_a_transient_whose_result_a_command_reads(self):
        text = netlist(RC, ".control\ntran 10n 20u\nmeas tran top max v(out)\necho $&top\ntran 20n 5u\n.endc")
        printed = batch(self.other, text)
        run = self.session(text)
        # The first one has run together with the netlist, the second one can be followed
        self.assertEqual(run.until("paused")["reason"], "start")
        self.assertEqual([e["plot"] for e in run.events if e["event"] == "started"], [0, 1])
        run.send("run")
        self.assertEqual(run.rest()[1], 0)
        self.assertEqual((run.text(), plots(run.raw)), (printed, plots(self.other / "x.raw")))

    def test_results_of_commands_have_no_events(self):
        text = netlist(RC, ".control\ntran 10n 20u\nlinearize v(out)\nfft v(out)\nprint v(out)[1]\n.endc")
        printed = batch(self.other, text)
        run = self.session(text, start=[("run", {})])
        self.assertEqual(run.rest()[1], 0)
        self.assertEqual([(e["event"], e["analysis"]) for e in run.events if "analysis" in e], [("started", "tran"), ("completed", "tran")])
        self.assertEqual((run.text(), plots(run.raw)), (printed, plots(self.other / "x.raw")))

    def test_without_a_raw_file(self):
        (self.folder / "x.sp").write_text(netlist(RC, ".tran 10n 20u"))
        done = subprocess.run([BINARY, "--control", "stdio", "x.sp"], cwd=self.folder, capture_output=True, timeout=LONG, check=False,
                              input=b'{"id":1,"method":"step","params":{"count":3}}\n{"id":2,"method":"finish"}\n')
        lines = [json.loads(line) for line in done.stdout.splitlines()]
        self.assertEqual(lines[0], {"event": "started", "analysis": "tran", "start": 0.0, "stop": lines[0]["stop"]})
        self.assertEqual((done.returncode, lines[-1]["reason"]), (0, "request"))
        self.assertEqual([p.name for p in self.folder.iterdir()], ["x.sp"])

    def test_a_file_that_cannot_be_written(self):
        run = self.session(netlist(RC, ".tran 10n 20u"), "--raw-binary-out=none/x.raw", start=[("run", {})])
        last, code = run.rest()
        self.assertEqual((last["reason"], last["exit"], code), ("error", 2, 2))


class EndsTests(Case):
    TEXT = netlist(RC, ".tran 10n 20u\n.ac dec 5 1k 1meg\n.measure tran top max v(out)")

    def stopped(self, run, points):
        """The file has the points of the transient, and nothing comes after it"""
        plot, = plots(run.raw)
        self.assertEqual(plot[2], points)
        self.assertEqual((run.text(), sorted(p.name for p in self.folder.iterdir())), ("", ["x.raw", "x.sp"]))

    def test_a_stop_keeps_the_points(self):
        run = self.session(self.TEXT, "-o", "x.ssf")
        run.until("paused")
        run.send("step", count=99)
        stop = run.until("paused")
        self.assertEqual(run.ask("finish"), {"id": run.id, "result": {}})
        self.assertEqual(run.rest(), ({"event": "finished", "reason": "request", "exit": 0, "analysis": "tran", "plot": 0,
                                       "time": stop["time"], "points": 100}, 0))
        self.stopped(run, 100)

    def test_a_stop_while_it_computes(self):
        run = self.session(netlist(OSCILLATOR, ".tran 0.2p 20n"), start=[("run", {})])
        run.until("progress")
        run.send("finish")
        last, code = run.rest()
        self.assertEqual((last["reason"], code), ("request", 0))
        self.stopped(run, last["points"])

    def test_the_other_program_ends(self):
        for paused in (True, False):
            with self.subTest(paused=paused):
                run = self.session(netlist(OSCILLATOR, ".tran 0.2p 20n"), start=[] if paused else [("run", {})])
                run.until("paused" if paused else "progress")
                run.close()
                last, code = run.rest()
                self.assertEqual((last["reason"], code), ("request", 0))
                self.stopped(run, last["points"])
                # The same when nobody reads its lines either
                run = self.session(netlist(OSCILLATOR, ".tran 0.2p 20n"), start=[] if paused else [("run", {})])
                run.until("paused" if paused else "progress")
                run.process.stdout.close()
                run.close()
                self.assertEqual(run.process.wait(), 0)
                self.assertGreater(plots(run.raw)[0][2], 0)

    def test_nobody_reads_its_lines(self):
        run = self.session(netlist(OSCILLATOR, ".tran 0.2p 20n"), start=[("run", {})])
        run.until("progress")
        run.process.stdout.close()
        self.assertEqual(run.process.wait(), 0)
        self.assertLess(times(plots(run.raw)[0])[-1], 2e-8, "it has ended early")

    def test_an_analysis_that_fails(self):
        # Two sources that disagree from 5 us on
        text = netlist("V1 a 0 PWL(0 1 5u 1 5.1u 2)\nV2 a 0 1\nR1 a 0 1k\nC1 a b 1n\nR2 b 0 1k\n", ".tran 0.1u 20u")
        error = batch(self.other, text, code=1)
        run = self.session(text, start=[("run", {})])
        last, code = run.rest()
        self.assertEqual((last["reason"], last["exit"], code, run.text()), ("error", 1, 1, error))

    def test_a_netlist_with_an_error(self):
        run = self.session("a circuit\nR1 a\n.tran 1n 1u\n.end\n")
        self.assertEqual(run.rest(), ({"event": "finished", "reason": "error", "exit": 2}, 2))
        self.assertIn(b"line 2", run.process.stderr.read())


class RequestsTests(Case):
    def test_what_is_refused_changes_nothing(self):
        run = self.session(netlist(RC, ".tran 10n 20u"))
        run.until("paused")
        run.send("step", count=10)
        stop = run.until("paused")
        state = run.ask("status")["result"]
        for line, number, code in (
                ("", 7, None), ("[]", None, "INVALID_REQUEST"), ("{", None, "INVALID_REQUEST"), ("run", None, "INVALID_REQUEST"),
                ('{"method":"run"}', None, "INVALID_REQUEST"), ('{"id":null,"method":"run"}', None, "INVALID_REQUEST"),
                ('{"id":1.5,"method":"run"}', None, "INVALID_REQUEST"), ('{"id":7}', 7, "INVALID_REQUEST"),
                ('{"id":7,"method":3}', 7, "INVALID_REQUEST"), ('{"id":7,"method":"run","param":{}}', 7, "INVALID_REQUEST"),
                ('{"id":7,"method":"run","params":[1]}', 7, "INVALID_REQUEST"), ('{"id":7,"method":"go"}', 7, "UNKNOWN_METHOD"),
                ('{"id":7,"method":"run","params":{"to":1}}', 7, "INVALID_PARAMS"),
                ('{"id":7,"method":"run","params":{"until":"1u"}}', 7, "INVALID_PARAMS"),
                ('{"id":7,"method":"run","params":{"until":-1}}', 7, "INVALID_PARAMS"),
                ('{"id":7,"method":"run","params":{"until":%r}}' % stop["time"], 7, "INVALID_PARAMS"),
                ('{"id":7,"method":"run","params":{"until":1e999}}', None, "INVALID_REQUEST"),
                ('{"id":7,"method":"step","params":{"count":0}}', 7, "INVALID_PARAMS"),
                ('{"id":7,"method":"step","params":{"count":-1}}', 7, "INVALID_PARAMS"),
                ('{"id":7,"method":"step","params":{"count":1.5}}', 7, "INVALID_PARAMS"),
                ('{"id":7,"method":"pace"}', 7, "INVALID_PARAMS"), ('{"id":7,"method":"pace","params":{"rate":0}}', 7, "INVALID_PARAMS"),
                ('{"id":7,"method":"pause","params":{"now":true}}', 7, "INVALID_PARAMS"),
                ('{"id":7,"method":"finish","params":{"now":true}}', 7, "INVALID_PARAMS"),
                ('{"id":7,"method":"run","x":"' + "y" * 3_000_000 + '"}', None, "INVALID_REQUEST"),
                ("[" * 200_000, None, "INVALID_REQUEST")):
            with self.subTest(line=line[:60]):
                run.write(line)
                if code is None:
                    continue  # An empty line has no answer
                answer = run.read()
                self.assertEqual((answer["id"], answer["error"]["code"]), (number, code))
                self.assertTrue(answer["error"]["message"])
        self.assertEqual(run.ask("status")["result"], state)
        self.assertEqual(run.ask("hello")["result"]["schema"], "kirimaspice.control/1")
        # The numbers of requests may be names
        run.write('{"id":"last","method":"finish","params":{}}\r')
        self.assertEqual(run.read(), {"id": "last", "result": {}})
        self.assertEqual(run.rest()[1], 0)

    def test_the_methods_that_it_names(self):
        run = self.session(netlist(RC, ".tran 10n 20u"))
        run.until("paused")
        answer = run.ask("hello")["result"]
        self.assertEqual(answer["tool"]["name"], "kirimaspice")
        self.assertEqual(answer["methods"][-1], "finish")
        # So slow that the run is still there for the last one
        for method in ["pace", *answer["methods"]]:
            self.assertIn("result", run.ask(method, **({"rate": 1e-10} if method == "pace" else {})), method)
        self.assertEqual(run.rest()[0]["reason"], "request")

    def test_the_pace(self):
        # 20 us at 40 us in one second. A busy computer can only take longer
        run = self.session(netlist(RC, ".tran 10n 20u"))
        run.until("paused")
        self.assertEqual(run.ask("pace", rate=4e-5)["result"], {"state": "paused"})
        begun = time.monotonic()
        run.send("run", until=1e-5)
        run.until("paused")
        self.assertGreater(time.monotonic() - begun, 0.24)
        self.assertGreaterEqual(sum(e["event"] == "progress" for e in run.events), 2, "it tells where it is")
        # Much slower, and a pause does not wait for the next step
        run.ask("pace", rate=1e-10)
        run.send("run")
        run.until("progress")
        self.assertEqual(run.ask("pause")["result"], {"state": "pausing"})
        self.assertEqual(run.until("paused")["reason"], "request")
        # Another pace counts at once, also while it waits for the next step
        run.send("run")
        run.until("progress")
        self.assertEqual(run.ask("pace", rate=None)["result"], {"state": "running"})
        self.assertEqual(run.rest()[1], 0)


class CommandLineTests(Case):
    def test_the_option(self):
        for option in ("--control=socket", "--control"):
            done = subprocess.run([BINARY, option], cwd=self.folder, capture_output=True, timeout=LONG, check=False)
            self.assertEqual((done.returncode, done.stdout), (2, b""))
        self.assertIn(b"--control stdio", subprocess.run([BINARY, "--help"], capture_output=True, timeout=LONG, check=True).stdout)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", required=True)
    known, rest = parser.parse_known_args()
    BINARY = os.path.abspath(known.binary)
    unittest.main(argv=[sys.argv[0], *rest])

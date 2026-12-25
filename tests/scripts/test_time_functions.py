#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Integrals and delays in the expressions of elements: sdt(), idt(), idtmod(),
delay() and absdelay(), against the analytic solution in the transient, the
operating point and AC."""
import argparse
import math
from pathlib import Path
import sys
import unittest

import test_behavioral_elements
from test_behavioral_elements import in_parallel, run_deck

KHZ = 2 * math.pi * 1e3

# a: a sine of 1 V and 1 kHz, 0.7 V in an operating point; d: a pulse with
# edges of 1 us
BENCH = """functions over the time
V1 a 0 DC 0.7 AC 1 SIN(0 1 1k)
Vd d 0 PULSE(0 1 1u 1u 1u 100u 300u)
R1 a 0 1k
R2 d 0 1k
Rx x 0 1k
{line}
{options}
{analysis}
.end
"""

METHODS = ("", ".options method=gear", ".options method=tr_bdf2", ".options method=ndf2",
           ".options adaptive_step=1", ".options adaptive_step=1 method=tr_bdf2",
           ".options adaptive_step=1 method=gear3")


def sine(t):
    return math.sin(KHZ * t)


def before_zero_at_rest(function):
    """What a delay reads: before time 0 the value at time 0"""
    return lambda t: function(max(t, 0.0))


def pulse(t):
    t = max(t - 1e-6, 0.0) % 300e-6
    return min(t / 1e-6, 1.0, max(0.0, (102e-6 - t) / 1e-6))


def integral(t):
    """Of 1e4 times the sine"""
    return 1e4 * (1 - math.cos(KHZ * t)) / KHZ


# The element that gives x: its value in time and the largest error. That of
# an integral is the method's: the steps are 5 us and the integral is 3.2 at
# most. A straight line between points 5 us apart misses a sine by 1.3e-4.
WAVEFORMS = {
    "B1 x 0 V=sdt(V(a)*1e4)": (integral, 4e-3),
    "E1 x 0 VALUE={IDT(V(a)*1e4, -2)}": (lambda t: integral(t) - 2, 4e-3),
    "G1 0 x VALUE={sdt(V(a)*1e4)/1k}": (integral, 4e-3),
    "B1 x 0 V=f(V(a))+f(0)\n.func f(q) {sdt(q*1e4, 0.5)}": (lambda t: integral(t) + 1, 4e-3),
    "B1 x 0 V=sdt(ddt(V(a)+3))": (sine, 1e-9),
    "B1 x 0 V=ddt(sdt(V(a)))": (sine, 1e-9),
    "B1 x 0 V=sin(2*pi*idtmod(3k,0,1))": (lambda t: math.sin(3 * KHZ * t), 1e-9),
    "B1 x 0 V=idtmod(3k,0.25)": (lambda t: 0.25 + 3e3 * t, 1e-9),
    "B1 x 0 V=delay(V(a),0)": (sine, 1e-9),
    "B1 x 0 V=delay(V(a),1.3u)": (before_zero_at_rest(lambda t: sine(max(t - 1.3e-6, 0))), 1.3e-4),
    "B1 x 0 V=absdelay(V(a),100u,20u)": (lambda t: sine(max(t - 20e-6, 0)), 1.3e-4),
    "B1 x 0 V=delay(V(a),50u*(1+V(a)),100u)": (lambda t: sine(max(t - 50e-6 * (1 + sine(t)), 0)), 1.3e-4),
    # The corners of the pulse have points where they arrive
    "B1 x 0 V=delay(V(d),37.3u)": (lambda t: pulse(t - 37.3e-6), 1e-8),
    "B1 x 0 V=delay(delay(V(d),20u),13.3u)": (lambda t: pulse(t - 33.3e-6), 1e-8),
    "B1 x 0 V=delay(V(d),20u)+2*delay(V(d),61.7u)": (lambda t: pulse(t - 20e-6) + 2 * pulse(t - 61.7e-6), 1e-8),
}

# The value of x in the operating point, and its small signal at 1 kHz
ACROSS = 1 / (1j * KHZ)
LATER = complex(math.cos(KHZ * 50e-6), -math.sin(KHZ * 50e-6))
SMALL_SIGNALS = {
    "B1 x 0 V=1k*sdt(V(a))": (0.0, 1e3 * ACROSS),
    "B1 x 0 V=idt(1k*V(a), 3)": (3.0, 1e3 * ACROSS),
    "B1 x 0 V=idt(1k*V(a), 2*V(a), 1)": (1.4, 2.0),  # held at its initial value
    "B1 x 0 V=idtmod(1k*V(a), 5.25, 2, -1)": (-0.75, 1e3 * ACROSS),
    "B1 x 0 V=delay(V(a)^2, 50u)": (0.49, 1.4 * LATER),
    "B1 x 0 V=delay(V(a), 1m, 50u)": (0.7, LATER),
    "B1 x 0 V=sdt(ddt(V(a))) + ddt(sdt(V(a)))": (0.7 - 0.7, 2.0),
    "B1 x 0 V=delay(1k*sdt(V(a)), 50u)": (0.0, 1e3 * ACROSS * LATER),
}

ERRORS = {
    "B1 x 0 V=sdt()": "sdt() takes 1 to 3 arguments, not 0",
    "B1 x 0 V=ddt(V(a),1)": "ddt() takes 1 argument, not 2",
    "B1 x 0 V=delay(V(a))": "delay() takes 2 to 3 arguments, not 1",
    "B1 x 0 V=delay(V(a),1n": "delay( has no closing bracket",
    "B1 x 0 V=delay(V(a),-1n)": "the delay of delay() is -1e-09",
    "B1 x 0 V=delay(V(a),1n,-1n)": "the longest delay of delay() is -1e-09",
    "B1 x 0 V=idtmod(V(a),0,0)": "the modulus of idtmod() is 0",
    "B1 x 0 V=delay(V(a),1u*V(a))": "the time of a delay()",  # below 0 with the sine
    "B1 x 0 V=idtmod(V(a),0,-1-V(d))": "the modulus of an idtmod()",
}


class TimeFunctions(unittest.TestCase):
    def transients(self, lines, methods, analysis=".tran 5u 2m"):
        """The points (time, v(x)) for each line and method"""
        runs = in_parallel(
            lambda run: run_deck(BENCH.format(line=run[0], options=run[1], analysis=analysis)),
            [(line, options) for line in lines for options in methods])
        for (line, options), (result, plots, _) in runs.items():
            with self.subTest(line=line, options=options):
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertNotIn("warning", result.stderr)
                plot = plots["Transient Analysis"]
                self.assertGreater(len(plot["time"]), 400)
                yield line, options, list(zip(plot["time"], plot["v(x)"]))

    def test_waveforms(self):
        for line, _, points in self.transients(WAVEFORMS, METHODS):
            exact, largest = WAVEFORMS[line]
            for t, value in points:
                self.assertLessEqual(abs(value - exact(t)), largest, t)

    def test_start_from_the_initial_conditions(self):
        # Under UIC an integral starts at its initial value, and a delay gives
        # the value at time 0 until its time has passed
        lines = {
            "B1 x 0 V=idt(V(a)*1e4, 1)": (lambda t: integral(t) + 1, 4e-3),
            "Vc c 0 2\nRc c 0 1\nB1 x 0 V=delay(V(c)+V(a), 30u)": (lambda t: 2 + sine(max(t - 30e-6, 0)), 1.3e-4),
        }
        for line, _, points in self.transients(lines, METHODS, ".tran 5u 2m uic"):
            exact, largest = lines[line]
            for t, value in points:
                self.assertLessEqual(abs(value - exact(t)), largest, t)

    def test_a_folded_integral(self):
        # 3000 per second in the range from -0.5 to 0.5. At the fold itself
        # rounding decides
        for _, _, points in self.transients(["B1 x 0 V=idtmod(3k,0.25,1,-0.5)"], METHODS):
            for t, value in points:
                self.assertGreaterEqual(value, -0.5)
                self.assertLessEqual(value, 0.5 + 1e-12)
                turns = 0.25 + 3e3 * t - value
                self.assertAlmostEqual(turns, round(turns), delta=1e-9)

    def test_an_integral_that_resets_itself(self):
        # A sawtooth of 10 kHz. Each period ends at the first point after the
        # threshold, by a thousandth of a step, and the fall is a short step
        lines = ["B1 x 0 V=idt(10k,0,V(x)>1)", "B1 x 0 V=idt(10k,0,V(x)-0.5)",
                 "B1 x 0 V=idt(10k,0,V(x)-0.5)\nC1 x 0 1n"]
        for _, _, points in self.transients(lines, METHODS):
            falls = [(t, value, after - t) for (t, value), (after, below) in zip(points, points[1:])
                     if below < value - 0.5]
            self.assertEqual(len(falls), 19)
            for k, (t, value, length) in enumerate(falls, 1):
                self.assertGreaterEqual(value, 1.0)
                self.assertLessEqual(value, 1.0002)
                self.assertAlmostEqual(t, k * 1e-4, delta=k * 3e-8)
                self.assertLess(length, 2e-9)
            for t, value in points:
                self.assertAlmostEqual((value - t * 1e4 + 0.5) % 1 - 0.5, 0.0, delta=6e-3)

    def test_an_integral_that_another_signal_resets(self):
        # V(d) is above 0.5 from 1.5 us to 102.5 us, and again 300 us later
        def exact(t):
            since = (t - 102.5e-6) % 300e-6
            return 0.5 + (1e4 * since if since < 199e-6 else 0.0)

        for _, _, points in self.transients(["B1 x 0 V=idt(10k,0.5,V(d))"], METHODS):
            for t, value in points:
                edge = min(abs((t - 1.5e-6 + 150e-6) % 300e-6 - 150e-6), abs((t - 102.5e-6 + 150e-6) % 300e-6 - 150e-6))
                if t > 1.6e-6 and edge > 0.1e-6:
                    self.assertAlmostEqual(value, exact(t), delta=2e-3, msg=t)

    def test_the_edge_of_a_reset_arrives_after_a_delay(self):
        # through delay() and through a line, also where the edge turns a switch
        saw = "B2 y 0 V=idt(10k,0,V(y)-0.5)\nRy y 0 1k\n"
        switch = "S1 d q y 0 sw\nRq q 0 1k\n.model sw sw vt=0.3 vh=0 ron=1 roff=1meg\n"
        delay, wave = "B1 x 0 V=delay(V(y),33.3u)", "Rz y z 50\nT1 z 0 x 0 Z0=50 TD=33.3u"
        for _, _, points in self.transients([saw + delay, saw + switch + delay, saw + switch + wave], METHODS):
            falls = [(t, after - t) for (t, value), (after, below) in zip(points, points[1:]) if below < value - 0.5]
            self.assertEqual(len(falls), 19)
            for k, (t, length) in enumerate(falls, 1):
                self.assertAlmostEqual(t, k * 1e-4 + 33.3e-6, delta=k * 3e-8)
                self.assertLess(length, 2e-9)

    def test_operating_point_and_small_signals(self):
        runs = in_parallel(lambda line: run_deck(BENCH.format(
            line=line, options="", analysis=".op\n.ac lin 1 1k 1k")), SMALL_SIGNALS)
        for line, (result, plots, rows) in runs.items():
            with self.subTest(line=line):
                self.assertEqual(result.returncode, 0, result.stderr)
                value, slope = SMALL_SIGNALS[line]
                self.assertAlmostEqual(plots["DC Operating Point"]["v(x)"][0], value, delta=1e-6)
                found = complex(float(rows[0]["v(x)_real"]), float(rows[0]["v(x)_imag"]))
                self.assertLessEqual(abs(found - slope), 1e-6)

    def test_errors(self):
        runs = in_parallel(lambda line: run_deck(BENCH.format(line=line, options="", analysis=".tran 5u 1m")), ERRORS)
        for line, (result, _, _) in runs.items():
            with self.subTest(line=line):
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(ERRORS[line], result.stderr)

    def test_analyses_that_do_not_take_them(self):
        for line in ("B1 x 0 V=sdt(V(a))", "B1 x 0 V=delay(V(a),1u)"):
            for analysis, message in ((".pz a 0 x 0 vol pz", "unsupported device in pole-zero analysis: B1"),
                                      (".disto lin 1 1k 1k", "without sdt(), idt(), idtmod() and delay()")):
                with self.subTest(line=line, analysis=analysis):
                    deck = BENCH.format(line=line, options="", analysis=analysis).replace("AC 1", "AC 1 DISTOF1 1")
                    result, _, _ = run_deck(deck)
                    self.assertEqual(result.returncode, 1, result.stderr)
                    self.assertIn(message, result.stderr)
        deck = BENCH.format(line=".print tran par('sdt(V(a))')", options="", analysis=".tran 5u 1m")
        self.assertIn("it cannot take ddt(), sdt()", run_deck(deck)[0].stderr)

    def test_functions_of_the_netlist_come_first(self):
        line = ".func delay(q) {q*2}\n.func idt(q,r) {q+r}\nB1 x 0 V=delay(V(a))+idt(V(a),1)+g(1)\n.func g(q) {delay(q)}"
        result, plots, _ = run_deck(BENCH.format(line=line, options="", analysis=".op"))
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertAlmostEqual(plots["DC Operating Point"]["v(x)"][0], 1.4 + 1.7 + 2.0, delta=1e-6)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(add_help=False)
    parser.add_argument("--binary", required=True, type=Path)
    options, remaining = parser.parse_known_args()
    test_behavioral_elements.BINARY = options.binary.resolve()
    unittest.main(argv=[sys.argv[0], *remaining])

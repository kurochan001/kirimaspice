#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Elements given by an expression, and the language of the expressions.

The operators and functions of a B expression and of the braces, and the forms
of B, E, G, R, C and L with an expression, are compared with ngspice-47 (run
2026-12-24): the node x of the operating point, and the real and imaginary
parts of its AC value at 1 MHz, the slope of the expression where nothing
stores charge. Charging a capacitor and an inductor whose values depend on the
solution is compared with the analytic solution."""
import argparse
import cmath
from concurrent.futures import ThreadPoolExecutor
import csv
import math
import os
from pathlib import Path
import subprocess
import re
import sys
import tempfile
import unittest

from test_element_parameters import read_raw

BINARY = None

BENCH = """expressions
.param k=3
.func sq(x) {{x*x}}
V1 a 0 DC 0.7 AC 1
V2 c 0 DC 2
R9 a d 1k
Vs d 0 0
Rl x 0 1k
{line}
.op
.ac lin 1 1meg 1meg
.end
"""

# The expression of "B1 x 0 V=...": its value and its derivative with respect
# to V(a), at V(a) = 0.7 V and V(c) = 2 V
EXPRESSIONS = {
    "(-V(a))^2": (0.49, 1.4),
    "-V(a)^2": (-0.49, -1.4),
    "-V(a)**2": (-0.49, -1.4),
    "V(a) ** 2": (0.49, 1.4),
    "2^-V(a)": (0.6155722067, -0.426682139),
    "2^3^V(a)": (4.28709385, 8.914761045),
    "2**3**V(a)": (4.28709385, 8.914761045),
    "V(a)^2^3": (0.117649, 1.00842),
    "2^-V(a)^2": (0.7120250978, -0.690953465),
    "1-V(a)^2*3": (-0.47, -4.2),
    "log(V(a))": (-0.356674944, 1.428571429),
    "ln(V(a))+log(V(a))+exp(V(a))": (1.30040282, 4.87089556),
    "log10(V(a))": (-0.15490196, 0.620420688),
    "u(0)": (0.5, 0.0),
    "u(V(a))": (1.0, 0.0),
    "u2(V(a))": (0.7, 1.0),
    "u2(V(a)*3)": (1.0, 0.0),
    "u2(-V(a))": (0.0, 0.0),
    "uramp(V(a))": (0.7, 1.0),
    "uramp(-V(a))": (0.0, 0.0),
    "floor(-V(a))": (-1.0, 0.0),
    "ceil(V(a))": (1.0, 0.0),
    "nint(2.5*V(c)/2)": (2.0, 0.0),
    "sgn(-V(a))": (-1.0, 0.0),
    "abs(-V(a))": (0.7, 1.0),
    # ngspice-47 has 1.379912 for this derivative
    "asinh(V(a))+atanh(V(a))+acos(V(a))": (2.315366084, 1 / 1.49 ** 0.5 + 1 / 0.51 - 1 / 0.51 ** 0.5),
    "cosh(V(a))+sinh(V(a))+tanh(V(a))+tan(V(a))+asin(V(a))": (4.235806362, 5.758222097),
    "min(V(a),V(c))": (0.7, 1.0),
    "max(V(a),V(c))": (2.0, 0.0),
    "V(a)<>V(c)": (1.0, 0.0),
    "V(a)!=V(c)": (1.0, 0.0),
    "V(a)==V(c)": (0.0, 0.0),
    "V(a)<=V(c) && 1": (1.0, 0.0),
    "V(a) || 0": (1.0, 0.0),
    "1 || 0 && 0": (1.0, 0.0),
    "V(a)>0.5 && V(c)>3 || 1": (1.0, 0.0),
    "!V(a) + 2": (2.0, 0.0),
    "-!0": (-1.0, 0.0),
    "!(V(a)>1)": (1.0, 0.0),
    "V(a)<0.5?1:V(a)<0.6?2:3": (3.0, 0.0),
    "(V(a)>0.5) + (V(c)>1)": (2.0, 0.0),
    "ternary_fcn(V(a),1,2)": (1.0, 0.0),
    "temper": (27.0, 0.0),
    "V(a)*TEMPER": (18.9, 27.0),
    "e": (math.e, 0.0),
    "pi*V(a)": (2.199114858, math.pi),
    "V(a)*time+1": (1.0, 0.0),
    "pwl(V(a),0,0,0.5,1,1,5)": (2.6, 8.0),
    "pwl(V(c),0,0,1,5)": (10.0, 0.0),
    "pwl(-V(c),0,0,1,5,2,6)": (-10.0, 0.0),
    "pwl(V(a),1,0,0,1)": (0.3, -1.0),
    "pwl(V(a),0,{k},1,5m)": (0.9035, -2.995),
    "{k}*V(a)+{k*2}": (8.1, 3.0),
    "k*V(a)": (2.1, 3.0),
    "sq(V(a))": (0.49, 1.4),
    "I(Vs)*1k": (0.7, 1.0),
    "i(R9)*1k": (0.7, 1.0),
    "5mV+V(a)": (0.705, 1.0),
    "V(a) tc1=0.01 temp=37": (0.77, 1.1),
    "{V(a)} tc1=0.01 dtemp=10": (0.77, 1.1),
    "V(a) tc1=0.01 tc2=1e-3 dtemp=10 reciproctc=1": (0.5833333333, 0.8333333333),
    "V(a)*temper dtemp=10": (18.9, 27.0),
}

# Lines of the element: V(x), and its AC value
LINES = {
    "B1 0 x I=V(a)*1m m=2": (1.4, 2.0),
    "E1 x 0 VALUE={V(a)*k}": (2.1, 3.0),
    "E1 x 0 VALUE = { V(a)*V(c) }": (1.4, 2.0),
    "E1 x 0 value {V(a)*2}": (1.4, 2.0),
    "E1 x 0 vol='V(a)*2+1'": (2.4, 2.0),
    "E1 x 0 value={V(a)*2} tc1=0.01 dtemp=10": (1.54, 2.2),
    "E1 x 0 TABLE {V(a)} = (0,0) (0.5,1) (1,5)": (2.6, 8.0),
    "E1 x 0 TABLE={V(a)} (0,0) (0.5,1) (1,5)": (2.6, 8.0),
    "E1 x 0 TABLE {V(c)} = (0,0) (0.5,1) (1,5)": (5.0, 0.0),
    "E1 x 0 TABLE {-V(c)} = (0,2) (0.5,1) (1,5)": (2.0, 0.0),
    "E1 x 0 TABLE {V(a)} = (0,0) (0.5,{k}) (1,5)": (3.8, 4.0),
    "E1 x 0 TABLE {V(a)} = (0mV,0V),(500mV,1V),(1,5)": (2.6, 8.0),
    "E1 x 0 a 0 TABLE = (0,0,0.5,1,1,5)": (2.6, 8.0),
    "E1 (x,0) (a,0) 2": (1.4, 2.0),
    "E1 x 0 (a,0) 2": (1.4, 2.0),
    "G1 0 x VALUE={V(a)*1m} m=2": (1.4, 2.0),
    "G1 0 x cur='V(a)*1m' tc1=0.01 dtemp=10": (0.77, 1.1),
    "G1 0 x TABLE {V(a)} = (0,0) (0.5,1m) (1,5m) m=2": (5.2, 16.0),
    "R1 a x R='1k*(1+V(c))'": (0.175, 0.25),
    "R1 a x R='1k*V(c)' m=2": (0.35, 0.5),
    "R1 a x R='1k*V(c)' tc1=0.01 dtemp=10": (0.7 / 3.2, 1 / 3.2),
    "R1 a x '1k*V(c)'": (0.7 / 3, 1 / 3),
    "R1 a x R=V(c)*1k": (0.7 / 3, 1 / 3),
    "R1 a x R = '1k*(V(c)>1 ? 2 : 3)'": (0.7 / 3, 1 / 3),
    "R1 a x '1k*(1+0.01*(temper-27))'": (0.35, 0.5),
    "C1 x 0 C='1n*(1+V(c))'\nR2 a x 1k": (0.35, 5.566290183e-3 - 5.24610459e-2j),
    "C1 x 0 C={1n*V(c)} m=2\nR2 a x 1k": (0.35, 1 / (2 + 2j * math.pi * 4)),
    "C1 x 0 Q='1n*V(x)'\nR2 a x 1k": (0.35, 4.599983418e-2 - 1.44512741e-1j),
    "C1 x 0 Q='1n*V(c)*V(x)' m=2\nR2 a x 1k": (0.35, 3.146362416e-3 - 3.95383562e-2j),
    "L1 a x L='1u*(1+I(Vs))'": (0.7, 9.999604679e-1 - 6.28733498e-3j),
    "L1 a x L={1u*V(c)}": (0.7, 9.998421113e-1 - 1.25643865e-2j),
    "L1 a x L={1u*V(c)} m=2": (0.7, 9.999605231e-1 - 6.28293727e-3j),
    # The AC value of ngspice-47 has nothing of a ddt()
    "B1 0 x I=V(a)*1m + 1n*ddt(V(a))": (0.7, 1 + 2j * math.pi),
    "B1 x 0 V=ddt(V(a)^2)*1e-7 + V(c)": (2.0, 1.4 * 0.2j * math.pi),
    "B1 x 0 V=V(a)*ddt(ddt(V(a)))*1e-14": (0.0, -0.7 * (2 * math.pi * 1e6) ** 2 * 1e-14),
    "B1 x 0 V=1e-3*ddt(1e-3*I(Vs) + 0*ddt(V(a)))*1e3": (0.0, 2j * math.pi),
    # Functions that read the solution
    "B1 x 0 V=f(2)\n.func f(x) {V(a)*x+V(c)}": (3.4, 2.0),
    "B1 x 0 V=f(1)+f(k)\n.func f(x) {g(x)*temper/27}\n.func g(x) {x*V(a)}": (2.8, 4.0),
    "B1 x 0 V=f(1k)\n.func f(x) {x*I(R9)}": (0.7, 1.0),
    "B1 x 0 V=f(V(a))+f(V(a)^2)\n.func f(x) {1e-7*ddt(x)+x}": (1.19, 2.4 * (1 + 0.2j * math.pi)),
    "R1 a x {f(1k)}\n.func f(x) {x*V(c)}": (0.7 / 3, 1 / 3),
    "E1 x 0 TABLE {f()} = (0,0) (1,3)\n.func f() {V(a)}": (2.1, 3.0),
}

# An expression in braces, with a = 0.7 and c = 2
VALUES = {
    "-a**2": -0.49, "2^3^a": 4.28709385, "a**2*c": 0.98, "ln(a)": -0.356674944, "log(a)": -0.356674944,
    "int(-c*0.9)": -1.0, "nint(a*5)": 4.0, "nint(2.5)": 2.0, "nint(3.5)": 4.0, "arctan(c)": 1.107148718,
    "a<=c && 1": 1.0, "a || 0": 1.0, "!a": 0.0, "! a + 2": 2.0, "-a+!0": 0.3, "1 || 0 && 0": 1.0, "sqr(a)": 0.49,
    "pwr(-a,3)": 0.343, "ternary_fcn(a,1,2)": 1.0, "a<0.5?1:a<0.6?2:3": 3.0, "5 % 3": 2.0,
}

ERRORS = {
    "B1 x 0 V=pwl(V(a),0,1)": "pairs of numbers",
    "B1 x 0 V=pwl(V(a),0,0,0,1)": "must all increase or all decrease",
    "B1 x 0 V=wrong(V(a))": "'wrong'",
    "B1 x 0 V=u(V(a),1)": "'u'",
    "B1 x 0": "V=<expression>",
    "V9 x 0 DC {(0-k)^0.5}": "has no value",
    "E1 x 0 TABLE {V(a)} = (0,0) (1)": "TABLE {<expression>}",
    "E1 x 0 LAPLACE {V(a)}": "LAPLACE {<expression>} {<function of s>}",
    "E1 x 0 LAPLACE {V(a)} {1/(1+s}": "laplace(<x>, <H>)",
    "B1 x 0 V=laplace(V(a))": "laplace(<x>, <H>)",
    "E1 x 0 LAPLACE {V(a)} {exp(-s*1u)}": "'exp(...)' of s",
    "E1 x 0 LAPLACE {V(a)} {s*1u}": "ddt(<x>)",
    "E1 x 0 LAPLACE {V(a)} {1/(1+q)}": "'q'",
    "E1 x 0 LAPLACE {V(a)} {1/s}": "check I(E1)",
    "E1 x 0 FREQ {V(a)}": "FREQ {<expression>}",
    "E1 x 0 FREQ {V(a)} = (0,0,0) (1k,2)": "FREQ {<expression>}",
    "E1 x 0 FREQ {V(a)} = (1k,0,0) (1k,-3,0)": "must rise",
    "E1 x 0 FREQ {V(a)} = MAG (0,-1,0)": "below 0",
    "E1 x 0 FREQ {V(a)} = MAG R_I (0,1,0)": "R_I",
    "E1 x 0 FREQ {V(a)} = (0,q,0)": "'q'",
    "E1 x 0 FREQ {V(a))} = (0,0,0)": "brackets",
    "E1 x 0 FREQ {(V(a)} = (0,0,0)": "brackets",
    "E1 x 0 FREQ {V(a),2} = (0,0,0)": "E1",
    "G1 x 0 VALUE": "VALUE={<expression>}",
    "B1 x 0 V=f(1)\n.func f(x) {f(x)+V(a)}": "line 9: .FUNC f calls itself",
}


def run_deck(text):
    """The finished process, its raw file's plots and the rows of its AC file"""
    with tempfile.TemporaryDirectory() as directory:
        deck = Path(directory) / "circuit.cir"
        deck.write_text(text, encoding="utf-8")
        result = subprocess.run([str(BINARY), str(deck), "--raw-out", str(deck.with_name("out.raw"))],
                                cwd=directory, capture_output=True, text=True, timeout=120)
        raw, ac = deck.with_name("out.raw"), deck.with_name("circuit_ac.csv")
        plots = read_raw(raw) if result.returncode == 0 and raw.exists() else {}
        rows = []
        if ac.exists():
            with ac.open(encoding="utf-8", newline="") as file:
                rows = list(csv.DictReader(line for line in file if not line.startswith("#")))
        return result, plots, rows


def in_parallel(function, items):
    with ThreadPoolExecutor(max_workers=min(8, os.cpu_count() or 1)) as pool:
        return dict(zip(items, pool.map(function, items)))


class BehavioralElements(unittest.TestCase):
    def check_lines(self, lines, tolerance):
        found = in_parallel(lambda line: run_deck(BENCH.format(line=line)), lines)
        for line, (result, plots, rows) in found.items():
            with self.subTest(line=line):
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertNotIn("warning", result.stderr)
                value, slope = lines[line]
                self.assertLessEqual(abs(plots["DC Operating Point"]["v(x)"][0] - value), 2e-6 * max(1, abs(value)))
                ac = complex(float(rows[0]["v(x)_real"]), float(rows[0]["v(x)_imag"]))
                self.assertLessEqual(abs(ac - slope), tolerance * max(1, abs(slope)))

    def test_expressions_of_a_source(self):
        self.check_lines({f"B1 x 0 V={text}": values for text, values in EXPRESSIONS.items()}, 1e-6)

    def test_forms_of_the_lines(self):
        self.check_lines(LINES, 2e-6)

    def test_forms_in_a_subcircuit(self):
        # The same lines with every node a port, in an instance that gives k
        lines = {}
        for line, values in LINES.items():
            if "I(Vs)" in line or "I(R9)" in line:
                continue  # I() reads an element of the same subcircuit
            body = line.replace("1k", "{1k*one}") if "'" not in line and "{" not in line else line
            lines[f".subckt sub a x c params: k=1 one=1\n{body}\n.ends\nX1 a x c sub k=3"] = values
        self.check_lines(lines, 2e-6)

    def test_expressions_in_braces(self):
        deck = ".param a=0.7 c=2\n" + "\n".join(
            f"V{k} n{k} 0 {{{text}}}\nR{k} n{k} 0 1k" for k, text in enumerate(VALUES)) + "\n.op\n.end\n"
        result, plots, _ = run_deck("braces\n" + deck)
        self.assertEqual(result.returncode, 0, result.stderr)
        for k, (text, value) in enumerate(VALUES.items()):
            with self.subTest(expression=text):
                self.assertAlmostEqual(plots["DC Operating Point"][f"v(n{k})"][0], value, delta=1e-8)

    def test_functions_and_parameters_of_the_netlist_come_first(self):
        # A .FUNC of the name of one of these functions, and parameters u, ln
        result, plots, _ = run_deck("""names
.func u(x) {x+10}
.param ln=4 pwl={u(1)}
V1 a 0 0.5
B1 x 0 V={u(V(a)) + ln + pwl + ln(1)}
.op
.end
""")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertAlmostEqual(plots["DC Operating Point"]["v(x)"][0], 25.5, delta=1e-6)

    def test_errors(self):
        for line, (result, _, _) in in_parallel(lambda line: run_deck(BENCH.format(line=line)), ERRORS).items():
            with self.subTest(line=line):
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(ERRORS[line], result.stderr)
                self.assertNotIn("spice__", result.stderr)

    def waveform(self, circuit, name, start=0.0):
        result, plots, _ = run_deck("charging\n" + circuit + "\n.end\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        plot = plots["Transient Analysis"]
        points = [(t, v) for t, v in zip(plot["time"], plot[name]) if t >= start]
        self.assertGreater(len(points), 50)
        return points

    def test_charging_a_capacitor_that_depends_on_its_voltage(self):
        # 1 mA into Q = C0 (v + v^2/2): v = sqrt(1 + 2 I t / C0) - 1. The
        # capacitance of the first form is that charge's derivative
        for value in ("C='1n*(1+V(a))'", "Q='1n*(V(a)+V(a)^2/2)'", "'1n*(1+V(a))'"):
            for options in ("", ".options method=gear", ".options method=tr_bdf2", ".options adaptive_step=1"):
                for start in ("PWL(0 0 1n 1m)", ".ic"):
                    with self.subTest(value=value, options=options, start=start):
                        first = 0.5 if start == ".ic" else 0.0
                        source = "DC 1m" if start == ".ic" else start
                        circuit = f"I1 0 a {source}\nC1 a 0 {value}\nR1 a 0 1g\n{options}\n.tran 10n 2u"
                        circuit += f" uic\n.ic v(a)={first}" if start == ".ic" else ""
                        charge = first + first ** 2 / 2 - (0.0 if start == ".ic" else 0.5e-3)
                        for t, v in self.waveform(circuit, "v(a)", 2e-9):
                            exact = math.sqrt(1 + 2 * (charge + 1e-3 * t / 1e-9)) - 1
                            self.assertLessEqual(abs(v - exact), 2e-3, t)

    def test_an_inductor_that_depends_on_its_current(self):
        # 1 V across L = L0 (1 + i/I0): i + i^2/(2 I0) = V t / L0
        circuit = "V1 in 0 PWL(0 0 1n 1)\nR1 in a 1m\nL1 a 0 L='1m*(1+I(L1)/1m)'\n.tran 10n 5u"
        for t, i in self.waveform(circuit, "i(v1)", 2e-9):
            exact = 1e-3 * (math.sqrt(1 + 2 * (t - 0.5e-9) / 1e-6) - 1)
            self.assertLessEqual(abs(-i - exact), 2e-6, t)

    def test_time_derivatives(self):
        # One, one of a square and one of another, of a sine of 1 MHz. The
        # trapezoidal rule rings in the last, as a current that jumps there
        w = 0.2 * math.pi
        for options, names in ("", "bd"), (".options method=gear", "bdc"):
            circuit = f"""V1 a 0 SIN(0 1 1meg)
B1 b 0 V=ddt(V(a))*1e-7
B2 c 0 V=ddt(1e-7*ddt(V(a)))*1e-7
B3 d 0 V=ddt(V(a)^2)*1e-7
{options}
.tran 1n 2u"""
            exact = {"b": lambda x: w * math.cos(x), "d": lambda x: w * math.sin(2 * x),
                     "c": lambda x: -w ** 2 * math.sin(x)}
            for name in names:
                for t, v in self.waveform(circuit, f"v({name})", 0.2e-6):
                    self.assertLessEqual(abs(v - exact[name](2 * math.pi * 1e6 * t)), 5e-3, (options, name, t))

    def test_transfer_functions(self):
        # Small signals at f and the value at DC, against H(s) itself; ngspice-47
        # gives the first the same value with its model s_xfer (run 2026-12-24)
        f = 100.0
        s = 2j * math.pi * f
        lowpass = 1 / (1 + s / (2 * math.pi * 1e3))
        functions = {
            "E1 x 0 LAPLACE {V(a)} {5*(s/100+1)/(s^2/42000+s/60+1)}":
                (5, 5 * (s / 100 + 1) / (s ** 2 / 42000 + s / 60 + 1)),
            "G1 0 x LAPLACE {V(a)*k} = {1m/(1+s/6800)} M=2": (6, 6 / (1 + s / 6800)),
            "B1 x 0 V=2*lp(V(a),1k)-laplace(laplace(V(a),1/(s+1)),s/(s+1))": (2, 2 * lowpass - s / (s + 1) ** 2),
            "X1 a x filter tau=2m": (3, 3 / (1 + s * 2e-3) ** 2),
            "E1 x 0 LAPLACE {V(a)-0.5*V(x)} {1000/s}": (2, 1000 / (s + 500)),
            "E1 x 0 LAPLACE {V(a)^2} {(s+1e9)/(s+1k)/1e6}": (1, 2 * (s + 1e9) / (s + 1e3) / 1e6),
            "E1 x 0 LAPLACE {V(a)} {2^2/(3+1)}": (1, 1),
            "E1 x 0 LAPLACE {V(a)} {1/(1+s*temper*1u)}": (1, 1 / (1 + s * 27e-6)),
            "E1 x 0 LAPLACE {V(a)} {1/((1+s/1e2)*(1+s/1e5)*(1+s/1e8))}":
                (1, 1 / ((1 + s / 1e2) * (1 + s / 1e5) * (1 + s / 1e8))),
        }
        def run(line):
            return run_deck(f"""transfer functions
.param k=3 s=7
.func lp(v,f) {{laplace(v, 1/(1+s/(2*pi*f)))}}
.subckt filter in out tau=1m s=2
E1 out 0 LAPLACE {{V(in)*k}} {{1/(1+s*tau)^2}}
.ends
V1 a 0 DC 1 AC 1
R1 x 0 1k
{line}
.op
.ac lin 1 {f} {f}
.end
""")
        for line, (result, plots, rows) in in_parallel(run, functions).items():
            with self.subTest(line=line):
                self.assertEqual(result.returncode, 0, result.stderr)
                value, response = functions[line]
                self.assertAlmostEqual(plots["DC Operating Point"]["v(x)"][0], value, delta=2e-6 * abs(value))
                ac = complex(float(rows[0]["v(x)_real"]), float(rows[0]["v(x)_imag"]))
                self.assertLessEqual(abs(ac - response), 1e-5 * abs(response))

    def test_tables_of_the_frequency(self):
        # The value at DC, for an input of 2 V, and the small signal at 300 Hz,
        # by hand from the rule: decibels and degrees are linear between the
        # entries, and DELAY takes 360 f DELAY degrees off
        def polar(decibels, degrees):
            return cmath.rect(10 ** (decibels / 20), math.radians(degrees))
        tables = {
            "E1 x 0 FREQ {V(a)} = (0,0,0) (1k,-20,-90) (2kHz,-40,-400)": (2, polar(-6, -27)),
            "E1 x 0 FREQ {V(a)}= DB 0 0 0 1k -20 -90": (2, polar(-6, -27)),
            "E1 x 0 FREQ {V(a)*k} MAG RAD (0,1,0) (1k,0.1,-1)": (6, 3 * cmath.rect(10 ** -0.3, -0.3)),
            "E1 x 0 FREQ {V(a)} R_I (0,1,0)\n+ (1k,0,-1)": (2, polar(0, -27)),
            "G1 0 x FREQ {V(a)} = MAG (0,1m,0) (1k,1m,-90) DELAY={td} M=2": (4, 2 * polar(0, -27 - 0.108)),
            "E1 x 0 FREQ {V(a)^2} MAG (0,0,0) (1k,1,90)": (0, 4 * 0.3j),
            "E1 x 0 FREQ {laplace(V(a),1/(1+s*1m))} (0,0,0) (1meg,0,0)": (2, 1 / (1 + 0.6j * math.pi)),
            "X1 a x filter gain=3": (6, 3 * polar(0, -13.5)),
        }
        def run(line):
            return run_deck(f"""tables of the frequency
.param k=3 td=1u
.subckt filter in out gain=1
E1 out 0 FREQ {{V(in)*gain}} (0,0,0) ({{2*1k}},0,-90)
.ends
V1 a 0 DC 2 AC 1
R1 x 0 1k
{line}
.op
.ac lin 1 300 300
.end
""")
        for line, (result, plots, rows) in in_parallel(run, tables).items():
            with self.subTest(line=line):
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertNotIn("warning", result.stderr)
                value, response = tables[line]
                self.assertAlmostEqual(plots["DC Operating Point"]["v(x)"][0], value, delta=1e-9)
                ac = complex(float(rows[0]["v(x)_real"]), float(rows[0]["v(x)_imag"]))
                self.assertLessEqual(abs(ac - response), 1e-8)

    def test_outside_a_table_of_the_frequency(self):
        # The end values hold, as in ngspice-47's xfer, and each end warns once;
        # the operating point has the real part of the first value
        result, plots, rows = run_deck("""outside
V1 a 0 DC 1 AC 1
E1 x 0 FREQ {V(a)} = MAG (100,0.5,60) (200,0.1,-30)
R1 x 0 1k
.ac dec 1 1 10k
.end
""")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual([line.split("warning: ")[1] for line in result.stderr.splitlines() if "warning" in line],
                         ["E1: the table of FREQ starts at 100 Hz; its first value is used below, also for the "
                          "operating point",
                          "E1: the table of FREQ ends at 200 Hz; its last value is used above"])
        found = [complex(float(row["v(x)_real"]), float(row["v(x)_imag"])) for row in rows]
        first, last = cmath.rect(0.5, math.pi / 3), cmath.rect(0.1, -math.pi / 6)
        self.assertEqual(len(found), 5)
        for value, exact in zip(found, (first, first, first, last, last)):
            self.assertLessEqual(abs(value - exact), 1e-9)
        result, plots, _ = run_deck("bias\nV1 a 0 1\nE1 x 0 FREQ {V(a)} = MAG (100,0.5,60)\nR1 x 0 1k\n.op\n.end\n")
        self.assertAlmostEqual(plots["DC Operating Point"]["v(x)"][0], 0.25, delta=1e-9)

    def test_analyses_with_a_table_of_the_frequency(self):
        circuit = """analyses
V1 in 0 DC 0 AC 1 PORTNUM 1 Z0 50
R1 in 0 50
R2 in a 10k
G1 0 x FREQ {V(a)} MAG (0,40m,0) (1meg,20m,-90)
R3 x 0 50 NOISY=0
V2 x 0 DC 0 AC 0 PORTNUM 2 Z0 50
"""
        gain = cmath.rect(0.04 * 0.5 ** 0.5, -math.pi / 4)  # at 500 kHz [S]
        with tempfile.TemporaryDirectory() as directory:
            deck = Path(directory) / "circuit.cir"
            deck.write_text(circuit + ".sp lin 1 500k 500k\n.end\n", encoding="utf-8")
            result = subprocess.run([str(BINARY), str(deck)], cwd=directory, capture_output=True, text=True, timeout=120)
            self.assertEqual(result.returncode, 0, result.stderr)
            row = [float(x) for x in deck.with_suffix(".s2p").read_text(encoding="utf-8").splitlines()[-1].split()]
        self.assertLessEqual(abs(complex(row[3], row[4]) - 25 * gain), 1e-6)

        # The noise of R2 alone, through the table: 4 k T R |H|^2
        result, _, _ = run_deck("""noise
V1 in 0 AC 1
R2 in a 10k
E1 x 0 FREQ {V(a)} MAG (0,2,0) (1k,0.5,-90)
R3 x 0 1k
.noise v(x) V1 lin 1 500 500
.end
""")
        self.assertEqual(result.returncode, 0, result.stderr)
        noise = float(re.search(r"^500\t(\S+)", result.stdout, re.M)[1])
        self.assertAlmostEqual(noise / math.sqrt(4 * 1.380649e-23 * 300.15 * 1e4), 1, delta=1e-5)

        # A table has no poles; it lies above the frequencies that .PZ looks at
        result, _, _ = run_deck("no meaning\nV1 a 0 1\nE1 x 0 FREQ {V(a)} (1g,0,0) (2g,-3,-45)\n"
                                "R1 x 0 1k\n.pz a 0 x 0 vol pz\n.end\n")
        self.assertEqual(result.returncode, 1, result.stdout)
        self.assertIn("unsupported device in pole-zero analysis: E1", result.stderr)

    # V(a) of the tests below, as (time, value), and with a corner at 0
    PULSE = ((0, 0.25), (1e-4, 0.25), (1.1e-4, 1), (1.1e-3, 1), (1.12e-3, 0))

    @staticmethod
    def table_and_response(poles, residues, delay=0.0):
        """The FREQ values of H(s) = sum residues/(s - poles) e^(-s delay), and
        its exact response to PULSE, with a steady state before it (rest
        False) or after a jump at time 0 (rest True)"""
        def h(s):
            return sum(r / (s - p) for r, p in zip(residues, poles))
        entries, before = [], 0.0
        for f in [0.0] + [10 ** (k / 20) for k in range(101)]:
            value = h(2j * math.pi * f)
            turn = 2 * math.pi
            phase = cmath.phase(value)
            before = phase + turn * round((before - phase) / turn)
            entries.append(f"({f:.12g},{abs(value):.12g},{math.degrees(before) - 360 * f * delay:.12g})")
        lines = "\n+ ".join(" ".join(entries[k:k + 20]) for k in range(0, len(entries), 20))

        def exact(t, rest):
            t -= delay
            corners = BehavioralElements.PULSE
            first = corners[0][1]
            if rest:
                y = first * sum(r * (cmath.exp(p * t) - 1) / p for r, p in zip(residues, poles)) if t > 0 else 0
            else:
                y = first * h(0)
            for (t0, u0), (t1, u1) in zip(corners, corners[1:]):
                for start, sign in ((t0, 1), (t1, -1)):
                    x = t - start
                    if x > 0:
                        y += sign * (u1 - u0) / (t1 - t0) * sum(
                            r * ((cmath.exp(p * x) - 1) / p - x) / p for r, p in zip(residues, poles))
            return complex(y).real
        return "MAG\n+ " + lines, exact

    def test_tables_of_the_frequency_in_time(self):
        # A pole of 1 kHz, a resonance there with Q = 10 and two poles, with a
        # delay of no whole number of steps: the exact responses
        w = 2 * math.pi * 1e3
        half, root = w / 20, w * (1 - 1 / 400) ** 0.5
        resonance = ((complex(-half, root), complex(-half, -root)), (w * w / (2j * root), -w * w / (2j * root)))
        real = ((-w, -4 * w), (4 * w / 3, -4 * w / 3))
        filters = {"pole": ((-w,), (w,), 0.0), "resonance": (*resonance, 0.0), "two poles, late": (*real, 3.337e-4)}
        source = "V1 a 0 PWL(" + " ".join(f"{t:g} {v:g}" for t, v in self.PULSE) + ")\n"
        cases = []
        for name, given in filters.items():
            table, exact = self.table_and_response(*given)
            for options in ("", ".options METHOD=TRAP", ".options METHOD=TRBDF2", ".options ADAPTIVE_STEP=1"):
                for uic in ("", " UIC"):
                    cases.append((name, options, uic, table, exact))

        def run(case):
            _, options, uic, table, _ = case
            return self.waveform(f"{source}E1 x 0 FREQ {{V(a)}} {table}\nR1 x 0 1k\n{options}\n.tran 10u 4m{uic}", "v(x)")
        for case, points in zip(cases, in_parallel(run, cases).values()):
            name, options, uic, _, exact = case
            with self.subTest(name=name, options=options, uic=uic):
                self.assertGreater(max(v for _, v in points), 0.95)
                for t, v in points:
                    self.assertAlmostEqual(v, exact(t, bool(uic)), delta=2e-6, msg=t)

    def test_the_delay_of_a_table_of_the_frequency(self):
        # Few entries: the input itself, or behind a pole of 100 MHz, later by
        # DELAY. The corners of the input lie on the steps, the delays do not
        corners = ((0, 0), (1e-9, 0), (1.1e-9, 1), (4e-9, 1), (4.3e-9, -0.5))
        rate = 2 * math.pi * 1e8

        def line(t):  # the input
            for (t0, u0), (t1, u1) in zip(corners, corners[1:]):
                if t <= t1:
                    return u0 + (u1 - u0) * max(0, t - t0) / (t1 - t0)
            return corners[-1][1]

        def filtered(t):
            y = 0
            for (t0, u0), (t1, u1) in zip(corners, corners[1:]):
                for start, sign in ((t0, 1), (t1, -1)):
                    x = t - start
                    if x > 0:
                        y += sign * (u1 - u0) / (t1 - t0) * (x + math.expm1(-rate * x) / rate)
            return y
        source = "V1 a 0 PWL(" + " ".join(f"{t:g} {v:g}" for t, v in corners) + ")\nR1 x 0 1k\n"
        pole = [(f, 1 / (1 + 1j * f / 1e8)) for f in (0, 1e8, 1e9)]
        tables = {"MAG (0,1,0) (1g,1,0)": (line, 1e-12),
                  "R_I " + " ".join(f"({f:g},{h.real:.12g},{h.imag:.12g})" for f, h in pole): (filtered, 2e-6)}
        cases = [(table, delay) for table in tables for delay in (0.023, 0.31, 0.47, 0.49, 2.03)]

        def run(case):
            return self.waveform(f"{source}E1 x 0 FREQ {{V(a)}} {case[0]} DELAY={case[1]}n\n.tran 0.05n 10n", "v(x)")
        for (table, delay), points in in_parallel(run, cases).items():
            with self.subTest(table=table, delay=delay):
                self.assertGreater(max(v for _, v in points), 0.8)
                exact, delta = tables[table]
                for t, v in points:
                    self.assertAlmostEqual(v, exact(t - delay * 1e-9), delta=delta, msg=t)

    def test_a_loop_through_a_table_of_the_frequency(self):
        # An amplifier of 100 dB with poles at 10 Hz and 2 MHz in a gain of 10,
        # as the same poles with LAPLACE; a second pole left out would show
        def h(f):
            return 1e5 / ((1 + 1j * f / 10) * (1 + 1j * f / 2e6))
        table = "R_I " + " ".join(f"\n+ ({f:.12g},{h(f).real:.12g},{h(f).imag:.12g})"
                                  for f in [0.0] + [10 ** (k / 10) for k in range(-10, 91)])
        laplace = f"{{1e5/((1+s/{2 * math.pi * 10})*(1+s/{4e6 * math.pi}))}}"
        ours, theirs = (self.waveform("V1 p 0 PULSE(0.1 0.3 200n 10n 10n 1u 10u)\nR1 x m 9k\nR2 m 0 1k\n"
                                      f"E1 x 0 {gain}\n.tran 1n 2u", "v(x)")
                        for gain in (f"FREQ {{V(p,m)}} {table}", f"LAPLACE {{V(p,m)}} {laplace}"))
        for (t, v), (s, w) in zip(ours, theirs, strict=True):
            self.assertEqual(t, s)
            self.assertAlmostEqual(v, w, delta=2e-4)
        # A loop through a delay T: y(t) = (u(t - T) - y(t - T)) / 2
        delay = 1.013e-6

        def u(t):
            return min(1, max(0, t / 1e-7 - 10)) - min(1, max(0, t / 1e-7 - 41))

        def y(t):
            return 0.5 * (u(t - delay) - y(t - delay)) if t > 0 else 0
        for t, v in self.waveform("V1 a 0 PULSE(0 1 1u 100n 100n 3u 20u)\nR1 x 0 1k\n"
                                  f"E1 x 0 FREQ {{V(a)-V(x)}} MAG (0,0.5,0) (1meg,0.5,0) DELAY={delay}\n.tran 50n 20u", "v(x)"):
            self.assertAlmostEqual(v, y(t), delta=1e-9)

    def test_tables_of_the_frequency_without_a_near_response(self):
        circuit = "steep\nV1 a 0 PULSE(0 1 0 10u 10u 5m 20m)\nE1 x 0 FREQ {V(a)} = (0,0,0) (5k,0,0) (6k,-60,0)"
        result, _, _ = run_deck(circuit + "\nR1 x 0 1k\n.tran 10u 10m\n.end\n")
        self.assertEqual(result.returncode, 1, result.stdout)
        self.assertRegex(result.stderr, r"E1: no response in time belongs to the table of FREQ; the nearest one differs "
                                        r"from it by \d+ % of its largest value at \S+ Hz\. .*DELAY=<t>")
        # The example of PSpice's manual has a delay
        result, plots, _ = run_deck(circuit + " DELAY=3.2ms\nR1 x 0 1k\n.tran 10u 10m\n.end\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertRegex(result.stderr, r"warning: E1: the transient follows the table of FREQ only within \d\.\d %")
        at = {round(t * 1e6): v for t, v in zip(plots["Transient Analysis"]["time"], plots["Transient Analysis"]["v(x)"])}
        for microseconds, value in ((1000, 0), (3200, 0.45), (6000, 1), (8210, 0.55), (10000, 0)):
            self.assertAlmostEqual(at[microseconds], value, delta=0.15)
        # A sharp resonance between coarse entries, which AC cuts off
        result, _, _ = run_deck("""coarse
V1 a 0 AC 1 PULSE(0 1 0 10u 10u 5m 20m)
E1 x 0 FREQ {V(a)} = MAG (0,1,0) (500,1.33038,-3.81407) (900,4.75651,-25.3462) (1200,2.19265,-164.745) (5k,0.0416576,-178.807)
R1 x 0 1k
.tran 10u 10m
.end
""")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertRegex(result.stderr, r"warning: E1: between the entries of FREQ the transient differs from the straight "
                                        r"lines of AC, by \d+ % of the largest value at \S+ Hz; more entries")

    def test_transfer_functions_in_time_as_the_circuits_they_describe(self):
        source = "V1 a 0 PULSE(0 1 1u 1n 1n 5u 10u)\n.tran 20n 20u\n"
        circuits = {
            "E1 x 0 LAPLACE {V(a)} {1/(1+s*1u)}\nR1 x 0 1k": "R1 a x 1k\nC1 x 0 1n",
            "E1 x 0 LAPLACE {V(a)} {1/(1+0.2*s/1e6+s^2/1e12)}\nR1 x 0 1k": "L1 a b 1m\nR1 b x 200\nC1 x 0 1n",
        }
        for options in ("", ".options METHOD=TRAP", ".options METHOD=GEAR", ".options METHOD=TRBDF2"):
            for given, circuit in circuits.items():
                with self.subTest(options=options, circuit=circuit):
                    ours, theirs = (self.waveform(source + options + "\n" + c, "v(x)") for c in (given, circuit))
                    self.assertGreater(max(v for _, v in ours), 0.9)
                    for (t, v), (s, w) in zip(ours, theirs, strict=True):
                        self.assertEqual(t, s)
                        self.assertLessEqual(abs(v - w), 1e-6, t)
        # From rest under UIC: the ramp of an integrator
        for t, v in self.waveform("V1 a 0 1\nE1 x 0 LAPLACE {V(a)} {1meg/s}\nR1 x 0 1k\n.tran 10n 1u UIC", "v(x)"):
            self.assertAlmostEqual(v, 1e6 * t, delta=1e-6)

    def test_poles_and_zeros_of_a_transfer_function(self):
        result, _, _ = run_deck("poles\nV1 a 0 1\nE1 x 0 LAPLACE {V(a)} {5*(s/100+1)/(s^2/42000+s/60+1)}\n"
                                "R1 x 0 1k\n.pz a 0 x 0 vol pz\n.end\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        found = [float(line.split()[1]) for line in result.stdout.splitlines()
                 if re.match(r"\s+\d+\s+-\d\.\d+e", line)]
        half = 42000 / 60 / 2
        root = (half ** 2 - 42000) ** 0.5
        self.assertEqual(len(found), 3, result.stdout)
        for value, exact in zip(found, (-half - root, -half + root, -100)):
            self.assertAlmostEqual(value, exact, delta=1e-4)

    def test_constant_values_as_the_elements(self):
        # With TIME in the expression the value is still a constant
        plain = "V1 in 0 PULSE(0 1 1n 1n 1n 1u 2u)\nR1 in a 1k\nL1 a b 100u\nC1 b 0 100p\nR2 b 0 5k\n.tran 2n 3u"
        given = plain.replace("in a 1k", "in a R={1k+0*time}").replace("a b 100u", "a b L={100u+0*time}")
        given = given.replace("b 0 100p", "b 0 C={100p+0*time}")
        for (t, v), (s, w) in zip(self.waveform(plain, "v(b)"), self.waveform(given, "v(b)"), strict=True):
            self.assertEqual(t, s)
            self.assertLessEqual(abs(v - w), 2e-5, t)

    def test_temperature_of_a_sweep(self):
        result, plots, _ = run_deck("""sweep
V1 a 0 1
R1 a x R='1k*(1+0.01*(temper-25))'
R2 x 0 1k
B1 y 0 V=temper
.dc temp 0 50 25
.end
""")
        self.assertEqual(result.returncode, 0, result.stderr)
        plot = next(plot for name, plot in plots.items() if name.startswith("DC"))
        for values, expected in ((plot["v(y)"], (0, 25, 50)), (plot["v(x)"], (1 / 1.75, 0.5, 1 / 2.25))):
            for value, exact in zip(values, expected, strict=True):
                self.assertAlmostEqual(value, exact, delta=1e-6)

    def test_analyses_without_the_frequency_name_it(self):
        # .PZ, .DISTO and par() take the small signal of one operating point
        circuit = """t
V1 in 0 DC 1 AC 1 DISTOF1 1
R1 in b 1k
R2 b 0 R={1k+hertz}
"""
        for line, message in (
                (".pz in 0 b 0 vol pz", "unsupported device in pole-zero analysis: R2"),
                (".disto dec 1 10 100", "R2: .DISTO needs an expression without HERTZ"),
                (".ac lin 1 1k 1k\n.print ac v(b) par('v(b)*hertz')", "par('v(b)*hertz'): it cannot read HERTZ; left out")):
            result, _, _ = run_deck(circuit + line + "\n.end\n")
            self.assertIn(message, result.stderr)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", required=True, type=Path)
    options, rest = parser.parse_known_args()
    BINARY = options.binary.resolve()
    unittest.main(argv=[sys.argv[0], *rest])

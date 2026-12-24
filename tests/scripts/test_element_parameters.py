#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""The parameters that every element line may have.

M, also of a subcircuit instance, means so many equal elements in parallel.
The circuit with M=3 is therefore compared with the one in which three elements
are written out: the operating point, the AC analysis, the output noise and a
transient of a one-port behind a resistor. TEMP and DTEMP are compared with the
same circuit at that temperature, and AREA with ngspice-47. The lines and cards
of R, C and L are compared with elements of the value that they mean."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

BINARY = None
COPIES = 3

BENCH = """parallel copies
Vs in 0 DC {bias} AC 1 PULSE({bias} {top} 2n 3n 3n 20n 100n)
Rs in a 200 TEMP=27
Cs a 0 1p
.model rn R(rsh=20 defw=2u narrow=0.2u short=0.5u tc1=2m tc2=10u kf=1e-22 af=1.5 ef=1.2 wf=0.9 lf=0.8)
.model cn C(cj=1m cjsw=1n defl=40u defw=20u narrow=1u short=2u tc1=1m tc2=5u)
.model ln L(ind=30n tc1=1m tc2=-3u)
.model dm D(is=1e-14 n=1.5 rs=20 cjo=2p tt=1n bv=6 ibv=1u kf=1e-14 af=1.4)
.model qn NPN(is=1e-15 bf=80 vaf=30 ikf=5m ise=1e-13 rb=50 rbm=10 irb=1m re=2 rc=20 cje=1p cjc=1p cjs=1p tf=0.1n
+ itf=2m xtf=2 vtf=3 kf=1e-14 af=1.3)
.model qp PNP(is=1e-15 bf=50 rb=30 cje=1p cjc=1p tf=0.2n iss=1e-16)
.model jn NJF(vto=-2 beta=1m lambda=0.02 rd=20 rs=20 cgs=1p cgd=1p kf=1e-15 af=1.2)
.model zm NMF(vto=-1.5 beta=2m b=0.3 alpha=2 lambda=0.03 rd=10 rs=10 cgs=1p cgd=0.5p kf=1e-15 af=1.2)
.model m1 NMOS(level=1 vto=0.4 kp=1e-4 gamma=0.4 lambda=0.03 tox=10n cgso=1n cgdo=1n rsh=20 cj=1m kf=1e-25)
.model m3 NMOS(level=3 vto=0.4 tox=10n nsub=1e17 uo=500 cgso=1n cgdo=1n rsh=20 cj=1m kf=1e-25)
.model m8 NMOS(level=8 vth0=0.4 tox=4n rsh=10 cj=1m kf=1e-25)
.model m14 NMOS(level=14 vth0=0.4 toxe=3n toxp=3n toxm=3n rsh=10)
.model sv SW(vt=0.4 vh=0.05 ron=300 roff=100k)
.model so SW(vt=5 ron=300)
.model si CSW(it=1m ih=0.1m ron=300 roff=100k)
"""
ANALYSES = """.op
.ac dec 4 1meg 1g
.tran 0.1n 60n
.noise v(a) Vs dec 2 1k 100meg
.end
"""

# An element line whose name ends in {n}, with {m} for its M; the lines
# before it belong to the circuit. "a" is the port.
LINES = {
    "resistor with a card": "R{n} a 0 rn L=30u AC=250 SCALE=1.2{m}",
    "capacitor with a card": "C{n} a 0 cn L=60u{m}",
    "inductor with a card": "R1 x 0 50 TEMP=27\nL{n} a x ln SCALE=2{m}",
    "resistor with TCE": "R{n} a 0 600 TCE=0.3{m}",
    "resistor": "R{n} a 0 1k TC1=1m{m}",
    "capacitor": "C{n} a 0 2p{m}",
    "inductor": "Rl a l 50 TEMP=27\nL{n} l 0 1u{m}",
    "diode": "D{n} a 0 dm{m}",
    "diode area": "D{n} a 0 dm 2{m}",
    "reversed diode": "D{n} 0 a dm AREA=2{m}",
    "npn": "Rb a b 10k TEMP=27\nQ{n} a b 0 qn{m}",
    "npn area": "Rb a b 10k TEMP=27\nQ{n} a b 0 qn 1.5{m}",
    "npn upside down": "Rb a b 10k TEMP=27\nQ{n} 0 b a qn AREA=2{m}",
    "npn substrate": "Rb a b 10k TEMP=27\nQ{n} a b 0 0 qn{m}",
    "pnp": "Rb b 0 10k TEMP=27\nQ{n} 0 b a qp{m}",
    "jfet": "J{n} a 0 0 jn{m}",
    "jfet area": "J{n} a 0 0 jn 2{m}",
    "mesfet": "Z{n} a 0 0 zm 2{m}",
    "level 1": "M{n} a a 0 0 m1 W=10u L=1u AD=10p AS=10p PD=20u PS=20u NRD=1 NRS=1{m}",
    "level 3": "M{n} a a 0 0 m3 W=10u L=1u AD=10p AS=10p PD=20u PS=20u NRD=1 NRS=1{m}",
    "bsim3": "M{n} a a 0 0 m8 W=5u L=0.5u AD=5p AS=5p PD=10u PS=10u NRD=1 NRS=1{m}",
    "bsim4": "M{n} a a 0 0 m14 W=5u L=0.2u AD=5p AS=5p PD=10u PS=10u{m}",
    "current source": "I{n} 0 a DC 1m AC 2m SIN(1m 0.5m 50meg){m}",
    "transconductance": "G{n} a 0 a 0 1m{m}",
    "transconductance poly": "G{n} a 0 POLY(1) a 0 0 1m 0.5m{m}",
    "current gain": "Ra a c 1k TEMP=27\nVc c 0 0\nF{n} a 0 Vc 0.5{m}",
    "current gain poly": "Ra a c 1k TEMP=27\nVc c 0 0\nF{n} a 0 POLY(1) Vc 0 0.5 100{m}",
    "resistor by an expression": "R{n} a 0 R='1k*(1+V(a))' TC1=1m{m}",
    "capacitor by an expression": "C{n} a 0 C='2p*(1+V(a))' TC1=1m{m}",
    "capacitor by its charge": "C{n} a 0 Q='2p*V(a)^2' TC1=1m{m}",
    "inductor by an expression": "Rl a l 50 TEMP=27\nL{n} l 0 L='1u*(1+3*V(a))' TC1=1m{m}",
    "behavioral current": "B{n} a 0 I=1m*V(a)^2+1p*ddt(V(a)) TC1=1m{m}",
    "transconductance by an expression": "G{n} a 0 VALUE={{1m*V(a)^2}} TC1=1m{m}",
    "transconductance by a table": "G{n} a 0 TABLE {{V(a)}} = (0,0) (0.7,1m) (2,1.5m) TC1=1m{m}",
}

# The body of a subcircuit between the ports p and n
BODIES = {
    "resistor": "R1 p x 1k\nR2 x n 500 M=2",
    "rc": "R1 p x 300\nC1 x n 2p",
    "coupled inductors": "R1 p x 50\nL1 x n 1u\nL2 y n 2u\nK1 L1 L2 0.8\nR2 y n 100",
    "diode": "R1 p x 100\nD1 x n dm AREA=2",
    "npn": "R1 p b 10k\nQ1 p b n qn M=2",
    "jfet": "J1 p n n jn",
    "mesfet": "Z1 p n n zm 1.5",
    "level 1": "M1 p p n n m1 W=10u L=1u AD=10p AS=10p",
    "level 3": "M1 p p n n m3 W=10u L=1u AD=10p AS=10p M=2",
    "bsim3": "M1 p p n n m8 W=5u L=0.5u AD=5p AS=5p",
    "bsim4": "M1 p p n n m14 W=5u L=0.2u AD=5p AS=5p M=2",
    "sources": "V1 p x 0.2\nR1 x n 1k\nI1 n p 1m AC 1m",
    "voltage gain": "E1 x n p n 0.5\nR1 p x 1k",
    "voltage gain poly": "E1 x n POLY(1) p n 0.1 0.2 0.1\nR1 p x 1k",
    "transconductance": "G1 p n p n 1m",
    "transconductance poly": "G1 p n POLY(1) p n 0 1m 1m",
    "current gain": "R1 p x 1k\nV1 x n 0\nF1 p n V1 0.5",
    "current gain poly": "R1 p x 1k\nV1 x n 0\nF1 p n POLY(1) V1 0 0.5 100",
    "transresistance": "R1 p x 1k\nV1 x n 0\nH1 y n V1 300\nR2 p y 1k",
    "transresistance poly": "R1 p x 1k\nV1 x n 0\nH1 y n POLY(1) V1 0.1 300 1e5\nR2 p y 1k",
    "behavioral current": "R1 p x 1k\nV1 x n 0\nB1 p n I={0.3*I(V1) + 1m*V(p,n)^2 + 1e2*i(v1)^2}",
    "behavioral voltage": "R1 p x 1k\nV1 x n 0\nB1 y n V=0.2*V(p,n) + 300*I(V1)\nR2 p y 1k",
    "values by expressions": "R1 p x R='1k*(1+V(p,n)^2)'\nC1 x n C='2p*(1+V(x,n))'\nC2 p n Q='1p*V(p,n)^2'",
    "inductor by an expression": "R1 p x 50\nL1 x n L='1u*(1+10*I(L1))'",
    "voltage by an expression": "R1 p x 1k\nE1 x n VALUE={0.2*V(p,n)+1n*ddt(V(p,n))}",
    "voltage switch": "S1 p x p n sv\nR1 x n 1k\nR2 p n 2k",
    "voltage switch without roff": "S1 p x p n so\nC1 x n 1p\nR2 p n 2k",
    "current switch": "R1 p x 1k\nV1 x n 0\nW1 p n V1 si",
    "lossless line": "T1 p n y n Z0=150 TD=1.1n\nR1 y n 100",
    "lossy line": "O1 p n y n R=5 L=300n C=100p G=1u TD=2n\nR1 y n 100",
    "nested": "X1 p n inner M=2\nX2 p y inner\nR1 y n 1k",
}
AREA_REFERENCE = {
    "D1 a 0 dm AREA=2.5": (1.07997732, -0.00710011338, 0.0389810506, 6.68139165e-10),
    "D1 a 0 dm AREA=2 M=3": (1.01566716, -0.00742166418, 0.0171715696, 5.34057994e-10),
    "Rb a b 10k\nQ1 a b 0 qn 2.5": (1.71888966, -0.00390555172, 0.147979395, 3.93582793e-08),
    "Rb a b 10k\nQ1 a b 0 qn AREA=2 M=3": (1.70716722, -0.00396416392, 0.0735710957, 3.87634742e-08),
    "Rb b 0 10k\nQ1 0 b a qp AREA=2 M=2": (1.60011121, -0.00449944396, 0.167407217, 2.70012199e-08),
    "J1 a 0 0 jn 2.5": (1.07152676, -0.00714236621, 0.255611772, 4.94209771e-09),
    "J1 a 0 0 jn AREA=2 M=3": (0.533854044, -0.00983072978, 0.121200505, 2.4067235e-09),
    "Z1 a 0 0 zm AREA=2 M=3": (0.401500648, -0.0104924968, 0.132272046, 2.25364914e-09),
}
# R, C and L lines and the value that they mean, from the equations of the
# ngspice manual (3.3.1 to 3.3.11) with the cards of these lines
PASSIVE_CARDS = """
.model rc R(rsh=50 defw=4u narrow=0.5u short=1u tc1=1m tc2=20u)
.model rr RES(r=700 tc1=3m)
.model rs R(res=700 rsh=50 l=20u w=2u)
.model re R(tce=0.5 tc1=1m tc2=2m)
.model ro R(tc1=2m tnom=17)
.model cc C(cj=1m cjsw=1n defw=30u narrow=1u short=2u tc1=2m)
.model cd C(cj=1m defl=50u defw=40u)
.model co C(thick=20n)
.model ch C(thick=20n di=7.8)
.model cv C(cap=2p cj=1m tc2=10u)
.model li L(ind=20n tc1=4m tc2=10u)
"""
PASSIVE_VALUES = {
    "R1 a 0 rc L=21u W=2.5u": 50 * 20 / 2,
    "R1 a 0 rc L=36u": 50 * 35 / 3.5,
    "R1 a 0 300 rc L=21u": 300,
    "R1 a 0 rc 300": 300,
    "R1 a 0 rc R=300": 300,
    "R1 a 0 RESISTANCE={3*100}": 300,
    "R1 a 0 rr": 700,
    "R1 a 0 rs": 50 * 20 / 2,
    "R1 a 0 rs W=4u SCALE=3": 3 * 50 * 20 / 4,
    "R1 a 0 rr SCALE=0.5 DTEMP=10": 0.5 * 700 * 1.03,
    "R1 a 0 rc L=21u W=2.5u DTEMP=50": 500 * (1 + 0.05 + 0.05),
    "R1 a 0 rc 1k DTEMP=50 TC1=2m": 1000 * (1 + 0.1 + 0.05),
    "R1 a 0 rc 1k DTEMP=50 TC2=0": 1000 * (1 + 0.05),
    "R1 a 0 1k DTEMP=20 TC=1m": 1000 * 1.02,
    "R1 a 0 1k DTEMP=20 TC=1m 50u": 1000 * (1 + 0.02 + 0.02),
    "R1 a 0 1k DTEMP=20 TC = 1m, {5*10u}": 1000 * (1 + 0.02 + 0.02),
    "R1 a 0 re 1k DTEMP=20": 1000 * 1.01 ** 10,
    "R1 a 0 re 1k DTEMP=20 TC1=5m": 1000 * 1.01 ** 10,
    "R1 a 0 1k DTEMP=20 TCE=-1": 1000 * 1.01 ** -20,
    "R1 a 0 ro 1k": 1000 * 1.02,
    "C1 a 0 cc L=52u W=21u": 1e-3 * 50e-6 * 20e-6 + 2e-9 * 70e-6,
    "C1 a 0 cc L=52u": 1e-3 * 50e-6 * 29e-6 + 2e-9 * 79e-6,
    "C1 a 0 cd": 1e-3 * 50e-6 * 40e-6,
    "C1 a 0 cd W=20u SCALE=2": 2 * 1e-3 * 50e-6 * 20e-6,
    "C1 a 0 co L=30u W=40u": 3.453143e-11 / 20e-9 * 30e-6 * 40e-6,
    "C1 a 0 ch L=30u W=40u": 2 * 3.453143e-11 / 20e-9 * 30e-6 * 40e-6,
    "C1 a 0 cv L=30u W=40u": 2e-12,
    "C1 a 0 cv DTEMP=100": 2e-12 * 1.1,
    "C1 a 0 1p cc DTEMP=10": 1e-12 * 1.02,
    "C1 a 0 C=1p TC1=1m TC2=20u DTEMP=50": 1e-12 * 1.1,
    "C1 a 0 cc CAP=3p": 3e-12,
    "C1 a 0 CAPACITANCE=3p SCALE=0.5": 1.5e-12,
    "R1 x 0 50\nL1 a x li": 20e-9,
    "R1 x 0 50\nL1 a x li DTEMP=100 SCALE=2": 2 * 20e-9 * 1.5,
    "R1 x 0 50\nL1 a x li 30n": 30e-9,
    "R1 x 0 50\nL1 a x L=30n TC=1m DTEMP=20": 30e-9 * 1.02,
    "R1 x 0 50\nL1 a x INDUCTANCE=30n": 30e-9,
}
INNER = ".subckt inner p n\nR1 p x 200\nD1 x n dm\nV1 x y 0.1\nF1 p n V1 0.1\nR2 y n 3k\n.ends\n"


def read_raw(path):
    """The plots of an ASCII raw file, {plot name: {vector: [values]}}"""
    plots = {}
    for part in path.read_text().split("Title:")[1:]:
        header, values = part.split("\nValues:")
        header, variables = header.split("\nVariables:")
        names = [line.split()[1].lower() for line in variables.splitlines() if line.strip()]
        words, width = values.split(), len(names) + 1  # each point is its index and the values
        plots[header.split("Plotname:")[1].splitlines()[0].strip()] = {
            name: [float(word) for word in words[k::width]] for k, name in enumerate(names, 1)}
    return plots


def run_deck(text):
    """The finished process and the directory of its files, removed after use"""
    directory = tempfile.TemporaryDirectory()
    deck = Path(directory.name) / "circuit.cir"
    deck.write_text(text)
    result = subprocess.run([str(BINARY), str(deck), "--raw-out", str(deck.with_name("out.raw"))],
                            cwd=directory.name, capture_output=True, text=True, timeout=60)
    return result, directory


def simulate(circuit, analyses=ANALYSES, bias=0.8, top=1.6):
    """The quantities of the port, {"<analysis> <name>": [values]}"""
    result, directory = run_deck(BENCH.format(bias=bias, top=top) + circuit + "\n" + analyses)
    with directory:
        if result.returncode != 0 or "is not used" in result.stderr:
            raise AssertionError(circuit + "\n" + result.stdout + result.stderr)
        path = Path(directory.name)
        found = {f"{plot} {name}": plots[name] for plot, plots in read_raw(path / "out.raw").items()
                 for name in ("time", "v(a)", "i(vs)") if name in plots}
        with (path / "circuit_ac.csv").open() as file:
            for row in csv.DictReader(line for line in file if not line.startswith("#")):
                for name in ("v(a)_real", "v(a)_imag"):
                    found.setdefault(f"AC {name}", []).append(float(row[name]))
    table = result.stdout.split("onoise (V/sqrt(Hz))")[1].splitlines()[1:]
    found["noise"] = [float(line.split()[1]) for line in table if line[:1].isdigit()]
    return found


class ElementParameters(unittest.TestCase):
    def simulate_all(self, circuits, **options):
        """simulate() for each of the circuits, some of them at a time"""
        with ThreadPoolExecutor(max_workers=min(8, os.cpu_count() or 1)) as pool:
            return dict(zip(circuits, pool.map(lambda circuit: simulate(circuit, **options), circuits)))

    def assert_equal(self, first, second, tolerance=2e-6):
        self.assertEqual(list(first), list(second))
        self.assertGreaterEqual(len(first), 7, list(first))
        for name, values in first.items():
            others = second[name]
            self.assertEqual(len(values), len(others), name)
            if name == "noise":  # printed with six digits
                error = max(abs(x / y - 1) for x, y in zip(values, others))
                self.assertLessEqual(error, 2e-5, name)
                continue
            error = max(abs(x - y) for x, y in zip(values, others))
            self.assertLessEqual(error, tolerance * max(map(abs, others)) + 1e-15, name)

    def assert_pairs(self, pairs):
        """The two circuits of each pair {name: (circuit, circuit)} are equal"""
        found = self.simulate_all({circuit for pair in pairs.values() for circuit in pair})
        for name, (first, second) in pairs.items():
            with self.subTest(circuit=name):
                self.assert_equal(found[first], found[second])

    def test_m_of_an_element_is_that_many_in_parallel(self):
        pairs = {}
        for name, text in LINES.items():
            before, _, line = text.rpartition("\n")
            copies = "\n".join(line.format(n=k, m="") for k in range(1, COPIES + 1))
            pairs[name] = (before + "\n" + line.format(n=1, m=f" M={COPIES}"), before + "\n" + copies)
        self.assert_pairs(pairs)

    def test_m_of_an_instance_is_that_many_in_parallel(self):
        pairs = {}
        for name, body in BODIES.items():
            definition = f"{INNER}.subckt sub p n\n{body}\n.ends\n"
            copies = "\n".join(f"X{k} a 0 sub" for k in range(1, COPIES + 1))
            pairs[name] = (f"{definition}X1 a 0 sub M={COPIES}", definition + copies)
        self.assert_pairs(pairs)

    def test_temperatures_of_an_element(self):
        # The other elements of the circuit do not depend on its temperature
        pairs = {}
        for name, text in LINES.items():
            if text.rpartition("\n")[2][0] in "IGF" and "TC1" not in text:
                continue
            circuit = text.replace("{n}", "1")
            hot = circuit.format(m="") + "\n.temp 85"
            for given in ("TEMP=85", "DTEMP=58", "DTEMP=5 TEMP=85"):
                pairs[f"{name}, {given}"] = (circuit.format(m=" M=1 " + given), hot)
            pairs[f"{name}, DTEMP=-15"] = (circuit.format(m=" DTEMP=-15") + "\n.temp 100", hot)
        self.assert_pairs(pairs)

    def test_area_and_m_as_in_ngspice(self):
        # ngspice-47 (run 2026-12-24): V(a), the current of Vs, the magnitude
        # of V(a) at 1 GHz and the output noise at 1 kHz, mostly flicker noise:
        # M transistors carry a current of their own each, a larger area one
        for circuit, found in self.simulate_all(AREA_REFERENCE, bias=2.5, top=2.6).items():
            reference = AREA_REFERENCE[circuit]
            with self.subTest(circuit=circuit):
                real, imaginary = found["AC v(a)_real"][-1], found["AC v(a)_imag"][-1]
                values = (found["DC Operating Point v(a)"][0], found["DC Operating Point i(vs)"][0],
                          abs(complex(real, imaginary)), found["noise"][0])
                for value, expected, tolerance in zip(values, reference, (1e-5, 1e-5, 1e-5, 5e-5)):
                    self.assertLessEqual(abs(value / expected - 1), tolerance, (values, reference))

    def test_values_of_resistors_capacitors_and_inductors(self):
        pairs = {}
        for circuit, value in PASSIVE_VALUES.items():
            before, _, line = circuit.rpartition("\n")
            # The noise of a resistor is that of its own temperature
            own = " ".join(word for word in line.split() if word.startswith("DTEMP"))
            plain = " ".join(line.split()[:3]) + f" {value!r} {own}"
            pairs[circuit] = (PASSIVE_CARDS + circuit, before + "\n" + plain)
        self.assert_pairs(pairs)

    def test_resistance_of_the_ac_analysis(self):
        # AC= goes into the AC analysis only: the operating point and the
        # transient have the other value
        line = "R1 a 0 1k AC=2k SCALE=3 TC1=10m DTEMP=10"
        found = simulate(line)
        for value, analysis in ((3300, ("DC", "Transient")), (6600, ("AC",))):
            plain = simulate(f"R1 a 0 {value} DTEMP=10")
            pick = lambda values: {k: v for k, v in values.items() if k.startswith(analysis)}
            for name, values in pick(plain).items():
                with self.subTest(quantity=name):
                    self.assertLessEqual(max(abs(x - y) for x, y in zip(found[name], values)), 2e-6)

    def test_noise_of_a_resistor(self):
        noise = {name: simulate(circuit)["noise"] for name, circuit in {
            "none": "R1 a 0 1k NOISY=0", "keyword": "R1 a 0 rn 1k NOISE=0", "thermal": "R1 a 0 1k",
            "flicker": "R1 a 0 rn 1k L=30u W=2u",
        }.items()}
        # Behind Rs = 200 ohm at 27 C: 4kT Rp^2 / Rs, and 4kT Rp with that of R1.
        # ngspice-47 (run 2026-12-24) gives the flicker noise of this equation
        # within 1e-7, but takes 2 SHORT and 2 NARROW from the length and the
        # width, where its manual takes one of each
        kt4 = 4 * 1.380649e-23 * 300.15
        parallel = 200 / 1.2
        current = 0.8 / 1200
        flicker = 1e-22 * current ** 1.5 / ((1.8e-6) ** 0.9 * (29.5e-6) ** 0.8 * 1000 ** 1.2)
        for name, expected in {
            "none": kt4 * parallel ** 2 / 200, "keyword": kt4 * parallel ** 2 / 200, "thermal": kt4 * parallel,
            "flicker": kt4 * parallel + flicker * parallel ** 2,
        }.items():
            with self.subTest(resistor=name):
                self.assertAlmostEqual(noise[name][0] ** 2 / expected, 1, delta=1e-4)
        self.assertGreater(noise["flicker"][0], 1.2 * noise["thermal"][0])

    def test_initial_current_is_that_of_one_inductor(self):
        line = "L{n} a 0 1u IC=1m{m}"
        copies = "\n".join(line.format(n=k, m="") for k in range(1, COPIES + 1))
        first, second = (simulate(circuit + "\n.tran 0.1n 20n UIC", ".noise v(a) Vs lin 1 1k 1k\n.ac lin 1 1k 1k\n.end\n")
                         for circuit in (line.format(n=1, m=" M=3"), copies))
        name = "Transient Analysis i(vs)"
        self.assertAlmostEqual(first[name][1], second[name][1], delta=1e-9)
        self.assertLess(first[name][1], -2e-3)

    def test_m_that_the_subcircuit_declares_is_its_own(self):
        # As in ngspice-47: a declared M is a parameter like any other, and one
        # that is not declared multiplies and is seen in the body as well
        body = "\nR1 p n {1k*m}\n.ends\nX1 a 0 sub M=4"
        declared = simulate(".subckt sub p n m=1" + body)
        self.assert_equal(declared, simulate("R1 a 0 4k"))
        self.assert_equal(simulate(".subckt sub p n" + body), simulate("R1 a 0 1k"))

    def test_lines_that_are_errors(self):
        for circuit, message in {
            "R1 a 0 1k M=0": "R1: M must be positive",
            "D1 a 0 dm M=-1": "D1: M must be positive",
            "D1 a 0 dm -2": "D1: the area must be positive",
            "Q1 a a 0 qn AREA=0": "Q1: the area must be positive",
            "M1 a a 0 mv M=2\n.model mv NMOS(level=20)": "the VDMOS (level 20) has no parallel multiplier",
            ".subckt s p n\nM1 p p n mf\n.ends\nX1 a 0 s M=2\n.model mf NMOS(level=12)":
                "X1.M1: the FinFET (level 12) has no parallel multiplier",
            ".subckt s p n\nS1 p n n VBF=3\n.ends\nX1 a 0 s M=2": "X1.S1: a subcircuit instance with M cannot hold",
            ".subckt s p n\nR1 p n 1k\n.ends\nX1 a 0 s M=0": "X1: M must be positive",
            "R1 a 0 L=10u": "R1: no value: neither the line nor a resistor model gives one",
            "R1 a 0 rn": "R1: no value",
            "R1 a 0 1k R=2k": "R1: the value is given twice",
            "R1 a 0 cn L=10u": "R1: cn is not a resistor model",
            "R1 a 0 nowhere": "Undefined resistor model: nowhere",
            "R1 a 0 rn L=0.4u": "R1: the length and the width must be positive",
            "R1 a 0 1k SCALE=0": "R1: SCALE must be positive",
            "R1 a 0 1k AC=0": "the AC resistance must be positive: R1",
            "R1 a 0 1k TC=1m 2m 3m": "R1: TC takes one or two coefficients",
        }.items():
            with self.subTest(circuit=circuit):
                result, directory = run_deck(BENCH.format(bias=1, top=1) + circuit + "\n.op\n.end\n")
                directory.cleanup()
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(message, result.stderr)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", required=True)
    args, rest = parser.parse_known_args()
    BINARY = Path(args.binary).resolve()
    unittest.main(argv=[sys.argv[0], *rest])

#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Runs one netlist of examples/ and checks its result against the analytic
solution quoted in the netlist, examples/README.md and the manuals.

  test_examples.py --binary build/kirimaspice --examples examples --case rc_step

Each case runs the program in a temporary directory, so no output is written
next to the examples. The expected values come from analytic solutions; the
tolerances are those of the method, not of the implementation: AC and DC
results are exact up to rounding, and a transient result differs from the
exact solution by the local truncation error of the integration method.
"""

from __future__ import annotations

import argparse
import cmath
import csv
import math
import re
import statistics
import subprocess
import sys
import tempfile
from pathlib import Path

BOLTZMANN = 1.380649e-23  # J/K, exact in the SI since 2019
CHARGE = 1.602176634e-19  # C, exact in the SI since 2019
KELVIN_27C = 300.15


def run(binary: Path, netlist: Path, *args: str) -> str:
    done = subprocess.run([str(binary), str(netlist), *args],
                          capture_output=True, text=True)
    if done.returncode != 0:
        sys.exit(f"{netlist.name}: exit code {done.returncode}\n{done.stdout}{done.stderr}")
    return done.stdout


def read_raw(path: Path, plotname: str) -> list[dict[str, float]]:
    """Reads the plot named plotname of an ASCII SPICE3 raw file."""
    lines = path.read_text().splitlines()
    starts = [i for i, line in enumerate(lines) if line == f"Plotname: {plotname}"]
    if not starts:
        sys.exit(f"{path.name}: no plot '{plotname}'")
    lines = lines[starts[-1]:]
    first = lines.index("Variables:")
    values = lines.index("Values:")
    names = [line.split()[1] for line in lines[first + 1:values]]
    rows, current = [], None
    for line in lines[values + 1:]:
        fields = line.split()
        if not fields:
            continue
        if line.startswith("Title:"):
            break
        if len(fields) == 2:  # "<index> <first value>" starts a point
            if current:
                rows.append(current)
            current = [float(fields[1])]
        else:
            current.append(float(fields[0]))
    rows.append(current)
    return [dict(zip(names, row)) for row in rows]


def printed(stdout: str, name: str) -> float:
    match = re.search(rf"^{re.escape(name)} = (\S+) [VA]$", stdout, re.M)
    if not match:
        sys.exit(f"'{name}' not printed:\n{stdout}")
    return float(match.group(1))


def check(label: str, got: float, expected: float, tol: float) -> bool:
    ok = abs(got - expected) <= tol
    print(f"{'ok  ' if ok else 'FAIL'} {label}: got {got:.9g}, expected {expected:.9g} (tolerance {tol:g})")
    return ok


def case_divider(binary: Path, examples: Path, tmp: Path) -> bool:
    out = run(binary, examples / "test_simple_divider.sp")
    # Two equal resistors across 3.3 V.
    return all([
        check("V(n2)", printed(out, "V(n2)"), 1.65, 1e-6),
        check("I(VDD)", printed(out, "I(VDD)"), -3.3 / 2000.0, 1e-9),
    ])


def case_params_subckt(binary: Path, examples: Path, tmp: Path) -> bool:
    out = run(binary, examples / "params_subckt.sp")
    vh = 4.0 / 2.0
    return all([
        check("V(out)", printed(out, "V(out)"), vh * 2e3 / 3e3, 1e-5),
        check("V(xout)", printed(out, "V(xout)"), vh * 1e3 / 4e3, 1e-5),
        check("I(V1)", printed(out, "I(V1)"), -(vh / 3e3 + vh / 4e3), 1e-8),
    ])


def case_rc_step(binary: Path, examples: Path, tmp: Path) -> bool:
    raw = tmp / "rc_step.raw"
    run(binary, examples / "rc_step.sp", "--raw-out", str(raw))
    rows = read_raw(raw, "Transient Analysis")
    at_1ms = next(r for r in rows if abs(r["time"] - 1e-3) < 1e-12)
    # h = 10 us, tau = 1 ms. The first step is backward Euler and the rest
    # trapezoidal: the first step's error, (h/tau)^2 / 2 = 5e-5 decayed by
    # e^-1, is 1.8e-5 at 1 ms, and the trapezoidal steps add about
    # (h/tau)^2 / 12 * e^-1 = 3e-6. Allow 5e-5.
    return check("V(out) at 1 ms", at_1ms["v(out)"], 1.0 - math.exp(-1.0), 5e-5)


def case_rc_discharge(binary: Path, examples: Path, tmp: Path) -> bool:
    text = (examples / "rc_discharge.sp").read_text()
    exact = math.exp(-1.0)
    # h/tau = 0.01. Backward Euler is first order: its error at 1 ms is about
    # (h/tau) / 2 * e^-1 = 1.8e-3. The trapezoidal rule (whose first step is
    # backward Euler) and BDF2 are second order, with errors of the order of
    # (h/tau)^2 = 1e-4 times a constant below one.
    bounds = {"trap": 5e-5, "gear": 1e-4, "euler": 3e-3}
    results = []
    for method, tol in bounds.items():
        deck = tmp / f"rc_discharge_{method}.sp"
        deck.write_text(text.replace("METHOD=trap", f"METHOD={method}"))
        raw = tmp / f"rc_discharge_{method}.raw"
        run(binary, deck, "--raw-out", str(raw))
        last = read_raw(raw, "Transient Analysis")[-1]
        results.append(check(f"V(out) at 1 ms, METHOD={method}", last["v(out)"], exact, tol))
    # Without UIC, .IC holds V(out) at 1 V for the operating point that starts
    # the transient, as in SPICE, so the discharge is the same.
    deck = tmp / "rc_discharge_no_uic.sp"
    deck.write_text(text.replace(" UIC\n", "\n"))
    raw = tmp / "rc_discharge_no_uic.raw"
    run(binary, deck, "--raw-out", str(raw))
    rows = read_raw(raw, "Transient Analysis")
    results.append(check("V(out) at 0 without UIC", rows[0]["v(out)"], 1.0, 1e-9))
    results.append(check("V(out) at 1 ms without UIC", rows[-1]["v(out)"], exact, bounds["trap"]))
    return all(results)


def case_rc_lowpass_ac(binary: Path, examples: Path, tmp: Path) -> bool:
    run(binary, examples / "rc_lowpass_ac.sp", "-o", str(tmp / "rc_lowpass"))
    with open(tmp / "rc_lowpass_ac.csv", newline="") as handle:
        rows = list(csv.DictReader(line for line in handle if not line.startswith("#")))
    row = next(r for r in rows if abs(float(r["frequency"]) - 1e3) < 1e-6)
    h = 1.0 / (1.0 + 2j * math.pi * 1e3 * 1e3 * 1e-6)
    return all([
        check("|V(out)| at 1 kHz [dB]", float(row["v(out)_mag_dB"]), 20 * math.log10(abs(h)), 1e-6),
        check("phase of V(out) at 1 kHz [deg]", float(row["v(out)_phase_deg"]),
              math.degrees(cmath.phase(h)), 1e-6),
    ])


def case_diode_iv(binary: Path, examples: Path, tmp: Path) -> bool:
    raw = tmp / "diode_iv.raw"
    run(binary, examples / "diode_iv.sp", "--raw-out", str(raw))
    vt = BOLTZMANN * KELVIN_27C / CHARGE
    results = []
    for row in read_raw(raw, "DC Sweep"):
        v = row["V1"]
        # The junction current with SPICE's GMIN of 1e-12 S in parallel with
        # it (ngspice-47 gives -7.53051e-9 A at 0.35 V, run 2026-11-21).
        diode = 1e-14 * (math.exp(v / vt) - 1.0) + 1e-12 * v
        # Relative 1e-6 is far above rounding and far below any model change.
        tol = max(1e-6 * abs(diode), 1e-18)
        results.append(check(f"I(V1) at {v:.2f} V", row["i(v1)"], -diode, tol))
    return all(results)


def table(stdout: str, heading: str) -> list[list[float]]:
    """The rows of numbers of the table printed under a heading."""
    rows: list[list[float]] = []
    for line in stdout.split(f"=== {heading} ===", 1)[1].splitlines():
        try:
            row = [float(field) for field in line.split()]
        except ValueError:
            row = []
        if row:
            rows.append(row)
        elif rows:
            break
    return rows


def value_of(stdout: str, name: str) -> float:
    match = re.search(rf"^{re.escape(name)} = (\S+)", stdout, re.M)
    if not match:
        sys.exit(f"'{name}' not printed:\n{stdout}")
    return float(match.group(1))


def case_rlc_step(binary: Path, examples: Path, tmp: Path) -> bool:
    raw = tmp / "rlc_step.raw"
    out = run(binary, examples / "rlc_step.sp", "--raw-out", str(raw))
    r, l, c = 12.6491106, 1e-3, 1e-6
    a = r / (2 * l)
    wd = math.sqrt(1 / (l * c) - a * a)
    results = []
    # h = 0.5 us, w0 h = 0.0158. The trapezoidal rule shifts the frequency by
    # (w0 h)^2 / 12 of itself, 2e-5, and its first step is backward Euler, an
    # error of the order of (w0 h)^2 / 2 = 1.2e-4. Allow 3e-4 at every point.
    worst = 0.0
    for row in read_raw(raw, "Transient Analysis"):
        t = row["time"]
        exact = 1 - math.exp(-a * t) * (math.cos(wd * t) + a / wd * math.sin(wd * t))
        worst = max(worst, abs(row["v(out)"] - exact))
    results.append(check("largest difference from the exact step response", worst, 0.0, 3e-4))
    results.append(check("vpeak", value_of(out, "vpeak"), 1 + math.exp(-a * math.pi / wd), 3e-4))
    poles = [(float(m[1]), float(m[2])) for m in
             re.finditer(r"^\s+\d+\s+(\S+)\s+(\S+)\s+\S+\s+\S+\s*$", out, re.M)]
    if len(poles) != 2:
        sys.exit(f"expected two poles:\n{out}")
    for (real, imag), sign in zip(sorted(poles, key=lambda pole: -pole[1]), (1, -1)):
        results.append(check("real part of the pole [1/s]", real, -a, 1e-5 * a))
        results.append(check("imaginary part of the pole [1/s]", imag, sign * wd, 1e-5 * wd))
    return all(results)


def case_rc_step_param(binary: Path, examples: Path, tmp: Path) -> bool:
    out = run(binary, examples / "rc_step_param.sp")
    runs = re.split(r"^=== Step CVAL = (\S+) ===$", out, flags=re.M)[1:]
    steps = [(float(c), value_of(text, "t50")) for c, text in zip(runs[::2], runs[1::2])]
    results = [check("number of steps", len(steps), 3, 0)]
    for (c, t50), expected in zip(steps, (0.5e-6, 1e-6, 2e-6)):
        # A straight line between points 5 us apart: h^2 / (8 RC) = 6e-9 s at most;
        # the first step, backward Euler, delays the curve by about h^2 / (2 RC) = 2.5e-8 s.
        results.append(check("C of the step", c, expected, 1e-15))
        results.append(check(f"t50 for {c:g} F", t50, 1e3 * expected * math.log(2), 5e-8))
    return all(results)


def case_square_fourier(binary: Path, examples: Path, tmp: Path) -> bool:
    out = run(binary, examples / "square_fourier.sp")
    results = []
    for signal, filtered in (("v(in)", False), ("v(out)", True)):
        text = out.split(f"Signal: {signal}", 1)[1]
        text = text[:text.index("THD") + 60]
        rows = {int(m[1]): float(m[2]) for m in re.finditer(r"^\s+(\d+) \S+ (\S+) \S+ \S+ \S+$", text, re.M)}
        amplitudes = {}
        for n in range(1, 10):
            exact = 2 / (math.pi * n) if n % 2 else 0.0
            if filtered:
                exact /= math.sqrt(1 + n * n)
            amplitudes[n] = exact
            # 1000 points per period: the ninth harmonic has 111, and the step at each edge counts to half a point.
            results.append(check(f"{signal} harmonic {n}", rows[n], exact, 3e-5))
        thd = 100 * math.sqrt(sum(amplitudes[n] ** 2 for n in range(2, 10))) / amplitudes[1]
        got = float(re.search(r"THD\): (\S+)%", text)[1])
        results.append(check(f"{signal} THD [%]", got, thd, 0.01))
    return all(results)


def case_rc_noise(binary: Path, examples: Path, tmp: Path) -> bool:
    out = run(binary, examples / "rc_noise.sp")
    r, c = 1e3, 1e-12
    density = math.sqrt(4 * BOLTZMANN * KELVIN_27C * r)
    results = []
    for frequency, onoise, inoise in table(out, "Noise Analysis"):
        gain = 1 / math.sqrt(1 + (2 * math.pi * frequency * r * c) ** 2)
        if frequency in (1e3, 1e6, 1e9):
            results.append(check(f"onoise at {frequency:g} Hz", onoise, density * gain, 1e-5 * density))
            results.append(check(f"inoise at {frequency:g} Hz", inoise, density, 1e-5 * density))
    results.append(check("frequencies checked", len(results), 6, 0))
    corner = 1 / (2 * math.pi * r * c)
    total = density * math.sqrt(corner * (math.atan(1e11 / corner) - math.atan(1e3 / corner)))
    # The sum over 20 points per decade is good to a part in a thousand.
    results.append(check("onoise_total", value_of(out, "onoise_total"), total, 1e-3 * total))
    return all(results)


def case_tline_reflection(binary: Path, examples: Path, tmp: Path) -> bool:
    raw = tmp / "tline.raw"
    run(binary, examples / "tline_reflection.sp", "--raw-out", str(raw))
    rows = read_raw(raw, "Transient Analysis")
    source, load = (25 - 50) / (25 + 50), (150 - 50) / (150 + 50)
    results = []
    for k in range(5):
        # The wave that leaves the source for the k-th time, and the sums at the two ends.
        wave = [2 / 3 * (source * load) ** n for n in range(k + 1)]
        far = sum(w * (1 + load) for w in wave)
        near = 2 / 3 + sum(w * load * (1 + source) for w in wave[:-1])
        for name, value, t in (("v(near)", near, 20e-9 * k + 5e-9), ("v(far)", far, 20e-9 * k + 15e-9)):
            row = min(rows, key=lambda r: abs(r["time"] - t))
            results.append(check(f"{name} at {t * 1e9:.0f} ns", row[name], value, 1e-9))
    return all(results)


def case_mos_amplifier(binary: Path, examples: Path, tmp: Path) -> bool:
    raw = tmp / "amp.raw"
    out = run(binary, examples / "mos_amplifier.sp", "--raw-out", str(raw), "-o", str(tmp / "amp"))
    vdd, rd, beta, vov, lam = 1.8, 1e4, 1e-3, 0.3, 0.05
    i0 = beta / 2 * vov * vov
    vd = (vdd - rd * i0) / (1 + rd * i0 * lam)
    gm, gds = beta * vov * (1 + lam * vd), lam * i0
    rout = 1 / (1 / rd + gds)
    results = [
        check("V(d)", printed(out, "V(d)"), vd, 1e-5),
        check("I(VDD)", printed(out, "I(VDD)"), -i0 * (1 + lam * vd), 1e-10),
        check("gain of .TF", value_of(out, "Transfer function v(d)/VIN"), -gm * rout, 1e-5 * gm * rout),
        check("output resistance of .TF", value_of(out, "Output resistance at v(d)"), rout, 1e-5 * rout),
    ]
    sweep = read_raw(raw, "DC Sweep")
    row = min(sweep, key=lambda r: abs(r["vin"] - 1.0) if "vin" in r else abs(r["VIN"] - 1.0))
    results.append(check("V(d) of the sweep at 1 V", row["v(d)"], vd, 1e-5))
    with open(tmp / "amp_ac.csv", newline="") as handle:
        rows = list(csv.DictReader(line for line in handle if not line.startswith("#")))
    for r in rows[::10]:
        h = -gm * rout / (1 + 2j * math.pi * float(r["frequency"]) * rout * 1e-12)
        results.append(check(f"|V(d)| at {float(r['frequency']):g} Hz [dB]", float(r["v(d)_mag_dB"]),
                             20 * math.log10(abs(h)), 1e-4))
    return all(results)


def case_cmos_inverter(binary: Path, examples: Path, tmp: Path) -> bool:
    raw = tmp / "inverter.raw"
    out = run(binary, examples / "cmos_inverter.sp", "--raw-out", str(raw))
    beta, vt, lam, vdd = 2e-4, 0.5, 0.05, 1.8

    def current(vgs: float, vds: float) -> float:
        vov = vgs - vt
        if vov <= 0:
            return 0.0
        body = vov * vds - vds * vds / 2 if vds < vov else vov * vov / 2
        return beta * body * (1 + lam * vds)

    results = [check("vm", value_of(out, "vm"), vdd / 2, 1e-6)]
    # The two transistors mirror each other, so the two delays are the same.
    results.append(check("tplh - tphl [s]", value_of(out, "tplh"), value_of(out, "tphl"), 1e-14))
    for row in read_raw(raw, "DC Sweep")[::15]:
        vin = row.get("vin", row.get("VIN"))
        low, high = 0.0, vdd
        for _ in range(100):  # the pull-down current rises with the output, the pull-up current falls
            mid = (low + high) / 2
            low, high = (mid, high) if current(vin, mid) < current(vdd - vin, vdd - mid) else (low, mid)
        # Between the thresholds; outside them only GMIN and the off transistor set the last nanovolts.
        results.append(check(f"V(out) at {vin:.2f} V", row["v(out)"], (low + high) / 2 if vt < vin < vdd - vt else
                             (vdd if vin <= vt else 0.0), 1e-5))
    return all(results)


def case_lowpass_sparam(binary: Path, examples: Path, tmp: Path) -> bool:
    run(binary, examples / "lowpass_sparam.sp", "-o", str(tmp / "lowpass"))
    lines = (tmp / "lowpass.s2p").read_text().splitlines()
    results = [lines[0] == "# Hz S RI R 50"]
    rows = [[float(v) for v in line.split()] for line in lines if line[0] not in "#!"]
    results.append(check("frequencies", len(rows), 40, 0))
    for f, s11r, s11i, s21r, s21i, s12r, s12i, s22r, s22i in rows:
        s11, s21, s12 = complex(s11r, s11i), complex(s21r, s21i), complex(s12r, s12i)
        results.append(check(f"|S21| at {f:g} Hz", abs(s21), 1 / math.sqrt(1 + (f / 1e9) ** 6), 2e-6))
        results.append(check(f"|S11|^2 + |S21|^2 at {f:g} Hz", abs(s11) ** 2 + abs(s21) ** 2, 1, 2e-6))
        results.append(check(f"|S21 - S12| at {f:g} Hz", abs(s21 - s12), 0, 1e-6))
        results.append(check(f"|S22 - S11| at {f:g} Hz", abs(complex(s22r, s22i) - s11), 0, 1e-6))
    return all(results)


def case_rc_monte_carlo(binary: Path, examples: Path, tmp: Path) -> bool:
    out = run(binary, examples / "rc_monte_carlo.sp", "-o", str(tmp / "tolerance"))
    nominal = 1 / (2 * math.pi * 1e3 * 100e-9)
    results = [check("nominal fc", value_of(out, "fc"), nominal, 0.01)]
    lines = (tmp / "tolerance_mc.csv").read_text().splitlines()
    results.append(lines[1] == "run,fc")
    values = [float(line.split(",")[1]) for line in lines[2:]]
    results.append(check("runs", len(values), 2000, 0))
    # To first order the deviations of R and C add as squares; 5 Hz is over
    # 2.5 standard errors of the mean and 3.5 of the deviation of 2000 runs
    results.append(check("mean", statistics.mean(values), nominal * (1 + 0.02 ** 2 + 0.05 ** 2), 5))
    results.append(check("standard deviation", statistics.stdev(values), nominal * math.hypot(0.02, 0.05), 5))
    table = out.split("=== Monte Carlo Analysis ===")[1].splitlines()[-1].split("\t")
    results.append(check("printed mean", float(table[2]), statistics.mean(values), 0.01))
    return all(results)


def case_divider_worst_case(binary: Path, examples: Path, tmp: Path) -> bool:
    out = run(binary, examples / "divider_worst_case.sp")
    limits, optimum = out.split("=== Worst-Case Analysis ===")[1].split("=== Optimization ===")
    rows = {line.split("\t")[0]: line.split("\t")[1:] for line in (limits + optimum).splitlines()}
    results = []
    for case, r1, r2 in (("Nominal", 5100, 10000), ("Worst", 4845, 10500), ("Best", 5355, 9500)):
        voltage, *resistors = (float(v) for v in rows[case])
        results.append(resistors == [r1, r2])
        results.append(check(f"v(out), {case}", voltage, 5 * r2 / (r1 + r2), 1e-5))
    results.append(check("v(out) at the optimum", float(rows["v(out)"][0]), 3.3, 1e-5))
    results.append(check("R1 at the optimum", float(rows["r1"][0]), 1e4 * (5 / 3.3 - 1), 0.05))
    return all(results)


def case_bandgap_reference(binary: Path, examples: Path, tmp: Path) -> bool:
    out = run(binary, examples / "bandgap_reference.sp")
    k_over_q, current, saturation = BOLTZMANN / CHARGE, 50e-6, 1e-16
    results = []
    values = table(out, "DC Sweep Table")
    results.append(check("points", len(values), 34, 0))
    for celsius, base_emitter, difference, sum_ in values:
        kelvin = celsius + 273.15
        thermal, ratio = k_over_q * kelvin, kelvin / KELVIN_27C
        # IS(T) = IS (T/TNOM)^XTI exp((T/TNOM - 1) EG/Vt); of the emitter current, BF/(BF + 1) goes through IS
        hot = saturation * ratio ** 3 * math.exp((ratio - 1) * 1.11 / thermal)
        expected = thermal * math.log(current * 50 / 51 / hot)
        results.append(abs(base_emitter - expected) < 5e-6 and abs(difference - thermal * math.log(8)) < 5e-6)
        results.append(abs(sum_ - expected - 9.2 * thermal * math.log(8)) < 5e-5)
    results.append(check("v(p,e) at 125 C", values[-1][2], k_over_q * 398.15 * math.log(8), 1e-6))
    spread = value_of(out, "vmax") - value_of(out, "vmin")
    results.append(check("spread of v(ref)", spread, max(v[3] for v in values) - min(v[3] for v in values), 2e-5))
    results.append(spread < 5e-3)
    return all(results)


def case_bjt_distortion(binary: Path, examples: Path, tmp: Path) -> bool:
    out = run(binary, examples / "bjt_distortion.sp", "-o", str(tmp / "bjt_distortion"))
    vt = BOLTZMANN * KELVIN_27C / CHARGE
    amplitude, tau = 1e-3, 1e3 * 1e-9
    results = []
    rows = table(out, "Distortion Ratios to f1 (%)")
    for frequency, *ratios in rows:
        # The load damps the harmonic n by |1 + j w tau| / |1 + j n w tau| against the signal.
        w = 2 * math.pi * frequency * tau
        load = {n: abs(1 + 1j * w) / abs(1 + 1j * n * w) for n in (2, 3)}
        for stage, gm_re in ((0, 0.0), (1, 1e-3 * 25.865 / vt)):
            # ie = IE exp((v - RE ie) / VT) up to the third order in v.
            hd2 = 100 * amplitude / (4 * vt) / (1 + gm_re) ** 2 * load[2]
            hd3 = 100 * (amplitude / vt) ** 2 / 24 * abs(1 - 2 * gm_re) / (1 + gm_re) ** 4 * load[3]
            for name, got, expected in zip(("HD2", "HD3"), ratios[2 * stage:], (hd2, hd3)):
                results.append(check(f"{name} of v(c{stage + 1}) at {frequency:g} Hz [%]", got, expected, 1e-5 * expected))
    results.append(check("frequencies", len(rows), 5, 0))
    return all(results)


def case_buck_converter(binary: Path, examples: Path, tmp: Path) -> bool:
    out = run(binary, examples / "buck_converter.sp")
    vout, ripple, pin, pgate, pload, pm1, pd1, prl, warmer, eff = (value_of(out, name) for name in (
        "vout", "ripple", "pin", "pgate", "pload", "pm1", "pd1", "prl", "warmer", "eff"))
    on, period, current = 4.167e-6, 10e-6, vout / 2.5
    # The voltage of M1 while it conducts: RD, RS and the channel, 1/(KP (VGS - VTO))
    transistor = current * (0.020 + 0.005 + 1 / (20 * (10 - 0.005 * current - 3)))
    # The voltage of D1 while it conducts, with IS at its own temperature
    kelvin = KELVIN_27C + warmer
    thermal, ratio = 1.05 * BOLTZMANN * kelvin / CHARGE, kelvin / KELVIN_27C
    saturation = 1e-6 * ratio ** (3 / 1.05) * math.exp((ratio - 1) * 1.11 / thermal)
    diode = thermal * math.log(current / saturation) + 0.020 * current
    # In the steady state the mean voltage of L1 is 0. The edges of the gate add some 10 ns to the 4.167 us, 0.012 V.
    expected = (on * (12 - transistor) - (period - on) * diode) / period - 0.050 * current
    return all([
        check("V(out)", vout, expected, 0.03),
        check("ripple of i(L1)", ripple, (12 - transistor - vout - 0.050 * current) * on / 47e-6, 0.005),
        check("power of the load and the losses", pload + pm1 + pd1 + prl, pin + pgate, 1e-3),
        check("power of the load", pload, vout ** 2 / 2.5, 1e-3),
        check("loss in RL", prl, 0.050 * (current ** 2 + ripple ** 2 / 12), 1e-4),
        check("loss in D1", pd1, diode * current * (1 - on / period), 0.005),
        check("temperature rise of D1", warmer, 60 * pd1, 0.01),
        check("efficiency", eff, pload / (pin + pgate), 1e-5),
    ])


def case_gm_over_id(binary: Path, examples: Path, tmp: Path) -> bool:
    netlist = examples / "gm_over_id.sp"
    out = run(binary, netlist)
    rows = table(out, "DC Sweep Table")
    results = [check("points", len(rows), 101, 0)]
    # gm/ID is the slope of ln(ID); the difference quotient over 20 mV has an error of the order of h^2/6
    worst = max(abs(math.log(c[1] / a[1]) / (c[0] - a[0]) / b[3] - 1) for a, b, c in zip(rows, rows[1:], rows[2:]))
    results.append(check("largest difference between gm/ID and the slope of ln(ID)", worst, 0.0, 2e-3))
    limit = CHARGE / (BOLTZMANN * KELVIN_27C)
    results.append(all(row[3] < limit for row in rows))
    results.append(all(row[3] < 2 / (row[0] - row[4]) for row in rows if row[0] > row[4] + 0.05))
    # A transistor of the width found has gm = 1 mS at gm/ID = 15, but for the narrow-width effect of K3
    width = value_of(out, "width")
    deck = tmp / "sized.sp"
    deck.write_text(netlist.read_text(encoding="utf-8").replace("W=10u", f"W={width}"), encoding="utf-8")
    results.append(check("gm at gm/ID = 15 with that width [S]", 15 * value_of(run(binary, deck), "idrain"), 1e-3, 2e-6))
    return all(results)


CASES = {
    "divider": case_divider,
    "params_subckt": case_params_subckt,
    "rc_step": case_rc_step,
    "rc_discharge": case_rc_discharge,
    "rc_lowpass_ac": case_rc_lowpass_ac,
    "diode_iv": case_diode_iv,
    "rlc_step": case_rlc_step,
    "rc_step_param": case_rc_step_param,
    "square_fourier": case_square_fourier,
    "rc_noise": case_rc_noise,
    "tline_reflection": case_tline_reflection,
    "mos_amplifier": case_mos_amplifier,
    "cmos_inverter": case_cmos_inverter,
    "lowpass_sparam": case_lowpass_sparam,
    "rc_monte_carlo": case_rc_monte_carlo,
    "divider_worst_case": case_divider_worst_case,
    "bandgap_reference": case_bandgap_reference,
    "bjt_distortion": case_bjt_distortion,
    "buck_converter": case_buck_converter,
    "gm_over_id": case_gm_over_id,
}


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--binary", required=True, type=Path)
    parser.add_argument("--examples", required=True, type=Path)
    parser.add_argument("--case", required=True, choices=sorted(CASES))
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        ok = CASES[args.case](args.binary.resolve(), args.examples.resolve(), Path(tmp))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())

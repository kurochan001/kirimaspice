#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Check the numbers printed in both editions of the solver guide."""
import csv
from decimal import Decimal
from fractions import Fraction
import math
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import solver_figures as figures
from kirimaspice_pyapi import KirimaspiceSession

METHODS = ("BE", "TRAP", "GEAR2", "GEAR3", "NDF2", "TR_BDF2")
# Dimensions ensure that missing rows and truncated tables cannot pass silently.
SHAPES = {
    "rc": (4, 4), "newton": (6, 5), "companion": (7, 6), "weights": (6, 6), "order": (8, 7),
    "modes": (7, 3), "single": (3, 4), "multi": (3, 4), "lc": (6, 5),
    "local_error": (2, 4), "lc_adaptive": (3, 5), "lc_matched": (3, 7),
    "cost": (19, 6), "rc_split": (7, 6), "dc": (2, 4), "ac": (3, 4),
}


def read_tables(text):
    tables = {}
    for key, (height, width) in SHAPES.items():
        marker = f"<!-- solver-check: {key} -->"
        if text.count(marker) != 1:
            raise AssertionError(f"Expected one {marker}")
        block = text.split(marker)[1].lstrip().split("\n\n")[0]
        rows = [[c.strip() for c in line.strip("|").split("|")] for line in block.splitlines()]
        if len(rows) != height + 2 or any(len(row) != width for row in rows):
            raise AssertionError(f"{key}: expected {height} rows and {width} columns")
        if key == "order":
            for cell, method in zip(rows[0][1:], METHODS):
                check_method(cell, method)
        tables[key] = rows[2:]
    return tables


def check_method(cell, method):
    name = cell.strip("`").replace("-", "_")
    if method == "AUTO" and name.startswith(("Auto", "自動")):
        return
    if name != method:
        raise AssertionError(f"Expected method {method}, found {cell}")


def check(cell, actual, label):
    """Allow rounding to half the last digit shown. Counts must match exactly."""
    text = cell.replace(",", "").replace("−", "-").replace(" × 10", "e")
    text = text.translate(str.maketrans("⁻⁰¹²³⁴⁵⁶⁷⁸⁹", "-0123456789"))
    number = re.match(r"[+-]?\d+(?:\.\d+)?(?:e[+-]?\d+)?", text)
    if not number or text[number.end():].startswith((".", "e")):
        raise AssertionError(f"{label}: expected a number in {cell!r}")
    printed = Decimal(number.group())
    tolerance = 0.5 * 10 ** printed.as_tuple().exponent
    if isinstance(actual, int):
        tolerance = 0
    elif printed == 0:
        tolerance = 1e-12
    if not math.isfinite(actual) or abs(float(printed) - actual) > tolerance * (1 + 1e-10):
        raise AssertionError(f"{label}: guide has {cell}, computed {actual}")


def quantity(cell, value, unit, label):
    scale = {"": 1, "m": 1e3, "µ": 1e6, "n": 1e9, "f": 1e15}
    suffix = cell.split()[-1]
    if not suffix.endswith(unit) or suffix[:-1] not in scale:
        raise AssertionError(f"{label}: expected a quantity in {unit}, got {cell}")
    check(cell, value * scale[suffix[:-1]], label)


def voltage(cell, value, label):
    quantity(cell, value, "V", label)


def check_coefficients(tables):
    gamma = 2 - math.sqrt(2)
    factors = (1, 2, 3/2, 11/6, 5/3, 2/gamma, (2-gamma)/(1-gamma))
    for row, factor, method, order in zip(tables["companion"], factors, (*METHODS, "TR_BDF2"),
                                          (1, 2, 2, 3, 2, 2, None), strict=True):
        check_method(row[0].split("`")[1], method)
        if order is not None:
            check(row[1], order, f"{method} order")
        quantity(row[3], factor * 1e-6 / 1e-4, "S", f"{method} conductance")

    # Differentiate monomials at the endpoint exactly, using time in units of h.
    for offset, times in ((0, (0, -1, -2, -3)), (3, (0, -1, -3, -5))):
        weights = []
        for row, method in zip(tables["weights"][offset:], ("GEAR2", "GEAR3", "NDF2")):
            check_method(row[0], method)
            weights.append([Fraction(c.replace("−", "-")) for c in row[2:]])
        bdf2, bdf3, ndf2 = weights
        for order, w in ((2, bdf2), (3, bdf3)):
            moments = [sum(a * t**p for a, t in zip(w, times)) for p in range(4)]
            if moments[:order+1] != [0, 1, 0, 0][:order+1] or (order == 2 and w[3]):
                raise AssertionError(f"BDF{order} at {times}: {w}")
        if ndf2 != [(a + b) / 2 for a, b in zip(bdf2, bdf3)]:
            raise AssertionError(f"NDF2 at {times}: {ndf2}")
        if offset == 0:
            for row, w in zip(tables["local_error"], (bdf2, ndf2)):
                residual = sum(a * t**3 for a, t in zip(w, times)) / 6
                if [Fraction(c.strip("$")) for c in row[1:]] != [w[0], residual, -residual / w[0]]:
                    raise AssertionError(f"Local error coefficients: {row}")


def check_order(session, rows):
    for col, method in enumerate(METHODS, 1):
        errors = []
        for row, n in zip(rows, (5, 10, 20, 40, 80, 160, 320)):
            quantity(row[0], 1e-3 / n, "s", "Step")
            deck = figures.RC_EXAMPLE.format(method=method, step=f"{1000/n}u", stop="1m")
            last = session.run_netlist(deck, ["--log-level", "error"]).samples[-1]
            if abs(last["time"] - 1e-3) > 1e-12:
                raise AssertionError(f"{method}: missing 1 ms endpoint")
            errors.append(abs(last["v(out)"] - (1 - math.exp(-1))))
            voltage(row[col], errors[-1], f"{method}, {n} steps")
        check(rows[-1][col], errors[-2] / errors[-1], f"{method} ratio")


def check_modes(session, tables):
    exact = tables["modes"][0]
    voltage(exact[1], math.exp(-200), "Fast mode")
    voltage(exact[2], 1 - math.exp(-0.2), "Slow mode")
    factors = {"BE": figures.factor_be, "TRAP": figures.factor_trap, "TR_BDF2": figures.factor_trbdf2}
    for row, detail, method in zip(tables["modes"][1:], tables["single"] + tables["multi"],
                                   (*factors, *figures.MULTISTEP)):
        check_method(row[0], method)
        check_method(detail[0], method)
        run = session.run_netlist(figures.TWO_TIME_CONSTANTS.format(method=method), ["--log-level", "error"])
        fast = run.series("v(fast)")
        voltage(row[1], fast[2], f"{method} fast at 200 µs")
        voltage(row[2], run.series("v(out)")[2], f"{method} slow at 200 µs")
        if method in factors:
            check(detail[1], fast[3] / fast[2], f"{method} measured ratio")
            check(detail[2].split(" = ")[-1], factors[method](-100), f"{method} factor")
        else:
            check(detail[1], figures.root_radius(method, -100), f"{method} spectral radius")
            voltage(detail[2], fast[4], f"{method} fast at 400 µs")
        voltage(detail[3], fast[10], f"{method} fast at 1 ms")

    for row, method in zip(tables["lc"], ("BE", "TRAP", "GEAR2", "GEAR3", "TR_BDF2", "NDF2")):
        check_method(row[0], method)
        for col, steps in ((1, 100), (3, 200)):
            amplitude, phase = figures.lc_response(method, steps)
            check(row[col], amplitude, f"{method} amplitude at {steps} steps/cycle")
            check(row[col+1], phase, f"{method} phase at {steps} steps/cycle")


def check_examples(session, tables, guide):
    """Compare the RC trace with backward Euler and the illustrative diode with its formula."""
    deck = figures.RC_EXAMPLE.format(method="BE", step="100u", stop="300u")
    samples = session.run_netlist(deck, ["--log-level", "error"]).samples
    if len(samples) != 4:
        raise AssertionError("Expected time zero and three BE steps")
    for k, (sample, row) in enumerate(zip(samples, tables["rc"])):
        voltage = 1 - (10 / 11) ** k
        expected = {"time": k * 1e-4, "v(in)": 1, "v(out)": voltage, "i(v1)": (voltage - 1) / 1000}
        for name, value in expected.items():
            if not math.isclose(sample[name], value, rel_tol=1e-10, abs_tol=1e-13):
                raise AssertionError(f"RC step {k} {name}: {sample[name]} vs {value}")
        if not row[3].endswith(" mA") or (k and not row[0].endswith(" µs")):
            raise AssertionError(f"RC step {k}: expected mA and µs in {row}")
        check(row[0], sample["time"] * 1e6, f"RC step {k} time in µs")
        quantity(row[1], sample["v(out)"], "V", f"RC step {k} v(out)")
        check(row[3], sample["i(v1)"] * 1e3, f"RC step {k} i(v1)")

    u = 0.55
    for k, (index, trial, residual, slope, change) in enumerate(tables["newton"]):
        f, jac = figures.residual(u), figures.residual_slope(u)
        check(index, k, "Newton iteration")
        quantity(trial, u, "V", f"Newton {k} trial")
        quantity(residual, f, "A", f"Newton {k} residual")
        quantity(slope, jac - figures.G_R - figures.G_C, "S", f"Newton {k} diode slope")
        if k < 5:
            quantity(change, abs(f / jac), "V", f"Newton {k} change")
        elif change != "—":
            raise AssertionError("Unexpected update after the final diode iterate")
        u -= f / jac

    vcrit = figures.N_VT * math.log(figures.N_VT / (math.sqrt(2) * figures.I_S))
    label = f"{vcrit:.4f} V"
    if deck not in guide:
        raise AssertionError("RC example differs from the tested netlist")
    for marker in ("V_crit =", "](figures/solver-junction-limit.svg)"):
        if not any(marker in line and label in line for line in guide.splitlines()):
            raise AssertionError(f"Expected {label} near {marker}")
    with tempfile.TemporaryDirectory() as tmp:
        figures.junction_limit(Path(tmp), [])
        svg = ROOT / "docs" / "figures" / "solver-junction-limit.svg"
        generated = (Path(tmp) / svg.name).read_text(encoding="utf-8")
        if generated.count(label) < 2 or generated != svg.read_text(encoding="utf-8"):
            raise AssertionError(f"{svg.name}: regenerate with V_crit = {label}")


def check_adaptive(session, tables):
    def compare(row, values, label):
        for i, (cell, actual) in enumerate(zip(row, values, strict=True), 1):
            check(cell, actual, f"{label}, column {i}")

    def run(netlist, stop):
        points = session.run_netlist(netlist, ["--log-level", "error"]).samples
        if not points or points[0]["time"] != 0 or not math.isclose(points[-1]["time"], stop):
            raise AssertionError(f"Incomplete transient for {netlist}")
        return points

    def lc(estimator, tolerance):
        points = run(f"""Lossless LC step
V1 in 0 10
L1 in out 1m
C1 out 0 1u
.OPTIONS ADAPTIVE_STEP=1 METHOD=TRAP ERROR_EST={estimator} LTE_RELTOL={tolerance}
.TRAN 1u 2m 0 2m UIC
.END
""", 2e-3)
        tau = math.sqrt(1e-3 * 1e-6)
        error = max(abs(p["v(out)"] - 10 * (1 - math.cos(p["time"] / tau))) for p in points)
        return len(points), error

    settings = ((1e-3, 6.4e-5), (1e-4, 2.3e-6), (1e-5, 1.134e-7))
    for (tol, adjusted), row, matched in zip(settings, tables["lc_adaptive"], tables["lc_matched"], strict=True):
        physical = lc("physical", tol)
        compare(row, (tol, *lc("pc", tol), *physical), f"LC at {tol:g}")
        pc = lc("pc", adjusted)
        compare(matched, (tol, *physical, adjusted, *pc, 100 * pc[0] / physical[0]), f"LC matched at {tol:g}")

    def exact(t):
        return -math.expm1(-t / 1e-3)

    for method, row in zip((*METHODS, "AUTO"), tables["rc_split"], strict=True):
        check_method(row[0], method)
        points = run(f"""RC charging from an initial voltage
V1 in 0 1
R1 in out 1k
C1 out 0 1u
.IC V(in)=1 V(out)=0
.OPTIONS ADAPTIVE_STEP=1 METHOD={method}
.TRAN 1u 10m 0 100u UIC
.END
""", 10e-3)
        endpoint = max(abs(p["v(out)"] - exact(p["time"])) for p in points)
        # Split the signed error at the maximum on the common grid, using
        # the same accepted interval for the numerical and exact interpolants.
        j, worst = 0, None
        for us in range(10001):
            t = us * 1e-6
            while j + 2 < len(points) and points[j+1]["time"] < t:
                j += 1
            a, b = points[j], points[j+1]
            w = (t - a["time"]) / (b["time"] - a["time"])
            num = (1 - w) * a["v(out)"] + w * b["v(out)"]
            ref = (1 - w) * exact(a["time"]) + w * exact(b["time"])
            total = 1000 * (num - exact(t))
            if worst is None or abs(total) > abs(worst[-1]):
                worst = (us, 1000 * (num - ref), 1000 * (ref - exact(t)), total)
        compare(row[1:], (*worst, 1000 * endpoint), f"RC {method} error split")


def check_cost(runs, rows):
    output = subprocess.check_output([runs], text=True)
    observed = {}
    for line in output.splitlines():
        if line.startswith("run "):
            _, case, *stats = line.split()
            observed[case] = dict(field.split("=") for field in stats)
    with (ROOT / "docs/benchmarks/data/solver-cost.csv").open(encoding="utf-8") as f:
        recorded = list(csv.DictReader(f))
    if len(observed) != len(rows) or len(recorded) != len(rows):
        raise AssertionError("Expected 19 solver runs and 19 recorded cases")
    for i, (row, data) in enumerate(zip(rows, recorded)):
        method = METHODS[i % 6] if i < 18 else "AUTO"
        check_method(row[0], method)
        case = method.lower() if method != "AUTO" else "adaptive"
        if i < 12:
            step = 1 if i < 6 else 15
            case = f"{'fixed' if method == 'GEAR2' else case}_{step}u"
            if not row[1].endswith(f" {step} µs"):
                raise AssertionError(f"{case}: wrong step {row[1]}")
        elif row[1] not in ("Adaptive", "可変"):
            raise AssertionError(f"{case}: expected adaptive step")
        if data["case"] != case:
            raise AssertionError(f"Expected CSV row for {case}")
        for key in ("accepted", "newton", "rejects", "max_error_mV"):
            if data[key] != observed[case][key]:
                raise AssertionError(f"{case} {key}: CSV {data[key]}, run {observed[case][key]}")
        check(row[2], int(data["accepted"]), f"{case} steps")
        check(row[3], int(data["newton"]), f"{case} iterations")
        voltage(row[4], float(data["max_error_mV"]) / 1000, f"{case} error")
        # Keep measured timings reproducible without setting a speed threshold.
        quantity(row[5], float(data["median_ms"]) / 1000, "s", f"{case} recorded time")


def check_dc_ac(session, binary, tables, guide):
    def solve(deck, analysis):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "example.cir"
            path.write_text(deck.replace(".TRAN 100u 2m UIC", analysis), encoding="utf-8")
            return subprocess.check_output([binary, path], cwd=tmp, text=True, stderr=subprocess.STDOUT)

    diode = "D1 out 0 Ddemo\n.MODEL Ddemo D(IS=1p N=1 CJO=0 TT=0)\n"
    if diode not in guide:
        raise AssertionError("Diode model differs from the tested netlist")
    for i, row in enumerate(tables["dc"]):
        deck = figures.RC_EXAMPLE.format(method="BE", step="100u", stop="2m")
        if i:
            deck = deck.replace(".END", diode + ".END")
        last = session.run_netlist(deck, ["--log-level", "error"]).samples[-1]
        label = f"`{last['v(out)']:.7f} V`"
        if label not in guide:
            raise AssertionError(f"Expected {label} at 2 ms, diode={bool(i)}")
        result = solve(deck, ".OP")
        v = float(re.search(r"V\(out\) = (\S+)", result)[1])
        current = float(re.search(r"I\(V1\) = (\S+)", result)[1])
        iterations = int(re.search(r"DC analysis converged in (\d+) iterations", result)[1])
        voltage(row[1], v, "DC voltage")
        quantity(row[2], current, "A", "DC current")
        check(row[3], iterations, "DC Newton iterations")

    # The last deck is the circuit with the diode used in both examples.
    tf = solve(deck, ".tf v(out) V1")
    sens = solve(deck, ".sens v(out)")
    gain, rin, rout = re.findall(r"^.* = ([-.0-9e+]+)(?: Ohm)?$", tf, re.MULTILINE)
    source = re.search(r"^V1\s+DC\s+1\s+(\S+)", sens, re.MULTILINE)[1]
    slope = float(re.search(r"^R1\s+resistance\s+1000\s+(\S+)", sens, re.MULTILINE)[1])
    if source != gain or guide.count(gain) != 2:
        raise AssertionError(f"Expected TF gain and DC source sensitivity {gain}")
    for value in (rin + " Ω", rout + " Ω", f"{slope:.6g} V/Ω".replace("e-0", "e-").replace("-", "−", 1)):
        if value not in guide:
            raise AssertionError(f"Missing transfer or sensitivity result {value}")

    for row, omega_rc in zip(tables["ac"], (0.1, 1, 10)):
        check(row[0], omega_rc / (2 * math.pi * 1e-3), "AC frequency")
        check(row[1], omega_rc, "AC normalized frequency")
        h = 1 / (1 + 1j * omega_rc)
        real, imag = row[2].split(" − j")
        check(real, h.real, "AC real part")
        check(imag, -h.imag, "AC imaginary magnitude")


def main():
    binary, runs = (Path(arg).resolve() for arg in sys.argv[1:])
    session = KirimaspiceSession(binary)
    for name in ("SOLVER_ALGORITHMS.md", "SOLVER_ALGORITHMS.ja.md"):
        print(f"Checking {name}", flush=True)
        guide = (ROOT / "docs" / name).read_text(encoding="utf-8")
        tables = read_tables(guide)
        check_examples(session, tables, guide)
        check_coefficients(tables)
        check_order(session, tables["order"])
        check_modes(session, tables)
        check_adaptive(session, tables)
        check_cost(runs, tables["cost"])
        check_dc_ac(session, binary, tables, guide)
        print(f"Passed {len(tables)} tables")


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Independent CLI regression probes for kirimaspice, rechecked at 78fa4c7.

Usage: python3 tools/kirimaspice-recheck.py ./build/kirimaspice
For v0.0.4, use --file-only because inspect --stdin was added later.
No extra packages are needed. All decks run in isolated temporary directories.
The previous suite includes four proposed rules for input and output validation.
A failing check can also indicate an unexpected command or parsing error.
Exit 0 means all expectations were met, 1 indicates one or more discrepancies.
Use --keep DIR to save decks, logs and generated files in a new directory.
"""

import argparse
import csv
import io
import math
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile


def measure(log, name):
    match = re.search(r"^\s*" + re.escape(name) + r"\s*=\s*([-+0-9.eE]+)", log, re.M | re.I)
    if not match:
        raise ValueError(f"Missing measurement {name!r}")
    return float(match[1])


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("binary", type=Path)
    ap.add_argument("--keep", type=Path, help="new directory to retain all files")
    ap.add_argument("--file-only", action="store_true",
                    help="test inspect with files only, for releases without --stdin")
    args = ap.parse_args()
    binary = args.binary.resolve(strict=True)
    if args.keep:
        args.keep.mkdir(parents=True, exist_ok=False)
    errors = []
    total = 0
    with tempfile.TemporaryDirectory(prefix="kirimaspice-review-") as tmp:
        root = args.keep.resolve() if args.keep else Path(tmp)

        def run(name, deck, allow_error=False, threads=1):
            d = root / name
            d.mkdir()
            (d / "demo.cir").write_text(deck.strip() + "\n", encoding="utf-8")
            proc = subprocess.run([str(binary), "demo.cir"], cwd=d, text=True,
                                  capture_output=True, timeout=20,
                                  env={**os.environ, "OMP_NUM_THREADS": str(threads)})
            (d / "stdout.txt").write_text(proc.stdout, encoding="utf-8")
            (d / "stderr.txt").write_text(proc.stderr, encoding="utf-8")
            (d / "exit-code.txt").write_text(f"{proc.returncode}\n", encoding="utf-8")
            if not allow_error and proc.returncode:
                raise ValueError(f"exit {proc.returncode}: {proc.stderr.strip()[-250:]}")
            return proc

        def check(name, rule):
            nonlocal total
            total += 1
            try:
                ok, message = rule()
            except (OSError, ValueError, IndexError, KeyError, subprocess.TimeoutExpired) as exc:
                ok, message = False, str(exc)
            if not ok:
                errors.append(name)
            print(f"{'PASS' if ok else 'FAIL'} {name}: {message}")

        def readcsv(name):
            rows = (root / name / "demo_mc.csv").read_text(encoding="utf-8")
            return list(csv.reader(io.StringIO("\n".join(s for s in rows.splitlines()
                                                       if not s.startswith("#")))))

        def probe():
            deck = """Current probe and CSHUNT
V1 in 0 PWL(0 0 1n 1)
R1 in out 1k
X1 out 0 load
.subckt load p n
R2 p n 1k
.ends
.options cshunt=1n
.tran 1n 1u
.meas tran sample FIND v(out) AT=500n
.end"""
            a = measure(run("probe-off", deck).stdout, "sample")
            b = measure(run("probe-on", deck.replace(".options", ".probe i(X1:p)\n.options")).stdout, "sample")
            return abs(a-b) < 1e-6 and abs(a-0.316) < 0.001, f"V(out) without/with probe = {a}, {b} V"

        def pulse(adaptive):
            deck = f"""Short pulse, finite edges
V1 x 0 PULSE(0 1 1.5u 1p 1p 2p 9u)
R1 x 0 1k
.options adaptive_step={adaptive}
.tran 1u 3u
.print tran v(x)
.meas tran peak max v(x)
.end"""
            peak = measure(run(f"pulse-{adaptive}", deck).stdout, "peak")
            return abs(peak-1) < 1e-6, f"peak = {peak} V, expected 1 V"

        def endpoint():
            p = run("endpoint", """Measurement on a stored sample
V1 x 0 0
R1 x 0 1k
.dc V1 0 1 1
.print dc v(x) par('exp(40*(1-v(x)))')
.meas dc sample find par('exp(40*(1-v(x)))') at=1
.end""")
            v = measure(p.stdout, "sample")
            return abs(v-1) < 1e-12, f"FIND = {v}, expected exp(0) = 1"

        def mc_same_name():
            deck = """MC, one name in two analyses
V1 a 0 1
R1 a 0 {unif(1k,0.01)}
.dc V1 0 2 1
.tran 1u 2u
.meas dc high max v(a)
.meas tran high max v(a)
.mc 2 dc tran seed=1
.end"""
            run("unique", deck.replace("tran high", "tran trans_high"))
            run("same", deck)
            head, *rows = readcsv("same")
            _, *control = readcsv("unique")
            wanted = [[1., 2.], [1., 2.]]
            def data(table):
                return [sorted(map(float, row[1:])) for row in table]
            return (len(set(head)) == 3 and data(rows) == wanted == data(control),
                    f"columns {head}, run 1 {rows[0]}, distinct names {control[0]}")

        def mc_close():
            run("outer", """Two distinct voltages on an outer sweep
V1 a 0 1
V2 b 0 1
R1 a b {unif(1k,0.01)}
.dc V1 0 2 1 V2 list 1.000001 1.000002
.meas dc high max v(b)
.mc 2 dc seed=1
.end""")
            head, *rows = readcsv("outer")
            ok = (len(set(head)) == 3 and len(rows) == 2 and
                  all(len(r) == 3 and all(math.isclose(a,b,abs_tol=1e-10,rel_tol=0)
                      for a,b in zip(sorted(map(float,r[1:])),[1.000001,1.000002])) for r in rows))
            return ok, f"columns {head}, run 1 {rows[0]}, expected two voltage columns"

        def duplicate(kind):
            directive = {
                "wcase": ".wcase dc v(a) MAX VAR=r:50%,r:1%",
                "opt": ".optimize BOBYQA OBJECTIVE=v(a) MAX PARAM=r:1000:900:1100 PARAM=r:2000:1900:2100"
            }[kind]
            p = run(kind, """Two definitions for the same parameter
.param r=1000
I1 0 a 1m
R1 a 0 {r}
""" + directive + "\n.end", allow_error=True)
            return p.returncode == 2, f"exit {p.returncode}, expected input error (2) for conflicting declarations"

        def noise():
            run("noise", """Destroying one plot must preserve the other
I1 0 a ac 1
R1 a 0 1k
.control
noise v(a) I1 lin 3 1k 3k
set filetype=ascii
setplot noise1
write before.raw
destroy noise2
write after.raw
.endc
.end""")
            def fields(tag):
                data = (root / "noise" / (tag + ".raw")).read_text(encoding="utf-8").lower()
                return sorted(set(re.findall(r"[oi]noise_(?:spectrum|total)", data)))
            a, b = fields("before"), fields("after")
            return a == b == ["inoise_spectrum", "onoise_spectrum"], f"noise1 {a} -> {b}"

        def plot():
            p = run("plot", """Measuring DC data after a transient
V1 a 0 1
R1 a 0 1k
.control
dc V1 0 2 1
let p=3*v(a)
let q=2*v(a)
print p
tran 1u 2u
meas dc answer max q
setplot dc1
meas dc check max q
.endc
.end""")
            a, b = measure(p.stdout,"answer"), measure(p.stdout,"check")
            return a == b == 4, f"max(2*V(a)) = {a}, with setplot dc1 = {b}, expected 4"

        def diode():
            p = run("diode", """Leakage on a descending sweep
V1 x 0 0
D1 x 0 dm
.model dm D(IS=1e-14)
.options gmin=0 abstol=1e-22 reltol=1e-9
.dc V1 1 -1 -2
.print dc v(x) i(V1)
.meas dc ir find i(V1) at=-1
.end""")
            row = next((s.split() for s in p.stdout.splitlines()
                        if s.split()[:2] == ["-1", "-1"]), None)
            if not row:
                raise ValueError("Missing -1 V row in DC table")
            raw, value = float(row[2]), measure(p.stdout, "ir")
            return (math.isclose(raw, 1e-14, rel_tol=0.01) and
                    math.isclose(value, raw, rel_tol=1e-5),
                    f"PRINT = {raw} A, FIND = {value} A at -1 V")

        def wc_order():
            deck = """A measurement name shared by two analyses
V1 in 0 1
R1 in out 1k
R2 out 0 1k
.dc V1 0 2 1
.tran 1u 2u
.meas {} myv max v(out)
.meas {} myv max v(out)
.wcase tran myv MAX VAR=R1.resistance:10%
.end"""
            results = []
            for first, second in (("dc", "tran"), ("tran", "dc")):
                p = run("order-" + first, deck.format(first, second), allow_error=True)
                if p.returncode == 2:
                    results.append("input error")
                elif p.returncode:
                    raise ValueError(f"Unexpected exit {p.returncode}")
                else:
                    results.append(tuple(float(s.split()[1]) for s in p.stdout.splitlines()
                                         if s.split()[:1] in (["Nominal"], ["Worst"])))
            ok = results[0] == results[1] and (results[0] == "input error" or
                (len(results[0]) == 2 and math.isclose(results[0][0], 0.5) and
                 math.isclose(results[0][1], 1/1.9, rel_tol=1e-5)))
            return ok, f"(nominal, worst) with DC first and TRAN first = {results}"

        def alias():
            p = run("altermod", """Threshold aliases on a level 3 model
VD d 0 5
VG g 0 2
M1 d g 0 0 nm w=1u l=1u
.model nm nmos(level=3 vto=1 kp=2m)
.control
op
altermod nm vth=0.5
op
altermod nm vto=0.5
op
.endc
.end""", allow_error=True)
            if p.returncode == 2:
                return True, "VTH rejected explicitly"
            ids = [-1000*float(v) for v in re.findall(r"^I\(VD\) = (\S+)", p.stdout, re.M | re.I)]
            ok = (p.returncode == 0 and len(ids) == 3 and math.isclose(ids[0], 1) and
                  math.isclose(ids[2], 2.25) and (math.isclose(ids[1], ids[2]) or
                  (math.isclose(ids[1], ids[0]) and "warn" in p.stderr.lower())))
            return ok, f"drain currents in mA (initial, VTH, VTO) = {ids}"

        def redirect():
            p = run("redirect", """Unit suffix in comparison
V1 a 0 1
R1 a 0 1k
.control
dc V1 0 2 1
print v(a)>500mV
print (v(a)>500mV)
.endc
.end""")
            file = root / "redirect" / "500mV"
            data = [s.split() for s in p.stdout.splitlines() if s.split()[:1] in (["0"], ["1"], ["2"])]
            return (not file.exists() and data == [["0","0","0"],["1","1","1"],["2","1","1"]],
                    f"created file 500mV = {file.exists()}, rows = {data}")

        def destroy():
            p = run("destroy", """A deleted variable and a node share a name
V1 a 0 1
R1 a 0 1k
.control
op
let a = 7
destroy op1
op
print a v(a)
.endc
.end""")
            last = p.stdout.split("=== Operating Point Values ===")[-1]
            # A bare node is printed as v(a) once the shadowing scalar is gone.
            values = [float(value) for value in re.findall(
                r"^(?:a|v\(a\))\s*=\s*([-+0-9.eE]+)", last, re.M | re.I)]
            return (len(values) == 2 and values == [1.0, 1.0],
                    f"after destroy op1, printed values (expected both 1) = {values}")

        def temperature():
            run("temp", """Temperature sweep and redirected text
V1 a 0 1
R1 a 0 1k
.temp 27 127
.control
echo HEADER > data.txt
op
echo ROW >> data.txt
.endc
.end""")
            files = {f.name: f.read_text(encoding="utf-8").split() for f in sorted((root/"temp").glob("data*.txt"))}
            return (files == {f"data_{t}C.txt":["HEADER","ROW"] for t in (27,127)},
                    f"output by temperature = {files}")

        def ground():
            p = run("ground", """Ground in PRINT and MEAS
V1 x 0 1
R1 x 0 1k
.tran 1u 3u
.print tran v(x) v(0)
.meas tran gnd find v(0) at=2u
.meas tran reference find par('v(0)') at=2u
.end""")
            ref = measure(p.stdout, "reference")
            if "gnd failed" in p.stdout:
                return False, f"v(0) failed, par('v(0)') = {ref}"
            value = measure(p.stdout, "gnd")
            return value == ref == 0, f"v(0) = {value}, expression = {ref}"

        def conductance():
            p = run("device", """Operating value in a function
V1 x 0 0
D1 x 0 dm
.model dm D(IS=1e-14)
.dc V1 0 0.4 0.2
.print dc @d1[gd] par('abs(@d1[gd])') par('abs(v(@d1[gd]))')
.meas dc p1 max par('abs(@d1[gd])')
.meas dc p2 max par('abs(v(@d1[gd]))')
.end""")
            ref = measure(p.stdout, "p2")
            if "p1 failed" in p.stdout:
                return False, f"abs(@d1[gd]) failed, abs(v(@d1[gd])) = {ref}"
            value = measure(p.stdout, "p1")
            return value == ref > 0, f"bare = {value}, wrapped = {ref}"

        def negative_stop():
            p = run("negative-stop", """Invalid negative stop time
V1 x 0 1
R1 x 0 1k
.tran 1n -1n -2n
.print tran v(x)
.end""", allow_error=True)
            return p.returncode == 2, f"exit {p.returncode}, expected input error (2)"

        def seed():
            deck = """Seed reproducibility
I1 0 a 1m
R1 a 0 {unif(1k,0.01)}
.op
.mc 4 dc seed=134
.end"""
            run("seed-1", deck)
            run("seed-4", deck, threads=4)
            data = readcsv("seed-1")
            return (data == readcsv("seed-4") and len(data) == 5 and
                    len(set(s[1] for s in data[1:])) > 1,
                    f"OMP_NUM_THREADS=1 vs 4, same CSV data = {data == readcsv('seed-4')}")

        def divider():
            p = run("divider", """Two independent resistor tolerances
V1 in 0 1
R1 in out 1k
R2 out 0 1k
.wcase DC v(out) MAX VAR=R1.resistance:10%,R2.resistance:10%
.end""")
            results = {s.split()[0]:float(s.split()[1]) for s in p.stdout.splitlines()
                       if s.split()[:1] in (["Best"],["Nominal"],["Worst"])}
            return ("Cases: 9, failed: 0" in p.stdout and
                    results == {"Best":0.45, "Nominal":0.5, "Worst":0.55}, f"9 points, values = {results}")

        def optimize():
            p = run("opt-bounds", """One bounded parameter
.param r=1000
I1 0 a 1m
R1 a 0 {r}
.optimize BOBYQA OBJECTIVE=v(a) MAX PARAM=r:1000:900:1100
.end""")
            data = {s.split()[0]:float(s.split()[1]) for s in p.stdout.splitlines()
                    if s.split()[:1] in (["r"], ["v(a)"])}
            return (math.isclose(data["r"], 1100, abs_tol=1e-2) and
                    math.isclose(data["v(a)"], 1.1, abs_tol=1e-5),
                    f"bounded maximum = {data}")

        def thermal():
            p = run("thermal", """Self-heating in a diode and a VDMOS
.temp 27
I1 0 d 10m
D1 d 0 dt dm thermal
.model dm D(IS=1e-14 RTH0=100)
VG g 0 5
VD m 0 1
M1 m g 0 tj tc power thermal
.model power VDMOS(VTO=3 KP=0.5 RTHJC=1 RTHCA=2)
.op
.end""")
            rise, junction, case = (measure(p.stdout, "V(" + n + ")") for n in ("dt","tj","tc"))
            power = -measure(p.stdout, "I(VD)") * measure(p.stdout, "V(m)")
            diode = measure(p.stdout, "V(d)") * 0.01
            ok = (power > 0 and diode > 0 and
                  math.isclose(rise, 100*diode, abs_tol=1e-4) and
                  math.isclose(junction-27, 3*power, abs_tol=1e-4) and
                  math.isclose(case-27, 2*power, abs_tol=1e-4))
            return ok, f"diode rise {rise} K, VDMOS junction {junction} C, case {case} C"

        print("Controls for the comparison table")
        check("Seeded Monte Carlo", seed)
        check("Independent tolerances", divider)
        check("Bounded optimization", optimize)
        check("Self-heating", thermal)
        print("Regression probes")
        check("CSHUNT and subcircuit probe", probe)
        check("Pulse with fixed step", lambda: pulse(0))
        check("Pulse with adaptive steps", lambda: pulse(1))
        check("Exact-sample measurement", endpoint)
        check("Diode reverse current", diode)
        check("DC waveform identity", plot)
        check("MC across analyses", mc_same_name)
        check("MC nested DC", mc_close)
        check("WCASE and measurement order", wc_order)
        check("MOS threshold update", alias)
        check("Comparison vs redirection", redirect)
        check("Noise plot identity", noise)
        check("Destroyed scalar", destroy)
        check("Ground measurement", ground)
        check("Device value in expression", conductance)
        print("Proposed validation and output rules")
        check("Conflicting WCASE inputs", lambda: duplicate("wcase"))
        check("Conflicting OPTIMIZE inputs", lambda: duplicate("opt"))
        check("Negative stop time", negative_stop)
        check("Per-temperature output", temperature)

        def temperature_option():
            deck = """Diode voltage
V1 in 0 1
R1 in d 1k
D1 d 0 dm
.model dm D(IS=1e-14)
"""
            volts = []
            for name, cmds in (("temp27", ".temp 27\n.op"), ("temp77", ".temp 77\n.op"),
                               ("control77", ".control\nset temp=77\nop\n.endc")):
                volts.append(measure(run(name, deck + cmds + "\n.end").stdout, "V(d)"))
            return (volts[0] > volts[1] and math.isclose(volts[1], volts[2], abs_tol=1e-6),
                    f".temp 27, .temp 77, set temp=77: {volts} V")

        def constant():
            p = run("constant", """Node named e
V1 e 0 5
R e 0 1k
.control
op
let result=e*2
echo RESULT $&result
if e gt 4
echo NODE_PASS
end
.endc
.end""")
            return bool(re.search(r"^RESULT 10(?:\.0+)?$", p.stdout, re.M) and "NODE_PASS" in p.stdout), (
                f"node e=5, computed and branched: {p.stdout.splitlines()[-2:]}")

        def append():
            run("append", """Appending two selected plots
V1 a 0 dc 2 ac 1
R1 a 0 1k
.control
tran 1u 2u
ac lin 2 1k 2k
set appendwrite
wrdata together.txt v(a)
setplot tran1
wrdata together.txt v(a)
.endc
.end""")
            rows = [tuple(map(float, line.split())) for line in
                    (root / "append" / "together.txt").read_text().splitlines() if line.strip()]
            return (sorted(rows) == [(0,2), (1e-6,2), (2e-6,2), (1000,1,0), (2000,1,0)],
                    f"{len(rows)} output rows, expected 3 transient and 2 AC")

        def inspect(name, body, allow_error=False):
            normal = run(name, f"Inspect {name}\n{body}\n.end")
            folder = root / name
            src = (folder / "demo.cir").read_bytes()
            outputs = []
            modes = [("file", [])]
            if not args.file_only:
                modes.append(("stdin", ["--stdin"]))
            for mode, options in modes:
                # Prove stdin works even when the path has no file on disk.
                source = folder / "demo.cir"
                if options:
                    source.rename(folder / "held.cir")
                try:
                    p = subprocess.run([str(binary), "inspect", "--format=json", *options, "demo.cir"],
                                       cwd=folder, input=src if options else None, timeout=20,
                                       capture_output=True, env={**os.environ, "OMP_NUM_THREADS":"1"})
                finally:
                    if options:
                        (folder / "held.cir").rename(source)
                (folder / (mode + ".json")).write_bytes(p.stdout)
                (folder / (mode + ".log")).write_bytes(p.stderr)
                (folder / (mode + ".exit")).write_text(f"{p.returncode}\n")
                data = json.loads(p.stdout)
                outputs.append((p.returncode, data))
            if len(outputs) > 1 and outputs[0] != outputs[1]:
                raise ValueError("file and --stdin do not produce the same result")
            rc, data = outputs[0]
            if not allow_error and (rc or "error" in data):
                raise ValueError(f"inspect failed: exit {rc}, {data.get('error')}")
            return data, normal.stdout, rc

        def check_position(model=False, bracket=True):
            if model:
                body = ".model dm[0] D(IS=1e-14)\nV1 an 0 0.2\nD1 an 0 dm[0] 2\n.op"
                d, _, _ = inspect("model-name", body)
                e = d["circuits"][0]["elements"][1]
                where = e["model"]["location"]
                expected = (9, "2", 15, 16)
            else:
                node = "OUT[7]" if bracket else "OUT"
                body = f"V1 src 0 1\nR1 src {node} 1k\nR2 {node} 0 1k\n.op"
                d, _, _ = inspect("bus" if bracket else "plain", body)
                e = d["circuits"][0]["elements"][1]
                where = e["terminals"][1]["location"]
                expected = (8, "1k", 9+len(node), 11+len(node))
            v = e["value"]
            actual = ((where or {}).get("column"), v["text"], v["location"]["column"], v["end"]["column"])
            return actual == expected, f"(name column, value, start, end) = {actual}, expected {expected}"

        def dc_tabs():
            data = []
            for name, sep in (("space", " "), ("tab", "\t")):
                d, log, _ = inspect(name, f"V1 x 0 1\nR1 x 0 1k\n.control\ndc{sep}V1 0 2 1\nprint v(x)\n.endc")
                if [a["kind"] for a in d["analyses"]] != ["dc"] or "Points solved: 3" not in log:
                    raise ValueError(f"{name}: missing DC sweep")
                data.append(d["supplies"])
            return data == [[], []], f"supplies for DC with space vs tab: {data}"

        def step():
            results = []
            for param in ("resval", "V1"):
                d, log, _ = inspect("step-" + param, f"V1 x 0 5\nR1 x 0 {{{param}}}\n.step param {param} list 1k 2k\n.op")
                if log.count("V(x) = 5 V") != 2:
                    raise ValueError("Expected x=5 V at both step values")
                results.append(d["supplies"])
            expected = [{"net": "x", "source": "V1", "volts": 5}]
            return results == [expected, expected], f"supplies for parameter resval vs V1: {results}"

        def unknown():
            d, _, rc = inspect("unknown", "V1 src 0 1\n.models\nR1 src 0 1k\n.op", allow_error=True)
            msg = d.get("error", {}).get("message", "")
            return (rc == 0 and "error" not in d and len(d["files"]) == 1,
                    f"inspect exit {rc}, {len(d['files'])} file entries, diagnostic {msg or 'none'}")

        print(f"Previous suite: {len(errors)} discrepancies in {total} checks")
        print("Additional checks for v0.0.4 and main after 0b2ae43")
        check("Temperature in .control", temperature_option)
        check("Node vs constant", constant)
        check("appendwrite and setplot", append)
        check("Plain terminal positions", lambda: check_position(bracket=False))
        check("Bracketed terminal positions", check_position)
        check("Bracketed model positions", lambda: check_position(model=True))
        check("DC sweep with a tab", dc_tabs)
        check("Parameter with a source name", step)
        check("Unknown directive handling", unknown)

        def diagnostic(case, body, expected):
            # Line 3 of the original file must remain line 3 after inclusion.
            folder = root / case
            parts = folder / "parts"
            parts.mkdir(parents=True)
            (parts / "deps.inc").write_text("* nominal\nV1 a 0 1\nR1 a 0 1k\n")
            (parts / "bad.inc").write_text("* context\n* invalid resistor follows\nR9 x 0\n")
            (folder / "demo.cir").write_text("Check diagnostics\n.include parts/deps.inc\n" +
                                              body + "\n.op\n.end\n")
            def call(tag, args):
                p = subprocess.run([str(binary), *args, "demo.cir"], cwd=folder, text=True,
                                   capture_output=True, timeout=20, env={**os.environ, "OMP_NUM_THREADS":"1"})
                (folder / (tag + ".stdout")).write_text(p.stdout)
                (folder / (tag + ".stderr")).write_text(p.stderr)
                (folder / (tag + ".exit")).write_text(str(p.returncode) + "\n")
                return p
            cli = call("cli", ["--log-level", "warning"])
            ins = call("inspect", ["inspect", "--format=json"])
            obj = json.loads(ins.stdout)
            loc = obj["error"].get("location", {})
            name = (obj["files"][loc["file"]]["path"] if "file" in loc else "")
            correct = (cli.returncode != 0 and ins.returncode == 2 and
                       (f"line 3 of {expected}:" if expected != "demo.cir" else "line 3:") in cli.stderr and
                       name.endswith(expected) and loc.get("line") == 3)
            return correct, (f"CLI: {cli.stderr.strip()!r}, "
                             f"inspect: {Path(name).name} line {loc.get('line')}, expected {expected} line 3")

        print("Diagnostic locations after file inclusion")
        check("Included resistor", lambda: diagnostic("bad-inc", ".include parts/bad.inc", "parts/bad.inc"))
        check("Resistor after include", lambda: diagnostic("bad-main", "R9 x 0", "demo.cir"))
        check("Missing current sensor", lambda: diagnostic("bad-ref", "F2 x 0 VnotThere 2\nR2 x 0 1k", "demo.cir"))
    print(f"{len(errors)} discrepancies in {total} checks")
    return int(bool(errors))


if __name__ == "__main__":
    raise SystemExit(main())

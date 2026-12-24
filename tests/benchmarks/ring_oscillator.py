#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Print a ring oscillator of BSIM3 or BSIM4 transistors, a transient
benchmark for kirimaspice and ngspice. The values of the model cards are
round numbers of a 0.18 um size, not those of a process."""

import argparse

GEOMETRY = "ad=1p as=1p pd=5u ps=5u nrd=0.3 nrs=0.3"
MODELS = {
    3: (".model nch nmos level=8 tox=4e-9 vth0=0.42 k1=0.5 k2=0.01 nch=2.3e17 u0=350 vsat=1.1e5 rdsw=180 "
        "lint=1e-8 wint=5e-9 cgso=2e-10 cgdo=2e-10 cj=1e-3 cjsw=3e-10 mj=0.4 pclm=1.1 rsh=6",
        ".model pch pmos level=8 tox=4e-9 vth0=-0.42 k1=0.55 k2=0.02 nch=3e17 u0=90 vsat=9e4 rdsw=500 "
        "lint=1e-8 wint=5e-9 cgso=2e-10 cgdo=2e-10 cj=1.1e-3 cjsw=3e-10 mj=0.45 rsh=8"),
    4: (".model nch nmos level=14 toxe=4e-9 vth0=0.42 k1=0.5 k2=0.01 ndep=2.3e17 u0=0.035 vsat=1.1e5 rdsw=180 "
        "lint=1e-8 wint=5e-9 cgso=2e-10 cgdo=2e-10 cjs=1e-3 cjsws=3e-10 mjs=0.4 pclm=1.1 rsh=6",
        ".model pch pmos level=14 toxe=4e-9 vth0=-0.42 k1=0.55 k2=0.02 ndep=3e17 u0=0.009 vsat=9e4 rdsw=500 "
        "lint=1e-8 wint=5e-9 cgso=2e-10 cgdo=2e-10 cjs=1.1e-3 cjsws=3e-10 mjs=0.45 rsh=8"),
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bsim", type=int, choices=sorted(MODELS), default=4, help="the transistor model (default 4)")
    parser.add_argument("--stages", type=int, default=21, help="inverters in the ring, an odd number (default 21)")
    parser.add_argument("--stop", default="20n", help="end of the transient (default 20n)")
    args = parser.parse_args()
    if args.stages < 3 or args.stages % 2 == 0:
        parser.error("--stages must be an odd number of 3 or more")

    print(f"Ring oscillator of {args.stages} BSIM{args.bsim} inverters")
    print("Vdd vdd 0 1.8")
    for i in range(args.stages):
        a, b = f"n{i}", f"n{(i + 1) % args.stages}"
        print(f"Mp{i} {b} {a} vdd vdd pch w=4u l=0.18u {GEOMETRY}")
        print(f"Mn{i} {b} {a} 0 0 nch w=2u l=0.18u {GEOMETRY}")
        print(f"C{i} {b} 0 5f")
    print("\n".join(MODELS[args.bsim]))
    print(".ic v(n0)=0 v(n1)=1.8")
    print(".save v(n0)")
    print(f".tran 1p {args.stop} uic")
    print(".end")


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Print chains of BSIM3 or BSIM4 inverters of which only the first switches,
a transient benchmark for kirimaspice and ngspice: most gates of a logic
circuit are at rest."""

import argparse

from ring_oscillator import GEOMETRY, MODELS


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bsim", type=int, choices=sorted(MODELS), default=4, help="the transistor model (default 4)")
    parser.add_argument("--chains", type=int, default=8, help="chains of five inverters (default 8)")
    parser.add_argument("--stop", default="5n", help="end of the transient (default 5n)")
    parser.add_argument("--method", default="trap", help="the integration method (default trap)")
    args = parser.parse_args()
    if args.chains < 1:
        parser.error("--chains must be 1 or more")

    print(f"{args.chains} chains of BSIM{args.bsim} inverters, one of which switches")
    print("Vdd vdd 0 1.8")
    print("Vin a0_0 0 pulse(0 1.8 1n 100p 100p 1.9n 4n)")
    for chain in range(args.chains):
        if chain > 0:
            print(f"Vin{chain} a{chain}_0 0 0")
        for i in range(5):
            a, b = f"a{chain}_{i}", f"a{chain}_{i + 1}"
            print(f"Mp{chain}_{i} {b} {a} vdd vdd pch w=4u l=0.18u {GEOMETRY}")
            print(f"Mn{chain}_{i} {b} {a} 0 0 nch w=2u l=0.18u {GEOMETRY}")
            print(f"C{chain}_{i} {b} 0 5f")
    print("\n".join(MODELS[args.bsim]))
    print(f".options method={args.method}")
    print(".save v(a0_5)")
    print(f".tran 1p {args.stop} 0 1p")
    print(".end")


if __name__ == "__main__":
    main()

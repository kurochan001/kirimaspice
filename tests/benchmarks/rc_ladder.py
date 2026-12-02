#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Print a 200-section transient benchmark netlist for kirimaspice and ngspice."""

import argparse


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--all-nodes", action="store_true",
                        help="save every node voltage and voltage-source branch current")
    args = parser.parse_args()

    print("200-section RC ladder, 100 ohm and 10 pF, capacitors initially at zero")
    print("Vstep n0 0 1")
    for i in range(1, 201):
        print(f"R{i} n{i-1} n{i} 100")
        print(f"C{i} n{i} 0 10p")
    if not args.all_nodes:
        print(".save v(n200)")
    print(".tran 1n 10u 0 1n uic")
    print(".end")


if __name__ == "__main__":
    main()

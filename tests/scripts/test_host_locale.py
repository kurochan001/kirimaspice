#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
"""Runs a test program in locales with a decimal comma, which a host may set.

  test_host_locale.py <program> [<locale>...]

The program takes the name of the locale, and exits with 77 if there is none.
Takes the locales of the system, or compiles them into a temporary directory
with localedef. Exits with 77, a skip for CTest, if neither gives one. The
locales are de_DE and tr_TR, where the command line names no others.
"""

import os
import shutil
import subprocess
import sys
import tempfile

MISSING = 77


def run_in(name, driver, folder):
    """The exit code of the driver in the locale de_DE or tr_TR."""
    full = name + ".UTF-8"
    status = subprocess.run([driver, full]).returncode
    if status == MISSING and shutil.which("localedef"):
        # localedef may report warnings in its exit code; the driver tells whether the locale works.
        subprocess.run(["localedef", "-i", name, "-f", "UTF-8", os.path.join(folder, full)],
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        status = subprocess.run([driver, full], env={**os.environ, "LOCPATH": folder}).returncode
    return status


def main():
    with tempfile.TemporaryDirectory() as folder:
        found = {name: run_in(name, sys.argv[1], folder) for name in sys.argv[2:] or ("de_DE", "tr_TR")}
    print(found)
    return next((code for code in found.values() if code not in (0, MISSING)),
                MISSING if set(found.values()) == {MISSING} else 0)


if __name__ == "__main__":
    sys.exit(main())

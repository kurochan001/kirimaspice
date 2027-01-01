#!/usr/bin/env python3
# Copyright (c) 2027 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
"""The library takes letters, digits and blanks from kirimaspice/util/ascii.hpp.

  test_ascii_characters.py <root of the source tree>

The functions of <cctype>, and a std::regex as it is, follow the locale that a
host program sets, in which i may not be the small letter of I. Names the lines
of src/ and include/ that use one.
"""

import pathlib
import re
import sys

CLASSES = "alnum|alpha|blank|cntrl|digit|graph|lower|print|punct|space|upper|xdigit"
USES = re.compile(rf"(?<![\w:])(?:std)?(?:::)?(?:to(?:upper|lower)|is(?:{CLASSES}))\b(?!_)"
                  r"|<(?:cctype|ctype\.h)>|\bregex(?:_constants)?::icase\b|\bstd::regex\s+\w+\s*[({]\s*(?:R?[\"]|$)")
COMMENT = re.compile(r"//.*")


def main():
    root = pathlib.Path(sys.argv[1])
    found = [f"{path.relative_to(root)}:{number}: {line.strip()}"
             for folder in ("src", "include") for path in sorted((root / folder).rglob("*"))
             if path.suffix in (".cpp", ".hpp", ".h")
             for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1)
             if USES.search(COMMENT.sub("", line))]
    if found:
        print("use kirimaspice/util/ascii.hpp or ascii_regex.hpp instead:", *found, sep="\n")
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())

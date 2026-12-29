#!/usr/bin/env python3
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# coverage_gate.py - fail unless every named source file has 100% line and
# 100% branch coverage in an llvm-cov export.  Reads the JSON on stdin.
#   llvm-cov export BIN -instr-profile=P --summary-only | coverage_gate.py FILE...
import glob
import json
import os
import sys

data = json.load(sys.stdin)
seen = {}
for f in data["data"][0]["files"]:
    path = os.path.realpath(f["filename"])
    seen[path] = seen[os.path.basename(path)] = f["summary"]

# LLVM omits data-only translation units. Require a nonempty set of
# mapped C files for each directory, in addition to mandatory files.
want = set()
for arg in sys.argv[1:]:
    if os.path.isdir(arg):
        directory = os.path.realpath(arg)
        mapped = seen.keys() & glob.glob(os.path.join(directory, "*.c"))
        want.update(mapped or {directory})
    else:
        want.add(os.path.basename(arg))
bad = 0
for name in sorted(want):
    s = seen.get(name)
    if s is None:
        print("%s: not in the coverage data" % name)
        bad += 1
        continue
    lines, br = s["lines"], s["branches"]
    # a file with no branch (or no line) has nothing of that kind to cover
    ok = (lines["count"] == 0 or lines["percent"] == 100) and \
        (br["count"] == 0 or br["percent"] == 100)
    print("%-14s lines %d/%d  branches %d/%d  %s" % (
        name, lines["covered"], lines["count"], br["covered"], br["count"],
        "ok" if ok else "BELOW 100%"))
    bad += not ok
sys.exit(1 if bad else 0)

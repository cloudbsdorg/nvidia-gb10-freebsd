#!/usr/bin/env python3
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# coverage_gate.py - fail unless every named source file has 100% line and
# 100% branch coverage in an llvm-cov export.  Reads the JSON on stdin.
#   llvm-cov export BIN -instr-profile=P | coverage_gate.py FILE...
# A file below 100% is followed by the places that were not reached (the
# regions and branches of the export's functions, with file, line and column),
# so that a miss that comes and goes can be named from the log alone.  An
# export made with --summary-only has no functions: the list is then empty.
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


def missing(data, name):
    # (line, column, what) of the regions never run and the branch sides
    # never taken in the functions of the file, once each
    out = set()
    for fn in data["data"][0].get("functions", []):
        names = fn.get("filenames", [])
        for r in fn.get("regions", []):
            ls, cs, _le, _ce, count, fid, xid, kind = r[:8]
            if count == 0 and kind == REGION_CODE and fid == xid and \
                    os.path.basename(names[fid]) == name:
                out.add((ls, cs, "region never run"))
        for b in fn.get("branches", []):
            ls, cs, _le, _ce, taken, not_taken, fid, xid = b[:8]
            if fid != xid or os.path.basename(names[fid]) != name:
                continue
            if taken == 0:
                out.add((ls, cs, "branch: true side never taken"))
            if not_taken == 0:
                out.add((ls, cs, "branch: false side never taken"))
    return sorted(out)


REGION_CODE = 0	# llvm-cov's kind of a plain code region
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
    if not ok:
        for line, col, what in missing(data, name):
            print("    %s:%d:%d: %s" % (name, line, col, what))
    bad += not ok
sys.exit(1 if bad else 0)

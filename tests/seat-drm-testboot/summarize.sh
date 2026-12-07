#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# summarize.sh - read the results of one seat_drm_testboot run and say whether
# it passed.
#
# Usage: summarize.sh results.jsonl
#
# The run is a FAIL when: there is no final "done" row (the boot died or the
# script was killed; the last "running" row names the step it died in), the
# last row of any name is "running" or "fail", or there are no rows at all.
# Exit: 0 the run finished without a failure and the host-run row passed;
# 1 a failure; 2 a usage error or an unreadable file; 3 the run finished
# without a failure but the host run was skipped or missing (nothing was
# tested).
set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

[ $# -eq 1 ] || { echo "usage: summarize.sh results.jsonl" >&2; exit 2; }
[ -r "$1" ] || { echo "summarize.sh: cannot read $1" >&2; exit 2; }

awk '
function field(line, name,    re, s) {
	re = "\"" name "\":\"[^\"]*\""
	if (match(line, re)) { s = substr(line, RSTART, RLENGTH); sub("^\"" name "\":\"", "", s); sub("\"$", "", s); return s }
	return ""
}
{ n++; r = field($0, "row"); res = field($0, "result"); detail[r] = field($0, "detail"); seen[r] = 1; last[r] = res; if (res == "fail") anyfail[r] = 1; order[n] = r }
END {
	if (n == 0) { print "FAIL: no rows"; exit 1 }
	bad = 0
	for (r in seen) {
		if (last[r] == "running") { printf "FAIL: step \"%s\" never finished (the last row is running)\n", r; bad++ }
		if (last[r] == "fail" || (r in anyfail)) { printf "FAIL: row \"%s\" failed\n", r; bad++ }
	}
	if (!("done" in seen) || last["done"] != "info") { print "FAIL: no final \"done\" row: the run did not finish"; bad++ }
	if (bad) { printf "summary: FAIL (%d)\n", bad; exit 1 }
	if (last["host-run"] != "pass") { print "summary: INCOMPLETE: the host-run row is \"" (("host-run" in seen) ? last["host-run"] : "missing") "\", not pass: nothing was tested (" detail["host-run"] "); install the host run script, make sure nvidia-drm exposes /dev/dri/card0, and run the test boot again"; exit 3 }
	print "summary: PASS"
	exit 0
}' "$1"

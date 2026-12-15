#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# summarize.sh - after the reboot back: read one drm_golden_testboot run and say
# whether it recorded a golden.
#
# Usage: summarize.sh RUNDIR [FIXTURES]
#   RUNDIR    <logroot>/drm-golden-<UTC stamp>, written by root and read here as
#             the user; what this script writes (the row summary and the compare
#             outputs) goes into RUNDIR when that is writable, otherwise into a
#             new directory under $TMPDIR (its path is printed at the start).
#   FIXTURES  the checkout's tests/fixtures: when the run is a PASS, the staged
#             fixture <RUNDIR>/fixture/<host>/<driver major>/golden*.jsonl is copied
#             to FIXTURES/<host>/<driver major>/ here, by the user.  A symlink
#             anywhere on that path is refused, never written through.
#
# It checks, in this order:
#   1. every row of results.jsonl against drm-golden-results-1.schema.json;
#   2. the rows: the run is a FAIL when there is no final "done" row (the boot
#      died or the script was killed; the last "running" row names the step it
#      died in), when the last row of any name is "running" or "fail", or when
#      there are no rows.  The one exception is a trailing "running" return row
#      after "done": the reboot itself ends the process that would write the
#      result;
#   3. every staged fixture, <RUNDIR>/fixture/<host>/<driver major>/golden*.jsonl
#      (exactly the files that are installed), against schema/drm-golden-2.schema.json;
#   4. drm-golden compare of each staged fixture with itself (must exit 0) and with the
#      fake fixture tests/fixtures/drm-golden.jsonl (must exit 0 or 1: the
#      differences are the real card against the scripted one, and they are
#      written to compare-fake-<id>.txt and counted here; exit 2 is a failure).
# Exit: 0 the run finished, nothing failed and at least one golden validated;
# 1 a failure; 2 a usage error or an unreadable run directory; 3 the run
# finished without a failure but recorded no golden (nothing was tested).
set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/../.." && pwd)
RESULTS_SCHEMA=$HERE/drm-golden-results-1.schema.json
GOLDEN_SCHEMA=$REPO/schema/drm-golden-2.schema.json
FAKE_FIXTURE=$REPO/tests/fixtures/drm-golden.jsonl
CMP_SHOW=5	# differences to print per golden; the rest are in the file

[ $# -eq 1 ] || [ $# -eq 2 ] || { echo "usage: summarize.sh RUNDIR [FIXTURES]" >&2; exit 2; }
RUN=$1
FIXROOT=${2:-}
# has_symlink PATH: some component of PATH that exists is a symlink.
has_symlink()
{
	_hs=$1
	while [ "${_hs%/}" != "$_hs" ]; do _hs=${_hs%/}; done	# test -L "alias/" follows the link and says no
	[ -n "$_hs" ] || _hs=/
	while [ "$_hs" != / ] && [ "$_hs" != . ] && [ -n "$_hs" ]; do
		[ -L "$_hs" ] && return 0
		_hs=$(dirname "$_hs")
	done
	return 1
}
case $FIXROOT in
'' | /*) ;;
*) FIXROOT=$(pwd)/$FIXROOT ;;
esac
[ -r "$RUN/results.jsonl" ] || { echo "summarize.sh: cannot read $RUN/results.jsonl" >&2; exit 2; }
if [ -w "$RUN" ]; then
	OUTD=$RUN
else
	OUTD=$(mktemp -d "${TMPDIR:-.}/drm-golden-summary.XXXXXXXX") || { echo "summarize.sh: $RUN is not writable and no scratch directory can be made (set TMPDIR)" >&2; exit 2; }
	echo "summary files: $OUTD"
fi

fails=0
fail() { echo "FAIL: $1"; fails=$((fails + 1)); }

if out=$(python3 -I "$HERE/validate.py" "$RESULTS_SCHEMA" "$RUN/results.jsonl" 2>&1); then
	echo "ok   results.jsonl validates against drm-golden-results-1 ($out)"
else
	fail "results.jsonl does not validate against drm-golden-results-1: $(printf '%s' "$out" | head -3 | tr '\n' ' ')"
fi

awk '
function field(line, name,    re, s) {
	re = "\"" name "\":\"[^\"]*\""
	if (match(line, re)) { s = substr(line, RSTART, RLENGTH); sub("^\"" name "\":\"", "", s); sub("\"$", "", s); return s }
	return ""
}
{ n++; r = field($0, "row"); res = field($0, "result"); seen[r] = 1; last[r] = res; if (res == "fail") anyfail[r] = 1 }
END {
	if (n == 0) { print "FAIL: no rows"; exit 1 }
	bad = 0
	for (r in seen) {
		if (last[r] == "running" && r != "return") { printf "FAIL: step \"%s\" never finished (the last row is running)\n", r; bad++ }
		if (last[r] == "fail" || (r in anyfail)) { printf "FAIL: row \"%s\" failed\n", r; bad++ }
	}
	if (!("done" in seen) || last["done"] != "info") { print "FAIL: no final \"done\" row: the run did not finish"; bad++ }
	if (last["return"] == "running") print "note: the return row is still running: the reboot ended the process, as it should"
	exit (bad ? 1 : 0)
}' "$RUN/results.jsonl" > "$OUTD/rows-summary.txt"
rows_rc=$?
cat "$OUTD/rows-summary.txt"
[ "$rows_rc" -eq 0 ] || fails=$((fails + 1))

DG=$RUN/bin/drm-golden
goldens=0
# the goldens checked are the staged fixtures, <run>/fixture/<host>/<driver major>/golden*.jsonl:
# the very files that are installed below
for g in "$RUN"/fixture/*/*/golden*.jsonl; do
	[ -f "$g" ] || continue
	goldens=$((goldens + 1))
	major_dir=$(dirname "$g")
	id=$(basename "$(dirname "$major_dir")")-$(basename "$major_dir")-$(basename "$g" .jsonl)
	if out=$(python3 -I "$HERE/validate.py" "$GOLDEN_SCHEMA" "$g" 2>&1); then
		echo "ok   $id validates against drm-golden-2 ($out)"
	else
		fail "$id does not validate against drm-golden-2: $(printf '%s' "$out" | head -3 | tr '\n' ' ')"
		continue
	fi
	if [ ! -x "$DG" ]; then
		fail "no $DG: the compare steps cannot run"
		continue
	fi
	"$DG" compare "$g" "$g" > "$OUTD/compare-self-$id.txt" 2>&1
	rc=$?
	if [ "$rc" -eq 0 ]; then
		echo "ok   $id compared with itself: exit 0"
	else
		fail "$id compared with itself exited $rc, not 0 (see compare-self-$id.txt)"
	fi
	"$DG" compare "$g" "$FAKE_FIXTURE" > "$OUTD/compare-fake-$id.txt" 2>&1
	rc=$?
	case $rc in
	0) echo "note $id is identical to the fake fixture: a real card is not expected to match a scripted one" ;;
	1)
		echo "ok   $id differs from the fake fixture in $(wc -l < "$OUTD/compare-fake-$id.txt" | tr -d ' ') lines (expected; all in compare-fake-$id.txt), first $CMP_SHOW:"
		head -n "$CMP_SHOW" "$OUTD/compare-fake-$id.txt" | sed 's/^/       /' ;;
	*) fail "$id compared with the fake fixture exited $rc (see compare-fake-$id.txt)" ;;
	esac
done

if [ "$fails" -ne 0 ]; then
	echo "summary: FAIL ($fails)"
	exit 1
fi
if [ "$goldens" -eq 0 ]; then
	echo "summary: INCOMPLETE: the run finished but recorded no golden: nothing was tested; see results.jsonl"
	exit 3
fi
if [ -n "$FIXROOT" ]; then
	# the user installs what root staged.  First every target is checked (no symlink in the path, no
	# non-file in the way), then everything is copied: a refusal installs nothing.
	if has_symlink "$FIXROOT"; then
		echo "FAIL: $FIXROOT has a symlink in its path: nothing was installed"
		echo "summary: FAIL (the fixture was not installed)"
		exit 1
	fi
	for g in "$RUN"/fixture/*/*/golden*.jsonl; do
		[ -f "$g" ] || continue
		major_dir=$(dirname "$g")
		dest=$FIXROOT/$(basename "$(dirname "$major_dir")")/$(basename "$major_dir")
		target=$dest/$(basename "$g")
		if has_symlink "$target"; then
			echo "FAIL: $target has a symlink in its path: nothing was installed"
			echo "summary: FAIL (the fixture was not installed)"
			exit 1
		fi
		if [ -e "$target" ] && [ ! -f "$target" ]; then
			echo "FAIL: $target exists and is not a regular file: nothing was installed"
			echo "summary: FAIL (the fixture was not installed)"
			exit 1
		fi
	done
	for g in "$RUN"/fixture/*/*/golden*.jsonl; do
		[ -f "$g" ] || continue
		major_dir=$(dirname "$g")
		dest=$FIXROOT/$(basename "$(dirname "$major_dir")")/$(basename "$major_dir")
		mkdir -p "$dest" && cp "$g" "$dest/$(basename "$g")" || { echo "FAIL: cannot install $g into $dest"; echo "summary: FAIL (the fixture set may be partly installed)"; exit 1; }
		echo "ok   installed $dest/$(basename "$g")"
	done
fi
echo "summary: PASS ($goldens golden(s))"
exit 0

#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# run-suites.sh - run the native NVIDIA stack suites on this machine and write
# a verdict (Track #2582).  The Jenkinsfile calls it; it also runs by hand.
#
# Usage: scripts/run-suites.sh [--allow-absent] ARCH RESULTS_DIR
#   ARCH          amd64 or arm64; refused when this machine is the other one
#   RESULTS_DIR   created; gets <suite>.log and summary.json
#   --allow-absent  a suite the checked-out branch does not carry yet is
#                 recorded "absent" and tolerated.  Without it an absent
#                 suite fails the run, so a renamed or deleted suite cannot
#                 turn the run green.
#
# Environment (all optional):
#   SUITES          space separated suite names (default: the four below);
#                   each runs tests/<name>_test.sh
#   SUITE_DIR       where the <name>_test.sh scripts are (default tests/)
#   SUITE_TIMEOUT   seconds per suite (default 3600); a suite that runs
#                   longer is killed and recorded fail with exit 124
#   SOURCES_FILE    the pins file read for ogkm_tag (default: SOURCES at the root)
#   SYSDIR          the FreeBSD kernel sys/ tree the suites read (default: the
#                   suites' own default); refused when it is not a sys tree
#   OGKM            the NVIDIA open-gpu-kernel-modules tree (default: the
#                   directory scripts/fetch-sources.sh makes under
#                   $GB10_WORK/sources for the tag pinned in SOURCES)
#
# A suite passes when it exits 0, prints no line that is FAIL or starts with
# "FAIL " and at least one line that is ok or starts with "ok " (or a tab).  The run passes when no suite failed and at least one
# passed.  Exit 0 pass, 1 a suite failed or was absent, 2 usage or setup.
# summary.json: {"arch","suites":[{"suite","status","ok","fail","exit"}]}.

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd)

die() { echo "run-suites: $*" >&2; exit 2; }

allow_absent=0
if [ "${1:-}" = --allow-absent ]; then
	allow_absent=1
	shift
fi
[ $# -eq 2 ] || die "usage: run-suites.sh [--allow-absent] ARCH RESULTS_DIR"
want=$1
out=$2
case $want in
amd64 | arm64) ;;
*) die "ARCH must be amd64 or arm64, got: $want" ;;
esac
got=$(uname -p)
case $want:$got in
amd64:amd64 | arm64:aarch64) ;;
*) die "this machine is $got, the run asked for $want" ;;
esac
timeout_s=${SUITE_TIMEOUT:-3600}
case $timeout_s in
'' | *[!0-9]*) die "SUITE_TIMEOUT must be whole seconds, got: $timeout_s" ;;
esac
SUITES=${SUITES:-"libnvrm libnvkms libcuda libcudart native_tools_kit"}
SUITE_DIR=${SUITE_DIR:-$REPO/tests}
for t in $SUITES; do
	case $t in
	'' | *[!A-Za-z0-9_]*) die "suite name must be [A-Za-z0-9_]+, got: $t" ;;
	esac
done
mkdir -p "$out" || die "cannot create $out"

if [ -z "${OGKM:-}" ]; then
	tag=$(awk '$1 == "ogkm_tag" { print $2 }' "${SOURCES_FILE:-$REPO/SOURCES}")
	[ -n "$tag" ] || die "SOURCES has no ogkm_tag"
	OGKM=${GB10_WORK:-$REPO/work}/sources/open-gpu-kernel-modules-$tag
fi
[ -d "$OGKM" ] || die "NVIDIA sources not found at $OGKM (run scripts/fetch-sources.sh)"
export OGKM
# SYSDIR, when set (scripts/fetch-sys.sh prints it), must be a sys tree: a
# suite that reads it would otherwise fail with a message about a header.
if [ -n "${SYSDIR:-}" ] && [ ! -f "$SYSDIR/sys/param.h" ]; then
	die "SYSDIR $SYSDIR is not a FreeBSD sys tree (no sys/param.h); run scripts/fetch-sys.sh"
fi

tsv=$out/summary.tsv
: > "$tsv"
for t in $SUITES; do
	f=$SUITE_DIR/${t}_test.sh
	if [ ! -f "$f" ]; then
		printf '%s\tabsent\t0\t0\t0\n' "$t" >> "$tsv"
		echo "suite $t: absent on this branch"
		continue
	fi
	echo "=== $t ($want) ==="
	rc=0
	timeout -k 30 "$timeout_s" sh "$f" > "$out/$t.log" 2>&1 || rc=$?
	tail -n 25 "$out/$t.log"
	nok=$(grep -Ec '^ok([[:space:]]|$)' "$out/$t.log" || true)
	nfail=$(grep -Ec '^FAIL([[:space:]]|$)' "$out/$t.log" || true)
	st=pass
	if [ "$rc" -ne 0 ] || [ "$nfail" -ne 0 ] || [ "$nok" -eq 0 ]; then
		st=fail
	fi
	# The tail above shows only the last lines; the first FAIL lines of the
	# suite (at most 100, to bound the log) go into the build log too, so a
	# failure is read there and not by fetching an artifact.
	if [ "$nfail" -ne 0 ]; then
		max_fail_lines=100
		shown=$nfail
		[ "$shown" -le "$max_fail_lines" ] || shown=$max_fail_lines
		echo "--- $t: FAIL lines (showing $shown of $nfail) ---"
		grep -E '^FAIL([[:space:]]|$)' "$out/$t.log" | head -n "$max_fail_lines"
		echo "--- end of the FAIL lines of $t ---"
	fi
	printf '%s\t%s\t%s\t%s\t%s\n' "$t" "$st" "$nok" "$nfail" "$rc" >> "$tsv"
done

python3 -I - "$want" "$tsv" > "$out/summary.json" <<'PY' || die "cannot write summary.json"
import json, sys
suites = []
for line in open(sys.argv[2]):
    n, st, ok, fail, rc = line.rstrip("\n").split("\t")
    suites.append({"suite": n, "status": st, "ok": int(ok),
                   "fail": int(fail), "exit": int(rc)})
json.dump({"arch": sys.argv[1], "suites": suites}, sys.stdout)
print()
PY
cat "$out/summary.json"

verdict=$(awk -F'\t' -v aa="$allow_absent" '
	$2 == "fail" { bad = 1 }
	$2 == "absent" && aa != 1 { bad = 1 }
	$2 == "pass" { n++ }
	END { print (bad || !n) ? "fail" : "pass" }' "$tsv")
if [ "$verdict" != pass ]; then
	echo "run-suites: FAIL (a suite failed, was absent, or none passed)" >&2
	exit 1
fi
echo "run-suites: pass"

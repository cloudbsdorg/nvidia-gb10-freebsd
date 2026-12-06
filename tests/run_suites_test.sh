#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# run_suites_test.sh - scripts/run-suites.sh decides the verdict of the native
# suites (Track #2582): stub suites cover all pass, a failing suite that does
# not stop the next, exit 1 with no FAIL line, no ok lines, an absent suite
# with and without --allow-absent, a hung suite, every setup refusal, and the
# summary.json contents.  TMPDIR must name an existing scratch directory.
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
RS=$HERE/../scripts/run-suites.sh
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
W=$(mktemp -d "$TMPDIR/run-suites-test.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT INT TERM
FAILS=0
ok() { printf 'ok   %s\n' "$1"; }
bad() { FAILS=$((FAILS + 1)); printf 'FAIL %s\n' "$1"; }
expect_rc() { if [ "$2" -eq "$3" ]; then ok "$1"; else bad "$1 (rc=$2, want $3)"; fi; }

ARCH=$(uname -p)
case $ARCH in aarch64) ARCH=arm64 ;; esac
OTHER=arm64
[ "$ARCH" = arm64 ] && OTHER=amd64
mkdir -p "$W/ogkm"
export OGKM=$W/ogkm

stub() { # stub DIR NAME BODY
	mkdir -p "$1"
	printf '%s\n' "$3" > "$1/$2_test.sh"
}
run() { # run NAME ARGS...: output in $W/out.<NAME>
	_n=$1
	shift
	env "$@" > "$W/out.$_n" 2>&1
	return $?
}
field() { python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); print(eval(sys.argv[2]))' "$1" "$2"; }

D=$W/s1
stub "$D" a 'echo "ok   one"; exit 0'
stub "$D" b 'echo "ok   two"; exit 0'
run all-pass SUITES="a b" SUITE_DIR=$D sh "$RS" "$ARCH" "$W/r1"
expect_rc "all suites pass: exit 0" $? 0
[ "$(field "$W/r1/summary.json" 'd["arch"]')" = "$ARCH" ] && ok "summary.json carries the arch" || bad "summary.json arch"
[ "$(field "$W/r1/summary.json" '[s["status"] for s in d["suites"]]')" = "['pass', 'pass']" ] && ok "summary.json: two pass rows" || bad "summary.json rows"

D=$W/s2
stub "$D" a 'echo "ok   x"; echo "FAIL y"; exit 1'
stub "$D" b 'echo "ok   z"; exit 0'
run one-fail SUITES="a b" SUITE_DIR=$D sh "$RS" "$ARCH" "$W/r2"
expect_rc "one failing suite fails the run" $? 1
[ "$(field "$W/r2/summary.json" '[s["status"] for s in d["suites"]]')" = "['fail', 'pass']" ] && ok "a failing suite does not stop the next one" || bad "later suite skipped"

D=$W/s3
stub "$D" a 'echo "ok   x"; exit 1'
run rc1 SUITES=a SUITE_DIR=$D sh "$RS" "$ARCH" "$W/r3"
expect_rc "exit 1 with no FAIL line is a failure" $? 1

D=$W/s4
stub "$D" a 'echo "ok   x"; echo "FAIL y"; exit 0'
run failline SUITES=a SUITE_DIR=$D sh "$RS" "$ARCH" "$W/r4"
expect_rc "a FAIL line with exit 0 is a failure" $? 1

D=$W/s5
stub "$D" a 'exit 0'
run empty SUITES=a SUITE_DIR=$D sh "$RS" "$ARCH" "$W/r5"
expect_rc "a suite with no ok line is a failure" $? 1

D=$W/s6
stub "$D" a 'echo "ok   x"'
run absent SUITES="a gone" SUITE_DIR=$D sh "$RS" "$ARCH" "$W/r6"
expect_rc "an absent suite fails by default" $? 1
run absent-ok SUITES="a gone" SUITE_DIR=$D sh "$RS" --allow-absent "$ARCH" "$W/r6b"
expect_rc "an absent suite passes with --allow-absent" $? 0
[ "$(field "$W/r6b/summary.json" '[s["status"] for s in d["suites"]]')" = "['pass', 'absent']" ] && ok "absent is recorded, never a pass" || bad "absent row"
run all-absent SUITES="gone" SUITE_DIR=$D sh "$RS" --allow-absent "$ARCH" "$W/r6c"
expect_rc "all suites absent never passes" $? 1

D=$W/s7
stub "$D" a 'while :; do sleep 1; done'
stub "$D" b 'echo "ok   after"'
run hung SUITES="a b" SUITE_DIR=$D SUITE_TIMEOUT=2 sh "$RS" "$ARCH" "$W/r7"
expect_rc "a hung suite is killed and fails the run" $? 1
[ "$(field "$W/r7/summary.json" '"%s %s %s" % (d["suites"][0]["status"], d["suites"][0]["exit"], d["suites"][1]["status"])')" = "fail 124 pass" ] && ok "hung suite: exit 124 recorded, next suite ran" || bad "hung suite row"

run noargs sh "$RS"
expect_rc "no arguments is refused" $? 2
run onearg sh "$RS" "$ARCH"
expect_rc "one argument is refused" $? 2
run badarch sh "$RS" sparc64 "$W/r8"
expect_rc "an unknown ARCH is refused" $? 2
run wrongarch sh "$RS" "$OTHER" "$W/r9"
expect_rc "the other machine's ARCH is refused" $? 2
run badto SUITE_TIMEOUT=abc SUITES=a SUITE_DIR=$W/s1 sh "$RS" "$ARCH" "$W/r10"
expect_rc "a non-numeric SUITE_TIMEOUT is refused" $? 2
run noogkm OGKM=$W/nosuch SUITES=a SUITE_DIR=$W/s1 sh "$RS" "$ARCH" "$W/r11"
expect_rc "missing NVIDIA sources are refused before any suite runs" $? 2
[ ! -f "$W/r11/a.log" ] && ok "no suite ran without sources" || bad "suite ran without sources"
: > "$W/blocker"
run nomk SUITES=a SUITE_DIR=$W/s1 sh "$RS" "$ARCH" "$W/blocker/sub"
expect_rc "an unusable results directory is refused" $? 2

D=$W/s9
stub "$D" a 'echo "okay, skipping everything"'
run okay SUITES=a SUITE_DIR=$D sh "$RS" "$ARCH" "$W/r12"
expect_rc "a line that merely starts with ok is not a passing check" $? 1
stub "$D" a 'echo "ok   x"; echo FAIL'
run barefail SUITES=a SUITE_DIR=$D sh "$RS" "$ARCH" "$W/r13"
expect_rc "a bare FAIL line fails the suite" $? 1
stub "$D" a 'echo ok'
run bareok SUITES=a SUITE_DIR=$D sh "$RS" "$ARCH" "$W/r13b"
expect_rc "a bare ok line is a passing check" $? 0
run badname SUITES="a;id" SUITE_DIR=$D sh "$RS" "$ARCH" "$W/r13c"
expect_rc "a suite name outside [A-Za-z0-9_] is refused" $? 2

# The path Jenkins takes: OGKM unset, the directory from the pinned tag.
printf 'ogkm_tag 1.2.3\n' > "$W/SOURCES"
mkdir -p "$W/gw/sources/open-gpu-kernel-modules-1.2.3"
env -u OGKM GB10_WORK="$W/gw" SOURCES_FILE="$W/SOURCES" SUITES=a SUITE_DIR=$W/s1 \
	sh "$RS" "$ARCH" "$W/r14" > "$W/out.derive" 2>&1
expect_rc "OGKM unset: the tree is derived from SOURCES and GB10_WORK" $? 0
printf 'nvidia_freebsd_url x\n' > "$W/SOURCES.notag"
env -u OGKM GB10_WORK="$W/gw" SOURCES_FILE="$W/SOURCES.notag" SUITES=a SUITE_DIR=$W/s1 \
	sh "$RS" "$ARCH" "$W/r15" > "$W/out.notag" 2>&1
expect_rc "SOURCES without ogkm_tag is refused" $? 2
printf 'ogkm_tag 9.9.9\n' > "$W/SOURCES.other"
env -u OGKM GB10_WORK="$W/gw" SOURCES_FILE="$W/SOURCES.other" SUITES=a SUITE_DIR=$W/s1 \
	sh "$RS" "$ARCH" "$W/r16" > "$W/out.other" 2>&1
expect_rc "a tag whose tree was not fetched is refused" $? 2

# SYSDIR (from scripts/fetch-sys.sh): a sys tree is accepted, anything else
# is refused before a suite runs.
mkdir -p "$W/sysok/sys"
: > "$W/sysok/sys/param.h"
run sysok SYSDIR="$W/sysok" SUITES=a SUITE_DIR=$W/s1 sh "$RS" "$ARCH" "$W/r17"
expect_rc "a SYSDIR that is a sys tree is accepted" $? 0
run sysbad SYSDIR="$W/no-such-sys" SUITES=a SUITE_DIR=$W/s1 sh "$RS" "$ARCH" "$W/r18"
expect_rc "a SYSDIR that is not a sys tree is refused" $? 2
grep -Fq "is not a FreeBSD sys tree" "$W/out.sysbad" && ok "the SYSDIR refusal names the problem" || bad "SYSDIR refusal message"
[ ! -f "$W/r18/summary.json" ] && ok "no suite ran after the SYSDIR refusal" || bad "a suite ran with a bad SYSDIR"

# Every FAIL line reaches the build log, even when more than 25 lines follow it.
stub "$W/s20" a 'echo "FAIL first problem"; i=0; while [ $i -lt 40 ]; do echo "ok   filler $i"; i=$((i + 1)); done; echo "FAIL second problem"; i=0; while [ $i -lt 30 ]; do echo "ok   more $i"; i=$((i + 1)); done; exit 1'
run allfail SUITES=a SUITE_DIR=$W/s20 sh "$RS" "$ARCH" "$W/r20"
expect_rc "a suite with FAIL lines far from its end fails" $? 1
grep -Fq "FAIL first problem" "$W/out.allfail" && grep -Fq "FAIL second problem" "$W/out.allfail" && ok "every FAIL line is in the output, not only the tail" || bad "a FAIL line is missing from the output"
grep -Fq "FAIL lines (showing 2 of 2)" "$W/out.allfail" && ok "the FAIL lines are counted" || bad "no FAIL count"
[ -s "$W/out.all-pass" ] && ! grep -Fq "FAIL lines (showing" "$W/out.all-pass" && ok "a passing run prints no FAIL section" || bad "a passing run printed a FAIL section (or its output is missing)"
stub "$W/s21" a 'i=1; while [ $i -le 150 ]; do echo "FAIL line $i"; i=$((i + 1)); done; echo "ok   one"; exit 1'
run manyfail SUITES=a SUITE_DIR=$W/s21 sh "$RS" "$ARCH" "$W/r21"
expect_rc "a suite with 150 FAIL lines fails" $? 1
grep -Fq "FAIL lines (showing 100 of 150)" "$W/out.manyfail" && ok "the banner states the cut" || bad "the banner does not state the cut"
grep -Fxq "FAIL line 100" "$W/out.manyfail" && ! grep -Fxq "FAIL line 101" "$W/out.manyfail" && ok "exactly the first 100 FAIL lines are printed" || bad "the cap is not 100 lines"

echo "failures: $FAILS"
exit "$FAILS"

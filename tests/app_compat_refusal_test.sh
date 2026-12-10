#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# app_compat_refusal_test.sh - how a refusal is proven (Track #2375): the driver logs it, or the row declares a host rule
# (the refusal column of matrix.tsv: host: and one anchored regular expression) that the output of the cell matches while
# the driver logged nothing.  The result line says which (refused_by, schema app-compat-result/3).  No root, no display.
#   (a) a host rule: the ungranted cell is refused, refused_by host; the other cells are not refused (none)
#   (b) a driver row whose cell fails with the host's words is a harness error, not a refusal
#   (c) a host row whose driver logged a refusal is refused by the driver
#   (d) a host row whose output does not match the rule is a harness error; an unanchored rule makes the matrix unsound
# Shared fixtures: tests/lib/app_compat_fakes.sh.
# Run: sh tests/app_compat_refusal_test.sh   (as a normal user; scratch under TMPDIR or tmp/)

. "$(dirname -- "$0")/lib/app_compat_fakes.sh"

HOST_WORDS='Only console users are allowed to run the X server'
fake fk-host 'if [ "$APPC_IDENTITY" = ungranted ]; then echo "$FK_WORDS" >&2; exit 1; fi; echo ready'
fake fk-host-and-driver 'if [ "$APPC_IDENTITY" = ungranted ]; then echo x >> "$FK_REFUSALS"; echo "$FK_WORDS" >&2; exit 1; fi; echo ready'
FK_WORDS=$HOST_WORDS
export FK_WORDS
hrow() { # NAME PROGRAM REFUSAL
	printf '%s\n' "$1${TAB}-${TAB}$2${TAB}vulkan${TAB}$2${TAB}line${TAB}^ready\$${TAB}works${TAB}refused${TAB}works${TAB}$3${TAB}a row"
}
refused_run() { # NAME PROGRAM REFUSAL
	hrow "$1" "$2" "$3" > "$W/$1.tsv"
	run_it "$1" "$W/$1.tsv" -P "$W/probe" -C ''
}
refused_run a1 fk-host "host:^$HOST_WORDS"
expect_rc "a: a host rule makes the run pass" "$(rc_of a1)" 0
expect_outcome a1 a1 ungranted refused
expect_in "a: the ungranted line says refused_by host" "$W/a1/results.jsonl" '"identity":"ungranted".*"refused_by":"host"'
expect_in "a: the session line says none" "$W/a1/results.jsonl" '"identity":"session".*"refused_by":"none"'
expect_in "a: the detail says the host refused" "$W/a1/results.jsonl" 'the host refused by the rule of the row'
refused_run b1 fk-host driver
expect_outcome b1 b1 ungranted error
expect_in "b: a driver row whose cell fails with the host's words is a harness error" "$W/b1/results.jsonl" 'harness-error: exit 1 and the driver logged no refusal'
refused_run c1 fk-host-and-driver "host:^$HOST_WORDS"
expect_outcome c1 c1 ungranted refused
expect_in "c: a refusal the driver logged is the driver's" "$W/c1/results.jsonl" '"identity":"ungranted".*"refused_by":"driver"'
FK_WORDS='something else entirely'
refused_run d1 fk-host "host:^$HOST_WORDS"
expect_outcome d1 d1 ungranted error
FK_WORDS=$HOST_WORDS
refused_run d2 fk-host "host:$HOST_WORDS"
expect_rc "d: an unanchored host rule makes the matrix unsound (exit 2)" "$(rc_of d2)" 2
expect_in "d: and says the rule must be anchored" "$W/d2.err" 'anchored regular expression'

PASSED=$(grep -c '^ok$' "$TALLY")
FAILED=$(grep -c '^bad$' "$TALLY")
printf 'app-compat refusal: %d ok, %d failed\n' "$PASSED" "$FAILED"
[ "$FAILED" -eq 0 ] && [ "$PASSED" -gt 0 ]

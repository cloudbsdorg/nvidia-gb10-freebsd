#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
# Exercise the suite's workers without compiling the driver.
T=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$T/parallel.sh" || exit 1
W=$(mktemp -d "${TMPDIR:?set TMPDIR}/parallel.XXXXXXXX") || exit 1
trap 'rm -rf "$W"' EXIT
MUTANT_JOBS=2
mutant_deadline=1
T=$W/tests
L=$W/lib
mkdir "$L" "$T" || exit 1
echo '#define VALUE 0' >"$L/value.h"
echo '#define OFFSET 0' >"$L/offset.c"
cat >"$L/unit.c" <<'C'
#include "value.h"
#include "offset.c"
int result(void) { return VALUE + OFFSET; }
C
cat >"$T/tiny_test.c" <<'C'
#include "value.h"
int result(void);
/* A stale object on either side of a header edit gives one, not two. */
int main(void) { return result() + VALUE == 2; }
C
LIBSRC=$L/unit.c
python3 -I "$objects" prepare "$W/fault" "$MUTANT_JOBS" $(mutant_flags "$L") -- \
    "$T/tiny_test.c" "$LIBSRC" || exit 1

ok() { PASS=$((PASS + 1)); echo "ok $1"; }
bad() { FAIL=$((FAIL + 1)); echo "FAIL $1"; }
broken_build() { prepare broken -include "$W/absent.h"; }
blocked() { sleep 1; }
lost_worker() {
	part blocked
	kill -KILL "$!"
}

# Check both the worker's diagnostic and the enclosing suite's exit status.
check() {
	want=$1 message=$2
	shift 2
	(
		PASS=0 FAIL=0
		"$@"
		finish_parts
		exit "$FAIL"
	) >"$W/result" 2>&1
	rc=$?
	if [ "$rc" -ne "$want" ] || ! grep -Fq "$message" "$W/result"; then
		echo "FAIL expected $message (rc=$want), got rc=$rc"
		cat "$W/result"
		exit 1
	fi
	echo "ok   ${message#* } (rc=$rc)"
}

check 0 'ok mutant killed: included' mutant included offset.c 's/OFFSET 0/OFFSET 2/' tiny_test
check 0 'ok mutant killed: header' mutant header value.h 's/VALUE 0/VALUE 1/' tiny_test
check 1 'FAIL mutant SURVIVED: survivor' mutant survivor unit.c 's/+ OFFSET/+ OFFSET + 0/' tiny_test
check 1 'FAIL mutant syntax: does not compile' mutant syntax unit.c 's/return/invalid/' tiny_test
check 1 'FAIL mutant loop: timed out' mutant loop unit.c 's/return/for (;;) {} return/' tiny_test
check 1 'FAIL broken library build' broken_build
check 1 'FAIL blocked: no result' lost_worker

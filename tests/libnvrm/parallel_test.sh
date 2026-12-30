#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
# Exercise the suite's workers without compiling the driver.
T=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$T/parallel.sh" || exit 1

long_worker_delay=60
long_worker()
{
	trap '' TERM
	sleep "$long_worker_delay" &
	printf '%s\n' "$!" >"$W/child.pid.new"
	mv "$W/child.pid.new" "$W/child.pid"
	wait "$!"
}

if [ "${1-}" = signal-fixture ]; then
	W=$2
	MUTANT_JOBS=1
	trap_parts
	part long_worker
	exit
fi

W=$(mktemp -d "${TMPDIR:?set TMPDIR}/parallel.XXXXXXXX") || exit 1
trap_parts
MUTANT_JOBS=2
loop_deadline=1
# the longest an event is waited for: a fixture that stays alive and never reaches it is a failure,
# not an endless wait (seconds)
event_wait_limit=600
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
ready_interval=.01
# A host so loaded that a worker starts late: the workers that others wait for
# sleep this long (seconds) before their first step.  The checks must not depend
# on it; PARALLEL_SLOW_START=7 runs them that way.
slow_start=${PARALLEL_SLOW_START:-0}
slow_host() { sleep "$slow_start"; }
# await_file FILE [DONEFILE [PID]]: wait for the event, not for a time: FILE
# exists, or the one that makes it is finished (DONEFILE exists, PID is gone).
await_file()
{
	_aw_end=$(( $(date +%s) + event_wait_limit ))
	while [ ! -f "$1" ]; do
		[ -n "${2-}" ] && [ -f "$2" ] && break
		[ -n "${3-}" ] && ! kill -0 "$3" 2>/dev/null && break
		[ "$(date +%s)" -lt "$_aw_end" ] || break
		sleep "$ready_interval"
	done
	[ -f "$1" ]
}

blocked()
{
	slow_host
	PASS=1
	printf '%s %s\n' "$PASS" "$FAIL" >"$W/blocked.count.new"
	mv "$W/blocked.count.new" "$W/blocked.count"
	# Held until the killer has seen the count: the worker never ends alone.
	sleep "$long_worker_delay"
}

lost_worker()
{
	part blocked
	await_file "$W/blocked.count" "" "$!" && kill -KILL -- "-$!"
}

orphaned()
{
	slow_host
	sleep "$long_worker_delay" &
	printf '%s\n' "$!" >"$W/orphan.pid.new"
	mv "$W/orphan.pid.new" "$W/orphan.pid"
	wait "$!"
}

# Only the worker is killed, not its group: its command must end as well.
worker_alone()
{
	part orphaned
	await_file "$W/orphan.pid" "" "$!" && kill -KILL "$!"
}

first_worker()
{
	touch "$W/first.ready"
	await_file "$W/second.ready" "$W/second_worker.count" && ok 'first result'
}

second_worker()
{
	slow_host
	await_file "$W/first.ready" "$W/first_worker.count" || return
	touch "$W/second.ready"
	ok 'second result'
	bad 'second worker check'
}

two_workers()
{
	part first_worker
	part second_worker
	[ -z "$pending" ] || bad 'two-worker batch did not finish'
	printf 'collected %s passed, %s failed\n' "$PASS" "$FAIL"
}

# Check both the worker's diagnostic and the failure count used as exit status.
check() {
	want=$1 message=$2
	shift 2
	{
		PASS=0 FAIL=0
		"$@"
		finish_parts
	} >"$W/result" 2>&1
	rc=$FAIL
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
# Only a mutant that never ends needs a deadline: it is the one that is killed
# by it.  The others end by themselves, however loaded the host is.
loop_mutant() {
	saved_deadline=${mutant_deadline-}
	mutant_deadline=$loop_deadline
	mutant loop unit.c 's/return/for (;;) {} return/' tiny_test
	mutant_deadline=$saved_deadline
}
check 1 'FAIL mutant loop: timed out' loop_mutant
check 1 'FAIL broken library build' broken_build
killed_status=137
check 1 "FAIL blocked: no result (rc=$killed_status)" lost_worker
check 1 "FAIL orphaned: no result (rc=$killed_status)" worker_alone
if kill -0 "$(cat "$W/orphan.pid")" 2>/dev/null; then
	echo 'FAIL the command of a dead worker is still running'
	exit 1
fi
check 1 'collected 2 passed, 1 failed' two_workers
if ! grep -Fqx 'ok first result' "$W/result" ||
    ! grep -Fqx 'ok second result' "$W/result"; then
	echo 'FAIL expected both worker results'
	cat "$W/result"
	exit 1
fi

# Signal only the parent and check the private group of its worker and child.
python3 -I - "$0" "$W" <<'SIGNALS'
import os
from pathlib import Path
import signal
import subprocess
import sys
import time

POLL_INTERVAL = .01
INTERRUPTED_STATUS = 1


def worker_group(pid_file, parent):
    # Wait for the event: the child's pid is written, or the parent is gone.
    while not pid_file.exists():
        if parent.poll() is not None:
            raise AssertionError("the parent ended before its worker started a child")
        time.sleep(POLL_INTERVAL)
    child = int(pid_file.read_text())
    group = os.getpgid(child)
    if group == os.getpgrp() or group == child:
        raise AssertionError("the worker and its child need a private group")
    return group


def restore_signal_defaults():
    for name in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
        signal.signal(name, signal.SIG_DFL)


def check_signal(sig):
    scratch = Path(sys.argv[2]) / sig.name
    scratch.mkdir()
    # The fixture must get the signals with their default action: a test started
    # in the background (nohup, a job of another shell) has INT and HUP ignored,
    # and a shell cannot take back a signal that was ignored when it started.
    parent = subprocess.Popen(["sh", sys.argv[1], "signal-fixture", scratch],
                              preexec_fn=restore_signal_defaults)
    group = None
    try:
        group = worker_group(scratch / "child.pid", parent)
        parent.send_signal(sig)
        status = parent.wait()
        if status != INTERRUPTED_STATUS:
            raise AssertionError(f"parent exited with rc={status}")
        try:
            os.killpg(group, 0)
        except ProcessLookupError:
            group = None
        if group is not None or scratch.exists():
            raise AssertionError("worker group or scratch directory remains")
    finally:
        if group is not None:
            try:
                os.killpg(group, signal.SIGKILL)
            except ProcessLookupError:
                pass
        if parent.poll() is None:
            parent.kill()
            parent.wait()


for sig in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
    try:
        check_signal(sig)
    except (AssertionError, OSError) as exc:
        sys.exit(f"FAIL {sig.name} cleanup: {exc}")
    print(f"ok   {sig.name} removes the worker group and scratch directory", flush=True)
SIGNALS

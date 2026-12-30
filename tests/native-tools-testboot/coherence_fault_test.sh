#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# coherence_fault_test.sh - the failure paths of device/device_math_coherence.c on the host: no card, no library of ours.
# device/coherence_fault_test.c answers the driver calls of the two exercises (sysatomic, sysflag) with a stand-in that counts what is
# made and what is let go, and runs them with a launch that is refused, a thread that cannot be started and a driver call that fails at
# each of the first steps.  Every run must fail the exercise, hold nothing afterwards, and leave no worker thread.  The program is built
# twice, with the address and undefined-behaviour sanitizers (stack use after return is on: the worker of the old exercise used the
# frame of a function that had returned) and with the thread sanitizer; a report of either is a failure.
# usage: sh coherence_fault_test.sh   (TMPDIR names a scratch directory)
# A sanitizer the compiler or the platform lacks is said so and counted as skipped, never as passed.
# Exit 0: every check ran and held; 1: one failed; 2: cannot run; 3: nothing failed and some check was skipped (a sanitizer is missing).
set -u

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd -P)
repo=$(CDPATH= cd -- "$here/../.." && pwd -P)
: "${TMPDIR:?set TMPDIR to the scratch directory}"
work=$(mktemp -d "$TMPDIR/coherence-fault.XXXXXXXX") || exit 2
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
passed=0
failed=0
skipped=0
ok() { passed=$((passed + 1)); printf 'ok   %s\n' "$1"; }
bad() { failed=$((failed + 1)); printf 'FAIL %s\n' "$1"; }
skip() { skipped=$((skipped + 1)); printf 'skip %s\n' "$1"; }

# Whether a program built with this sanitizer links and runs here (the runtime is a part of the compiler that a platform may lack).
usable() { # usable SANITIZERS
	printf 'int main(void) { return 0; }\n' > "$work/probe.c"
	cc -std=gnu11 -fsanitize="$1" -o "$work/probe" "$work/probe.c" > /dev/null 2>&1 && "$work/probe" > /dev/null 2>&1
}

device=$here/device
inc=$repo/lib/cuda-native/sdk/include
# COHERENCE_SRC names another exercise source (the test of the old one, to see this test fail on it)
sources="$device/coherence_fault_test.c $device/coherence_stand_in.c ${COHERENCE_SRC:-$device/device_math_coherence.c}"

build() { # build NAME SANITIZERS
	cc -std=gnu11 -g -Wall -Wextra -Werror -fsanitize="$2" -isystem "$inc" -I"$device" $sources -pthread -o "$work/$1" 2> "$work/$1.log"
}

for kind in asan:address,undefined tsan:thread; do
	name=${kind%%:*}
	flags=${kind#*:}
	if ! usable "$flags"; then
		skip "-fsanitize=$flags is not available here ($name): the failure paths were not run under it"
		continue
	fi
	if ! build "$name" "$flags"; then
		bad "the test builds with -fsanitize=$flags: $(head -1 "$work/$name.log")"
		continue
	fi
	ASAN_OPTIONS=detect_stack_use_after_return=1 "$work/$name" > "$work/$name.out" 2>&1
	rc=$?
	if [ "$rc" -eq 0 ] && ! grep -q '^FAIL' "$work/$name.out" && ! grep -q 'Sanitizer' "$work/$name.out"; then
		ok "the failure paths of the coherence exercises hold nothing and leave no thread ($name)"
	else
		bad "the failure paths of the coherence exercises ($name, status $rc): $(grep -m1 'FAIL\|Sanitizer' "$work/$name.out")"
	fi
	# the run must have made the cases it claims to
	cases=$(grep -c ' returned ' "$work/$name.out")
	if [ "$cases" -ge 26 ]; then ok "the cases were run ($name: $cases)"; else bad "the cases were run ($name: only $cases)"; fi
done

# The overlap of sysatomic (device/coherence_overlap_test.c): the CPU side of the protocol against a thread that plays the GPU.  It needs
# no sanitizer; the thread sanitizer is used when it is there.  The control: the same test against the old CPU side must fail.
overlap="$device/coherence_overlap_test.c $device/coherence_stand_in.c"
oflags=
usable thread && oflags=-fsanitize=thread
if cc -std=gnu11 -g -Wall -Wextra -Werror $oflags -isystem "$inc" -I"$device" $overlap -pthread -o "$work/overlap" 2> "$work/overlap.log"; then
	if "$work/overlap" > "$work/overlap.out" 2>&1 && ! grep -q 'FAIL\|Sanitizer' "$work/overlap.out"; then
		ok "sysatomic: the CPU adds nothing before the GPU is in its loop and the two sides meet at their midpoints"
	else
		bad "sysatomic overlap: $(grep -m1 'FAIL\|Sanitizer' "$work/overlap.out")"
	fi
	if "$work/overlap" old > "$work/overlap-old.out" 2>&1; then
		bad "the overlap test accepts the old CPU side (it cannot fail)"
	else
		ok "the overlap test refuses the old CPU side, which added before the GPU arrived"
	fi
else
	bad "the overlap test builds: $(head -1 "$work/overlap.log")"
fi

echo "coherence_fault_test: $passed passed, $failed failed, $skipped skipped"
[ "$failed" -eq 0 ] || exit 1
[ "$skipped" -eq 0 ] || exit 3
exit 0

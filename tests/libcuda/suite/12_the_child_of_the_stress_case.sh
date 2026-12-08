#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libcuda_test.sh, part 12 of 14: the child of the stress case
# Sourced by libcuda_test.sh; not a program of its own.
#

# ---- the child of the stress case -----------------------------------------
# A child of the stress case that fails must be reported as a failure: the
# parent sees the exit status of the child and nothing else.  The switch
# makes one thread of a round see a device count that the other threads do
# not see, so the round fails on purpose.
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    CUDA_NATIVE_TEST_STRESS_DISTURB=1 "$API" init-stress \
    >"$W/stress-disturbed.out" 2>&1
rc=$?
if [ "$rc" -ne 0 ]; then
	ok "the stress case fails when a child fails"
else
	bad "the stress case fails when a child fails"
	sed -n '1,20p' "$W/stress-disturbed.out"
fi
# The exit status of the child must carry the result of the round: a child
# that drops the result exits 0, the parent sees a success and the failure
# of the round is swallowed.  The mutant is a copy of the test program whose
# child drops the result of the round: the production program fails the
# disturbed round and the mutant swallows it, so the case above has teeth.
# The mutant is derived from the source of the test: the helper replaces the
# check of the result, so the test holds no copy of the source text.
SM=$W/stress-mutant
mkdir -p "$SM"
cp "$T"/api_test*.c "$T/t_counters.c" "$SM/"
python3 -I "$T/mutants.py" drop-check "$SM/api_test_init_stress.c" init_stress_test \
    CHECK_EQ rc
rc=$?
expect_rc "the child that drops the result of the round mutant changed the test" \
    "$rc" 0
if [ "$rc" -eq 0 ]; then
	cc $CFLAGS -pthread -I"$W" -I"$SDK" -I"$T" "$SM"/api_test*.c "$SM/t_counters.c" \
	    -L"$O/lib" -lcuda -lthr -o "$SM/api_test" >"$SM/build.log" 2>&1
	rc=$?
	expect_rc "the child that drops the result of the round mutant builds" "$rc" 0
	[ "$rc" -eq 0 ] || sed -n '1,40p' "$SM/build.log"
	if [ "$rc" -eq 0 ]; then
		env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
		    CUDA_NATIVE_TEST_STRESS_DISTURB=1 "$SM/api_test" init-stress \
		    >"$SM/stress.out" 2>&1
		rc=$?
		if [ "$rc" -eq 0 ]; then
			ok "a child that drops the result of the round swallows the failure"
		else
			bad "a child that drops the result of the round swallows the failure (rc=$rc)"
			sed -n '1,20p' "$SM/stress.out"
		fi
	fi
fi


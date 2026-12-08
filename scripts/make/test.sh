#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# test.sh - the repository unit tests and the skip list.

# --- test -----------------------------------------------------------------

# test_skips: the tests that may skip themselves.  77 is the conventional
# skip status, but only a test that says it skipped may use it, and only
# one that is on this list: a test that exits 77 without saying why never
# ran its assertions, and that is a failure, not a skip.  A test that
# needs to skip is put on this list on purpose, so a new test cannot
# start hiding a failure behind a skip.
test_skips='abi_layout_test
cuda_native_fatbin_test
cuda_native_toolchain_test
gpu_access_racct_test
nvidia_console_stack_test
build_console_test
kernel_patches_platform_test'

# test_skip_ok NAME LOG: 0 when the test NAME may skip and its log says
# that it did.  The skip line is the test's own: "skip" or "skip:" at the
# start of a line, with the reason after it.
test_skip_ok() {
	_tso_n=$1
	_tso_l=$2
	printf '%s\n' "$test_skips" | grep -qx "$_tso_n" || return 1
	grep -qE '^skip([:[:space:]]|$)' "$_tso_l" 2>/dev/null || return 1
	return 0
}

do_test() {
	setup
	ensure_work
	_d=$WORK/logs/make-test
	rm -rf -- "$_d"
	mkdir -p -- "$_d"
	_fail=0
	_n=0
	for _t in "$repo"/tests/*_test.sh; do
		_b=$(basename "$_t" .sh)
		_n=$((_n + 1))
		# The exit status is what counts.  77 is the conventional skip
		# status (autotools), and it is a skip only for a test that says
		# so: a test that exits 77 without saying it skipped never ran
		# its assertions, and that is a failure.  The status is captured
		# with "|| _rc=$?" because set -e would stop the run at the first
		# non-zero test.
		_rc=0
		(cd "$repo" && sh "$_t") > "$_d/$_b.log" 2>&1 || _rc=$?
		case $_rc in
		0)
			printf 'ok    %s\n' "$_b"
			;;
		77)
			if test_skip_ok "$_b" "$_d/$_b.log"; then
				printf 'skip  %s\n' "$_b"
			else
				printf 'FAIL  %s (exit 77 without an approved skip: only a test on the test_skips list of scripts/make/test.sh may skip, and it has to print its own skip line; add %s to that list or make the test pass; log %s)\n' "$_b" "$_b" "$_d/$_b.log"
				_fail=$((_fail + 1))
			fi
			;;
		*)
			printf 'FAIL  %s (log %s)\n' "$_b" "$_d/$_b.log"
			_fail=$((_fail + 1))
			;;
		esac
	done
	note "test: $_n run, $_fail failed"
	[ "$_fail" = 0 ]
}

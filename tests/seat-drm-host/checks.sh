#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# checks.sh - the check helpers of run.sh (Track #2375).  Source it; it is not
# run on its own.  The caller sets $tmp (the directory with the built probe)
# and $node (the DRM node) before send is called.
#
#   send WHO COMMAND...   run the probe commands as WHO ("root" or a user name)
#                         and print one line, "ERRNO NEW_REFUSALS PROBE_EXIT":
#                         the errno of the last command ("-" when the probe
#                         printed none), how many "through DRM" refusal lines
#                         the module logged meanwhile, and the exit status of
#                         the probe.  It has no side effect on the caller's
#                         shell: the caller reads the three words (sendv).
#   sendv WHO COMMAND...  send, and set $e, $new_refusals and $probe_rc
#   notrun_check          true when the last probe exit says there was no
#                         display to work with
#   ok / bad / notrun     one result line each, and a count
#   report_summary        the summary line; the exit status of the run: 0 every
#                         check held, 1 one failed, 3 none failed but some did
#                         not run
#
# A check that needs a CRTC showing a framebuffer on a connected connector
# cannot run when no display is connected to the NVIDIA card.  That is not a
# failure of the seat check: it is reported as "not-run" with the reason.
# RUN_EXIT_INCOMPLETE is also the value of seat_drm_testboot_incomplete in
# tests/seat-drm-testboot/seat_drm_testboot (a test keeps the two equal).

# the module logs one refusal line a second at most for each request kind
: "${LOG_PERIOD:=2}"
# the probe's exit status for "no CRTC with a mode to work with"
PROBE_EXIT_NO_CRTC=4
NO_DISPLAY_REASON="no CRTC that shows a framebuffer on a connected connector (connect and wake a display on the NVIDIA card, then run again)"
# the exit status of a run that failed nothing and could not run every check
RUN_EXIT_INCOMPLETE=3

passed=0
failed=0
not_run=0
ok() { echo "ok   $1"; passed=$((passed + 1)); }
bad() { echo "FAIL $1"; failed=$((failed + 1)); }
notrun() { echo "not-run $1: $NO_DISPLAY_REASON"; not_run=$((not_run + 1)); }

refusals() { dmesg | grep -c 'refused for uid [0-9]* through DRM'; }

send() {
	_before=$(refusals)
	if [ "$1" = root ]; then
		_line=$("$tmp/probe" -n "$node" $2)
	else
		_line=$(su "$1" -c "$tmp/probe -n $node $2")
	fi
	_rc=$?
	sleep "$LOG_PERIOD"
	_errno=$(printf '%s\n' "$_line" | sed -n 's/.*"errno":\([0-9]*\).*/\1/p' | tail -1)
	printf '%s %s %s\n' "${_errno:--}" "$(($(refusals) - _before))" "$_rc"
}

sendv() {
	_sv=$(send "$@")
	set -- $_sv
	e=$1
	new_refusals=$2
	probe_rc=$3
}

notrun_check() { [ "${probe_rc:-0}" -eq "$PROBE_EXIT_NO_CRTC" ]; }

report_summary() {
	echo "DRM seat host run: $passed ok, $failed failed, $not_run not run"
	[ "$failed" -eq 0 ] || return 1
	[ "$not_run" -eq 0 ] || return "$RUN_EXIT_INCOMPLETE"
	return 0
}

#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# hostlog.sh - the host log window of a cell of tests/app-compat/run.sh: the lines the system log and the kernel
# message buffer gained while the cell ran, kept as host.log beside the cell, and what makes a cell that looked fine a
# harness error.  A compositor that dies by a signal after it printed "ready" leaves no trace in the program's own
# output, but the kernel and the seat daemon say so.  Sourced by run.sh (which defines the named values and -M);
# not a command.

# Whether the window is kept: a real run keeps it, a test run (the hooks) only when it names a log or a command
host_log_enabled() {
	[ -n "$host_log_cmd" ] || [ "$hooks" = 0 ] || [ -n "${APPC_HOST_LOG:-}" ]
}

host_log_lines() { # the lines of the log source: the command of -M, else the system log
	if [ -n "$host_log_cmd" ]; then sh -c "$host_log_cmd" 2> /dev/null; else cat "$HOST_LOG_FILE" 2> /dev/null; fi
}

host_log_mark() { # remember how long the log is when the cell starts
	host_log_enabled || return 0
	host_log_blind=
	if [ -z "$host_log_cmd" ] && [ ! -r "$HOST_LOG_FILE" ]; then host_log_blind="$HOST_LOG_FILE cannot be read (run as root, or name a log source with -M)"; fi
	host_log_before=$(host_log_lines | wc -l | tr -d ' ')
	host_dmesg_before=$(dmesg 2> /dev/null | wc -l | tr -d ' ')
}

host_log_window() { # FILE: the lines gained since the mark, from the log and the kernel buffer
	host_log_enabled || return 0
	{
		host_log_lines | tail -n +$((host_log_before + 1))
		[ -n "$host_log_cmd" ] || dmesg 2> /dev/null | tail -n +$((host_dmesg_before + 1))
	} > "$1"
}

host_log_problem() { # FILE PROGRAMS: the first line of the window that is a failure, nothing when it is clean
	[ -s "$1" ] || return 0
	_hl=$(grep -E -m 1 -e "$HOST_LOG_SEATD_ERROR" -e "$HOST_LOG_DRM_ERROR" -e "$HOST_LOG_PAM_FAILURE" "$1")
	for _hp in $(echo "$2" | tr , ' '); do
		[ -z "$_hl" ] || break
		# the kernel keeps the first COMM_CHARS_MAX characters of the name; a dot or a plus in it is literal
		_hp=$(printf '%s' "$_hp" | cut -c "1-$COMM_CHARS_MAX" | sed 's/[][\.*^$+?(){}|]/\\&/g')
		_hl=$(grep -E -m 1 -e "$HOST_LOG_SIGNAL_PREFIX$_hp$HOST_LOG_SIGNAL_SUFFIX" "$1")
	done
	printf '%s' "$_hl"
}

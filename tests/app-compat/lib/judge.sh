#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# checks.sh - how tests/app-compat/run.sh judges one cell: the proof of a refusal (the driver's own log line) and
# the pass signal of a row.  Sourced by run.sh (which defines the named values, is_num and refusal_cmd); not a command.

# ---- the proof of a refusal -------------------------------------------------------------------
# A cell is refused when the driver says so: the driver's module logs a line each time its seat check refuses, and
# the count of those lines grows during the cell.  Words in the output prove nothing: a harness failure (a
# chown, a compositor that did not start) can say "permission denied" as well.
refusal_count() { # prints the count of refusal lines logged so far; fails when the log cannot be read
	_rn=$(sh -c "$refusal_cmd" 2> /dev/null) || return "$STATUS_FALSE"
	_rn=$(printf '%s' "$_rn" | tr -d '[:space:]')
	is_num "$_rn" || return "$STATUS_FALSE"
	printf '%s\n' "$_rn"
}

# ---- the pass signal ----------------------------------------------------------------------------
signal_value=
signal_ok() { # KIND ARG OUTPUT WORKDIR: sets signal_value; 0 when the signal is there
	signal_value=
	case $1 in
	exit) return 0 ;;
	line)
		signal_value=$(grep -E -m 1 -e "$2" "$3" 2> /dev/null)
		[ -n "$signal_value" ]
		;;
	frames)
		_re=${2%:*}
		_min=${2##*:}
		signal_value=$(grep -E -c -e "$_re" "$3" 2> /dev/null)
		[ "${signal_value:-0}" -ge "$_min" ]
		;;
	shot)
		_f=$4/$2
		[ -s "$_f" ] || return "$STATUS_FALSE"
		signal_value=$(sha256 -q "$_f" 2> /dev/null)
		[ "$(tr -d '\000' < "$_f" | wc -c)" -gt "$SHOT_MIN_BYTES" ]
		;;
	*) return "$STATUS_FALSE" ;;
	esac
}


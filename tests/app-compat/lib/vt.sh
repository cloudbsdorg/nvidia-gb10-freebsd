#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# vt.sh - the virtual terminals of tests/app-compat: which one is active, which one is free, a switch that is waited
# for, and the console session helper.  A seat daemon puts the VT that is active when a client connects into process
# mode, and the X server wrapper reads the console off its standard input, so a cell has to run on a VT of its own
# that nobody else uses, as a session that owns it (tools/vtsession.c).  Windows are numbered from 1 as vidcontrol does
# (window 1 is ttyv0); the device name has the window number minus one as a hexadecimal digit.  Sourced by run.sh and
# lib/preflight.sh (which define the named values); not a command.

# vt_name WINDOW: the device name of a window, ttyv0 for window 1, ttyva for window 11
vt_name() {
	printf '%s%x\n' "$VT_TTY_PREFIX" $(($1 - 1))
}

# vt_window NAME: the window of a device name (ttyv0 or /dev/ttyv0 is 1); fails when it is not a terminal name
vt_window() {
	_vn=${1##*/}
	_vd=${_vn#"$VT_TTY_PREFIX"}
	case $_vn:$_vd in
	"$VT_TTY_PREFIX"*:[0-9a-f]) ;;
	*) return "$STATUS_FALSE" ;;
	esac
	echo $((0x$_vd + 1))
}

# vt_active: the window that is active now
vt_active() {
	_va=$(vidcontrol -i active < "$CONSOLE_TTY" 2> /dev/null) || return "$STATUS_FALSE"
	_va=$(printf '%s' "$_va" | tr -d '[:space:]')
	case $_va in '' | *[!0-9]*) return "$STATUS_FALSE" ;; esac
	printf '%s\n' "$_va"
}

# vt_holders WINDOW: "PID (COMMAND)" for every process that has the terminal open, one per line, nothing when it is free
vt_holders() {
	_vh=$(fuser "$VT_DEV_DIR/$(vt_name "$1")" 2> /dev/null | sed 's/^[^:]*://')
	for _w in $_vh; do
		_pid=${_w%%[!0-9]*}
		[ -n "$_pid" ] || continue
		printf '%s (%s)\n' "$_pid" "$(ps -o comm= -p "$_pid" 2> /dev/null)"
	done
}

# vt_free: the first window that is not the reserved one, is not the active one and has no process holding it, from the
# terminals that exist; fails with the reason on standard output when there is none
vt_free() {
	_active=$(vt_active) || { echo "the active VT cannot be read (vidcontrol -i active on $CONSOLE_TTY)"; return "$STATUS_FALSE"; }
	_seen=
	for _dev in "$VT_DEV_DIR/$VT_TTY_PREFIX"?; do
		[ -e "$_dev" ] || continue
		_win=$(vt_window "$_dev") || continue
		[ "$_win" -gt "$VT_RESERVED_WINDOW" ] || continue
		[ "$_win" -ne "$_active" ] || continue
		_h=$(vt_holders "$_win")
		if [ -z "$_h" ]; then
			echo "$_win"
			return 0
		fi
		_seen="$_seen $(vt_name "$_win"): $(printf '%s' "$_h" | head -n 1);"
	done
	echo "no free ttyvN (the first is never taken; held:${_seen:- nothing found})"
	return "$STATUS_FALSE"
}

# vt_switch_wait WINDOW: switch to the window and wait until it is the active one; fails, with the reason on standard
# output naming who holds the terminal that was active, when it never becomes active
vt_switch_wait() {
	_vsw_before=$(vt_active)
	vidcontrol -s "$1" < "$CONSOLE_TTY" > /dev/null 2>&1 || { echo "the switch to $(vt_name "$1") was refused (vidcontrol -s $1)"; return "$STATUS_FALSE"; }
	_vsw_t=0
	while [ "$_vsw_t" -lt "$VT_SWITCH_SECONDS" ]; do
		[ "$(vt_active)" = "$1" ] && return 0
		sleep 1
		_vsw_t=$((_vsw_t + 1))
	done
	[ "$(vt_active)" = "$1" ] && return 0
	_owner=$(vt_holders "${_vsw_before:-$1}" | head -n 1)
	echo "the switch to $(vt_name "$1") did not complete in $VT_SWITCH_SECONDS s: the active VT ${_vsw_before:-?} is held by ${_owner:-no process} and did not release"
	return "$STATUS_FALSE"
}

# vt_build_session DIR: build the console session helper into DIR; the path is in vt_session_bin, the reason in
# vt_session_error when it fails
vt_build_session() {
	vt_session_bin=$1/$VT_SESSION_NAME
	vt_session_error=
	if _e=$(cc -o "$vt_session_bin" "$HERE/$VT_SESSION_SOURCE" 2>&1); then return 0; fi
	vt_session_error="cannot build $VT_SESSION_SOURCE (cc): $_e"
	return "$STATUS_FALSE"
}

# vt_open WINDOW / vt_close: keep the terminal open for the whole run.  A window exists only while its terminal is open
# (a switch to a terminal nobody has open fails with "Invalid argument"), and the descriptor number is part of the
# redirection syntax, so these go through eval.
vt_open() {
	eval "exec $VT_HOLD_FD< \"\$VT_DEV_DIR/\$(vt_name \"\$1\")\""
}
vt_close() {
	eval "exec $VT_HOLD_FD<&-"
}

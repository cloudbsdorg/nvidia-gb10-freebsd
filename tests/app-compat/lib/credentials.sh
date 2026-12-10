#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# credentials.sh - the passwords the lock row types: the throwaway password of a test user, read from a file the
# operator made (root only, USER:PASSWORD lines), handed to one cell as a file only its identity can read.  The kit
# never stores, prints or generates a password.  Sourced by run.sh (which defines the named values and hooks);
# not a command.

credentials_file=${credentials_file:-$CREDENTIALS_FILE}

# credentials_problem FILE: why the file cannot be trusted, nothing when it can: it must be a regular file, owned by
# root (a test run: by the runner), with mode CREDENTIALS_MODE exactly (a password another user can read is not one)
credentials_problem() {
	[ -f "$1" ] || { echo "$1 is not a file"; return 0; }
	_cm=$(stat -f '%Lp' "$1" 2> /dev/null)
	[ "$_cm" = "$CREDENTIALS_MODE" ] || { echo "$1 has mode ${_cm:-unknown}, not $CREDENTIALS_MODE"; return 0; }
	_co=$(stat -f '%u' "$1" 2> /dev/null)
	_want=0
	[ "$hooks" = 0 ] || _want=$(id -u)
	[ "$_co" = "$_want" ] || { echo "$1 is owned by uid ${_co:-unknown}, not $_want"; return 0; }
	path_trust_problem "$(dirname "$1")"
}

# credential_for USER FILE: the line USER:PASSWORD of the file, nothing when there is none
credential_for() {
	awk -F: -v u="$1" '$1 == u { print; exit }' "$2" 2> /dev/null
}

# credential_place DIR LINE USER: DIR/credential holds LINE, mode 0600, owned by USER (root keeps it)
credential_place() {
	_cf=$1/$CREDENTIAL_NAME
	( umask 077; printf '%s\n' "$2" > "$_cf" ) || return "$STATUS_FALSE"
	chmod "$CREDENTIAL_FILE_MODE" "$_cf" || return "$STATUS_FALSE"
	[ "$3" = root ] || [ "$hooks" = 1 ] || chown "$3" "$_cf" || return "$STATUS_FALSE"
}

# preflight_check_lock_credential USER: the lock row needs the program that types, the credentials file and a line for the
# user of the run and for root.  Under the test hooks the check is skipped: the cells say what is missing.
preflight_check_lock_credential() { # USER
	if [ "${hooks:-0}" = 1 ]; then
		preflight_set "$REQ_LOCK_CREDENTIAL" "$PREFLIGHT_PRESENT" "not checked (test hooks)" "" "$lock_credential_fix"
		return 0
	fi
	_lc=
	command -v wtype > /dev/null 2>&1 || _lc="wtype is not installed"
	_lb=$(credentials_problem "$credentials_file")
	if [ -n "$_lb" ]; then
		_lc="${_lc:+$_lc; }$_lb"
	else
		for _lu in "${1:-}" root; do
			[ -n "$_lu" ] || continue
			[ -n "$(credential_for "$_lu" "$credentials_file")" ] || _lc="${_lc:+$_lc; }$credentials_file has no line $_lu:PASSWORD"
		done
	fi
	if [ -n "$_lc" ]; then
		preflight_set "$REQ_LOCK_CREDENTIAL" "$PREFLIGHT_MISSING" "" "$_lc" "$lock_credential_fix"
		return "$PREFLIGHT_FAILED"
	fi
	preflight_set "$REQ_LOCK_CREDENTIAL" "$PREFLIGHT_PRESENT" "wtype is there and $credentials_file has a line for ${1:-the user} and for root" "" "$lock_credential_fix"
}

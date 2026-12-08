#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# path-trust.sh - the one check of tests/app-compat that says whether a directory the run writes into, or reads a file
# from, can be trusted: the directory and every ancestor of it belong to root, to the runner or to the user who asked
# the runner to become root (DOAS_USER, SUDO_USER), and none is writable by group or others (a sticky directory, such as
# /var/tmp, excepted).  Another user who can write one of them could rename the directory after the check and put their
# own, with a symlink to a file the runner may write, in its place.  Run once, by run.sh on -o and by the preflight on the
# placement base; the steps trust what the runner made.  Sourced by run.sh and lib/preflight.sh (which define the named
# values); not a command.

# path_trust_problem PATH: why the path cannot be trusted, nothing when it can
path_trust_problem() {
	case $1 in
	/*) ;;
	*) echo "the path $1 is not an absolute path"; return 0 ;;
	esac
	_pt_me=$(id -un 2> /dev/null)
	# the physical path: a symlink in the way is followed, and the walk goes up from where it really is
	_pt=$(CDPATH= cd -- "$1" 2> /dev/null && pwd -P) || _pt=$1
	while :; do
		_pt_owner=$(stat -f '%Su' "$_pt" 2> /dev/null)
		case $_pt_owner in
		root | "$_pt_me") ;;
		*)
			if [ -z "$_pt_owner" ] || { [ "${DOAS_USER:-}" != "$_pt_owner" ] && [ "${SUDO_USER:-}" != "$_pt_owner" ]; }; then
				echo "$_pt is owned by ${_pt_owner:-another user}, not root, $_pt_me or the user who ran doas or sudo"
				return 0
			fi
			;;
		esac
		# the mode is read, not searched for: a stat that fails is a directory that cannot be trusted, not a clean one
		_pt_mode=$(stat -f '%p' "$_pt" 2> /dev/null)
		case $_pt_mode in '' | *[!0-7]*) echo "$_pt: its mode cannot be read"; return 0 ;; esac
		# the modes are octal text: a leading 0 makes the shell read them so
		if [ $((0$_pt_mode & 0$MODE_GROUP_WRITE | 0$_pt_mode & 0$MODE_OTHER_WRITE)) -ne 0 ] && [ $((0$_pt_mode & 0$MODE_STICKY)) -eq 0 ]; then
			echo "$_pt is writable by group or others"
			return 0
		fi
		[ "$_pt" = / ] && break
		_pt=$(dirname "$_pt")
	done
}

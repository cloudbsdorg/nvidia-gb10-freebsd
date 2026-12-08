#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# xwrapper.sh - the requirement xserver-wrapper of lib/preflight.sh: what Xwrapper.config says, and whether the
# directory where the runner places the generated configuration is safe.  Sourced by lib/preflight.sh after lib/prepare.sh, whose fix text and directory it reads (preflight.sh defines
# the requirements and the named values); not a command.

# a mode that is not defined would make find fail and the check pass: refuse to go on without them
: "${MODE_GROUP_WRITE:?lib/words.sh was not sourced}" "${MODE_OTHER_WRITE:?lib/words.sh was not sourced}"

# The X server wrapper: it must let a user that is not at the console run the server.  The file is
# read the way the wrapper reads it: a line of "key = value", the last line of a key wins, and the
# value has no quotes.
xwrapper_value() { # FILE KEY
	[ -r "$1" ] || return 0
	awk -v key="$2" '
		{ line = $0
		  sub(/^[ \t]+/, "", line)
		  sub(/[ \t\r]+$/, "", line) }
		line == "" || line ~ /^#/ { next }
		{
			i = index(line, "=")
			if (i == 0) next
			k = substr(line, 1, i - 1)
			v = substr(line, i + 1)
			sub(/[ \t]+$/, "", k)
			sub(/^[ \t]+/, "", v)
			sub(/[ \t\r]+$/, "", v)
			if (k == key) { last = v; seen = 1 }
		}
		END { if (seen) print last }
	' "$1"
}

# xorg_dir_problem DIR: empty when the runner can safely place the generated configuration there,
# else why not.  The directory must be owned by the runner (root for a run) and must not be writable
# by group or others: another user who can write it could replace the file between the placement and
# the server start, and the setuid wrapper would load a configuration that user chose.
xorg_dir_problem() { # DIR
	_dir=$1
	xorg_config_base_ok || { echo "is not one of the X server's search directories (/usr/local/etc/X11, /etc/X11), and this is not a test run"; return 0; }
	[ -d "$_dir" ] || { echo "is not there"; return 0; }
	_owner=$(stat -f '%Su' "$_dir" 2> /dev/null)
	_me=$(id -un 2> /dev/null)
	if [ "$_owner" != "$_me" ]; then
		echo "is owned by ${_owner:-another user}, not $_me"
		return 0
	fi
	# the base and its ancestors must be trusted too: another user who can write one of them can
	# rename the kit's directory after this check and replace it
	_p=$XORG_CONFIG_BASE
	case $_p in
	/*) ;;
	*) echo "the base $_p is not an absolute path"; return 0 ;;
	esac
	while :; do
		_powner=$(stat -f '%Su' "$_p" 2> /dev/null)
		if [ "$_powner" != "$_me" ] && [ "$_powner" != root ]; then
			echo "$_p is owned by ${_powner:-another user}, not $_me"
			return 0
		fi
		if [ -n "$(find "$_p" -maxdepth 0 \( -perm -$MODE_GROUP_WRITE -o -perm -$MODE_OTHER_WRITE \) 2> /dev/null)" ]; then
			echo "$_p is writable by group or others"
			return 0
		fi
		[ "$_p" = / ] && break
		_p=$(dirname "$_p")
	done
	if [ -n "$(find "$_dir" -maxdepth 0 \( -perm -$MODE_GROUP_WRITE -o -perm -$MODE_OTHER_WRITE \) 2> /dev/null)" ]; then
		echo "is writable by group or others, so another user could replace the generated configuration"
		return 0
	fi
	if [ ! -w "$_dir" ] || [ ! -x "$_dir" ]; then
		echo "is not writable and searchable by $_me"
		return 0
	fi
	return 0
}

preflight_check_xserver_wrapper() {
	# the kit replicates the stock behaviour: the default rule of the wrapper (no line, or the default word), so a
	# server started by a user at a physical console works and one started by anybody else is refused
	_allowed=$(xwrapper_value "$XWRAPPER_CONFIG" allowed_users)
	_rights=$(xwrapper_value "$XWRAPPER_CONFIG" needs_root_rights)
	case $_allowed in
	'' | "$XWRAPPER_ALLOWED_DEFAULT") ;;
	*)
		preflight_set "$REQ_XSERVER_WRAPPER" "$PREFLIGHT_MISSING" "" \
		    "$XWRAPPER_CONFIG says allowed_users = $_allowed: the kit replicates the default rule (users at a physical console), so the line has to go" \
		    "$xserver_wrapper_fix"
		return "$PREFLIGHT_FAILED"
		;;
	esac
	case $_rights in
	'' | "$XWRAPPER_RIGHTS_DEFAULT") ;;
	*)
		preflight_set "$REQ_XSERVER_WRAPPER" "$PREFLIGHT_MISSING" "" \
		    "$XWRAPPER_CONFIG says needs_root_rights = $_rights: the kit replicates the default (auto), so the line has to go" \
		    "$xserver_wrapper_fix"
		return "$PREFLIGHT_FAILED"
		;;
	esac
	# the runner places the generated configuration in this directory when it places at all: it must
	# be there, owned by the runner, and not writable by group or others, because the setuid wrapper
	# accepts only a path relative to the X server's search directory
	if xorg_config_placeable; then
		_problem=$(xorg_dir_problem "$_xorg_dir")
		if [ -n "$_problem" ]; then
			preflight_set "$REQ_XSERVER_WRAPPER" "$PREFLIGHT_MISSING" "" \
			    "$_xorg_dir $_problem (the generated X server configuration is placed there)" \
			    "$xserver_wrapper_fix"
			return "$PREFLIGHT_FAILED"
		fi
		preflight_set "$REQ_XSERVER_WRAPPER" "$PREFLIGHT_PRESENT" \
		    "$XWRAPPER_CONFIG keeps the default rule; $_xorg_dir is there and safe" "" "$xserver_wrapper_fix"
	elif [ "${hooks:-0}" = 1 ]; then
		preflight_set "$REQ_XSERVER_WRAPPER" "$PREFLIGHT_PRESENT" \
		    "$XWRAPPER_CONFIG keeps the default rule; the configuration stays in the run directory (test hooks)" "" "$xserver_wrapper_fix"
	else
		preflight_set "$REQ_XSERVER_WRAPPER" "$PREFLIGHT_MISSING" "" \
		    "the X server runs with elevated privileges and accepts only a configuration under $XORG_CONFIG_BASE, which only root can write: run the kit as root" \
		    "$xserver_wrapper_fix"
		return "$PREFLIGHT_FAILED"
	fi
	return 0
}

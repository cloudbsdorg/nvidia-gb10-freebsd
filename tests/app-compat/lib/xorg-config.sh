#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# xorg-config.sh - the generated X server configuration of tests/app-compat: its text, and where the
# runner puts it when the X server is started through the setuid wrapper.  The wrapper accepts only a
# -config path relative to the X server's search directories (/usr/local/etc/X11 and /etc/X11 on
# FreeBSD), so a root runner writes the file in a kit-owned directory under the first one and the
# step passes the relative name.  Sourced by run.sh, lib/preflight.sh and steps/with-xorg.sh (which set HERE, the
# kit directory); not a command.

set -u
[ -z "${XORG_CONFIG_SH_SOURCED:-}" ] || return 0
XORG_CONFIG_SH_SOURCED=1
. "$HERE/lib/words.sh"

# the X server's search directory on FreeBSD, and the kit's own directory under it
XORG_CONFIG_BASE=${APPC_XORG_CONFIG_BASE:-/usr/local/etc/X11}
XORG_CONFIG_SUBDIR=app-compat
XORG_CONFIG_RUN_ID_MAX=40	# characters of the run id in the file name
XORG_CONFIG_PROGRAM=Xorg	# the program whose row needs the X server's configuration
XORG_CONFIG_STEP=with-xorg.sh	# the step whose row needs it (its invocation is checked against the program)
XORG_CONFIG_FAILED=1		# the status of a helper that could not place the file
XORG_CONFIG_PLACED=0		# xorg_config_for_cell: the file is placed, or the step needs none
XORG_CONFIG_FALLBACK=1		# xorg_config_for_cell: not placed, and the identity may use its absolute path
XORG_CONFIG_REFUSED=2		# xorg_config_for_cell: not placed, and the cell must not run

# Whether the runner places the generated configuration.  Only root can write the X server's search
# directory; a run that names a placement base (the tests) places there even when it is not root.
# A runner that is neither keeps the step's absolute path in the run directory.
xorg_config_placeable() {
	[ "$(id -u)" = 0 ] || [ -n "${APPC_XORG_CONFIG_BASE:-}" ]
}

# the X server's search directories; a placement base outside them is a test hook (the fake server
# reads the same base), never a production setting
xorg_config_base_ok() {
	case $XORG_CONFIG_BASE in
	/usr/local/etc/X11 | /etc/X11) return 0 ;;
	esac
	[ "${APPC_TEST_HOOKS:-0}" = 1 ]
}

xorg_config_dir() {
	printf '%s/%s\n' "$XORG_CONFIG_BASE" "$XORG_CONFIG_SUBDIR"
}

xorg_config_text() {
	cat <<EOC
Section "Device"
	Identifier "$XORG_DRIVER"
	Driver "$XORG_DRIVER"
EndSection
Section "Screen"
	Identifier "screen"
	Device "$XORG_DRIVER"
EndSection
Section "ServerLayout"
	Identifier "layout"
	Screen "screen"
EndSection
EOC
}

# one path component of the file name: the matrix names are not trusted, so a slash or a space in a
# row or an identity must not make a directory or a second argument for the server
xorg_config_name() { # TEXT
	_name=$(printf '%s' "$1" | tr -c 'A-Za-z0-9._-' '_')
	printf '%s' "${_name:-_}"
}

xorg_config_relative() { # APP IDENTITY: the name relative to the X server's search directory
	printf '%s/%s.%s.%s.%s.conf\n' "$XORG_CONFIG_SUBDIR" "${xorg_run_id:-run}" \
	    "$(xorg_config_name "${xorg_run_token:-$$}")" "$(xorg_config_name "$1")" "$(xorg_config_name "$2")"
}

xorg_config_path() { # REL: the absolute path of a relative name
	printf '%s/%s\n' "$XORG_CONFIG_BASE" "$1"
}

# place the file: the caller reads xorg_config_rel (the relative name) when it succeeds, or
# xorg_config_error (why not) when it fails.  Both are set here, in the caller's shell, because a
# command substitution would keep them in a subshell and the caller could not report the reason.
# The text is written to a fresh temporary file (mktemp: mode 0600, a new inode), its mode is set,
# and it is renamed over the destination: a predictable destination that an attacker planted as a
# symlink or another user's file is replaced, never followed, and a partial write leaves no file.
xorg_config_prepare() { # APP IDENTITY
	xorg_config_rel=
	xorg_config_error=
	_xconf_rel=$(xorg_config_relative "$1" "$2")
	_xconf_dir=$(xorg_config_dir)
	_xconf_dest=$XORG_CONFIG_BASE/$_xconf_rel
	xorg_config_base_ok || { xorg_config_error="$XORG_CONFIG_BASE is not one of the X server's search directories (/usr/local/etc/X11, /etc/X11), and this is not a test run"; return "$XORG_CONFIG_FAILED"; }
	[ -d "$_xconf_dir" ] || { xorg_config_error="the directory $_xconf_dir is not there"; return "$XORG_CONFIG_FAILED"; }
	_xconf_tmp=$(mktemp "$_xconf_dir/.xorg-config.XXXXXX") || { xorg_config_error="cannot make a temporary file in $_xconf_dir"; return "$XORG_CONFIG_FAILED"; }
	if ! xorg_config_text > "$_xconf_tmp"; then
		rm -f "$_xconf_tmp"
		xorg_config_error="cannot write $_xconf_dest"
		return "$XORG_CONFIG_FAILED"
	fi
	if ! chmod "$CONF_MODE" "$_xconf_tmp"; then
		rm -f "$_xconf_tmp"
		xorg_config_error="cannot set the mode of $_xconf_dest"
		return "$XORG_CONFIG_FAILED"
	fi
	# a symlink to a directory would make mv move the file inside the target; remove the symlink
	# itself, and refuse a real directory at the destination
	if [ -L "$_xconf_dest" ]; then
		if ! rm -f "$_xconf_dest"; then
			rm -f "$_xconf_tmp"
			xorg_config_error="cannot remove the symlink at $_xconf_dest"
			return "$XORG_CONFIG_FAILED"
		fi
	fi
	if [ -d "$_xconf_dest" ]; then
		rm -f "$_xconf_tmp"
		xorg_config_error="$_xconf_dest is a directory"
		return "$XORG_CONFIG_FAILED"
	fi
	if ! mv -f "$_xconf_tmp" "$_xconf_dest"; then
		rm -f "$_xconf_tmp"
		xorg_config_error="cannot place $_xconf_dest"
		return "$XORG_CONFIG_FAILED"
	fi
	xorg_config_rel=$_xconf_rel
	return 0
}

xorg_config_remove() { # REL: remove the file; the kit's directory stays (the operator made it)
	[ -n "$1" ] || return 0
	rm -f "$XORG_CONFIG_BASE/$1"
}

# remove every placed configuration that is still pending (a removal that failed during a cell is
# retried here, on the way out)
xorg_config_cleanup() {
	[ -z "${xorg_config_pending:-}" ] || printf '%s\n' "$xorg_config_pending" | while IFS= read -r _rel; do
		[ -z "$_rel" ] || xorg_config_remove "$_rel" || echo "run.sh: the Xorg configuration $_rel still could not be removed" >&2
	done
	xorg_config_pending=
}

# xorg_config_for_cell APP IDENTITY NEEDS ROOT-IDENTITY: place the configuration for one cell.  NEEDS
# is 1 when the command runs the X server step.  Answers XORG_CONFIG_PLACED (xorg_config_rel is the
# relative name, or empty when the step needs none), XORG_CONFIG_FALLBACK (the root identity may use
# its absolute path; xorg_config_error says why) or XORG_CONFIG_REFUSED (the cell must not run).
xorg_config_for_cell() { # APP IDENTITY NEEDS ROOT-IDENTITY
	xorg_config_rel=
	xorg_config_error=
	[ "$3" = 1 ] || return "$XORG_CONFIG_PLACED"
	if ! xorg_config_placeable; then
		# the setuid wrapper accepts only a relative -config, and only root can publish one; only the
		# test hooks (a fake server, no wrapper) keep the step's absolute path
		[ "${hooks:-0}" = 1 ] && return "$XORG_CONFIG_PLACED"
		xorg_config_error="the X server runs with elevated privileges and accepts only a configuration under $XORG_CONFIG_BASE; run the kit as root (run.sh -p prints the preparation)"
		return "$XORG_CONFIG_REFUSED"
	fi
	if xorg_config_prepare "$1" "$2"; then
		return "$XORG_CONFIG_PLACED"
	fi
	[ "$2" != "$4" ] || return "$XORG_CONFIG_FALLBACK"
	return "$XORG_CONFIG_REFUSED"
}

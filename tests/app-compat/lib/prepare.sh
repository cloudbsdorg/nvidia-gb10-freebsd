#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# prepare.sh - what an operator does to make a host ready for tests/app-compat: the fix of every requirement of
# lib/preflight.sh, the report of the checks, and the recipe of run.sh -p.  The kit changes nothing; these are
# the commands it prints.  Sourced by lib/preflight.sh (which defines the requirements and the named values); not a
# command.

# shell_quote TEXT: the text as one single-quoted word, so a path from the environment cannot end
# the quotes of the printed recipe and add a command
shell_quote() {
	printf "'%s'" "$(printf '%s' "$1" | sed "s/'/'\\\\''/g")"
}

# the commands an operator runs: they do not depend on what the host has
drm_node_fix="kldload $DRM_FILE"
seatd_fix="pkg install -y seatd
sysrc $SEATD_ENABLE_VAR=YES
service $SEATD_SERVICE start"
video_group_fix="pw groupmod $VIDEO_GROUP -m USER"
free_vt_fix="# what holds the terminals: fuser /dev/ttyv*
# a display manager X server that runs although its service is off holds one: service sddm onestop
# or give the run a terminal nobody has open: -V ttyvN"
lock_credential_fix="pkg install -y wtype
echo 'PASSWORD' | pw usermod ${user:-USER} -h 0
install -d -m $CREDENTIALS_DIR_MODE $(shell_quote "$(dirname "$credentials_file")")
( umask 077; printf '%s\\n' '${user:-USER}:PASSWORD' 'root:ROOTPASSWORD' > $(shell_quote "$credentials_file") )
chown root:wheel $(shell_quote "$credentials_file")
chmod $CREDENTIALS_MODE $(shell_quote "$credentials_file")"
_xorg_dir=$(xorg_config_dir)
# install -d makes the directory when it is missing, chown and chmod fix one that is there with the
# wrong owner or mode; "$(id -un)" is expanded when the operator pastes the line into a root shell
xserver_wrapper_fix="install -d -m $XORG_DIR_MODE $(shell_quote "$_xorg_dir")
chown \"\$(id -un)\" $(shell_quote "$_xorg_dir")
chmod $XORG_DIR_MODE $(shell_quote "$_xorg_dir")
[ ! -e $(shell_quote "$XWRAPPER_CONFIG") ] || sed -i '' -e '/^[[:space:]]*allowed_users[[:space:]]*=/d' -e '/^[[:space:]]*needs_root_rights[[:space:]]*=/d' $(shell_quote "$XWRAPPER_CONFIG")"

# preflight_report: what the host has, what it does not have, and what that means for the rows.
preflight_report() {
	echo "app-compat preflight:"
	for _req in $PREFLIGHT_REQUIREMENTS; do
		_state=$(preflight_state "$_req")
		case $_state in
		"$PREFLIGHT_PRESENT")
			echo "  $_req: present: $(preflight_detail "$_req")"
			;;
		"$PREFLIGHT_MISSING")
			echo "  $_req: missing: $(preflight_reason "$_req")"
			echo "    fix (in order; skip what is done):"
			printf '%s\n' "$(preflight_fix "$_req")" | while IFS= read -r _line; do
				[ -n "$_line" ] || continue
				printf '      %s\n' "$_line"
			done
			;;
		*)
			_reason=$(preflight_reason "$_req")
			echo "  $_req: not checked${_reason:+: $_reason}"
			;;
		esac
	done
	if [ -n "$preflight_blocked_rows" ]; then
		echo "rows not run:"
		printf '%s\n' "$preflight_blocked_reasons" | while IFS= read -r _line; do
			[ -n "$_line" ] || continue
			printf '  %s\n' "$_line"
		done
	fi
	return 0
}

# preflight_prepare NAME: the commands an operator runs for one requirement.
preflight_prepare() { # NAME
	case $1 in
	"$REQ_DRM_NODE") echo "  the $GPU_VENDOR DRM node the rows run on" ;;
	"$REQ_SEATD") echo "  the seat: seatd, enabled and running" ;;
	"$REQ_VIDEO_GROUP") echo "  the user of the run in the $VIDEO_GROUP group" ;;
	"$REQ_XSERVER_WRAPPER") echo "  the X server wrapper: the default rule (a user at a physical console may run the server, nobody else)" ;;
	"$REQ_LOCK_CREDENTIAL") echo "  the lock row: wtype types the password of the test user into the lock screen; the passwords are in the credentials file" ;;
	"$REQ_FREE_VT") echo "  a virtual terminal of its own for the cells: not ttyv0, not the active one, no process has it open" ;;
	esac
	case $(preflight_state "$1") in
	"$PREFLIGHT_MISSING") echo "    needed on this host: yes" ;;
	"$PREFLIGHT_PRESENT") echo "    needed on this host: no" ;;
	*) echo "    needed on this host: unknown" ;;
	esac
	printf '%s\n' "$(preflight_fix "$1")" | while IFS= read -r _line; do
		[ -n "$_line" ] || continue
		printf '    %s\n' "$_line"
	done
	case "$(preflight_fix "$1")" in
	*USER*) echo "    (replace USER with the user of the run: -u USER)" ;;
	esac
	return 0
}

# prepare_stray_xserver: an X server started by a display manager whose service is off in rc.conf holds a VT and the
# display, so the cells cannot have them.  Found by ps (the X server's own command line names its VT and its
# authority file, whose directory is the display manager's); the fix is to stop the service.  Nothing is printed when no
# such server runs, or when the service is on (a desktop host: the operator knows).
prepare_stray_xserver() {
	ps -axww -o pid,command 2> /dev/null | while read -r _spid _scmd; do
		case $_scmd in
		*"/$XORG_CONFIG_PROGRAM "*" -auth "*) ;;
		*) continue ;;
		esac
		_svt=$(printf '%s\n' "$_scmd" | sed -n 's/.* \(vt[0-9][0-9]*\)\( .*\)\{0,1\}$/\1/p')
		_sdm=$(printf '%s\n' "$_scmd" | sed -n 's|.* -auth /var/run/\([a-z0-9]*\)/.*|\1|p')
		[ -n "$_svt" ] && [ -n "$_sdm" ] || continue
		case $(sysrc -n "${_sdm}_enable" 2> /dev/null) in YES | [Yy][Ee][Ss] | [Tt][Rr][Uu][Ee] | [Oo][Nn] | 1) continue ;; esac
		echo "  a display manager X server runs although its service is off: pid $_spid on $_svt ($_sdm)"
		echo "    service $_sdm onestop"
		echo
	done
}

# preflight_prepare_all: the commands an operator runs to prepare a test host.  The kit changes
# nothing: it only prints them.
preflight_prepare_all() {
	echo "app-compat: preparing a test host (the kit changes nothing; these are the commands)"
	echo "run them in a root shell: they change the system"
	echo
	prepare_stray_xserver
	preflight_prepare "$REQ_DRM_NODE"
	echo
	preflight_prepare "$REQ_SEATD"
	echo
	preflight_prepare "$REQ_VIDEO_GROUP"
	echo
	preflight_prepare "$REQ_XSERVER_WRAPPER"
	echo
	preflight_prepare "$REQ_FREE_VT"
	echo
	preflight_prepare "$REQ_LOCK_CREDENTIAL"
	return 0
}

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
_xorg_dir=$(xorg_config_dir)
# install -d makes the directory when it is missing, chown and chmod fix one that is there with the
# wrong owner or mode; "$(id -un)" is expanded when the operator pastes the line into a root shell
xserver_wrapper_fix="install -d -m $XORG_DIR_MODE $(shell_quote "$_xorg_dir")
chown \"\$(id -un)\" $(shell_quote "$_xorg_dir")
chmod $XORG_DIR_MODE $(shell_quote "$_xorg_dir")
touch $(shell_quote "$XWRAPPER_CONFIG")
sed -i '' -e '/^[[:space:]]*allowed_users[[:space:]]*=/d' -e '/^[[:space:]]*needs_root_rights[[:space:]]*=/d' $(shell_quote "$XWRAPPER_CONFIG")
printf '%s\n' 'allowed_users = $XWRAPPER_ALLOWED_USERS' 'needs_root_rights = $XWRAPPER_NEEDS_ROOT_RIGHTS' >> $(shell_quote "$XWRAPPER_CONFIG")"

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
	"$REQ_XSERVER_WRAPPER") echo "  the X server wrapper: a user that is not at the console may run the server" ;;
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

# preflight_prepare_all: the commands an operator runs to prepare a test host.  The kit changes
# nothing: it only prints them.
preflight_prepare_all() {
	echo "app-compat: preparing a test host (the kit changes nothing; these are the commands)"
	echo "run them in a root shell: they change the system"
	echo
	preflight_prepare "$REQ_DRM_NODE"
	echo
	preflight_prepare "$REQ_SEATD"
	echo
	preflight_prepare "$REQ_VIDEO_GROUP"
	echo
	preflight_prepare "$REQ_XSERVER_WRAPPER"
	echo
	preflight_prepare "$REQ_FREE_VT"
	return 0
}

#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# preflight.sh - what a run of the application compatibility matrix needs of the host, before the
# first cell runs.  Sourced by run.sh; not a command.
#
# A run records a cell for every application and identity.  A host that cannot run a row must not
# turn that row into a harness error: the row is not run, and the reason (with the fix) is printed.
# The requirements of a run are:
#
#   drm-node        the NVIDIA DRM node: the card the kernel names nvidia-drm (steps/find-drm-node.sh)
#   seatd           the seat: seatd, enabled and running (a Wayland compositor opens the seat)
#   video-group     the user of the run is in the video group (every row runs as that user)
#   xserver-wrapper the X server wrapper lets a user that is not at the console run the server
#
# Every row needs the DRM node and the video group; a row that names a Wayland compositor (sway) in
# its program column needs the seat; a row that names an X server (Xorg) needs the wrapper.  The rows
# that cannot run are named, and the reason says what to do about it.
#
# HERE is the kit directory; the caller sets it (run.sh does, and so does a test that sources this
# file).

set -u
LC_ALL=C
export LC_ALL

HERE=${HERE:-$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)}
TAB=${TAB:-$(printf '\t')}
. "$HERE/xorg-config.sh"

# ---- the named values ----------------------------------------------------------------------------
# the state of a requirement
PREFLIGHT_PRESENT=present
PREFLIGHT_MISSING=missing
PREFLIGHT_UNKNOWN=unknown
# the status of a check that is not satisfied (the checks answer a status, not a state)
PREFLIGHT_FAILED=1
# the requirements of a run
REQ_DRM_NODE=drm-node
REQ_SEATD=seatd
REQ_VIDEO_GROUP=video-group
REQ_XSERVER_WRAPPER=xserver-wrapper
PREFLIGHT_REQUIREMENTS="$REQ_DRM_NODE $REQ_SEATD $REQ_VIDEO_GROUP $REQ_XSERVER_WRAPPER"
# the host facts the checks read
XWRAPPER_CONFIG=${APPC_XWRAPPER_CONFIG:-/usr/local/etc/X11/Xwrapper.config}
XWRAPPER_ALLOWED_USERS=anybody
XWRAPPER_NEEDS_ROOT_RIGHTS=auto
SEATD_ENABLE_VAR=seatd_enable
SEATD_SERVICE=seatd
VIDEO_GROUP=video
# the programs that bring a requirement: a row declares them in its program column
WAYLAND_PROGRAM=sway
WAYLAND_STEP=with-sway.sh
XSERVER_PROGRAM=$XORG_CONFIG_PROGRAM

# step_in_command COMMAND STEP: whether the command runs the step as a path ending in /steps/STEP.
# A mention of the name in an argument (echo with-xorg.sh) is not the step.
step_in_command() { # COMMAND STEP
	_cmd=$1
	_step=$2
	set -- $_cmd
	for _w in "$@"; do
		_w=${_w#\"}
		_w=${_w%\"}
		_w=${_w#\'}
		_w=${_w%\'}
		case $_w in */steps/"$_step") return 0 ;; esac
	done
	return "$PREFLIGHT_FAILED"
}

# shell_quote TEXT: the text as one single-quoted word, so a path from the environment cannot end
# the quotes of the printed recipe and add a command
shell_quote() {
	printf "'%s'" "$(printf '%s' "$1" | sed "s/'/'\\\\''/g")"
}

# the commands an operator runs: they do not depend on what the host has
drm_node_fix="kldload nvidia-drm"
seatd_fix="pkg install -y seatd
sysrc $SEATD_ENABLE_VAR=YES
service $SEATD_SERVICE start"
video_group_fix="pw groupmod $VIDEO_GROUP -m USER"
_xorg_dir=$(xorg_config_dir)
# install -d makes the directory when it is missing, chown and chmod fix one that is there with the
# wrong owner or mode; "$(id -un)" is expanded when the operator pastes the line into a root shell
xserver_wrapper_fix="install -d -m 0755 $(shell_quote "$_xorg_dir")
chown \"\$(id -un)\" $(shell_quote "$_xorg_dir")
chmod 0755 $(shell_quote "$_xorg_dir")
touch $(shell_quote "$XWRAPPER_CONFIG")
sed -i '' -e '/^[[:space:]]*allowed_users[[:space:]]*=/d' -e '/^[[:space:]]*needs_root_rights[[:space:]]*=/d' $(shell_quote "$XWRAPPER_CONFIG")
printf '%s\n' 'allowed_users = $XWRAPPER_ALLOWED_USERS' 'needs_root_rights = $XWRAPPER_NEEDS_ROOT_RIGHTS' >> $(shell_quote "$XWRAPPER_CONFIG")"

# ---- one requirement -----------------------------------------------------------------------------
# Every requirement has a state, a detail (what the host has), a reason (why it is missing) and a
# fix (the command that makes it right).  The state of a requirement that was not checked is
# unknown: the run cannot say anything about it.
preflight_state() { # NAME
	case $1 in
	"$REQ_DRM_NODE") echo "$drm_node_state" ;;
	"$REQ_SEATD") echo "$seatd_state" ;;
	"$REQ_VIDEO_GROUP") echo "$video_group_state" ;;
	"$REQ_XSERVER_WRAPPER") echo "$xserver_wrapper_state" ;;
	*) echo "$PREFLIGHT_UNKNOWN" ;;
	esac
}

preflight_detail() { # NAME
	case $1 in
	"$REQ_DRM_NODE") echo "$drm_node_detail" ;;
	"$REQ_SEATD") echo "$seatd_detail" ;;
	"$REQ_VIDEO_GROUP") echo "$video_group_detail" ;;
	"$REQ_XSERVER_WRAPPER") echo "$xserver_wrapper_detail" ;;
	esac
}

preflight_reason() { # NAME
	case $1 in
	"$REQ_DRM_NODE") echo "$drm_node_reason" ;;
	"$REQ_SEATD") echo "$seatd_reason" ;;
	"$REQ_VIDEO_GROUP") echo "$video_group_reason" ;;
	"$REQ_XSERVER_WRAPPER") echo "$xserver_wrapper_reason" ;;
	esac
}

preflight_fix() { # NAME
	case $1 in
	"$REQ_DRM_NODE") echo "$drm_node_fix" ;;
	"$REQ_SEATD") echo "$seatd_fix" ;;
	"$REQ_VIDEO_GROUP") echo "$video_group_fix" ;;
	"$REQ_XSERVER_WRAPPER") echo "$xserver_wrapper_fix" ;;
	esac
}

preflight_set() { # NAME STATE DETAIL REASON FIX
	case $1 in
	"$REQ_DRM_NODE")
		drm_node_state=$2
		drm_node_detail=$3
		drm_node_reason=$4
		drm_node_fix=$5
		;;
	"$REQ_SEATD")
		seatd_state=$2
		seatd_detail=$3
		seatd_reason=$4
		seatd_fix=$5
		;;
	"$REQ_VIDEO_GROUP")
		video_group_state=$2
		video_group_detail=$3
		video_group_reason=$4
		video_group_fix=$5
		;;
	"$REQ_XSERVER_WRAPPER")
		xserver_wrapper_state=$2
		xserver_wrapper_detail=$3
		xserver_wrapper_reason=$4
		xserver_wrapper_fix=$5
		;;
	esac
}

# ---- the checks ----------------------------------------------------------------------------------
# The DRM node: the card the kernel names nvidia-drm.  The node the run was given is used as it is;
# without one the step finds the card.  The node is kept for the rows (APPC_DRM_NODE).
preflight_check_drm_node() { # NODE
	_node=$1
	if [ -n "$_node" ]; then
		if [ -e "$_node" ]; then
			preflight_set "$REQ_DRM_NODE" "$PREFLIGHT_PRESENT" "$_node" "" "$drm_node_fix"
			drm_node=$_node
			return 0
		fi
		preflight_set "$REQ_DRM_NODE" "$PREFLIGHT_MISSING" "" \
		    "the DRM node $_node that the run was given is not on this host: omit -d to let the step find the node, or give the run the node it prints" \
		    "$drm_node_fix"
		return "$PREFLIGHT_FAILED"
	fi
	if _found=$(sh "$HERE/steps/find-drm-node.sh" 2>&1); then
		drm_node=$_found
		preflight_set "$REQ_DRM_NODE" "$PREFLIGHT_PRESENT" "$_found" "" "$drm_node_fix"
		return 0
	fi
	preflight_set "$REQ_DRM_NODE" "$PREFLIGHT_MISSING" "" "$_found" "$drm_node_fix"
	return "$PREFLIGHT_FAILED"
}

# The seat: seatd, enabled and running.  A Wayland compositor opens the seat through it.
preflight_check_seatd() {
	_enabled=$(sysrc -n "$SEATD_ENABLE_VAR" 2> /dev/null)
	case $_enabled in
	YES | [Yy][Ee][Ss] | [Tt][Rr][Uu][Ee] | [Oo][Nn] | 1) ;;
	*)
		preflight_set "$REQ_SEATD" "$PREFLIGHT_MISSING" "" \
		    "seatd is not enabled ($SEATD_ENABLE_VAR is ${_enabled:-not set})" "$seatd_fix"
		return "$PREFLIGHT_FAILED"
		;;
	esac
	if service "$SEATD_SERVICE" status > /dev/null 2>&1; then
		preflight_set "$REQ_SEATD" "$PREFLIGHT_PRESENT" "seatd is enabled and running" "" "$seatd_fix"
		return 0
	fi
	preflight_set "$REQ_SEATD" "$PREFLIGHT_MISSING" "" "seatd is enabled but is not running" "$seatd_fix"
	return "$PREFLIGHT_FAILED"
}

# The video group: the user of the run must be in it; every row runs as that user.
preflight_check_video_group() { # USER
	_user=$1
	if [ -z "$_user" ]; then
		preflight_set "$REQ_VIDEO_GROUP" "$PREFLIGHT_UNKNOWN" "" \
		    "the run has no user (-u), so the $VIDEO_GROUP group cannot be checked" "$video_group_fix"
		return "$PREFLIGHT_FAILED"
	fi
	if ! _groups=$(id -Gn "$_user" 2> /dev/null); then
		preflight_set "$REQ_VIDEO_GROUP" "$PREFLIGHT_MISSING" "" \
		    "the user $_user is not on this host" "$video_group_fix"
		return "$PREFLIGHT_FAILED"
	fi
	if printf '%s\n' "$_groups" | tr ' ' '\n' | grep -qx "$VIDEO_GROUP"; then
		preflight_set "$REQ_VIDEO_GROUP" "$PREFLIGHT_PRESENT" \
		    "the user of the run is in the $VIDEO_GROUP group" "" "$video_group_fix"
		return 0
	fi
	preflight_set "$REQ_VIDEO_GROUP" "$PREFLIGHT_MISSING" "" \
	    "the user of the run ($_user) is not in the $VIDEO_GROUP group" \
	    "$video_group_fix"
	return "$PREFLIGHT_FAILED"
}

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
		if [ -n "$(find "$_p" -maxdepth 0 \( -perm -0020 -o -perm -0002 \) 2> /dev/null)" ]; then
			echo "$_p is writable by group or others"
			return 0
		fi
		[ "$_p" = / ] && break
		_p=$(dirname "$_p")
	done
	if [ -n "$(find "$_dir" -maxdepth 0 \( -perm -0020 -o -perm -0002 \) 2> /dev/null)" ]; then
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
	if [ ! -r "$XWRAPPER_CONFIG" ]; then
		preflight_set "$REQ_XSERVER_WRAPPER" "$PREFLIGHT_MISSING" "" \
		    "$XWRAPPER_CONFIG is not there" "$xserver_wrapper_fix"
		return "$PREFLIGHT_FAILED"
	fi
	_allowed=$(xwrapper_value "$XWRAPPER_CONFIG" allowed_users)
	_rights=$(xwrapper_value "$XWRAPPER_CONFIG" needs_root_rights)
	if [ "$_allowed" != "$XWRAPPER_ALLOWED_USERS" ]; then
		preflight_set "$REQ_XSERVER_WRAPPER" "$PREFLIGHT_MISSING" "" \
		    "$XWRAPPER_CONFIG does not set allowed_users = $XWRAPPER_ALLOWED_USERS (it says ${_allowed:-nothing})" \
		    "$xserver_wrapper_fix"
		return "$PREFLIGHT_FAILED"
	fi
	if [ "$_rights" != "$XWRAPPER_NEEDS_ROOT_RIGHTS" ]; then
		preflight_set "$REQ_XSERVER_WRAPPER" "$PREFLIGHT_MISSING" "" \
		    "$XWRAPPER_CONFIG does not set needs_root_rights = $XWRAPPER_NEEDS_ROOT_RIGHTS (it says ${_rights:-nothing})" \
		    "$xserver_wrapper_fix"
		return "$PREFLIGHT_FAILED"
	fi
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
		    "$XWRAPPER_CONFIG allows $XWRAPPER_ALLOWED_USERS; $_xorg_dir is there and safe" "" "$xserver_wrapper_fix"
	elif [ "${hooks:-0}" = 1 ]; then
		preflight_set "$REQ_XSERVER_WRAPPER" "$PREFLIGHT_PRESENT" \
		    "$XWRAPPER_CONFIG allows $XWRAPPER_ALLOWED_USERS; the configuration stays in the run directory (test hooks)" "" "$xserver_wrapper_fix"
	else
		preflight_set "$REQ_XSERVER_WRAPPER" "$PREFLIGHT_MISSING" "" \
		    "the X server runs with elevated privileges and accepts only a configuration under $XORG_CONFIG_BASE, which only root can write: run the kit as root" \
		    "$xserver_wrapper_fix"
		return "$PREFLIGHT_FAILED"
	fi
	return 0
}

# ---- the run ------------------------------------------------------------------------------------
# preflight_check USER NODE ROWS: check every requirement, and name the rows that cannot run.
preflight_check() { # USER NODE ROWS [WANTED]
	_user=$1
	_node=$2
	_rows=$3
	_wanted=${4:-}
	preflight_set "$REQ_DRM_NODE" "$PREFLIGHT_UNKNOWN" "" "" "$drm_node_fix"
	preflight_set "$REQ_SEATD" "$PREFLIGHT_UNKNOWN" "" "" "$seatd_fix"
	preflight_set "$REQ_VIDEO_GROUP" "$PREFLIGHT_UNKNOWN" "" "" "$video_group_fix"
	preflight_set "$REQ_XSERVER_WRAPPER" "$PREFLIGHT_UNKNOWN" "" "" "$xserver_wrapper_fix"
	preflight_blocked_rows=
	preflight_blocked_reasons=
	# the video group fix names the user of the run
	video_group_fix="pw groupmod $VIDEO_GROUP -m ${_user:-USER}"
	if [ "${hooks:-0}" = 1 ] && [ "${APPC_PREFLIGHT_CHECKS:-0}" != 1 ]; then
		# the tests fake the host: the checks of the real host are skipped
		return 0
	fi
	preflight_check_drm_node "$_node"
	preflight_check_seatd
	preflight_check_video_group "$_user"
	preflight_check_xserver_wrapper
	preflight_rows_blocked "$_rows" "$_wanted"
	return 0
}

# preflight_rows_blocked ROWS WANTED: the rows that must not run, and why.  WANTED is the names of
# the rows the run asks for (-r), empty when it asks for all of them.
preflight_rows_blocked() { # ROWS WANTED
	_rows=$1
	_wanted=$2
	[ -n "$_rows" ] || return 0
	while IFS=$TAB read -r _name _pkgs _progs _ex _cmd _kind _arg _es _eu _er _note; do
		[ -n "$_name" ] || continue
		if [ -n "$_wanted" ]; then
			case ",$_wanted," in
			*",$_name,"*) ;;
			*) continue ;;
			esac
		fi
		_reason=
		# a row that runs the step must declare the program the step needs, or its requirement is
		# never checked (the program column is the declaration; a mention is not an invocation)
		if step_in_command "$_cmd" "$XORG_CONFIG_STEP"; then
			case ",$_progs," in
			*",$XSERVER_PROGRAM,"*) ;;
			*) _reason="the row runs $XORG_CONFIG_STEP but does not declare $XSERVER_PROGRAM in its program column" ;;
			esac
		fi
		if step_in_command "$_cmd" "$WAYLAND_STEP"; then
			case ",$_progs," in
			*",$WAYLAND_PROGRAM,"*) ;;
			*) _reason="${_reason:+$_reason; }the row runs $WAYLAND_STEP but does not declare $WAYLAND_PROGRAM in its program column" ;;
			esac
		fi
		for _req in $PREFLIGHT_REQUIREMENTS; do
			case $_req in
			"$REQ_SEATD")
				case ",$_progs," in *",$WAYLAND_PROGRAM,"*) ;; *) continue ;; esac
				;;
			"$REQ_XSERVER_WRAPPER")
				case ",$_progs," in *",$XSERVER_PROGRAM,"*) ;; *) continue ;; esac
				;;
			esac
			[ "$(preflight_state "$_req")" = "$PREFLIGHT_MISSING" ] || continue
			if [ -n "$_reason" ]; then _reason="$_reason; "; fi
			_reason="$_reason$_req: $(preflight_reason "$_req")"
		done
		if [ -n "$_reason" ]; then
			preflight_blocked_rows="$preflight_blocked_rows $_name"
			preflight_blocked_reasons="$preflight_blocked_reasons$_name: not run: $_reason
"
		fi
	done << EOF
$_rows
EOF
	return 0
}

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
	"$REQ_DRM_NODE") echo "  the NVIDIA DRM node the rows run on" ;;
	"$REQ_SEATD") echo "  the seat: seatd, enabled and running" ;;
	"$REQ_VIDEO_GROUP") echo "  the user of the run in the $VIDEO_GROUP group" ;;
	"$REQ_XSERVER_WRAPPER") echo "  the X server wrapper: a user that is not at the console may run the server" ;;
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
	return 0
}

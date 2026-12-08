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
#   drm-node        the DRM node of the card under test: the card the kernel names $DRM_FILE (steps/find-drm-node.sh)
#   seatd           the seat: seatd, enabled and running (a Wayland compositor opens the seat)
#   video-group     the user of the run is in the video group (every row runs as that user)
#   xserver-wrapper the X server wrapper lets a user that is not at the console run the server
#
# Every row needs the DRM node and the video group; a row that names a Wayland compositor (sway, wayfire) in
# its program column needs the seat; a row that names an X server (Xorg) needs the wrapper.  The rows
# that cannot run are named, and the reason says what to do about it.
#
# HERE is the kit directory; the caller sets it (run.sh does, and so does a test that sources this
# file).

set -u
LC_ALL=C
export LC_ALL

HERE=${HERE:?the caller sets HERE, the kit directory}
TAB=${TAB:-$(printf '\t')}
. "$HERE/lib/xorg-config.sh"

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
REQ_FREE_VT=free-vt
REQ_LOCK_CREDENTIAL=lock-credential
PREFLIGHT_REQUIREMENTS="$REQ_DRM_NODE $REQ_SEATD $REQ_VIDEO_GROUP $REQ_XSERVER_WRAPPER $REQ_FREE_VT $REQ_LOCK_CREDENTIAL"
# the host facts the checks read
XWRAPPER_CONFIG=${APPC_XWRAPPER_CONFIG:-/usr/local/etc/X11/Xwrapper.config}
XWRAPPER_ALLOWED_DEFAULT=console	# allowed_users: the default of Xwrapper.config(5), users at a physical console
XWRAPPER_RIGHTS_DEFAULT=auto	# needs_root_rights: the default
SEATD_ENABLE_VAR=seatd_enable
SEATD_SERVICE=seatd
VIDEO_GROUP=video
# the programs that bring a requirement: a row declares them in its program column
# the Wayland compositors a row may run, each as PROGRAM:STEP (the step that runs it)
WAYLAND_COMPOSITORS="sway:with-sway.sh wayfire:with-wayfire.sh"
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

# names_compositor PROGRAMS: whether the comma separated program column names a Wayland compositor
names_compositor() { # PROGRAMS
	for _c in $WAYLAND_COMPOSITORS; do
		case ",$1," in *",${_c%%:*},"*) return 0 ;; esac
	done
	return "$PREFLIGHT_FAILED"
}

. "$HERE/lib/path-trust.sh"
. "$HERE/lib/vt.sh"
. "$HERE/lib/credentials.sh"
. "$HERE/lib/prepare.sh"
. "$HERE/lib/xwrapper.sh"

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
	"$REQ_FREE_VT") echo "$free_vt_state" ;;
	"$REQ_LOCK_CREDENTIAL") echo "$lock_credential_state" ;;
	*) echo "$PREFLIGHT_UNKNOWN" ;;
	esac
}

preflight_detail() { # NAME
	case $1 in
	"$REQ_DRM_NODE") echo "$drm_node_detail" ;;
	"$REQ_SEATD") echo "$seatd_detail" ;;
	"$REQ_VIDEO_GROUP") echo "$video_group_detail" ;;
	"$REQ_XSERVER_WRAPPER") echo "$xserver_wrapper_detail" ;;
	"$REQ_FREE_VT") echo "$free_vt_detail" ;;
	"$REQ_LOCK_CREDENTIAL") echo "$lock_credential_detail" ;;
	esac
}

preflight_reason() { # NAME
	case $1 in
	"$REQ_DRM_NODE") echo "$drm_node_reason" ;;
	"$REQ_SEATD") echo "$seatd_reason" ;;
	"$REQ_VIDEO_GROUP") echo "$video_group_reason" ;;
	"$REQ_XSERVER_WRAPPER") echo "$xserver_wrapper_reason" ;;
	"$REQ_FREE_VT") echo "$free_vt_reason" ;;
	"$REQ_LOCK_CREDENTIAL") echo "$lock_credential_reason" ;;
	esac
}

preflight_fix() { # NAME
	case $1 in
	"$REQ_DRM_NODE") echo "$drm_node_fix" ;;
	"$REQ_SEATD") echo "$seatd_fix" ;;
	"$REQ_VIDEO_GROUP") echo "$video_group_fix" ;;
	"$REQ_XSERVER_WRAPPER") echo "$xserver_wrapper_fix" ;;
	"$REQ_FREE_VT") echo "$free_vt_fix" ;;
	"$REQ_LOCK_CREDENTIAL") echo "$lock_credential_fix" ;;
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
	"$REQ_FREE_VT")
		free_vt_state=$2
		free_vt_detail=$3
		free_vt_reason=$4
		free_vt_fix=$5
		;;
	"$REQ_LOCK_CREDENTIAL")
		lock_credential_state=$2
		lock_credential_detail=$3
		lock_credential_reason=$4
		lock_credential_fix=$5
		;;
	esac
}

# ---- the checks ----------------------------------------------------------------------------------
# The DRM node: the card the kernel names after the DRM module (DRM_FILE).  The node the run was given is used as it is;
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

# A free VT: the cells of a Wayland or X server row run on a terminal of their own, as a console session (lib/vt.sh).
# The wanted terminal is the one of -V; without it the first free one.  Under the test hooks the check is skipped
# unless APPC_VT_CHECKS=1 (the tests fake the console).
preflight_check_free_vt() { # WANTED: a terminal name (ttyv9) or empty
	_want=$1
	if [ "${hooks:-0}" = 1 ] && [ "${APPC_VT_CHECKS:-0}" != 1 ]; then
		preflight_set "$REQ_FREE_VT" "$PREFLIGHT_PRESENT" "not checked (test hooks)" "" "$free_vt_fix"
		return 0
	fi
	kit_vt_window=
	if [ -n "$_want" ]; then
		if ! _w=$(vt_window "$_want") || [ ! -e "$VT_DEV_DIR/$(vt_name "$_w")" ] || [ "$_w" -le "$VT_RESERVED_WINDOW" ]; then
			preflight_set "$REQ_FREE_VT" "$PREFLIGHT_MISSING" "" "-V $_want is not a terminal that can be used (ttyv1 and up, one that exists)" "$free_vt_fix"
			return "$PREFLIGHT_FAILED"
		fi
		_h=$(vt_holders "$_w" | head -n 1)
		_a=$(vt_active) || _a=
		if [ -n "$_h" ] || [ "$_a" = "$_w" ]; then
			preflight_set "$REQ_FREE_VT" "$PREFLIGHT_MISSING" "" "-V $_want is in use: ${_h:-it is the active VT}" "$free_vt_fix"
			return "$PREFLIGHT_FAILED"
		fi
		kit_vt_window=$_w
	elif ! kit_vt_window=$(vt_free); then
		_why=$kit_vt_window
		kit_vt_window=
		preflight_set "$REQ_FREE_VT" "$PREFLIGHT_MISSING" "" "$_why" "$free_vt_fix"
		return "$PREFLIGHT_FAILED"
	fi
	if [ -z "${APPC_VTSESSION:-}" ] && ! command -v cc > /dev/null 2>&1; then
		kit_vt_window=
		preflight_set "$REQ_FREE_VT" "$PREFLIGHT_MISSING" "" "cc is needed to build $VT_SESSION_SOURCE (the console session helper)" "$free_vt_fix"
		return "$PREFLIGHT_FAILED"
	fi
	preflight_set "$REQ_FREE_VT" "$PREFLIGHT_PRESENT" "$(vt_name "$kit_vt_window") is free; the console is on $(vt_name "$(vt_active)")" "" "$free_vt_fix"
	return 0
}

# ---- the run ------------------------------------------------------------------------------------
# preflight_check USER NODE ROWS [WANTED]: check every requirement, and name the rows that cannot run.
preflight_check() { # USER NODE ROWS [WANTED]
	vt_wanted=${vt_option:-}
	kit_vt_window=
	_user=$1
	_node=$2
	_rows=$3
	_wanted=${4:-}
	preflight_set "$REQ_DRM_NODE" "$PREFLIGHT_UNKNOWN" "" "" "$drm_node_fix"
	preflight_set "$REQ_SEATD" "$PREFLIGHT_UNKNOWN" "" "" "$seatd_fix"
	preflight_set "$REQ_VIDEO_GROUP" "$PREFLIGHT_UNKNOWN" "" "" "$video_group_fix"
	preflight_set "$REQ_XSERVER_WRAPPER" "$PREFLIGHT_UNKNOWN" "" "" "$xserver_wrapper_fix"
	preflight_set "$REQ_FREE_VT" "$PREFLIGHT_UNKNOWN" "" "" "$free_vt_fix"
	preflight_set "$REQ_LOCK_CREDENTIAL" "$PREFLIGHT_UNKNOWN" "" "" "$lock_credential_fix"
	preflight_blocked_rows=
	preflight_blocked_reasons=
	# the video group fix names the user of the run
	video_group_fix="pw groupmod $VIDEO_GROUP -m ${_user:-USER}"
	if [ "${hooks:-0}" = 1 ] && [ "${APPC_PREFLIGHT_CHECKS:-0}" != 1 ]; then
		# the tests fake the host: the checks of the real host are skipped, except the VT one when the test asks (it fakes the console)
		if [ "${APPC_VT_CHECKS:-0}" = 1 ]; then
			preflight_check_free_vt "$vt_wanted"
			preflight_rows_blocked "$_rows" "$_wanted"
		fi
		return 0
	fi
	preflight_check_drm_node "$_node"
	preflight_check_seatd
	preflight_check_video_group "$_user"
	preflight_check_xserver_wrapper
	preflight_check_free_vt "$vt_wanted"
	preflight_check_lock_credential "$_user"
	preflight_rows_blocked "$_rows" "$_wanted"
	return 0
}

# preflight_rows_blocked ROWS WANTED: the rows that must not run, and why.  WANTED is the names of
# the rows the run asks for (-r), empty when it asks for all of them.
preflight_rows_blocked() { # ROWS WANTED
	_rows=$1
	_wanted=$2
	[ -n "$_rows" ] || return 0
	while IFS=$TAB read -r _name _pkgs _progs _ex _cmd _kind _arg _es _eu _er _refusal _note; do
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
		for _c in $WAYLAND_COMPOSITORS; do
			if step_in_command "$_cmd" "${_c#*:}"; then
				case ",$_progs," in
				*",${_c%%:*},"*) ;;
				*) _reason="${_reason:+$_reason; }the row runs ${_c#*:} but does not declare ${_c%%:*} in its program column" ;;
				esac
			fi
		done
		for _req in $PREFLIGHT_REQUIREMENTS; do
			case $_req in
			"$REQ_SEATD")
				names_compositor "$_progs" || continue
				;;
			"$REQ_XSERVER_WRAPPER")
				case ",$_progs," in *",$XSERVER_PROGRAM,"*) ;; *) continue ;; esac
				;;
			"$REQ_FREE_VT")
				names_compositor "$_progs" || case ",$_progs," in *",$XSERVER_PROGRAM,"*) ;; *) continue ;; esac
				;;
			"$REQ_LOCK_CREDENTIAL")
				case ",$_progs," in *",$CREDENTIAL_PROGRAM,"*) ;; *) continue ;; esac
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


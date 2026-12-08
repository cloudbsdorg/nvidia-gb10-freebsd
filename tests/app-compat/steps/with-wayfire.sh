#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# with-wayfire.sh - run a command inside a wayfire session on the DRM backend, then stop the compositor.
# A step of tests/app-compat (a row of matrix.tsv names it); not a user command.
#
# Usage: with-wayfire.sh COMMAND [ARG...]
#   wayfire starts on the real display (the seat and DRM master are what it needs) with a generated
#   configuration (a solid FRAME_COLOUR background, no plugin, so no panel and no wallpaper program).  It is ready when
#   wlr-randr reports an output that is enabled and has a current mode; then "wayfire-ready outputs=N socket=NAME" is
#   printed and the command runs with WAYLAND_DISPLAY and XDG_RUNTIME_DIR set to the compositor's own socket and
#   directory.  The compositor is stopped with SIGTERM and its exit status is read.
# Environment: APPC_OUT, a writable scratch directory; XDG_RUNTIME_DIR, a directory that must exist (the
#   compositor does not use it: its own private runtime directory is made under a short base, because a
#   Wayland socket path must fit sun_path); APPC_WAYFIRE_RUNTIME_BASE, that base (default /var/tmp).
# Exit and the rest of the contract: lib/compositor.sh (the same as with-sway.sh).

set -u
LC_ALL=C
export LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
. "$HERE/lib/words.sh"
COMP_STEP=with-wayfire.sh
COMP_PROGRAM=wayfire
COMP_RUNTIME_PREFIX=wayfire.	# the compositor's private directory under the base
COMP_RUNTIME_BASE_VAR=APPC_WAYFIRE_RUNTIME_BASE
COMP_SOCKET_LONGEST=$WAYFIRE_SOCKET_NAME_LONGEST

comp_write_config() { # PATH: a known frame and nothing else on the screen: a solid colour and no plugin (a frame that never
	# changes can be compared with another one)
	printf '[core]\nplugins = \nbackground_color = #%s%s\n' "$FRAME_COLOUR" "$WAYFIRE_ALPHA_OPAQUE" > "$1"
}
comp_launch() { # NODE CONFIG LOG: the data home is the private directory, so no plugin directory of the user is searched (wayfire looks under
	# $XDG_DATA_HOME, else $HOME, for plugins; the cell must not depend on the home of whoever runs it)
	XDG_DATA_HOME=$runtime/data wayfire -c "$2" > "$3" 2>&1 &
}
comp_find_sockets() { # the Wayland socket of the private directory
	for _s in "$runtime"/wayland-[0-9]*; do
		case $_s in *.lock) continue ;; esac
		[ -S "$_s" ] && socket=$(basename "$_s")
	done
	[ -n "$socket" ]
}
comp_outputs() { # the number of outputs that are enabled and have a current mode, from the compositor's own list
	WAYLAND_DISPLAY=$socket timeout "$PROBE_SECONDS" wlr-randr --json 2> /dev/null | python3 -I -c 'import json, sys
try:
	outs = json.load(sys.stdin)
except ValueError:
	outs = []
print(sum(1 for o in outs if o.get("enabled") and any(m.get("current") for m in o.get("modes", []))))'
}
comp_request_exit() {
	kill -TERM "$server" 2> /dev/null
}
comp_run() {
	XDG_RUNTIME_DIR=$runtime WAYLAND_DISPLAY=$socket "$@"
}

. "$HERE/lib/compositor.sh"

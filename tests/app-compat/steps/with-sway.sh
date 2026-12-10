#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# with-sway.sh - run a command inside a sway session on the DRM backend, then stop the compositor.
# A step of tests/app-compat (a row of matrix.tsv names it); not a user command.
#
# Usage: with-sway.sh COMMAND [ARG...]
#   sway starts on the real display (the seat and DRM master are what it needs) with a generated
#   configuration (a solid FRAME_COLOUR background, no bar, no X server).  It is ready when swaymsg
#   reports an output that is active and has a mode; then "sway-ready outputs=N socket=NAME" is printed
#   and the command runs with WAYLAND_DISPLAY, SWAYSOCK and XDG_RUNTIME_DIR set to the compositor's own
#   socket and directory.  The compositor is stopped with "swaymsg exit" and its exit status is read.
# Environment: APPC_OUT, a writable scratch directory; XDG_RUNTIME_DIR, a directory that must exist (the
#   compositor does not use it: its own private runtime directory is made under a short base, because a
#   Wayland socket path must fit sun_path); APPC_SWAY_RUNTIME_BASE, that base (default /var/tmp).
# Exit: the status of the command; 1 when the compositor did not start or showed no active output (its last
#   log lines are printed); 4 when it died by a signal or exited non-zero, or did not leave cleanly when
#   asked, whatever the command did; 2 on a usage or setup error; 3 when the socket path would be past the limit (a harness
#   error that names the limit).

set -u
LC_ALL=C
export LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
. "$HERE/lib/words.sh"
COMP_STEP=with-sway.sh
COMP_PROGRAM=sway
COMP_RUNTIME_PREFIX=sway.	# the compositor's private directory under the base
COMP_RUNTIME_BASE_VAR=APPC_SWAY_RUNTIME_BASE
COMP_SOCKET_LONGEST=$SWAY_SOCKET_NAME_LONGEST
swaysock=

comp_write_config() { # PATH: a known frame and nothing else on the screen: a solid colour, no bar, no X server (a frame
	# that never changes can be compared with another one)
	printf 'output * bg #%s solid_color\nxwayland disable\n' "$FRAME_COLOUR" > "$1"
}
comp_launch() { # NODE CONFIG LOG: the proprietary driver is not on the compositor's list of supported GPUs; the flag says to go on
	sway --unsupported-gpu -c "$2" > "$3" 2>&1 &
}
comp_find_sockets() { # the Wayland socket and the IPC socket of the private directory
	for _s in "$runtime"/wayland-[0-9]*; do
		case $_s in *.lock) continue ;; esac
		[ -S "$_s" ] && socket=$(basename "$_s")
	done
	for _s in "$runtime"/sway-ipc.*.sock; do
		[ -S "$_s" ] && swaysock=$_s
	done
	[ -n "$socket" ] && [ -n "$swaysock" ]
}
comp_outputs() { # the number of outputs that are active and have a current mode
	timeout "$PROBE_SECONDS" swaymsg -r -s "$swaysock" -t get_outputs 2> /dev/null | python3 -I -c 'import json, sys
try:
	outs = json.load(sys.stdin)
except ValueError:
	outs = []
print(sum(1 for o in outs if o.get("active") and o.get("current_mode")))'
}
comp_request_exit() {
	[ -z "$swaysock" ] || timeout "$PROBE_SECONDS" swaymsg -s "$swaysock" exit > /dev/null 2>&1
}
comp_run() {
	XDG_RUNTIME_DIR=$runtime WAYLAND_DISPLAY=$socket SWAYSOCK=$swaysock "$@"
}

. "$HERE/lib/compositor.sh"

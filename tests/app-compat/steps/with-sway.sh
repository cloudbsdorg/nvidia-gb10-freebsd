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

READY_SECONDS=${APPC_READY_SECONDS:-15}	# how long the compositor may take to show an active output (APPC_READY_SECONDS: the tests shorten it)
PROBE_SECONDS=3		# how long one swaymsg call may take (a compositor that does not answer must not block the step)
STOP_SECONDS=5		# how long it may take to leave after the stop signal
ERROR_LINES=3		# lines of its log shown when it did not start
EXIT_NO_COMPOSITOR=1
EXIT_USAGE=2
EXIT_HARNESS=3
EXIT_COMPOSITOR_DIED=4	# the compositor died, or did not leave cleanly
EXIT_INTERRUPTED=130	# 128 plus SIGINT
SWAY_RUNTIME_PREFIX=sway.	# the compositor's private directory under the base
SWAY_RUNTIME_SUFFIX_LENGTH=6	# the characters mktemp adds to the prefix
HERE=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
. "$HERE/lib/words.sh"
SWAY_RUNTIME_BASE=${APPC_SWAY_RUNTIME_BASE:-/var/tmp}	# short: the socket path must fit (the directory made in it is private to the user)

case $READY_SECONDS in
'' | *[!0-9]* | 0*) echo "with-sway.sh: APPC_READY_SECONDS must be a positive decimal number of seconds (got '$READY_SECONDS')" >&2; exit "$EXIT_USAGE" ;;
esac
[ $# -ge 1 ] || { echo "usage: with-sway.sh COMMAND [ARG...]" >&2; exit "$EXIT_USAGE"; }
out=${APPC_OUT:-}
[ -n "$out" ] && [ -d "$out" ] || { echo "with-sway.sh: APPC_OUT must name a directory" >&2; exit "$EXIT_USAGE"; }
runtime=${XDG_RUNTIME_DIR:-}
[ -n "$runtime" ] && [ -d "$runtime" ] || { echo "with-sway.sh: XDG_RUNTIME_DIR must name a directory" >&2; exit "$EXIT_USAGE"; }

# the base is part of XDG_RUNTIME_DIR, which must be absolute: a command that changes directory would not find the socket
case $SWAY_RUNTIME_BASE in
/*) ;;
*) echo "with-sway.sh: APPC_SWAY_RUNTIME_BASE must be an absolute path (got $SWAY_RUNTIME_BASE)" >&2; exit "$EXIT_USAGE" ;;
esac

# a fresh private directory for this compositor: the caller's runtime directory may hold another
# compositor's socket, or a stale one, and a glob of it would pick that one.  In this directory the
# only socket is the one sway creates, and the command gets the same directory.  mktemp makes a new
# directory (mode 0700) with a unique name, so two concurrent steps never share or remove each
# other's runtime directory.  It is made under a short base, not under the cell's run directory: the
# socket path is limited to SUN_PATH_CHARS_MAX characters, and sway aborts on a longer one.
_socket_length=$((${#SWAY_RUNTIME_BASE} + 1 + ${#SWAY_RUNTIME_PREFIX} + SWAY_RUNTIME_SUFFIX_LENGTH + 1 + ${#SWAY_SOCKET_NAME_LONGEST}))
if [ "$_socket_length" -gt "$SUN_PATH_CHARS_MAX" ]; then
	_base_max=$((SUN_PATH_CHARS_MAX - (_socket_length - ${#SWAY_RUNTIME_BASE})))
	echo "harness-error: APPC_SWAY_RUNTIME_BASE=$SWAY_RUNTIME_BASE is too long: the socket path would be up to $_socket_length characters and the limit SUN_PATH_CHARS_MAX is $SUN_PATH_CHARS_MAX; use a base of at most $_base_max characters (the default is /var/tmp)" >&2
	exit "$EXIT_HARNESS"
fi
sway_runtime=$(mktemp -d "$SWAY_RUNTIME_BASE/$SWAY_RUNTIME_PREFIX"XXXXXX) || { echo "with-sway.sh: cannot make a runtime directory under $SWAY_RUNTIME_BASE: it must exist and be writable; set APPC_SWAY_RUNTIME_BASE to another short directory" >&2; exit "$EXIT_USAGE"; }
# remove the private directory on every way out, including a failure in the setup below (the full
# finish, which also stops the compositor, is installed once the compositor has started)
trap 'rm -rf "$sway_runtime" 2> /dev/null' EXIT
trap 'rm -rf "$sway_runtime" 2> /dev/null; exit 130' HUP INT TERM
XDG_RUNTIME_DIR=$sway_runtime
export XDG_RUNTIME_DIR
runtime=$sway_runtime
log=$out/sway.log
# a known frame and nothing else on the screen: a solid colour, no bar, no X server (a frame that never changes can
# be compared with another one)
printf 'output * bg #%s solid_color\nxwayland disable\n' "$FRAME_COLOUR" > "$out/sway.conf" || exit "$EXIT_USAGE"

# the compositor is told which card is the one under test: the node the runner was given, else the one that
# find-drm-node.sh finds (never a fixed card0, never a PCI address)
node=${APPC_DRM_NODE:-}
if [ -z "$node" ]; then
	node=$(sh "$(dirname "$0")/find-drm-node.sh") || { echo "with-sway.sh: no DRM node for the card under test (see the message of find-drm-node.sh above; run.sh -p prints the preparation, -d NODE names the node)"; exit "$EXIT_NO_COMPOSITOR"; }
fi
WLR_DRM_DEVICES=$node
export WLR_DRM_DEVICES
# the proprietary driver is not on the compositor's list of supported GPUs; the flag says to go on
sway --unsupported-gpu -c "$out/sway.conf" > "$log" 2>&1 &
server=$!
server_status=
exit_sent=0

alive() { # whether the compositor is running (a child that ended and was not yet reaped is a zombie: not running)
	_st=$(ps -o state= -p "$server" 2> /dev/null)
	case $_st in '' | Z*) return "$STATUS_FALSE" ;; esac
	return 0
}
reap() { # the status of the compositor, once it has ended
	[ -n "$server_status" ] || { wait "$server" 2> /dev/null; server_status=$?; }
}
describe_status() { # STATUS: words for how the compositor ended
	if [ "$1" -gt "$STATUS_SIGNAL_BASE" ]; then echo "ended by signal $(($1 - STATUS_SIGNAL_BASE))"; else echo "exited with status $1"; fi
}
stop_server() { # ask it to exit; after STOP_SECONDS a signal, then a kill
	if alive && [ "$exit_sent" = 0 ]; then
		exit_sent=1
		[ -z "${swaysock:-}" ] || timeout "$PROBE_SECONDS" swaymsg -s "$swaysock" exit > /dev/null 2>&1
	fi
	_n=0
	while alive && [ "$_n" -lt "$STOP_SECONDS" ]; do
		sleep 1
		_n=$((_n + 1))
	done
	if alive; then kill "$server" 2> /dev/null; sleep 1; fi
	if alive; then kill -KILL "$server" 2> /dev/null; fi
	reap
	return 0
}
finish() {
	stop_server
	rm -rf "$sway_runtime" 2> /dev/null || :
}
trap finish EXIT
trap 'exit "$EXIT_INTERRUPTED"' HUP INT TERM

# ready is not "a socket appeared": the compositor has to report an active output with a mode.
swaysock=
active_outputs() { # the number of outputs that are active and have a current mode, on standard output
	timeout "$PROBE_SECONDS" swaymsg -r -s "$swaysock" -t get_outputs 2> /dev/null | python3 -I -c 'import json, sys
try:
	outs = json.load(sys.stdin)
except ValueError:
	outs = []
print(sum(1 for o in outs if o.get("active") and o.get("current_mode")))'
}
socket=
outputs=0
waited=0
while :; do
	for _s in "$runtime"/wayland-[0-9]*; do
		case $_s in *.lock) continue ;; esac
		[ -S "$_s" ] && socket=$(basename "$_s")
	done
	for _s in "$runtime"/sway-ipc.*.sock; do
		[ -S "$_s" ] && swaysock=$_s
	done
	if [ -n "$socket" ] && [ -n "$swaysock" ]; then
		outputs=$(active_outputs)
		[ "${outputs:-0}" -ge "$OUTPUTS_MIN" ] && break
	fi
	if ! alive; then
		reap
		echo "with-sway.sh: sway did not start: it $(describe_status "$server_status") after ${waited}s"
		{ tail -n "$ERROR_LINES" "$log" 2> /dev/null; echo "full log: $log"; }
		exit "$EXIT_NO_COMPOSITOR"
	fi
	if [ "$waited" -ge "$READY_SECONDS" ]; then
		echo "with-sway.sh: sway is running but no output became active (with a mode) within ${waited}s"
		{ tail -n "$ERROR_LINES" "$log" 2> /dev/null; echo "full log: $log"; }
		exit "$EXIT_NO_COMPOSITOR"
	fi
	sleep 1
	waited=$((waited + 1))
done
echo "sway-ready outputs=$outputs socket=$socket"
XDG_RUNTIME_DIR=$runtime WAYLAND_DISPLAY=$socket SWAYSOCK=$swaysock "$@"
cmd_status=$?
# the compositor must still be there after the command, and must leave cleanly when asked: a compositor that died
# by a signal or exited non-zero fails the step whatever the command did
if ! alive; then
	reap
	echo "with-sway.sh: the compositor died during the command: it $(describe_status "$server_status")"
	{ tail -n "$ERROR_LINES" "$log" 2> /dev/null; echo "full log: $log"; }
	exit "$EXIT_COMPOSITOR_DIED"
fi
stop_server
if [ "$server_status" -ne 0 ]; then
	echo "with-sway.sh: the compositor did not leave cleanly when asked: it $(describe_status "$server_status")"
	{ tail -n "$ERROR_LINES" "$log" 2> /dev/null; echo "full log: $log"; }
	exit "$EXIT_COMPOSITOR_DIED"
fi
exit "$cmd_status"

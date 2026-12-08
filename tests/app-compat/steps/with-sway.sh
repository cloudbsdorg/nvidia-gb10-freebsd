#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# with-sway.sh - run a command inside a sway session on the DRM backend, then stop the compositor.
# A step of tests/app-compat (a row of matrix.tsv names it); not a user command.
#
# Usage: with-sway.sh COMMAND [ARG...]
#   sway starts on the real display (the seat and DRM master are what it needs); when its Wayland
#   socket appears, "sway-ready socket=NAME" is printed and the command runs with WAYLAND_DISPLAY and
#   XDG_RUNTIME_DIR set to the compositor's own socket and directory.
# Environment: APPC_OUT, a writable scratch directory; XDG_RUNTIME_DIR, a directory that must exist (the
#   compositor does not use it: its own private runtime directory is made under a short base, because a
#   Wayland socket path must fit sun_path); APPC_SWAY_RUNTIME_BASE, that base (default /var/tmp).
# Exit: the status of the command; 1 when the compositor did not start (its last log lines are
#   printed); 2 on a usage or setup error; 3 when the socket path would be past the limit (a harness
#   error that names the limit).

set -u
LC_ALL=C
export LC_ALL

READY_SECONDS=15	# how long the compositor may take to open its socket
STOP_SECONDS=5		# how long it may take to leave after the stop signal
ERROR_LINES=3		# lines of its log shown when it did not start
EXIT_NO_COMPOSITOR=1
EXIT_USAGE=2
EXIT_HARNESS=3
EXIT_INTERRUPTED=130	# 128 plus SIGINT
SWAY_RUNTIME_PREFIX=sway.	# the compositor's private directory under the base
SWAY_RUNTIME_SUFFIX_LENGTH=6	# the characters mktemp adds to the prefix
HERE=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
. "$HERE/lib/words.sh"
SWAY_RUNTIME_BASE=${APPC_SWAY_RUNTIME_BASE:-/var/tmp}	# short: the socket path must fit (the directory made in it is private to the user)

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
: > "$out/sway.conf" || exit "$EXIT_USAGE"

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
stop_server() {
	kill "$server" 2> /dev/null || return 0
	_n=0
	while kill -0 "$server" 2> /dev/null && [ "$_n" -lt "$STOP_SECONDS" ]; do
		sleep 1
		_n=$((_n + 1))
	done
	kill -KILL "$server" 2> /dev/null
	wait "$server" 2> /dev/null
	return 0
}
finish() {
	stop_server
	rm -rf "$sway_runtime" 2> /dev/null || :
}
trap finish EXIT
trap 'exit "$EXIT_INTERRUPTED"' HUP INT TERM

socket=
waited=0
while [ -z "$socket" ]; do
	for _s in "$runtime"/wayland-[0-9]*; do
		case $_s in *.lock) continue ;; esac
		[ -S "$_s" ] && socket=$(basename "$_s")
	done
	[ -n "$socket" ] && break
	if ! kill -0 "$server" 2> /dev/null || [ "$waited" -ge "$READY_SECONDS" ]; then
		echo "with-sway.sh: sway did not start (waited ${waited}s)"
		tail -n "$ERROR_LINES" "$log" 2> /dev/null
		exit "$EXIT_NO_COMPOSITOR"
	fi
	sleep 1
	waited=$((waited + 1))
done
echo "sway-ready socket=$socket"
XDG_RUNTIME_DIR=$runtime WAYLAND_DISPLAY=$socket "$@"

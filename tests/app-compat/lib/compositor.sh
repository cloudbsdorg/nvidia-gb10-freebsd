#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# compositor.sh - the session of a Wayland compositor on the DRM backend, shared by the steps that run one
# (steps/with-sway.sh and steps/with-wayfire.sh).  Sourced by such a step, which defines the compositor's words and hooks first and then
# sources this file, which runs the whole step; not a command.
#
# The step sets before sourcing it (and has sourced lib/words.sh, which has OUTPUTS_MIN, STATUS_FALSE, STATUS_SIGNAL_BASE
# and SUN_PATH_CHARS_MAX):
#   COMP_STEP               the step's file name, for the messages
#   COMP_PROGRAM            the compositor's program name; the ready line is COMP_PROGRAM-ready
#   COMP_RUNTIME_PREFIX     the prefix of its private runtime directory under the base
#   COMP_RUNTIME_BASE_VAR   the name of the environment variable that overrides the base
#   COMP_SOCKET_LONGEST     the longest socket name the compositor makes in its runtime directory
#   and any variable its hooks read before the first call (set -u is on: initialise it, e.g. an IPC socket path)
# and defines these functions.  The library owns, and the hooks may read: runtime (the private directory),
# socket (the Wayland socket name, which comp_find_sockets sets), out (the cell's scratch directory) and PROBE_SECONDS
# (how long one probe call may take):
#   comp_write_config PATH  write the generated configuration
#   comp_launch NODE PATH LOG   start the compositor in the background (the library reads $!)
#   comp_find_sockets       set socket (and the step's own sockets) from $runtime; status 0 when all exist
#   comp_outputs            print the number of outputs that are active and have a current mode
#   comp_request_exit       ask the compositor to leave (the library signals it if it has not left in time)
#   comp_run COMMAND...     run the command with the compositor's environment, status passed through
# HERE (the kit directory) is set by the step and words.sh is sourced by it.  The exit statuses are the step's contract:
# the status of the command; 1 no compositor or no active output (its last log lines are printed); 4 the compositor died by
# a signal, exited non-zero, or did not leave cleanly when asked, whatever the command did; 2 a usage or setup error; 3 a
# socket path past the limit (a harness error that names the limit).

READY_SECONDS=${APPC_READY_SECONDS:-15}	# how long the compositor may take to show an active output (APPC_READY_SECONDS: the tests shorten it)
PROBE_SECONDS=3		# how long one probe call may take (a compositor that does not answer must not block the step)
STOP_SECONDS=5		# how long it may take to leave after the stop request
ERROR_LINES=3		# lines of its log shown when it did not start
EXIT_NO_COMPOSITOR=1
EXIT_USAGE=2
EXIT_HARNESS=3
EXIT_COMPOSITOR_DIED=4	# the compositor died, or did not leave cleanly
EXIT_INTERRUPTED=130	# 128 plus SIGINT

# the step's contract is checked before anything is made or started: a missing hook would otherwise fail late, after the
# compositor is running, and the step would blame the compositor
for _v in COMP_STEP COMP_PROGRAM COMP_RUNTIME_PREFIX COMP_RUNTIME_BASE_VAR COMP_SOCKET_LONGEST; do
	eval "_val=\${$_v:-}"
	[ -n "$_val" ] || { echo "${COMP_STEP:-compositor.sh}: $_v must be set by the step" >&2; exit "$EXIT_USAGE"; }
done
case $COMP_RUNTIME_BASE_VAR in
[0-9]* | *[!A-Za-z0-9_]*) echo "$COMP_STEP: COMP_RUNTIME_BASE_VAR '$COMP_RUNTIME_BASE_VAR' is not a variable name" >&2; exit "$EXIT_USAGE" ;;
esac
for _h in comp_write_config comp_launch comp_find_sockets comp_outputs comp_request_exit comp_run; do
	command -v "$_h" > /dev/null 2>&1 || { echo "$COMP_STEP: hook $_h is not defined" >&2; exit "$EXIT_USAGE"; }
done
RUNTIME_BASE=$(eval "printf '%s' \"\${$COMP_RUNTIME_BASE_VAR:-/var/tmp}\"")	# short: the socket path must fit (the directory made in it is private to the user)

case $READY_SECONDS in
'' | *[!0-9]* | 0*) echo "$COMP_STEP: APPC_READY_SECONDS must be a positive decimal number of seconds (got '$READY_SECONDS')" >&2; exit "$EXIT_USAGE" ;;
esac
[ $# -ge 1 ] || { echo "usage: $COMP_STEP COMMAND [ARG...]" >&2; exit "$EXIT_USAGE"; }
out=${APPC_OUT:-}
[ -n "$out" ] && [ -d "$out" ] || { echo "$COMP_STEP: APPC_OUT must name a directory" >&2; exit "$EXIT_USAGE"; }
runtime=${XDG_RUNTIME_DIR:-}
[ -n "$runtime" ] && [ -d "$runtime" ] || { echo "$COMP_STEP: XDG_RUNTIME_DIR must name a directory" >&2; exit "$EXIT_USAGE"; }

# the base is part of XDG_RUNTIME_DIR, which must be absolute: a command that changes directory would not find the socket
case $RUNTIME_BASE in
/*) ;;
*) echo "$COMP_STEP: $COMP_RUNTIME_BASE_VAR must be an absolute path (got $RUNTIME_BASE)" >&2; exit "$EXIT_USAGE" ;;
esac

# a fresh private directory for this compositor: the caller's runtime directory may hold another
# compositor's socket, or a stale one, and a glob of it would pick that one.  In this directory the
# only sockets are the ones the compositor creates, and the command gets the same directory.  mktemp
# makes a new directory (mode 0700) with a unique name, so two concurrent steps never share or remove
# each other's runtime directory.  It is made under a short base, not under the cell's run directory: the
# socket path is limited to SUN_PATH_CHARS_MAX characters, and a compositor aborts on a longer one.
_socket_length=$((${#RUNTIME_BASE} + 1 + ${#COMP_RUNTIME_PREFIX} + RUNTIME_SUFFIX_LENGTH + 1 + ${#COMP_SOCKET_LONGEST}))
if [ "$_socket_length" -gt "$SUN_PATH_CHARS_MAX" ]; then
	_base_max=$((SUN_PATH_CHARS_MAX - (_socket_length - ${#RUNTIME_BASE})))
	echo "harness-error: $COMP_RUNTIME_BASE_VAR=$RUNTIME_BASE is too long: the socket path would be up to $_socket_length characters and the limit SUN_PATH_CHARS_MAX is $SUN_PATH_CHARS_MAX; use a base of at most $_base_max characters (the default is /var/tmp)" >&2
	exit "$EXIT_HARNESS"
fi
comp_runtime=$(mktemp -d "$RUNTIME_BASE/$COMP_RUNTIME_PREFIX"XXXXXX) || { echo "$COMP_STEP: cannot make a runtime directory under $RUNTIME_BASE: it must exist and be writable; set $COMP_RUNTIME_BASE_VAR to another short directory" >&2; exit "$EXIT_USAGE"; }
# remove the private directory on every way out, including a failure in the setup below (the full
# finish, which also stops the compositor, is installed once the compositor has started)
trap 'rm -rf "$comp_runtime" 2> /dev/null' EXIT
trap 'rm -rf "$comp_runtime" 2> /dev/null; exit "$EXIT_INTERRUPTED"' HUP INT TERM
XDG_RUNTIME_DIR=$comp_runtime
export XDG_RUNTIME_DIR
runtime=$comp_runtime
log=$out/$COMP_PROGRAM.log
config=$out/$COMP_PROGRAM.conf
comp_write_config "$config" || exit "$EXIT_USAGE"

# the compositor is told which card is the one under test: the node the runner was given, else the one that
# find-drm-node.sh finds (never a fixed card0, never a PCI address)
node=${APPC_DRM_NODE:-}
if [ -z "$node" ]; then
	node=$(sh "$HERE/steps/find-drm-node.sh") || { echo "$COMP_STEP: no DRM node for the card under test (see the message of find-drm-node.sh above; run.sh -p prints the preparation, -d NODE names the node)"; exit "$EXIT_NO_COMPOSITOR"; }
fi
WLR_DRM_DEVICES=$node
export WLR_DRM_DEVICES
comp_launch "$node" "$config" "$log"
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
		comp_request_exit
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
	rm -rf "$comp_runtime" 2> /dev/null || :
}
trap finish EXIT
trap 'exit "$EXIT_INTERRUPTED"' HUP INT TERM

# ready is not "a socket appeared": the compositor has to report an active output with a mode.  The budget is elapsed
# time on the clock, not a count of the sleeps between the probes: a probe that takes its whole PROBE_SECONDS would
# otherwise stretch the wait to several times READY_SECONDS.  The wait is at most READY_SECONDS plus the probe that
# was running when the budget ran out.
socket=
outputs=0
started=$(date +%s)
while :; do
	if comp_find_sockets; then
		outputs=$(comp_outputs)
		[ "${outputs:-0}" -ge "$OUTPUTS_MIN" ] && break
	fi
	waited=$(($(date +%s) - started))
	if ! alive; then
		reap
		echo "$COMP_STEP: $COMP_PROGRAM did not start: it $(describe_status "$server_status") after ${waited}s"
		{ tail -n "$ERROR_LINES" "$log" 2> /dev/null; echo "full log: $log"; }
		exit "$EXIT_NO_COMPOSITOR"
	fi
	if [ "$waited" -ge "$READY_SECONDS" ]; then
		echo "$COMP_STEP: $COMP_PROGRAM is running but no output became active (with a mode) within ${waited}s"
		{ tail -n "$ERROR_LINES" "$log" 2> /dev/null; echo "full log: $log"; }
		exit "$EXIT_NO_COMPOSITOR"
	fi
	sleep 1
done
echo "$COMP_PROGRAM-ready outputs=$outputs socket=$socket"
comp_run "$@"
cmd_status=$?
# the compositor must still be there after the command, and must leave cleanly when asked: a compositor that died
# by a signal or exited non-zero fails the step whatever the command did
if ! alive; then
	reap
	echo "$COMP_STEP: the compositor died during the command: it $(describe_status "$server_status")"
	{ tail -n "$ERROR_LINES" "$log" 2> /dev/null; echo "full log: $log"; }
	exit "$EXIT_COMPOSITOR_DIED"
fi
stop_server
if [ "$server_status" -ne 0 ]; then
	echo "$COMP_STEP: the compositor did not leave cleanly when asked: it $(describe_status "$server_status")"
	{ tail -n "$ERROR_LINES" "$log" 2> /dev/null; echo "full log: $log"; }
	exit "$EXIT_COMPOSITOR_DIED"
fi
exit "$cmd_status"

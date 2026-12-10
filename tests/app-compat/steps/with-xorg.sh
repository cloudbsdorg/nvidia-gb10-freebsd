#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# with-xorg.sh - run a command inside an Xorg server that uses the driver under test, then stop
# the server.  A step of tests/app-compat (a row of matrix.tsv names it); not a user command.
#
# Usage: with-xorg.sh COMMAND [ARG...]
#   Xorg starts on a free display (-displayfd) and finds the card itself: no BusID is written, so
#   the step holds on any board.  When the server answers, "xorg-ready display=:N" is printed and
#   the command runs with DISPLAY set.
# Environment: APPC_OUT, a writable scratch directory (the display number and the server output go there).
#   The step never passes -logfile (a server with elevated rights refuses it, Xorg.wrap(1)): the server writes
#   Xorg.N.log where it chooses, /var/log with root rights or the user's share directory without, and the step finds the
#   one that is newer than the start (APPC_XORG_LOG_DIR and APPC_XORG_USER_LOG_DIR name other directories).
#   APPC_XORG_CONF_REL: the relative name of the configuration the runner placed under the X server's
#   search directory; without it (the runner is not root and no placement base is given) the step
#   writes its own configuration in APPC_OUT and passes the absolute path.
# Exit: the status of the command; 1 when the server did not start (the message gives the server's
#   fatal message and the last error lines of its log); 2 on a usage or setup error.

set -u
LC_ALL=C
export LC_ALL

READY_SECONDS=15	# how long the server may take to answer
STOP_SECONDS=5		# how long it may take to leave after the stop signal
ERROR_LINES=3		# lines of the server log shown when it did not start
DISPLAY_FD=3		# the descriptor the X server writes its display number to
STDIN_COPY_FD=8		# a copy of the step's standard input, which the server gets as its own
XORG_LOG_DIR=${APPC_XORG_LOG_DIR:-/var/log}	# where the server writes Xorg.N.log when the wrapper kept root rights
XORG_USER_LOG_DIR=${APPC_XORG_USER_LOG_DIR:-${XDG_DATA_HOME:-$HOME/.local/share}/xorg}	# and when it dropped them
XORG_STARTED=xorg.started	# a file made before the server starts: a log newer than it is this server's
EXIT_NO_SERVER=1
EXIT_USAGE=2
EXIT_INTERRUPTED=130	# 128 plus SIGINT

HERE=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
. "$HERE/lib/xorg-config.sh"

[ $# -ge 1 ] || { echo "usage: with-xorg.sh COMMAND [ARG...]" >&2; exit "$EXIT_USAGE"; }
out=${APPC_OUT:-}
[ -n "$out" ] && [ -d "$out" ] || { echo "with-xorg.sh: APPC_OUT must name a directory" >&2; exit "$EXIT_USAGE"; }
display_file=$out/xdisplay
: > "$display_file" || exit "$EXIT_USAGE"

# the config names the driver under test and nothing else: Xorg takes that card whatever else is installed (another
# card), and no PCI address is written, so the step holds on any board.  When the runner placed the file
# under the X server's search directory, the setuid wrapper accepts its relative name; otherwise the step writes
# its own file in the scratch directory and passes the absolute path (the runner is not root and no placement
# base was given).
conf=
if [ -n "${APPC_XORG_CONF_REL:-}" ]; then
	conf=$APPC_XORG_CONF_REL
	[ -f "$(xorg_config_path "$conf")" ] || { echo "with-xorg.sh: the X server configuration $(xorg_config_path "$conf") is not there" >&2; exit "$EXIT_USAGE"; }
else
	conf=$out/xorg.conf
	xorg_config_text > "$conf" || exit "$EXIT_USAGE"
fi

fatal_message() { # FILE...: the server's own message, the lines after "Fatal server error:"
	for _f in "$@"; do
		[ -r "$_f" ] || continue
		_m=$(awk -v n="$ERROR_LINES" '
			/Fatal server error:/ { seen = 1; next }
			seen && NF { print; c++; if (c >= n) exit }
			seen && !NF { exit }
		' "$_f" | sed -e 's/^(EE) //')
		[ -n "$_m" ] && { printf '%s\n' "$_m"; return 0; }
	done
	return 0
}

server_log() { # the log of this server: Xorg.N.log, N the display it gave when it did, in either directory; newer than the start
	_d=$(tr -d '[:space:]' < "$display_file" 2> /dev/null)
	for _dir in "$XORG_LOG_DIR" "$XORG_USER_LOG_DIR"; do
		[ -z "$_d" ] || [ ! -r "$_dir/Xorg.$_d.log" ] || [ ! "$_dir/Xorg.$_d.log" -nt "$out/$XORG_STARTED" ] || { printf '%s\n' "$_dir/Xorg.$_d.log"; return 0; }
	done
	find "$XORG_LOG_DIR" "$XORG_USER_LOG_DIR" -maxdepth 1 -name 'Xorg.*.log' -newer "$out/$XORG_STARTED" 2> /dev/null | head -n 1
}

: > "$out/$XORG_STARTED"
# a background command of a shell without job control gets /dev/null for standard input, and the X server wrapper reads
# the console off its standard input: the terminal of the step is kept on a descriptor of its own and given to the server.
# The descriptor numbers are part of the redirection syntax, so the lines go through eval.
eval "exec $STDIN_COPY_FD<&0"
eval "Xorg -config \"\$conf\" -displayfd $DISPLAY_FD -noreset -ac -nolisten tcp $DISPLAY_FD> \"\$display_file\" > \"\$out/xorg.out\" 2>&1 <&$STDIN_COPY_FD $STDIN_COPY_FD<&- &"
server=$!
keep_log() { # a copy of the server's log beside the cell, whether the server is still there or already gone
	_l=$(server_log)
	[ -z "$_l" ] || cp "$_l" "$out/Xorg.log" 2> /dev/null
}
stop_server() {
	kill "$server" 2> /dev/null || { keep_log; return 0; }
	_n=0
	while kill -0 "$server" 2> /dev/null && [ "$_n" -lt "$STOP_SECONDS" ]; do
		sleep 1
		_n=$((_n + 1))
	done
	kill -KILL "$server" 2> /dev/null
	wait "$server" 2> /dev/null
	keep_log
	return 0
}
trap stop_server EXIT
trap 'exit "$EXIT_INTERRUPTED"' HUP INT TERM

waited=0
while [ ! -s "$display_file" ]; do
	if ! kill -0 "$server" 2> /dev/null || [ "$waited" -ge "$READY_SECONDS" ]; then
		echo "with-xorg.sh: Xorg did not start (waited ${waited}s)"
		# the server's own fatal message when it wrote one, else the (EE) lines: the same line is not
		# printed twice when the message is itself an (EE) line
		log=$(server_log)
		_fatal=$(fatal_message "$log" "$out/xorg.out")
		if [ -n "$_fatal" ]; then
			printf '%s\n' "$_fatal"
		else
			{ [ -z "$log" ] || grep -h '(EE)' "$log" 2> /dev/null; tail -n "$ERROR_LINES" "$out/xorg.out" 2> /dev/null; } | tail -n "$ERROR_LINES"
		fi
		exit "$EXIT_NO_SERVER"
	fi
	sleep 1
	waited=$((waited + 1))
done
display=:$(tr -d '[:space:]' < "$display_file")
echo "xorg-ready display=$display"
DISPLAY=$display "$@"

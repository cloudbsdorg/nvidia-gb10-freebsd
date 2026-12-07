#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# with-xorg.sh - run a command inside an Xorg server that uses the NVIDIA driver, then stop the
# server.  A step of tests/app-compat (a row of matrix.tsv names it); not a user command.
#
# Usage: with-xorg.sh COMMAND [ARG...]
#   Xorg starts on a free display (-displayfd) and finds the card itself: no BusID is written, so
#   the step holds on any board.  When the server answers, "xorg-ready display=:N" is printed and
#   the command runs with DISPLAY set.
# Environment: APPC_OUT, a writable scratch directory (the server log and display number go there).
# Exit: the status of the command; 1 when the server did not start (the message gives the last
#   error lines of its log); 2 on a usage or setup error.

set -u
LC_ALL=C
export LC_ALL

READY_SECONDS=15	# how long the server may take to answer
STOP_SECONDS=5		# how long it may take to leave after the stop signal
ERROR_LINES=3		# lines of the server log shown when it did not start
EXIT_NO_SERVER=1
EXIT_USAGE=2
EXIT_INTERRUPTED=130	# 128 plus SIGINT

[ $# -ge 1 ] || { echo "usage: with-xorg.sh COMMAND [ARG...]" >&2; exit "$EXIT_USAGE"; }
out=${APPC_OUT:-}
[ -n "$out" ] && [ -d "$out" ] || { echo "with-xorg.sh: APPC_OUT must name a directory" >&2; exit "$EXIT_USAGE"; }
log=$out/Xorg.log
display_file=$out/xdisplay
: > "$display_file" || exit "$EXIT_USAGE"

# the config names the nvidia driver and nothing else: Xorg takes the NVIDIA card whatever else is installed (an
# Intel iGPU), and no PCI address is written, so the step holds on any board
conf=$out/xorg.conf
cat > "$conf" <<'EOC'
Section "Device"
	Identifier "nvidia"
	Driver "nvidia"
EndSection
Section "Screen"
	Identifier "screen"
	Device "nvidia"
EndSection
Section "ServerLayout"
	Identifier "layout"
	Screen "screen"
EndSection
EOC

Xorg -config "$conf" -displayfd 3 -noreset -ac -nolisten tcp -logfile "$log" 3> "$display_file" > "$out/xorg.out" 2>&1 &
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
trap stop_server EXIT
trap 'exit "$EXIT_INTERRUPTED"' HUP INT TERM

waited=0
while [ ! -s "$display_file" ]; do
	if ! kill -0 "$server" 2> /dev/null || [ "$waited" -ge "$READY_SECONDS" ]; then
		echo "with-xorg.sh: Xorg did not start (waited ${waited}s)"
		{ grep -h '(EE)' "$log" 2> /dev/null; tail -n "$ERROR_LINES" "$out/xorg.out" 2> /dev/null; } | tail -n "$ERROR_LINES"
		exit "$EXIT_NO_SERVER"
	fi
	sleep 1
	waited=$((waited + 1))
done
display=:$(tr -d '[:space:]' < "$display_file")
echo "xorg-ready display=$display"
DISPLAY=$display "$@"

#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# vt-return.sh - inside a running compositor (run it through with-sway.sh): switch to another virtual
# terminal and back, then capture the screen.  A step of tests/app-compat (the row vt-return names).
#
# Usage: vt-return.sh
# Environment: WAYLAND_DISPLAY (with-sway.sh sets it), APPC_OUT (a writable directory), APPC_LOCK (no: the
#   session is not locked; any other value or none: the lock is requested, the default), APPC_CONSOLE.
# Output: "vt-return-ok" when both switches worked and the capture after the return is not black.
# Exit: 0 ok; 1 a switch was refused or the screen is black after the return (the message says which);
#   3 the lock was requested and could not be made (swaylock missing or failing): a harness error, said as such.

set -u
LC_ALL=C
export LC_ALL

OTHER_VT=2		# the terminal switched to
HOME_VT=1		# the terminal switched back to
SETTLE_SECONDS=2	# how long each side is given to take the display
SHOT_MIN_BYTES=64	# bytes that are not zero in the capture; fewer is a black frame
CONSOLE=${APPC_CONSOLE:-/dev/console}
LOCK_COLOUR=333333	# a lock screen that is not black
EXIT_FAILED=1
EXIT_HARNESS=3

switch() { # VT
	vidcontrol -s "$1" < "$CONSOLE" || { echo "vt-return.sh: the switch to VT $1 was refused"; exit "$EXIT_FAILED"; }
	sleep "$SETTLE_SECONDS"
}
# a locked session: the screen locker, when there is one, holds the compositor locked across the switches
locker=
if [ "${APPC_LOCK:-yes}" != no ]; then
	command -v swaylock > /dev/null 2>&1 || { echo "harness-error: swaylock is not installed and the lock is requested (APPC_LOCK=no skips it)"; exit "$EXIT_HARNESS"; }
	_lock=$(swaylock -f -c "$LOCK_COLOUR" 2>&1) || { echo "harness-error: swaylock failed: $_lock"; exit "$EXIT_HARNESS"; }
	locker=1
fi
trap '[ -z "$locker" ] || pkill -u "$(id -u)" swaylock' EXIT
switch "$OTHER_VT"
switch "$HOME_VT"
shot=${APPC_OUT:?}/after-return.ppm
grim -t ppm "$shot" || { echo "vt-return.sh: no capture after the return"; exit "$EXIT_FAILED"; }
if [ "$(tr -d '\000' < "$shot" | wc -c)" -le "$SHOT_MIN_BYTES" ]; then
	echo "vt-return.sh: the screen is black after the return to VT $HOME_VT"
	exit "$EXIT_FAILED"
fi
echo vt-return-ok

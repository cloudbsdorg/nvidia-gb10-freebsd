#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# vt-return.sh - inside a running compositor (run it through with-sway.sh): lock the session, switch to the host's own
# VT and back, check that the lock survived, and unlock it through PAM with the user's own password typed into the lock
# screen.  A step of tests/app-compat (the row vt-return names); not a user command.
#
# Usage: vt-return.sh
# The five stages, each proven by a frame (grim, ppm) and by process state:
#   1 desktop   frame F0 is the solid FRAME_COLOUR
#   2 locked    swaylock reports the session locked; F1 differs from F0 and is not black; swaylock is alive
#   3 away      switch to the home VT, wait until it is active, switch back, wait, outputs active; F2 is F1; swaylock is alive
#   4 unlock    wtype types the password into the lock screen and presses Return; swaylock must exit 0 within
#               UNLOCK_SECONDS (a swaylock still running is "unlock refused"; one ended by a signal is a crash)
#   5 desktop   F3 is F0
# No signal is sent to swaylock except to clean up after a step that has already failed.
# Environment: WAYLAND_DISPLAY, XDG_RUNTIME_DIR, SWAYSOCK (with-sway.sh sets them), APPC_OUT (a writable directory the
#   runner made), APPC_CREDENTIAL_FILE (the identity's own USER:PASSWORD line, read once and removed), APPC_HOME_VT and
#   APPC_KIT_VT (the windows of the host's console and of the cells), APPC_CONSOLE (where vidcontrol is pointed, default
#   the controlling terminal), APPC_STEP_TIMEOUT_SECONDS (the limit of each stage).
# Output: "vt-return-ok frames=desktop,locked,locked,desktop" and the four frames in APPC_OUT.
# Exit: 0 ok; 1 a stage failed (the message names it); 2 a usage or setup error; 3 the step could not run (no
#   credential, a tool missing, a stage that did not answer in its limit); 5 the unlock was refused (4 is with-sway.sh: the compositor died).

set -u
LC_ALL=C
export LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
. "$HERE/lib/words.sh"

READY_FD=3		# the descriptor swaylock writes its readiness newline to
READY_BYTES=1		# the newline
LOCK_COLOUR=5c2e91	# the lock screen: a colour that is neither the frame colour nor black
UNLOCK_SECONDS=${APPC_UNLOCK_SECONDS:-10}	# how long swaylock may take to accept the password and exit
LOCK_SETTLE_SECONDS=${APPC_SETTLE_SECONDS:-2}	# how long each side of a switch is given to take the display
CONSOLE=${APPC_CONSOLE:-/dev/tty}
STEP_TIMEOUT_SECONDS=${APPC_STEP_TIMEOUT_SECONDS:-15}	# how long one stage here may take
EXIT_FAILED=1
EXIT_USAGE=2
EXIT_HARNESS=3
EXIT_UNLOCK_REFUSED=5
FRAMES=desktop,locked,locked,desktop

case $STEP_TIMEOUT_SECONDS in
'' | *[!0-9]* | 0*) echo "harness-error: APPC_STEP_TIMEOUT_SECONDS must be a positive integer (for example, 15)" >&2; exit "$EXIT_HARNESS" ;;
esac
out=${APPC_OUT:-}
[ -n "$out" ] && [ -d "$out" ] || { echo "vt-return.sh: APPC_OUT must name a directory" >&2; exit "$EXIT_USAGE"; }
for _need in swaylock grim wtype vidcontrol swaymsg; do
	command -v "$_need" > /dev/null 2>&1 || { echo "harness-error: $_need is not installed (the lock row needs it)"; exit "$EXIT_HARNESS"; }
done

# the password: the identity's own line, read once and removed; it never goes on a command line
cred=${APPC_CREDENTIAL_FILE:-}
[ -n "$cred" ] && [ -r "$cred" ] || { echo "harness-error: no credential for this identity (APPC_CREDENTIAL_FILE): the lock cannot be opened"; exit "$EXIT_HARNESS"; }
password=$(sed -n '1s/^[^:]*://p' "$cred")
rm -f "$cred"
[ -n "$password" ] || { echo "harness-error: the credential line has no password"; exit "$EXIT_HARNESS"; }

locker=
ready_pipe=
lock_log=$out/swaylock.log
cleanup() { # after a failure: the locker is stopped here and nowhere else
	[ -z "$locker" ] || ! locker_alive || { kill "$locker" 2> /dev/null; sleep 1; kill -KILL "$locker" 2> /dev/null; }
	[ -z "$locker" ] || wait "$locker" 2> /dev/null
	[ -z "$ready_pipe" ] || rm -f "$ready_pipe"
}
trap cleanup EXIT
trap 'exit 130' HUP INT TERM
locker_alive() {
	[ -n "$locker" ] || return "$STATUS_FALSE"
	_st=$(ps -o state= -p "$locker" 2> /dev/null)
	case $_st in '' | Z*) return "$STATUS_FALSE" ;; esac
}
fail() { # STAGE MESSAGE: a stage failed
	echo "vt-return.sh: $1: $2"
	exit "$EXIT_FAILED"
}
bounded() { # NAME COMMAND...: under the stage limit; a timeout is a harness error naming it
	_name=$1
	shift
	_t0=$(date +%s)
	timeout -k "$KILL_GRACE_SECONDS" "$STEP_TIMEOUT_SECONDS" "$@"
	_rc=$?
	case $_rc in
	"$STATUS_TIMED_OUT" | "$STATUS_KILLED")
		[ $(($(date +%s) - _t0)) -lt "$STEP_TIMEOUT_SECONDS" ] || { echo "harness-error: $_name did not answer within $STEP_TIMEOUT_SECONDS s"; exit "$EXIT_HARNESS"; }
		;;
	esac
	return "$_rc"
}
grab() { # FRAME STAGE: capture the screen into the file; a capture that fails fails the stage
	bounded "the capture ($2)" grim -t ppm "$out/$1.ppm" || fail "$2" "no capture (grim failed)"
}
hash_of() { sha256 -q "$out/$1.ppm"; }
not_black() { [ "$(tr -d '\000' < "$out/$1.ppm" | wc -c)" -gt "$SHOT_MIN_BYTES" ]; }
is_solid() { # FRAME COLOUR: every pixel of the ppm is the colour
	python3 -I -c 'import sys
d = open(sys.argv[1], "rb").read()
parts = d.split(None, 4)
body = d[len(d) - int(parts[1]) * int(parts[2]) * 3:]
want = bytes.fromhex(sys.argv[2])
sys.exit(0 if body and all(body[i:i + 3] == want for i in range(0, len(body), 3)) else 1)' "$out/$1.ppm" "$2"
}
active_vt() { vidcontrol -i active < "$CONSOLE" 2> /dev/null | tr -d '[:space:]'; }
vt_go() { # WINDOW STAGE: switch and wait until it is the active one
	bounded "the switch to window $1" vidcontrol -s "$1" < "$CONSOLE" > /dev/null 2>&1 || fail "$2" "the switch to VT window $1 was refused"
	_w=0
	while [ "$(active_vt)" != "$1" ]; do
		[ "$_w" -lt "$VT_SWITCH_SECONDS" ] || fail "$2" "VT window $1 did not become the active one in $VT_SWITCH_SECONDS s"
		sleep 1
		_w=$((_w + 1))
	done
	sleep "$LOCK_SETTLE_SECONDS"
}
outputs_active() { # the compositor still has an active output with a mode
	swaymsg -r -s "$SWAYSOCK" -t get_outputs 2> /dev/null | python3 -I -c 'import json, sys
try:
	outs = json.load(sys.stdin)
except ValueError:
	outs = []
sys.exit(0 if any(o.get("active") and o.get("current_mode") for o in outs) else 1)'
}

[ -n "${APPC_HOME_VT:-}" ] && [ -n "${APPC_KIT_VT:-}" ] || { echo "harness-error: APPC_HOME_VT and APPC_KIT_VT name the windows of the console and of the cells; run.sh sets them"; exit "$EXIT_HARNESS"; }

# 1 desktop
grab frame-desktop desktop
is_solid frame-desktop "$(printf '%s' "$FRAME_COLOUR")" || fail desktop "the frame is not the solid colour $FRAME_COLOUR"
not_black frame-desktop || fail desktop "the frame is black"

# 2 locked: swaylock writes a newline to the readiness descriptor once the compositor reports the session locked
ready_pipe=$out/swaylock.$$.ready
rm -f "$ready_pipe"
mkfifo "$ready_pipe" || { echo "harness-error: cannot make $ready_pipe"; exit "$EXIT_HARNESS"; }
# the descriptor number is part of the redirection syntax, so the line goes through eval
eval "swaylock -R $READY_FD -c $LOCK_COLOUR $READY_FD> \"\$ready_pipe\" > \"\$lock_log\" 2>&1 &"
locker=$!
_ready=$(timeout -k "$KILL_GRACE_SECONDS" "$STEP_TIMEOUT_SECONDS" sh -c 'dd bs=1 count=1 2> /dev/null | wc -c' < "$ready_pipe")
if [ "${_ready:-0}" -lt "$READY_BYTES" ]; then
	if locker_alive; then fail locked "swaylock did not report the session locked within $STEP_TIMEOUT_SECONDS s: $(tail -n 1 "$lock_log" 2> /dev/null)"; fi
	fail locked "swaylock ended before it locked: $(tail -n 1 "$lock_log" 2> /dev/null)"
fi
sleep "$LOCK_SETTLE_SECONDS"
grab frame-locked locked
not_black frame-locked || fail locked "the lock frame is black"
[ "$(hash_of frame-locked)" != "$(hash_of frame-desktop)" ] || fail locked "the frame did not change when the session was locked"
locker_alive || fail locked "swaylock is not running after it locked"

# 3 away and back
vt_go "$APPC_HOME_VT" away
vt_go "$APPC_KIT_VT" back
outputs_active || fail back "no active output after the return to the VT of the cells"
grab frame-locked-again back
[ "$(hash_of frame-locked-again)" = "$(hash_of frame-locked)" ] || fail back "the locked frame changed across the switch away and back"
locker_alive || fail back "swaylock ended during the switch: the session is no longer locked"

# 4 unlock through PAM: the password typed into the lock screen, then Return
# the password reaches wtype on standard input from a file only this user can read, removed at once: a pipe would run
# the bounded call in a subshell, where a timeout could not end the step
typed=$out/typed.$$
( umask 077; printf '%s' "$password" > "$typed" ) || { echo "harness-error: cannot write $typed"; exit "$EXIT_HARNESS"; }
password=
bounded "typing the password" wtype - < "$typed"
_trc=$?
rm -f "$typed"
[ "$_trc" -eq 0 ] || fail unlock "wtype could not type the password"
bounded "pressing Return" wtype -k Return || fail unlock "wtype could not press Return"
_w=0
while locker_alive && [ "$_w" -lt "$UNLOCK_SECONDS" ]; do
	sleep 1
	_w=$((_w + 1))
done
if locker_alive; then
	echo "vt-return.sh: unlock refused: swaylock is still running $UNLOCK_SECONDS s after the password was typed: $(tail -n 1 "$lock_log" 2> /dev/null)"
	exit "$EXIT_UNLOCK_REFUSED"
fi
wait "$locker" 2> /dev/null
_lrc=$?
locker=
[ "$_lrc" -le "$STATUS_SIGNAL_BASE" ] || fail unlock "swaylock ended by signal $((_lrc - STATUS_SIGNAL_BASE)): a crash, not an unlock"
[ "$_lrc" -eq 0 ] || fail unlock "swaylock exited with status $_lrc: $(tail -n 1 "$lock_log" 2> /dev/null)"

# 5 desktop again
sleep "$LOCK_SETTLE_SECONDS"
grab frame-unlocked unlocked
[ "$(hash_of frame-unlocked)" = "$(hash_of frame-desktop)" ] || fail unlocked "the desktop after the unlock is not the desktop before the lock"
echo "vt-return-ok frames=$FRAMES"

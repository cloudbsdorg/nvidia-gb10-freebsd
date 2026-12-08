#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# vt-return.sh - inside a running compositor (run it through with-sway.sh): switch to another virtual
# terminal and back, then capture the screen.  A step of tests/app-compat (the row vt-return names).
#
# Usage: vt-return.sh
# Environment: WAYLAND_DISPLAY (with-sway.sh sets it), XDG_RUNTIME_DIR (with-sway.sh sets it), APPC_OUT
#   (a writable directory, owned by the runner), APPC_LOCK (no: the session is not locked; any other
#   value or none: the lock is requested, the default), APPC_CONSOLE, APPC_STEP_TIMEOUT_SECONDS (the
#   limit of each step here).
# Output: "vt-return-ok" when both switches worked and the capture after the return is not black.
# Exit: 0 ok; 1 a switch was refused or the screen is black after the return (the message says which);
#   2 on a usage or setup error; 3 the lock was requested and could not be made, or a step did not
#   answer within its limit: a harness error, said as such and naming the step.

set -u
LC_ALL=C
export LC_ALL

OTHER_VT=2		# the terminal switched to
HOME_VT=1		# the terminal switched back to
SETTLE_SECONDS=2	# how long each side is given to take the display
SHOT_MIN_BYTES=64	# bytes that are not zero in the capture; fewer is a black frame
CONSOLE=${APPC_CONSOLE:-/dev/console}
LOCK_COLOUR=333333	# a lock screen that is not black
STEP_TIMEOUT_SECONDS=${APPC_STEP_TIMEOUT_SECONDS:-15}	# how long one step here may take
KILL_GRACE_SECONDS=5	# how long it may take to leave after the stop signal
STATUS_TIMED_OUT=124	# timeout(1): the command was stopped at the deadline
STATUS_KILLED=137	# timeout(1): the command had to be killed after the stop signal
EXIT_FAILED=1
EXIT_USAGE=2
EXIT_HARNESS=3
MODE_GROUP_WRITE=0020	# the group write bit
MODE_OTHER_WRITE=0002	# the write bit of everyone else
MODE_STICKY=1000	# the sticky bit
READY_FD=3		# the descriptor swaylock writes its readiness newline to
READY_BYTES=1		# the newline swaylock writes when the session is locked

# the step limit is a knob: a value that is not a positive integer would make timeout(1) fail, and
# the failure would be read as a refused switch or a missing capture, so refuse it here
case $STEP_TIMEOUT_SECONDS in
'' | *[!0-9]*)
	echo "harness-error: APPC_STEP_TIMEOUT_SECONDS must be a positive integer (for example, 15)" >&2
	exit "$EXIT_HARNESS"
	;;
esac
[ "$STEP_TIMEOUT_SECONDS" -gt 0 ] || {
	echo "harness-error: APPC_STEP_TIMEOUT_SECONDS must be a positive integer (for example, 15)" >&2
	exit "$EXIT_HARNESS"
}

out=${APPC_OUT:-}
[ -n "$out" ] && [ -d "$out" ] || { echo "vt-return.sh: APPC_OUT must name a directory" >&2; exit "$EXIT_USAGE"; }
# the output directory holds the locker's log, its readiness pipe and the capture: it must belong to
# the runner and not be writable by group or others, so a planted symlink cannot redirect a write
_owner=$(stat -f '%Su' "$out" 2> /dev/null)
_me=$(id -un 2> /dev/null)
[ "$_owner" = "$_me" ] || { echo "harness-error: APPC_OUT is owned by ${_owner:-another user}, not $_me: point APPC_OUT at a directory $_me owns" >&2; exit "$EXIT_HARNESS"; }
if [ -n "$(find "$out" -maxdepth 0 \( -perm -$MODE_GROUP_WRITE -o -perm -$MODE_OTHER_WRITE \) 2> /dev/null)" ]; then
	echo "harness-error: APPC_OUT is writable by group or others: remove the group and other write permission (chmod go-w \"\$APPC_OUT\")" >&2
	exit "$EXIT_HARNESS"
fi

# every ancestor of the output directory must belong to the runner or root and not be writable by group
# or others (a sticky directory excepted): another user who can write one could rename the directory
# after the check above and put their own, with a symlink to a file the runner may write, in its place
_walk=$(cd "$out" && pwd -P) || { echo "harness-error: cannot resolve APPC_OUT" >&2; exit "$EXIT_HARNESS"; }
out=$_walk	# from here on the step uses the path that was checked, not a symlink that could be re-pointed
while [ "$_walk" != / ]; do
	_walk=$(dirname "$_walk")
	_wowner=$(stat -f '%Su' "$_walk" 2> /dev/null)
	if [ "$_wowner" != "$_me" ] && [ "$_wowner" != root ]; then
		echo "harness-error: $_walk is owned by ${_wowner:-another user}, not $_me or root" >&2
		exit "$EXIT_HARNESS"
	fi
	if [ -n "$(find "$_walk" -maxdepth 0 \( -perm -$MODE_GROUP_WRITE -o -perm -$MODE_OTHER_WRITE \) ! -perm -$MODE_STICKY 2> /dev/null)" ]; then
		echo "harness-error: $_walk is writable by group or others" >&2
		exit "$EXIT_HARNESS"
	fi
done

bounded() { # NAME COMMAND [ARG...]: run the command under the step limit; a timeout is a harness error naming it
	_name=$1
	shift
	_t0=$(date +%s)
	timeout -k "$KILL_GRACE_SECONDS" "$STEP_TIMEOUT_SECONDS" "$@"
	_rc=$?
	_secs=$(($(date +%s) - _t0))
	case $_rc in
	"$STATUS_TIMED_OUT" | "$STATUS_KILLED")
		# 124 and 137 are also ordinary exit statuses: only a command that used the whole limit
		# was stopped by timeout(1)
		if [ "$_secs" -ge "$STEP_TIMEOUT_SECONDS" ]; then
			echo "harness-error: $_name did not answer within $STEP_TIMEOUT_SECONDS s"
			exit "$EXIT_HARNESS"
		fi
		;;
	esac
	return "$_rc"
}

locker=
ready_pipe=
unlock() { # take the lock off without a password: swaylock unlocks on the unlock signal, with no PAM involved
	locker_alive || return 0
	kill -USR1 "$locker" 2> /dev/null
	_waited=0
	while locker_alive && [ "$_waited" -lt "$KILL_GRACE_SECONDS" ]; do
		sleep 1
		_waited=$((_waited + 1))
	done
	locker_alive && { kill "$locker" 2> /dev/null; sleep 1; kill -KILL "$locker" 2> /dev/null; }
	wait "$locker" 2> /dev/null
	return 0
}
cleanup() {
	[ -z "$locker" ] || unlock
	[ -z "$ready_pipe" ] || rm -f "$ready_pipe"
}
trap cleanup EXIT
trap 'exit 130' HUP INT TERM

locker_alive() {
	[ -z "$locker" ] || kill -0 "$locker" 2> /dev/null
}
check_locker() { # the lock must still be held when the next step starts
	locker_alive || { echo "harness-error: swaylock exited before the step finished"; exit "$EXIT_HARNESS"; }
}

switch() { # VT
	check_locker
	bounded "the switch to VT $1" vidcontrol -s "$1" < "$CONSOLE"
	_rc=$?
	[ "$_rc" -eq 0 ] || { echo "vt-return.sh: the switch to VT $1 was refused"; exit "$EXIT_FAILED"; }
	sleep "$SETTLE_SECONDS"
}

# a locked session: the screen locker holds the compositor locked across the switches.  It runs in the
# foreground (swaylock daemonizes only with -f, which would leave $! naming the launcher, not the
# locker), in the background so the step can go on, and it stays alive for the whole step: only the
# switches and the capture are bounded.  -R makes swaylock write a newline once the compositor reports
# the session locked, so the switches wait for the lock itself, not for a process to exist.  Nobody types
# a password in a run over ssh (the stock PAM stack of swaylock fails at pam_sm_setcred there: "pam_get_authtok(): authentication
# token not available"), so the lock is taken off by the unlock signal (SIGUSR1), sent when the step ends,
# after the check that the lock was up; PAM is never asked.
if [ "${APPC_LOCK:-yes}" != no ]; then
	command -v swaylock > /dev/null 2>&1 || { echo "harness-error: swaylock is not installed and the lock is requested (APPC_LOCK=no skips it)"; exit "$EXIT_HARNESS"; }
	_lock_log=$(mktemp "$out/swaylock.XXXXXX") || { echo "harness-error: cannot make a log in $out"; exit "$EXIT_HARNESS"; }
	ready_pipe=$out/swaylock.$$.ready
	rm -f "$ready_pipe"
	mkfifo "$ready_pipe" || { echo "harness-error: cannot make $ready_pipe"; exit "$EXIT_HARNESS"; }
	# the descriptor number is part of the redirection syntax, so the line goes through eval
	eval "swaylock -R $READY_FD -c \"\$LOCK_COLOUR\" $READY_FD> \"\$ready_pipe\" > \"\$_lock_log\" 2>&1 &"
	locker=$!
	# read one byte and count it: a command substitution would strip the newline and report nothing
	_ready_bytes=$(timeout -k "$KILL_GRACE_SECONDS" "$STEP_TIMEOUT_SECONDS" sh -c 'dd bs=1 count=1 2> /dev/null | wc -c' < "$ready_pipe")
	_rc=$?
	if [ "$_rc" -ne 0 ] || [ "${_ready_bytes:-0}" -lt "$READY_BYTES" ]; then
		if kill -0 "$locker" 2> /dev/null; then
			echo "harness-error: swaylock did not lock within $STEP_TIMEOUT_SECONDS s: $(tail -n 1 "$_lock_log" 2> /dev/null)"
		else
			echo "harness-error: swaylock failed: $(tail -n 1 "$_lock_log" 2> /dev/null)"
		fi
		exit "$EXIT_HARNESS"
	fi
fi

switch "$OTHER_VT"
switch "$HOME_VT"
shot=$(mktemp "$out/after-return.XXXXXX") || { echo "harness-error: cannot make a capture file in $out"; exit "$EXIT_HARNESS"; }
bounded "the capture after the return" grim -t ppm "$shot"
_rc=$?
[ "$_rc" -eq 0 ] || { echo "vt-return.sh: no capture after the return"; exit "$EXIT_FAILED"; }
check_locker
if [ "$(tr -d '\000' < "$shot" | wc -c)" -le "$SHOT_MIN_BYTES" ]; then
	echo "vt-return.sh: the screen is black after the return to VT $HOME_VT"
	exit "$EXIT_FAILED"
fi
echo vt-return-ok

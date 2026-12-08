#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# app_compat_wayfire_test.sh - tests/app-compat/steps/with-wayfire.sh (Track #2763) with a fake compositor and a fake
# wlr-randr: no module, no root, no display.  The fake binds the Wayland socket the way wayfire does and leaves on
# SIGTERM.  Cases: the generated configuration, the card the compositor is told to use, the private runtime directory
# and the socket limit, readiness (an enabled output with a current mode, read from wlr-randr), what the step reports
# about the compositor (one that dies, or does not leave cleanly, fails the step), every usage and setup error, and the
# library's refusal of a step that lacks a hook.  Shared fixtures: tests/lib/app_compat_fakes.sh.
# Run: sh tests/app_compat_wayfire_test.sh   (as a normal user; scratch under TMPDIR or tmp/)

. "$(dirname -- "$0")/lib/app_compat_fakes.sh"

STEP=$KIT/steps/with-wayfire.sh
OVERLAP_SECONDS=1	# how long each of two concurrent steps keeps its compositor, so the two overlap
READY_SECONDS=3	# the budget the suite gives the step to show an active output (APPC_READY_SECONDS)
DIE_SECONDS=4	# longer than the fake compositor's 2 s before it dies by a signal
make_wayfire_fakes "$W/bin-w"
mkdir -p "$W/run-w" "$W/out-w"
BASE=$(mktemp -d /var/tmp/appc-wayfire.XXXXXX) || exit 99
trap 'rm -rf "$W" "$BASE"' EXIT
export APPC_OUT=$W/out-w XDG_RUNTIME_DIR=$W/run-w APPC_DRM_NODE=/dev/dri/cardX APPC_WAYFIRE_RUNTIME_BASE=$BASE APPC_READY_SECONDS=$READY_SECONDS
runstep() { # NAME [VAR=VALUE...] -- COMMAND...: the step with the fakes first on the PATH; output in $W/NAME.out
	_n=$1
	shift
	_pre=
	while [ "$1" != -- ]; do
		_pre="$_pre $1"
		shift
	done
	shift
	env PATH="$W/bin-w:$PATH" $_pre sh "$STEP" "$@" > "$W/$_n.out" 2>&1
}

# ---- a compositor with an enabled output and a mode is ready; the command's status is the step's ----------------------
runstep a1 -- sh -c 'echo "socket is $WAYLAND_DISPLAY"; echo "runtime=$XDG_RUNTIME_DIR"; echo "sway=${SWAYSOCK:-unset}"; exit 4'
expect_rc "a: the step passes the exit status of the command" $? 4
expect_in "a: it says the compositor is ready, with the output count and the socket" "$W/a1.out" '^wayfire-ready outputs=1 socket=wayland-1$'
expect_in "a: the command ran with WAYLAND_DISPLAY set" "$W/a1.out" '^socket is wayland-1$'
expect_in "a: and no sway socket" "$W/a1.out" '^sway=unset$'
runtime_under "a: the command's runtime directory is private, under the base" "$W/a1.out" "$BASE" wayfire.
if ls "$BASE"/wayfire.* > /dev/null 2>&1; then bad "a: the private directory was left behind"; else ok "a: the private directory is removed"; fi
PATH=$W/bin-w:$PATH sh "$STEP" true > "$W/a2.out" 2>&1
expect_rc "a: a command that succeeds gives status 0" $? 0
# the generated configuration: a solid colour, no panel, no plugin that draws one
expect_in "a: the configuration paints the frame colour (opaque)" "$W/out-w/wayfire.conf" '^background_color = #[0-9a-f]{6}ff$'
expect_in "a: and loads no plugin" "$W/out-w/wayfire.conf" '^plugins = $'
expect_not_in "a: and starts no panel or autostart" "$W/out-w/wayfire.conf" 'autostart|wf-panel|wf-background'
# the compositor is told which card is the one under test, and the configuration file
runstep a3 FK_WAYFIRE_LOG=$W/w.log -- true
expect_in "a: the compositor gets the node as WLR_DRM_DEVICES" "$W/w.log" '^devices=/dev/dri/cardX$'
expect_in "a: and the generated configuration with -c" "$W/w.log" "^args=-c $W/out-w/wayfire.conf\$"
_rt=$(sed -n "s/^runtime=//p" "$W/w.log")
expect_in "a: and a data home inside the private runtime directory, never the user's home" "$W/w.log" "^data=$_rt/data\$"
# a decoy socket in the caller's runtime directory is not picked
make_decoy "$W/run-w"
runstep a4 -- sh -c 'echo "display=$WAYLAND_DISPLAY"'
expect_rc "a: a decoy socket in the caller's directory does not disturb the step" $? 0
expect_in "a: the command sees the compositor's socket, not the decoy" "$W/a4.out" '^display=wayland-1$'
# two concurrent steps get distinct runtime directories
: > "$W/dirs.log"
runstep a5 FK_MARK=$W/dirs.log -- sh -c "echo \"\$XDG_RUNTIME_DIR\" >> \"\$FK_MARK\"; sleep $OVERLAP_SECONDS" &
_p1=$!
runstep a6 FK_MARK=$W/dirs.log -- sh -c "echo \"\$XDG_RUNTIME_DIR\" >> \"\$FK_MARK\"; sleep $OVERLAP_SECONDS" &
_p2=$!
wait "$_p1"; _r1=$?
wait "$_p2"; _r2=$?
expect_rc "a: two concurrent steps both finish" "$((_r1 + _r2))" 0
if [ "$(sort -u "$W/dirs.log" | wc -l | tr -d ' ')" -eq 2 ]; then ok "a: they get distinct runtime directories"; else bad "a: the concurrent steps shared a runtime directory"; fi

# ---- the socket limit and the base --------------------------------------------------------------------------------------
LONG_BASE=$W/base-long/$(printf 'b%.0s' $(seq 1 110))
mkdir -p "$LONG_BASE"
runstep b1 FK_WAYFIRE_LOG=$W/w2.log APPC_WAYFIRE_RUNTIME_BASE=$LONG_BASE -- true
expect_rc "b: a base past the socket limit exits 3" $? 3
expect_in "b: and says harness-error and names the limit" "$W/b1.out" 'harness-error: .*socket path.*limit'
if [ -e "$W/w2.log" ]; then bad "b: the compositor was started"; else ok "b: the compositor was not started"; fi
runstep b2 APPC_WAYFIRE_RUNTIME_BASE=relative -- true
expect_rc "b: a relative base is refused with exit 2" $? 2
expect_in "b: and the message says the base must be absolute" "$W/b2.out" 'APPC_WAYFIRE_RUNTIME_BASE must be an absolute path'
runstep b3 APPC_WAYFIRE_RUNTIME_BASE=$BASE/missing -- true
expect_rc "b: a base that does not exist exits 2" $? 2
expect_in "b: and says the directory must exist and be writable" "$W/b3.out" 'cannot make a runtime directory under'
# the boundary is the whole socket path (base, private directory wayfire.XXXXXX, longest socket name), limit and name from lib/words.sh: a base of
# (limit - 16 - length of the name) characters makes exactly the limit; one more is past it
SOCKET_LIMIT=$(HERE=$KIT; . "$KIT/lib/words.sh"; echo "$SUN_PATH_CHARS_MAX")
PREFIX=wayfire.
SUFFIX_LENGTH=$(HERE=$KIT; . "$KIT/lib/words.sh"; echo "$RUNTIME_SUFFIX_LENGTH")
LONGEST_NAME=$(HERE=$KIT; . "$KIT/lib/words.sh"; echo "$WAYFIRE_SOCKET_NAME_LONGEST")
_pad() { # LENGTH: a directory under BASE whose whole path is LENGTH characters
	_n=$(($1 - ${#BASE} - 1))
	_d=$BASE/$(printf 'p%.0s' $(seq 1 "$_n"))
	mkdir -p "$_d" && printf '%s\n' "$_d"
}
_max=$((SOCKET_LIMIT - 1 - ${#PREFIX} - SUFFIX_LENGTH - 1 - ${#LONGEST_NAME}))
runstep b4 APPC_WAYFIRE_RUNTIME_BASE=$(_pad "$_max") -- true
expect_rc "b: a base of $_max characters (a socket path of exactly $SOCKET_LIMIT) starts" $? 0
runstep b5 APPC_WAYFIRE_RUNTIME_BASE=$(_pad "$((_max + 1))") -- true
expect_rc "b: a base of $((_max + 1)) characters is refused" $? 3
expect_in "b: and the message says the base may have at most $_max characters" "$W/b5.out" "at most $_max characters"

# ---- readiness is read from the compositor: an enabled output with a current mode --------------------------------------
for _mode in none disabled nomode; do
	: > "$W/mark.log"
	runstep c1-$_mode FK_OUTPUTS=$_mode FK_MARK=$W/mark.log -- sh -c 'echo ran >> "$FK_MARK"'
	expect_rc "c: outputs '$_mode' are not ready: exit 1" $? 1
	expect_in "c: and the step says no output became active ($_mode)" "$W/c1-$_mode.out" 'no output became active'
	expect_not_in "c: and the command did not run ($_mode)" "$W/mark.log" '^ran$'
done
# the budget is elapsed time: a probe that hangs for its whole PROBE_SECONDS must not stretch the wait.  The fake
# wlr-randr appends the second of every call to FK_PROBE_LOG, so the probes themselves are measured (the step's own
# start and finish are not part of the wait): no probe may be started once the budget has run out, and only the one
# that was running then may finish after it -- the wait is at most the budget plus one probe.
: > "$W/probe.log"
runstep c2 FK_RANDR_HANG=1 FK_PROBE_LOG=$W/probe.log -- true
_rc=$?
expect_rc "c: a wlr-randr that never answers ends the step with exit 1" "$_rc" 1
expect_in "c: and the step names the log" "$W/c2.out" '^full log: '
_first=$(head -n 1 "$W/probe.log" 2> /dev/null)
_last=$(tail -n 1 "$W/probe.log" 2> /dev/null)
_span=$((${_last:-0} - ${_first:-0}))
if [ -z "$_first" ]; then
	bad "c: no probe was recorded in $W/probe.log: the fake wlr-randr must append the second of each call"
elif [ "$_span" -le "$READY_SECONDS" ]; then
	ok "c: no probe was started after the budget ran out (the probes span $_span s of $READY_SECONDS)"
else
	bad "c: the probes of $W/probe.log span $_span s, more than the budget $READY_SECONDS: a probe was started after it ran out"
fi
runstep c3 FK_WAYFIRE_MODE=die-early -- true
expect_rc "c: a compositor that ends before it is ready exits 1" $? 1
expect_in "c: and its status and last log line are reported" "$W/c3.out" 'it exited with status 1'
expect_in "c: the last log line is printed" "$W/c3.out" 'cannot open the seat'
for _bad in abc 0 -2; do
	runstep c4 APPC_READY_SECONDS=$_bad -- true
	expect_rc "c: APPC_READY_SECONDS=$_bad is refused with exit 2" $? 2
	expect_in "c: and the message names the variable ($_bad)" "$W/c4.out" 'APPC_READY_SECONDS must be a positive'
done

# ---- the compositor's end is read --------------------------------------------------------------------------------------
runstep d1 FK_WAYFIRE_MODE=die-signal -- sh -c "sleep $DIE_SECONDS; exit 0"
expect_rc "d: a compositor that died by a signal fails the step although the command exited 0" $? 4
expect_in "d: and the step names the signal" "$W/d1.out" 'died during the command: it ended by signal 11'
runstep d2 FK_WAYFIRE_EXIT=3 -- true
expect_rc "d: a compositor that exits non-zero when asked fails the step" $? 4
expect_in "d: and the step names its status" "$W/d2.out" 'did not leave cleanly when asked: it exited with status 3'
runstep d3 FK_WAYFIRE_MODE=ignore-term -- true
expect_rc "d: a compositor that does not leave when asked fails the step" $? 4
expect_in "d: and the step names the signal that ended it" "$W/d3.out" 'did not leave cleanly when asked: it ended by signal'
runstep d4 -- sh -c 'exit 5'
expect_rc "d: a compositor that leaves cleanly gives the status of the command" $? 5
if ls "$BASE"/wayfire.* > /dev/null 2>&1; then bad "d: a runtime directory was left behind"; else ok "d: no runtime directory is left behind after the failures"; fi

# ---- usage and setup errors --------------------------------------------------------------------------------------------
env -u XDG_RUNTIME_DIR PATH=$W/bin-w:$PATH sh "$STEP" true > "$W/e1.out" 2>&1
expect_rc "e: no XDG_RUNTIME_DIR exits 2" $? 2
expect_in "e: and names the variable" "$W/e1.out" 'XDG_RUNTIME_DIR must name a directory'
env -u APPC_OUT PATH=$W/bin-w:$PATH sh "$STEP" true > "$W/e2.out" 2>&1
expect_rc "e: no APPC_OUT exits 2" $? 2
expect_in "e: and names the variable" "$W/e2.out" 'APPC_OUT must name a directory'
PATH=$W/bin-w:$PATH sh "$STEP" > "$W/e3.out" 2>&1
expect_rc "e: no command exits 2" $? 2
expect_in "e: and prints the usage" "$W/e3.out" '^usage: with-wayfire.sh COMMAND'
env -u APPC_DRM_NODE FK_WAYFIRE_LOG=$W/w3.log APPC_DRI_DIR=$W/no-dri PATH=$W/bin-w:$PATH sh "$STEP" true > "$W/e4.out" 2>&1
expect_rc "e: no node, and none found, exits 1" $? 1
expect_in "e: and says so" "$W/e4.out" 'no DRM node for the card under test'
if [ -e "$W/w3.log" ]; then bad "e: the compositor was started with no node"; else ok "e: the compositor was not started with no node"; fi

# ---- the library refuses a step that lacks a hook, before it does anything ---------------------------------------------
cat > "$W/step-nohook.sh" <<EOF3
HERE=$KIT
. "\$HERE/lib/words.sh"
COMP_STEP=step-nohook.sh
COMP_PROGRAM=stub
COMP_RUNTIME_PREFIX=stub.
COMP_RUNTIME_BASE_VAR=APPC_STUB_RUNTIME_BASE
COMP_SOCKET_LONGEST=wayland-32
comp_write_config() { : > "\$1"; }
comp_launch() { echo launched >> "$W/launch.log"; sleep 30 & }
. "\$HERE/lib/compositor.sh"
EOF3
: > "$W/launch.log"
APPC_STUB_RUNTIME_BASE=$BASE sh "$W/step-nohook.sh" true > "$W/f1.out" 2>&1
expect_rc "f: a step with missing hooks exits 2" $? 2
expect_in "f: and the message names a missing hook" "$W/f1.out" 'step-nohook.sh: hook comp_find_sockets is not defined'
expect_not_in "f: and nothing was launched" "$W/launch.log" 'launched'
sed -i '' 's/^COMP_RUNTIME_BASE_VAR=.*/COMP_RUNTIME_BASE_VAR=BAD-NAME/' "$W/step-nohook.sh"
sh "$W/step-nohook.sh" true > "$W/f2.out" 2>&1
expect_rc "f: a runtime base variable that is not a variable name exits 2" $? 2
expect_in "f: and the message names the variable" "$W/f2.out" 'COMP_RUNTIME_BASE_VAR .* is not a variable name'
sed -i '' 's/^COMP_RUNTIME_BASE_VAR=.*/COMP_RUNTIME_BASE_VAR=9BASE/' "$W/step-nohook.sh"
sh "$W/step-nohook.sh" true > "$W/f2b.out" 2>&1
expect_rc "f: a runtime base variable that starts with a digit exits 2" $? 2
expect_in "f: and the message says it is not a variable name" "$W/f2b.out" 'COMP_RUNTIME_BASE_VAR .* is not a variable name'
sed -i '' 's/^COMP_PROGRAM=.*/COMP_PROGRAM=/' "$W/step-nohook.sh"
sh "$W/step-nohook.sh" true > "$W/f3.out" 2>&1
expect_rc "f: an empty COMP_PROGRAM exits 2" $? 2
expect_in "f: and the message names the variable" "$W/f3.out" 'COMP_PROGRAM must be set'

# ---- the preflight knows wayfire as a compositor -----------------------------------------------------------------------
# rows_blocked ROWS: the reasons the preflight gives for the rows, with the seat missing and the rest present
rows_blocked() { # ROWS
	(
		HERE=$KIT
		. "$KIT/lib/preflight.sh"
		for _r in $PREFLIGHT_REQUIREMENTS; do
			preflight_set "$_r" "$PREFLIGHT_PRESENT" "" "" ""
		done
		preflight_set "$REQ_SEATD" "$PREFLIGHT_MISSING" "" "the seat daemon is not running" ""
		preflight_blocked_rows=
		preflight_blocked_reasons=
		preflight_rows_blocked "$1" ""
		printf '%s' "$preflight_blocked_reasons"
	)
}
WROWS=$(printf '%s\n' \
	"wayfire-row${TAB}wayfire,wlr-randr${TAB}wayfire,wlr-randr${TAB}kms-modeset${TAB}sh \"\$APPC_DIR/steps/with-wayfire.sh\" true${TAB}line${TAB}^wayfire-ready${TAB}works${TAB}works${TAB}works${TAB}driver${TAB}a wayfire row" \
	"wayfire-direct${TAB}wayfire${TAB}wayfire${TAB}kms-modeset${TAB}sh -c \"wayfire\"${TAB}line${TAB}^wayfire-ready${TAB}works${TAB}works${TAB}works${TAB}driver${TAB}a wayfire row that names no step" \
	"wayfire-undeclared${TAB}-${TAB}sh${TAB}kms-modeset${TAB}sh \"\$APPC_DIR/steps/with-wayfire.sh\" true${TAB}line${TAB}^wayfire-ready${TAB}works${TAB}works${TAB}works${TAB}driver${TAB}a row that runs the step and declares no wayfire" \
	"plain-row${TAB}-${TAB}sh${TAB}gpu-report${TAB}true${TAB}exit${TAB}-${TAB}works${TAB}works${TAB}works${TAB}driver${TAB}a row that names no compositor")
rows_blocked "$WROWS" > "$W/g1.out"
expect_in "g: a row that names wayfire needs the seat" "$W/g1.out" '^wayfire-row: not run: seatd: '
expect_in "g: and so does one that names wayfire and no step" "$W/g1.out" '^wayfire-direct: not run: seatd: '
expect_in "g: a row that runs with-wayfire.sh without declaring wayfire is refused" "$W/g1.out" '^wayfire-undeclared: not run: the row runs with-wayfire.sh but does not declare wayfire'
expect_not_in "g: a row that names no compositor is not held back by the seat" "$W/g1.out" 'plain-row'

PASSED=$(grep -c '^ok$' "$TALLY")
FAILED=$(grep -c '^bad$' "$TALLY")
printf 'app-compat wayfire: %d ok, %d failed\n' "$PASSED" "$FAILED"
[ "$FAILED" -eq 0 ] && [ "$PASSED" -gt 0 ]

#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# app_compat_xorg_test.sh - the generated X server configuration of tests/app-compat (Track #2375): where the runner
# places it for the setuid wrapper, and that every cell finds only its own file.  Case (i).
# Shared fixtures: tests/lib/app_compat_fakes.sh.  The runner itself is tests/app_compat_run_test.sh.
# Run: sh tests/app_compat_xorg_test.sh   (as a normal user; scratch under TMPDIR or tmp/)

. "$(dirname -- "$0")/lib/app_compat_fakes.sh"

# ---- (i) the Xorg configuration under the setuid wrapper ------------------------------------------------
# The runner places the generated configuration under the X server's search directory, passes the
# relative path, and removes the file when the cell ends, also on failure and on a signal.  Every
# cell must find only its own file (an end-of-run cleanup would leave an earlier cell's file), and
# the kit's directory must survive.  The root identity keeps working.  Without the placement base
# (the runner is not root, or a test hook) the step keeps its absolute path.
XORG_BASE=$W/etc-x11
mkdir -p "$XORG_BASE/app-compat"
( unset APPC_XORG_CONFIG_BASE; HERE=$KIT; . "$KIT/lib/xorg-config.sh"; printf '%s\n' "$XORG_CONFIG_BASE" ) > "$W/xorg-base"
expect_in "i: the production X server search directory is /usr/local/etc/X11" "$W/xorg-base" '^/usr/local/etc/X11$'
# the placement rule: a root runner places, a runner that names a placement base places, and a
# runner that is neither keeps the step's absolute path (this suite runs as a normal user)
if ( unset APPC_XORG_CONFIG_BASE; HERE=$KIT; . "$KIT/lib/xorg-config.sh"; xorg_config_placeable ); then
	bad "i: a normal user with no placement base must not place"
else
	ok "i: a normal user with no placement base does not place"
fi
# a runner that is not root and has no placement base cannot give the setuid wrapper a relative
# -config: the Xorg cell is refused with the reason, never started with an absolute path (the failure
# on the real hosts); only the test hooks keep the absolute path
( unset APPC_XORG_CONFIG_BASE; hooks=0; HERE=$KIT; . "$KIT/lib/xorg-config.sh"; xorg_config_for_cell app session 1 root > /dev/null 2>&1; _rc=$?; printf '%s %s\n' "$_rc" "$xorg_config_error" ) > "$W/xorg-noplace"
expect_in "i: a non-root runner with no placement base refuses the Xorg cell" "$W/xorg-noplace" "^2 "
expect_in "i: and says why, naming the elevated privileges and run.sh -p" "$W/xorg-noplace" 'elevated privileges.*run.sh -p'
( unset APPC_XORG_CONFIG_BASE; hooks=1; HERE=$KIT; . "$KIT/lib/xorg-config.sh"; xorg_config_for_cell app session 1 root > /dev/null 2>&1; echo "$?" ) > "$W/xorg-noplace-h"
expect_in "i: the test hooks keep the absolute path (placed, nothing to place)" "$W/xorg-noplace-h" '^0$'
if ( APPC_XORG_CONFIG_BASE=$XORG_BASE; HERE=$KIT; . "$KIT/lib/xorg-config.sh"; xorg_config_placeable ); then
	ok "i: a runner that names a placement base places"
else
	bad "i: a runner that names a placement base does not place"
fi
mkdir -p "$W/bin-id"
printf '#!/bin/sh\n[ "$1" = -u ] && { echo 0; exit 0; }\nexec /usr/bin/id "$@"\n' > "$W/bin-id/id"
chmod 755 "$W/bin-id/id"
if ( APPC_XORG_CONFIG_BASE= PATH=$W/bin-id:$PATH; HERE=$KIT; . "$KIT/lib/xorg-config.sh"; xorg_config_placeable ); then
	ok "i: a root runner places without a placement base"
else
	bad "i: a root runner does not place"
fi
# the file name is one path component: a row or an identity with a slash or a space cannot make a
# directory or a second argument for the server
( HERE=$KIT; . "$KIT/lib/xorg-config.sh"; xorg_run_id=run1; xorg_config_relative 'a/b' 'x y' ) > "$W/xorg-rel"
expect_in "i: the file name is one component, made safe" "$W/xorg-rel" '^app-compat/run1\.[A-Za-z0-9._-]+\.a_b\.x_y\.conf$'
# two runs get different names: the run token is process-unique, so concurrent runs with the same
# output basename do not overwrite or remove each other's file
( HERE=$KIT; . "$KIT/lib/xorg-config.sh"; xorg_run_id=run1; xorg_run_token=one; xorg_config_relative app ident ) > "$W/rel-a"
( HERE=$KIT; . "$KIT/lib/xorg-config.sh"; xorg_run_id=run1; xorg_run_token=two; xorg_config_relative app ident ) > "$W/rel-b"
if cmp -s "$W/rel-a" "$W/rel-b"; then
	bad "i: two runs with the same basename get the same file name"
else
	ok "i: two runs with the same basename get different file names"
fi
# the run token is sanitized too: a slash in an inherited value cannot add a path component
( HERE=$KIT; . "$KIT/lib/xorg-config.sh"; xorg_run_id=run1; xorg_run_token='../../escape'; xorg_config_relative app ident ) > "$W/rel-esc"
expect_in "i: the run token cannot add a path component" "$W/rel-esc" '^app-compat/run1\.[A-Za-z0-9._-]+\.app\.ident\.conf$'
expect_not_in "i: and the name has no second slash" "$W/rel-esc" '^app-compat/[^/]*/'
# a placement that fails says why, in the caller's shell (the reason is what the runner reports)
XORG_MISSING=$W/missing-x11
mkdir -p "$XORG_MISSING"
( APPC_XORG_CONFIG_BASE=$XORG_MISSING; HERE=$KIT; . "$KIT/lib/xorg-config.sh"; xorg_config_prepare app ident; printf '%s\n' "$xorg_config_error" ) > "$W/xorg-prep-fail"
expect_in "i: a missing kit directory names the directory it could not place into" "$W/xorg-prep-fail" "^the directory $XORG_MISSING/app-compat is not there$"
# a predictable destination planted as a symlink is replaced, never followed: the sentinel is unchanged
XORG_SENT=$W/xorg-sentinel
printf 'sentinel\n' > "$XORG_SENT"
( HERE=$KIT; . "$KIT/lib/xorg-config.sh"; xorg_run_id=run1; xorg_run_token=tok; xorg_config_relative app ident ) > "$W/xorg-rel2"
_rel2=$(cat "$W/xorg-rel2")
ln -sf "$XORG_SENT" "$XORG_BASE/$_rel2"
( APPC_XORG_CONFIG_BASE=$XORG_BASE; HERE=$KIT; . "$KIT/lib/xorg-config.sh"; xorg_run_id=run1; xorg_run_token=tok; xorg_config_prepare app ident ) > "$W/xorg-prep-sym" 2>&1
expect_rc "i: placement over a planted symlink succeeds" $? 0
if [ "$(cat "$XORG_SENT")" = sentinel ]; then
	ok "i: the sentinel the symlink pointed at is unchanged"
else
	bad "i: the sentinel the symlink pointed at was changed"
fi
if [ -f "$XORG_BASE/$_rel2" ] && [ ! -L "$XORG_BASE/$_rel2" ]; then
	ok "i: the published file is a regular file, not the symlink"
else
	bad "i: the published file is not a regular file"
fi
rm -f "$XORG_BASE/$_rel2"
# a failed chmod fails the placement and leaves neither the destination nor a temporary file
mkdir -p "$W/bin-chmod"
printf '#!/bin/sh\nexit 1\n' > "$W/bin-chmod/chmod"
chmod 755 "$W/bin-chmod/chmod"
( APPC_XORG_CONFIG_BASE=$XORG_BASE; PATH=$W/bin-chmod:$PATH; HERE=$KIT; . "$KIT/lib/xorg-config.sh"; xorg_run_id=run1; xorg_run_token=tok2; xorg_config_prepare app ident; _rc=$?; printf '%s\n' "$xorg_config_error"; exit "$_rc" ) > "$W/xorg-prep-chmod" 2>&1
expect_rc "i: a failed chmod fails the placement" $? 1
expect_in "i: and says the mode could not be set" "$W/xorg-prep-chmod" 'cannot set the mode'
if ls "$XORG_BASE/app-compat"/.xorg-config.* > /dev/null 2>&1; then
	bad "i: a failed placement left a temporary file"
else
	ok "i: a failed placement leaves no file"
fi
make_wrapper_xorg
cp "$W/bin-xs/Xorg" "$STAGE/Xorg"
{ mrow xorg-row - Xorg 'sh "$APPC_DIR/steps/with-xorg.sh" true' line '^xorg-ready' works works works; } > "$W/xorg.tsv"
rm -f "$W/xorg-conf" "$W/xorg-file" "$W/xorg-seen"
APPC_XORG_CONFIG_BASE=$XORG_BASE
FK_XORG_SETUID=1
FK_XORG_BASE=$XORG_BASE
FK_XORG_CONF=$W/xorg-conf
FK_XORG_FILE=$W/xorg-file
FK_XORG_SEEN=$W/xorg-seen
export APPC_XORG_CONFIG_BASE FK_XORG_SETUID FK_XORG_BASE FK_XORG_CONF FK_XORG_FILE FK_XORG_SEEN
run_it i "$W/xorg.tsv" -P "$W/probe" -C ''
expect_rc "i: a run whose Xorg row uses the placed config exits 0" "$(rc_of i)" 0
for who in session ungranted root; do
	expect_outcome i xorg-row "$who" works
done
expect_in "i: Xorg was given the exact relative name" "$W/xorg-conf" '^app-compat/[A-Za-z0-9._-]+\.[A-Za-z0-9._-]+\.xorg-row\.[a-z]+\.conf$'
expect_in "i: the config file was there when Xorg started" "$W/xorg-file" '^yes$'
# every cell found only its own file: a cleanup that ran only at the end of the run would leave the
# previous cell's file, and the listing would then hold more than one
# each of the three identities has its own file, once: a shared name or a missing identity fails
if [ -s "$W/xorg-seen" ] && seen_ok "$W/xorg-seen" ungranted session root; then
	ok "i: every identity found its own config, and only its own, in the kit directory"
else
	bad "i: a cell found another cell's config or an identity has none: $(tr '\n' ';' < "$W/xorg-seen" 2> /dev/null)"
fi
if find "$XORG_BASE/app-compat" -name '*.conf' | grep -q .; then
	bad "i: the config file is still there after the cells"
else
	ok "i: the config file is removed after the cells"
fi
if [ -d "$XORG_BASE/app-compat" ]; then
	ok "i: the kit's directory is still there after the cells"
else
	bad "i: the kit's directory was removed with the last config"
fi
_xorg_conf=$(cat "$W/xorg-conf")
if [ ! -e "$XORG_BASE/$_xorg_conf" ]; then ok "i: the exact config file is gone after the cells"; else bad "i: the exact config file is still there: $_xorg_conf"; fi
# a failure: the config is removed as well.  The command exits 1, so the cell is a harness error: the
# matrix's expected words are works, refused and n/a, and an error is never expected, so the row is
# deliberately red; this test is about the cleanup of the placed configuration.
{ mrow xorg-fail - Xorg "sh \"\$APPC_DIR/steps/with-xorg.sh\" sh -c 'exit 1'" line '^xorg-ready' works works works; } > "$W/xorg-fail.tsv"
rm -f "$W/xorg-conf" "$W/xorg-file" "$W/xorg-seen"
run_it i-fail "$W/xorg-fail.tsv" -P "$W/probe" -C ''
expect_rc "i-fail: a failing Xorg cell turns the run red" "$(rc_of i-fail)" 1
expect_outcome i-fail xorg-fail session error
expect_in "i-fail: the config file was there when Xorg started" "$W/xorg-file" '^yes$'
if [ -s "$W/xorg-seen" ] && seen_ok "$W/xorg-seen" ungranted session root; then
	ok "i: every failing identity found its own config, and only its own"
else
	bad "i: a failing cell found another cell's config: $(tr '\n' ';' < "$W/xorg-seen" 2> /dev/null)"
fi
if find "$XORG_BASE/app-compat" -name '*.conf' | grep -q .; then
	bad "i: the config file is still there after a failure"
else
	ok "i: the config file is removed after a failure"
fi
_xorg_conf=$(cat "$W/xorg-conf")
if [ ! -e "$XORG_BASE/$_xorg_conf" ]; then ok "i: the exact config file is gone after a failure"; else bad "i: the exact config file is still there: $_xorg_conf"; fi
# a signal: the config is removed on the way out
{ mrow xorg-slow - Xorg 'sh "$APPC_DIR/steps/with-xorg.sh" sleep 30' line '^xorg-ready' works works works; } > "$W/xorg-slow.tsv"
rm -f "$W/xorg-conf" "$W/xorg-file" "$W/xorg-seen"
APPC_XORG_CONFIG_BASE=$XORG_BASE FK_XORG_SETUID=1 FK_XORG_BASE=$XORG_BASE \
	FK_XORG_CONF=$W/xorg-conf FK_XORG_FILE=$W/xorg-file FK_XORG_SEEN=$W/xorg-seen \
	sh "$RUN" -u tester -S "$STAGE" -o "$W/i-slow" -m "$W/xorg-slow.tsv" -P "$W/probe" -C '' > "$W/i-slow.out" 2>&1 < /dev/null &
runner=$!
tries=0
until find "$XORG_BASE/app-compat" -name '*.conf' | grep -q . || [ "$tries" -ge 100 ]; do
	sleep 0.1
	tries=$((tries + 1))
done
if [ "$tries" -lt 100 ]; then ok "i: the config file was placed before the signal"; else bad "i: no config file appeared before the signal"; fi
# wait for the listing the stub writes after the config: both files are there before the signal
tries=0
until [ -s "$W/xorg-seen" ] || [ "$tries" -ge 100 ]; do
	sleep 0.1
	tries=$((tries + 1))
done
kill -TERM "$runner" 2> /dev/null
wait "$runner"
expect_rc "i: a run stopped with TERM exits 130" $? 130
if find "$XORG_BASE/app-compat" -name '*.conf' | grep -q .; then
	bad "i: the config file is still there after a signal"
else
	ok "i: the config file is removed after a signal"
fi
_xorg_conf=$(cat "$W/xorg-conf" 2> /dev/null)
if [ -n "$_xorg_conf" ] && [ ! -e "$XORG_BASE/$_xorg_conf" ]; then ok "i: the exact config file is gone after a signal"; else bad "i: the exact config file is still there: ${_xorg_conf:-none}"; fi
if [ -s "$W/xorg-seen" ] && seen_ok "$W/xorg-seen" ungranted; then
	ok "i: the ungranted cell found only its own config before the signal"
else
	bad "i: the cell found another cell's config: $(tr '\n' ';' < "$W/xorg-seen" 2> /dev/null)"
fi
if [ -d "$XORG_BASE/app-compat" ]; then
	ok "i: the kit's directory is still there after a signal"
else
	bad "i: the kit's directory was removed with the config"
fi
# without a placement base a runner that is not root does not place, so the step keeps its absolute
# path: the runner places nothing, so every identity, root included, writes its own file in its cell
{ mrow xorg-abs - Xorg 'sh "$APPC_DIR/steps/with-xorg.sh" true' line '^xorg-ready' works works works; } > "$W/xorg-abs.tsv"
rm -f "$W/xorg-conf" "$W/xorg-file"
APPC_XORG_CONFIG_BASE=
FK_XORG_SETUID=
FK_XORG_BASE=
FK_XORG_CONF=$W/xorg-conf
FK_XORG_FILE=$W/xorg-file
FK_XORG_SEEN=
export APPC_XORG_CONFIG_BASE FK_XORG_SETUID FK_XORG_BASE FK_XORG_CONF FK_XORG_FILE FK_XORG_SEEN
run_it i-abs "$W/xorg-abs.tsv" -P "$W/probe" -C ''
expect_rc "i: without the placement base the step keeps its absolute config" "$(rc_of i-abs)" 0
expect_in "i: Xorg was given an absolute path" "$W/xorg-conf" '^/'
# the runner gives every cell the runtime directory of its own cell: the command records the value it
# sees, so a value that never reaches the cell fails here (a source line alone would not prove it)
{ mrow runtime - fk-runtime 'fk-runtime' exit - works works works; } > "$W/runtime.tsv"
rm -f "$W/runtime.log"
run_it i-rt "$W/runtime.tsv" -P "$W/probe" -C ''
expect_rc "i: the runtime row exits 0" "$(rc_of i-rt)" 0
for who in ungranted session root; do
	if grep -Fxq "$who=$W/i-rt/runtime.$who/run" "$W/runtime.log" 2> /dev/null; then
		ok "i: $who got the runtime directory of its own cell"
	else
		bad "i: $who did not get its own runtime directory: $(tr '\n' ';' < "$W/runtime.log" 2> /dev/null)"
	fi
done
unset APPC_XORG_CONFIG_BASE FK_XORG_SETUID FK_XORG_BASE FK_XORG_CONF FK_XORG_FILE FK_XORG_SEEN

# ---- the server log is found by display number, never passed with -logfile -----------------------------------------------
# a server with elevated rights refuses -logfile (the fake does as Xorg.wrap(1) says), and writes Xorg.N.log itself
make_wrapper_xorg
mkdir -p "$W/out-l"
printf 'Section "Device"\n' > "$XORG_BASE/app-compat/log.conf"
rm -f "$W/xorg-conf" "$W/xlog"/* "$W/xulog"/*
APPC_OUT=$W/out-l FK_XORG_SETUID=1 FK_XORG_CONF=$W/xorg-conf APPC_XORG_CONF_REL=app-compat/log.conf APPC_XORG_CONFIG_BASE=$XORG_BASE \
	PATH=$W/bin-xs:$PATH sh "$KIT/steps/with-xorg.sh" true > "$W/l1.out" 2>&1
expect_rc "i: a server with elevated rights starts: the step passes no -logfile" $? 0
expect_in "i: and says it is ready" "$W/l1.out" '^xorg-ready display=:7$'
expect_in "i: the log of that display is kept beside the cell" "$W/out-l/Xorg.log" 'the server started'
rm -f "$W/xlog"/* "$W/xulog"/*
APPC_OUT=$W/out-l FK_XORG_DIE_USERLOG=1 FK_XORG_CONF=$W/xorg-conf APPC_XORG_CONF_REL=app-compat/log.conf APPC_XORG_CONFIG_BASE=$XORG_BASE \
	PATH=$W/bin-xs:$PATH sh "$KIT/steps/with-xorg.sh" true > "$W/l2.out" 2>&1
expect_rc "i: a server that dies before it gave a display exits 1" $? 1
expect_in "i: and the fatal message comes from the log the server wrote in the user's directory" "$W/l2.out" 'no screens found in the user log'
# the wrapper reads the console off the standard input of the server: a step run on a terminal hands it on (a background
# command of a shell without job control would get /dev/null), and a step with no terminal is refused as it is on a host
printf 'Section "Device"\n' > "$XORG_BASE/app-compat/tty.conf"
mkdir -p "$W/out-t"
for _how in tty none; do
	rm -f "$W/xorg-conf"
	_cmd="APPC_OUT=$W/out-t FK_XORG_NEEDS_TTY=1 FK_XORG_CONF=$W/xorg-conf APPC_XORG_CONF_REL=app-compat/tty.conf APPC_XORG_CONFIG_BASE=$XORG_BASE PATH=$W/bin-xs:$PATH sh $KIT/steps/with-xorg.sh true"
	if [ "$_how" = tty ]; then python3 -I -c 'import os, subprocess, sys
master, slave = os.openpty()
sys.exit(subprocess.run(sys.argv[1:], stdin=slave).returncode)' sh -c "$_cmd" > "$W/t-$_how.out" 2>&1; else sh -c "$_cmd" > "$W/t-$_how.out" 2>&1 < /dev/null; fi
	_rc=$?
	if [ "$_how" = tty ]; then expect_rc "i: a step on a terminal gives the server its terminal as standard input" "$_rc" 0; else expect_rc "i: a step with no terminal is refused by the wrapper rule (exit 1)" "$_rc" 1; fi
done
expect_in "i: and the refusal is the wrapper's own line" "$W/t-none.out" 'Only console users are allowed to run the X server'

PASSED=$(grep -c '^ok$' "$TALLY")
FAILED=$(grep -c '^bad$' "$TALLY")
printf 'app-compat xorg: %d ok, %d failed\n' "$PASSED" "$FAILED"
[ "$FAILED" -eq 0 ] && [ "$PASSED" -gt 0 ]

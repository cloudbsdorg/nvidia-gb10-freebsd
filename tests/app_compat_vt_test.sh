#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# app_compat_vt_test.sh - the virtual terminal of the application compatibility run (Track #2375): the console session
# helper tools/vtsession.c and tests/app-compat/lib/vt.sh (the active VT, a free one, the switch and the wait, the
# restore).  A pseudo-terminal stands for a VT and fake vidcontrol and fuser for the console: no root, no display.
#   (a) vtsession: the command runs in a session of its own whose controlling terminal and standard input is the given
#       terminal; its status is the command's; a missing terminal and too few arguments are refused with their own status
#   (b) vt.sh: the VT numbers and names (ttyv9 is window 10), the first free VT (never ttyv0, never the active one, never
#       one a process has open), no free VT, a switch that completes, a switch that never does (the owner is named)
# Shared fixtures: tests/lib/app_compat_fakes.sh.
# Run: sh tests/app_compat_vt_test.sh   (as a normal user; scratch under TMPDIR or tmp/)

. "$(dirname -- "$0")/lib/app_compat_fakes.sh"
. "$(dirname -- "$0")/lib/app_compat_console.sh"

VTSESSION=$W/vtsession
cc -Wall -Wextra -Werror -o "$VTSESSION" "$KIT/tools/vtsession.c" 2> "$W/cc.err"
expect_rc "a: tools/vtsession.c compiles without a warning" $? 0

# a pseudo-terminal: the slave is the terminal the helper takes, the master stays open here
cat > "$W/pty.py" <<'PYEOF'
import os, subprocess, sys
master, slave = os.openpty()
name = os.ttyname(slave)
os.close(slave)
args = [os.environ["VTSESSION"], name] + sys.argv[1:]
p = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)
sys.stdout.write("expected=%s\n" % name)
sys.stdout.write(p.stdout.decode())
sys.stdout.write("rc=%d\n" % p.returncode)
PYEOF
VTSESSION=$VTSESSION python3 -I "$W/pty.py" sh -c 'echo "tty=$(tty)"; echo "pid=$$ sid=$(ps -o sid= -p $$ | tr -d " ")"; exit 7' > "$W/a1.out" 2>&1
expect_in "a: the command's terminal is the one given" "$W/a1.out" "^tty=/dev/pts/"
if [ "$(sed -n 's/^expected=//p' "$W/a1.out")" = "$(sed -n 's/^tty=//p' "$W/a1.out")" ]; then ok "a: and it is the terminal given on the command line"; else bad "a: the terminal differs: $(tr '\n' ' ' < "$W/a1.out")"; fi
_pid=$(sed -n 's/^pid=\([0-9]*\) .*/\1/p' "$W/a1.out")
_sid=$(sed -n 's/^pid=.* sid=\([0-9]*\)$/\1/p' "$W/a1.out")
if [ -n "$_pid" ] && [ "$_pid" = "$_sid" ]; then ok "a: the command is the leader of a new session"; else bad "a: pid $_pid is not its own session id $_sid"; fi
expect_in "a: the status of the command is the status of the session helper" "$W/a1.out" '^rc=7$'
"$VTSESSION" /dev/null true > "$W/a2.out" 2>&1
expect_rc "a: a terminal that is not one is refused with exit 3" $? 3
expect_in "a: and the message names the terminal" "$W/a2.out" 'TIOCSCTTY /dev/null'
"$VTSESSION" /dev/nonexistent/tty true > "$W/a3.out" 2>&1
expect_rc "a: a terminal that does not exist is refused with exit 3" $? 3
"$VTSESSION" /dev/null > "$W/a4.out" 2>&1
expect_rc "a: too few arguments exit 2" $? 2
expect_in "a: and print the usage" "$W/a4.out" 'usage: vtsession'
VTSESSION=$VTSESSION python3 -I "$W/pty.py" /nonexistent/command > "$W/a5.out" 2>&1
expect_in "a: a command that cannot be run exits 3 with the reason" "$W/a5.out" '^rc=3$'
VTSESSION=$VTSESSION python3 -I "$W/pty.py" sh -c 'kill -TERM $$' > "$W/a6.out" 2>&1
expect_in "a: a command ended by a signal gives 128 plus the signal" "$W/a6.out" '^rc=143$'

# ---- (b) vt.sh with a fake console -----------------------------------------------------------------------------------------
make_fake_console "$W/bin-vt" "$W/dev-vt"
FK_VT_STATE=$W/vt-state
echo 1 > "$FK_VT_STATE"
export FK_VT_STATE
vt() { # CODE: run it with the helpers sourced, the fake console and the fake terminals
	( HERE=$KIT; export FK_VT_BUSY FK_VT_REFUSE FK_VT_STUCK; APPC_CONSOLE=/dev/null APPC_VT_DEV_DIR=$W/dev-vt PATH=$W/bin-vt:$PATH
	  . "$KIT/lib/words.sh"; . "$KIT/lib/host-facts.sh"; . "$KIT/lib/vt.sh"; eval "$1" )
}
[ "$(vt 'vt_name 1')" = ttyv0 ] && [ "$(vt 'vt_name 10')" = ttyv9 ] && [ "$(vt 'vt_name 11')" = ttyva ] && ok "b: window 1 is ttyv0, window 10 ttyv9, window 11 ttyva" || bad "b: the names of the windows are wrong"
[ "$(vt 'vt_window /dev/ttyv9')" = 10 ] && [ "$(vt 'vt_window ttyva')" = 11 ] && ok "b: ttyv9 is window 10 and ttyva window 11" || bad "b: the windows of the names are wrong"
vt 'vt_window ttyx' > /dev/null 2>&1
expect_rc "b: a name that is not a terminal is refused" $? 1
[ "$(vt 'vt_active')" = 1 ] && ok "b: the active window is read" || bad "b: the active window is not read"
[ "$(vt 'vt_free')" = 2 ] && ok "b: the first free VT is ttyv1 (window 2), not ttyv0" || bad "b: the free VT is '$(vt 'vt_free')'"
[ "$(FK_VT_BUSY='ttyv1:100 ttyv2:200 ttyv3:300' vt 'vt_free')" = 5 ] && ok "b: terminals a process has open are skipped" || bad "b: a busy terminal was chosen"
[ "$(echo 2 > "$FK_VT_STATE"; vt 'vt_free')" = 3 ] && ok "b: the active terminal is skipped" || bad "b: the active terminal was chosen"
echo 1 > "$FK_VT_STATE"
_busy='ttyv1:1 ttyv2:2 ttyv3:3 ttyv4:4 ttyv5:5 ttyv6:6 ttyv7:7 ttyv8:8 ttyv9:9 ttyva:10 ttyvb:11'
FK_VT_BUSY=$_busy vt 'vt_free' > "$W/b1.out"
expect_rc "b: with every terminal held there is no free VT" $? 1
expect_in "b: and the reason says who holds the first" "$W/b1.out" 'no free ttyvN.*ttyv1: 1 \(getty\)'
vt 'vt_switch_wait 3' > "$W/b2.out"
expect_rc "b: a switch that completes is waited for" $? 0
[ "$(cat "$FK_VT_STATE")" = 3 ] && ok "b: and the window is now the active one" || bad "b: the window is $(cat "$FK_VT_STATE")"
FK_VT_REFUSE=1 vt 'vt_switch_wait 4' > "$W/b3.out"
expect_rc "b: a switch that vidcontrol refuses fails" $? 1
expect_in "b: and says which switch" "$W/b3.out" 'the switch to ttyv3 was refused'
echo 1 > "$FK_VT_STATE"
FK_VT_STUCK=1 FK_VT_BUSY='ttyv0:35887' vt 'VT_SWITCH_SECONDS=2; vt_switch_wait 4' > "$W/b4.out"
expect_rc "b: a switch that never becomes active fails after the bound" $? 1
expect_in "b: and names the process that holds the active VT" "$W/b4.out" 'active VT 1 is held by 35887 \(getty\) and did not release'
mkdir -p "$W/sess"
vt "vt_build_session $W/sess"
expect_rc "b: the console session helper is built into the run directory" $? 0
[ -x "$W/sess/vtsession" ] && ok "b: and it is there" || bad "b: no $W/sess/vtsession"

# ---- (c) the runner: the kit VT, the console session, the way back ---------------------------------------------------------
# a fake console session helper: it records the terminal it was given and runs the rest of the command
cat > "$W/fake-vtsession" <<'EOF2'
#!/bin/sh
echo "session $1 $(cat "$FK_VT_STATE")" >> "$FK_VT_LOG"
shift
exec "$@"
EOF2
chmod 755 "$W/fake-vtsession"
FK_VT_LOG=$W/vt.log
FK_VT_STATE=$W/vt-state
export FK_VT_LOG FK_VT_STATE
cp "$W/bin-vt"/* "$STAGE/"
fake sway 'exit 0'
{ mrow vtrow - sway 'fk-ok' line '^ready$' works works works; } > "$W/vt.tsv"
vt_run() { # NAME [RUN OPTIONS...]: a run on the fake console, from window 1, with the helper faked
	_n=$1
	shift
	export FK_VT_BUSY FK_VT_STUCK FK_VT_NEEDS_OPEN
	echo 1 > "$FK_VT_STATE"
	: > "$FK_VT_LOG"
	APPC_VT_CHECKS=1 APPC_VTSESSION=$W/fake-vtsession APPC_CONSOLE=/dev/null APPC_VT_DEV_DIR=$W/dev-vt \
		sh "$RUN" -u tester -S "$STAGE" -o "$W/$_n" -m "$W/vt.tsv" -P "$W/probe" "$@" > "$W/$_n.out" 2> "$W/$_n.err" < /dev/null
	echo $? > "$W/$_n.rc"
}
FK_VT_NEEDS_OPEN=1
vt_run c1
expect_rc "c: a run on a free VT exits 0" "$(rc_of c1)" 0
expect_in "c: every cell ran as a console session on ttyv1, the active window being that VT" "$W/vt.log" '^session .*/ttyv1 2$'
[ "$(grep -c '^session ' "$W/vt.log")" -eq 3 ] && ok "c: all three identities ran as a session" || bad "c: $(grep -c '^session ' "$W/vt.log") sessions"
[ "$(cat "$FK_VT_STATE")" = 1 ] && ok "c: the console is back on window 1 afterwards (the terminal was held open for the switches)" || bad "c: the console is on window $(cat "$FK_VT_STATE")"
expect_in "c: the cells say the console was restored" "$W/c1/results.jsonl" '"console":"restored"'
vt_run c2 -V ttyv4
expect_in "c: -V names the VT of the cells" "$W/vt.log" '^session .*/ttyv4 5$'
FK_VT_BUSY='ttyv4:77' vt_run c3 -V ttyv4
expect_rc "c: -V of a VT that a process holds is refused as a row that is not run (exit 3)" "$(rc_of c3)" 3
expect_in "c: and the reason says who holds it" "$W/c3.out" 'free-vt: -V ttyv4 is in use: 77 \(getty\)'
FK_VT_BUSY='ttyv1:1 ttyv2:2 ttyv3:3 ttyv4:4 ttyv5:5 ttyv6:6 ttyv7:7 ttyv8:8 ttyv9:9 ttyva:10 ttyvb:11' vt_run c4
expect_rc "c: with no free VT the row is not run (exit 3)" "$(rc_of c4)" 3
expect_in "c: and the reason says there is none" "$W/c4.out" 'free-vt: no free ttyvN'
[ ! -s "$W/vt.log" ] && ok "c: and no cell ran" || bad "c: a cell ran with no free VT"
FK_VT_STUCK=1 vt_run c5 -V ttyv4
expect_rc "c: a switch that never becomes active ends the run with exit 2" "$(rc_of c5)" 2
expect_in "c: naming the VT" "$W/c5.err" 'the switch to ttyv4 did not complete'
# a run whose rows need no compositor and no X server does not touch the console
{ mrow plainrow - fk-ok 'fk-ok' line '^ready$' works works works; } > "$W/vt-plain.tsv"
echo 1 > "$FK_VT_STATE"
: > "$FK_VT_LOG"
APPC_VT_CHECKS=1 APPC_VTSESSION=$W/fake-vtsession APPC_CONSOLE=/dev/null APPC_VT_DEV_DIR=$W/dev-vt \
	sh "$RUN" -u tester -S "$STAGE" -o "$W/c7" -m "$W/vt-plain.tsv" -P "$W/probe" > "$W/c7.out" 2>&1 < /dev/null
expect_rc "c: a run of rows that need no VT passes" $? 0
[ ! -s "$W/vt.log" ] && ok "c: and none of its cells ran as a console session" || bad "c: a session was used for a row that needs no VT"
# a row with a host refusal rule runs its ungranted cell as a user who is not at the console: no session, no VT
printf 'vthost\t-\tsway\tvulkan\tfk-ok\tline\t^ready$\tworks\tworks\tworks\thost:^x\tfake row\n' > "$W/vt.tsv"
vt_run c8
expect_rc "c: a run with a host rule row passes" "$(rc_of c8)" 0
[ "$(grep -c '^session ' "$W/vt.log")" -eq 2 ] && ok "c: and the ungranted cell of that row had no console session" || bad "c: $(grep -c '^session ' "$W/vt.log") sessions for a row whose ungranted cell has no console"
# the console goes back when the run is stopped
fake sway 'exit 0'
{ mrow vtslow - sway 'sleep 20' exit - works works works; } > "$W/vt-slow.tsv"
echo 1 > "$FK_VT_STATE"
APPC_VT_CHECKS=1 APPC_VTSESSION=$W/fake-vtsession APPC_CONSOLE=/dev/null APPC_VT_DEV_DIR=$W/dev-vt \
	sh "$RUN" -u tester -S "$STAGE" -o "$W/c6" -m "$W/vt-slow.tsv" -P "$W/probe" -t 30 > "$W/c6.out" 2>&1 < /dev/null &
_p=$!
_w=0
while [ "$(cat "$FK_VT_STATE")" = 1 ] && [ "$_w" -lt 20 ]; do sleep 1; _w=$((_w + 1)); done
sleep 1
kill -TERM "$_p"
wait "$_p"
expect_rc "c: a run stopped with TERM exits 130" $? 130
[ "$(cat "$FK_VT_STATE")" = 1 ] && ok "c: and the console is back on window 1" || bad "c: the console is on window $(cat "$FK_VT_STATE") after TERM"

PASSED=$(grep -c '^ok$' "$TALLY")
FAILED=$(grep -c '^bad$' "$TALLY")
printf 'app-compat vt: %d ok, %d failed\n' "$PASSED" "$FAILED"
[ "$FAILED" -eq 0 ] && [ "$PASSED" -gt 0 ]

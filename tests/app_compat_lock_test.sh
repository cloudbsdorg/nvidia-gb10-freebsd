#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# app_compat_lock_test.sh - the lock row of the application compatibility kit (Track #2375): tests/app-compat/steps/vt-return.sh
# run through with-sway.sh with a fake compositor, a fake lock screen that opens only for the right password typed by a fake
# wtype, a fake grim that returns the frame of the state the screen is in, and a fake console.  No root, no display.
#   (a) the five stages: four frames (F0 == F3, F1 == F2, F0 != F1), swaylock exit 0, the credential removed after the read
#   (b) a wrong password: "unlock refused" (exit 5), swaylock cleaned up only after, never signalled before
#   (c) swaylock dying by a signal after the password is a crash; a locked frame that changes across the switch, a desktop
#       that is not the desktop after the unlock, a black lock frame and a refused switch each fail naming the stage
#   (d) no credential is a harness error; the runner hands each identity its own line, refuses a file another user could
#       read, and a cell with no line is missing with the way to make one
# Shared fixtures: tests/lib/app_compat_fakes.sh, app_compat_console.sh, app_compat_lock.sh.
# Run: sh tests/app_compat_lock_test.sh   (as a normal user; scratch under TMPDIR or tmp/)

. "$(dirname -- "$0")/lib/app_compat_fakes.sh"
. "$(dirname -- "$0")/lib/app_compat_console.sh"
. "$(dirname -- "$0")/lib/app_compat_lock.sh"

B=$W/bin-l
make_sway_fakes "$B"
make_fake_console "$B" "$W/dev-l"
rm -f "$B/ps"
make_lock_fakes "$B"
FK_LOCK_DIR=$W/lock-state
FK_VT_STATE=$W/vt-state
FK_PASSWORD='s3cret pass'
SWAY_BASE=$(mktemp -d /var/tmp/appc-lock.XXXXXX) || exit 99
trap '[ -n "${KEEP:-}" ] || rm -rf "$W" "$SWAY_BASE"' EXIT
export FK_LOCK_DIR FK_VT_STATE FK_PASSWORD FK_MARK

lock_run() { # NAME PASSWORD [VAR=VALUE...]: the step through with-sway.sh; the credential line has PASSWORD
	_n=$1
	_pw=$2
	shift 2
	rm -rf "$FK_LOCK_DIR"
	mkdir -p "$FK_LOCK_DIR" "$W/$_n.out" "$W/$_n.run"
	echo 2 > "$FK_VT_STATE"
	: > "$FK_MARK"
	printf 'tester:%s\n' "$_pw" > "$W/$_n.cred"
	chmod 600 "$W/$_n.cred"
	env "$@" APPC_OUT="$W/$_n.out" XDG_RUNTIME_DIR="$W/$_n.run" APPC_DRM_NODE=/dev/dri/cardX APPC_SWAY_RUNTIME_BASE="$SWAY_BASE" \
		APPC_CREDENTIAL_FILE="$W/$_n.cred" APPC_HOME_VT=1 APPC_KIT_VT=2 APPC_CONSOLE=/dev/null APPC_VT_DEV_DIR="$W/dev-l" \
		APPC_SETTLE_SECONDS=0 APPC_UNLOCK_SECONDS=3 APPC_STEP_TIMEOUT_SECONDS=5 APPC_READY_SECONDS=5 PATH="$B:$PATH" \
		sh "$KIT/steps/with-sway.sh" sh "$KIT/steps/vt-return.sh" > "$W/$_n.txt" 2>&1 < /dev/null
	echo $? > "$W/$_n.rc"
}

# a: the whole way
lock_run a "$FK_PASSWORD"
expect_rc "a: the lock row passes with the right password" "$(rc_of a)" 0
expect_in "a: it says which frames it saw" "$W/a.txt" '^vt-return-ok frames=desktop,locked,locked,desktop$'
[ "$(sha256 -q "$W/a.out/frame-desktop.ppm")" = "$(sha256 -q "$W/a.out/frame-unlocked.ppm")" ] && ok "a: F3 is F0" || bad "a: the desktop after the unlock differs"
[ "$(sha256 -q "$W/a.out/frame-locked.ppm")" = "$(sha256 -q "$W/a.out/frame-locked-again.ppm")" ] && ok "a: F2 is F1" || bad "a: the locked frame changed"
[ "$(sha256 -q "$W/a.out/frame-desktop.ppm")" != "$(sha256 -q "$W/a.out/frame-locked.ppm")" ] && ok "a: and F0 is not F1" || bad "a: the lock changed nothing"
expect_in "a: swaylock unlocked through the typed password" "$W/mark.log" '^swaylock unlocked$'
expect_not_in "a: and was never signalled" "$W/mark.log" 'swaylock terminated'
[ ! -e "$W/a.cred" ] && ok "a: the credential file is gone after the read" || bad "a: the credential file is still there"
expect_not_in "a: the password is nowhere in the output" "$W/a.txt" 's3cret'

# b: a wrong password
lock_run b 'not the password'
expect_rc "b: a wrong password ends the step with exit 5" "$(rc_of b)" 5
expect_in "b: and says unlock refused" "$W/b.txt" 'unlock refused'
expect_in "b: the locker saw the wrong password" "$W/mark.log" '^swaylock wrong password$'
expect_in "b: and was stopped only afterwards, by the clean-up" "$W/mark.log" '^swaylock terminated$'
[ "$(grep -n 'wrong password\|terminated' "$W/mark.log" | head -1 | cut -d: -f2)" = "swaylock wrong password" ] && ok "b: the wrong password came before the stop" || bad "b: the order of the log is wrong"
expect_not_in "b: no password in the output" "$W/b.txt" 'not the password'

# c: the other ways it fails
lock_run c1 "$FK_PASSWORD" FK_LOCK_CRASH=1
expect_rc "c: a locker that dies by a signal after the password fails the step" "$(rc_of c1)" 1
expect_in "c: and says crash, with the signal" "$W/c1.txt" 'ended by signal 11: a crash'
lock_run c2 "$FK_PASSWORD" FK_GRIM_DRIFT=1
expect_rc "c: a locked frame that changes across the switch fails" "$(rc_of c2)" 1
expect_in "c: and names the stage" "$W/c2.txt" 'back: the locked frame changed'
lock_run c3 "$FK_PASSWORD" FK_GRIM_AFTER=1
expect_rc "c: a desktop that is not the desktop after the unlock fails" "$(rc_of c3)" 1
expect_in "c: and names the stage" "$W/c3.txt" 'unlocked: the desktop after the unlock'
lock_run c4 "$FK_PASSWORD" FK_GRIM_BLACK=1
expect_rc "c: a black lock frame fails" "$(rc_of c4)" 1
expect_in "c: and names the stage" "$W/c4.txt" 'locked: the lock frame is black'
lock_run c5 "$FK_PASSWORD" FK_VT_REFUSE=1
expect_rc "c: a refused switch fails" "$(rc_of c5)" 1
expect_in "c: and names the window" "$W/c5.txt" 'away: the switch to VT window 1 was refused'

# d: the credential
lock_run d1 "$FK_PASSWORD"
rm -f "$W/d1.cred"
rm -rf "$FK_LOCK_DIR"; mkdir -p "$FK_LOCK_DIR"
env APPC_OUT="$W/d1.out" XDG_RUNTIME_DIR="$W/d1.run" APPC_DRM_NODE=/dev/dri/cardX APPC_SWAY_RUNTIME_BASE="$SWAY_BASE" APPC_HOME_VT=1 APPC_KIT_VT=2 \
	APPC_CONSOLE=/dev/null APPC_READY_SECONDS=5 PATH="$B:$PATH" sh "$KIT/steps/with-sway.sh" sh "$KIT/steps/vt-return.sh" > "$W/d1.txt" 2>&1 < /dev/null
expect_rc "d: a step with no credential is a harness error (exit 3)" $? 3
expect_in "d: and says what is missing" "$W/d1.txt" 'harness-error: no credential for this identity'

# the runner: each identity gets its own line, as a file only it can read, removed after the cell
CRED=$W/credentials
printf 'tester:%s\nroot:rootpass\n' "$FK_PASSWORD" > "$CRED"
chmod 600 "$CRED"
fake sway 'exit 0'
fake wtype 'exit 0'
fake swaylock 'exit 0'
fake grim 'exit 0'
fake fk-cred 'echo "$APPC_IDENTITY $(stat -f %Lp "$APPC_CREDENTIAL_FILE") $(sed "s/:.*//" "$APPC_CREDENTIAL_FILE")" >> "$FK_MARK"; echo ready'
{ printf 'credrow\t-\tsway,swaylock,fk-cred\tvulkan\tfk-cred\tline\t^ready$\tworks\tworks\tworks\tdriver\ta row\n'; } > "$W/cred.tsv"
: > "$FK_MARK"
run_it e "$W/cred.tsv" -P "$W/probe" -C '' -k "$CRED"
expect_rc "d: a run with a credentials file passes" "$(rc_of e)" 0
expect_in "d: the ungranted identity got its own line, mode 600" "$W/mark.log" '^ungranted 600 tester$'
expect_in "d: root got root's" "$W/mark.log" '^root 600 root$'
[ -z "$(find "$W/e" -name credential)" ] && ok "d: no credential file is left in the run" || bad "d: a credential file is left"
chmod 640 "$CRED"
run_it e2 "$W/cred.tsv" -P "$W/probe" -C '' -k "$CRED"
expect_rc "d: a credentials file another user could read makes the cells missing (exit 3)" "$(rc_of e2)" 3
expect_in "d: and says its mode" "$W/e2/results.jsonl" 'has mode 640, not 600'
chmod 600 "$CRED"
printf 'someone:else\n' > "$CRED"
run_it e3 "$W/cred.tsv" -P "$W/probe" -C '' -k "$CRED"
expect_in "d: a cell with no line says how to make one" "$W/e3/results.jsonl" 'no credential for tester'

PASSED=$(grep -c '^ok$' "$TALLY")
FAILED=$(grep -c '^bad$' "$TALLY")
printf 'app-compat lock: %d ok, %d failed\n' "$PASSED" "$FAILED"
[ "$FAILED" -eq 0 ] && [ "$PASSED" -gt 0 ]

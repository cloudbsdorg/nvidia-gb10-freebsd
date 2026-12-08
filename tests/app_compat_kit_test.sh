#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# app_compat_kit_test.sh - the opt-in application compatibility step of the native-tools test-boot
# kit (Track #2375): tests/native-tools-testboot/nvidia_native_tools_testboot (the rc one-shot),
# make-be.sh and check-be.sh.  No boot, no module and no root: the step function of the rc script
# is run with a stub runner.
#   (a) off by default: with nothing set the step writes no row and runs nothing
#   (b) on: the row app-compat is pass when the runner exits 0, fail when it exits 1 or 2 (the
#       detail names the exit status), not-available when it exits 3 (programs missing), and fail
#       when the runner is missing or the user is not named; the runner is called with the user,
#       the staged directory, the probe and the output directory of the run
#   (c) the step is called once, after the last probe row and before env-after
#   (d) make-be.sh: -A and -Q are documented; -Q without -A and a -Q that is not a program are
#       refused with exit 2; tests/app-compat is part of the installed kit; the rc.conf.d lines of
#       the step are written only with -A
#   (e) check-be.sh checks the step when it is on: the runner, summarizer and matrix are the
#       commit's, the user is in the video group of the clone, and the probe is installed
#   (f) the kit's dry run on this host passes, prints the plan and names the missing packages
#   (g) the README and ROWS.md say how to ask for the step and that it is off by default
# Run: sh tests/app_compat_kit_test.sh   (as a normal user; scratch under TMPDIR or tmp/)

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
KITDIR=$REPO/tests/native-tools-testboot
RC=$KITDIR/nvidia_native_tools_testboot
MAKEBE=$KITDIR/make-be.sh
CHECKBE=$KITDIR/check-be.sh
FUNCTION=app_compat_row

[ "$(id -u)" -ne 0 ] || { echo "app_compat_kit_test.sh: run as a normal user" >&2; exit 99; }
base=${TMPDIR:-$REPO/tmp}
mkdir -p "$base" || exit 99
W=$(mktemp -d "$base/app-compat-kit.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT
trap 'exit 130' INT TERM

TALLY=$W/tally
: > "$TALLY"
ok() { echo ok >> "$TALLY"; printf 'ok   %s\n' "$1"; }
bad() { echo bad >> "$TALLY"; printf 'FAIL %s\n' "$1"; }
expect_in() { # NAME FILE PATTERN
	if grep -Eq -e "$3" "$2" 2> /dev/null; then ok "$1"; else bad "$1 (no line of $2 matches: $3)"; fi
}
expect_rc() { if [ "$2" -eq "$3" ]; then ok "$1"; else bad "$1 (rc=$2, want $3)"; fi; }

# ---- (a), (b) the step function of the rc script, with a stub runner -----------------------------
# the function is cut out of the rc script by its name, so the real text is what runs
sed -n "/^$FUNCTION()/,/^}/p" "$RC" > "$W/step.sh"
# the named values of the step, as the rc script defines them
sed -n '/^APP_COMPAT_[A-Z_]*=/{s/[[:space:]]*#.*$//;p;}' "$RC" > "$W/consts.sh"
if [ -s "$W/step.sh" ]; then ok "the rc script has the function $FUNCTION"; else bad "the rc script has no function $FUNCTION"; fi

mkdir -p "$W/kit/repo/tests/app-compat" "$W/mods" "$W/out"
KIT=$W/kit
MODS=$W/mods
OUT=$W/out
cat > "$KIT/repo/tests/app-compat/run.sh" <<'EOF'
#!/bin/sh
# a stub runner: records its arguments and exits with the status in STUB_RC
echo "$*" > "$STUB_ARGS"
echo "stub table"
exit "${STUB_RC:-0}"
EOF
STUB_ARGS=$W/args.txt
export STUB_ARGS

# the pieces the function uses
row() { printf '%s %s %s\n' "$1" "$2" "$3" >> "$OUT/rows.txt"; }
running() { row "$1" running "$2"; }

step() { # NAME [VARIABLE=VALUE...]: run the function in a clean shell; rows in $OUT/rows.txt
	_n=$1
	shift
	rm -f "$OUT/rows.txt" "$STUB_ARGS"
	(
		# the defaults the rc script sets with := before the function runs
		nvidia_native_tools_testboot_app_compat=NO
		nvidia_native_tools_testboot_app_compat_user=
		nvidia_native_tools_testboot_app_compat_probe=
		nvidia_native_tools_testboot_app_compat_credentials=
		nvidia_native_tools_testboot_app_compat_drm_node=
		nvidia_native_tools_testboot_deadman=30
		for _v in "$@"; do export "${_v?}"; done
		. "$W/consts.sh"
		. "$W/step.sh"
		$FUNCTION
	) > "$W/$_n.out" 2>&1
	echo $? > "$W/$_n.rc"
}
rows() { cat "$OUT/rows.txt" 2> /dev/null; }

step off
if [ -z "$(rows)" ] && [ ! -e "$STUB_ARGS" ]; then ok "a: with nothing set the step writes no row and runs nothing"; else bad "a: the step ran by default"; fi
step off2 nvidia_native_tools_testboot_app_compat=NO nvidia_native_tools_testboot_app_compat_user=tester
if [ -z "$(rows)" ] && [ ! -e "$STUB_ARGS" ]; then ok "a: an explicit NO writes no row and runs nothing"; else bad "a: the step ran with NO"; fi

ON="nvidia_native_tools_testboot_app_compat=YES nvidia_native_tools_testboot_app_compat_user=tester"
step pass $ON STUB_RC=0
expect_in "b: runner exit 0 is a pass row" "$OUT/rows.txt" '^app-compat pass '
expect_in "b: the runner got the user" "$STUB_ARGS" '(^| )-u tester( |$)'
expect_in "b: the runner got the staged directory" "$STUB_ARGS" "-S $MODS( |\$)"
expect_in "b: the runner got its output directory under the run" "$STUB_ARGS" "-o $OUT/app-compat( |\$)"
step fail1 $ON STUB_RC=1
expect_in "b: runner exit 1 is a fail row naming the status" "$OUT/rows.txt" '^app-compat fail .*exit 1'
step fail2 $ON STUB_RC=2
expect_in "b: runner exit 2 is a fail row naming the status" "$OUT/rows.txt" '^app-compat fail .*exit 2'
step gap $ON STUB_RC=3
expect_in "b: runner exit 3 is not-available" "$OUT/rows.txt" '^app-compat not-available '
step odd $ON STUB_RC=9
expect_in "b: any other exit is a fail row" "$OUT/rows.txt" '^app-compat fail .*exit 9'
step probe $ON nvidia_native_tools_testboot_app_compat_probe=/probe/path STUB_RC=0
expect_in "b: the probe is passed with -P" "$STUB_ARGS" '-P /probe/path( |$)'
step creds $ON nvidia_native_tools_testboot_app_compat_credentials=/cred/path STUB_RC=0
expect_in "b: the credentials are passed with -k" "$STUB_ARGS" '-k /cred/path( |$)'
step node $ON nvidia_native_tools_testboot_app_compat_drm_node=/dev/dri/card1 STUB_RC=0
expect_in "b: the DRM node is passed with -d" "$STUB_ARGS" '-d /dev/dri/card1( |$)'
step nouser nvidia_native_tools_testboot_app_compat=YES STUB_RC=0
expect_in "b: no user is a fail row that says so" "$OUT/rows.txt" '^app-compat fail .*user'
if [ ! -e "$STUB_ARGS" ]; then ok "b: and the runner is not called"; else bad "b: the runner was called with no user"; fi
mv "$KIT/repo/tests/app-compat/run.sh" "$W/run.sh.away"
step norun $ON
expect_in "b: a missing runner is a fail row naming it" "$OUT/rows.txt" '^app-compat fail .*run.sh'
mv "$W/run.sh.away" "$KIT/repo/tests/app-compat/run.sh"
step table $ON STUB_RC=0
# the time: the dead-man timer is the limit; the step stops before it, and passes the budget to the runner
NOW=$(date +%s)
step budget1 $ON STUB_RC=0 DM_OK=1 DM_ARMED_AT=$NOW
expect_in "b: a fresh dead-man timer gives the runner the capped total budget" "$STUB_ARGS" '(^| )-T 1[45][0-9][0-9]( |$)'
step budget2 $ON STUB_RC=0 DM_OK=1 DM_ARMED_AT=$((NOW - 900))
expect_in "b: after 900 seconds of a 30 minute timer the budget is what remains less the reserve" "$STUB_ARGS" '(^| )-T (59[0-9]|60[0-9])( |$)'
step budget3 $ON STUB_RC=0 DM_OK=1 DM_ARMED_AT=$((NOW - 1700))
expect_in "b: with no time left the step does not start and says so" "$OUT/rows.txt" '^app-compat not-available .*dead-man'
if [ ! -e "$STUB_ARGS" ]; then ok "b: and the runner is not called"; else bad "b: the runner was called with no time left"; fi
step budget4 $ON STUB_RC=0 DM_OK=0
expect_in "b: with no dead-man timer the capped budget is still passed" "$STUB_ARGS" '(^| )-T 1500( |$)'
expect_in "b: the table of the runner is in the log of the run" "$W/table.out" 'stub table'

# ---- the named values of the step: the reserve kept for the summary and the return, and the budget cap
expect_in "c: the reserve of the step is a named value" "$RC" '^APP_COMPAT_RESERVE_SECONDS=[0-9]+'
expect_in "c: the budget cap of the step is a named value" "$RC" '^APP_COMPAT_MAX_BUDGET_SECONDS=[0-9]+'
expect_in "c: the arm time of the dead-man timer is recorded" "$RC" 'DM_ARMED_AT=\$\(date'

# ---- (c) where the step is called -------------------------------------------------------------------
call=$(grep -n "^[[:space:]]*${FUNCTION}[[:space:]]*\(||\|;\|$\)" "$RC" | head -1 | cut -d: -f1)
last_probe=$(grep -n 'uvm_rows || :' "$RC" | head -1 | cut -d: -f1)
env_after=$(grep -n 'env_snapshot env-after nvidia.ko' "$RC" | head -1 | cut -d: -f1)
if [ -n "$call" ] && [ -n "$last_probe" ] && [ -n "$env_after" ] && [ "$call" -gt "$last_probe" ] && [ "$call" -lt "$env_after" ]; then
	ok "c: the step is called after the last probe row and before env-after"
else
	bad "c: the step is not called between the probe rows and env-after (call=${call:-none}, uvm=${last_probe:-none}, env-after=${env_after:-none})"
fi
if [ "$(grep -c "^[[:space:]]*${FUNCTION}[[:space:]]*\(||\|;\|$\)" "$RC")" -eq 1 ]; then ok "c: the step is called once"; else bad "c: the step is not called exactly once"; fi
expect_in "c: the default of the switch is NO" "$RC" ':[[:space:]]*"\$\{nvidia_native_tools_testboot_app_compat:=NO\}"'
if ! grep -q 'app-compat' "$KITDIR/summarize.py"; then ok "c: the step is not a planned row: a run without it reads as before"; else bad "c: summarize.py plans app-compat"; fi

# ---- (d) make-be.sh -------------------------------------------------------------------------------------
sh "$MAKEBE" -h > "$W/help.out" 2>&1
for word in 'sway session' 'wayfire session' 'VT switch' 'Xorg smoke'; do
	expect_in "d: the help of -A names the row: $word" "$W/help.out" "$word"
done
if grep -qiE 'kmscube|modetest|glxgears|vkcube|chromium' "$W/help.out"; then bad "d: the help of -A still names removed rows"; else ok "d: the help of -A names no removed row"; fi
expect_in "d: make-be.sh -h documents -A" "$W/help.out" '^#?[[:space:]]*-A[[:space:]]'
expect_in "d: make-be.sh -h documents -Q" "$W/help.out" '^#?[[:space:]]*-Q[[:space:]]'
printf '#!/bin/sh\nexit 0\n' > "$W/probe-stub"
chmod 755 "$W/probe-stub"
GB10_TEST_HOOKS=1 sh "$MAKEBE" -Q "$W/probe-stub" > "$W/q1.out" 2>&1
expect_rc "d: -Q without -A exits 2" $? 2
expect_in "d: and says -Q needs -A" "$W/q1.out" '-Q needs -A'
GB10_TEST_HOOKS=1 sh "$MAKEBE" -A -Q "$W/nonexistent-probe" > "$W/q2.out" 2>&1
expect_rc "d: a -Q that is not a program exits 2" $? 2
expect_in "d: and names it" "$W/q2.out" '-Q .*nonexistent-probe.* is not an executable program'
expect_in "d: make-be.sh -h documents -W" "$W/help.out" '^#?[[:space:]]*-W[[:space:]]'
GB10_TEST_HOOKS=1 sh "$MAKEBE" -W "$W/probe-stub" > "$W/q3.out" 2>&1
expect_rc "d: -W without -A exits 2" $? 2
expect_in "d: and says -W needs -A" "$W/q3.out" '-W needs -A'
GB10_TEST_HOOKS=1 sh "$MAKEBE" -A -W "$W/nonexistent-cred" > "$W/q4.out" 2>&1
expect_rc "d: a -W that is not a file exits 2" $? 2
expect_in "d: and names it" "$W/q4.out" '-W .*nonexistent-cred.* is not a readable file'
expect_in "d: make-be.sh installs wtype and the credentials, root only" "$MAKEBE" 'install -y wtype'
expect_in "d: and the credentials with mode 0600" "$MAKEBE" 'install .*-m 0600 "\$APPCRED"'
expect_in "d: tests/app-compat is part of the installed kit" "$MAKEBE" '^PATHS=.*tests/app-compat'
# the exact set of names, order-free: a stale list, a missing helper or an extra one fails, and a
# mention in a comment is not the loop that installs them
expect_list() { # NAME FILE LINE-PATTERN PREFIX WANTED
	_lines=$(grep -E "$3" "$2" 2> /dev/null)
	if [ -n "$_lines" ] && [ "$(printf '%s\n' "$_lines" | wc -l | tr -d ' ')" -eq 1 ]; then
		_got=$(printf '%s\n' "$_lines" | sed "s/^.*$4//; s/; do$//")
	else
		_got=
	fi
	if [ -n "$_got" ] && [ "$(printf '%s\n' $_got | sort)" = "$(printf '%s\n' $5 | sort)" ]; then
		ok "$1"
	else
		bad "$1 (list is '$_got', want '$5')"
	fi
}
KIT_CHECKED='run.sh summary.py matrix.tsv lib/words.sh lib/driver.sh lib/result.sh lib/judge.sh lib/cell.sh lib/plan.sh lib/host-facts.sh lib/preflight.sh lib/prepare.sh lib/xwrapper.sh lib/xorg-config.sh lib/vt.sh lib/hostlog.sh lib/credentials.sh lib/path-trust.sh lib/compositor.sh lib/usage.txt tools/vtsession.c drivers/nvidia.sh drivers/DEFAULT'
expect_list "d: make-be.sh installs the exact set of helpers" "$MAKEBE" \
	'^\[ "\$APP" = 0 \] \|\| for _f in .*; do$' 'for _f in ' "$KIT_CHECKED"
for _f in lib/judge.sh lib/host-facts.sh lib/xorg-config.sh lib/plan.sh; do
	if [ -f "$REPO/tests/app-compat/$_f" ]; then ok "d: the helper tests/app-compat/$_f is there for the kit"; else bad "d: the helper tests/app-compat/$_f is missing"; fi
done
# every file any kit script sources is in the checked set: a sourced helper that is not listed
# would be missing from a build environment without anyone noticing.  The scan reads every kit
# script (the checked files and the steps), allows leading whitespace, and must find something.
_scan=
for _f in $KIT_CHECKED; do
	[ -f "$REPO/tests/app-compat/$_f" ] && _scan="$_scan $REPO/tests/app-compat/$_f"
done
for _f in "$REPO"/tests/app-compat/steps/*.sh; do
	[ -f "$_f" ] && _scan="$_scan $_f"
done
_sourced=$(grep -hoE '^[[:space:]]*\.[[:space:]]+"\$HERE/[A-Za-z0-9._/-]+"' $_scan 2> /dev/null |
	sed 's|^[^/]*/||; s|"||' | sort -u)
if [ -z "$_sourced" ]; then
	bad "d: the sourced-file scan found nothing (the pattern or the file list is broken)"
else
	for _f in $_sourced; do
		case " $KIT_CHECKED " in
		*" $_f "*) ok "d: the kit sources $_f and make-be.sh checks it" ;;
		*) bad "d: the kit sources $_f but make-be.sh does not check it" ;;
		esac
	done
fi
expect_in "d: the step's rc.conf.d lines are written under -A only" "$MAKEBE" 'nvidia_native_tools_testboot_app_compat="YES"'
expect_in "d: the build prints the plan of the dry run" "$MAKEBE" 'app-compat/run.sh.* -n'

# ---- (e) check-be.sh --------------------------------------------------------------------------------------
expect_in "e: check-be.sh reads the step's switch" "$CHECKBE" 'nvidia_native_tools_testboot_app_compat'
# the exact set: the helpers and the steps are compared with the commit, not merely mentioned, and
# the loop is anchored at the start of a line (a commented-out loop does not match)
expect_list "e: check-be.sh compares the exact set of kit files with the commit" "$CHECKBE" \
	'^[[:space:]]*for _n in .*; do$' 'for _n in ' \
	'run.sh summary.py baseline.py matrix.tsv lib/words.sh lib/driver.sh lib/result.sh lib/judge.sh lib/cell.sh lib/plan.sh lib/host-facts.sh lib/preflight.sh lib/prepare.sh lib/xwrapper.sh lib/xorg-config.sh lib/vt.sh lib/hostlog.sh lib/credentials.sh lib/path-trust.sh lib/compositor.sh lib/usage.txt tools/vtsession.c drivers/nvidia.sh drivers/DEFAULT steps/with-xorg.sh steps/with-sway.sh steps/with-wayfire.sh steps/vt-return.sh steps/find-drm-node.sh'
expect_in "e: against the file of the commit" "$CHECKBE" 'git_ show "\$COMMIT:tests/app-compat/\$_n"'
expect_in "e: check-be.sh checks the video group of the clone" "$CHECKBE" 'video'
expect_in "e: check-be.sh checks wtype and the credentials of the clone" "$CHECKBE" 'wtype is in the clone'
expect_in "e: and that the credentials are root only, mode 600" "$CHECKBE" 'credentials are installed, root only, mode 600'

# ---- (f) the dry run on this host -----------------------------------------------------------------------
env -u APPC_TEST_HOOKS -u APPC_PKG sh "$REPO/tests/app-compat/run.sh" -n > "$W/dry.out" 2> "$W/dry.err"
expect_rc "f: the dry run passes on this host" $? 0
expect_in "f: it prints the plan" "$W/dry.out" '^app-compat plan'
expect_in "f: it names the missing packages" "$W/dry.out" '^missing packages:'
expect_in "f: it says nothing is run" "$W/dry.out" 'nothing is run'

# ---- (g) the documents ---------------------------------------------------------------------------------
if mandoc -T lint -W warning "$REPO/man/app-compat-run.1" > "$W/man.lint" 2>&1 && [ ! -s "$W/man.lint" ]; then ok "g: the man page app-compat-run.1 is mandoc -T lint -W warning clean"; else bad "g: app-compat-run.1 does not lint: $(head -2 "$W/man.lint" | tr '\n' ' ')"; fi
for opt in u P S d o m t C r V M k B g n p; do
	expect_in "g: the man page documents the option -$opt" "$REPO/man/app-compat-run.1" "^\\.It Fl $opt( |\$)"
done
sh "$REPO/tests/app-compat/run.sh" -h > "$W/runhelp.out" 2>&1
expect_in "g: run.sh -h prints the usage" "$W/runhelp.out" 'Usage: sh tests/app-compat/run.sh'
expect_in "g: the README names the step and its flag" "$REPO/README.md" 'make-be\.sh -A'
expect_in "g: the README says it is off by default" "$REPO/README.md" 'off by default'
expect_in "g: ROWS.md names the app-compat row" "$KITDIR/ROWS.md" '`app-compat`'

# ---- (h) named values: no bare mode, descriptor or option number in the kit -----------------------------------------
# a mode is a named value (MODE_*, *_MODE), a descriptor is a named value (*_FD); the numbers of the standard streams
# (0, 1, 2) stay; a line carrying 'literal: why' is skipped.  The scan reads every shell file of the kit and prints file:line of a hit.
_bare=$(for _f in "$REPO"/tests/app-compat/run.sh "$REPO"/tests/app-compat/lib/*.sh "$REPO"/tests/app-compat/steps/*.sh; do
	grep -n -E -e '-perm -?[0-9]{3,4}' -e 'chmod [0-7]{3,4}' -e 'install -d -m [0-7]{3,4}' -e '[^0-9<>&"$[:alnum:]][3-9]>' -e '(-R|-displayfd) [0-9]' "$_f" |
		grep -v -F 'literal:' | sed "s|^|${_f#$REPO/}:|"
done)
if [ -z "$_bare" ]; then ok "h: the kit has no bare mode, descriptor or option number"; else bad "h: bare numbers: $(printf '%s' "$_bare" | head -3 | tr '\n' ' ')"; fi

PASSED=$(grep -c '^ok$' "$TALLY")
FAILED=$(grep -c '^bad$' "$TALLY")
printf 'app-compat kit: %d ok, %d failed\n' "$PASSED" "$FAILED"
[ "$FAILED" -eq 0 ] && [ "$PASSED" -gt 0 ]

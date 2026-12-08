#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# native_tools_kit_test.sh - the native-tools test-boot kit (tests/native-tools-testboot/, Track #2362) is sound
# without a boot:
#   (a) guard_env: a listing with a linux module (linux64, nvidia_linux.ko without linux64, linuxkpi) fails; a
#       compat.linux that answers fails; a kldstat that failed, printed nothing or lacks kernel or a required file is
#       an error; a sysctl failure that is not "unknown oid" is an error; a clean listing passes; guard_env_delta finds
#       a module that appeared; the capture of the 2026-11-23 boot fails, and the failure names the loader it can see
#       (the loader list, an rc.d service with required_modules, devd) and points at check-be.sh; it names no service
#       when it cannot see one; guard_rc_loaders names that service and that devd rule (and stops naming them when
#       the probe only probes), resolves the rcvar built from the name of the script and the defaults of the script,
#       and reports a service it cannot read as unknown; a service whose enable state cannot be read (it has no
#       rcvar: devd starts it per device) is an offender only when the modules it loads are forbidden, and one that
#       loads none of them is skipped; guard_rc_expand keeps the default of ${var-default}; the
#       defaults of a script and the rc.conf are read with the same rule; a service that its own script enables is
#       enabled; a devd rule that starts a service which loads a driver is a loader too; the summary of the capture
#       has the layout summarize.py writes today;
#   (b) guard_brand: /bin/sh passes, a #! script passes, a copy of /bin/echo branded Linux fails, a text file fails, a
#       missing file is an error;
#   (c) guard_trace on real ktrace runs: a script that runs the Linux-branded copy by absolute path (not declared
#       anywhere) fails; a clean script passes; a trace without the tool is an error; an empty trace is an error; a
#       kldload call in the trace fails;
#   (d) summarize.py: a run with skipped rows is incomplete, a failed row is fail, a missing done row is fail, a row
#       left running is an error, a fully passing run is pass, a planned row never written with no earlier failure is
#       an error; summary.json validates against native-tools-summary.schema.json, and a planted wrong status is
#       refused;
#   (e) make-be.sh with the test hooks and a fake clone: amdgpu and linux64 are stripped from kld_list, linux_enable
#       becomes NO, devmatch_blocklist is set in rc.conf and loader.conf, the staged files are installed, the static
#       rows are written; the enabled rc.d service whose required_modules loads amdgpu (drm_ready) is turned off, the
#       service whose rcvar is built from its name is turned off too, a service that cannot be read is refused, a base
#       with /etc/rc.d/bluetooth (a service whose enable state cannot be read and whose modules are no driver) is
#       built, one with a forbidden module in that list is refused, the
#       hwprobe service gets the command probe (and the base is refused when another rc.conf file sets it back), a base
#       with a devd rule that starts a service which loads a driver is refused, the
#       owner of the run directory is recorded (and refused when it is not a user of the boot environment), a
#       copy-out whose parent is owned by root is refused; a base whose loader.conf loads linux is refused; an existing
#       BE name is refused with the next free number; check-be.sh -m -U on the fake clone passes every check but the
#       commit comparison, and refuses a clone with drm_ready enabled, with a service it cannot read, with a devd rule
#       that loads a driver or starts a service which loads one, or with the hwprobe command apply (naming the service
#       and the module);
#   (f) the rc one-shot, run in the foreground with stubbed system commands: the rows come out in order, env-before
#       and env-loaded pass, nvrm-info-native passes (the real nvrm-info, traced), the static rows carry their status,
#       testboot-return is called last, the run is copied out and given to the recorded owner (0700, the files 0600);
#       the hand-over of the copy (own_run) gives away only the files of the run, leaves a planted link alone and says
#       which directory it could not give away;
#   (g) every script is valid sh; the rc script (comments left out) has no kldload of a linux module, no kldunload
#       other than the one of nvidia-uvm, and no bectl activate; the README states the rule of the guard, not the history of the change.
# (e) and (f) make a stage in the test scratch directory, from NVNT_STAGE when set, else by building the modules from
# this checkout (with the already-built RM cores) and building libnvrm/nvrm-info in scratch.  Real Linux-dependent
# control modules are optional: NVNT_PHASE0_KO, NVNT_UVM_KO and NVNT_DRM_KO.  Their absence prints a named skip;
# synthetic plants keep the rules tested.
# Run: sh tests/native_tools_kit_test.sh   (no root; writes only under $GB10_WORK/tmp)

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
repo=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
KIT=$repo/tests/native-tools-testboot
. "$repo/tests/libnvrm/board-amp001.env"
WORK=${GB10_WORK:-$repo/work}
mkdir -p "$WORK/tmp"
# check-be.sh finds the dataset of the copy-out directory with zfs(8) and refuses a copy-out it cannot place.  On a
# machine whose work root is not on ZFS (a build node) the clone checks would all end in that one FAIL, "no dataset
# found for it": it is the environment, not the kit, so it is named here and not counted against the checks that
# would pass without it.  ENV_FAIL_RE is the pattern of FAIL lines left out of those checks (one that matches no line
# when a dataset exists).
ENV_FAIL_RE='^$^'
if [ -z "$(zfs list -H -o name -- "$WORK" 2> /dev/null | sed -n 1p)" ]; then
	ENV_FAIL_RE='no dataset found for it'
	echo "skip check-be.sh copy-out dataset: no ZFS dataset holds $WORK (environment); its FAIL line is left out of the clone checks"
fi
T=$(mktemp -d "$WORK/tmp/nvnt-kit.XXXXXX") || exit 2
# the stubs find the run directories through this: the work root of the kit
# runs.  It is in the environment, never in a generated source, so a path
# with a space, a quote or a newline in it cannot become code.
KIT_TEST_WORK=$T
export KIT_TEST_WORK

# (guard) no path reaches /sbin/shutdown during host tests.  G1: these sentinels and the override exist before any kit code runs.
SENT=$T/sentinel
SENT2=$T/sentinel-real
mkdir -p "$SENT/shutdown-child" "$SENT2"
cat > "$SENT/shutdown" <<EOF
#!/bin/sh
printf 'REACHED %s %s\n' "\$0" "\$*" >> "$SENT/hits"
exit 99
EOF
cat > "$SENT2/real-shutdown" <<EOF
#!/bin/sh
printf 'REAL REACHED %s\n' "\$*" >> "$SENT2/hits"
exit 99
EOF
cp /bin/sleep "$SENT/shutdown-child/shutdown"
nvidia_native_tools_testboot_shutdown=$T/shutdown-stub
cat > "$nvidia_native_tools_testboot_shutdown" <<EOF
#!/bin/sh
printf '%s\n' "\$*" >> "$T/shutdown-args"
"$SENT/shutdown-child/shutdown" 300 &
_child=\$!
printf '%s\n' "\$_child" >> "$T/shutdown-children"
# F6: the pid is not printed until the child is a process named shutdown (the fork has exec'd); a bounded poll on ps, no sleep
_i=0
while [ "\$(ps -o comm= -p "\$_child" 2> /dev/null | tr -d ' ')" != shutdown ]; do
	_i=\$((_i + 1))
	[ "\$_i" -lt 2000 ] || exit 1
done
printf 'shutdown: [pid %s]\n' "\$_child"
exit 0
EOF
chmod 0755 "$SENT/shutdown" "$SENT2/real-shutdown" "$nvidia_native_tools_testboot_shutdown"
PATH=$SENT:/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
export PATH nvidia_native_tools_testboot_shutdown
DM_DECOY=
reap_stub_children() {
	[ ! -f "$T/shutdown-children" ] || while IFS= read -r _child; do
		case $_child in '' | *[!0-9]*) continue ;; esac
		[ "$(ps -o uid= -o comm= -p "$_child" 2> /dev/null | tr -d ' ')" = "$(id -u)shutdown" ] && kill "$_child" 2> /dev/null || :
	done < "$T/shutdown-children"
	[ ! -e "$T/shutdown-children" ] || : > "$T/shutdown-children"
}
cleanup() {
	reap_stub_children
	case $DM_DECOY in '' | *[!0-9]*) ;; *) kill "$DM_DECOY" 2> /dev/null || :; wait "$DM_DECOY" 2> /dev/null || : ;; esac
	DM_DECOY=
	rm -rf "$T"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
if [ -z "$nvidia_native_tools_testboot_shutdown" ] || [ "$nvidia_native_tools_testboot_shutdown" = /sbin/shutdown ]; then
	echo "guard: the harness left nvidia_native_tools_testboot_shutdown at /sbin/shutdown" >&2
	exit 1
fi
if [ ! -f "$nvidia_native_tools_testboot_shutdown" ] || [ ! -x "$nvidia_native_tools_testboot_shutdown" ] || [ -u "$nvidia_native_tools_testboot_shutdown" ]; then
	echo "guard: the nvidia_native_tools_testboot_shutdown stub is not a non-setuid executable file" >&2
	exit 1
fi
if [ "$(id -u)" = 0 ]; then
	echo "guard: the host-only test must run as the current non-root user" >&2
	exit 1
fi
STAGE=$T/stage
SHAFILE=$STAGE/SHA256.txt
pass=0; fail=0
ok() { pass=$((pass + 1)); echo "ok   $*"; }
no() { fail=$((fail + 1)); echo "FAIL $*"; }
skip() { echo "skip $1: $2 not set ($3)"; }
ok "G1 sentinels are first in PATH and the exported shutdown override is a non-setuid executable stub"
expect() {	# expect <want status> <got status> <what>
	if [ "$1" = "$2" ]; then ok "$3"; else no "$3 (exit $2, wanted $1)"; fi
}
expect_msg() {	# expect_msg <want status> <got status> <what> <output of the check>: a failure carries the output
	if [ "$1" = "$2" ]; then ok "$3"; else no "$3 (exit $2, wanted $1): $4"; fi
}
# mk_kenv_stub <path>: the stub of kenv(8) that keeps the value in the file
# KENV_VALUE_FILE names.  The path is never written into the generated
# source: the stub reads it from the environment, so a path with a space, a
# quote or a newline in it cannot become code.
mk_kenv_stub() {
	cat > "$1" <<'EOF'
#!/bin/sh
_f=${KENV_VALUE_FILE:?the stub needs the file that holds the value}
case "$1" in
-u) [ -n "$2" ] || exit 1; rm -f "$_f"; exit 0 ;;
-*) echo "kenv: illegal option -- ${1#-}" >&2; exit 1 ;;
*=*) v=${1#*=}; printf '%s' "$v" > "$_f"; exit 0 ;;
*) [ -f "$_f" ] && cat "$_f"; exit 0 ;;
esac
EOF
	chmod 0755 "$1"
}
. "$KIT/bare-shutdown-check.sh"	# the one detector, shared with check-be.sh: bare_shutdown_lines FILE prints the offending lines
bare_shutdown() {	# bare_shutdown <rc file>: 0 when the file calls shutdown other than through the guarded variable
	[ -n "$(bare_shutdown_lines "$1")" ]
}
guard_static() {	# guard_static <rc copy> <reason log>: the G4 static contract, without running the file
	_gs_file=$1; _gs_log=$2; _gs_bad=0
	: > "$_gs_log"
	_gs_guard=$(sed -n '/^deadman_allowed()/,/^}/p' "$_gs_file")
	_gs_dec=$(sed -n '/^dm_decide()/,/^}/p' "$_gs_file")
	_gs_both=$(printf '%s\n%s\n' "$_gs_dec" "$_gs_guard")
	[ -n "$_gs_guard" ] || { echo "deadman_allowed is missing" >> "$_gs_log"; _gs_bad=1; }
	[ -n "$_gs_dec" ] || { echo "dm_decide is missing" >> "$_gs_log"; _gs_bad=1; }
	printf '%s\n' "$_gs_guard" | grep -qF 'dm_decide' || { echo "deadman_allowed does not call dm_decide" >> "$_gs_log"; _gs_bad=1; }
	printf '%s\n' "$_gs_guard" | grep -qF 'id -u' || { echo "deadman_allowed lacks id -u" >> "$_gs_log"; _gs_bad=1; }
	for _gs_needle in autoboot rc_fast rc_arg nvidia_native_tools_testboot_marker; do
		printf '%s\n' "$_gs_both" | grep -qF "$_gs_needle" || { echo "the guard lacks $_gs_needle" >> "$_gs_log"; _gs_bad=1; }
	done
	printf '%s\n' "$_gs_guard" | grep -q 'nvidia_native_tools_testboot_bectl.*list -H' || { echo "deadman_allowed lacks the bectl list query" >> "$_gs_log"; _gs_bad=1; }
	printf '%s\n' "$_gs_guard" | grep -qF '$2 ~ /N/' || { echo "deadman_allowed lacks the active-BE query" >> "$_gs_log"; _gs_bad=1; }
	printf '%s\n' "$_gs_dec" | grep -qF '[ "$6" != "$5" ]' || { echo "dm_decide lacks the current-BE/marker comparison" >> "$_gs_log"; _gs_bad=1; }
	[ "$(grep -oF '/sbin/shutdown' "$_gs_file" | wc -l | tr -d ' ')" = 1 ] || { echo "the real shutdown path does not occur exactly once" >> "$_gs_log"; _gs_bad=1; }
	[ "$(grep -c '^[[:space:]]*"\$nvidia_native_tools_testboot_shutdown" -r ' "$_gs_file")" = 1 ] || { echo "the quoted shutdown-variable call does not occur exactly once" >> "$_gs_log"; _gs_bad=1; }
	if bare_shutdown "$_gs_file"; then echo "a bare shutdown call remains" >> "$_gs_log"; _gs_bad=1; fi
	grep -Eq 'pgrep|pkill' "$_gs_file" && { echo "pgrep/pkill remains" >> "$_gs_log"; _gs_bad=1; }
	grep -qF 'ps -o uid= -o comm= -p "$1"' "$_gs_file" || { echo "exact-pid ps confirmation is missing" >> "$_gs_log"; _gs_bad=1; }
	grep -qF 'DM_CHILD=$_dm_pid' "$_gs_file" || { echo "the confirmed pid is not recorded" >> "$_gs_log"; _gs_bad=1; }
	grep -qF 'kill "$DM_CHILD"' "$_gs_file" || { echo "exact-pid cancellation is missing" >> "$_gs_log"; _gs_bad=1; }
	return "$_gs_bad"
}
# dm_table <rc file>: the dm_decide result of every single-condition failure and of the all-true row, as one line
dm_table() {
	sed -n '/^dm_decide()/,/^}/p' "$1" > "$T/dm_decide.fn"
	_t=
	for _row in "1001 yes yes start M M" "0 no yes start M M" "0 - yes start M M" "0 yes - start M M" "0 yes yes stop M M" "0 yes yes start - M" "0 yes yes start M OTHER" "0 yes yes start M -" "0 yes yes start M M"; do
		set -- $_row
		_a2=$2; _a3=$3; _a4=$4; _a5=$5; _a6=$6
		[ "$_a2" != - ] || _a2=; [ "$_a3" != - ] || _a3=; [ "$_a5" != - ] || _a5=; [ "$_a6" != - ] || _a6=
		sh -c '. "$1"; shift; dm_decide "$@" > /dev/null' dm "$T/dm_decide.fn" "$1" "$_a2" "$_a3" "$_a4" "$_a5" "$_a6"; _t="$_t $?"
	done
	echo "${_t# }"
}
. "$KIT/guard.sh"

# (e) root must not inherit a work directory under root's home when a defaulted path is needed
(unset GB10_WORK; guard_work_default 0 make-be.sh "-m -s -o") > "$T/root-mb.out" 2>&1
expect 2 $? "make-be.sh: root without GB10_WORK refuses the defaulted paths"
grep -q 'set GB10_WORK or pass -m -s -o' "$T/root-mb.out" && ok "make-be.sh: the root refusal says how to provide the paths" || no "make-be.sh: $(cat "$T/root-mb.out")"
(unset GB10_WORK; guard_work_default 0 check-be.sh -s) > "$T/root-cb.out" 2>&1
expect 2 $? "check-be.sh: root without GB10_WORK refuses the defaulted hash list"
grep -q 'set GB10_WORK or pass -s' "$T/root-cb.out" && ok "check-be.sh: the root refusal says how to provide the hash list" || no "check-be.sh: $(cat "$T/root-cb.out")"
(unset GB10_WORK; guard_work_default 1001 make-be.sh "-m -s -o"); expect 0 $? "make-be.sh: non-root keeps the HOME default"
(GB10_WORK="$WORK"; guard_work_default 0 check-be.sh -s); expect 0 $? "check-be.sh: an explicit GB10_WORK is accepted for root"

. "$repo/tests/native_tools_kit/suite/01_guard_env.sh"
. "$repo/tests/native_tools_kit/suite/02_guard_brand_and_trace.sh"
. "$repo/tests/native_tools_kit/suite/03_summarize_rows.sh"
. "$repo/tests/native_tools_kit/suite/04_stage_setup.sh"

if [ -n "$stage_error" ]; then
	no "the test stage could not be made:$stage_error; provide the pinned sources and built RM cores, or set NVNT_STAGE"
else
	. "$repo/tests/native_tools_kit/suite/05_make_be_clone.sh"
	. "$repo/tests/native_tools_kit/suite/06_rc_one_shot.sh"

UVMT=$T/uvm-tests
if mkuvm "$UVMT" "$STAGE/nvidia.ko"; then
	. "$repo/tests/native_tools_kit/suite/07_uvm_stubs.sh"

else
	no "mkuvm could not build the uvm stand-ins (cc)"
fi
fi

. "$repo/tests/native_tools_kit/suite/08_static_checks.sh"

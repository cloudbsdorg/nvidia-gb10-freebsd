#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# native_tools_kit_test.sh - the native-tools test-boot kit (tests/native-tools-testboot/) is sound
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
. "$repo/tests/libnvrm/board-altra-rtx5060ti.env"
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
[ "$ENV_FAIL_RE" = '^$^' ] || echo "check-be.sh copy-out dataset" >> "$T/skipped.rows"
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
# the pid is not printed until the child is a process named shutdown (the fork has exec'd); a bounded poll on ps, no sleep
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

# The guide should describe the configurable return target and its default.
normal_default=$(sed -n 's/^NORMAL=//p' "$KIT/make-be.sh")
if [ -n "$normal_default" ] &&
    grep -Fq 'normal boot environment selected with `-N`' "$KIT/ROWS.md" &&
    grep -Fq "(default \`$normal_default\`)" "$KIT/ROWS.md" &&
    grep -Fq 'Use `-b` to select a different base.' "$KIT/ROWS.md"; then
	ok "the guide gives the configurable return target, its default and the base selector"
else
	no "the guide does not describe the return and base boot environments"
fi
# A row that is not run is said, and counted in the last line (a file: the call may be in a subshell).
skip() { echo "skip $1: $2 not set ($3)"; echo "$1" >> "$T/skipped.rows"; }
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

# (a) guard_env
cat > "$T/kld-clean" <<'EOF'
Id Refs Address                Size Name
 1  164 0xffff000000000000  1594e28 kernel (/boot/kernel/kernel)
	Contains modules:
		 Id Name
		295 cubic
 2    1 0xffff0005ce600000   993000 nvidia.ko (/boot/modules.nvnative-test/nvidia.ko)
	Contains modules:
		 Id Name
		500 nvidia
EOF
echo "sysctl: unknown oid 'compat.linux'" > "$T/sys-absent"
echo "compat.linux.osrelease: 5.15.0" > "$T/sys-present"
echo "sysctl: Operation not permitted" > "$T/sys-other"
guard_env "$T/kld-clean" 0 "$T/sys-absent" 1 nvidia.ko > /dev/null; expect 0 $? "guard_env: a clean listing passes"
{ cat "$T/kld-clean"; echo ' 3    1 0xffff0005ea000000    63000 linux64.ko (/boot/kernel/linux64.ko)'; } > "$T/kld-l64"
guard_env "$T/kld-l64" 0 "$T/sys-absent" 1 > /dev/null; expect 1 $? "guard_env: linux64.ko fails"
{ cat "$T/kld-clean"; echo ' 3    1 0xffff0005ea000000    63000 nvidia_linux.ko (/boot/modules/nvidia_linux.ko)'; } > "$T/kld-nvl"
guard_env "$T/kld-nvl" 0 "$T/sys-absent" 1 > /dev/null; expect 1 $? "guard_env: nvidia_linux.ko without linux64 fails"
{ cat "$T/kld-clean"; printf ' 4    2 0xffff0005ef000000    26000 drm.ko (/boot/modules/drm.ko)\n\tContains modules:\n\t\t Id Name\n\t\t612 linuxkpi\n'; } > "$T/kld-lkpi"
guard_env "$T/kld-lkpi" 0 "$T/sys-absent" 1 > /dev/null; expect 1 $? "guard_env: a module named linuxkpi inside another file fails"
{ cat "$T/kld-clean"; echo ' 5    1 0xffff0005ef100000    16000 lindebugfs.ko (/boot/modules/lindebugfs.ko)'; } > "$T/kld-ldfs"
guard_env "$T/kld-ldfs" 0 "$T/sys-absent" 1 > /dev/null; expect 1 $? "guard_env: lindebugfs.ko fails"
guard_env "$T/kld-clean" 0 "$T/sys-present" 0 > /dev/null; expect 1 $? "guard_env: compat.linux that answers fails"
guard_env "$T/kld-clean" 0 "$T/sys-other" 1 > /dev/null; expect 2 $? "guard_env: a sysctl failure that is not unknown oid is an error"
guard_env "$T/kld-clean" 1 "$T/sys-absent" 1 > /dev/null; expect 2 $? "guard_env: kldstat that failed is an error"
: > "$T/kld-empty"
guard_env "$T/kld-empty" 0 "$T/sys-absent" 1 > /dev/null; expect 2 $? "guard_env: an empty listing is an error"
sed -n '1,5p' "$T/kld-clean" > "$T/kld-kernel-only"
guard_env "$T/kld-kernel-only" 0 "$T/sys-absent" 1 nvidia.ko > /dev/null; expect 2 $? "guard_env: a listing without the required nvidia.ko is an error"
sed '2,5d' "$T/kld-clean" > "$T/kld-no-kernel"
guard_env "$T/kld-no-kernel" 0 "$T/sys-absent" 1 > /dev/null; expect 2 $? "guard_env: a listing without kernel is an error"
cp "$T/kld-nvl" "$T/after"; guard_env_delta "$T/kld-clean" "$T/after" > /dev/null; expect 1 $? "guard_env_delta: a module that appeared fails"
cp "$T/kld-clean" "$T/after2"; guard_env_delta "$T/kld-clean" "$T/after2" > /dev/null; expect 0 $? "guard_env_delta: no change passes"
# the env-before listing of the 2026-11-22 native-tools boot (stock kernel with COMPAT_LINUXKPI): Linux-named module
# records inside the kernel file are not loaded files; they are listed, and the guard passes
FIX=$repo/tests/data/native-tools-env-before-20261122T072752Z.kldstat
guard_env "$FIX" 0 "$T/sys-absent" 1 > "$T/fix.out"; expect 0 $? "guard_env: the 2026-11-22 boot listing (kernel-built-in lkpi and usb_linux records) passes"
_krec=$(sed -n 's/^records //p' "$T/fix.out")
for _r in uhub/usb_linux lkpi_iic/iicbus lkpi_iicbb/iicbb drm/lkpi_iic drmn/lkpi_iicbb pci/lkpi_mlx5_core_pci_table; do
	case " $_krec " in *" $_r "*) ok "guard_env: kernel record $_r is listed as info" ;; *) no "guard_env: kernel record $_r is not listed ($_krec)" ;; esac
done
_r=sentinel; _name=sentinel; _x=$(guard_env "$FIX" 0 "$T/sys-absent" 1)
[ "$_r $_name" = "sentinel sentinel" ] && ok "guard_env in a command substitution leaves the caller variables alone" || no "guard_env changed _r or _name"
# a Linux-layer module under an innocuous file name: its record gives it away
{ cat "$FIX"; printf '99    1 0xffff0005ea000000    63000 foo.ko (/boot/modules/foo.ko)\n\tContains modules:\n\t\t Id Name\n\t\t700 linux64elf\n'; } > "$T/fix-foo"
guard_env "$T/fix-foo" 0 "$T/sys-absent" 1 > "$T/fix-foo.out"; expect 1 $? "guard_env: a record linux64elf inside foo.ko fails"
grep -q 'foo.ko:linux64elf' "$T/fix-foo.out" && ok "guard_env: the message names foo.ko:linux64elf" || no "guard_env: $(head -1 "$T/fix-foo.out")"
{ cat "$FIX"; printf '99    1 0xffff0005ea000000    63000 foo.ko (/boot/modules/foo.ko)\n\tContains modules:\n\t\t Id Name\n\t\t701 drmn/lkpi_iic\n'; } > "$T/fix-foo2"
guard_env "$T/fix-foo2" 0 "$T/sys-absent" 1 > "$T/fix-foo2.out"; expect 1 $? "guard_env: a record drmn/lkpi_iic inside foo.ko fails"
[ "$(sed -n 's/^records //p' "$T/fix-foo2.out" | tr ' ' '\n' | grep -cx 'drmn/lkpi_iic')" = 1 ] && ok "guard_env: drmn/lkpi_iic is listed once, from the kernel" || no "guard_env: drmn/lkpi_iic is not listed exactly once"
{ cat "$FIX"; echo '99    1 0xffff0005ea000000    63000 drm.ko (/boot/modules/drm.ko)'; } > "$T/fix-drm"
guard_env "$T/fix-drm" 0 "$T/sys-absent" 1 > /dev/null; expect 1 $? "guard_env: the boot listing plus drm.ko fails"
{ cat "$FIX"; echo '99    1 0xffff0005ea000000    63000 linux64.ko (/boot/kernel/linux64.ko)'; } > "$T/fix-l64"
guard_env "$T/fix-l64" 0 "$T/sys-absent" 1 > /dev/null; expect 1 $? "guard_env: the boot listing plus linux64.ko fails"
{ cat "$FIX"; echo '99    1 0xffff0005ea000000    63000 nvidia_modeset_linux.ko (/boot/modules/nvidia_modeset_linux.ko)'; } > "$T/fix-nml"
guard_env "$T/fix-nml" 0 "$T/sys-absent" 1 > /dev/null; expect 1 $? "guard_env: the boot listing plus nvidia_modeset_linux.ko fails"
{ cat "$FIX"; echo '99    1 0xffff0005ea000000    63000 linsysfs.ko (/boot/kernel/linsysfs.ko)'; } > "$T/fix-lsfs"
guard_env "$T/fix-lsfs" 0 "$T/sys-absent" 1 > /dev/null; expect 1 $? "guard_env: the boot listing plus linsysfs.ko fails"
guard_env "$FIX" 0 "$T/sys-present" 0 > /dev/null; expect 1 $? "guard_env: the boot listing with compat.linux answering fails"
# the capture of the 2026-11-23 native-tools boot: the clone had kld_list stripped, yet amdgpu.ko, drm.ko,
# linuxkpi_video.ko, dmabuf.ko, lindebugfs.ko and ttm.ko were loaded (an rc.d service loads them by itself)
FIX23=$repo/tests/data/native-tools-boot-20261123T013024Z/env-before.kldstat
SUM23=$repo/tests/data/native-tools-boot-20261123T013024Z/summary.txt
if [ -f "$FIX23" ]; then ok "the capture of the 2026-11-23 boot is in the tree"; else no "the capture of the 2026-11-23 boot is missing"; fi
guard_env "$FIX23" 0 "$T/sys-absent" 1 > "$T/fix23.out"; expect 1 $? "guard_env: the 2026-11-23 boot listing (amdgpu.ko, drm.ko, linuxkpi_video.ko, dmabuf.ko, lindebugfs.ko, ttm.ko) fails"
_g23=$(head -1 "$T/fix23.out")
# the message points at check-be.sh, it does not blame kld_list alone, and it names no service it cannot see
printf '%s' "$_g23" | grep -q 'check-be.sh' && ok "guard_env: the failure of the 2026-11-23 capture points at check-be.sh" || no "guard_env: the failure does not point at check-be.sh: $_g23"
printf '%s' "$_g23" | grep -q 'not kld_list alone' && no "guard_env: the failure still blames kld_list alone: $_g23" || ok "guard_env: the failure does not blame kld_list alone"
printf '%s' "$_g23" | grep -q 'drm_ready' && no "guard_env: the failure names drm_ready although no tree was read: $_g23" || ok "guard_env: the failure names no service when no tree was read"
# the summary of that boot is a fixture of the capture: it must name the files the capture shows
if [ -f "$SUM23" ]; then
	ok "the summary of the 2026-11-23 boot is in the tree"
	_bad=
	for _f in amdgpu.ko drm.ko linuxkpi_video.ko dmabuf.ko lindebugfs.ko ttm.ko; do
		grep -q "$_f" "$SUM23" || _bad="$_bad (not in the summary)$_f"
		grep -q "$_f" "$FIX23" || _bad="$_bad (not in the capture)$_f"
	done
	[ -z "$_bad" ] && ok "the summary of the 2026-11-23 boot names the files the capture shows" || no "the summary of the 2026-11-23 boot and its capture disagree:$_bad"
	[ "$(tail -1 "$SUM23")" = FAIL ] && ok "the summary of the 2026-11-23 boot ends with FAIL" || no "the summary of the 2026-11-23 boot ends with $(tail -1 "$SUM23")"
	# the summary of the capture has the layout summarize.py writes today: a row line is rendered and the fixture
	# must start with the same prefix, so the fixture cannot drift away from the format
	mkdir -p "$T/fmt23"
	/usr/local/bin/python3 -I -c 'import json,sys; open(sys.argv[1],"w").write(json.dumps({"row":"env-before","status":"fail","detail":"x"})+"\n")' "$T/fmt23/results.jsonl"
	/usr/local/bin/python3 -I "$KIT/summarize.py" "$T/fmt23" > "$T/fmt23.txt" 2>&1
	_pre=$(printf '%s\n' "$(grep '^fail  *env-before' "$T/fmt23.txt" | head -1)" | sed -e 's/.$//')
	case "$(grep '^fail  *env-before' "$SUM23" | head -1)" in
	"$_pre"*) ok "the summary of the 2026-11-23 boot has the layout summarize.py writes today" ;;
	*) no "the summary of the 2026-11-23 boot does not have the layout summarize.py writes today" ;;
	esac
	case "fail env-before x" in
	"$_pre"*) no "the summary layout: the control cannot fail: a row line with another layout is accepted" ;;
	*) ok "control: the summary layout: a row line with another layout is seen (the check can fail)" ;;
	esac
else
	no "the summary of the 2026-11-23 boot is missing"
fi
# a fake root with a service that loads amdgpu by itself, and a devd rule that starts the probe: the guard names them
mkdir -p "$T/fakeroot/etc/rc.d" "$T/fakeroot/usr/local/etc/rc.d" "$T/fakeroot/usr/local/etc/devd"
printf 'drm_ready_enable="YES"\ndrm_ready_modules="amdgpu"\ncloudbsd_hwprobe_enable="YES"\n' > "$T/fakeroot/etc/rc.conf"
cat > "$T/fakeroot/usr/local/etc/rc.d/drm_ready" <<'EOF'
#!/bin/sh
# PROVIDE: drm_ready
name="drm_ready"
rcvar="drm_ready_enable"
load_rc_config $name
required_modules="${drm_ready_modules:-amdgpu}"
run_rc_command "$1"
EOF
cat > "$T/fakeroot/usr/local/etc/rc.d/cloudbsd_hwprobe" <<'EOF'
#!/bin/sh
# PROVIDE: cloudbsd_hwprobe
name="cloudbsd_hwprobe"
rcvar="cloudbsd_hwprobe_enable"
: "${cloudbsd_hwprobe_command:="apply"}"
load_rc_config $name
run_rc_command "$1"
EOF
chmod 0755 "$T/fakeroot/usr/local/etc/rc.d/drm_ready" "$T/fakeroot/usr/local/etc/rc.d/cloudbsd_hwprobe"
cat > "$T/fakeroot/usr/local/etc/devd/cloudbsd-gpu-hotplug.conf" <<'EOF'
attach 100 {
	match "class" "0x03.*";
	match "vendor" "0x1002";
	action "/usr/sbin/service cloudbsd_hwprobe quietstart &";
};
EOF
# a second tree with the idioms a script can use: the rcvar built from the name of the script, the modules as a
# default of the script, a module list that cannot be read, and a Linux-layer module the first list did not hold
mkdir -p "$T/fakeroot-idioms/etc/rc.d" "$T/fakeroot-idioms/usr/local/etc/rc.d"
printf 'drm_named_enable="YES"\ndrm_default_enable="YES"\ndrm_unknown_enable="YES"\ndrm_lsfs_enable="YES"\n' > "$T/fakeroot-idioms/etc/rc.conf"
cat > "$T/fakeroot-idioms/usr/local/etc/rc.d/drm_named" <<'EOF'
#!/bin/sh
# PROVIDE: drm_named
name="drm_named"
rcvar="${name}_enable"
required_modules="amdgpu"
run_rc_command "$1"
EOF
cat > "$T/fakeroot-idioms/usr/local/etc/rc.d/drm_default" <<'EOF'
#!/bin/sh
# PROVIDE: drm_default
name="drm_default"
rcvar="drm_default_enable"
: "${drm_default_modules:=amdgpu}"
required_modules="$drm_default_modules"
run_rc_command "$1"
EOF
cat > "$T/fakeroot-idioms/usr/local/etc/rc.d/drm_unknown" <<'EOF'
#!/bin/sh
# PROVIDE: drm_unknown
name="drm_unknown"
rcvar="drm_unknown_enable"
required_modules="${drm_unknown_modules}"
run_rc_command "$1"
EOF
cat > "$T/fakeroot-idioms/usr/local/etc/rc.d/drm_lsfs" <<'EOF'
#!/bin/sh
# PROVIDE: drm_lsfs
name="drm_lsfs"
rcvar="drm_lsfs_enable"
required_modules="linsysfs"
run_rc_command "$1"
EOF
# a service that its own script enables: the rc.conf says nothing about it
cat > "$T/fakeroot-idioms/usr/local/etc/rc.d/drm_enab" <<'EOF'
#!/bin/sh
# PROVIDE: drm_enab
name="drm_enab"
rcvar="drm_enab_enable"
: "${drm_enab_enable:="YES"}"
required_modules="amdgpu"
run_rc_command "$1"
EOF
chmod 0755 "$T/fakeroot-idioms/usr/local/etc/rc.d/"*
_l23=$(guard_rc_loaders "$T/fakeroot")
printf '%s\n' "$_l23" | grep -q 'rc.d service drm_ready (required_modules amdgpu)' && ok "guard_rc_loaders: the service that loads amdgpu by itself is named" || no "guard_rc_loaders: the service is not named: $_l23"
printf '%s\n' "$_l23" | grep -q 'devd rule cloudbsd-gpu-hotplug.conf starts cloudbsd_hwprobe' && ok "guard_rc_loaders: the devd rule that starts the probe is named" || no "guard_rc_loaders: the devd rule is not named: $_l23"
_l23i=$(guard_rc_loaders "$T/fakeroot-idioms")
# the rcvar built from the name of the script is resolved, so the service is known
printf '%s\n' "$_l23i" | grep -q 'rc.d service drm_named (required_modules amdgpu)' && ok "guard_rc_loaders: a service whose rcvar is built from its name is named" || no "guard_rc_loaders: the service with rcvar=\${name}_enable is not named: $_l23i"
# the default of the script itself is the module list
printf '%s\n' "$_l23i" | grep -q 'rc.d service drm_default (required_modules amdgpu)' && ok "guard_rc_loaders: a service whose modules are a default of the script is named" || no "guard_rc_loaders: the service with a script default is not named: $_l23i"
# the Linux-layer names of the guard list, not only the ones of the first list
printf '%s\n' "$_l23i" | grep -q 'rc.d service drm_lsfs (required_modules linsysfs)' && ok "guard_rc_loaders: a service that loads linsysfs is named" || no "guard_rc_loaders: the service that loads linsysfs is not named: $_l23i"
# a service that its own script enables is enabled: the rc.conf says nothing about it
printf '%s\n' "$(guard_rc_services "$T/fakeroot-idioms")" | grep -q '^drm_enab|drm_enab_enable|yes|amdgpu' \
    && ok "guard_rc_services: a service that its own script enables is enabled" \
    || no "guard_rc_services: the service its own script enables is not enabled: $(guard_rc_services "$T/fakeroot-idioms")"
printf '%s\n' "$_l23i" | grep -q 'rc.d service drm_enab (required_modules amdgpu)' \
    && ok "guard_rc_loaders: the service that its own script enables is named" \
    || no "guard_rc_loaders: the service that its own script enables is not named: $_l23i"
# the control: the reader of the old code, which ignored the defaults of the script, does not know the service
_ct=$( . "$KIT/guard.sh"; guard_rc_service_defaults() { :; }; guard_rc_services "$T/fakeroot-idioms" | grep '^drm_enab|' )
printf '%s' "$_ct" | grep -q '|yes|' \
    && no "guard_rc_services: the check cannot fail: the service is enabled even without the defaults of the script" \
    || ok "control: guard_rc_services: without the defaults of the script the service is not enabled (the check can fail)"
# a service that cannot be read is reported as unknown, not ignored
_l23u=$(guard_rc_offenders "$T/fakeroot-idioms")
printf '%s\n' "$_l23u" | grep -q '^drm_unknown|?|unknown|' && ok "guard_rc_offenders: a service whose modules cannot be read is reported as unknown" || no "guard_rc_offenders: the service that cannot be read is not reported: $_l23u"
printf '%s\n' "$_l23u" | grep -q '^drm_unknown|drm_unknown_enable|' && no "guard_rc_offenders: the service that cannot be read is reported as a known offender" || ok "guard_rc_offenders: the service that cannot be read is not reported as a known offender"
# a service whose enable state cannot be read (it has no rcvar: devd starts it per device) and whose modules are
# known is an offender only when the modules it loads are forbidden: the kit refused a base because of
# /etc/rc.d/bluetooth, whose modules are ng_bluetooth and friends, and none of them is a driver
mkdir -p "$T/fakeroot-bt/etc/rc.d"
cat > "$T/fakeroot-bt/etc/rc.d/bluetooth" <<'EOF'
#!/bin/sh
# PROVIDE: bluetooth
# REQUIRE: DEVFS
required_modules="ng_bluetooth ng_hci ng_l2cap ng_btsocket"
EOF
cat > "$T/fakeroot-bt/etc/rc.d/bt_amd" <<'EOF'
#!/bin/sh
# PROVIDE: bt_amd
required_modules="ng_bluetooth amdgpu ng_btsocket"
EOF
cat > "$T/fakeroot-bt/etc/rc.d/bt_unreadable" <<'EOF'
#!/bin/sh
# PROVIDE: bt_unreadable
required_modules="${bt_unreadable_modules}"
EOF
chmod 0755 "$T/fakeroot-bt/etc/rc.d/"*
_l24=$(guard_rc_offenders "$T/fakeroot-bt")
printf '%s\n' "$_l24" | grep -q '^bluetooth|' \
    && no "guard_rc_offenders: a service whose enable state is unknown and whose modules are not forbidden is an offender: $_l24" \
    || ok "guard_rc_offenders: a service whose enable state is unknown and whose modules are not forbidden is not an offender"
printf '%s\n' "$_l24" | grep -q '^bt_amd|?|unknown-enable|amdgpu' \
    && ok "guard_rc_offenders: a service whose enable state is unknown and whose modules are forbidden is an offender" \
    || no "guard_rc_offenders: the service whose modules are forbidden is not an offender: $_l24"
printf '%s\n' "$_l24" | grep -q '^bt_unreadable|?|unknown|' \
    && ok "guard_rc_offenders: a service whose enable state and modules are unknown is refused" \
    || no "guard_rc_offenders: the service that cannot be read is not refused: $_l24"
printf '%s\n' "$_l24" | grep -q '^bt_unreadable|?|unknown-enable|' \
    && no "guard_rc_offenders: the service that cannot be read is reported as one whose enable state is unknown" \
    || ok "guard_rc_offenders: the service that cannot be read is not reported as one whose enable state is unknown"
GUARD_ROOT=$T/fakeroot; export GUARD_ROOT
guard_env "$FIX23" 0 "$T/sys-absent" 1 > "$T/fix23-known.out"; expect 1 $? "guard_env with GUARD_ROOT fails the 2026-11-23 capture"
grep -q 'rc.d service drm_ready (required_modules amdgpu)' "$T/fix23-known.out" && ok "guard_env: the failure names the loader it can see" || no "guard_env: the failure names no loader: $(head -1 "$T/fix23-known.out")"
grep -q 'check-be.sh' "$T/fix23-known.out" && ok "guard_env: the failure that names the loader points at check-be.sh" || no "guard_env: the failure does not point at check-be.sh: $(head -1 "$T/fix23-known.out")"
unset GUARD_ROOT
# a tree whose only loader is the loader list: the failure names it, and does not claim the loader list is not the
# loader
mkdir -p "$T/fakeroot-kl/etc"
printf 'kld_list="amdgpu"\n' > "$T/fakeroot-kl/etc/rc.conf"
GUARD_ROOT=$T/fakeroot-kl; export GUARD_ROOT
guard_env "$FIX23" 0 "$T/sys-absent" 1 > "$T/fix23-kl.out"; expect 1 $? "guard_env with a loader list fails the 2026-11-23 capture"
_gkl=$(head -1 "$T/fix23-kl.out")
printf '%s' "$_gkl" | grep -q 'loaded by kld_list amdgpu' && ok "guard_env: the failure names the loader list when it is the loader" || no "guard_env: the loader list is not named: $_gkl"
printf '%s' "$_gkl" | grep -q 'not kld_list alone' && no "guard_env: the failure claims the loader list is not the loader: $_gkl" || ok "guard_env: the failure does not claim the loader list is not the loader"
unset GUARD_ROOT
# the cause comes first: the truncated summary of the failed boot still names the loader and check-be.sh
mkdir -p "$T/sum23"
/usr/local/bin/python3 -I -c 'import json,sys; open(sys.argv[1],"w").write(json.dumps({"row":"env-before","status":"fail","detail":sys.argv[2]})+"\n")' "$T/sum23/results.jsonl" "$(head -1 "$T/fix23-known.out")"
/usr/local/bin/python3 -I "$KIT/summarize.py" "$T/sum23" > "$T/sum23.txt" 2>&1
_sum=$(grep 'env-before' "$T/sum23.txt" | head -1)
printf '%s' "$_sum" | grep -q 'check-be.sh' && ok "summarize: the truncated env-before line still points at check-be.sh" || no "summarize: the truncated env-before line lost the pointer: $_sum"
printf '%s' "$_sum" | grep -q 'drm_ready' && ok "summarize: the truncated env-before line still names the loader" || no "summarize: the truncated env-before line lost the loader: $_sum"
# the same tree with the probe that only probes: the devd rule loads no KMS driver and is not named any more
printf 'cloudbsd_hwprobe_command="probe"\n' >> "$T/fakeroot/etc/rc.conf"
_l23=$(guard_rc_loaders "$T/fakeroot")
printf '%s\n' "$_l23" | grep -q 'devd rule' && no "guard_rc_loaders: the devd rule is named although the probe only probes: $_l23" || ok "guard_rc_loaders: the devd rule is not named when the probe only probes"
printf '%s\n' "$_l23" | grep -q 'rc.d service drm_ready' && ok "guard_rc_loaders: the service that loads amdgpu is still named" || no "guard_rc_loaders: the service is not named any more: $_l23"
# the expansion of a variable reference: a variable that is not set is not one that is set to nothing
printf '' | guard_rc_expand '${x-amdgpu}' | grep -qx 'amdgpu' && ok "guard_rc_expand: \${x-default} takes the default when the variable is not set" || no "guard_rc_expand: \${x-default} gives $(printf '' | guard_rc_expand '${x-amdgpu}')"
printf 'x\t\n' | guard_rc_expand '${x-amdgpu}' | grep -qx '' && ok "guard_rc_expand: \${x-default} keeps the value when the variable is set to nothing" || no "guard_rc_expand: \${x-default} gives $(printf 'x\t\n' | guard_rc_expand '${x-amdgpu}')"
printf '' | guard_rc_expand '${x:=amdgpu}' | grep -qx 'amdgpu' && ok "guard_rc_expand: \${x:=default} takes the default when the variable is not set" || no "guard_rc_expand: \${x:=default} gives $(printf '' | guard_rc_expand '${x:=amdgpu}')"
printf '' | guard_rc_expand '${x+amdgpu}' | grep -qx '' && ok "guard_rc_expand: \${x+word} is empty when the variable is not set" || no "guard_rc_expand: \${x+word} gives $(printf '' | guard_rc_expand '${x+word}')"
# the rc.conf.d file of a service is read for that service, and no other file of rc.conf.d is read at all
mkdir -p "$T/fakeroot/etc/rc.conf.d"
printf 'drm_ready_enable="NO"\n' > "$T/fakeroot/etc/rc.conf.d/drm_ready"
guard_rc_services "$T/fakeroot" | grep -q '^drm_ready|drm_ready_enable|no|' && ok "guard_rc_services: the rc.conf.d file of the service wins" || no "guard_rc_services: the rc.conf.d file of the service is not read: $(guard_rc_services "$T/fakeroot")"
rm "$T/fakeroot/etc/rc.conf.d/drm_ready"
printf 'drm_ready_enable="NO"\n' > "$T/fakeroot/etc/rc.conf.d/other"
guard_rc_services "$T/fakeroot" | grep -q '^drm_ready|drm_ready_enable|yes|' && ok "guard_rc_services: a file of rc.conf.d that is not the file of the service is not read" || no "guard_rc_services: a file of rc.conf.d that is not the file of the service was read: $(guard_rc_services "$T/fakeroot")"
rm "$T/fakeroot/etc/rc.conf.d/other"
# the value of a variable is read the same way by every reader
printf 'drm_ready_modules="amdgpu radeonkms" # x\n' > "$T/rcconf"
_v=$(guard_rcconf_pairs "$T/rcconf" | guard_rcconf_value drm_ready_modules)
_e=$(guard_rcconf_pairs "$T/rcconf" | guard_rc_expand '$drm_ready_modules' '')
[ "$_v" = 'amdgpu radeonkms' ] && ok "guard_rcconf_value: the value of a quoted assignment is read as it is" || no "guard_rcconf_value: the value is '$_v'"
[ "$_e" = "$_v" ] && ok "guard_rcconf_value and guard_rc_expand read the same value" || no "guard_rcconf_value gives '$_v' and guard_rc_expand gives '$_e'"
# the defaults of a script are read with the same rule as the rc.conf: one rule, one reader
printf ': "${drm_ready_modules:="amdgpu radeonkms"}" # x\n' > "$T/scriptdef"
_d=$(guard_rc_service_defaults "$T/scriptdef" | guard_rcconf_value drm_ready_modules)
[ "$_d" = "$_v" ] && ok "guard_rc_service_defaults and guard_rcconf_pairs read the value with the same rule" || no "guard_rcconf_pairs gives '$_v' and guard_rc_service_defaults gives '$_d'"
# the control: another value is another value (the check can fail)
printf ': "${drm_ready_modules:="radeonkms"}"\n' > "$T/scriptdef2"
_d2=$(guard_rc_service_defaults "$T/scriptdef2" | guard_rcconf_value drm_ready_modules)
[ "$_d2" = "$_v" ] \
    && no "guard_rc_service_defaults: the control cannot fail: another value is read like this one" \
    || ok "control: guard_rc_service_defaults: another value is another value (the check can fail)"
_live=$T/kld-live; kldstat -v > "$_live" 2>&1; _ks=$?; sysctl compat.linux > "$T/sys-live" 2>&1; _ss=$?
_l=$(guard_env "$_live" "$_ks" "$T/sys-live" "$_ss"); _s=$?
if kldstat -q -m linux64elf 2> /dev/null || kldstat -q -m linuxkpi 2> /dev/null || kldstat -q -m linux 2> /dev/null; then
	expect 1 "$_s" "guard_env on this host (a Linux or LinuxKPI module is loaded) fails: $_l"
else
	expect 0 "$_s" "guard_env on this host (no Linux module) passes: $_l"
fi

# (b) guard_brand
guard_brand /bin/sh > /dev/null; expect 0 $? "guard_brand: /bin/sh passes"
printf '#!/bin/sh\necho hi\n' > "$T/s.sh"; chmod 0755 "$T/s.sh"
guard_brand "$T/s.sh" > /dev/null; expect 0 $? "guard_brand: a #! script passes"
cp /bin/echo "$T/echo-linux"; chmod u+w "$T/echo-linux"; brandelf -t Linux "$T/echo-linux"
guard_brand "$T/echo-linux" > /dev/null; expect 1 $? "guard_brand: a Linux-branded ELF fails"
echo "plain text" > "$T/text"; guard_brand "$T/text" > /dev/null; expect 1 $? "guard_brand: a text file fails"
guard_brand "$T/missing" > /dev/null; expect 2 $? "guard_brand: a missing file is an error"

# (c) guard_trace, real traces
printf '#!/bin/sh\n"%s" hello > /dev/null 2>&1\n/usr/bin/true\n' "$T/echo-linux" > "$T/bad.sh"; chmod 0755 "$T/bad.sh"
ktrace -i -t cn -f "$T/bad.kt" /bin/sh "$T/bad.sh"; kdump -f "$T/bad.kt" > "$T/bad.kd"
guard_trace "$T/bad.kd" /bin/sh "$T/bad.rep" > /dev/null; expect 1 $? "guard_trace: a script that runs a Linux-branded ELF by absolute path fails"
grep -q "fail $T/echo-linux" "$T/bad.rep" && ok "guard_trace: the report names the Linux-branded file" || no "guard_trace: the report does not name $T/echo-linux"
printf '#!/bin/sh\n/usr/bin/true\nls / > /dev/null\n' > "$T/good.sh"; chmod 0755 "$T/good.sh"
ktrace -i -t cn -f "$T/good.kt" "$T/good.sh"; kdump -f "$T/good.kt" > "$T/good.kd"
guard_trace "$T/good.kd" "$T/good.sh" "$T/good.rep" > /dev/null; expect 0 $? "guard_trace: a clean script (run as a #! file) passes"
grep -q 'pass /bin/sh' "$T/good.rep" && ok "guard_trace: the #! interpreter /bin/sh is checked" || no "guard_trace: /bin/sh is not in the report"
grep -q 'pass /bin/ls' "$T/good.rep" && ok "guard_trace: a command found through PATH (/bin/ls) is checked" || no "guard_trace: /bin/ls is not in the report"
guard_trace "$T/good.kd" /usr/sbin/not-run "$T/x.rep" > /dev/null; expect 2 $? "guard_trace: a trace without the tool is an error"
: > "$T/empty.kd"; guard_trace "$T/empty.kd" /bin/sh "$T/x.rep" > /dev/null; expect 2 $? "guard_trace: an empty trace is an error"
{ cat "$T/good.kd"; echo ' 77777 sh       CALL  kldload(0x123456)'; } > "$T/kl.kd"
guard_trace "$T/kl.kd" "$T/good.sh" "$T/x.rep" > /dev/null; expect 1 $? "guard_trace: a kldload call fails"
{ cat "$T/good.kd"; echo ' 77777 sh       CALL  kldunload(0x3)'; } > "$T/ku.kd"
guard_trace "$T/ku.kd" "$T/good.sh" "$T/x.rep" > /dev/null; expect 1 $? "guard_trace: a kldunload call fails"
# a Linux-branded file that is run, then removed: it cannot be checked afterwards, so the row is an error
cp "$T/echo-linux" "$T/gone"
printf '#!/bin/sh\n"%s" x > /dev/null 2>&1\nrm -f "%s"\n' "$T/gone" "$T/gone" > "$T/rm.sh"; chmod 0755 "$T/rm.sh"
ktrace -i -t cn -f "$T/rm.kt" "$T/rm.sh"; kdump -f "$T/rm.kt" > "$T/rm.kd"
guard_trace "$T/rm.kd" "$T/rm.sh" "$T/x.rep" > /dev/null; _s=$?
[ "$_s" != 0 ] && ok "guard_trace: a file run and then removed is not a pass (exit $_s)" || no "guard_trace: a file run and then removed passes"
# a file run by a relative path after cd: an error, not a skip
mkdir -p "$T/sub"; cp /usr/bin/true "$T/sub/rel"
printf '#!/bin/sh\ncd "%s" && ./rel\n' "$T/sub" > "$T/rel.sh"; chmod 0755 "$T/rel.sh"
ktrace -i -t cn -f "$T/rel.kt" "$T/rel.sh"; kdump -f "$T/rel.kt" > "$T/rel.kd"
guard_trace "$T/rel.kd" "$T/rel.sh" "$T/x.rep" > /dev/null; expect 2 $? "guard_trace: a file run by a relative path is an error"
# a process whose name holds a space: its calls are still seen
cp /bin/sh "$T/x y"; ktrace -i -t cn -f "$T/sp.kt" "$T/x y" -c 'kldload /nonexistent/nvnt-test.ko' > /dev/null 2>&1; kdump -f "$T/sp.kt" > "$T/sp.kd"
grep -q 'x y' "$T/sp.kd" && ok "the trace names the process 'x y'" || no "the trace does not name 'x y'"
guard_trace "$T/sp.kd" "$T/x y" "$T/x.rep" > /dev/null; _s=$?
[ "$_s" != 0 ] && ok "guard_trace: a kldload by a process named with a space is caught (exit $_s)" || no "guard_trace: a process named 'x y' escapes the kldload check"
{ cat "$T/good.kd"; echo ' 77777 sh       CALL  fexecve(0x3,0x4,0x5)'; echo ' 77777 sh       RET   fexecve JUSTRETURN'; } > "$T/fx.kd"
guard_trace "$T/fx.kd" "$T/good.sh" "$T/x.rep" > /dev/null; expect 2 $? "guard_trace: an exec with no path in the trace (fexecve) is an error"
{ cat "$T/good.kd"; echo ' 77777 sh       CALL  fexecve(0x3,0x4,0x5)'; echo ' 77777 sh       NAMI  "/libexec/ld-elf.so.1"'; echo ' 77777 sh       RET   fexecve JUSTRETURN'; } > "$T/fx2.kd"
guard_trace "$T/fx2.kd" "$T/good.sh" "$T/x.rep" > /dev/null; expect 2 $? "guard_trace: an fexecve is an error even when its interpreter has a path"
guard_plain_path /var/a/b > /dev/null; expect 0 $? "guard_plain_path: a plain path passes"
for _bad in relative/x /a/b/ /a//b /a/./b /a/../b /a/b/.. '/a/*/b'; do
	guard_plain_path "$_bad" > /dev/null; expect 1 $? "guard_plain_path: '$_bad' is refused"
done
guard_elf /bin/sh > /dev/null; expect 0 $? "guard_elf: /bin/sh passes"
guard_elf "$T/s.sh" > /dev/null; expect 1 $? "guard_elf: a #! script is not an ELF"
{ cat "$T/good.kd"; echo 'garbage line'; } > "$T/gb.kd"
guard_trace "$T/gb.kd" "$T/good.sh" "$T/x.rep" > /dev/null; expect 2 $? "guard_trace: a line of no known shape is an error"

# (d) summarize.py
SUMM="/usr/local/bin/python3 -I $KIT/summarize.py"
VALID="/usr/local/bin/python3 -I $repo/tests/libnvrm/schema_validate.py $KIT/native-tools-summary.schema.json"
rowf() { /usr/local/bin/python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); print([r[sys.argv[3]] for r in d["rows"] if r["name"]==sys.argv[2]][0])' "$1" "$2" "$3" 2> /dev/null; }
planned=$($SUMM --planned)
# planned_rows FILE: the PLANNED list of summarize.py FILE, read from its source (not by running it), one row per
# line.  The count the check expects comes from here, so adding a row to the list never leaves a stale number behind.
# Time: O(size of FILE).  Space: O(rows).
planned_rows() {
	/usr/local/bin/python3 -I -c '
import ast, sys
tree = ast.parse(open(sys.argv[1], encoding="utf-8").read())
for node in tree.body:
    if isinstance(node, ast.Assign) and [getattr(t, "id", None) for t in node.targets] == ["PLANNED"]:
        print("\n".join(ast.literal_eval(node.value)))
        break
else:
    sys.exit("no PLANNED list in " + sys.argv[1])' "$1"
}
# planned_ok FILE OUTPUT: the --planned OUTPUT names every row of FILE's list once, in its order, ending with done.
# Time: O(rows).  Space: O(rows).
planned_ok() {
	_want=$(planned_rows "$1") && [ -n "$_want" ] &&
	    [ "$(echo $2 | tr ' ' '\n')" = "$_want" ] &&
	    [ -z "$(echo "$_want" | sort | uniq -d)" ] &&
	    [ "$(echo "$_want" | tail -n 1)" = done ]
}
n_planned=$(planned_rows "$KIT/summarize.py" | wc -l | tr -d ' ')
# PLANNED holds 44 rows since 5b33dc7 added device-cuda-rows (the old fixed 43 had failed ever since).  A deleted row
# fails the floor; a new one only raises the count.
MIN_PLANNED=44
floor_ok() { [ "$1" -ge "$MIN_PLANNED" ]; }
floor_ok "$n_planned" && ok "the PLANNED list keeps at least the $MIN_PLANNED rows of the plan" || no "the PLANNED list has $n_planned rows, fewer than the $MIN_PLANNED of the plan"
planned_ok "$KIT/summarize.py" "$planned" && ok "summarize --planned lists the $n_planned planned rows of its PLANNED list, each once" ||
	no "summarize --planned lists $(echo $planned | wc -w | tr -d ' ') rows, not the $n_planned of its PLANNED list"
# The check is not a tautology: --planned output that drops a row, or a list that names one twice, fails it.
short=$(echo $planned | tr ' ' '\n' | sed '$d' | tr '\n' ' ')
[ "$short" != "$planned " ] && ok "the shortened --planned output differs from the full one" || no "the shortened --planned output is the full one"
planned_ok "$KIT/summarize.py" "$short" && no "planned_ok passes an output without the done row" || ok "planned_ok refuses an output that drops a row"
sed 's/"deadman", /"deadman", "deadman", /' "$KIT/summarize.py" > "$T/summarize-dup.py"
# The floor refuses a list one row short of it, whatever the list grows to.
floor_ok "$((MIN_PLANNED - 1))" && no "the floor passes a list one row short of it" || ok "the floor refuses a list one row short of it"
cmp -s "$KIT/summarize.py" "$T/summarize-dup.py" && no "the sed did not put a row into the list twice" || ok "the sed put a row into the list twice"
# The output equals the doubled list, so only the uniqueness clause of planned_ok can refuse it.
dup=$(planned_rows "$T/summarize-dup.py" | tr '\n' ' ')
planned_ok "$T/summarize-dup.py" "$dup" && no "planned_ok passes a PLANNED list with a row twice" || ok "planned_ok refuses a PLANNED list that names a row twice"
# the count follows the list: every planned row is named once and is documented in ROWS.md (no fixed number to keep up)
_pn=$(echo $planned | wc -w | tr -d ' '); _pu=$(printf '%s\n' $planned | sort -u | grep -c .)
# (a row of a family is documented by its family: hash-nvidia.ko by hash-*, load-nvidia by load-*)
_pdoc=; for _r in $planned; do grep -qF -- "$_r" "$KIT/ROWS.md" || grep -qF -- "${_r%%-*}-*" "$KIT/ROWS.md" || _pdoc="$_pdoc $_r"; done
[ "$_pn" -gt 0 ] && [ "$_pn" = "$_pu" ] && [ -z "$_pdoc" ] && ok "summarize --planned lists $_pn planned rows, each once and each in ROWS.md" || no "summarize --planned: $_pn rows, $_pu distinct, not in ROWS.md:${_pdoc:- none}"
# the MT7925 rows are optional: a run plans them only when its planned-optional.txt (written by the rc one-shot
# from the rc.conf.d switches make-be.sh -B and -w set) names them.  Without it the plan and the verdict are those of
# the default plan, including the stream/event/VMM probe.
FX=$repo/tests/data/native-tools-summary-default
for _k in pass incomplete; do
	rm -rf "$T/fx-$_k"; mkdir -p "$T/fx-$_k"; cp "$FX/$_k/results.jsonl" "$T/fx-$_k/"
	$SUMM "$T/fx-$_k" > /dev/null 2>&1
	/usr/local/bin/python3 -I -c 'import json,sys; a=json.load(open(sys.argv[1])); b=json.load(open(sys.argv[2])); k=("planned","verdict","native_verdict","failed_rows","skipped_rows","native_rows","linuxkpi_rows","counts","rows"); sys.exit(0 if all(a.get(x)==b.get(x) for x in k) else 1)' "$T/fx-$_k/summary.json" "$FX/$_k/summary.json" 2> /dev/null \
	    && ok "summarize: a run without -B and -w ($_k) has the expected default plan and verdict" || no "summarize: the $_k run without -B and -w differs from the default fixture: $(grep -E '"(verdict|native_verdict)"' "$T/fx-$_k/summary.json" 2> /dev/null | tr -d '\n')"
	# the committed fixture is a valid schema/1 document, and so is the summary generated from the same results
	for _f in "committed:$FX/$_k/summary.json" "generated:$T/fx-$_k/summary.json"; do
		/usr/local/bin/python3 -I -c 'import json,sys; print(json.dumps(json.load(open(sys.argv[1]))))' "${_f#*:}" > "$T/fx-$_k.l"
		$VALID "$T/fx-$_k.l" > "$T/fx-$_k.v" 2>&1 && ok "schema: the ${_f%%:*} summary of the default $_k fixture validates" || no "schema: the ${_f%%:*} summary of the default $_k fixture does not validate: $(head -c 200 "$T/fx-$_k.v")"
	done
	# schema/1 gained linuxkpi_rows without a new version: a summary written before it existed still validates
	/usr/local/bin/python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); d.pop("linuxkpi_rows"); print(json.dumps(d))' "$T/fx-$_k/summary.json" > "$T/fx-$_k.o"
	$VALID "$T/fx-$_k.o" > "$T/fx-$_k.v" 2>&1 && ok "schema: a summary of the $_k fixture without linuxkpi_rows (written before the field existed) validates" || no "schema: a summary of the $_k fixture without linuxkpi_rows does not validate: $(head -c 200 "$T/fx-$_k.v")"
done
[ "$planned" = "$(/usr/local/bin/python3 -I -c 'import json,sys; print(" ".join(json.load(open(sys.argv[1]))["planned"]))' "$FX/pass/summary.json")" ] && ok "summarize --planned is the plan of the default fixture (no optional row)" || no "summarize --planned is not the plan of the default fixture: $planned"
rm -rf "$T/fx-opt"; mkdir -p "$T/fx-opt"; cp "$FX/pass/results.jsonl" "$T/fx-opt/"; printf 'bt-mt7925\nwifi-mt7925\n' > "$T/fx-opt/planned-optional.txt"
$SUMM "$T/fx-opt" > /dev/null 2>&1
_otail=$(/usr/local/bin/python3 -I -c 'import json,sys; print(" ".join(json.load(open(sys.argv[1]))["planned"][-4:]))' "$T/fx-opt/summary.json" 2> /dev/null)
[ "$_otail" = "env-after-delta bt-mt7925 wifi-mt7925 done" ] && ok "summarize: a run with both switches plans bt-mt7925 and wifi-mt7925 after env-after-delta, wifi-mt7925 last before done" || no "summarize: the plan with both switches ends '$_otail'"
[ "$(rowf "$T/fx-opt/summary.json" wifi-mt7925 status)" = error ] && ok "summarize: a planned optional row the run never wrote (no failure before it) is an error" || no "summarize: the unwritten planned wifi-mt7925 is '$(rowf "$T/fx-opt/summary.json" wifi-mt7925 status)'"
printf 'bt-mt7925\nfoo-row\n' > "$T/fx-opt/planned-optional.txt"; $SUMM "$T/fx-opt" > /dev/null 2>&1
[ "$(rowf "$T/fx-opt/summary.json" planned-optional status)" = error ] && ok "summarize: an unknown name in planned-optional.txt is an error, not ignored" || no "summarize: an unknown optional row name was not an error"
for _r in bt-mt7925 wifi-mt7925; do grep -qF -- "$_r" "$KIT/ROWS.md" || no "ROWS.md does not document the optional row $_r"; done
mkrun() {	# mkrun <dir> <status of the static rows>
	mkdir -p "$1"; : > "$1/results.jsonl"
	for _r in $planned; do
		case $_r in
		done) _s=info ;;
		uvm-* | prime-import | render-uapi) _s=$2 ;;
		*) _s=pass ;;
		esac
		printf '{"row":"%s","status":"%s","detail":"d"}\n' "$_r" "$_s" >> "$1/results.jsonl"
	done
}
oneline() { /usr/local/bin/python3 -I -c 'import json,sys; print(json.dumps(json.load(open(sys.argv[1]))))' "$1"; }
mkrun "$T/r1" needs-linux; $SUMM "$T/r1" > "$T/r1.out"; expect 3 $? "summarize: a run with needs-linux rows is incomplete"
[ "$(tail -1 "$T/r1.out")" = INCOMPLETE ] && ok "summarize: the last line is INCOMPLETE" || no "summarize: last line $(tail -1 "$T/r1.out")"
oneline "$T/r1/summary.json" > "$T/r1.l"; $VALID "$T/r1.l" > /dev/null; expect 0 $? "summarize: summary.json validates against the schema"
/usr/local/bin/python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); n=[r["name"] for r in d["rows"]]; sys.exit(0 if all(n.count(p) == 1 for p in d["planned"]) and d["planned"] == sys.argv[2].split() else 1)' "$T/r1/summary.json" "$planned" && ok "summarize: every planned row appears exactly once" || no "summarize: the planned rows are not each present once"
grep -q '"native_verdict": "pass"' "$T/r1/summary.json" && ok "summarize: native_verdict is pass" || no "summarize: native_verdict is not pass"
sed 's/"status": "needs-linux"/"status": "skipped"/' "$T/r1.l" > "$T/r1.bad"; $VALID "$T/r1.bad" > /dev/null 2>&1; expect 1 $? "schema: a wrong status is refused"
mkrun "$T/r8" info; $SUMM "$T/r8" > /dev/null; expect 1 $? "summarize: a planned check that records info is not a pass"
mkrun "$T/r9" pass; grep -v '"row":"env-after"' "$T/r9/results.jsonl" | sed 's/"row":"nvrm-info","status":"pass"/"row":"nvrm-info","status":"info"/' > "$T/r9/x"; mv "$T/r9/x" "$T/r9/results.jsonl"
$SUMM "$T/r9" > /dev/null; [ "$(rowf "$T/r9/summary.json" env-after status)" = not-run ] && ok "summarize: a row missing after a planned info row (now an error) is not-run" || no "summarize: env-after is $(rowf "$T/r9/summary.json" env-after status)"
mkrun "$T/r10" pass; chmod 0555 "$T/r10"; $SUMM "$T/r10" > /dev/null 2>&1; expect 4 $? "summarize: a run it cannot write summary.json into exits 4, not a verdict"; chmod 0755 "$T/r10"
mkrun "$T/r2" pass; $SUMM "$T/r2" > /dev/null; expect 0 $? "summarize: a fully passing run is pass"
mkrun "$T/r3" not-available; printf '{"row":"nvrm-info","status":"fail","detail":"x"}\n' >> "$T/r3/results.jsonl"; $SUMM "$T/r3" > /dev/null; expect 1 $? "summarize: a failed row is fail"
mkrun "$T/r4" pass; grep -v '"row":"done"' "$T/r4/results.jsonl" > "$T/r4/x"; mv "$T/r4/x" "$T/r4/results.jsonl"; $SUMM "$T/r4" > /dev/null; expect 1 $? "summarize: a missing done row is fail"
mkrun "$T/r5" pass; printf '{"row":"nvrm-info","status":"running","detail":"x"}\n' >> "$T/r5/results.jsonl"; $SUMM "$T/r5" > /dev/null; expect 1 $? "summarize: a row left running fails the run"
rowf "$T/r5/summary.json" nvrm-info detail | grep -q 'stopped in this step' && ok "summarize: the running row says the run stopped there" || no "summarize: the running row is not explained"
mkdir -p "$T/r7"; printf '{"row":"deadman","status":"pass","detail":"d"}\n{"row":"preloaded","status":"fail","detail":"nvidia is loaded"}\n{"row":"done","status":"info","detail":"d"}\n' > "$T/r7/results.jsonl"
$SUMM "$T/r7" > /dev/null; [ "$(rowf "$T/r7/summary.json" load-nvidia status)" = not-run ] && ok "summarize: after a failed row that is not planned (preloaded), a missing row is not-run" || no "summarize: load-nvidia is $(rowf "$T/r7/summary.json" load-nvidia status) after preloaded failed"
mkrun "$T/r6" pass; grep -v '"row":"gpu-verify"' "$T/r6/results.jsonl" > "$T/r6/x"; mv "$T/r6/x" "$T/r6/results.jsonl"; $SUMM "$T/r6" > /dev/null; expect 1 $? "summarize: a planned row missing with no earlier failure fails"
[ "$(rowf "$T/r6/summary.json" gpu-verify status)" = error ] && ok "summarize: the missing row is an error" || no "summarize: the missing row is not an error"
# wifi-mt7925 runs on LinuxKPI after env-after: its failure fails the run, never the native verdict
mkrun "$T/r11" pass; printf '{"row":"wifi-mt7925","status":"fail","detail":"scan timed out"}\n' >> "$T/r11/results.jsonl"; $SUMM "$T/r11" > "$T/r11.out"; expect 1 $? "summarize: a failed wifi-mt7925 row fails the run"
/usr/local/bin/python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); sys.exit(0 if d["native_verdict"] == "pass" and d["linuxkpi_rows"] == ["wifi-mt7925"] and "wifi-mt7925" not in d["native_rows"] and "wifi-mt7925" in d["failed_rows"] else 1)' "$T/r11/summary.json" 2> /dev/null \
    && ok "summarize: wifi-mt7925 is a LinuxKPI row, not a native row: native_verdict stays pass" || no "summarize: the LinuxKPI row counts against the native rows: $(grep -E '"(native_verdict|linuxkpi_rows)"' "$T/r11/summary.json" 2> /dev/null | tr -d '\n')"
grep -q '^native rows: [0-9]* ran, 0 failed (none)$' "$T/r11.out" && grep -q '^LinuxKPI rows .*wifi-mt7925 (fail)' "$T/r11.out" \
    && ok "summarize: the text says no native row failed and names wifi-mt7925 only as a failed LinuxKPI row" || no "summarize: the text counts a LinuxKPI failure as native: $(grep -E '^(native rows|LinuxKPI)' "$T/r11.out" | tr '\n' ';')"
oneline "$T/r11/summary.json" > "$T/r11.l";$VALID "$T/r11.l" > /dev/null 2>&1; expect 0 $? "summarize: summary.json with linuxkpi_rows validates against the schema"
mkrun "$T/r12" pass; printf '{"row":"bt-mt7925","status":"fail","detail":"inquiry timed out"}\n' >> "$T/r12/results.jsonl"; $SUMM "$T/r12" > /dev/null
mkrun "$T/r13" pass; printf '{"row":"env-after","status":"fail","detail":"x"}\n' >> "$T/r13/results.jsonl"; printf 'bt-mt7925\nwifi-mt7925\n' > "$T/r13/planned-optional.txt"; $SUMM "$T/r13" > "$T/r13.out"
# a LinuxKPI row that was not reached is not described as one that was not run natively
grep '^not run natively:' "$T/r13.out" | grep -q 'wifi-mt7925' && no "summarize: the text says wifi-mt7925 was not run natively: $(grep '^not run natively:' "$T/r13.out")" || ok "summarize: an unreached LinuxKPI row is not listed under not run natively"
grep -q '^LinuxKPI rows not run: .*wifi-mt7925 (not-run)' "$T/r13.out" && ok "summarize: an unreached wifi-mt7925 is listed under the LinuxKPI rows not run" || no "summarize: no LinuxKPI line for the unreached wifi-mt7925: $(grep -E '^(LinuxKPI|not run)' "$T/r13.out" | tr '\n' ';')"
grep -q '"native_verdict": "fail"' "$T/r12/summary.json" && ok "summarize: bt-mt7925 is native: its failure fails the native verdict" || no "summarize: a failed bt-mt7925 left the native verdict pass"

# (d2) the memory row of the rc one-shot: the row function itself, driven with a fixture
sed -n '/^row()/,/^}/p; /^s2_memory_row()/,/^}/p' "$KIT/nvidia_native_tools_testboot" > "$T/s2.sh"
if [ -s "$T/s2.sh" ]; then
	s2case() {	# s2case <line of results.txt> [content of mem_probe.txt]
		rm -rf "$T/s2"; mkdir -p "$T/s2/nvrm-info"
		printf '%s\n' "$1" > "$T/s2/nvrm-info/results.txt"
		if [ -n "${2:-}" ]; then printf '%s\n' "$2" > "$T/s2/nvrm-info/mem_probe.txt"; fi
		OUT=$T/s2
		( . "$T/s2.sh"; s2_memory_row ) > "$T/s2.out" 2>&1
	}
	s2summary() {	# the row the one-shot wrote, read through summarize.py like any other run
		rm -rf "$T/s2run"; mkdir -p "$T/s2run"
		mkrun "$T/s2run" pass
		grep -v '"row":"nvrm-s2-memory"' "$T/s2run/results.jsonl" > "$T/s2run/x"
		cat "$T/s2/results.jsonl" >> "$T/s2run/x"
		mv "$T/s2run/x" "$T/s2run/results.jsonl"
		$SUMM "$T/s2run" > "$T/s2run.out" 2>&1
	}
	s2case 'PASS mem_probe: every memory step passed on every GPU' 'PASS gpu 0 (0000:01:00.0) client_open: ok
PASS gpu 0 (0000:01:00.0) nothing_left: ok'
	s2summary
	_s2s=$(rowf "$T/s2run/summary.json" nvrm-s2-memory status)
	[ "$_s2s" = pass ] && ok "the memory row: a probe that passed every step is a pass" || no "the memory row: the pass fixture gave $_s2s"
	_s2d=$(rowf "$T/s2run/summary.json" nvrm-s2-memory detail)
	printf '%s' "$_s2d" | grep -q '^1 GPU(s):' && ok "the S2 memory row: the detail counts the GPUs the probe measured" || no "the S2 memory row: the detail does not count the GPUs: $_s2d"
	s2case 'PASS mem_probe: every memory step passed on every GPU' 'PASS gpu 0 (0000:01:00.0) client_open: ok
PASS gpu 1 (0000:02:00.0) client_open: ok
PASS gpu 0 (0000:01:00.0) nothing_left: ok
PASS gpu 1 (0000:02:00.0) nothing_left: ok'
	s2summary
	_s2d=$(rowf "$T/s2run/summary.json" nvrm-s2-memory detail)
	printf '%s' "$_s2d" | grep -q '^2 GPU(s):' && ok "the S2 memory row counts distinct GPUs" || no "the S2 memory row counted steps: $_s2d"
	s2case 'FAIL mem_probe exited 3 (nvrm-info/mem_probe.txt)'
	s2summary
	_s2s=$(rowf "$T/s2run/summary.json" nvrm-s2-memory status)
	[ "$_s2s" = fail ] && ok "the memory row: a probe that failed is a fail" || no "the memory row: the fail fixture gave $_s2s"
	_s2d=$(rowf "$T/s2run/summary.json" nvrm-s2-memory detail)
	printf '%s' "$_s2d" | grep -q 'FAIL mem_probe exited 3' && ok "the memory row: the detail holds the FAIL line" || no "the memory row: the detail does not hold the FAIL line: $_s2d"
else
	no "the memory row: the row function of the rc script could not be read"
fi

# (d3) the channel row of the rc one-shot: the row function itself, driven with a fixture
sed -n '/^row()/,/^}/p; /^s3_channel_row()/,/^}/p' "$KIT/nvidia_native_tools_testboot" > "$T/s3.sh"
if [ -s "$T/s3.sh" ]; then
	s3case() {	# s3case <line of results.txt> [content of chan_probe.txt]
		rm -rf "$T/s3"; mkdir -p "$T/s3/nvrm-info"
		printf '%s\n' "$1" > "$T/s3/nvrm-info/results.txt"
		if [ -n "${2:-}" ]; then printf '%s\n' "$2" > "$T/s3/nvrm-info/chan_probe.txt"; fi
		OUT=$T/s3
		( . "$T/s3.sh"; s3_channel_row ) > "$T/s3.out" 2>&1
	}
	s3summary() {	# the row the one-shot wrote, read through summarize.py like any other run
		rm -rf "$T/s3run"; mkdir -p "$T/s3run"
		mkrun "$T/s3run" pass
		grep -v '"row":"nvrm-s3-channel"' "$T/s3run/results.jsonl" > "$T/s3run/x"
		cat "$T/s3/results.jsonl" >> "$T/s3run/x"
		mv "$T/s3run/x" "$T/s3run/results.jsonl"
		$SUMM "$T/s3run" > "$T/s3run.out" 2>&1
	}
	# every step passed: the row is a pass and the detail holds the latency and the stress
	s3case 'PASS chan_probe: every channel step passed on every GPU' 'INFO gpu 0 (0000:01:00.0) latency_ns: p50 6000 ns, p99 6400 ns, max 9000 ns
PASS gpu 0 (0000:01:00.0) stress: done 100000/100000 in 3 s, every wait returned 0
PASS gpu 0 (0000:01:00.0) isolation: the second channel died (state dead, error 31, gp_get 0, gp_put 2, submitted 1, completed 0)'
	s3summary
	_s3s=$(rowf "$T/s3run/summary.json" nvrm-s3-channel status)
	[ "$_s3s" = pass ] && ok "the channel row: a probe that passed every step is a pass" || no "the channel row: the pass fixture gave $_s3s"
	_s3d=$(rowf "$T/s3run/summary.json" nvrm-s3-channel detail)
	printf '%s' "$_s3d" | grep -q 'p50 6000 ns' && ok "the channel row: the detail holds the latency line" || no "the channel row: the detail does not hold the latency line: $_s3d"
	printf '%s' "$_s3d" | grep -q 'done 100000/100000' && ok "the channel row: the detail holds the stress line" || no "the channel row: the detail does not hold the stress line: $_s3d"
	# a FAIL line of the probe: the row is a fail and the detail holds it
	s3case 'FAIL chan_probe exited 1 (nvrm-info/chan_probe.txt)' 'FAIL gpu 0 (0000:01:00.0) release: wait: the channel is dead (state dead, error 31)'
	s3summary
	_s3s=$(rowf "$T/s3run/summary.json" nvrm-s3-channel status)
	[ "$_s3s" = fail ] && ok "the channel row: a probe that failed is a fail" || no "the channel row: the fail fixture gave $_s3s"
	_s3d=$(rowf "$T/s3run/summary.json" nvrm-s3-channel detail)
	printf '%s' "$_s3d" | grep -q 'FAIL gpu 0' && ok "the channel row: the detail holds the FAIL line" || no "the channel row: the detail does not hold the FAIL line: $_s3d"
	# a channel that timed out: the row is a fail and the status is in the detail
	s3case 'FAIL chan_probe exited 1 (nvrm-info/chan_probe.txt)' 'FAIL gpu 0 (0000:01:00.0) isolation: the second channel is alive (state alive, error 0, gp_get 0, gp_put 2, submitted 1, completed 0)'
	s3summary
	_s3s=$(rowf "$T/s3run/summary.json" nvrm-s3-channel status)
	_s3d=$(rowf "$T/s3run/summary.json" nvrm-s3-channel detail)
	if [ "$_s3s" = fail ] && printf '%s' "$_s3d" | grep -q 'state alive'; then ok "the channel row: a channel that did not die is a fail and the detail holds its status"
	else no "the channel row: the timeout fixture gave $_s3s: $_s3d"; fi
else
	no "the channel row: the row function of the rc script could not be read"
fi

# (d4) the launch row of the rc one-shot: the row function itself, driven with a fixture
sed -n '/^row()/,/^}/p; /^s4_launch_row()/,/^}/p' "$KIT/nvidia_native_tools_testboot" > "$T/s4.sh"
if [ -s "$T/s4.sh" ]; then
	s4case() {	# s4case <line of results.txt> [content of launch_probe.txt]
		rm -rf "$T/s4"; mkdir -p "$T/s4/nvrm-info"
		if [ -n "${1:-}" ]; then printf '%s\n' "$1" > "$T/s4/nvrm-info/results.txt"; fi
		if [ -n "${2:-}" ]; then printf '%s\n' "$2" > "$T/s4/nvrm-info/launch_probe.txt"; fi
		OUT=$T/s4
		( . "$T/s4.sh"; s4_launch_row ) > "$T/s4.out" 2>&1
	}
	s4summary() {	# the row the one-shot wrote, read through summarize.py like any other run
		rm -rf "$T/s4run"; mkdir -p "$T/s4run"
		mkrun "$T/s4run" pass
		grep -v '"row":"nvrm-s4-launch"' "$T/s4run/results.jsonl" > "$T/s4run/x"
		cat "$T/s4/results.jsonl" >> "$T/s4run/x"
		mv "$T/s4run/x" "$T/s4run/results.jsonl"
		$SUMM "$T/s4run" > "$T/s4run.out" 2>&1
	}
	# every step passed: the row is a pass and the detail holds both launches and the latency
	s4case 'PASS launch_probe: every launch step passed on every GPU' 'PASS gpu 0 (0000:01:00.0 10de:2d04) launch_sys: the program in system memory: the GPU wrote 0xc0def00d to 0x1e040 after the wait returned
PASS gpu 0 (0000:01:00.0 10de:2d04) launch_vid: the program in video memory: the GPU wrote 0xc0def00d to 0x1e040 after the wait returned
INFO gpu 0 (0000:01:00.0 10de:2d04) latency_ns: p50 9000 ns, p99 9400 ns, max 12000 ns (launch, wait and read back)'
	s4summary
	_s4s=$(rowf "$T/s4run/summary.json" nvrm-s4-launch status)
	[ "$_s4s" = pass ] && ok "the launch row: a probe that passed every step is a pass" || no "the launch row: the pass fixture gave $_s4s"
	_s4d=$(rowf "$T/s4run/summary.json" nvrm-s4-launch detail)
	printf '%s' "$_s4d" | grep -q 'launch_sys: the program in system memory' && ok "the launch row: the detail holds the launch_sys line" || no "the launch row: the detail does not hold the launch_sys line: $_s4d"
	printf '%s' "$_s4d" | grep -q 'launch_vid: the program in video memory' && ok "the launch row: the detail holds the launch_vid line" || no "the launch row: the detail does not hold the launch_vid line: $_s4d"
	printf '%s' "$_s4d" | grep -q 'p50 9000 ns' && ok "the launch row: the detail holds the latency line" || no "the launch row: the detail does not hold the latency line: $_s4d"
	# a FAIL line of the probe: the row is a fail and the detail holds it with its reason
	s4case 'FAIL launch_probe exited 1 (nvrm-info/launch_probe.txt)' 'FAIL gpu 0 (0000:01:00.0 10de:2d04) launch_sys: the wait for point 1 returned, but the word at 0x1e040 holds 0xdeadbeef, not 0xc0def00d (it was reset to 0xdeadbeef): the kernel ran and wrote nothing, or did not run; state alive, error 0'
	s4summary
	_s4s=$(rowf "$T/s4run/summary.json" nvrm-s4-launch status)
	[ "$_s4s" = fail ] && ok "the launch row: a probe that failed is a fail" || no "the launch row: the fail fixture gave $_s4s"
	_s4d=$(rowf "$T/s4run/summary.json" nvrm-s4-launch detail)
	printf '%s' "$_s4d" | grep -q 'FAIL gpu 0' && printf '%s' "$_s4d" | grep -q 'holds 0xdeadbeef, not 0xc0def00d' && ok "the launch row: the detail holds the FAIL line and its reason" || no "the launch row: the detail does not hold the FAIL line: $_s4d"
	# a probe that did not write its file: the FAIL lines of results.txt are the detail
	s4case 'FAIL launch_probe: timed out after 120 s'
	s4summary
	_s4s=$(rowf "$T/s4run/summary.json" nvrm-s4-launch status)
	_s4d=$(rowf "$T/s4run/summary.json" nvrm-s4-launch detail)
	if [ "$_s4s" = fail ] && printf '%s' "$_s4d" | grep -q 'timed out after 120 s'; then ok "the launch row: a probe that timed out is a fail and the detail says so"
	else no "the launch row: the timeout fixture gave $_s4s: $_s4d"; fi
	# neither a FAIL line nor a probe file: the row names what is missing
	s4case 'PASS something else'
	s4summary
	_s4d=$(rowf "$T/s4run/summary.json" nvrm-s4-launch detail)
	if [ "$(rowf "$T/s4run/summary.json" nvrm-s4-launch status)" = fail ] && printf '%s' "$_s4d" | grep -q 'launch_probe.txt missing'; then ok "the launch row: no probe file and no FAIL line is a fail that says the file is missing"
	else no "the launch row: the missing-file fixture gave: $_s4d"; fi
	# the same with a probe file that holds no FAIL line
	s4case 'PASS something else' 'INFO backend rm, 1 GPU(s)'
	s4summary
	_s4d=$(rowf "$T/s4run/summary.json" nvrm-s4-launch detail)
	if [ "$(rowf "$T/s4run/summary.json" nvrm-s4-launch status)" = fail ] && printf '%s' "$_s4d" | grep -q 'launch_probe did not pass'; then ok "the launch row: a probe file with no FAIL line and no PASS summary is a fail"
	else no "the launch row: the no-FAIL fixture gave: $_s4d"; fi
	# no results.txt at all
	s4case ''
	rm -f "$T/s4/nvrm-info/results.txt"
	( OUT=$T/s4; . "$T/s4.sh"; s4_launch_row ) > "$T/s4.out" 2>&1
	grep -q '"row":"nvrm-s4-launch","status":"fail","detail":"launch_probe.txt missing: boot_nvrm_info.sh wrote no results.txt"' "$T/s4/results.jsonl" && ok "the launch row: no results.txt is a fail that says boot_nvrm_info.sh wrote none" || no "the launch row: no results.txt gave: $(cat "$T/s4/results.jsonl" 2> /dev/null)"
else
	no "the launch row: the row function of the rc script could not be read"
fi

# (d5) the cuda-native-launch row of the rc one-shot: cuda_launch_missing, cuda_launch_eval and cuda_launch_row driven
# with fixtures (a stand-in probe and compiler: FreeBSD ELF copies of sh, so the hash and the trace guard see real files)
sed -n '/^row()/,/^}/p; /^running()/,/^}/p; /^hash_ok()/,/^}/p; /^cuda_launch_missing()/,/^}/p; /^cuda_launch_eval()/,/^}/p; /^cuda_launch_row()/,/^}/p; /^uvm_num_why()/,/^}/p; /^probe_timeout_init()/,/^}/p; /^pt_refused()/,/^}/p' "$KIT/nvidia_native_tools_testboot" > "$T/cl.sh"
if [ -s "$T/cl.sh" ] && grep -q '^cuda_launch_eval()' "$T/cl.sh" && grep -q '^cuda_launch_row()' "$T/cl.sh"; then
	PROBE_OK='PASS driver cuInit: cuInit returned CUDA_SUCCESS
PASS saxpy compile: /mods/nvptx-compile --sm 120 made 391 bytes of NVPTXIMG 1 (4.5 ms)
PASS saxpy launch: cuLaunchKernel accepted 4096 blocks of 256 threads (0.2 ms)
PASS saxpy verify: all 1048576 elements equal fmaf(1.5, in[i], -0.25)
PASS revblock launch: cuLaunchKernel accepted 4096 blocks of 256 threads (0.2 ms)
PASS revblock verify: all 1048576 elements are their block reversed through shared memory
PASS privarr launch: cuLaunchKernel accepted 4096 blocks of 256 threads (0.2 ms)
PASS privarr verify: all 1048576 threads read back the 1024-byte private array they wrote
SUMMARY: 8 passed, 0 failed, 0 not run (device NVIDIA GeForce RTX 5060 Ti)'
	clcase() {	# clcase <name> <probe exit> <trace status> <delta status> <probe output> [execs]
		rm -rf "$T/cl-$1"; mkdir -p "$T/cl-$1"
		printf '%s\n' "$5" > "$T/cl-$1/cuda-native-launch.out"
		printf '%s\n' "${6:-pass /mods/cuda_launch_probe is a FreeBSD-branded ELF
pass /mods/nvptx-compile is a FreeBSD-branded ELF}" > "$T/cl-$1/cuda-native-launch.execs"
		( OUT=$T/cl-$1; nvidia_native_tools_testboot_probe_timeout=120; . "$T/cl.sh"; probe_timeout_init
		  cuda_launch_eval "$2" "x trace line" "$3" "x delta line" "$4" ) > "$T/cl-$1.out" 2>&1
	}
	clrow() { rowf "$T/clrun-$1/summary.json" cuda-native-launch "$2"; }
	clsummary() {	# clsummary <name>: read the row through summarize.py like any other run
		rm -rf "$T/clrun-$1"; mkdir -p "$T/clrun-$1"
		mkrun "$T/clrun-$1" pass
		grep -v '"row":"cuda-native-launch"' "$T/clrun-$1/results.jsonl" > "$T/clrun-$1/x"
		cat "$T/cl-$1/results.jsonl" >> "$T/clrun-$1/x"
		mv "$T/clrun-$1/x" "$T/clrun-$1/results.jsonl"
		$SUMM "$T/clrun-$1" > "$T/clrun-$1.out" 2>&1
	}
	clwant() {	# clwant <name> <status> <detail pattern> <what>
		clsummary "$1"
		if [ "$(clrow "$1" status)" = "$2" ] && clrow "$1" detail | grep -q -- "$3"; then ok "the cuda-native-launch row: $4"
		else no "the cuda-native-launch row: $4 (status $(clrow "$1" status): $(clrow "$1" detail))"; fi
	}
	clcase pass 0 0 0 "$PROBE_OK"
	clwant pass pass 'saxpy verify: all 1048576 elements' "a probe that passed every step, with the compiler run and a clean trace, is a pass"
	# every error path of the row is driven to its own fail
	clcase rc1 1 0 0 "$PROBE_OK"
	clwant rc1 fail 'the probe exited 1' "a probe that exits 1 is a fail even when every line says PASS"
	clcase timeout 124 0 0 "$PROBE_OK"
	clwant timeout fail 'stopped after 120 s' "a probe that timed out is a fail that says so"
	clcase failline 1 0 0 'PASS saxpy launch: cuLaunchKernel accepted 4096 blocks of 256 threads
FAIL saxpy verify: 17 of 1048576 elements wrong, the first at 99: got 0, want 148.25
PASS revblock verify: all 1048576 elements are their block reversed through shared memory'
	clwant failline fail 'FAIL saxpy verify: 17 of 1048576 elements wrong' "a wrong element is a fail and the detail holds the FAIL line with its reason"
	clcase notrun 0 0 0 'PASS saxpy launch: x
NOTRUN saxpy verify: this backend runs no kernel (--launch-only): the launch was accepted, the data was not checked
NOTRUN revblock verify: this backend runs no kernel (--launch-only): the launch was accepted, the data was not checked'
	clwant notrun fail 'step(s) not run' "a launch whose data was not checked (NOTRUN) is a fail, never a pass"
	clcase noverify 0 0 0 'PASS saxpy launch: cuLaunchKernel accepted 4096 blocks of 256 threads
PASS saxpy verify: all 1048576 elements equal fmaf(1.5, in[i], -0.25)'
	clwant noverify fail 'no PASS line for the check of the data of revblock' "a probe that never checked the second kernel is a fail"
	clcase nopriv 0 0 0 'PASS saxpy verify: all 1048576 elements equal fmaf(1.5, in[i], -0.25)
PASS revblock verify: all 1048576 elements are their block reversed through shared memory'
	clwant nopriv fail 'no PASS line for the check of the data of privarr' "a probe that never checked the local memory kernel is a fail"
	clcase nopass 0 0 0 ''
	clwant nopass fail 'no PASS line at all' "an empty probe output is a fail"
	clcase trace 0 1 0 "$PROBE_OK"
	clwant trace fail 'exec check: ' "a trace that finds a file that is not FreeBSD-branded is a fail"
	clcase delta 0 0 1 "$PROBE_OK"
	clwant delta fail 'module check: ' "a module that appeared during the run is a fail"
	clcase nocomp 0 0 0 "$PROBE_OK" 'pass /mods/cuda_launch_probe is a FreeBSD-branded ELF'
	clwant nocomp fail 'no exec of nvptx-compile' "a trace that shows no exec of the compiler is a fail"
	# cuda_launch_row: the files the stage must carry
	MODS_CL=$T/cl-mods
	# a timeout(1) that records its arguments and then runs the real one: what reaches it is what the row asked for
	mkdir -p "$T/cl-stubs"
	printf '#!/bin/sh\necho "$*" >> "$TIMEOUT_LOG"\nexec /usr/bin/timeout "$@"\n' > "$T/cl-stubs/timeout"; chmod 0755 "$T/cl-stubs/timeout"
	clrowrun() {	# clrowrun <name> <files to stage>: run the whole row against a stage of stand-ins
		rm -rf "$T/cl-$1" "$MODS_CL"; mkdir -p "$T/cl-$1" "$MODS_CL"
		: > "$T/cl-$1/SHA256.txt"
		for _f in $2; do
			cp /bin/sh "$MODS_CL/$_f"; chmod 755 "$MODS_CL/$_f"
			printf 'SHA256 (%s) = %s\n' "$_f" "$(sha256 -q "$MODS_CL/$_f")" >> "$T/cl-$1/SHA256.txt"
		done
		rm -f "$T/cl-$1.timeout"
		( OUT=$T/cl-$1; MODS=$MODS_CL; KIT=$T/cl-$1; nvidia_native_tools_testboot_probe_timeout=${CL_PT-5}
		  PATH=$T/cl-stubs:$PATH; TIMEOUT_LOG=$T/cl-$1.timeout; export PATH TIMEOUT_LOG
		  [ -z "${CL_ENVPT:-}" ] || { PT=$CL_ENVPT; export PT; }
		  . "$T/cl.sh"; [ -n "${CL_NOINIT:-}" ] || probe_timeout_init; cuda_launch_row ) > "$T/cl-$1.out" 2>&1
	}
	clrowrun none ''
	clwant none fail 'does not carry libcuda.so.1 cuda_launch_probe nvptx-compile' "no native CUDA file staged: a fail that names all three, not a skip"
	clrowrun nocompiler 'libcuda.so.1 cuda_launch_probe'
	clwant nocompiler fail 'does not carry nvptx-compile' "the compiler missing: a fail that names it"
	clrowrun noprobe 'libcuda.so.1 nvptx-compile'
	clwant noprobe fail 'does not carry cuda_launch_probe' "the probe missing: a fail that names it"
	clrowrun nolib 'cuda_launch_probe nvptx-compile'
	clwant nolib fail 'does not carry libcuda.so.1' "the library missing: a fail that names it"
	clrowrun badhash 'libcuda.so.1 cuda_launch_probe nvptx-compile'
	printf 'x' >> "$MODS_CL/nvptx-compile"
	( OUT=$T/cl-badhash; rm -f "$OUT/results.jsonl"; MODS=$MODS_CL; KIT=$T/cl-badhash; nvidia_native_tools_testboot_probe_timeout=5
	  . "$T/cl.sh"; probe_timeout_init; cuda_launch_row ) > "$T/cl-badhash.out" 2>&1
	clwant badhash fail 'nvptx-compile is missing or not the hash of' "a staged compiler that is not the hash of the list is a fail"
	# the deadline is validated once, and the row runs the program under the validated value only: a value that timeout(1)
	# reads as "no limit" (0, 00, 0s, 0.0, nan), or that is not a plain number in range, fails the row and the program is
	# not started.  The control: the same stage with a good value starts it (the row has its output file).
	CL_PT=5; clrowrun ptgood 'libcuda.so.1 cuda_launch_probe nvptx-compile'; unset CL_PT
	[ -e "$T/cl-ptgood/cuda-native-launch.out" ] && grep -q -- '^-k 5 5 .*cuda_launch_probe' "$T/cl-ptgood.timeout" && ok "the cuda-native-launch row: with a good deadline (5) the program is started under timeout -k 5 5 (control of the deadline tests)" || no "the cuda-native-launch row: with a good deadline the program was not started: $(cat "$T/cl-ptgood.out" 2> /dev/null)"
	# the range is inclusive: 1 and 86400 are good deadlines and reach timeout(1) as written
	for _v in 1 86400; do
		CL_PT=$_v; clrowrun "ptb$_v" 'libcuda.so.1 cuda_launch_probe nvptx-compile'; unset CL_PT
		[ -e "$T/cl-ptb$_v/cuda-native-launch.out" ] && grep -q -- "^-k 5 $_v .*cuda_launch_probe" "$T/cl-ptb$_v.timeout" && ok "the cuda-native-launch row: a deadline of $_v (an end of the range) is accepted and reaches timeout -k 5 $_v" || no "the cuda-native-launch row: a deadline of $_v was not accepted: $(cat "$T/cl-ptb$_v.timeout" 2> /dev/null)"
	done
	# a PT that is only in the environment (the init never ran) is not a checked deadline: the row fails closed
	CL_ENVPT=0; CL_NOINIT=1; clrowrun ptenv 'libcuda.so.1 cuda_launch_probe nvptx-compile'; unset CL_ENVPT CL_NOINIT
	clwant ptenv fail 'the program is not started' "a deadline that was never checked (PT=0 in the environment, no init) fails the row"
	[ ! -s "$T/cl-ptenv.timeout" ] && ok "the cuda-native-launch row: with an unchecked PT=0 timeout is never called" || no "the cuda-native-launch row: timeout was called with an unchecked PT: $(cat "$T/cl-ptenv.timeout")"
	_clpt=0
	for _v in 0 00 0s 0.0 nan -1 '' 86401 9223372036854775808 18446744073709551617; do
		_clpt=$((_clpt + 1))
		CL_PT=$_v; clrowrun "pt$_clpt" 'libcuda.so.1 cuda_launch_probe nvptx-compile'; unset CL_PT
		case $_v in 00) _pp='has a leading zero' ;; 0 | 86401 | 9223372036854775808 | 18446744073709551617) _pp='is out of range' ;; *) _pp='is not a number' ;; esac
		clwant "pt$_clpt" fail "$_pp.*the program is not started" "a deadline of '$_v' fails the row, for the reason that probe_timeout_init found ($_pp)"
		[ ! -e "$T/cl-pt$_clpt/cuda-native-launch.out" ] && [ ! -s "$T/cl-pt$_clpt.timeout" ] && ok "the cuda-native-launch row: with a deadline of '$_v' the program is not started" || no "the cuda-native-launch row: with a deadline of '$_v' the program was started (no deadline, or a deadline of the shell's reading)"
	done
else
	no "the cuda-native-launch row: the row functions of the rc script could not be read"
fi
# (d6) the cuda-stream-event-vmm row of the rc one-shot: cuda_stream_vmm_missing, cuda_stream_vmm_eval and cuda_stream_vmm_row
# driven with fixtures (a stand-in probe whose output is the JSON lines of the real one, and FreeBSD ELF copies of sh)
sed -n '/^row()/,/^}/p; /^running()/,/^}/p; /^hash_ok()/,/^}/p; /^cuda_stream_vmm_missing()/,/^}/p; /^cuda_stream_vmm_eval()/,/^}/p; /^cuda_stream_vmm_row()/,/^}/p; /^uvm_num_why()/,/^}/p; /^probe_timeout_init()/,/^}/p; /^pt_refused()/,/^}/p' "$KIT/nvidia_native_tools_testboot" > "$T/sv.sh"
if [ -s "$T/sv.sh" ] && grep -q '^cuda_stream_vmm_eval()' "$T/sv.sh" && grep -q '^cuda_stream_vmm_row()' "$T/sv.sh"; then
	svl() { printf '{"schema_version":1,"kernel":"%s","step":"%s","status":"%s","detail":"%s"}\n' "$1" "$2" "$3" "$4"; }
	SV_STEPS='streams:elapsed:cuEventElapsedTime from the first event to the last: 1.5 ms (above 0)
streams:wait:B waits for the event of A
streams:launch_dependent:cuLaunchKernel accepted 4096 blocks of 256 threads
streams:verify_a:all 1048576 elements are saxpy of the input
streams:verify_b:all 1048576 elements are saxpy of the input
streams:verify_dependent:all 1048576 elements are saxpy of saxpy of the input
vmm:map:the memory is mapped at the range
vmm:access:read-write access for the device
vmm:verify:all 1048576 elements are saxpy of the input
vmm:free:the address space is freed'
	svout() {	# svout <steps> [extra kernel:step:status:detail line]: the probe output of these steps (the extra one in the place of the same step), and a summary line that counts what was printed
		{ printf '%s\n' "$1" | while IFS=: read -r _k _n _d; do
			case "${2:-}" in "$_k:$_n:"*) continue ;; esac
			svl "$_k" "$_n" pass "$_d"
		done
		[ -z "${2:-}" ] || { IFS=: read -r _k _n _st _d <<EOF
$2
EOF
		svl "$_k" "$_n" "$_st" "$_d"; }; } > "$T/svout.lines"
		cat "$T/svout.lines"
		[ -n "${SV_NOSUMMARY:-}" ] || printf '{"schema_version":1,"summary":true,"tool":"cuda-stream-vmm-probe","version":{"string":"1.0.0","major":1,"minor":0,"patch":0},"passed":%s,"failed":%s,"not_run":%s}\n' "$(grep -c '"status":"pass"' "$T/svout.lines")" "$(grep -c '"status":"fail"' "$T/svout.lines")" "$(grep -c '"status":"not-run"' "$T/svout.lines")"
	}
	svcase() {	# svcase <name> <probe exit> <trace status> <delta status> <probe output> [execs]
		rm -rf "$T/sv-$1"; mkdir -p "$T/sv-$1"
		printf '%s\n' "$5" > "$T/sv-$1/cuda-stream-event-vmm.out"
		printf '%s\n' "${6:-pass /mods/cuda_stream_vmm_probe is a FreeBSD-branded ELF
pass /mods/nvptx-compile is a FreeBSD-branded ELF}" > "$T/sv-$1/cuda-stream-event-vmm.execs"
		( OUT=$T/sv-$1; nvidia_native_tools_testboot_probe_timeout=120; . "$T/sv.sh"; probe_timeout_init
		  cuda_stream_vmm_eval "$2" "x trace line" "$3" "x delta line" "$4" ) > "$T/sv-$1.out" 2>&1
	}
	svrow() { rowf "$T/svrun-$1/summary.json" cuda-stream-event-vmm "$2"; }
	svwant() {	# svwant <name> <status> <detail pattern> <what>
		rm -rf "$T/svrun-$1"; mkdir -p "$T/svrun-$1"
		mkrun "$T/svrun-$1" pass
		grep -v '"row":"cuda-stream-event-vmm"' "$T/svrun-$1/results.jsonl" > "$T/svrun-$1/x"
		cat "$T/sv-$1/results.jsonl" >> "$T/svrun-$1/x"
		mv "$T/svrun-$1/x" "$T/svrun-$1/results.jsonl"
		$SUMM "$T/svrun-$1" > "$T/svrun-$1.out" 2>&1
		if [ "$(svrow "$1" status)" = "$2" ] && svrow "$1" detail | grep -q -- "$3"; then ok "the cuda-stream-event-vmm row: $4"
		else no "the cuda-stream-event-vmm row: $4 (status $(svrow "$1" status): $(svrow "$1" detail))"; fi
	}
	SV_OK=$(svout "$SV_STEPS")
	svcase pass 0 0 0 "$SV_OK"
	svwant pass pass 'above 0' "a probe that passed every step, with the compiler run and a clean trace, is a pass that carries the event time"
	svcase rc1 1 0 0 "$SV_OK"
	svwant rc1 fail 'the probe exited 1' "a probe that exits 1 is a fail even when every step says pass"
	svcase timeout 124 0 0 "$SV_OK"
	svwant timeout fail 'stopped after 120 s' "a probe that timed out is a fail that says so"
	svcase failstep 1 0 0 "$(svout "$SV_STEPS" 'vmm:verify:fail:1048576 of 1048576 elements wrong')"
	svwant failstep fail 'verify: 1048576 of 1048576 elements wrong' "a failed step is a fail and the detail holds the step with its reason"
	svcase notrun 0 0 0 "$(svout "$SV_STEPS" 'vmm:verify:not-run:this backend runs no kernel (--launch-only)')"
	svwant notrun fail 'step(s) not run' "a launch whose data was not checked (not-run) is a fail, never a pass"
	svcase noverify 0 0 0 "$(svout "$(printf '%s\n' "$SV_STEPS" | grep -v '^vmm:verify:')")"
	svwant noverify fail 'no passed step vmm verify' "a probe that never checked the data through the mapped address is a fail"
	svcase nodep 0 0 0 "$(svout "$(printf '%s\n' "$SV_STEPS" | grep -v '^streams:verify_dependent:')")"
	svwant nodep fail 'no passed step streams verify_dependent' "a probe that never checked the dependent launch is a fail"
	SV_NOSUMMARY=1; svcase nosummary 0 0 0 "$(svout "$SV_STEPS")"; unset SV_NOSUMMARY
	svwant nosummary fail 'no summary line' "a probe that stopped before its summary line is a fail"
	svcase nopass 0 0 0 ''
	svwant nopass fail 'no passed step at all' "an empty probe output is a fail"
	svcase trace 0 1 0 "$SV_OK"
	svwant trace fail 'exec check: ' "a trace that finds a file that is not FreeBSD-branded is a fail"
	svcase delta 0 0 1 "$SV_OK"
	svwant delta fail 'module check: ' "a module that appeared during the run is a fail"
	svcase nocomp 0 0 0 "$SV_OK" 'pass /mods/cuda_stream_vmm_probe is a FreeBSD-branded ELF'
	svwant nocomp fail 'no exec of nvptx-compile' "a trace that shows no exec of the compiler is a fail"
	# cuda_stream_vmm_row: the files the stage must carry
	MODS_SV=$T/sv-mods
	mkdir -p "$T/sv-stubs"
	printf '#!/bin/sh\necho "$*" >> "$TIMEOUT_LOG"\nexec /usr/bin/timeout "$@"\n' > "$T/sv-stubs/timeout"; chmod 0755 "$T/sv-stubs/timeout"
	svrowrun() {	# svrowrun <name> <files to stage> [command run on the staged files before the row]: run the whole row against a stage of stand-ins
		rm -rf "$T/sv-$1" "$MODS_SV"; mkdir -p "$T/sv-$1" "$MODS_SV"
		: > "$T/sv-$1/SHA256.txt"
		for _f in $2; do
			cp /bin/sh "$MODS_SV/$_f"; chmod 755 "$MODS_SV/$_f"
			printf 'SHA256 (%s) = %s\n' "$_f" "$(sha256 -q "$MODS_SV/$_f")" >> "$T/sv-$1/SHA256.txt"
		done
		[ -z "${3:-}" ] || eval "$3"
		rm -f "$T/sv-$1.timeout"
		( OUT=$T/sv-$1; MODS=$MODS_SV; KIT=$T/sv-$1; nvidia_native_tools_testboot_probe_timeout=${SV_PT-5}
		  PATH=$T/sv-stubs:$PATH; TIMEOUT_LOG=$T/sv-$1.timeout; export PATH TIMEOUT_LOG
		  . "$T/sv.sh"; probe_timeout_init; cuda_stream_vmm_row ) > "$T/sv-$1.out" 2>&1
	}
	svrowrun none 'libcuda.so.1 cuda_launch_probe nvptx-compile'
	svwant none not-available 'carries no cuda_stream_vmm_probe' "a stage without the probe (an older stage) makes the row not-available, and says why"
	[ ! -e "$T/sv-none/cuda-stream-event-vmm.out" ] && ok "the cuda-stream-event-vmm row: a stage without the probe starts nothing" || no "the cuda-stream-event-vmm row: a stage without the probe ran something"
	svrowrun nocompiler 'libcuda.so.1 cuda_stream_vmm_probe'
	svwant nocompiler fail 'does not carry nvptx-compile' "the compiler missing: a fail that names it"
	svrowrun nolib 'cuda_stream_vmm_probe nvptx-compile'
	svwant nolib fail 'does not carry libcuda.so.1' "the library missing: a fail that names it"
	svrowrun badhash 'libcuda.so.1 cuda_stream_vmm_probe nvptx-compile' 'printf x >> "$MODS_SV/cuda_stream_vmm_probe"'
	svwant badhash fail 'cuda_stream_vmm_probe is missing or not the hash of' "a staged probe that is not the hash of the list is a fail"
	svrowrun good 'libcuda.so.1 cuda_stream_vmm_probe nvptx-compile'
	[ -e "$T/sv-good/cuda-stream-event-vmm.out" ] && grep -q -- '^-k 5 5 .*cuda_stream_vmm_probe' "$T/sv-good.timeout" && ok "the cuda-stream-event-vmm row: with a good deadline (5) the probe is started under timeout -k 5 5" || no "the cuda-stream-event-vmm row: the probe was not started under the deadline: $(cat "$T/sv-good.out" 2> /dev/null)"
	SV_PT=0; svrowrun pt0 'libcuda.so.1 cuda_stream_vmm_probe nvptx-compile'; unset SV_PT
	svwant pt0 fail 'the program is not started' "a deadline of 0 fails the row"
	[ ! -e "$T/sv-pt0/cuda-stream-event-vmm.out" ] && [ ! -s "$T/sv-pt0.timeout" ] && ok "the cuda-stream-event-vmm row: with a deadline of 0 the probe is not started" || no "the cuda-stream-event-vmm row: with a deadline of 0 the probe was started"
else
	no "the cuda-stream-event-vmm row: the row functions of the rc script could not be read"
fi

# (b2) guard_nvk_stage (make-be.sh -K): a staged NVK build is checked file by file
nvkdir=$T/nvkstage
mknvk() {	# mknvk <dir>: a build of FreeBSD ELF stand-ins and its hash list
	rm -rf "$1"; mkdir -p "$1/lib" "$1/bin"
	cp /bin/sh "$1/lib/libvulkan_nvk_nvrm.so"; cp /bin/sh "$1/lib/libnvrm.so.1"; cp /bin/sh "$1/bin/nvk-nvrm-compute"; cp /bin/sh "$1/bin/nvk-nvrm-probe"; cp /bin/sh "$1/bin/nvk-nvrm-draw"
	chmod u+w "$1"/lib/* "$1"/bin/*
	: > "$1/SHA256.txt"
	for _nf in lib/libvulkan_nvk_nvrm.so lib/libnvrm.so.1 bin/nvk-nvrm-compute bin/nvk-nvrm-probe bin/nvk-nvrm-draw; do
		printf 'SHA256 (%s) = %s\n' "$_nf" "$(sha256 -q "$1/$_nf")" >> "$1/SHA256.txt"
	done
}
mknvk "$nvkdir"
_nl=$(guard_nvk_stage "$nvkdir"); _ns=$?
_nvk_files=$(grep -c . "$nvkdir/SHA256.txt")
[ "$_ns" = 0 ] && [ "$(printf '%s\n' "$_nl" | grep -c .)" = "$_nvk_files" ] && ok "guard_nvk_stage: a build whose files equal their hashes passes and lists its files" || no "guard_nvk_stage: the good build gave $_ns: $_nl"
mknvk "$nvkdir"; printf 'x' >> "$nvkdir/bin/nvk-nvrm-compute"
_nl=$(guard_nvk_stage "$nvkdir"); _ns=$?
[ "$_ns" = 1 ] && printf '%s' "$_nl" | grep -q 'bin/nvk-nvrm-compute differs from the list' && ok "guard_nvk_stage: a file that differs from its hash fails and is named" || no "guard_nvk_stage: the changed file gave $_ns: $_nl"
mknvk "$nvkdir"; rm "$nvkdir/lib/libnvrm.so.1"
_nl=$(guard_nvk_stage "$nvkdir"); _ns=$?
[ "$_ns" = 1 ] && printf '%s' "$_nl" | grep -q 'missing .*libnvrm.so.1' && ok "guard_nvk_stage: a listed file that is missing fails" || no "guard_nvk_stage: the missing file gave $_ns: $_nl"
mknvk "$nvkdir"; grep -v 'nvk-nvrm-compute' "$nvkdir/SHA256.txt" > "$nvkdir/x"; mv "$nvkdir/x" "$nvkdir/SHA256.txt"
_nl=$(guard_nvk_stage "$nvkdir"); _ns=$?
[ "$_ns" = 1 ] && printf '%s' "$_nl" | grep -q 'does not list bin/nvk-nvrm-compute' && ok "guard_nvk_stage: a list without the compute probe fails" || no "guard_nvk_stage: the short list gave $_ns: $_nl"
mknvk "$nvkdir"; grep -v 'nvk-nvrm-probe' "$nvkdir/SHA256.txt" > "$nvkdir/x"; mv "$nvkdir/x" "$nvkdir/SHA256.txt"
_nl=$(guard_nvk_stage "$nvkdir"); _ns=$?
[ "$_ns" = 1 ] && printf '%s' "$_nl" | grep -q 'does not list bin/nvk-nvrm-probe' && ok "guard_nvk_stage: a list without the device probe fails" || no "guard_nvk_stage: the list without the probe gave $_ns: $_nl"
mknvk "$nvkdir"; grep -v 'nvk-nvrm-draw' "$nvkdir/SHA256.txt" > "$nvkdir/x"; mv "$nvkdir/x" "$nvkdir/SHA256.txt"
_nl=$(guard_nvk_stage "$nvkdir"); _ns=$?
[ "$_ns" = 1 ] && printf '%s' "$_nl" | grep -q 'does not list bin/nvk-nvrm-draw' && ok "guard_nvk_stage: a list without the draw test fails" || no "guard_nvk_stage: the list without the draw test gave $_ns: $_nl"
mknvk "$nvkdir"; rm "$nvkdir/bin/nvk-nvrm-draw"
_nl=$(guard_nvk_stage "$nvkdir"); _ns=$?
[ "$_ns" = 1 ] && printf '%s' "$_nl" | grep -q 'missing .*nvk-nvrm-draw' && ok "guard_nvk_stage: a draw test that is missing fails" || no "guard_nvk_stage: the missing draw test gave $_ns: $_nl"
mknvk "$nvkdir"; printf 'SHA256 (../escape) = %s\n' "$(sha256 -q /bin/sh)" >> "$nvkdir/SHA256.txt"
_nl=$(guard_nvk_stage "$nvkdir"); _ns=$?
[ "$_ns" = 1 ] && printf '%s' "$_nl" | grep -q 'must be relative and stay inside' && ok "guard_nvk_stage: a path that leaves the build is refused" || no "guard_nvk_stage: the escaping path gave $_ns: $_nl"
mknvk "$nvkdir"; printf 'SHA256 (/etc/passwd) = %s\n' "$(sha256 -q /bin/sh)" >> "$nvkdir/SHA256.txt"
_nl=$(guard_nvk_stage "$nvkdir"); _ns=$?
[ "$_ns" = 1 ] && printf '%s' "$_nl" | grep -q 'must be relative' && ok "guard_nvk_stage: an absolute path is refused" || no "guard_nvk_stage: the absolute path gave $_ns: $_nl"
mknvk "$nvkdir"; printf 'SHA256 (lib/short) = abc\n' >> "$nvkdir/SHA256.txt"; : > "$nvkdir/lib/short"
_nl=$(guard_nvk_stage "$nvkdir"); _ns=$?
[ "$_ns" = 1 ] && printf '%s' "$_nl" | grep -q 'no single full sha256' && ok "guard_nvk_stage: a hash that is not 64 hex digits is refused" || no "guard_nvk_stage: the short hash gave $_ns: $_nl"
mknvk "$nvkdir"; printf '#!/bin/sh\n' > "$nvkdir/lib/libnvrm.so.1"; printf 'x\n' > "$nvkdir/lib/libnvrm.so.1"
sed "s|^SHA256 (lib/libnvrm.so.1) = .*|SHA256 (lib/libnvrm.so.1) = $(sha256 -q "$nvkdir/lib/libnvrm.so.1")|" "$nvkdir/SHA256.txt" > "$nvkdir/x"; mv "$nvkdir/x" "$nvkdir/SHA256.txt"
_nl=$(guard_nvk_stage "$nvkdir"); _ns=$?
[ "$_ns" = 1 ] && printf '%s' "$_nl" | grep -q 'neither an ELF nor a #! script\|not an ELF' && ok "guard_nvk_stage: a file that is not an ELF is refused" || no "guard_nvk_stage: the text file gave $_ns: $_nl"
# a name with a glob character is read as it is, never expanded against the working directory
mknvk "$nvkdir"; printf 'SHA256 (*) = %s\n' "$(sha256 -q /bin/sh)" >> "$nvkdir/SHA256.txt"
_nl=$(cd "$T" && guard_nvk_stage "$nvkdir"); _ns=$?
[ "$_ns" = 1 ] && printf '%s' "$_nl" | grep -q 'missing .*/\*$' && ok "guard_nvk_stage: a glob character in a name is read as it is (the file named * is missing)" || no "guard_nvk_stage: the glob name gave $_ns: $_nl"
# a listed file that is a symbolic link out of the build, and a listed file under a directory that is one
mknvk "$nvkdir"; rm "$nvkdir/lib/libnvrm.so.1"; ln -s /bin/sh "$nvkdir/lib/libnvrm.so.1"
_nl=$(guard_nvk_stage "$nvkdir"); _ns=$?
[ "$_ns" = 1 ] && printf '%s' "$_nl" | grep -q 'outside the build' && ok "guard_nvk_stage: a file that is a symbolic link out of the build is refused" || no "guard_nvk_stage: the linked file gave $_ns: $_nl"
mknvk "$nvkdir"; mkdir -p "$T/nvkoutside"; cp /bin/sh "$T/nvkoutside/extra"; ln -s "$T/nvkoutside" "$nvkdir/link"
printf 'SHA256 (link/extra) = %s\n' "$(sha256 -q "$T/nvkoutside/extra")" >> "$nvkdir/SHA256.txt"
_nl=$(guard_nvk_stage "$nvkdir"); _ns=$?
[ "$_ns" = 1 ] && printf '%s' "$_nl" | grep -q 'outside the build' && ok "guard_nvk_stage: a path under a directory that is a symbolic link out of the build is refused" || no "guard_nvk_stage: the linked directory gave $_ns: $_nl"
mknvk "$nvkdir"; : > "$nvkdir/SHA256.txt"
_nl=$(guard_nvk_stage "$nvkdir"); _ns=$?
[ "$_ns" = 1 ] && ok "guard_nvk_stage: an empty hash list fails" || no "guard_nvk_stage: the empty list gave $_ns: $_nl"
rm -rf "$nvkdir/SHA256.txt"
_nl=$(guard_nvk_stage "$nvkdir"); _ns=$?
[ "$_ns" = 2 ] && ok "guard_nvk_stage: no hash list is an error" || no "guard_nvk_stage: no list gave $_ns: $_nl"
mknvk "$nvkdir"; cp "$T/echo-linux" "$nvkdir/lib/libnvrm.so.1"; chmod u+w "$nvkdir/lib/libnvrm.so.1"
sed "s|^SHA256 (lib/libnvrm.so.1) = .*|SHA256 (lib/libnvrm.so.1) = $(sha256 -q "$nvkdir/lib/libnvrm.so.1")|" "$nvkdir/SHA256.txt" > "$nvkdir/x"; mv "$nvkdir/x" "$nvkdir/SHA256.txt"
_nl=$(guard_nvk_stage "$nvkdir"); _ns=$?
[ "$_ns" = 1 ] && printf '%s' "$_nl" | grep -q "brand 'Linux'" && ok "guard_nvk_stage: a Linux-branded file is refused" || no "guard_nvk_stage: the Linux file gave $_ns: $_nl"

# (d4) the NVK row of the rc one-shot: the row function itself, driven with a fixture of results.txt
sed -n '/^row()/,/^}/p; /^nvk_vulkan_row()/,/^}/p' "$KIT/nvidia_native_tools_testboot" > "$T/nvk.sh"
if [ -s "$T/nvk.sh" ]; then
	nvkcase() {	# nvkcase <lines of results.txt>
		rm -rf "$T/nvk"; mkdir -p "$T/nvk/nvrm-info"
		printf '%s\n' "$1" > "$T/nvk/nvrm-info/results.txt"
		OUT=$T/nvk
		( . "$T/nvk.sh"; nvk_vulkan_row ) > "$T/nvk.out" 2>&1
	}
	nvksummary() {
		rm -rf "$T/nvkrun"; mkdir -p "$T/nvkrun"
		mkrun "$T/nvkrun" pass
		grep -v '"row":"nvk-nvrm-vulkan"' "$T/nvkrun/results.jsonl" > "$T/nvkrun/x"
		cat "$T/nvk/results.jsonl" >> "$T/nvkrun/x"
		mv "$T/nvkrun/x" "$T/nvkrun/results.jsonl"
		$SUMM "$T/nvkrun" > "$T/nvkrun.out" 2>&1
	}
	nvkcase 'PASS nvk: vulkaninfo --summary lists NVIDIA GeForce RTX 5060 Ti (NVK GB206)
PASS nvk: the device probe made a device
PASS nvk: the compute dispatch wrote the buffer (23 steps)
PASS nvk: the draw test drew every case into the right pixels (150 steps)'
	nvksummary
	_ns=$(rowf "$T/nvkrun/summary.json" nvk-nvrm-vulkan status); _nd=$(rowf "$T/nvkrun/summary.json" nvk-nvrm-vulkan detail)
	if [ "$_ns" = pass ] && printf '%s' "$_nd" | grep -q 'compute dispatch wrote the buffer' && printf '%s' "$_nd" | grep -q 'the draw test drew every case'; then ok "the NVK row: vulkaninfo, the dispatch and the draw test passed is a pass and the detail holds them"
	else no "the NVK row: the pass fixture gave $_ns: $_nd"; fi
	nvkcase 'PASS nvk: vulkaninfo --summary lists NVIDIA GeForce RTX 5060 Ti (NVK GB206)
FAIL nvk: the compute dispatch exited 1: step vkQueueSubmit returned VK_ERROR_DEVICE_LOST (-4): the submit failed (GPFIFO ring, channel or sync) driver log: MESA: error: nvk-nvrm: GPFIFO submit: the channel is dead (channel_lost);'
	nvksummary
	_ns=$(rowf "$T/nvkrun/summary.json" nvk-nvrm-vulkan status); _nd=$(rowf "$T/nvkrun/summary.json" nvk-nvrm-vulkan detail)
	if [ "$_ns" = fail ] && printf '%s' "$_nd" | grep -q 'step vkQueueSubmit returned VK_ERROR_DEVICE_LOST' && printf '%s' "$_nd" | grep -q 'channel_lost'; then ok "the NVK row: a failed dispatch is a fail and the detail holds the step, the VkResult and the driver log"
	else no "the NVK row: the fail fixture gave $_ns: $_nd"; fi
	nvkcase 'FAIL nvk: vulkaninfo --summary exited 255: MESA: error: nvk-nvrm: cannot open an RM client: the RM refused the call (rm_refused);'
	nvksummary
	_ns=$(rowf "$T/nvkrun/summary.json" nvk-nvrm-vulkan status); _nd=$(rowf "$T/nvkrun/summary.json" nvk-nvrm-vulkan detail)
	if [ "$_ns" = fail ] && printf '%s' "$_nd" | grep -q 'cannot open an RM client'; then ok "the NVK row: a vulkaninfo that failed is a fail with the driver's reason"
	else no "the NVK row: the vulkaninfo fixture gave $_ns: $_nd"; fi
	# the dispatch and vulkaninfo passed but the device probe did not report: not a pass (the row needs all three)
	nvkcase 'PASS nvk: vulkaninfo --summary lists NVIDIA GeForce RTX 5060 Ti (NVK GB206)
PASS nvk: the compute dispatch wrote the buffer (23 steps)'
	nvksummary
	_ns=$(rowf "$T/nvkrun/summary.json" nvk-nvrm-vulkan status)
	[ "$_ns" = fail ] && ok "the NVK row: without the device probe's PASS line the row is a fail" || no "the NVK row: no device probe line gave $_ns"
	# everything passed but the draw test did not report: not a pass
	nvkcase 'PASS nvk: vulkaninfo --summary lists NVIDIA GeForce RTX 5060 Ti (NVK GB206)
PASS nvk: the device probe made a device
PASS nvk: the compute dispatch wrote the buffer (23 steps)'
	nvksummary
	_ns=$(rowf "$T/nvkrun/summary.json" nvk-nvrm-vulkan status)
	_nd=$(rowf "$T/nvkrun/summary.json" nvk-nvrm-vulkan detail)
	[ "$_ns" = fail ] && printf '%s' "$_nd" | grep -q 'missing PASS nvk: the draw test drew every case' && ok "the NVK row: without the draw test's PASS line the row is a fail that names it" || no "the NVK row: no draw test line gave $_ns: $_nd"
	# the draw test failed: a fail whose detail holds its reason
	nvkcase 'PASS nvk: vulkaninfo --summary lists NVIDIA GeForce RTX 5060 Ti (NVK GB206)
PASS nvk: the device probe made a device
PASS nvk: the compute dispatch wrote the buffer (23 steps)
FAIL nvk: the draw test exited 3: step verify returned VK_ERROR_UNKNOWN (-13): the image is not what the draw should have made;'
	nvksummary
	_ns=$(rowf "$T/nvkrun/summary.json" nvk-nvrm-vulkan status); _nd=$(rowf "$T/nvkrun/summary.json" nvk-nvrm-vulkan detail)
	if [ "$_ns" = fail ] && printf '%s' "$_nd" | grep -q 'the draw test exited 3'; then ok "the NVK row: a failed draw test is a fail and the detail holds its reason"
	else no "the NVK row: the draw test fail fixture gave $_ns: $_nd"; fi
	# a PASS of one step and nothing for the other: not a pass
	nvkcase 'PASS nvk: vulkaninfo --summary lists NVIDIA GeForce RTX 5060 Ti (NVK GB206)'
	nvksummary
	_ns=$(rowf "$T/nvkrun/summary.json" nvk-nvrm-vulkan status)
	[ "$_ns" = fail ] && ok "the NVK row: a run that reports only one of the two steps is a fail" || no "the NVK row: the half run gave $_ns"
	nvkcase 'INFO nvk not run: BOOT_NVK_DIR is not set (no NVK build staged)'
	nvksummary
	_ns=$(rowf "$T/nvkrun/summary.json" nvk-nvrm-vulkan status)
	[ "$_ns" = not-available ] && ok "the NVK row: no staged build is not-available (the run reads incomplete, never pass)" || no "the NVK row: no staged build gave $_ns"
	# nothing at all from boot_nvrm_info.sh: a fail
	rm -rf "$T/nvk"; mkdir -p "$T/nvk/nvrm-info"; OUT=$T/nvk
	( . "$T/nvk.sh"; nvk_vulkan_row ) > "$T/nvk.out" 2>&1
	nvksummary
	_ns=$(rowf "$T/nvkrun/summary.json" nvk-nvrm-vulkan status)
	[ "$_ns" = fail ] && ok "the NVK row: no results.txt is a fail" || no "the NVK row: no results.txt gave $_ns"
else
	no "the NVK row: the row function of the rc script could not be read"
fi

# (e) make-be.sh with the hooks and a fake clone.  The stage belongs to this run, not to a previous build.
stage_error=
stage_file() {
	[ -s "$1" ] || { stage_error="$stage_error missing:$1"; return; }
	cp "$1" "$STAGE/${1##*/}" || stage_error="$stage_error copy:$1"
}
stage_step() {
	_ss_step=$1; shift
	if "$@" > "$T/$_ss_step.log" 2>&1; then return 0; fi
	_ss_keep=$WORK/tmp/nvnt-kit-failed-$_ss_step.log
	if cp "$T/$_ss_step.log" "$_ss_keep"; then
		echo "stage build step $_ss_step failed; log kept at $_ss_keep" >&2
	else
		echo "stage build step $_ss_step failed; could not keep a copy of its log at $_ss_keep" >&2
	fi
	return 1
}
stage_hashes() {
	_sh_out=$1
	: > "$_sh_out" || { echo "cannot write the stage hash list $_sh_out"; return 1; }
	for _sh_f in nvidia.ko nvidia-modeset.ko nvidia_gsp_ga10x_fw.ko nvrm-info libnvrm.so.1 mem_probe chan_probe launch_probe; do
		_sh_hash=$(sha256 -q "$STAGE/$_sh_f" 2> /dev/null); _sh_s=$?
		[ "$_sh_s" = 0 ] || { echo "sha256 failed for $STAGE/$_sh_f (exit $_sh_s)"; return 1; }
		[ -n "$_sh_hash" ] || { echo "sha256 printed nothing for $STAGE/$_sh_f"; return 1; }
		printf 'SHA256 (%s) = %s\n' "$_sh_f" "$_sh_hash" >> "$_sh_out" || { echo "cannot append $_sh_f to $_sh_out"; return 1; }
	done
}
mkdir -p "$STAGE"
stage_missing=
_tag=$(awk '$1 == "ogkm_tag" { print $2; exit }' "$repo/SOURCES")
_ogkm=$WORK/sources/open-gpu-kernel-modules-$_tag
_nt_arch=$(uname -p)
case $_nt_arch in
x86_64) _nt_arch=amd64 ;;
arm64) _nt_arch=aarch64 ;;
esac
_core=$WORK/build/nv-kernel-gb10.o
_modeset=$WORK/build/nv-modeset-kernel-${_nt_arch}.o
for _input in "$_ogkm" "$_core" "$_modeset"; do
	[ -e "$_input" ] || stage_missing="$stage_missing $_input"
done
if [ -n "${NVNT_STAGE:-}" ]; then
	stage_missing=
	for _f in nvidia.ko nvidia-modeset.ko nvidia_gsp_ga10x_fw.ko nvrm-info libnvrm.so.1 mem_probe chan_probe launch_probe; do stage_file "$NVNT_STAGE/$_f"; done
elif [ -n "$stage_missing" ]; then
	stage_error="missing$stage_missing"
else
	# A prepared build/tree may predate the checkout.  Prepare and build this checkout in scratch instead; only the
	# expensive, already-built RM core objects and the pinned sources come from GB10_WORK.
	BW=$T/module-build
	if ! (
		mkdir -p "$BW/build" "$BW/logs" "$BW/tmp" &&
		ln -s "$WORK/sources" "$BW/sources" &&
		cp "$_core" "$_modeset" "$BW/build/" &&
		stage_step prepare-tree env GB10_WORK="$BW" TMPDIR="$BW/tmp" sh "$repo/scripts/prepare-tree.sh" &&
		stage_step build-nvidia env -u NV_CORE_LINUX_COMPAT -u NVKMS_CORE_LINUX_COMPAT GB10_WORK="$BW" TMPDIR="$BW/tmp" sh "$repo/scripts/build-shim.sh" &&
		stage_step build-firmware env GB10_WORK="$BW" TMPDIR="$BW/tmp" sh "$repo/scripts/build-firmware.sh" &&
		stage_step build-modeset env -u NV_CORE_LINUX_COMPAT -u NVKMS_CORE_LINUX_COMPAT GB10_WORK="$BW" TMPDIR="$BW/tmp" sh "$repo/scripts/build-shim.sh" --module=nvidia-modeset
	); then
		stage_error="$stage_error module-build-failed"
	else
		stage_file "$BW/build/tree/nvidia/nvidia.ko"
		stage_file "$BW/build/tree/nvidia-modeset/nvidia-modeset.ko"
		stage_file "$BW/build/tree/firmware/gsp_ga10x/nvidia_gsp_ga10x_fw.ko"
	fi
	mkdir -p "$T/obj/lib" "$T/obj/info"
	if ! stage_step libnvrm-build env MAKEOBJDIR="$T/obj/lib" OGKM="$_ogkm" /usr/bin/make -C "$repo/lib/libnvrm"; then
		stage_error="$stage_error libnvrm-build-failed"
	elif ! stage_step nvrm-info-build env MAKEOBJDIR="$T/obj/info" LIBNVRM_OBJ="$T/obj/lib" /usr/bin/make -C "$repo/lib/libnvrm/nvrm-info"; then
		stage_error="$stage_error nvrm-info-build-failed"
	else
		stage_file "$T/obj/lib/libnvrm.so.1"
		stage_file "$T/obj/info/nvrm-info"
	fi
	# the memory and channel probes, built against the library that was just built: the same line as the suite's
	if ! stage_step probes sh "$repo/tests/libnvrm/build-probes.sh" "$T/obj/lib" "$STAGE"; then
		stage_error="$stage_error probes-build-failed"
	fi
fi
if [ -z "$stage_error" ]; then
	_sh_msg=$(stage_hashes "$SHAFILE") || stage_error="$stage_error $_sh_msg"
fi
if [ -z "$stage_error" ]; then
	mkdir -p "$T/sha256-fail"; printf '#!/bin/sh\nexit 1\n' > "$T/sha256-fail/sha256"; chmod 0755 "$T/sha256-fail/sha256"
	_sh_msg=$(PATH="$T/sha256-fail:$PATH" stage_hashes "$T/SHA256.fail"); _sh_s=$?
	expect 1 $_sh_s "the stage hash builder fails when sha256 fails"
	printf '%s\n' "$_sh_msg" | grep -q "sha256 failed for $STAGE/nvidia.ko" && ok "the stage hash failure names the file" || no "the stage hash failure is not clear: $_sh_msg"
	printf '#!/bin/sh\nexit 0\n' > "$T/sha256-fail/sha256"
	_sh_msg=$(PATH="$T/sha256-fail:$PATH" stage_hashes "$T/SHA256.empty"); _sh_s=$?
	expect 1 $_sh_s "the stage hash builder fails when sha256 prints nothing"
	printf '%s\n' "$_sh_msg" | grep -q "sha256 printed nothing for $STAGE/nvidia.ko" && ok "the empty stage hash failure names the file" || no "the empty stage hash failure is not clear: $_sh_msg"
fi
if [ -n "$stage_missing" ]; then
	echo "skipped module stage: missing$stage_missing and NVNT_STAGE not set"
elif [ -n "$stage_error" ]; then
	no "the test stage could not be made:$stage_error; provide the pinned sources and built RM cores, or set NVNT_STAGE"
else
	mkclone() {
		rm -rf "$1"; mkdir -p "$1/etc/rc.conf.d" "$1/boot/modules" "$1/boot/kernel" "$1/sbin" "$1/usr/local/etc/rc.d"
		mkdir -p "$1/etc/rc.d"
		# Keep the clone small while exercising the host's real dependency graph.
		if [ ! -d "$T/rc-headers" ]; then
			mkdir "$T/rc-headers"
			awk -v out="$T/rc-headers" '/^# (PROVIDE|REQUIRE|BEFORE|KEYWORD):/ {
				n=split(FILENAME,path,"/"); print > (out "/" path[n])
			}' /etc/rc.d/*
			chmod 0755 "$T/rc-headers"/*
		fi
		cp "$T/rc-headers"/* "$1/etc/rc.d/"
		mkdir -p "$1/usr/sbin"
		cp "$1/etc/rc.d/fsck" "$1/usr/sbin/watchdog"
		printf 'device sbsa_wdt\noptions KDB\noptions KDB_UNATTENDED\noptions SW_WATCHDOG\n' > "$1/boot/kernel/kernel.conf"
		printf '/dev/gpt/testswap none swap sw 0 0\n' > "$1/etc/fstab"
		printf 'hostname="t"\nlinux_enable="YES"\nkld_list="filemon amdgpu /boot/kernel/linux64.ko"\nother_testboot_enable="YES"\ndrm_ready_enable="YES"\ndrm_ready_modules="amdgpu"\ndrm_named_enable="YES"\ncloudbsd_hwprobe_enable="YES"\n' > "$1/etc/rc.conf"
		printf 'zfs_load="YES"\n' > "$1/boot/loader.conf"
		printf '#!/bin/sh\nexit 0\n' > "$1/sbin/shutdown"; chmod 0755 "$1/sbin/shutdown"
		printf '#!/bin/sh\n# init_rc\n' > "$1/sbin/init"
		cp "$1/sbin/shutdown" "$1/sbin/reboot"
		chmod 0755 "$1/sbin/init"
		mkdir -p "$1/usr/local/bin"; printf '#!/bin/sh\n' > "$1/usr/local/bin/python3"; chmod 0755 "$1/usr/local/bin/python3"
		# the users of the clone: the owner of the run directory must be one of them (the one-shot gives the run to
		# it with chown(8)), and the one the tests name
		# the home directories are the one FreeBSD gives system users: no home of a person, so no personal path
		printf 'root:*:0:0:root:/root:/bin/sh\n%s:*:%s:%s:%s:/nonexistent:/bin/sh\nkitowner:*:1002:1002:kitowner:/nonexistent:/bin/sh\n' \
		    "$(id -un)" "$(id -u)" "$(id -g)" "$(id -un)" > "$1/etc/master.passwd"
		# the two services of the base BE that load a driver by themselves: drm_ready through its required_modules
		# entry, the hwprobe through the probe it runs
		cat > "$1/usr/local/etc/rc.d/drm_ready" <<'EOF'
#!/bin/sh
# PROVIDE: drm_ready
# REQUIRE: kld
name="drm_ready"
rcvar="drm_ready_enable"
start_precmd="drm_ready_wait"
start_cmd=":"
stop_cmd=":"
load_rc_config $name
required_modules="${drm_ready_modules:-amdgpu}"
run_rc_command "$1"
EOF
		# the same, with the rcvar built from the name of the script: the common ports idiom
		cat > "$1/usr/local/etc/rc.d/drm_named" <<'EOF'
#!/bin/sh
# PROVIDE: drm_named
name="drm_named"
rcvar="${name}_enable"
load_rc_config $name
required_modules="amdgpu"
run_rc_command "$1"
EOF
		cat > "$1/usr/local/etc/rc.d/cloudbsd_hwprobe" <<'EOF'
#!/bin/sh
# PROVIDE: cloudbsd_hwprobe
name="cloudbsd_hwprobe"
rcvar="cloudbsd_hwprobe_enable"
start_cmd="cloudbsd_hwprobe_start"
stop_cmd=":"
: "${cloudbsd_hwprobe_enable:="NO"}"
: "${cloudbsd_hwprobe_command:="apply"}"
load_rc_config $name
run_rc_command "$1"
EOF
		chmod 0755 "$1/usr/local/etc/rc.d/drm_ready" "$1/usr/local/etc/rc.d/drm_named" "$1/usr/local/etc/rc.d/cloudbsd_hwprobe"
	}
	cat > "$T/bectl" <<EOF
#!/bin/sh
echo "bectl \$*" >> "$T/bectl.log"
case \$1 in list) printf 'cloudbsd-rx7600\tNR\nnvidia-native-tools-test-20990101-1\t-\n' ;; esac
exit 0
EOF
	chmod 0755 "$T/bectl"
	UVMKO=${NVNT_UVM_KO:-}
	DRMKO=${NVNT_DRM_KO:-}
	if [ -n "$UVMKO" ]; then UVM_WANT=needs-linux; else UVM_WANT=not-available; fi
	if [ -n "$DRMKO" ]; then PRIME_WANT=needs-linuxkpi; else PRIME_WANT=not-available; fi
	MB() {
		[ -z "$UVMKO" ] || set -- -u "$UVMKO" "$@"
		[ -z "$DRMKO" ] || set -- -d "$DRMKO" "$@"
		# DOAS_USER and SUDO_USER are unset: the owner of the run directory is then the owner of the copy-out
		# parent, which is what the test checks
		env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" "$@"
	}
	. "$KIT/staged-kernel_test.sh"
	for _opt in u d; do
		env GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/missing-$_opt/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -$_opt "$T/missing-$_opt.ko" > "$T/missing-$_opt.out" 2>&1
		expect 2 $? "make-be.sh -$_opt: a missing control module is a usage error"
		grep -q "control module $T/missing-$_opt.ko is missing or unreadable" "$T/missing-$_opt.out" && ok "make-be.sh -$_opt: the usage error names the missing control" || no "make-be.sh -$_opt: $(cat "$T/missing-$_opt.out")"
	done
	# a probe timeout of zero is no deadline at all (timeout's duration zero means no limit), and a probe
	# with no limit is the hang the deadline was made to stop: it is refused here, not written to rc.conf.d
	env GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/missing-t/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -T 0 > "$T/missing-t.out" 2>&1
	expect 2 $? "make-be.sh -T 0: a probe timeout of zero is a usage error"
	grep -q -- "-T must be more than zero seconds" "$T/missing-t.out" && ok "make-be.sh -T 0: the usage error says why" || no "make-be.sh -T 0: $(cat "$T/missing-t.out")"
	# a number with a leading zero is refused by every numeric option, before the value is written to rc.conf.d: the
	# shell's arithmetic reads "08" as an octal constant, "08" is not a valid one, and the arithmetic then ends the
	# shell of the one-shot (and with it the return to the safe boot environment); "010" is a valid octal constant but
	# the wrong number (10 written as octal is 8).  A value the kit writes must be a number the kit can use.  Every
	# option is tried with all three forms, so a check that refuses "08" but lets "010" through is caught.  "00" is
	# tried as well: it is a leading zero, and the zero itself is not a number of seconds.  Every refusal says what the
	# value must be ("a decimal number ... without a leading zero"), so that the operator does not fix the leading zero
	# and meet the next rule.
	for _o in "-T 08" "-T 09" "-T 010" "-T 00" "-V 08" "-V 09" "-V 010" "-V 00" "-R 08" "-R 09" "-R 010" "-R 00" \
	    "-c 08" "-c 09" "-c 010" "-c 00" "-C 08" "-C 09" "-C 010" "-C 00" "-n 08" "-n 09" "-n 010" "-n 00"; do
		_opt=${_o%% *}; _val=${_o##* }
		env GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/missing-t/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" "$_opt" "$_val" > "$T/missing-lz.out" 2>&1
		expect 2 $? "make-be.sh $_o: a number with a leading zero is a usage error"
		grep -q -- "without a leading zero" "$T/missing-lz.out" && grep -q -- "decimal number" "$T/missing-lz.out" && ok "make-be.sh $_o: the usage error says why and what the value must be" || no "make-be.sh $_o: $(cat "$T/missing-lz.out")"
	done
	# the compute capability is two numbers: a leading zero in either part is refused ("08.1" is not the capability
	# 8.1), and a part that is a plain zero is a number and is not refused ("0.9" and "1.0" are capabilities)
	for _o in "-S 08.1" "-S 1.08" "-S 010.1" "-S 1.010"; do
		_opt=${_o%% *}; _val=${_o##* }
		env GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/missing-t/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" "$_opt" "$_val" > "$T/missing-lz.out" 2>&1
		expect 2 $? "make-be.sh $_o: a part with a leading zero is a usage error"
		grep -q -- "without a leading zero" "$T/missing-lz.out" && ok "make-be.sh $_o: the usage error says why" || no "make-be.sh $_o: $(cat "$T/missing-lz.out")"
	done
	mkclone "$T/clone-sm/root"
	env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-sm/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990113 -m "$STAGE" -o "$WORK/logs/native-tools-testboot" -S 0.9 > "$T/mb-sm.out" 2>&1
	expect 0 $? "make-be.sh: a compute capability of 0.9 is accepted (a part that is a plain zero is a number)"
	grep -q '^nvidia_native_tools_testboot_sm="0.9"$' "$T/clone-sm/root/etc/rc.conf.d/nvidia_native_tools_testboot" 2> /dev/null && ok "make-be.sh: the compute capability 0.9 is written to rc.conf.d" || no "make-be.sh: the compute capability 0.9 was not written: $(cat "$T/mb-sm.out")"
	# a refused value never reaches a rc.conf.d: the tool stops at the option, before it writes anything.  The run is
	# against a real clone with every argument a good run has (the -S 0.9 run above is the positive control: it writes
	# the file), so a refusal that moved after the write would leave the file behind and fail here; a missing mount
	# would fail the run for another reason and prove nothing.
	_lzbad=
	for _o in "-T 08" "-V 08" "-R 08" "-c 08" "-C 08" "-n 08" "-S 08.1" "-T 010" "-T 00"; do
		_opt=${_o%% *}; _val=${_o##* }
		mkclone "$T/clone-lz/root"
		env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-lz/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990113 -m "$STAGE" -o "$WORK/logs/native-tools-testboot" "$_opt" "$_val" > "$T/mb-lz.out" 2>&1
		[ $? = 2 ] && grep -q -- "without a leading zero" "$T/mb-lz.out" && [ ! -e "$T/clone-lz/root/etc/rc.conf.d/nvidia_native_tools_testboot" ] || _lzbad="$_lzbad [$_o]"
	done
	# the positive control of each option whose plain value is usable on its own: the same run with the zero taken off
	# is accepted and writes the file, so the refusal above is the leading-zero check and not some other usage error
	for _o in "-T 8" "-c 8" "-C 8" "-n 8"; do
		_opt=${_o%% *}; _val=${_o##* }
		mkclone "$T/clone-lz/root"
		env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-lz/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990113 -m "$STAGE" -o "$WORK/logs/native-tools-testboot" "$_opt" "$_val" > "$T/mb-lz.out" 2>&1
		[ $? = 0 ] && [ -e "$T/clone-lz/root/etc/rc.conf.d/nvidia_native_tools_testboot" ] || _lzbad="$_lzbad [control $_o: $(head -c 200 "$T/mb-lz.out")]"
	done
	[ -z "$_lzbad" ] && ok "make-be.sh: a number with a leading zero never reaches rc.conf.d (a real clone, a good run's arguments)" || no "make-be.sh: a number with a leading zero was written to rc.conf.d or the run did not stop at the option:$_lzbad"
	# a stage that carries gb10smmu.ko, on a base with a loader.conf that does not select the in-kernel IOMMU
	# and has no loader.conf.local and no loader.conf.d (a stock install): the run goes through, and a refusal always
	# prints its reason.  A dry run once exited 1 with no message after "bectl mount": a status 1
	# of guard_loader_iommu ("no conflict") captured in an assignment ended the script under set -e.
	_gs=$T/stage-gb10; rm -rf "$_gs"; mkdir -p "$_gs"; cp "$STAGE"/* "$_gs/"
	cp "$STAGE/nvidia.ko" "$_gs/gb10smmu.ko"
	cp "$SHAFILE" "$_gs/SHA256.txt"; printf 'SHA256 (gb10smmu.ko) = %s\n' "$(sha256 -q "$_gs/gb10smmu.ko")" >> "$_gs/SHA256.txt"
	mkclone "$T/clone-gb/root"; [ ! -e "$T/clone-gb/root/boot/loader.conf.local" ] && [ ! -e "$T/clone-gb/root/boot/loader.conf.d" ] && [ -f "$T/clone-gb/root/boot/loader.conf" ] && ok "the fake base has a loader.conf and neither loader.conf.local nor loader.conf.d" || no "the fake base is not a loader.conf-only base"
	env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-gb/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990114 -m "$_gs" -o "$WORK/logs/native-tools-testboot" > "$T/mb-gb.out" 2>&1; expect 0 $? "make-be.sh: a stage with gb10smmu.ko on a base with only a loader.conf is built: $(tail -c 200 "$T/mb-gb.out")"
	[ -f "$T/clone-gb/root/boot/modules.nvnative-test/gb10smmu.ko" ] && ok "make-be.sh: gb10smmu.ko is installed into the clone" || no "make-be.sh: gb10smmu.ko is not in the clone"
	# the mode gb10smmu.ko needs, and a loader.conf with no kenv string over the limit the kernel ignores
	grep -q '^gb10smmu\.mode="2"$' "$T/clone-gb/root/boot/loader.conf" && ok "make-be.sh: a GB10 stage writes gb10smmu.mode=\"2\" into the loader.conf of the clone" || no "make-be.sh: no gb10smmu.mode=\"2\" in the loader.conf of the clone"
	_gl=$(guard_kenv_toolong "$T/clone-gb/root/boot/loader.conf"); _gls=$?
	[ "$_gls" = 1 ] && ok "make-be.sh: no value of the loader.conf of the clone is over 127 bytes (the blocklist is fitted)" || no "make-be.sh: a loader.conf value is too long: $_gl"
	grep -Eq '^devmatch_blocklist="amdgpu .*linuxkpi' "$T/clone-gb/root/boot/loader.conf" && ok "make-be.sh: the fitted loader blocklist still names amdgpu and linuxkpi" || no "make-be.sh: the fitted loader blocklist lost amdgpu or linuxkpi"
	_cbgb() { env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$T/clone-gb/root" -U -s "$_gs/SHA256.txt" > "$T/cb-gb.out" 2>&1; }
	_cbgb; grep -q 'FAIL.*loader files\|FAIL.*gb10smmu.mode' "$T/cb-gb.out" && no "check-be.sh fails the good GB10 clone: $(grep -E 'FAIL.*(loader files|gb10smmu.mode)' "$T/cb-gb.out" | head -2)" || ok "check-be.sh passes the loader files and the mode of the good GB10 clone"
	cp "$T/clone-gb/root/boot/loader.conf" "$T/loader.conf.good"
	printf 'devmatch_blocklist="%s"\n' "$(printf 'w%.0s' $(seq 1 130))" >> "$T/clone-gb/root/boot/loader.conf"; _cbgb
	grep -q 'FAIL.*loader files.*bytes' "$T/cb-gb.out" && ok "check-be.sh: a loader.conf value over 127 bytes fails" || no "check-be.sh: a 130-byte loader.conf value did not fail"
	grep -v '^gb10smmu\.mode=' "$T/loader.conf.good" > "$T/clone-gb/root/boot/loader.conf"; _cbgb
	grep -q 'FAIL.*gb10smmu.mode' "$T/cb-gb.out" && ok "check-be.sh: a clone with gb10smmu.ko and no gb10smmu.mode fails" || no "check-be.sh: a GB10 clone without gb10smmu.mode did not fail"
	cp "$T/loader.conf.good" "$T/clone-gb/root/boot/loader.conf"
	mkclone "$T/clone-gb2/root";printf 'kernel="kernel.iommu"\n' >> "$T/clone-gb2/root/boot/loader.conf"
	env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-gb2/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990115 -m "$_gs" -o "$WORK/logs/native-tools-testboot" > "$T/mb-gb2.out" 2>&1; _gs2=$?
	[ "$_gs2" != 0 ] && grep -q 'is not known to be free of the in-kernel IOMMU.*kernel.iommu' "$T/mb-gb2.out" && ok "make-be.sh: a base that boots kernel.iommu is refused, with the reason" || no "make-be.sh: kernel.iommu base: exit $_gs2, message '$(tail -c 200 "$T/mb-gb2.out")'"
	mkclone "$T/clone/root"
	cat >> "$T/clone/root/etc/fstab" <<'MOUNTS'
devfs /compat/linux/dev devfs rw,late 0 0
tmpfs /compat/linux/dev/shm tmpfs rw,late,size=1g,mode=1777 0 0
fdescfs /compat/linux/dev/fd fdescfs rw,late,linrdlnk 0 0
linprocfs /compat/linux/proc linprocfs rw,late 0 0
linsysfs /compat/linux/sys linsysfs rw,late 0 0
tmpfs /other tmpfs rw,late 0 0
MOUNTS
	MB -D 20990102 -m "$STAGE" -o "$WORK/logs/native-tools-testboot" > "$T/mb.out" 2>&1; expect 0 $? "make-be.sh builds the fake clone"
	R=$T/clone/root
	# A native boot must skip the whole compatibility mount tree.
	grep -q '^/dev/gpt/testswap ' "$R/etc/fstab" &&
	    grep -qx 'tmpfs /other tmpfs rw,late 0 0' "$R/etc/fstab" &&
	    ! grep -E '^[^#].*/compat/linux/' "$R/etc/fstab" &&
	    ok "native fstab preserves swap and unrelated late mounts" || no "unsafe native fstab"
	cp "$R/etc/fstab" "$T/fstab.clean"
	echo 'linsysfs /elsewhere linsysfs rw,late 0 0' >> "$R/etc/fstab"
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/mount.out" 2>&1
	grep -q '^FAIL unsafe compatibility mount' "$T/mount.out" &&
	    ok "check-be refuses restored compatibility mounts" || no "check-be missed compatibility mount"
	mv "$T/fstab.clean" "$R/etc/fstab"
	# Replace the hardware policy and both absolute commands before running the supervisor as a user.
	_wrapper=$R/etc/rc.native-test
	if [ -x "$_wrapper" ] && grep -qx 'init_rc="/etc/rc.native-test"' "$R/boot/loader.conf"; then
		sed -e 's|/etc/rc |"$T/rc.stub" |' -e 's|/sbin/reboot|"$T/reboot.stub"|g' \
		    -e 's|/usr/local/share/nvidia-native-tools-test/boot-safety.sh|"$T/policy.stub"|g' \
		    -e 's/\$PPID/1/g' "$_wrapper" > "$T/supervisor"
		printf '#!/bin/sh\necho "$*" >> "$T/reboots"\n' > "$T/reboot.stub"
		chmod +x "$T/reboot.stub"
		printf '%s\n' 'boot_watchdog_arm() { echo arm >> "$T/order"; }; boot_watchdog_feed_start() { return 0; }' > "$T/policy.stub"
		echo 'echo rc >> "$T/order"' > "$T/rc.stub"
		T="$T" sh "$T/supervisor" autoboot
		[ "$(xargs < "$T/order")" = "arm rc" ] && ok "SBSA before rc" || no "SBSA before rc"
		: > "$T/order"
		: > "$T/reboots"
		T="$T" sh "$T/supervisor" onestart
		[ ! -s "$T/order" ] && [ ! -s "$T/reboots" ] && ok "no hand-run pat" || no "hand-run pat"
		echo 'boot_watchdog_arm() { return 1; }; boot_watchdog_feed_start() { return 0; }' > "$T/policy.stub"
		T="$T" sh "$T/supervisor" autoboot 2>"$T/arm-error"
		[ ! -s "$T/order" ] && [ "$(cat "$T/reboots")" = -q ] && grep -q 'SBSA' "$T/arm-error" &&
		    ok "failed SBSA arm skips rc and requests reboot" || no "failed SBSA arm continued"
		echo 'boot_watchdog_arm() { return 0; }; boot_watchdog_feed_start() { return 0; }' > "$T/policy.stub"
		for _action in 'exit 0' 'exit 1' 'kill -TERM $$'; do
			printf '%s\n' '[ "$1" = autoboot ] || exit 1' "$_action" > "$T/rc.stub"
			: > "$T/reboots"
			T="$T" sh "$T/supervisor" autoboot
			case $_action in
			'exit 0') [ ! -s "$T/reboots" ] ;;
			*) [ "$(cat "$T/reboots")" = -q ] ;;
			esac && ok "rc supervisor handles $_action" || no "rc supervisor mishandled $_action"
		done
	else
		no "missing init_rc supervisor"
	fi
	echo 'init_rc="/etc/rc"' >> "$R/boot/loader.conf"
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/init.out" 2>&1
	grep -q '^FAIL init_rc' "$T/init.out" && ok "check-be refuses init_rc override" || no "check-be missed init_rc override"
	sed -i '' '$d' "$R/boot/loader.conf"
	cp "$R/etc/rc.conf" "$T/valid.rc.conf"
	echo 'if' >> "$R/etc/rc.conf"
	chmod u-x "$R/sbin/reboot"
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/rc-bad.out" 2>&1
	grep -q '^FAIL invalid startup shell syntax' "$T/rc-bad.out" &&
	    ok "check-be refuses malformed rc.conf" || no "check-be missed malformed rc.conf"
	grep -q '^FAIL init_rc needs' "$T/rc-bad.out" &&
	    ok "check-be requires reboot" || no "check-be missed disabled reboot"
	chmod u+x "$R/sbin/reboot"
	mv "$T/valid.rc.conf" "$R/etc/rc.conf"
	# G6: the clone's marker names the one-shot BE, is read-only, and is checked by check-be.sh.
	_marker=$R/usr/local/etc/nvidia_native_tools_testboot.marker
	[ "$(cat "$_marker" 2> /dev/null)" = nvidia-native-tools-test-20990102-1 ] && [ "$(stat -f %Lp "$_marker" 2> /dev/null)" = 444 ] \
	    && ok "G6 make-be.sh writes the BE marker with mode 0444" || no "G6 make-be.sh marker is '$(cat "$_marker" 2> /dev/null)', mode $(stat -f %Lp "$_marker" 2> /dev/null)"
	[ "$(sysrc -f "$R/etc/rc.conf" -n linux_enable)" = NO ] && ok "make-be.sh: linux_enable is NO" || no "make-be.sh: linux_enable is $(sysrc -f "$R/etc/rc.conf" -n linux_enable)"
	[ "$(sysrc -f "$R/etc/rc.conf" -n kld_list)" = filemon ] && ok "make-be.sh: amdgpu and linux64 are stripped from kld_list" || no "make-be.sh: kld_list is $(sysrc -f "$R/etc/rc.conf" -n kld_list)"
	sysrc -f "$R/etc/rc.conf" -n devmatch_blocklist | grep -q 'amdgpu .*linuxkpi' && ok "make-be.sh: devmatch_blocklist is set in rc.conf" || no "make-be.sh: no devmatch_blocklist in rc.conf"
	grep -q '^devmatch_blocklist=".*amdgpu' "$R/boot/loader.conf" && ok "make-be.sh: devmatch_blocklist kenv in loader.conf" || no "make-be.sh: no devmatch_blocklist kenv"
	# A module of the clone that depends on the Linux layer must be blocked: devmatch loads a driver of its own when
	# it sees the device of it (a Wi-Fi card in the host brought if_rtw89.ko, which pulled in
	# linuxkpi_wlan.ko).  The stub of kldxref reads the name of the file it is given.
	mkdir -p "$T/blkstub"
	cat > "$T/blkstub/kldxref" <<'EOF'
#!/bin/sh
for _d do :; done
for _k in "$_d"/*; do
	_n=${_k##*/}; printf '  module %s\n' "${_n%.ko}"
	case $_n in
	if_rtw89.ko) printf '    depends on kernel.\n    depends on linuxkpi_wlan.1\n' ;;
	nvidia_linux.ko) printf '    depends on kernel.\n    depends on linux64elf.1\n' ;;
	*) printf '    depends on kernel.\n' ;;
	esac
done
EOF
	chmod 0755 "$T/blkstub/kldxref"
	mkclone "$T/clone-blk/root"
	: > "$T/clone-blk/root/boot/modules/if_rtw89.ko"
	printf 'devmatch_blocklist="basewifi"\n' >> "$T/clone-blk/root/etc/rc.conf"
	env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-blk/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 NVNT_TEST_PATH="$T/blkstub" GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990121 -m "$STAGE" > "$T/mb-blk.out" 2>&1
	expect 0 $? "make-be.sh builds the fake clone with a module that depends on the Linux layer"
	_RB=$T/clone-blk/root
	_blkv=$(sysrc -f "$_RB/etc/rc.conf" -n devmatch_blocklist 2> /dev/null)
	case "$_blkv" in *if_rtw89*) ok "make-be.sh: the module that depends on the Linux layer is blocked" ;; *) no "make-be.sh: if_rtw89 is not in the blocklist: '$_blkv'" ;; esac
	case "$_blkv" in *basewifi*) ok "make-be.sh: the blocklist entry of the base is kept" ;; *) no "make-be.sh: the blocklist entry of the base is gone: '$_blkv'" ;; esac
	# the blocklist of this clone is the list of the kit, the entry of the base and the discovered module, and nothing else
	_blkkit=$(sysrc -f "$R/etc/rc.conf" -n devmatch_blocklist 2> /dev/null)
	printf '%s\n' $_blkkit basewifi if_rtw89 | tr ' ' '\n' | sort -u > "$T/blkexpect"
	printf '%s\n' $_blkv | tr ' ' '\n' | sort -u > "$T/blkgot"
	cmp -s "$T/blkexpect" "$T/blkgot" && ok "make-be.sh: the blocklist is the list of the kit, the entry of the base and the discovered module" || no "make-be.sh: the blocklist is not that list: $(tr '\n' ' ' < "$T/blkgot")"
	grep -q '^blocked if_rtw89' "$T/mb-blk.out" && ok "make-be.sh: the blocked module is printed" || no "make-be.sh: the blocked module is not printed: $(grep -c '^blocked' "$T/mb-blk.out") blocked lines"
	case " $_blkv " in *" if_rtw89 "*) ok "make-be.sh: the rc.conf blocklist (not limited in length) names the blocked module" ;; *) no "make-be.sh: the rc.conf blocklist does not name if_rtw89" ;; esac
	_kv=$(sed -n 's/^devmatch_blocklist="\(.*\)"$/\1/p' "$_RB/boot/loader.conf" | tail -1)
	[ -n "$_kv" ] && [ "${#_kv}" -le 127 ] && ok "make-be.sh: the loader.conf kenv copy of the blocklist is a kenv string (${#_kv} bytes) of leading words" || no "make-be.sh: the loader.conf kenv copy is ${#_kv} bytes"
	# make-be.sh -K reads the paths of the NVK build one per line: a file named "*" is that file, never a glob
	# that expands against the working directory (every file of $T would be listed and installed)
	mknvk "$T/nvkglob"; cp /bin/sh "$T/nvkglob/*"; chmod u+w "$T/nvkglob/*"
	printf 'SHA256 (*) = %s\n' "$(sha256 -q "$T/nvkglob/*")" >> "$T/nvkglob/SHA256.txt"
	mkclone "$T/clone-nvk/root"
	( cd "$T" && env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-nvk/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990122 -m "$STAGE" -K "$T/nvkglob" > "$T/mb-nvk.out" 2>&1 )
	expect 0 $? "make-be.sh -K builds the fake clone with a staged NVK build that has a file named *"
	_nvk_listed=$(grep -c . "$T/nvkglob/SHA256.txt")
	[ "$(grep -c '^native nvk/' "$T/mb-nvk.out")" = "$_nvk_listed" ] && grep -q '^native nvk/\*: checked against' "$T/mb-nvk.out" && ok "make-be.sh -K: the $_nvk_listed files of the list are checked, the one named * as itself" || no "make-be.sh -K: the checked files are: $(grep '^native nvk/' "$T/mb-nvk.out" | head -8 | tr '\n' ';')"
	[ -f "$T/clone-nvk/root/boot/modules.nvnative-test/nvk/*" ] && [ "$(find "$T/clone-nvk/root/boot/modules.nvnative-test/nvk" -type f | wc -l | tr -d ' ')" = $((_nvk_listed + 1)) ] && ok "make-be.sh -K: the clone holds the $_nvk_listed files of the list (the one named * among them) and the list itself" || no "make-be.sh -K: the clone holds $(find "$T/clone-nvk/root/boot/modules.nvnative-test/nvk" -type f 2> /dev/null | wc -l) files"
	# the modules of the kit are never blocked: the kit loads its own nvidia.ko and refuses every other one
	mkdir -p "$T/blkmods"; : > "$T/blkmods/if_rtw89.ko"; : > "$T/blkmods/nvidia_linux.ko"
	_lkm=$( ( PATH="$T/blkstub:$PATH"; export PATH; guard_linux_modules "$T/blkscr" "$T/blkmods" ) )
	case "$_lkm" in *if_rtw89*) ok "guard_linux_modules: the module that depends on the Linux layer is named" ;; *) no "guard_linux_modules: if_rtw89 is not named: '$_lkm'" ;; esac
	case "$_lkm" in *nvidia*) no "guard_linux_modules: an nvidia module is named: '$_lkm'" ;; *) ok "guard_linux_modules: no nvidia module is named" ;; esac
	# check-be.sh: the blocked module of the clone passes, and it is a FAIL that names it when it is not blocked
	env TMPDIR="$T" NVNT_TEST_PATH="$T/blkstub" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$_RB" -U -s "$SHAFILE" > "$T/cb-blk.out" 2>&1
	grep -q '^ok   rc.conf: devmatch_blocklist names every module that depends on the Linux layer' "$T/cb-blk.out" && ok "check-be.sh: the module of the clone that depends on the Linux layer and is blocked passes the blocklist check" || no "check-be.sh: the blocklist check of the clone did not pass: $(grep -c '^FAIL' "$T/cb-blk.out") FAIL lines"
	_cbf2=$(grep '^FAIL' "$T/cb-blk.out" | grep -v 'differs from the one of commit' | grep -v 'the clone records' | grep -v 'does not equal its VENDOR pin' | grep -v "$ENV_FAIL_RE")
	[ -z "$_cbf2" ] && ok "check-be.sh: the clone whose module that depends on the Linux layer is blocked passes every check but the commit comparison" || no "check-be.sh on the clone with the blocked module: $_cbf2"
	_blkv2=$(sysrc -f "$_RB/etc/rc.conf" -n devmatch_blocklist 2> /dev/null | tr ' ' '\n' | grep -v '^if_rtw89$' | tr '\n' ' ')
	sysrc -f "$_RB/etc/rc.conf" devmatch_blocklist="${_blkv2% }" > /dev/null 2>&1
	env TMPDIR="$T" NVNT_TEST_PATH="$T/blkstub" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$_RB" -U -s "$SHAFILE" > "$T/cb-blkmiss.out" 2>&1
	grep -q '^FAIL rc.conf: devmatch_blocklist does not name if_rtw89' "$T/cb-blkmiss.out" && ok "check-be.sh: a module that depends on the Linux layer and is not blocked is a FAIL that names it" || no "check-be.sh: the module that is not blocked is not reported: $(grep '^FAIL' "$T/cb-blkmiss.out" | head -3 | tr '\n' ' ')"
	grep -q '^other_testboot_enable="NO"' "$R/etc/rc.conf" && ok "make-be.sh: another kit is turned off" || no "make-be.sh: the other kit is still on"
	# an enabled rc.d service that loads a forbidden module by itself must be turned off in the clone
	[ "$(sysrc -f "$R/etc/rc.conf" -n drm_ready_enable)" = NO ] && ok "make-be.sh: the service whose required_modules loads amdgpu is turned off" || no "make-be.sh: drm_ready_enable is $(sysrc -f "$R/etc/rc.conf" -n drm_ready_enable)"
	grep -q '^disabled drm_ready: loads amdgpu' "$T/mb.out" && ok "make-be.sh: the disabled service and the module it loads are printed" || no "make-be.sh: the disabled service is not printed: $(grep -c disabled "$T/mb.out") disabled lines"
	[ "$(sysrc -f "$R/etc/rc.conf" -n drm_named_enable)" = NO ] && ok "make-be.sh: the service whose rcvar is built from its name is turned off" || no "make-be.sh: drm_named_enable is $(sysrc -f "$R/etc/rc.conf" -n drm_named_enable)"
	grep -q '^disabled drm_named: loads amdgpu' "$T/mb.out" && ok "make-be.sh: the service with rcvar=\${name}_enable is disabled and printed" || no "make-be.sh: the service with rcvar=\${name}_enable is not printed: $(grep '^disabled' "$T/mb.out")"
	[ "$(sysrc -f "$R/etc/rc.conf" -n cloudbsd_hwprobe_command)" = probe ] && ok "make-be.sh: the hwprobe service gets the command probe (it loads no KMS driver)" || no "make-be.sh: cloudbsd_hwprobe_command is $(sysrc -f "$R/etc/rc.conf" -n cloudbsd_hwprobe_command)"
	grep -q '^cloudbsd_hwprobe: command=probe' "$T/mb.out" && ok "make-be.sh: the hwprobe command is printed" || no "make-be.sh: the hwprobe command is not printed"
	_own=$(sed -n 's/^nvidia_native_tools_testboot_owner="\(.*\)"$/\1/p' "$R/etc/rc.conf.d/nvidia_native_tools_testboot" 2> /dev/null)
	[ -n "$_own" ] && ok "make-be.sh: the owner of the run directory is recorded ($_own)" || no "make-be.sh: no owner of the run directory is recorded"
	[ "$_own" = "$(stat -f %Su "$WORK/logs" 2> /dev/null)" ] && ok "make-be.sh: the recorded owner is the owner of the copy-out parent ($_own)" || no "make-be.sh: the recorded owner is '$_own', the copy-out parent is owned by $(stat -f %Su "$WORK/logs" 2> /dev/null)"
	# the two channel knobs of the one-shot, with their defaults
	_cst=$(sed -n 's/^nvidia_native_tools_testboot_chan_stress="\(.*\)"$/\1/p' "$R/etc/rc.conf.d/nvidia_native_tools_testboot" 2> /dev/null)
	[ "$_cst" = 100000 ] && ok "make-be.sh: the channel stress count is written to rc.conf.d ($_cst)" || no "make-be.sh: the channel stress count is '${_cst:-unset}', wanted 100000"
	_css=$(sed -n 's/^nvidia_native_tools_testboot_chan_stress_seconds="\(.*\)"$/\1/p' "$R/etc/rc.conf.d/nvidia_native_tools_testboot" 2> /dev/null)
	[ "$_css" = 300 ] && ok "make-be.sh: the channel stress seconds are written to rc.conf.d ($_css)" || no "make-be.sh: the channel stress seconds are '${_css:-unset}', wanted 300"
	_cpt=$(sed -n 's/^nvidia_native_tools_testboot_probe_timeout="\(.*\)"$/\1/p' "$R/etc/rc.conf.d/nvidia_native_tools_testboot" 2> /dev/null)
	[ "$_cpt" = 120 ] && ok "make-be.sh: the probe timeout is written to rc.conf.d ($_cpt)" || no "make-be.sh: the probe timeout is '${_cpt:-unset}', wanted 120"
	for _f in nvidia.ko nvidia-modeset.ko nvidia_gsp_ga10x_fw.ko nvrm-info libnvrm.so.1 mem_probe chan_probe launch_probe; do
		cmp -s "$STAGE/$_f" "$R/boot/modules.nvnative-test/$_f" && ok "make-be.sh: $_f is installed" || no "make-be.sh: $_f is not installed"
	done
	[ "$(head -1 "$R/usr/local/share/nvidia-native-tools-test/static-rows/uvm-ioctl-suite" 2> /dev/null)" = "$UVM_WANT" ] && ok "make-be.sh: the uvm row is $UVM_WANT" || no "make-be.sh: the uvm row is $(head -1 "$R/usr/local/share/nvidia-native-tools-test/static-rows/uvm-ioctl-suite" 2> /dev/null), wanted $UVM_WANT"
	[ "$(head -1 "$R/usr/local/share/nvidia-native-tools-test/static-rows/prime-import" 2> /dev/null)" = "$PRIME_WANT" ] && ok "make-be.sh: the PRIME row is $PRIME_WANT" || no "make-be.sh: the PRIME row is $(head -1 "$R/usr/local/share/nvidia-native-tools-test/static-rows/prime-import" 2> /dev/null), wanted $PRIME_WANT"
	# Synthetic controls always cover classification, without depending on a historical module or a personal dataset.
	: > "$T/synthetic-uvm.ko"; : > "$T/synthetic-drm.ko"; mkdir -p "$T/classify-stub"
	cat > "$T/classify-stub/kldxref" <<'EOF'
#!/bin/sh
for _d do :; done
for _k in "$_d"/*; do
	_n=${_k##*/}; printf '  module %s\n' "${_n%.ko}"
	case $_n in
	synthetic-uvm.ko) printf '    depends on kernel.\n    depends on linux64elf.\n' ;;
	synthetic-drm.ko) printf '    depends on kernel.\n    depends on linuxkpi.\n' ;;
	*) printf '    depends on kernel.\n' ;;
	esac
done
EOF
	cat > "$T/classify-stub/nm" <<'EOF'
#!/bin/sh
for _k do :; done
case ${_k##*/} in
synthetic-uvm.ko) printf '                 U linux_uvm_synthetic\n' ;;
synthetic-drm.ko) printf '                 U linuxkpi_drm_synthetic\n' ;;
*) printf '                 U printf\n' ;;
esac
EOF
	chmod 0755 "$T/classify-stub/kldxref" "$T/classify-stub/nm"
	mkclone "$T/clone-synthetic/root"
	env GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-synthetic/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 NVNT_TEST_PATH="$T/classify-stub" GB10_WORK="$WORK" sh "$KIT/make-be.sh" -u "$T/synthetic-uvm.ko" -d "$T/synthetic-drm.ko" -D 20990106 -m "$STAGE" -s "$SHAFILE" -o "$WORK/logs/native-tools-testboot" > "$T/mb-synthetic.out" 2>&1
	expect 0 $? "make-be.sh classifies synthetic controls with stubbed kldxref and nm"
	_sr=$T/clone-synthetic/root/usr/local/share/nvidia-native-tools-test/static-rows
	[ "$(head -1 "$_sr/uvm-ioctl-suite" 2> /dev/null)" = needs-linux ] && grep -q 'linux64elf' "$_sr/uvm-ioctl-suite" && ok "make-be.sh: a Linux dependency makes the uvm row needs-linux" || no "make-be.sh: the synthetic uvm row is $(head -2 "$_sr/uvm-ioctl-suite" 2> /dev/null)"
	[ "$(head -1 "$_sr/prime-import" 2> /dev/null)" = needs-linuxkpi ] && grep -q 'linuxkpi_drm_synthetic' "$_sr/prime-import" && ok "make-be.sh: a LinuxKPI importer makes the PRIME row needs-linuxkpi" || no "make-be.sh: the synthetic PRIME row is $(head -2 "$_sr/prime-import" 2> /dev/null)"
	grep -q 'bectl activate' "$T/bectl.log" && no "make-be.sh armed the boot without --activate" || ok "make-be.sh does not arm without --activate"
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb.out" 2>&1
	# the commit comparisons (the version file, the files of the commit, the VENDOR pins read from the commit) cannot
	# pass for a work tree installed with NVNT_NO_GIT_CHECK; every other check must
	_cbf=$(grep '^FAIL' "$T/cb.out" | grep -v 'differs from the one of commit' | grep -v 'the clone records' | grep -v 'does not equal its VENDOR pin' | grep -v "$ENV_FAIL_RE")
	[ -z "$_cbf" ] && ok "check-be.sh: every check but the commit comparison passes on the fake clone ($(grep -c '^ok' "$T/cb.out") ok)" || no "check-be.sh on the fake clone: $_cbf"
	# WCS.EN is the live driver's hardware enable bit. No host device is touched.
	(
		. "$KIT/boot-safety.sh"
		sysctl() { [ "$*" = "-n dev.sbsa_wdt.wcs" ] && echo "$wcs"; }
		wcs=1; boot_watchdog_ready || exit 1
		for wcs in 0 2 unknown ''; do
			if boot_watchdog_ready; then exit 1; fi
		done
		exit 0
	) && ok "GB10 requires live SBSA WCS.EN" || no "GB10 requires live SBSA WCS.EN"
	sh "$KIT/recovery_test.sh" "$T" && ok "early wrappers, logged refusals, one shutdown and LOGIN handoff" || no "early wrappers, logged refusals, one shutdown and LOGIN handoff"
	# the longest first stage the driver accepts, the base of an Altra host, the card programs and the evidence of the card record
	for _bt in watchdog_plan boot_base ptx_card_row build_manifest compiler_record boot_dmesg compiler_pin device_reason; do
		sh "$KIT/${_bt}_test.sh" "$T" > "$T/$_bt.test.out" 2>&1 && ok "${_bt}_test.sh: $(grep -c '^ok' "$T/$_bt.test.out") checks$(grep -q '^skip' "$T/$_bt.test.out" && echo ", part skipped (see the variables at its head)")" || no "${_bt}_test.sh failed: $(grep '^FAIL' "$T/$_bt.test.out" | head -3 | tr '\n' ';')"
	done
	# Replace the absolute hardware command before sourcing the functions.
	sed 's|/usr/sbin/watchdog|fake_watchdog|g' "$KIT/boot-safety.sh" > "$T/policy"
	(
		. "$T/policy"
		boot_timeout_check || exit 1
		WATCHDOG_SECONDS=$((DEADMAN_MINUTES * 60))
		! boot_timeout_check
	) && ok "watchdog exceeds full dead-man budget" || no "watchdog exceeds full dead-man budget"
	(
		. "$T/policy"
		fake_watchdog() { [ "$*" = "-t 2048" ] && [ "$arm" = yes ]; }
		sysctl() {
			case "$2" in
			dev.sbsa_wdt.clk) echo 100000000 ;;
			dev.sbsa_wdt.wor) echo "$wor" ;;
			dev.sbsa_wdt.panic_first|dev.sbsa_wdt.wcs) echo 1 ;;
			*) return 1 ;;
			esac
		}
		arm=yes; wor=219902325556
		boot_watchdog_arm || exit 1
		wor=1
		if boot_watchdog_arm 2>"$T/wor"; then exit 1; fi
		grep -q 'WOR' "$T/wor" || exit 1
		arm=no
		if boot_watchdog_arm 2>"$T/arm"; then exit 1; fi
		grep -q 'watchdog -t' "$T/arm"
	) && ok "watchdog arm, failed pat and software fallback logged" || no "watchdog arm, failed pat and software fallback logged"
	if grep -q '^PANIC_WAIT_SECONDS=' "$KIT/nvidia_native_tools_testboot"; then
		no "recorder shares panic policy"
	else
		ok "recorder shares panic policy"
	fi
	# A confirmed early PID and the original start time must survive LOGIN.
	sed -n '/^deadman_adopt()/,/^}/p' "$KIT/nvidia_native_tools_testboot" > "$T/adopt.fn"
	if (
		. "$T/adopt.fn"
		dm_confirm() { [ "$1" = 12345 ] && [ "$2" = 0 ]; }
		row() { :; }
		nvidia_native_tools_testboot_deadman=30
		echo '12345 100 30' > "$T/pending"
		deadman_adopt "$T/pending" &&
		    [ "$DM_CHILD:$DM_ARMED_AT:$DM_OK" = 12345:100:1 ] || exit 1
		echo '12346 100 30' > "$T/pending"
		deadman_adopt "$T/pending"
		[ "$DM_OK" = 0 ]
	); then ok "early PID adoption and stale PID rejection"; else no "early PID adoption and stale PID rejection"; fi
	# Exercise the actual clone and check the reason, since the commit comparison
	# also fails on an uncommitted test tree.
	early=$R/etc/rc.d/nvidia_native_deadman
	loader=$R/boot/loader.conf
	early_refusal() {
		env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/early.out" 2>&1
		[ "$?" = 1 ] && grep '^FAIL' "$T/early.out" | grep -Fq "$1" &&
		    ok "early refusal $1" || no "early refusal $1"
	}
	grep -q '^ok .*rcorder.*before kld' "$T/cb.out" && ok "early rcorder before kld" || no "early rcorder before kld"
	grep -q '^ok .*KDB_UNATTENDED=yes SW_WATCHDOG=yes' "$T/cb.out" && ok "early kernel options" || no "early kernel options"
	[ ! -e "$early" ] || mv "$early" "$T/early.save"
	early_refusal 'early dead-man executable'
	if [ -e "$T/early.save" ]; then
		cp "$T/early.save" "$early"
		chmod 0644 "$early"
		early_refusal 'early dead-man executable'
		sed 's/^# BEFORE:.*/# REQUIRE: LOGIN/' "$T/early.save" > "$early"
		chmod 0555 "$early"
		early_refusal 'rcorder'
		mv -f "$T/early.save" "$early"
	fi
	cp "$loader" "$T/safe.loader"
	for key in debug.debugger_on_panic debug.trace_on_panic kern.powercycle_on_panic kern.panic_reboot_wait_time hint.sbsa_wdt.0.disabled dev.sbsa_wdt.panic_first dumpdev; do
		grep -v "^$key=" "$T/safe.loader" > "$loader"
		early_refusal "loader.conf requires $key"
	done
	cp "$T/safe.loader" "$loader"
	if [ -f "$R/etc/sysctl.conf" ]; then mv "$R/etc/sysctl.conf" "$T/sysctl.save"; fi
	early_refusal 'sysctl.conf requires kern.powercycle_on_panic'
	[ ! -f "$T/sysctl.save" ] || mv "$T/sysctl.save" "$R/etc/sysctl.conf"
	echo 'debug.debugger_on_panic="1"' >> "$loader"
	early_refusal 'loader.conf requires debug.debugger_on_panic'
	cp "$T/safe.loader" "$loader"
	cp "$R/etc/rc.conf" "$T/safe.rc"
	echo 'nvidia_native_tools_testboot_deadman="08"' >> "$R/etc/rc.conf"
	early_refusal 'dead-man minutes'
	cp "$T/safe.rc" "$R/etc/rc.conf"
	echo 'nvidia_native_tools_testboot_deadman="31"' >> "$R/etc/rc.conf"
	early_refusal 'dead-man minutes'
	cp "$T/safe.rc" "$R/etc/rc.conf"
	echo 'watchdogd_enable="YES"' >> "$R/etc/rc.conf"
	early_refusal 'watchdogd_enable'
	cp "$T/safe.rc" "$R/etc/rc.conf"
	echo 'dev.sbsa_wdt.panic_first=0' > "$R/etc/sysctl.conf.local"
	early_refusal 'sysctl.conf requires dev.sbsa_wdt.panic_first'
	rm "$R/etc/sysctl.conf.local"
	echo 'hint.sbsa_wdt.0.disabled="1"' >> "$loader"
	early_refusal 'loader.conf requires hint.sbsa_wdt.0.disabled=0'
	cp "$T/safe.loader" "$loader"
	for option in SW_WATCHDOG sbsa_wdt; do
		sed -i .save "/$option/d" "$R/boot/kernel/kernel.conf"
		early_refusal "kernel requires $option"
		mv "$R/boot/kernel/kernel.conf.save" "$R/boot/kernel/kernel.conf"
	done
	sed -i .save '/KDB/d' "$R/boot/kernel/kernel.conf"
	early_refusal 'kernel requires KDB_UNATTENDED'
	mv "$R/boot/kernel/kernel.conf.save" "$R/boot/kernel/kernel.conf"
	sed -i .save 's|gpt/|../|' "$R/etc/fstab"
	early_refusal 'no early dump device'
	mv "$R/etc/fstab.save" "$R/etc/fstab"
	chmod 0644 "$R/usr/sbin/watchdog"
	early_refusal 'watchdog utility'
	chmod 0555 "$R/usr/sbin/watchdog"
	wdrc=$R/etc/rc.d/nvidia_native_watchdog
	if [ -x "$wdrc" ]; then
		mv "$wdrc" "$T/wdrc"
		early_refusal 'watchdog service'
		sed 's/^# BEFORE:.*/# REQUIRE: LOGIN/' "$T/wdrc" > "$wdrc"
		chmod 0555 "$wdrc"
		early_refusal 'rcorder'
		mv -f "$T/wdrc" "$wdrc"
	else
		no "watchdog service and order"
	fi
	policy=$R/usr/local/share/nvidia-native-tools-test/boot-safety.sh
	if [ -f "$policy" ]; then
		sed -i .save 's/^WATCHDOG_SECONDS=.*/WATCHDOG_SECONDS=1/' "$policy"
		early_refusal 'watchdog policy'
		mv "$policy.save" "$policy"
	else
		no "watchdog policy"
	fi
	sed -i .save '/KDB_UNATTENDED/d' "$R/boot/kernel/kernel.conf"
	early_refusal 'KDB requires KDB_UNATTENDED'
	mv "$R/boot/kernel/kernel.conf.save" "$R/boot/kernel/kernel.conf"
	# the clone holds eight staged files: the hash list counts eight and the probes are two of them
	grep -q '^ok   the list holds eight entries' "$T/cb.out" && ok "check-be.sh: the hash list of the clone holds eight entries" || no "check-be.sh: the list of the clone does not hold eight entries: $(grep 'entries' "$T/cb.out")"
	grep -q '^ok   mem_probe is ' "$T/cb.out" && ok "check-be.sh: mem_probe is checked in the clone" || no "check-be.sh: mem_probe is not checked in the clone: $(grep 'mem_probe' "$T/cb.out")"
	grep -q '^ok   chan_probe is ' "$T/cb.out" && ok "check-be.sh: chan_probe is checked in the clone" || no "check-be.sh: chan_probe is not checked in the clone: $(grep 'chan_probe' "$T/cb.out")"
	grep -q '^ok   launch_probe is ' "$T/cb.out" && ok "check-be.sh: launch_probe is checked in the clone" || no "check-be.sh: launch_probe is not checked in the clone: $(grep 'launch_probe' "$T/cb.out")"
	# the staged NVK build (make-be.sh -K): check-be.sh accepts nvk/ only when it is exactly its hash list
	_NV=$R/boot/modules.nvnative-test/nvk
	nvkbe() {	# nvkbe <out name>: check-be.sh on the clone; the FAIL lines land in $T/<name>.out
		env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/$1.out" 2>&1
	}
	nvkother() {	# nvkother <name>: the FAIL lines of a run that are not the comparison with a commit (a work tree clone has none)
		grep '^FAIL' "$T/$1.out" | grep -v 'differs from the one of commit' | grep -v 'the clone records' | grep -v 'does not equal its VENDOR pin'
	}
	nvkfail() {	# nvkfail <name> <pattern> <text>: the run FAILs on the pattern
		nvkbe "$1"
		_nf=$(nvkother "$1")
		if printf '%s\n' "$_nf" | grep -q "$2"; then ok "check-be.sh: $3"; else no "check-be.sh: $3 (FAIL lines: $_nf)"; fi
	}
	nvkmk() {	# a good nvk/ in the clone, as make-be.sh -K installs it
		rm -rf "$_NV"; mknvk "$_NV"
		chmod 0555 "$_NV"/lib/* "$_NV"/bin/*; chmod 0444 "$_NV/SHA256.txt"; chmod 0755 "$_NV" "$_NV/lib" "$_NV/bin"
	}
	nvkmk
	nvkbe cb-nvk
	_nf=$(nvkother cb-nvk)
	[ -z "$_nf" ] && grep -q '^ok   nvk/ holds the files of its list' "$T/cb-nvk.out" && grep -q '^ok   nvk/: the files are 0555' "$T/cb-nvk.out" && ok "check-be.sh: a good nvk/ passes (every other check unchanged)" || no "check-be.sh: a good nvk/ is not accepted: $_nf"
	nvkmk; printf 'x' >> "$_NV/bin/nvk-nvrm-probe" 2> /dev/null || { chmod u+w "$_NV/bin/nvk-nvrm-probe"; printf 'x' >> "$_NV/bin/nvk-nvrm-probe"; chmod 0555 "$_NV/bin/nvk-nvrm-probe"; }
	nvkfail cb-nvk-hash 'FAIL nvk/: .*differs from the list' "an nvk file that differs from its hash is a FAIL"
	nvkmk; : > "$_NV/extra"; chmod 0555 "$_NV/extra"
	nvkfail cb-nvk-extra 'FAIL nvk/ does not hold exactly.*extra' "an extra file in nvk/ is a FAIL"
	nvkmk; rm "$_NV/bin/nvk-nvrm-probe"
	nvkfail cb-nvk-missing 'FAIL nvk/: missing' "a listed file missing from nvk/ is a FAIL"
	nvkmk; chmod 0755 "$_NV/lib/libnvrm.so.1"
	nvkfail cb-nvk-mode 'FAIL nvk/: wrong mode.*libnvrm.so.1:mode-755' "an nvk file of mode 0755 is a FAIL"
	nvkmk; chmod 0644 "$_NV/SHA256.txt"
	nvkfail cb-nvk-listmode 'FAIL nvk/: wrong mode.*SHA256.txt:mode-644' "an nvk hash list of mode 0644 is a FAIL"
	nvkmk; ln -s libnvrm.so.1 "$_NV/lib/link"
	nvkfail cb-nvk-link 'FAIL nvk/ holds a symbolic link' "a symbolic link in nvk/ is a FAIL"
	nvkmk; rm "$_NV/lib/libnvrm.so.1"; ln -s /bin/sh "$_NV/lib/libnvrm.so.1"
	nvkfail cb-nvk-linkfile 'FAIL nvk/ holds a symbolic link' "a listed nvk file that is a symbolic link is a FAIL"
	nvkmk; chmod u+w "$_NV/lib/libnvrm.so.1"; cp "$T/echo-linux" "$_NV/lib/libnvrm.so.1"; chmod 0555 "$_NV/lib/libnvrm.so.1"
	sed "s|^SHA256 (lib/libnvrm.so.1) = .*|SHA256 (lib/libnvrm.so.1) = $(sha256 -q "$_NV/lib/libnvrm.so.1")|" "$_NV/SHA256.txt" > "$T/nvk-list"; chmod u+w "$_NV/SHA256.txt"; cat "$T/nvk-list" > "$_NV/SHA256.txt"; chmod 0444 "$_NV/SHA256.txt"
	nvkfail cb-nvk-linuxelf "FAIL nvk/: .*brand 'Linux'" "a Linux-branded nvk file is a FAIL"
	nvkmk; cp /bin/sh "$_NV/lib/drm_helper.so"; chmod 0555 "$_NV/lib/drm_helper.so"; chmod u+w "$_NV/SHA256.txt"
	printf 'SHA256 (lib/drm_helper.so) = %s\n' "$(sha256 -q /bin/sh)" >> "$_NV/SHA256.txt"; chmod 0444 "$_NV/SHA256.txt"
	nvkfail cb-nvk-forbid 'FAIL nvk/ holds a forbidden name: lib/drm_helper.so' "a drm-named nvk file is a FAIL even when it is listed"
	nvkmk; chmod 0777 "$_NV/bin"
	nvkfail cb-nvk-dirmode 'FAIL nvk/: wrong mode.*nvk/bin:mode-777' "an nvk directory of mode 0777 is a FAIL"
	nvkmk; mkdir "$_NV/junk"; chmod 0755 "$_NV/junk"
	nvkfail cb-nvk-extradir 'FAIL nvk/ does not hold exactly.*junk' "an extra directory in nvk/ is a FAIL"
	nvkmk; cp /bin/sh "$_NV/lib/a b.so"; chmod 0777 "$_NV/lib/a b.so"; chmod u+w "$_NV/SHA256.txt"
	printf 'SHA256 (lib/a b.so) = %s\n' "$(sha256 -q /bin/sh)" >> "$_NV/SHA256.txt"; chmod 0444 "$_NV/SHA256.txt"
	nvkfail cb-nvk-blank 'FAIL nvk/: .*a b.so:mode-777' "a listed nvk file with a blank in its name is checked for its mode"
	nvkmk
	if [ "$(id -u)" != 0 ]; then
		env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -s "$SHAFILE" > "$T/cb-nvk-owner.out" 2>&1
		grep -q '^FAIL nvk/: wrong mode or owner.*-uid-[1-9]' "$T/cb-nvk-owner.out" && ok "check-be.sh: without -U an nvk file that root does not own is a FAIL" || no "check-be.sh: no owner FAIL for nvk without -U: $(grep nvk "$T/cb-nvk-owner.out")"
	fi
	rm -rf "$_NV"; : > "$_NV"
	nvkfail cb-nvk-file 'FAIL other files are staged: nvk' "an nvk that is a plain file is an extra file"
	rm -f "$_NV"; ln -s /bin "$_NV"
	nvkfail cb-nvk-dirlink 'FAIL other files are staged: nvk' "an nvk that is a symbolic link is an extra file"
	rm -f "$_NV"
	nvkbe cb-nonvk
	! grep -q 'nvk' "$T/cb-nonvk.out" && ok "check-be.sh: without nvk/ no nvk check runs and none fails" || no "check-be.sh: nvk appears without an nvk/ dir: $(grep nvk "$T/cb-nonvk.out")"
	# a list of seven files is refused: the kit stages eight
	head -7 "$SHAFILE" > "$T/SHA256.seven"
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$T/SHA256.seven" > "$T/cb-seven.out" 2>&1
	grep -q 'does not hold exactly eight SHA256 entries' "$T/cb-seven.out" && ok "check-be.sh: a hash list of seven files is refused" || no "check-be.sh: a hash list of seven files is not refused: $(grep 'entries' "$T/cb-seven.out")"
	# the native CUDA files of the stage (row cuda-native-launch): a stage that carries libcuda.so.1, cuda_launch_probe
	# and nvptx-compile (stand-ins: FreeBSD ELF copies of sh) is built into a clone, the clone is checked, and every
	# way the files can be wrong is refused
	CUDASTAGE=$T/stage-cuda
	mkcudastage() {	# mkcudastage <files>: the stage of the run plus these stand-ins and a hash list that counts them
		rm -rf "$CUDASTAGE"; mkdir -p "$CUDASTAGE"; cp "$STAGE"/* "$CUDASTAGE"/
		for _f in $1; do cp /bin/sh "$CUDASTAGE/$_f"; chmod 755 "$CUDASTAGE/$_f"; done
		cp "$SHAFILE" "$CUDASTAGE/SHA256.txt"
		for _f in $1; do printf 'SHA256 (%s) = %s\n' "$_f" "$(sha256 -q "$CUDASTAGE/$_f")" >> "$CUDASTAGE/SHA256.txt"; done
	}
	cudamb() {	# cudamb <name> <date>: make-be.sh on a fresh clone with the stage in CUDASTAGE
		_cn=$1; _cd=$2; shift 2
		mkclone "$T/$_cn/root"
		env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/$_cn/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D "$_cd" -m "$CUDASTAGE" -s "$CUDASTAGE/SHA256.txt" "$@" > "$T/$_cn.out" 2>&1
	}
	cudacb() {	# cudacb <name> [list]: check-be.sh on that clone
		env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$T/$1/root" -U -s "${2:-$CUDASTAGE/SHA256.txt}" > "$T/$1-cb.out" 2>&1
	}
	mkcudastage 'libcuda.so.1 cuda_launch_probe nvptx-compile'
	cudamb clone-cuda 20990131
	expect 0 $? "make-be.sh builds the fake clone with the three native CUDA launch files"
	_cm=$T/clone-cuda/root/boot/modules.nvnative-test
	for _f in libcuda.so.1 cuda_launch_probe nvptx-compile; do
		cmp -s "$CUDASTAGE/$_f" "$_cm/$_f" && ok "make-be.sh: $_f is installed" || no "make-be.sh: $_f is not installed"
	done
	[ "$(stat -f %Lp "$_cm/nvptx-compile")" = 555 ] && [ "$(stat -f %Lp "$_cm/cuda_launch_probe")" = 555 ] && [ "$(stat -f %Lp "$_cm/libcuda.so.1")" = 444 ] && ok "make-be.sh: the compiler and the probe are 0555, the library 0444" || no "make-be.sh: the modes of the native CUDA files are not 0555, 0555 and 0444"
	cudacb clone-cuda
	_cbf=$(grep '^FAIL' "$T/clone-cuda-cb.out" | grep -v 'differs from the one of commit' | grep -v 'the clone records' | grep -v 'does not equal its VENDOR pin')
	[ -z "$_cbf" ] && ok "check-be.sh: a clone with the native CUDA launch files passes every check but the comparison with the kit version" || no "check-be.sh on the CUDA clone: $_cbf"
	grep -q '^ok   the list holds 11 entries (eight and the optional files: libcuda.so.1 cuda_launch_probe nvptx-compile)' "$T/clone-cuda-cb.out" && ok "check-be.sh: the list holds the eight and the three native CUDA entries" || no "check-be.sh: the entry count of the CUDA clone: $(grep 'entries' "$T/clone-cuda-cb.out")"
	grep -q '^ok   the native CUDA launch files are all staged or none is' "$T/clone-cuda-cb.out" && ok "check-be.sh: the three launch files are all there" || no "check-be.sh: the launch files check: $(grep 'launch files' "$T/clone-cuda-cb.out")"
	grep -q '^ok   .*nvptx-compile is a FreeBSD-branded ELF' "$T/clone-cuda-cb.out" && ok "check-be.sh: nvptx-compile is checked as a FreeBSD-branded ELF" || no "check-be.sh: nvptx-compile is not checked as an ELF"
	# check-be.sh refuses: a launch file taken out of the clone, a list that does not count the files, a compiler that is not its hash
	grep -v 'nvptx-compile' "$CUDASTAGE/SHA256.txt" > "$T/SHA256.cuda-short"
	mv "$_cm/nvptx-compile" "$T/nvptx-compile.away"
	cudacb clone-cuda "$T/SHA256.cuda-short"
	grep -q '^FAIL the native CUDA launch files are staged in part: missing nvptx-compile' "$T/clone-cuda-cb.out" && ok "check-be.sh: a clone with the compiler missing is a FAIL that names it" || no "check-be.sh: the partial CUDA clone is not refused: $(grep '^FAIL' "$T/clone-cuda-cb.out" | head -2)"
	mv "$T/nvptx-compile.away" "$_cm/nvptx-compile"
	cudacb clone-cuda "$T/SHA256.cuda-short"
	grep -q '^FAIL the list .* does not hold exactly 11 (eight and' "$T/clone-cuda-cb.out" && ok "check-be.sh: a list that does not count the staged CUDA files is refused" || no "check-be.sh: the uncounted CUDA files are not refused: $(grep 'entries' "$T/clone-cuda-cb.out")"
	chmod u+w "$_cm/nvptx-compile"; printf 'x' >> "$_cm/nvptx-compile"; chmod 555 "$_cm/nvptx-compile"
	cudacb clone-cuda
	grep -q '^FAIL nvptx-compile is [0-9a-f]*, the list says' "$T/clone-cuda-cb.out" && ok "check-be.sh: a compiler that is not its hash is a FAIL" || no "check-be.sh: a changed compiler is not refused: $(grep '^FAIL' "$T/clone-cuda-cb.out" | head -2)"
	# the memory-only stage (the library and cuda_mem_probe) is accepted and checked: it is the stage of the cuda-mem row
	mkcudastage 'libcuda.so.1 cuda_mem_probe'
	cudamb clone-cuda-mem 20990136
	expect 0 $? "make-be.sh builds the fake clone with the library and the memory probe only"
	cudacb clone-cuda-mem
	grep -q '^ok   the native CUDA launch files are all staged or none is' "$T/clone-cuda-mem-cb.out" && ok "check-be.sh: a memory-only clone is not a partial launch stage" || no "check-be.sh: the memory-only clone: $(grep 'launch files\|cuda_mem' "$T/clone-cuda-mem-cb.out")"
	mkcudastage 'cuda_mem_probe'
	cudamb clone-cuda-nolib 20990137
	expect 1 $? "make-be.sh refuses the memory probe without the library"
	grep -q 'carries cuda_mem_probe but not libcuda.so.1' "$T/clone-cuda-nolib.out" && ok "make-be.sh: the refusal of the memory probe without the library names both" || no "make-be.sh: the memory-probe refusal: $(tail -2 "$T/clone-cuda-nolib.out")"
	# make-be.sh refuses: a stage with the probe or the compiler and not all three, a list that does not count the
	# files, a hash that differs, a compiler that is a script
	mkcudastage 'libcuda.so.1 cuda_launch_probe'
	cudamb clone-cuda-part 20990132
	expect 1 $? "make-be.sh refuses a stage that carries the library and the probe but not the compiler"
	grep -q 'carries libcuda.so.1 cuda_launch_probe but not nvptx-compile: the row cuda-native-launch needs' "$T/clone-cuda-part.out" && ok "make-be.sh: the refusal of a partial stage names the file that is missing" || no "make-be.sh: the partial stage refusal: $(tail -2 "$T/clone-cuda-part.out")"
	mkcudastage 'libcuda.so.1 cuda_launch_probe nvptx-compile'
	cp "$SHAFILE" "$CUDASTAGE/SHA256.txt"
	cudamb clone-cuda-uncounted 20990133
	expect 1 $? "make-be.sh refuses a stage whose hash list does not count the CUDA files it carries"
	grep -q 'must hold exactly 11 SHA256 lines' "$T/clone-cuda-uncounted.out" && ok "make-be.sh: the refusal says how many lines the list must hold" || no "make-be.sh: the uncounted-list refusal: $(tail -2 "$T/clone-cuda-uncounted.out")"
	mkcudastage 'libcuda.so.1 cuda_launch_probe nvptx-compile'
	printf 'x' >> "$CUDASTAGE/nvptx-compile"
	cudamb clone-cuda-hash 20990134
	expect 1 $? "make-be.sh refuses a staged compiler that is not the hash of the list"
	grep -q 'nvptx-compile differs from the list' "$T/clone-cuda-hash.out" && ok "make-be.sh: the refusal of a changed compiler names it" || no "make-be.sh: the changed-compiler refusal: $(tail -2 "$T/clone-cuda-hash.out")"
	mkcudastage 'libcuda.so.1 cuda_launch_probe nvptx-compile'
	printf '#!/bin/sh\necho not an elf\n' > "$CUDASTAGE/nvptx-compile"; chmod 755 "$CUDASTAGE/nvptx-compile"
	cp "$SHAFILE" "$CUDASTAGE/SHA256.txt"
	for _f in libcuda.so.1 cuda_launch_probe nvptx-compile; do printf 'SHA256 (%s) = %s\n' "$_f" "$(sha256 -q "$CUDASTAGE/$_f")" >> "$CUDASTAGE/SHA256.txt"; done
	cudamb clone-cuda-script 20990135
	expect 1 $? "make-be.sh refuses a staged compiler that is a script and not a FreeBSD ELF"
	grep -q 'nvptx-compile is not an ELF file' "$T/clone-cuda-script.out" && ok "make-be.sh: the refusal of a script as the compiler says it is not an ELF" || no "make-be.sh: the script-compiler refusal: $(tail -2 "$T/clone-cuda-script.out")"
	# the stream and virtual memory probe (row cuda-stream-event-vmm) joins the launch files: it is installed 0555, the
	# list counts it, check-be.sh checks it, and it is refused without the library and the compiler
	mkcudastage 'libcuda.so.1 cuda_launch_probe cuda_stream_vmm_probe nvptx-compile'
	cudamb clone-cuda-sv 20990138
	expect 0 $? "make-be.sh builds the fake clone with the stream and virtual memory probe"
	_cm=$T/clone-cuda-sv/root/boot/modules.nvnative-test
	cmp -s "$CUDASTAGE/cuda_stream_vmm_probe" "$_cm/cuda_stream_vmm_probe" && ok "make-be.sh: cuda_stream_vmm_probe is installed" || no "make-be.sh: cuda_stream_vmm_probe is not installed"
	[ "$(stat -f %Lp "$_cm/cuda_stream_vmm_probe")" = 555 ] && ok "make-be.sh: cuda_stream_vmm_probe is 0555" || no "make-be.sh: cuda_stream_vmm_probe is not 0555"
	cudacb clone-cuda-sv
	_cbf=$(grep '^FAIL' "$T/clone-cuda-sv-cb.out" | grep -v 'differs from the one of commit' | grep -v 'the clone records' | grep -v 'does not equal its VENDOR pin')
	[ -z "$_cbf" ] && ok "check-be.sh: a clone with the stream and virtual memory probe passes every check but the comparison with the kit version" || no "check-be.sh on the stream clone: $_cbf"
	grep -q '^ok   the list holds 12 entries (eight and the optional files: libcuda.so.1 cuda_launch_probe cuda_stream_vmm_probe nvptx-compile)' "$T/clone-cuda-sv-cb.out" && ok "check-be.sh: the list holds the eight and the four native CUDA entries" || no "check-be.sh: the entry count of the stream clone: $(grep 'entries' "$T/clone-cuda-sv-cb.out")"
	grep -q '^ok   cuda_stream_vmm_probe is mode 0555 (owner not checked: -U)' "$T/clone-cuda-sv-cb.out" && ok "check-be.sh: cuda_stream_vmm_probe is checked as mode 0555" || no "check-be.sh: the mode check of the stream probe: $(grep 'cuda_stream_vmm_probe' "$T/clone-cuda-sv-cb.out" | head -2)"
	grep -v -E 'cuda_launch_probe|nvptx-compile' "$CUDASTAGE/SHA256.txt" > "$T/SHA256.sv-short"
	mv "$_cm/cuda_launch_probe" "$T/cuda_launch_probe.away"; mv "$_cm/nvptx-compile" "$T/nvptx-compile.sv-away"
	cudacb clone-cuda-sv "$T/SHA256.sv-short"
	grep -q '^FAIL the native CUDA launch files are staged in part: missing cuda_launch_probe nvptx-compile' "$T/clone-cuda-sv-cb.out" && ok "check-be.sh: a clone with the stream probe and the library but no launch probe and no compiler is a FAIL that names both" || no "check-be.sh: the stream probe without the compiler is not refused: $(grep '^FAIL' "$T/clone-cuda-sv-cb.out" | head -2)"
	mv "$T/cuda_launch_probe.away" "$_cm/cuda_launch_probe"; mv "$T/nvptx-compile.sv-away" "$_cm/nvptx-compile"
	# and without the library alone: the launch probe and the compiler stay, so the library is the only file the check can name
	grep -v -E 'libcuda.so.1' "$CUDASTAGE/SHA256.txt" > "$T/SHA256.sv-nolib"
	mv "$_cm/libcuda.so.1" "$T/libcuda.sv-away"
	cudacb clone-cuda-sv "$T/SHA256.sv-nolib"
	grep -q '^FAIL the native CUDA launch files are staged in part: missing libcuda.so.1$' "$T/clone-cuda-sv-cb.out" && ok "check-be.sh: a clone with the stream probe and no library is a FAIL that names the library alone" || no "check-be.sh: the stream probe without the library is not refused: $(grep '^FAIL' "$T/clone-cuda-sv-cb.out" | head -2)"
	mv "$T/libcuda.sv-away" "$_cm/libcuda.so.1"
	mkcudastage 'cuda_stream_vmm_probe nvptx-compile'
	cudamb clone-cuda-sv-nolib 20990140
	expect 1 $? "make-be.sh refuses a stage that carries the stream probe and the compiler but not the library and the launch probe"
	grep -q 'carries nvptx-compile cuda_stream_vmm_probe but not libcuda.so.1 cuda_launch_probe: the row' "$T/clone-cuda-sv-nolib.out" && ok "make-be.sh: the refusal of the stream probe without the library names it" || no "make-be.sh: the stream probe without the library: $(tail -2 "$T/clone-cuda-sv-nolib.out")"
	mkcudastage 'libcuda.so.1 cuda_stream_vmm_probe'
	cudamb clone-cuda-sv-part 20990139
	expect 1 $? "make-be.sh refuses a stage that carries the stream probe and the library but not the launch probe and the compiler"
	grep -q 'carries libcuda.so.1 cuda_stream_vmm_probe but not cuda_launch_probe nvptx-compile: the row' "$T/clone-cuda-sv-part.out" && ok "make-be.sh: the refusal of the stream probe without the launch probe and the compiler names them" || no "make-be.sh: the stream probe refusal: $(tail -2 "$T/clone-cuda-sv-part.out")"
	# the clone with the service that loads amdgpu by itself enabled again: check-be.sh must refuse it, naming the
	# service and the module, and the fixed clone must pass
	sysrc -f "$R/etc/rc.conf" drm_ready_enable=YES > /dev/null
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-drm.out" 2>&1
	grep -q '^FAIL the rc.d service drm_ready (drm_ready_enable) is enabled and its required_modules loads amdgpu' "$T/cb-drm.out" \
	    && ok "check-be.sh: a clone with drm_ready enabled is a FAIL that names the service and the module" \
	    || no "check-be.sh: the clone with drm_ready enabled is not refused: $(grep '^FAIL' "$T/cb-drm.out" | head -3)"
	sysrc -f "$R/etc/rc.conf" drm_ready_enable=NO > /dev/null
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-drm-fixed.out" 2>&1
	_cbf2=$(grep '^FAIL' "$T/cb-drm-fixed.out" | grep -v 'differs from the one of commit' | grep -v 'the clone records' | grep -v 'does not equal its VENDOR pin' | grep -v "$ENV_FAIL_RE")
	[ -z "$_cbf2" ] && ok "check-be.sh: the clone with drm_ready turned off passes" || no "check-be.sh on the fixed clone: $_cbf2"
	# the hwprobe service loads the KMS driver of the card it finds, unless its command is probe
	sysrc -f "$R/etc/rc.conf" cloudbsd_hwprobe_command=apply > /dev/null
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-hp.out" 2>&1
	grep -q '^FAIL cloudbsd_hwprobe is enabled with command' "$T/cb-hp.out" \
	    && ok "check-be.sh: an enabled cloudbsd_hwprobe without the command probe is a FAIL" \
	    || no "check-be.sh: the clone with the hwprobe command apply is not refused: $(grep '^FAIL' "$T/cb-hp.out" | head -3)"
	sysrc -f "$R/etc/rc.conf" cloudbsd_hwprobe_command=probe > /dev/null
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-hp-fixed.out" 2>&1
	_cbf3=$(grep '^FAIL' "$T/cb-hp-fixed.out" | grep -v 'differs from the one of commit' | grep -v 'the clone records' | grep -v 'does not equal its VENDOR pin' | grep -v "$ENV_FAIL_RE")
	[ -z "$_cbf3" ] && ok "check-be.sh: the clone with the hwprobe command probe passes" || no "check-be.sh on the clone with the hwprobe command probe: $_cbf3"
	# a service whose modules cannot be read is a FAIL: a service that is not read is a service that is not known
	cat > "$R/usr/local/etc/rc.d/drm_unknown" <<'EOF'
#!/bin/sh
name="drm_unknown"
rcvar="drm_unknown_enable"
required_modules="${drm_unknown_modules}"
EOF
	chmod 0755 "$R/usr/local/etc/rc.d/drm_unknown"
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-unknown.out" 2>&1
	grep -q '^FAIL the rc.d service drm_unknown has a required_modules entry that could not be read' "$T/cb-unknown.out" \
	    && ok "check-be.sh: a service whose modules cannot be read is a FAIL" \
	    || no "check-be.sh: the service that cannot be read is not refused: $(grep '^FAIL' "$T/cb-unknown.out" | head -3)"
	rm -f "$R/usr/local/etc/rc.d/drm_unknown"
	# a service whose enable state cannot be read (its script has no rcvar) and whose modules are not forbidden is not
	# a FAIL: the base of a machine with /etc/rc.d/bluetooth must pass
	cat > "$R/usr/local/etc/rc.d/bluetooth" <<'EOF'
#!/bin/sh
# PROVIDE: bluetooth
# REQUIRE: DEVFS
required_modules="ng_bluetooth ng_hci ng_l2cap ng_btsocket"
EOF
	chmod 0755 "$R/usr/local/etc/rc.d/bluetooth"
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-bt.out" 2>&1
	_cbf4=$(grep '^FAIL' "$T/cb-bt.out" | grep -v 'differs from the one of commit' | grep -v 'the clone records' | grep -v 'does not equal its VENDOR pin' | grep -v "$ENV_FAIL_RE")
	[ -z "$_cbf4" ] && ok "check-be.sh: a clone with /etc/rc.d/bluetooth passes" || no "check-be.sh on the clone with bluetooth: $_cbf4"
	rm -f "$R/usr/local/etc/rc.d/bluetooth"
	# the same service with a forbidden module in its list is a FAIL: it cannot be turned off
	cat > "$R/usr/local/etc/rc.d/bt_amd" <<'EOF'
#!/bin/sh
# PROVIDE: bt_amd
required_modules="ng_bluetooth amdgpu ng_btsocket"
EOF
	chmod 0755 "$R/usr/local/etc/rc.d/bt_amd"
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-btamd.out" 2>&1
	grep -q '^FAIL the rc.d service bt_amd has an enable state that cannot be read and its required_modules loads amdgpu' "$T/cb-btamd.out" \
	    && ok "check-be.sh: a service whose enable state cannot be read and whose modules are forbidden is a FAIL" \
	    || no "check-be.sh: the service whose enable state cannot be read is not refused: $(grep '^FAIL' "$T/cb-btamd.out" | head -3)"
	rm -f "$R/usr/local/etc/rc.d/bt_amd"
	# a devd rule that loads a driver by itself is a FAIL
	mkdir -p "$R/usr/local/etc/devd"
	cat > "$R/usr/local/etc/devd/cloudbsd-gpu-hotplug.conf" <<'EOF'
attach 100 {
	match "class" "0x03.*";
	match "vendor" "0x1002";
	action "/usr/sbin/kldload -v /boot/kernel/amdgpu.ko";
};
EOF
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-devd.out" 2>&1
	grep -q '^FAIL the devd rule cloudbsd-gpu-hotplug.conf kldloads' "$T/cb-devd.out" \
	    && ok "check-be.sh: a devd rule that loads a driver by itself is a FAIL" \
	    || no "check-be.sh: the devd rule that loads a driver is not refused: $(grep '^FAIL' "$T/cb-devd.out" | head -3)"
	rm -rf "$R/usr/local/etc/devd"
	# a devd rule that starts a service which loads a driver by itself is a loader too: service X onestart runs the
	# service even when its rcvar is NO, so the rule is refused although the service itself is off in the clone
	mkdir -p "$R/usr/local/etc/devd"
	cat > "$R/usr/local/etc/devd/drm-hotplug.conf" <<'EOF'
attach 100 {
	match "class" "0x03.*";
	match "vendor" "0x1002";
	action "/usr/sbin/service drm_ready quietstart &";
};
EOF
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-devd2.out" 2>&1
	grep -q '^FAIL the devd rule drm-hotplug.conf starts drm_ready' "$T/cb-devd2.out" \
	    && ok "check-be.sh: a devd rule that starts a service which loads a driver is a FAIL" \
	    || no "check-be.sh: the devd rule that starts a driver-loading service is not refused: $(grep '^FAIL' "$T/cb-devd2.out" | head -3)"
	rm -rf "$R/usr/local/etc/devd"
	# the owner of the run directory must be a user of the boot environment
	sed -i.bak 's/^nvidia_native_tools_testboot_owner=.*/nvidia_native_tools_testboot_owner="nobodyhere"/' "$R/etc/rc.conf.d/nvidia_native_tools_testboot" 2> /dev/null
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-owner.out" 2>&1
	grep -q '^FAIL the owner of the run directory (nobodyhere) is not a user of this boot environment' "$T/cb-owner.out" \
	    && ok "check-be.sh: an owner that is not a user of the boot environment is a FAIL" \
	    || no "check-be.sh: the owner that is not a user of the boot environment is not refused: $(grep '^FAIL' "$T/cb-owner.out" | head -3)"
	mv "$R/etc/rc.conf.d/nvidia_native_tools_testboot.bak" "$R/etc/rc.conf.d/nvidia_native_tools_testboot"
	chmod u+w "$_marker"; printf 'wrong-be\n' > "$_marker"
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-marker-mutant.out" 2>&1
	grep -q "^FAIL the marker holds 'wrong-be'" "$T/cb-marker-mutant.out" && ok "G6 control: a wrong marker is seen" || no "G6 control: check-be.sh did not reject the wrong marker"
	printf 'nvidia-native-tools-test-20990102-1\n' > "$_marker"; chmod 0444 "$_marker"
	# control: an rc.conf.local that sets the shutdown override is refused by check-be.sh
	printf 'nvidia_native_tools_testboot_shutdown="/usr/bin/true"\n' > "$R/etc/rc.conf.local"
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-ovr-mutant.out" 2>&1
	grep -q "^FAIL dead-man: an rc.conf file of the clone sets nvidia_native_tools_testboot_shutdown" "$T/cb-ovr-mutant.out" && ok "control: a shutdown override in rc.conf.local is seen by check-be.sh" || no "control: check-be.sh did not reject the shutdown override"
	rm -f "$R/etc/rc.conf.local"
	# G2 (fix 3): the shared detector file is used by BOTH check-be.sh and the host test; a blinded copy makes each miss a planted bare call
	_rcins=$R/usr/local/etc/rc.d/nvidia_native_tools_testboot
	if [ -f "$_rcins" ]; then
		cp "$_rcins" "$T/rc-installed.orig"; chmod u+w "$_rcins" "$R/usr/local/etc/rc.d" 2> /dev/null
		printf '%s\n' 'sh -c "shutdown -r now"' >> "$_rcins"
		env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-m6.out" 2>&1
		grep -q "^FAIL dead-man: the installed rc script contains a bare shutdown call" "$T/cb-m6.out" && ok "check-be.sh sees a planted sh -c shutdown call (shared detector)" || no "check-be.sh does not see a planted sh -c shutdown call"
		mkdir -p "$T/kit-blind/tests"; cp -R "$KIT" "$T/kit-blind/tests/native-tools-testboot"
		_kb=$T/kit-blind/tests/native-tools-testboot
		printf 'bare_shutdown_lines() {\n\treturn 0\n}\n' > "$_kb/bare-shutdown-check.sh"
		if cmp -s "$KIT/bare-shutdown-check.sh" "$_kb/bare-shutdown-check.sh"; then no "control: the blinded shared detector does not differ"; else
			env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$_kb/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-blind.out" 2>&1
			grep -q "^ok   dead-man: the installed rc script contains no bare shutdown call" "$T/cb-blind.out" && ok "control: a blinded shared detector makes check-be.sh miss the planted call (seen)" || no "control: check-be.sh still saw the call with a blinded shared detector: the file is not what it sources"
			( . "$_kb/bare-shutdown-check.sh"; [ -z "$(bare_shutdown_lines "$_rcins")" ] ) && ok "control: a blinded shared detector makes the host test miss the planted call (seen)" || no "control: the host test still sees the planted call with a blinded shared detector"
			[ -n "$(bare_shutdown_lines "$_rcins")" ] && ok "the real shared detector sees the same planted call in the host test" || no "the real shared detector misses the planted call in the host test"
		fi
		cp "$T/rc-installed.orig" "$_rcins"
	else
		no "G2 the installed rc script is not in the fake clone"
	fi
	for _f in gpu-detect.sh testboot-return; do
		_w=$(awk -v f="$_f" '$1 == "file" && $3 == f { on = 1; next } $1 == "file" { on = 0 } on && $1 == "sha256" { print $3; exit }' "$KIT/VENDOR")
		[ "$(sha256 -q "$KIT/$_f")" = "$_w" ] && ok "$_f of the work tree equals its VENDOR pin" || no "$_f of the work tree differs from its VENDOR pin"
	done
	# controls
	mkclone "$T/clone2/root"; printf 'linux_load="YES"\n' >> "$T/clone2/root/boot/loader.conf"
	env GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone2/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/make-be.sh" -D 20990102 -m "$STAGE" > "$T/mb2.out" 2>&1
	expect 1 $? "make-be.sh refuses a base whose loader.conf loads linux"
	# the copy-out parent is owned by root and nobody says who the user is: the run directory would be root-owned and
	# unreadable by the person who has to read it
	_bcl=$(wc -l < "$T/bectl.log" 2> /dev/null || echo 0)
	mkclone "$T/clone-owner/root"
	env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-owner/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990107 -m "$STAGE" -o /usr/local/etc/nvnt-testboot-owner > "$T/mb-owner.out" 2>&1
	expect 2 $? "make-be.sh refuses a copy-out whose parent is owned by root when nobody says who the user is"
	grep -q 'is root and neither DOAS_USER nor SUDO_USER is set' "$T/mb-owner.out" && ok "make-be.sh: the refusal of the root-owned copy-out parent says why" || no "make-be.sh: the refusal is not clear: $(head -2 "$T/mb-owner.out")"
	[ "$(wc -l < "$T/bectl.log" 2> /dev/null || echo 0)" = "$_bcl" ] && ok "make-be.sh: the refused run created no boot environment" || no "make-be.sh: the refused run still called bectl"
	# the channel knobs of the one-shot: -c and -C reach rc.conf.d
	mkclone "$T/clone-chan/root"
	env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-chan/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990103 -m "$STAGE" -c 500 -C 10 > "$T/mb-chan.out" 2>&1
	expect 0 $? "make-be.sh builds the fake clone with the channel knobs"
	_cst=$(sed -n 's/^nvidia_native_tools_testboot_chan_stress="\(.*\)"$/\1/p' "$T/clone-chan/root/etc/rc.conf.d/nvidia_native_tools_testboot" 2> /dev/null)
	_css=$(sed -n 's/^nvidia_native_tools_testboot_chan_stress_seconds="\(.*\)"$/\1/p' "$T/clone-chan/root/etc/rc.conf.d/nvidia_native_tools_testboot" 2> /dev/null)
	[ "$_cst" = 500 ] && [ "$_css" = 10 ] && ok "make-be.sh: -c and -C reach rc.conf.d ($_cst releases, $_css seconds)" || no "make-be.sh: -c and -C wrote '$_cst' and '$_css' to rc.conf.d, wanted 500 and 10"
	# a later rc.conf file that enables the service again: make-be.sh cannot turn it off and must refuse the base
	mkclone "$T/clone-drmready/root"; printf 'drm_ready_enable="YES"\n' > "$T/clone-drmready/root/etc/rc.conf.local"
	env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-drmready/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990109 -m "$STAGE" > "$T/mb-drmready.out" 2>&1
	expect 1 $? "make-be.sh refuses a base whose rc.conf.local enables a service that loads a forbidden module"
	grep -q 'is still enabled and its required_modules loads amdgpu' "$T/mb-drmready.out" && ok "make-be.sh: the refusal names the service and the module" || no "make-be.sh: the refusal is not clear: $(tail -2 "$T/mb-drmready.out")"
	# with DOAS_USER the owner is the one doas names
	mkclone "$T/clone-owner2/root"
	env DOAS_USER=kitowner GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-owner2/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990108 -m "$STAGE" > "$T/mb-owner2.out" 2>&1
	expect 0 $? "make-be.sh builds the clone with the owner doas names"
	_o2=$(sed -n 's/^nvidia_native_tools_testboot_owner="\(.*\)"$/\1/p' "$T/clone-owner2/root/etc/rc.conf.d/nvidia_native_tools_testboot" 2> /dev/null)
	[ "$_o2" = kitowner ] && ok "make-be.sh: DOAS_USER is the recorded owner of the run directory" || no "make-be.sh: the recorded owner is '$_o2', DOAS_USER said kitowner: $(tail -2 "$T/mb-owner2.out")"
	# an owner name that starts with a dash would be read as an option by chown(8)
	mkclone "$T/clone-owner3/root"
	env DOAS_USER=-h GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-owner3/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990111 -m "$STAGE" > "$T/mb-owner3.out" 2>&1
	expect 2 $? "make-be.sh refuses an owner name that starts with a dash"
	grep -q 'starts with a dash' "$T/mb-owner3.out" && ok "make-be.sh: the refusal of a dash in the owner name says why" || no "make-be.sh: the refusal is not clear: $(head -2 "$T/mb-owner3.out")"
	# a number is not a user name, and 0 would bypass the root rule
	mkclone "$T/clone-owner4/root"
	env DOAS_USER=0 GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-owner4/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990112 -m "$STAGE" > "$T/mb-owner4.out" 2>&1
	expect 2 $? "make-be.sh refuses a number as the owner name"
	grep -q 'a number is not a user name' "$T/mb-owner4.out" && ok "make-be.sh: the refusal of a number as the owner says why" || no "make-be.sh: the refusal is not clear: $(head -2 "$T/mb-owner4.out")"
	# the owner must be a user of the boot environment: the one-shot gives the run to it with chown(8)
	mkclone "$T/clone-owner5/root"
	env DOAS_USER=nobodyhere GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-owner5/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990113 -m "$STAGE" > "$T/mb-owner5.out" 2>&1
	expect 1 $? "make-be.sh refuses an owner that is not a user of the boot environment"
	grep -q 'is not a user of this boot environment' "$T/mb-owner5.out" && ok "make-be.sh: the refusal of an unknown owner says why" || no "make-be.sh: the refusal is not clear: $(tail -2 "$T/mb-owner5.out")"
	# a service whose modules cannot be read is refused, not ignored
	mkclone "$T/clone-unknown/root"
	cat > "$T/clone-unknown/root/usr/local/etc/rc.d/drm_unknown" <<'EOF'
#!/bin/sh
name="drm_unknown"
rcvar="drm_unknown_enable"
required_modules="${drm_unknown_modules}"
EOF
	chmod 0755 "$T/clone-unknown/root/usr/local/etc/rc.d/drm_unknown"
	env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-unknown/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990114 -m "$STAGE" > "$T/mb-unknown.out" 2>&1
	expect 1 $? "make-be.sh refuses a base with a service whose required_modules cannot be read"
	grep -q 'drm_unknown has a required_modules entry that could not be read' "$T/mb-unknown.out" && ok "make-be.sh: the refusal names the service that cannot be read" || no "make-be.sh: the refusal is not clear: $(tail -2 "$T/mb-unknown.out")"
	# a base with /etc/rc.d/bluetooth is not refused: its enable state cannot be read (the script has no rcvar) but
	# the modules it loads are none of the drivers the kit refuses
	mkclone "$T/clone-bt/root"
	cat > "$T/clone-bt/root/usr/local/etc/rc.d/bluetooth" <<'EOF'
#!/bin/sh
# PROVIDE: bluetooth
# REQUIRE: DEVFS
required_modules="ng_bluetooth ng_hci ng_l2cap ng_btsocket"
EOF
	chmod 0755 "$T/clone-bt/root/usr/local/etc/rc.d/bluetooth"
	env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-bt/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990119 -m "$STAGE" > "$T/mb-bt.out" 2>&1
	expect 0 $? "make-be.sh builds a base with /etc/rc.d/bluetooth"
	grep -q 'bluetooth' "$T/mb-bt.out" && no "make-be.sh: a base with /etc/rc.d/bluetooth is refused: $(grep bluetooth "$T/mb-bt.out" | head -2)" || ok "make-be.sh: a base with /etc/rc.d/bluetooth is not refused"
	# the same service with a forbidden module in its list is refused: it cannot be turned off
	mkclone "$T/clone-btamd/root"
	cat > "$T/clone-btamd/root/usr/local/etc/rc.d/bt_amd" <<'EOF'
#!/bin/sh
# PROVIDE: bt_amd
required_modules="ng_bluetooth amdgpu ng_btsocket"
EOF
	chmod 0755 "$T/clone-btamd/root/usr/local/etc/rc.d/bt_amd"
	env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-btamd/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990120 -m "$STAGE" > "$T/mb-btamd.out" 2>&1
	expect 1 $? "make-be.sh refuses a base with a service whose enable state cannot be read and whose modules are forbidden"
	grep -q 'bt_amd has an enable state that cannot be read and its required_modules loads amdgpu' "$T/mb-btamd.out" && ok "make-be.sh: the refusal names the service and the module it loads" || no "make-be.sh: the refusal is not clear: $(tail -2 "$T/mb-btamd.out")"
	# a devd rule that starts a service which loads a driver by itself is refused: devd runs it when the device
	# appears, and the kit cannot make such a rule safe
	mkclone "$T/clone-devd/root"
	mkdir -p "$T/clone-devd/root/usr/local/etc/devd"
	cat > "$T/clone-devd/root/usr/local/etc/devd/drm-hotplug.conf" <<'EOF'
attach 100 {
	match "class" "0x03.*";
	match "vendor" "0x1002";
	action "/usr/sbin/service drm_ready quietstart &";
};
EOF
	env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-devd/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990117 -m "$STAGE" > "$T/mb-devd.out" 2>&1
	expect 1 $? "make-be.sh refuses a base with a devd rule that starts a service which loads a driver"
	grep -q 'the devd rule drm-hotplug.conf starts drm_ready' "$T/mb-devd.out" && ok "make-be.sh: the refusal names the devd rule and the service" || no "make-be.sh: the refusal is not clear: $(tail -2 "$T/mb-devd.out")"
	# the control: the same base without that rule is built, so the refusal is the rule and nothing else
	mkclone "$T/clone-devd2/root"
	env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-devd2/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990118 -m "$STAGE" > "$T/mb-devd2.out" 2>&1
	expect 0 $? "control: make-be.sh builds the same base without the devd rule"
	# the owner of the copy-out parent cannot be read: the refusal says so, and does not claim the owner is root
	mkdir -p "$T/stub-stat"
	printf '#!/bin/sh\nexit 1\n' > "$T/stub-stat/stat"; chmod 0755 "$T/stub-stat/stat"
	mkclone "$T/clone-owner6/root"
	env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-owner6/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 NVNT_TEST_PATH="$T/stub-stat" GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990116 -m "$STAGE" -o "$T/copyout-owner6/out" > "$T/mb-owner6.out" 2>&1
	expect 2 $? "make-be.sh refuses a copy-out whose parent cannot be read"
	grep -q 'could not be read' "$T/mb-owner6.out" && ok "make-be.sh: the refusal of an unreadable copy-out parent says so" || no "make-be.sh: the refusal is not clear: $(head -2 "$T/mb-owner6.out")"
	grep -q 'is root' "$T/mb-owner6.out" && no "make-be.sh: the refusal claims the parent is root although it could not be read" || ok "make-be.sh: the refusal does not claim the parent is root"
	# the hwprobe command must really be probe: another rc.conf file of the base may set it again
	mkclone "$T/clone-hwprobe/root"; printf 'cloudbsd_hwprobe_command="apply"\n' > "$T/clone-hwprobe/root/etc/rc.conf.local"
	env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-hwprobe/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990115 -m "$STAGE" > "$T/mb-hwprobe.out" 2>&1
	expect 1 $? "make-be.sh refuses a base whose rc.conf.local sets the hwprobe command back to apply"
	grep -q 'cloudbsd_hwprobe_command is' "$T/mb-hwprobe.out" && ok "make-be.sh: the refusal names the hwprobe command" || no "make-be.sh: the refusal is not clear: $(tail -2 "$T/mb-hwprobe.out")"
	sh "$KIT/make-be.sh" -h > "$T/help.out" 2>&1; grep -q 'NVNT_NO_GIT_CHECK (the work tree is installed)' "$T/help.out" && ok "make-be.sh -h prints the whole header" || no "make-be.sh -h is cut short"
	grep -q "logs/native-tools-testboot" "$R/etc/rc.conf.d/nvidia_native_tools_testboot" && grep -q "^nvidia_native_tools_testboot_copyout=\"$WORK/logs/native-tools-testboot\"" "$R/etc/rc.conf.d/nvidia_native_tools_testboot" && ok "make-be.sh: the copy-out is under GB10_WORK by default" || no "make-be.sh: copy-out $(grep copyout "$R/etc/rc.conf.d/nvidia_native_tools_testboot")"
	# the VRAM reserve (make-be.sh -R): written to rc.conf.d (the board default), checked by check-be.sh, malformed refused
	grep -q "^nvidia_native_tools_testboot_vram_reserve=\"$BOARD_VRAM_RESERVE_MAX_BYTES\"\$" "$R/etc/rc.conf.d/nvidia_native_tools_testboot" && ok "make-be.sh: the VRAM reserve is written to rc.conf.d (the board default)" || no "make-be.sh: no default VRAM reserve in rc.conf.d: $(cat "$R/etc/rc.conf.d/nvidia_native_tools_testboot")"
	grep -q 'RESERVE_BYTES' "$T/help.out" && ok "make-be.sh -h documents -R" || no "make-be.sh -h does not document -R"
	MB -D 20990105 -m "$STAGE" -R 12G > "$T/mb7.out" 2>&1; expect 2 $? "make-be.sh refuses a -R that is not a number of bytes"
	MB -D 20990106 -m "$STAGE" -V 268435456 -R 268435456 > "$T/mb8.out" 2>&1; expect 2 $? "make-be.sh refuses a -R that is not below -V (the boot would reject it)"
	grep -q 'must be below -V' "$T/mb8.out" && ok "make-be.sh: the -R refusal says -R must be below -V" || no "make-be.sh: -R refusal text: $(cat "$T/mb8.out")"
	MB -D 20990106 -m "$STAGE" -V 100 -R 100 > "$T/mb9.out" 2>&1; expect 2 $? "make-be.sh refuses -V 100 -R 100"
	MB -D 20990106 -m "$STAGE" -V 0 -R 268435456 --dry-run > "$T/mb10.out" 2>&1; _rc=$?
	if [ "$_rc" -ne 2 ] && ! grep -q 'must be below -V' "$T/mb10.out"; then ok "make-be.sh accepts any -R when -V is 0"; else no "make-be.sh refused -V 0 -R 268435456: $(cat "$T/mb10.out")"; fi
	grep -q '^ok   the board.s nominal VRAM, the largest VRAM reserve and the compute capability are set' "$T/cb.out" && ok "check-be.sh: the VRAM reserve variable is checked and set on the fake clone" || no "check-be.sh: no ok for the VRAM reserve on the fake clone"
	_rcf=$R/etc/rc.conf.d/nvidia_native_tools_testboot
	cp "$_rcf" "$T/rcconf.orig"; grep -v '_vram_reserve=' "$T/rcconf.orig" > "$_rcf"
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-noreserve.out" 2>&1
	grep -q '^FAIL the board.s nominal VRAM, VRAM reserve (make-be.sh -R)' "$T/cb-noreserve.out" && ok "check-be.sh: a clone without the VRAM reserve variable is a FAIL" || no "check-be.sh did not FAIL on a missing VRAM reserve"
	cp "$T/rcconf.orig" "$_rcf"
	printf '#!/bin/sh\nexit 1\n' > "$T/bectl-bad"; chmod 0755 "$T/bectl-bad"
	env GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl-bad" NVNT_MNT="$T/clone3/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/make-be.sh" -D 20990103 -m "$STAGE" > "$T/mb4.out" 2>&1
	expect 2 $? "make-be.sh stops when bectl list fails"
	grep -q 'bectl list failed' "$T/mb4.out" && ok "make-be.sh says bectl list failed" || no "make-be.sh: $(cat "$T/mb4.out" | head -2)"
	MB -D 20990101 -m "$STAGE" > "$T/mb3.out" 2>&1; expect 2 $? "make-be.sh refuses an existing BE name"
	MB -D 20990104 -m "$STAGE" -o "$WORK/logs/x/" > "$T/mb5.out" 2>&1; expect 2 $? "make-be.sh refuses a copy-out with a trailing /"
	MB -D 20990104 -m "$STAGE" -o "$WORK/logs/../x" > "$T/mb6.out" 2>&1; expect 2 $? "make-be.sh refuses a copy-out with a .. component"
	: > "$T/bectl.log"; mkclone "$T/clone4/root"
	env GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone4/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990105 -m "$STAGE" --activate > "$T/mb8.out" 2>&1
	_s=$?; [ "$_s" = 1 ] && ! grep -q 'bectl activate' "$T/bectl.log" && grep -q 'NOT armed' "$T/mb8.out" && ok "make-be.sh --activate arms nothing when check-be.sh fails" || no "make-be.sh --activate: exit $_s, $(grep activate "$T/bectl.log")"
	sh "$KIT/check-be.sh" -s > "$T/cb-s.out" 2>&1; grep -q -- '-s needs a value' "$T/cb-s.out" && ok "check-be.sh -s without a value says so" || no "check-be.sh -s: $(cat "$T/cb-s.out")"
	MB -D 20990104 -m "$STAGE" --bogus > "$T/mb7.out" 2>&1; [ "$(wc -l < "$T/mb7.out" | tr -d ' ')" = 1 ] && ok "make-be.sh: a usage error is one line" || no "make-be.sh: a usage error prints $(wc -l < "$T/mb7.out") lines"
	grep -q 'with -n 2' "$T/mb3.out" && ok "make-be.sh names the next free number" || no "make-be.sh: $(cat "$T/mb3.out")"
	# an nm that fails, an nm that lists nothing, and a copy-out under a boot environment root of any name are not passes
	mkdir -p "$T/nmstub"; printf '#!/bin/sh\nexit 1\n' > "$T/nmstub/nm"; chmod 0755 "$T/nmstub/nm"
	( PATH="$T/nmstub:$PATH"; guard_undef "$STAGE/nvidia.ko" > /dev/null ); expect 2 $? "guard_undef: an nm that fails is an error"
	printf '#!/bin/sh\nexit 0\n' > "$T/nmstub/nm"
	( PATH="$T/nmstub:$PATH"; guard_undef "$STAGE/nvidia.ko" > /dev/null ); expect 2 $? "guard_undef: an nm that lists no symbol is an error"
	guard_undef "$STAGE/nvidia.ko" > /dev/null; expect 0 $? "guard_undef: the staged nvidia.ko has no Linux symbol"
	_kd=$(dirname "$(sysctl -n kern.bootfile)"); LK=; for _m in "$_kd"/linuxkpi*.ko "$_kd"/lindebugfs.ko; do [ -f "$_m" ] && LK="$LK $_m"; done
	# A machine whose kernel directory has no LinuxKPI module (a jail, a build node) gets the reference set built from
	# the kernel source tree in use: the guards compare with what LinuxKPI defines, so they need it.
	if [ -z "$LK" ]; then
		echo "note: no LinuxKPI module beside the kernel ($_kd): building the reference set from ${SYSDIR:-/usr/src/sys}"
		LK=$(sh "$repo/scripts/build-lkpi-refs.sh" "${SYSDIR:-/usr/src/sys}" "$T/lkpi-refs") || { no "the LinuxKPI reference modules could not be built from ${SYSDIR:-/usr/src/sys}"; LK=; }
		LK=$(printf '%s' "$LK" | tr '\n' ' ')
		LK=" ${LK% }"
	fi
	_gk=$(guard_ko_native "$STAGE/nvidia.ko" "$T/kodep" $LK); expect_msg 0 $? "guard_ko_native: the staged nvidia.ko of main is native" "$_gk"
	_gk=$(guard_ko_native "$STAGE/nvidia-modeset.ko" "$T/kodep" $LK); expect_msg 0 $? "guard_ko_native: the staged nvidia-modeset.ko of main is native" "$_gk"
	guard_ko_native "$STAGE/nvidia.ko" "$T/kodep" > /dev/null; expect 2 $? "guard_ko_native: no LinuxKPI module to compare with is an error"
	guard_ko_native "$STAGE/nvidia.ko" "$T/elsewhere-dir" $LK > /dev/null; expect 2 $? "guard_ko_native: a scratch directory not ending in /kodep is refused"
	if [ -n "${NVNT_PHASE0_KO:-}" ]; then
		guard_ko_native "$NVNT_PHASE0_KO" "$T/kodep" $LK > /dev/null; expect 1 $? "guard_ko_native: the real phase-0 nvidia.ko control fails"
	else
		skip "guard_ko_native phase-0 module" NVNT_PHASE0_KO "the phase-0 nvidia.ko built with the Linuxulator"
	fi
	if [ -n "${NVNT_UVM_KO:-}" ]; then
		guard_ko_native "$NVNT_UVM_KO" "$T/kodep" $LK > /dev/null; expect 1 $? "guard_ko_native: the real nvidia-uvm.ko control fails"
	else
		skip "guard_ko_native uvm module" NVNT_UVM_KO "a nvidia-uvm.ko built with the Linuxulator"
	fi
	# Synthetic controls make the Linux-dependent cases testable without a historical module or a personal dataset.
	: > "$T/synthetic.ko"
	mkdir -p "$T/kldstub"
	cat > "$T/kldstub/kldxref" <<'EOF'
#!/bin/sh
printf '  module nvidia\n    depends on linux64elf.\n    depends on linux_common.\n'
EOF
	chmod 0755 "$T/kldstub/kldxref"
	( PATH="$T/kldstub:$PATH"; guard_ko_native "$T/synthetic.ko" "$T/kodep" $LK > "$T/synthetic-deps.out" ); expect 1 $? "guard_ko_native: a synthetic module with Linux dependencies fails"
	grep -q 'depends on linux64elf linux_common' "$T/synthetic-deps.out" && ok "guard_ko_native: the synthetic dependency plant is what fails" || no "guard_ko_native: the synthetic dependency plant did not fire"
	# a module calling into LinuxKPI by unprefixed names, with no MODULE_DEPEND on it, is caught by its imports
	_gk=$(guard_lkpi_imports "$STAGE/nvidia.ko" $LK); expect_msg 0 $? "guard_lkpi_imports: nvidia.ko of main imports nothing LinuxKPI defines" "$_gk"
	if [ -n "${NVNT_DRM_KO:-}" ]; then
		guard_lkpi_imports "$NVNT_DRM_KO" $LK > "$T/lki.out"; expect 1 $? "guard_lkpi_imports: the real nvidia-drm.ko control fails: $(cut -c1-90 "$T/lki.out")"
	else
		skip "guard_lkpi_imports drm module" NVNT_DRM_KO "a nvidia-drm.ko built with LinuxKPI"
	fi
	mkdir -p "$T/nmstub2"; printf '#!/bin/sh\ncase "$1" in -u) echo "                 U idr_alloc"; echo "                 U printf" ;; *) echo "0000000000001000 T idr_alloc" ;; esac\n' > "$T/nmstub2/nm"; chmod 0755 "$T/nmstub2/nm"
	( PATH="$T/nmstub2:$PATH"; guard_lkpi_imports /x /y > "$T/synthetic-import.out" ); expect 1 $? "guard_lkpi_imports: an unprefixed LinuxKPI import (idr_alloc) fails"
	grep -q 'idr_alloc' "$T/synthetic-import.out" && ok "guard_lkpi_imports: the failure names the planted idr_alloc import" || no "guard_lkpi_imports: the planted import did not fire: $(cat "$T/synthetic-import.out")"
	if [ -n "${NVNT_UVM_KO:-}" ]; then
		guard_undef "$NVNT_UVM_KO" > /dev/null; expect 1 $? "guard_undef: the real nvidia-uvm.ko control has Linux symbols"
	else
		skip "guard_undef uvm module" NVNT_UVM_KO "a nvidia-uvm.ko built with the Linuxulator"
	fi
	cat > "$T/kldstub/kldxref" <<'EOF'
#!/bin/sh
printf '  module nvidia_uvm\n    depends on kernel.\n'
EOF
	mkdir -p "$T/nmstub3"
	printf '#!/bin/sh\nprintf "                 U linux_synthetic\\n                 U printf\\n"\n' > "$T/nmstub3/nm"; chmod 0755 "$T/nmstub3/nm" "$T/kldstub/kldxref"
	( PATH="$T/kldstub:$T/nmstub3:$PATH"; guard_ko_native "$T/synthetic.ko" "$T/kodep" $LK > "$T/synthetic-native-undef.out" ); expect 1 $? "guard_ko_native: a synthetic module with an undefined Linux symbol fails"
	grep -q 'linux_synthetic' "$T/synthetic-native-undef.out" && ok "guard_ko_native: the failure names the planted linux_synthetic symbol" || no "guard_ko_native: the planted undefined symbol did not fire: $(cat "$T/synthetic-native-undef.out")"
	( PATH="$T/nmstub3:$PATH"; guard_undef "$T/synthetic.ko" > "$T/synthetic-undef.out" ); expect 1 $? "guard_undef: a synthetic undefined Linux symbol fails"
	grep -q 'linux_synthetic' "$T/synthetic-undef.out" && ok "guard_undef: the failure names the planted linux_synthetic symbol" || no "guard_undef: the planted undefined symbol did not fire: $(cat "$T/synthetic-undef.out")"
	guard_copyout_dataset /x zroot/bootenv/cloudbsd-rx7600 zroot/bootenv/cloudbsd-rx7600 > /dev/null; expect 1 $? "guard_copyout_dataset: under a boot environment root named bootenv fails"
	guard_copyout_dataset /x zroot/ROOT zroot/ROOT/cloudbsd-rx7600 > /dev/null; expect 1 $? "guard_copyout_dataset: the boot environment root itself fails"
	guard_copyout_dataset /x tank/ROOT/x zroot/ROOT/cloudbsd-rx7600 > /dev/null; expect 0 $? "guard_copyout_dataset: another pool's ROOT is not a boot environment"
	guard_copyout_dataset /x zroot/'home'/test zroot/ROOT/cloudbsd-rx7600 > /dev/null; expect 0 $? "guard_copyout_dataset: the home dataset passes"
	guard_copyout_dataset /x zroot/'home'/test - > /dev/null; expect 2 $? "guard_copyout_dataset: no bootfs is an error"
	guard_copyout_dataset /x tank/results - zroot/ROOT/cloudbsd-rx7600 > /dev/null; expect 0 $? "guard_copyout_dataset: a data pool without bootfs passes"
	guard_copyout_dataset /x tank/ROOT/a zroot/ROOT/b tank/ROOT/c > /dev/null; expect 1 $? "guard_copyout_dataset: under the boot environment root of a second pool fails"
	mkdir -p "$R/etc/rc.conf.d"; : > "$R/etc/rc.conf.d/linux"
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-ov.out" 2>&1
	grep -q '^FAIL etc/rc.conf.d/linux exists' "$T/cb-ov.out" && ! grep -q '^ok   no later rc.conf' "$T/cb-ov.out" && ok "check-be.sh: an rc.conf.d/linux override is a FAIL, with no ok after it" || no "check-be.sh: the rc.conf.d/linux override is not reported cleanly"
	rm -f "$R/etc/rc.conf.d/linux"
	printf 'linux_enable="YES"\n' >> "$R/etc/rc.conf"
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb2.out" 2>&1
	grep -q '^FAIL rc.conf: linux_enable' "$T/cb2.out" && ok "check-be.sh catches linux_enable=YES planted in the clone" || no "check-be.sh misses a planted linux_enable=YES"

	# (e2) the MT7925 rows (; Bluetooth): make-be.sh -B BTDIR and -w WIFIDIR stage and verify, check-be.sh verifies
	# the clone.  Fixtures only.  The Bluetooth module is a copy of the staged nvidia.ko (a native, LLD-linked module), the
	# firmware image is stand-in bytes.  The Wi-Fi modules are the mt76 set the Ampere Altra host built (mt76-ko; its GB10TEST build is
	# byte-identical to the GENERIC one, so no build stamp can tell them apart), checked against a fixture kernel.test of
	# real files: the kernel, linuxkpi.ko and linuxkpi_wlan.ko of the staged GB10TEST set.  The refusals are a corrupted
	# copy, a kernel directory without linuxkpi_wlan.ko and a module whose MODULE_DEPEND range on linuxkpi_wlan (2..2) the
	# exported version 1 does not satisfy (depend_range.py edits the range in a scratch copy's metadata).
	. "$KIT/guard.sh"
	# guard_kld_needs reads a dependency range written "(min,max)" and one written "(min..max)": both give the two numbers
	printf '/x/dep.ko\n  depends on linuxkpi_wlan.1 (2..2)\n  depends on mt76_core.1 (1,3)\n  depends on kernel.1600033 (1600033..1699999)\n' > "$T/needs.in"
	_gn=$(guard_kld_needs "$T/needs.in" | tr '\n' ';')
	[ "$_gn" = "dep.ko kernel 1600033 1699999;dep.ko linuxkpi_wlan 2 2;dep.ko mt76_core 1 3;" ] && ok "guard_kld_needs: a range written (2..2) and one written (1,3) give minimum and maximum" || no "guard_kld_needs: the ranges read as: $_gn"
	# guard_drv_load_sites says clean for the real rc script and for nothing else that does not define both rows
	[ "$(guard_drv_load_sites "$KIT/nvidia_native_tools_testboot")" = clean ] && ok "guard_drv_load_sites: the real rc script is clean" || no "guard_drv_load_sites: the real rc script gives: $(guard_drv_load_sites "$KIT/nvidia_native_tools_testboot")"
	printf 'foo()\n{\n\t:\n}\n' > "$T/sites.rc"
	[ "$(guard_drv_load_sites "$T/sites.rc")" != clean ] && ok "guard_drv_load_sites: a script without the two rows is not clean" || no "guard_drv_load_sites: a script without the two rows is called clean"
	MT76=${NVNT_MT76:-}
	KSRC=${NVNT_KERNEL_TEST:-}
	_bt=$T/btdir; rm -rf "$_bt"; mkdir -p "$_bt"
	cp "$STAGE/nvidia.ko" "$_bt/ng_ubt.ko"; printf 'stand-in MT7925 Bluetooth firmware\n' > "$_bt/$GUARD_BT_FW_NAME"
	bt_list() { ( cd "$1" && for _f in ng_ubt.ko "$GUARD_BT_FW_NAME"; do printf 'SHA256 (%s) = %s\n' "$_f" "$(sha256 -q "$_f")"; done ) > "$1/SHA256.txt"; }
	bt_list "$_bt"
	cat > "$T/depend_range.py" <<'PY'
# depend_range.py <in.ko> <out.ko> <dependency> <min> <max>: a copy of a module with the version range of one MODULE_DEPEND
# changed (the struct mod_depend its modmetadata entry points at; aarch64 RELATIVE relocations resolved)
import struct, sys
src, dst, dep, lo, hi = sys.argv[1], sys.argv[2], sys.argv[3].encode(), int(sys.argv[4]), int(sys.argv[5])
b = bytearray(open(src, "rb").read())
assert b[:4] == b"\x7fELF" and b[4] == 2 and b[5] == 1, "ELF64 LE only"
shoff, = struct.unpack_from("<Q", b, 0x28); shentsize, shnum, shstrndx = struct.unpack_from("<HHH", b, 0x3a)
secs = [struct.unpack_from("<IIQQQQIIQQ", b, shoff + i * shentsize) for i in range(shnum)]
strtab = secs[shstrndx][4]
name = lambda s: b[strtab + s[0]:b.index(b"\0", strtab + s[0])].decode()
def off(addr):
    for s in secs:
        if s[1] != 8 and s[3] <= addr < s[3] + s[5]:
            return s[4] + addr - s[3]
    raise ValueError(hex(addr))
rel = {}
for s in secs:
    if s[1] == 4:
        for k in range(s[5] // 24):
            r_off, r_info, r_add = struct.unpack_from("<QQq", b, s[4] + k * 24)
            if r_info & 0xffffffff == 1027:
                rel[r_off] = r_add
ptr = lambda a: rel.get(a, struct.unpack_from("<Q", b, off(a))[0])
meta = [s for s in secs if name(s) == "set_modmetadata_set"][0]
hit = 0
for a in range(meta[3], meta[3] + meta[5], 8):
    md = ptr(a)
    if struct.unpack_from("<ii", b, off(md))[1] != 1:
        continue
    s = off(ptr(md + 16))
    if bytes(b[s:b.index(b"\0", s)]) == dep:
        struct.pack_into("<iii", b, off(ptr(md + 8)), lo, lo, hi); hit += 1
assert hit, "no MODULE_DEPEND on %s" % dep.decode()
open(dst, "wb").write(b)
PY
	wifi_sums() { ( cd "$1" && for _f in $GUARD_WIFI_KOS; do printf '%s  %s\n' "$(sha256 -q "$_f")" "$_f"; done ) > "$1/$GUARD_WIFI_SUMS"; }
	_wf=$T/wifidir
	mk_wifi() { rm -rf "$_wf"; mkdir -p "$_wf"; cp "$MT76/mt76_core.ko" "$MT76/if_mt7925.ko" "$_wf/"; wifi_sums "$_wf"; }
	_wk=$T/wkernel
	mk_kernel() {	# mk_kernel <file>...: the fixture kernel.test with these files of the GB10TEST set, and its list
		rm -rf "$_wk"; mkdir -p "$_wk"; for _f in "$@"; do cp "$KSRC/$_f" "$_wk/"; done
		for _f in "$@"; do printf 'SHA256 (./kernel/%s) = %s\n' "$_f" "$(sha256 -q "$_wk/$_f")"; done > "$T/wkernel.sha"
	}
	fw_clone() {	# fw_clone <clone root>: the firmware of pkg wifi-firmware-mt76-kmod-mt7925 in the base
		mkdir -p "$1$GUARD_WIFI_FW_DIR"; for _f in $GUARD_WIFI_FW_FILES; do printf 'stand-in %s\n' "$_f" > "$1$GUARD_WIFI_FW_DIR/$_f"; done
	}
	MBD() {	# MBD <clone root> <make-be options>
		_mr=$1; shift
		env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$_mr" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" \
		    sh "$KIT/make-be.sh" -D 20990301 -m "$STAGE" -o "$WORK/logs/native-tools-testboot" "$@"
	}
	CBD() {	# CBD <clone root> <check-be options>
		_cr=$1; shift
		env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$_cr" -U -s "$SHAFILE" "$@"
	}
	if [ -z "$MT76" ] || [ -z "$KSRC" ]; then
		skip wifi-staging "NVNT_MT76 or NVNT_KERNEL_TEST" "the directory of the mt76 modules and the one of the GB10TEST kernel set; the Wi-Fi staging and its driver row are not tested without them"
	elif [ ! -f "$MT76/if_mt7925.ko" ] || [ ! -f "$MT76/mt76_core.ko" ] || [ ! -f "$KSRC/kernel" ] || [ ! -f "$KSRC/linuxkpi_wlan.ko" ]; then
		no "the mt76 modules ($MT76) or the GB10TEST kernel set ($KSRC) are missing: the Wi-Fi staging cannot be tested; set NVNT_MT76 and NVNT_KERNEL_TEST"
	else
		# Bluetooth: the good stage is built and installed as bt/, and the module is blocked in devmatch
		mkclone "$T/clone-bt/root"
		MBD "$T/clone-bt/root" -B "$_bt" > "$T/mb-bt.out" 2>&1; expect_msg 0 $? "make-be.sh -B: a native Bluetooth stage is built" "$(tail -c 300 "$T/mb-bt.out")"
		_cbt=$T/clone-bt/root/boot/modules.nvnative-test/bt
		[ -f "$_cbt/ng_ubt.ko" ] && [ -f "$_cbt/$GUARD_BT_FW_NAME" ] && cmp -s "$_cbt/SHA256.txt" "$_bt/SHA256.txt" && ok "make-be.sh -B: the module, the firmware image and the list are in bt/" || no "make-be.sh -B: bt/ is not the stage: $(ls "$_cbt" 2>&1 | tr '\n' ' ')"
		sysrc -f "$T/clone-bt/root/etc/rc.conf" -n devmatch_blocklist | tr ' ' '\n' | grep -qx ng_ubt && ok "make-be.sh -B: devmatch is told not to load the stock ng_ubt" || no "make-be.sh -B: ng_ubt is not in the clone's devmatch_blocklist"
		_rcdb=$T/clone-bt/root/etc/rc.conf.d/nvidia_native_tools_testboot
		grep -qx 'nvidia_native_tools_testboot_bt="YES"' "$_rcdb" && ! grep -q '^nvidia_native_tools_testboot_wifi=' "$_rcdb" && ok "make-be.sh -B: rc.conf.d plans bt-mt7925 and not wifi-mt7925" || no "make-be.sh -B: rc.conf.d switches: $(grep -E '_(bt|wifi)=' "$_rcdb" | tr '\n' ' ')"
		! grep -Eq '^nvidia_native_tools_testboot_(bt|wifi)=' "$R/etc/rc.conf.d/nvidia_native_tools_testboot" && ok "make-be.sh without -B and -w plans neither driver row (no switch in rc.conf.d)" || no "make-be.sh without -B and -w wrote a driver switch"
		CBD "$T/clone-bt/root" > "$T/cb-bt.out" 2>&1
		grep -q '^ok   bt/: ' "$T/cb-bt.out" && ! grep -q '^FAIL .*bt/' "$T/cb-bt.out" && ! grep -q '^FAIL other files are staged' "$T/cb-bt.out" && ok "check-be.sh: the Bluetooth stage of the clone passes" || no "check-be.sh: the Bluetooth stage: $(grep -E '^FAIL|bt/' "$T/cb-bt.out" | head -4 | tr '\n' ';')"
		chmod u+w "$_cbt/ng_ubt.ko"; printf 'x' >> "$_cbt/ng_ubt.ko"
		CBD "$T/clone-bt/root" > "$T/cb-bt2.out" 2>&1
		grep -q '^FAIL bt/: .*differs' "$T/cb-bt2.out" && ok "check-be.sh: a changed Bluetooth module in the clone fails" || no "check-be.sh: a changed bt/ng_ubt.ko did not fail: $(grep 'bt/' "$T/cb-bt2.out" | head -2)"
		grep -v '^nvidia_native_tools_testboot_bt=' "$_rcdb" > "$T/rcdb.n"; cat "$T/rcdb.n" > "$_rcdb"
		CBD "$T/clone-bt/root" > "$T/cb-bt3.out" 2>&1
		grep -q '^FAIL bt: .*nvidia_native_tools_testboot_bt' "$T/cb-bt3.out" && ok "check-be.sh: a staged bt/ that rc.conf.d does not plan fails" || no "check-be.sh: bt/ without its switch did not fail: $(grep -E 'bt[:/]' "$T/cb-bt3.out" | head -2)"
		# refusals: a bad hash, a module that is not native (if_mt7925.ko depends on LinuxKPI), no firmware image
		cp -R "$_bt" "$T/bt-badhash"; printf 'x' >> "$T/bt-badhash/ng_ubt.ko"
		mkclone "$T/clone-btr/root"; MBD "$T/clone-btr/root" -B "$T/bt-badhash" > "$T/mb-btr.out" 2>&1; _s=$?
		[ "$_s" != 0 ] && grep -q 'ng_ubt.ko differs from the list' "$T/mb-btr.out" && ! grep -q '^+ bectl create' "$T/mb-btr.out" && ok "make-be.sh -B: a module that is not its hash is refused before the clone" || no "make-be.sh -B bad hash: exit $_s: $(tail -c 200 "$T/mb-btr.out")"
		rm -rf "$T/bt-linux"; cp -R "$_bt" "$T/bt-linux"; cp "$MT76/if_mt7925.ko" "$T/bt-linux/ng_ubt.ko"; bt_list "$T/bt-linux"
		mkclone "$T/clone-btr/root"; MBD "$T/clone-btr/root" -B "$T/bt-linux" > "$T/mb-btr.out" 2>&1; _s=$?
		[ "$_s" != 0 ] && grep -q 'ng_ubt.ko depends on linuxkpi.*not a FreeBSD-native module' "$T/mb-btr.out" && ok "make-be.sh -B: a module that depends on LinuxKPI (a non-native ELF) is refused" || no "make-be.sh -B non-native: exit $_s: $(tail -c 200 "$T/mb-btr.out")"
		rm -rf "$T/bt-nofw"; mkdir "$T/bt-nofw"; cp "$_bt/ng_ubt.ko" "$T/bt-nofw/"; ( cd "$T/bt-nofw" && printf 'SHA256 (ng_ubt.ko) = %s\n' "$(sha256 -q ng_ubt.ko)" > SHA256.txt )
		mkclone "$T/clone-btr/root"; MBD "$T/clone-btr/root" -B "$T/bt-nofw" > "$T/mb-btr.out" 2>&1; _s=$?
		[ "$_s" != 0 ] && grep -q "does not list $GUARD_BT_FW_NAME" "$T/mb-btr.out" && ok "make-be.sh -B: a stage without the firmware image is refused" || no "make-be.sh -B no firmware: exit $_s: $(tail -c 200 "$T/mb-btr.out")"
		# a stage whose only module is some other native module is no stage: ng_ubt.ko is required
		rm -rf "$T/bt-foo"; mkdir "$T/bt-foo"; cp "$STAGE/nvidia.ko" "$T/bt-foo/foo.ko"; cp "$_bt/$GUARD_BT_FW_NAME" "$T/bt-foo/"
		( cd "$T/bt-foo" && for _f in foo.ko "$GUARD_BT_FW_NAME"; do printf 'SHA256 (%s) = %s\n' "$_f" "$(sha256 -q "$_f")"; done > SHA256.txt )
		mkclone "$T/clone-btr/root"; MBD "$T/clone-btr/root" -B "$T/bt-foo" > "$T/mb-btr.out" 2>&1; _s=$?
		[ "$_s" != 0 ] && grep -q 'ng_ubt.ko' "$T/mb-btr.out" && ! grep -q '^+ bectl create' "$T/mb-btr.out" && ok "make-be.sh -B: a stage without ng_ubt.ko (another native module only) is refused" || no "make-be.sh -B without ng_ubt.ko: exit $_s: $(tail -c 200 "$T/mb-btr.out")"
		# Wi-Fi refusals, each before the clone exists
		mk_wifi; mk_kernel kernel linuxkpi.ko linuxkpi_wlan.ko
		chmod u+w "$_wf/if_mt7925.ko"; printf 'x' >> "$_wf/if_mt7925.ko"
		mkclone "$T/clone-wr/root"; fw_clone "$T/clone-wr/root"
		MBD "$T/clone-wr/root" -k "$_wk" -H "$T/wkernel.sha" -w "$_wf" > "$T/mb-wr.out" 2>&1; _s=$?
		[ "$_s" != 0 ] && grep -q 'if_mt7925.ko differs from SHA256SUMS' "$T/mb-wr.out" && ! grep -q '^+ bectl create' "$T/mb-wr.out" && ok "make-be.sh -w: a corrupted module (not its SHA256SUMS line) is refused before the clone" || no "make-be.sh -w bad hash: exit $_s: $(tail -c 200 "$T/mb-wr.out")"
		mk_wifi; mk_kernel kernel linuxkpi.ko
		mkclone "$T/clone-wr/root"; fw_clone "$T/clone-wr/root"
		MBD "$T/clone-wr/root" -k "$_wk" -H "$T/wkernel.sha" -w "$_wf" > "$T/mb-wr.out" 2>&1; _s=$?
		[ "$_s" != 0 ] && grep -q 'if_mt7925.ko depends on linuxkpi_wlan, which neither .* nor the stage exports' "$T/mb-wr.out" && ok "make-be.sh -w: a dependency missing from kernel.test (linuxkpi_wlan) is refused" || no "make-be.sh -w missing dependency: exit $_s: $(tail -c 300 "$T/mb-wr.out")"
		mk_wifi; mk_kernel kernel linuxkpi.ko linuxkpi_wlan.ko
		/usr/local/bin/python3 -I "$T/depend_range.py" "$MT76/if_mt7925.ko" "$_wf/if_mt7925.ko" linuxkpi_wlan 2 2 && wifi_sums "$_wf"
		mkclone "$T/clone-wr/root"; fw_clone "$T/clone-wr/root"
		MBD "$T/clone-wr/root" -k "$_wk" -H "$T/wkernel.sha" -w "$_wf" > "$T/mb-wr.out" 2>&1; _s=$?
		[ "$_s" != 0 ] && grep -q 'if_mt7925.ko depends on linuxkpi_wlan version 2 to 2, and 1 is what is exported' "$T/mb-wr.out" && ok "make-be.sh -w: a MODULE_DEPEND range kernel.test's linuxkpi_wlan does not satisfy is refused" || no "make-be.sh -w version range: exit $_s: $(tail -c 300 "$T/mb-wr.out")"
		mk_wifi
		mkclone "$T/clone-wr/root"; fw_clone "$T/clone-wr/root"
		MBD "$T/clone-wr/root" -w "$_wf" > "$T/mb-wr.out" 2>&1; _s=$?
		[ "$_s" != 0 ] && grep -q -- '-w needs -k' "$T/mb-wr.out" && ok "make-be.sh -w: without a staged kernel.test (-k) the Wi-Fi stage is refused" || no "make-be.sh -w without -k: exit $_s: $(tail -c 200 "$T/mb-wr.out")"
		mkclone "$T/clone-wr/root"
		MBD "$T/clone-wr/root" -k "$_wk" -H "$T/wkernel.sha" -w "$_wf" > "$T/mb-wr.out" 2>&1; _s=$?
		[ "$_s" != 0 ] && grep -q "no $GUARD_WIFI_FW_DIR/WIFI_" "$T/mb-wr.out" && ok "make-be.sh -w: a base without the mt7925 Wi-Fi firmware is refused" || no "make-be.sh -w no firmware: exit $_s: $(tail -c 200 "$T/mb-wr.out")"
		# the positive control: the same modules against the full fixture kernel.test, and Bluetooth with them
		mkclone "$T/clone-w/root"; fw_clone "$T/clone-w/root"
		MBD "$T/clone-w/root" -k "$_wk" -H "$T/wkernel.sha" -w "$_wf" -B "$_bt" > "$T/mb-w.out" 2>&1; expect_msg 0 $? "make-be.sh -w -B: modules whose dependencies kernel.test satisfies are built" "$(tail -c 300 "$T/mb-w.out")"
		_cwf=$T/clone-w/root/boot/modules.nvnative-test/wifi
		[ -f "$_cwf/if_mt7925.ko" ] && [ -f "$_cwf/mt76_core.ko" ] && cmp -s "$_cwf/$GUARD_WIFI_SUMS" "$_wf/$GUARD_WIFI_SUMS" && ok "make-be.sh -w: the modules and their list are in wifi/" || no "make-be.sh -w: wifi/ is $(ls "$_cwf" 2>&1 | tr '\n' ' ')"
		sysrc -f "$T/clone-w/root/etc/rc.conf" -n devmatch_blocklist | tr ' ' '\n' | grep -qx if_mt7925 && ok "make-be.sh -w: devmatch is told not to load if_mt7925 by itself" || no "make-be.sh -w: if_mt7925 is not in the clone's devmatch_blocklist"
		CBD "$T/clone-w/root" -H "$T/wkernel.sha" > "$T/cb-w.out" 2>&1
		grep -q '^ok   wifi/: ' "$T/cb-w.out" && grep -q '^ok   bt/: ' "$T/cb-w.out" && ! grep -Eq '^FAIL .*(wifi|bt)/|^FAIL other files are staged|^FAIL order: ' "$T/cb-w.out" && ok "check-be.sh: the Wi-Fi and Bluetooth stages of the clone pass" || no "check-be.sh: the driver stages: $(grep -E '^FAIL' "$T/cb-w.out" | head -4 | tr '\n' ';')"
		grep -qx 'nvidia_native_tools_testboot_wifi="YES"' "$T/clone-w/root/etc/rc.conf.d/nvidia_native_tools_testboot" && ok "make-be.sh -w: rc.conf.d plans wifi-mt7925" || no "make-be.sh -w: no wifi switch in rc.conf.d"
		grep -q '^ok   order: env-after .* before bt-mt7925 .* before wifi-mt7925 .* before done' "$T/cb-w.out" && ok "check-be.sh: the driver rows come after env-after, Wi-Fi last" || no "check-be.sh: no order check of the driver rows: $(grep 'order' "$T/cb-w.out" | tr '\n' ';')"
		# the order check includes env-after-delta: a clone whose rc script records it after wifi-mt7925 fails
		rm -rf "$T/clone-wo"; mkdir -p "$T/clone-wo"; cp -R "$T/clone-w/root" "$T/clone-wo/root"
		_orc=$T/clone-wo/root/usr/local/etc/rc.d/nvidia_native_tools_testboot; chmod u+w "$_orc"
		sed -e 's/[[:space:]]*# check-be: env-after-delta.*$//' -e 's/^\(.*# check-be: wifi-row\)$/\1\n\t: # check-be: env-after-delta/' "$_orc" > "$_orc.n" && cat "$_orc.n" > "$_orc"; rm -f "$_orc.n"
		grep -c 'check-be: env-after-delta' "$_orc" | grep -qx 1 || no "control: the mutant rc script has no moved env-after-delta marker"
		CBD "$T/clone-wo/root" -H "$T/wkernel.sha" > "$T/cb-wo.out" 2>&1
		grep -q '^FAIL order: ' "$T/cb-wo.out" && ok "check-be.sh: env-after-delta recorded after wifi-mt7925 fails the order check" || no "check-be.sh: the order check ignores env-after-delta: $(grep 'order' "$T/cb-wo.out" | tr '\n' ';')"
		# drv_load belongs to bt_row and wifi_row: a call anywhere else (a LinuxKPI load before the native rows) fails the clone
		rm -rf "$T/clone-wd"; mkdir -p "$T/clone-wd"; cp -R "$T/clone-w/root" "$T/clone-wd/root"
		_orc=$T/clone-wd/root/usr/local/etc/rc.d/nvidia_native_tools_testboot; chmod u+w "$_orc"
		sed -e '/# check-be: env-after (the next line)/i\
	drv_load x linuxkpi_wlan' "$_orc" > "$_orc.n" && cat "$_orc.n" > "$_orc"; rm -f "$_orc.n"
		grep -q '^	drv_load x linuxkpi_wlan$' "$_orc" || no "control: the mutant rc script has no planted drv_load"
		CBD "$T/clone-wd/root" -H "$T/wkernel.sha" > "$T/cb-wd.out" 2>&1
		grep -q '^FAIL .*drv_load' "$T/cb-wd.out" && ok "check-be.sh: a drv_load outside bt_row and wifi_row fails the clone" || no "check-be.sh: a planted drv_load before env-after passes: $(grep -c '^ok' "$T/cb-wd.out") ok lines, FAIL lines: $(grep '^FAIL' "$T/cb-wd.out" | head -2 | tr '\n' ';')"
		# the same call inside a function written on one line, right after wifi_row, is not taken for wifi_row's
		rm -rf "$T/clone-wl"; mkdir -p "$T/clone-wl"; cp -R "$T/clone-w/root" "$T/clone-wl/root"
		_orc=$T/clone-wl/root/usr/local/etc/rc.d/nvidia_native_tools_testboot; chmod u+w "$_orc"
		sed -e '/^# --- end of the MT7925 rows/i\
late() { drv_load x linuxkpi_wlan; }' "$_orc" > "$_orc.n" && cat "$_orc.n" > "$_orc"; rm -f "$_orc.n"
		grep -q '^late() { drv_load x linuxkpi_wlan; }$' "$_orc" || no "control: the mutant rc script has no planted one-line function"
		CBD "$T/clone-wl/root" -H "$T/wkernel.sha" > "$T/cb-wl.out" 2>&1
		grep -q '^FAIL .*drv_load.*call outside bt_row and wifi_row' "$T/cb-wl.out" && ok "check-be.sh: a drv_load in a one-line function after wifi_row fails the clone" || no "check-be.sh: a drv_load in a one-line function passes: $(grep -E 'drv_load' "$T/cb-wl.out" | head -2 | tr '\n' ';')"
		# and so are a bare call after wifi_row's closing brace, and a call after a one-line function of an allowed name
		for _m in 'drv_load x linuxkpi_wlan' 'bt_row() { :; }; drv_load x linuxkpi_wlan'; do
			rm -rf "$T/clone-wm"; mkdir -p "$T/clone-wm"; cp -R "$T/clone-w/root" "$T/clone-wm/root"
			_orc=$T/clone-wm/root/usr/local/etc/rc.d/nvidia_native_tools_testboot; chmod u+w "$_orc"
			awk -v m="$_m" '/^# --- end of the MT7925 rows/ { print m } { print }' "$_orc" > "$_orc.n" && cat "$_orc.n" > "$_orc"; rm -f "$_orc.n"
			CBD "$T/clone-wm/root" -H "$T/wkernel.sha" > "$T/cb-wm.out" 2>&1
			grep -q '^FAIL .*drv_load.*call outside bt_row and wifi_row' "$T/cb-wm.out" && ok "check-be.sh: a drv_load at top level after wifi_row fails the clone ($_m)" || no "check-be.sh: a planted top-level drv_load passes ($_m): $(grep -E 'drv_load' "$T/cb-wm.out" | head -2 | tr '\n' ';')"
		done
		# the check does not depend on the layout: a call after the closing brace of wifi_row on its line, a closing brace that is
		# indented and a definition that is indented are each refused (a layout the check cannot classify fails, it is never passed)
		for _t in 'brace-call' 'indent-brace' 'indent-brace-stray' 'indent-def' 'brace-comment'; do
			rm -rf "$T/clone-wm"; mkdir -p "$T/clone-wm"; cp -R "$T/clone-w/root" "$T/clone-wm/root"
			_orc=$T/clone-wm/root/usr/local/etc/rc.d/nvidia_native_tools_testboot; chmod u+w "$_orc"
			case $_t in
			brace-call) _want='definition starts before the closing brace of wifi_row()' _aw='/^wifi_row\(\)$/ { w = 1 } w && /^}$/ { print "}; drv_load x linuxkpi_wlan"; w = 0; next } { print }' ;;
			indent-brace) _want='definition starts before the closing brace of wifi_row()' _aw='/^wifi_row\(\)$/ { w = 1 } w && /^}$/ { print "\t}"; print "drv_load x linuxkpi_wlan"; w = 0; next } { print }' ;;
			indent-brace-stray) _want='an indented closing brace inside wifi_row()' _aw='/^wifi_row\(\)$/ { w = 1 } w && /^}$/ { print "\t}"; print "drv_load x linuxkpi_wlan"; print "}"; w = 0; next } { print }' ;;
			indent-def) _want='wifi_row() is defined 0 times' _aw='/^wifi_row\(\)$/ { print "  wifi_row()"; next } { print }' ;;
			brace-comment) _want='definition starts before the closing brace of wifi_row()' _aw='/^wifi_row\(\)$/ { w = 1 } w && /^}$/ { print "} # drv_load x linuxkpi_wlan"; print "drv_load y linuxkpi_wlan"; w = 0; next } { print }' ;;
			esac
			awk "$_aw" "$_orc" > "$_orc.n" && cat "$_orc.n" > "$_orc"; rm -f "$_orc.n"
			CBD "$T/clone-wm/root" -H "$T/wkernel.sha" > "$T/cb-wm.out" 2>&1
			grep -q "^FAIL drv_load layout or call outside bt_row and wifi_row (line, what): .*$_want" "$T/cb-wm.out" && ok "check-be.sh: a drv_load layout of kind $_t fails the clone" || no "check-be.sh: a drv_load layout of kind $_t passes: $(grep -E 'drv_load' "$T/cb-wm.out" | head -2 | tr '\n' ';')"
		done
		grep -q '^ok   .*drv_load' "$T/cb-w.out" && ok "check-be.sh: the real rc script calls drv_load only in bt_row and wifi_row" || no "check-be.sh: no drv_load ok line for the real rc script: $(grep drv_load "$T/cb-w.out" | head -2)"
		_kwl=$T/clone-w/root/boot/kernel.test/linuxkpi_wlan.ko; cp "$_kwl" "$T/lkpi-wlan.keep"; chmod u+w "$T/clone-w/root/boot/kernel.test"; rm -f "$_kwl"
		CBD "$T/clone-w/root" -H "$T/wkernel.sha" > "$T/cb-w2.out" 2>&1
		grep -q '^FAIL wifi/: .*depends on linuxkpi_wlan, which neither' "$T/cb-w2.out" && ok "check-be.sh: a clone whose kernel.test lacks linuxkpi_wlan fails the Wi-Fi stage" || no "check-be.sh: a kernel.test without linuxkpi_wlan did not fail the Wi-Fi stage: $(grep 'wifi/' "$T/cb-w2.out" | head -2)"
		cp "$T/lkpi-wlan.keep" "$_kwl"
		rm "$T/clone-w/root$GUARD_WIFI_FW_DIR/WIFI_RAM_CODE_MT7925_1_1.bin"
		CBD "$T/clone-w/root" -H "$T/wkernel.sha" > "$T/cb-w3.out" 2>&1
		grep -q '^FAIL wifi: .*WIFI_RAM_CODE_MT7925_1_1.bin' "$T/cb-w3.out" && ok "check-be.sh: a clone without the Wi-Fi firmware fails" || no "check-be.sh: a missing Wi-Fi firmware did not fail: $(grep -i 'firmware' "$T/cb-w3.out" | head -2)"
		# without -B and -w nothing of either is required, and check-be says so
		grep -q '^ok   bt/ is not staged' "$T/cb-gb.out" && grep -q '^ok   wifi/ is not staged' "$T/cb-gb.out" && ok "check-be.sh: a clone without -B and -w passes without the driver stages" || no "check-be.sh: a clone without driver stages: $(grep -E 'bt/|wifi/' "$T/cb-gb.out" | head -2 | tr '\n' ';')"
	fi

	# (f) the rc one-shot, foreground, stubbed system commands
	S=$T/stubs; mkdir -p "$S" "$T/dev" "$T/kitroot/static-rows" "$T/mods" "$T/copyout"
	ln -s /dev/null "$T/dev/nvidia1"; ln -s /dev/null "$T/dev/nvidiactl"; ln -s /dev/null "$T/dev/nvidia-modeset"
	for _f in nvidia.ko nvidia-modeset.ko nvidia_gsp_ga10x_fw.ko nvrm-info libnvrm.so.1 mem_probe chan_probe launch_probe; do cp "$STAGE/$_f" "$T/mods/"; done
	cp "$SHAFILE" "$T/kitroot/SHA256.txt"
	for _f in boot-safety.sh guard.sh summarize.py gpu-detect.sh; do cp "$KIT/$_f" "$T/kitroot/"; done
	mkdir -p "$T/kitroot/repo"; ( cd "$repo" && tar -cf - tests/libnvrm SOURCES lib/libnvrm/schema ) | tar -xf - -C "$T/kitroot/repo"
	cp "$R"/usr/local/share/nvidia-native-tools-test/static-rows/* "$T/kitroot/static-rows/"
	echo > "$T/loaded"
	cat > "$S/kldstat" <<EOF
#!/bin/sh
case "\$*" in
"-q -m nvidia") grep -qx nvidia "$T/loaded" ;;
"-q -n nvidia_gsp_ga10x_fw") grep -qx nvidia_gsp_ga10x_fw "$T/loaded" ;;
-v)
	echo "Id Refs Address                Size Name"
	echo " 1  164 0xffff000000000000  1594e28 kernel (/boot/kernel/kernel)"
	_i=2; for _m in \$(cat "$T/loaded"); do echo " \$_i    1 0xffff0005ce600000   993000 \$_m.ko (/x/\$_m.ko)"; _i=\$((_i + 1)); done ;;
*) exit 0 ;;
esac
EOF
	cat > "$S/kldload" <<EOF
#!/bin/sh
_b=\${1##*/}; echo "\${_b%.ko}" >> "$T/loaded"
EOF
	cat > "$S/sysctl" <<'EOF'
#!/bin/sh
case "$*" in
"compat.linux") echo "sysctl: unknown oid 'compat.linux'" >&2; exit 1 ;;
"-n kern.panic_reboot_wait_time debug.debugger_on_panic debug.trace_on_panic kern.powercycle_on_panic") printf '5\n0\n1\n1\n' ;;
"-n dev.nvidia.1.%parent") echo vgapci1 ;;
"-n dev.vgapci.1.%location") echo "slot=1 function=0 dbsf=pci13:1:0:0" ;;
"-n kern.bootfile") echo /boot/kernel/kernel ;;
*) exit 0 ;;
esac
EOF
	cat > "$S/pciconf" <<'EOF'
#!/bin/sh
case "$*" in
-l) printf 'vgapci0@pci12:3:0:0:\tclass=0x030000 rev=0xc7 hdr=0x00 vendor=0x1002 device=0x7480 subvendor=0x1849 subdevice=0x5313\nvgapci1@pci13:1:0:0:\tclass=0x030000 rev=0xa1 hdr=0x00 vendor=0x10de device=0x2d04 subvendor=0x1462 subdevice=0x5351\nvgapci2@pci14:1:0:0:\tclass=0x030000 rev=0x52 hdr=0x00 vendor=0x1a03 device=0x2000 subvendor=0x1a03 subdevice=0x2000\n' ;;
"-l vgapci1") printf 'vgapci1@pci13:1:0:0:\tclass=0x030000 rev=0xa1 hdr=0x00 vendor=0x10de device=0x2d04 subvendor=0x1462 subdevice=0x5351\n' ;;
*) exit 0 ;;
esac
EOF
	cat > "$S/dmesg" <<'EOF'
#!/bin/sh
echo "dmesg stub"
# The marker of the channel probe: the kernel log of the run has to be
# captured after the probe, so the marker is in it.  The probe's output
# file is the proof that the probe ran.
for _f in "$KIT_TEST_WORK"/work/*/nvrm-info/chan_probe.txt; do
	if [ -f "$_f" ]; then echo "NVRM: kit-chan-probe-marker"; break; fi
done
EOF
	printf '#!/bin/sh\nprintf "t\\tNR\\n"\n' > "$S/bectl"
	# the RM message rule: the kit sets it in the kernel environment before
	# the driver is loaded and takes it away after the probes.  The stub
	# keeps the value in a file, so the run never touches the host's kernel
	# environment and the rows mean something.
	mk_kenv_stub "$S/kenv"
	# The stub of kenv must not turn the path it was given into code: the
	# file that holds the value is named in the environment, never written
	# into the generated source.
	mk_kenv_stub "$T/kenv-hostile"
	# A path with a space, a quote and a newline in it keeps the value.
	_hd="$T/kenv value\"quote
newline"
	KENV_VALUE_FILE="$_hd" "$T/kenv-hostile" 'hw.nvidia.registry.RmMsg=chan' >/dev/null 2>&1
	_hv=$(KENV_VALUE_FILE="$_hd" "$T/kenv-hostile" hw.nvidia.registry.RmMsg 2>/dev/null)
	[ "$_hv" = "chan" ] && ok "the kenv stub kept the value in the file it was given" || no "the kenv stub lost the value: '${_hv:-nothing}'"
	# A path with a semicolon in it must not run the command it carries.
	_hd2="$T/kenv; touch $T/kenv-pwned"
	KENV_VALUE_FILE="$_hd2" "$T/kenv-hostile" 'hw.nvidia.registry.RmMsg=chan' >/dev/null 2>&1
	[ -e "$T/kenv-pwned" ] && no "the kenv stub ran a command out of the path it was given" || ok "the kenv stub ran no command out of the path it was given"
	printf '#!/bin/sh\n[ "$*" = "-n linux_enable" ] && echo NO\n' > "$S/sysrc"
	printf '#!/bin/sh\necho "chown $*" >> "%s/chown.log"\n[ "${RC_CHOWN_FAIL:-0}" = 1 ] && exit 1\nexit 0\n' "$T" > "$S/chown"
	printf '#!/bin/sh\necho "testboot-return $*" > "%s/returned"\n' "$T" > "$T/return"
	chmod 0755 "$S"/* "$T/return"
	rc_env() {
		if [ "${RC_UNSET_SHUTDOWN:-0}" = 1 ]; then
			env -u nvidia_native_tools_testboot_shutdown "$@"
		else
			env nvidia_native_tools_testboot_shutdown="${RC_SHUTDOWN:-$nvidia_native_tools_testboot_shutdown}" "$@"
		fi
	}
	rcrun() {	# rcrun <work dir> <copy-out dir> <return script> [extra stub dir first in PATH] [the file the kenv stub keeps the value in]
		rc_env PATH="${4:+$4:}$S:$PATH" KENV_VALUE_FILE="${5:-$T/kenv.value}" nvidia_native_tools_testboot_enable=YES nvidia_native_tools_testboot_foreground=YES \
		    nvidia_native_tools_testboot_kit="$T/kitroot" nvidia_native_tools_testboot_mods="$T/mods" \
		    nvidia_native_tools_testboot_work="$1" nvidia_native_tools_testboot_fallback="$1.fallback" \
		    nvidia_native_tools_testboot_copyout="$2" nvidia_native_tools_testboot_return="$3" \
		    nvidia_native_tools_testboot_devdir="$T/dev" nvidia_native_tools_testboot_lkpi="${LK# }" nvidia_native_tools_testboot_vram=$BOARD_VRAM_BYTES nvidia_native_tools_testboot_vram_reserve=$BOARD_VRAM_RESERVE_MAX_BYTES nvidia_native_tools_testboot_sm=$BOARD_SM \
		    nvidia_native_tools_testboot_lockfile="${RC_LOCK:-$T/nolock}" nvidia_native_tools_testboot_version="$T/nover" nvidia_native_tools_testboot_owner="${RC_OWNER:-}" ${RC_EXTRA:-} \
		    sh "${RC_SCRIPT:-$KIT/nvidia_native_tools_testboot}" onestart > "$1.out" 2>&1
		ls -d "$1"/* 2> /dev/null | head -1
	}
	RC_OWNER=kitowner
	# The value that was in the kernel environment before the run: the run
	# must put it back when it ends, and must never lose it.
	printf 'the administrators own rule' > "$T/kenv.value"
	RUN=$(rcrun "$T/work" "$T/copyout" "$T/return")
	reap_stub_children
	_kv=$(cat "$T/kenv.value" 2> /dev/null)
	[ "$_kv" = "the administrators own rule" ] && ok "rc one-shot: the value that was in the kernel environment before the run is back" || no "rc one-shot: the value that was in the kernel environment before the run is '${_kv:-gone}', not the one that was there"
	grep -q '"row":"deadman","status":"pass","detail":".*stubbed shutdown .* is used' "$RUN/results.jsonl" 2> /dev/null && ok "G3 control: the same stub on a hand run (onestart) is used (decided: a stub cannot reboot)" || no "G3 control: the stub on a hand run was not used: $(grep '"row":"deadman"' "$RUN/results.jsonl" 2> /dev/null)"
	if [ -z "$RUN" ]; then no "the rc one-shot made no run directory: $(cat "$T/work.out")"; else
		st() { /usr/local/bin/python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); print([r["status"] for r in d["rows"] if r["name"]==sys.argv[2]][0])' "${2:-$RUN}/summary.json" "$1" 2> /dev/null; }
		for _p in deadman:pass ko-native-nvidia:pass ko-native-nvidia-modeset:pass panic-settings:pass linux-enable:pass env-before:pass rm-msg:pass load:pass env-loaded:pass gpu-node:pass gpu-detect-native:pass root-open:pass gpu-verify:pass nvidiactl-open:pass modeset-open:pass nvrm-info-native:pass nvrm-info-no-new-module:pass cuda-mem:not-available cuda-native-launch:fail cuda-stream-event-vmm:not-available uvm-ioctl-suite:$UVM_WANT prime-import:$PRIME_WANT render-uapi:not-available env-after:pass env-after-delta:pass rm-msg-off:pass done:info; do
			_r=${_p%%:*}; _w=${_p#*:}; _g=$(st "$_r")
			[ "$_g" = "$_w" ] && ok "rc one-shot: row $_r is $_w" || no "rc one-shot: row $_r is '${_g:-missing}', wanted $_w"
		done
		_n=$(st nvrm-info); case $_n in pass | fail) ok "rc one-shot: nvrm-info ran (status $_n; no driver on the host, so fail is expected here)" ;; *) no "rc one-shot: nvrm-info is $_n" ;; esac
		_n2=$(st nvrm-s2-memory); case $_n2 in pass | fail) ok "rc one-shot: nvrm-s2-memory ran (status $_n2; the memory probe needs the driver, so fail is expected here)" ;; *) no "rc one-shot: nvrm-s2-memory is $_n2" ;; esac
		_n3=$(st nvrm-s3-channel); case $_n3 in pass | fail) ok "rc one-shot: nvrm-s3-channel ran (status $_n3; the channel probe needs the driver, so fail is expected here)" ;; *) no "rc one-shot: nvrm-s3-channel is $_n3" ;; esac
		_n4=$(st nvrm-s4-launch); case $_n4 in pass | fail) ok "rc one-shot: nvrm-s4-launch ran (status $_n4; the launch probe needs the driver, so fail is expected here)" ;; *) no "rc one-shot: nvrm-s4-launch is $_n4" ;; esac
		_cl=$(rowf "$RUN/summary.json" cuda-native-launch detail)
		printf '%s' "$_cl" | grep -q 'does not carry libcuda.so.1 cuda_launch_probe nvptx-compile' && ok "rc one-shot: a stage with no native CUDA file makes cuda-native-launch a fail that names the three missing files" || no "rc one-shot: the cuda-native-launch detail is: $_cl"
		grep -q 'pass .*/mods/nvrm-info is a FreeBSD-branded ELF' "$RUN/nvrm-info.execs" && ok "rc one-shot: the trace checked nvrm-info itself" || no "rc one-shot: nvrm-info is not in nvrm-info.execs"
		grep -q 'selected_node": "'"$T"'/dev/nvidia1"' "$RUN/gpu-detect.json" && ok "rc one-shot: gpu-detect chose nvidia1 (the BMC and the AMD card excluded)" || no "rc one-shot: gpu-detect did not choose nvidia1"
		[ "$(cat "$T/returned" 2> /dev/null)" = "testboot-return cloudbsd-current" ] && ok "rc one-shot: testboot-return is called with the normal BE" || no "rc one-shot: testboot-return was not called: $(cat "$T/returned" 2> /dev/null)"
		_c=$T/copyout/$(basename "$RUN")
		[ -f "$_c/summary.json" ] && ok "rc one-shot: the run is copied out" || no "rc one-shot: the run is not copied out"
		[ -f "$_c/testboot-return.txt" ] && grep -q 'testboot-return exit' "$_c/rc.log" && ok "rc one-shot: testboot-return.txt and the full rc.log reach the copy-out" || no "rc one-shot: the return record is not in the copy-out"
		[ "$(stat -f %Lp "$_c")" = 700 ] && ok "rc one-shot: the copy-out directory is 0700" || no "rc one-shot: the copy-out directory is $(stat -f %Lp "$_c")"
		_m=$(stat -f %Lp "$_c/summary.json" 2> /dev/null)
		[ "$_m" = 600 ] && ok "rc one-shot: the files of the copy-out are 0600" || no "rc one-shot: summary.json of the copy-out is mode ${_m:-none}, not 0600"
		grep -q '^chown -h -- kitowner \.$' "$T/chown.log" 2> /dev/null && ok "rc one-shot: the run directory is given to the owner that make-be.sh recorded" || no "rc one-shot: the run directory was not given to the owner: $(head -2 "$T/chown.log" 2> /dev/null)"
		grep -q '^chown -h -- kitowner summary\.json$' "$T/chown.log" 2> /dev/null && ok "rc one-shot: the files of the run are given to the owner" || no "rc one-shot: the files of the run were not given to the owner: $(head -2 "$T/chown.log" 2> /dev/null)"
		grep -q '"verdict": "fail"\|"verdict": "incomplete"' "$RUN/summary.json" && ok "rc one-shot: the verdict is not pass with rows that cannot run natively" || no "rc one-shot: verdict $(grep '"verdict"' "$RUN/summary.json")"
		# The kernel log of the run has to be taken after the channel probe:
		# the marker the probe leaves is in it (the probe's output file is
		# what the stub of dmesg looks for).
		if [ -f "$RUN/nvrm-info/dmesg-nvrm.txt" ]; then
			grep -q 'kit-chan-probe-marker' "$RUN/nvrm-info/dmesg-nvrm.txt" && ok "rc one-shot: the kernel log of the run was taken after the channel probe" || no "rc one-shot: the kernel log of the run was taken before the channel probe: $(wc -l < "$RUN/nvrm-info/dmesg-nvrm.txt") lines, no marker of the probe"
			if [ -f "$RUN/nvrm-info/dmesg-nvrm-before.txt" ]; then
				grep -q 'kit-chan-probe-marker' "$RUN/nvrm-info/dmesg-nvrm-before.txt" && no "rc one-shot: the kernel log before the probes holds the marker of the probe" || ok "rc one-shot: the kernel log before the probes has no marker of the probe"
			else
				no "rc one-shot: there is no kernel log from before the probes"
			fi
		else
			no "rc one-shot: there is no kernel log of the run"
		fi
	fi
	# (f2,) without -B and -w the one-shot plans neither driver row: no row, no planned-optional entry, and the
	# summary plans the default rows
	if [ -n "$RUN" ]; then
		grep -Eq '"row":"(bt|wifi)-mt7925"' "$RUN/results.jsonl" && no "rc one-shot: without -B and -w a driver row was written: $(grep -E '"row":"(bt|wifi)-mt7925"' "$RUN/results.jsonl" | head -1)" || ok "rc one-shot: without -B and -w no driver row is written"
		[ ! -s "$RUN/planned-optional.txt" ] && ok "rc one-shot: without -B and -w no optional row is planned" || no "rc one-shot: planned-optional.txt holds: $(tr '\n' ' ' < "$RUN/planned-optional.txt")"
		[ "$(/usr/local/bin/python3 -I -c 'import json,sys; print(" ".join(json.load(open(sys.argv[1]))["planned"]))' "$RUN/summary.json" 2> /dev/null)" = "$(/usr/local/bin/python3 -I -c 'import json,sys; print(" ".join(json.load(open(sys.argv[1]))["planned"]))' "$FX/pass/summary.json")" ] \
		    && ok "rc one-shot: without -B and -w the summary plans the default rows" || no "rc one-shot: without -B and -w the plan differs from the default fixture"
	fi
	# (f3,) the two driver rows with bt/ and wifi/ staged and both switches on, run with stubs that keep every load in a
	# file: no module is loaded on this host.  Each stub that does something a panic could follow records the last line of
	# results.jsonl at the moment it is called, so the test sees that a running row was written before every risky step.
	# bt-mt7925 proves what is meant to do: with its ng_ubt loaded, 13d3:3630 stays unattached (it is on the ignore
	# list until a MediaTek firmware loader exists), no HCI_Reset 0x0c line appears, and the ugen device stays listed.
	if [ -f "$T/wifidir/if_mt7925.ko" ] && [ -f "$T/wkernel/linuxkpi_wlan.ko" ]; then
		# the running kernel's directory (kern.bootfile) is the fixture kernel.test: the GB10TEST kernel, linuxkpi.ko, linuxkpi_wlan.ko
		_dk=$T/drvkernel; rm -rf "$_dk"; cp -R "$T/wkernel" "$_dk"
		_dm=$T/mods-drv; rm -rf "$_dm"; cp -R "$T/mods" "$_dm"; cp -R "$T/btdir" "$_dm/bt"; cp -R "$T/wifidir" "$_dm/wifi"
		rm -rf "$T/fwroot"; fw_clone "$T/fwroot"
		_ds=$T/drv-stubs; rm -rf "$_ds"; mkdir -p "$_ds"
		# the last record of the run, and whether env-after was written, when a stub is called
		_lastrec='_r=$(ls -d "$DRV_WORK"/2* 2> /dev/null | tail -1); _l=$(tail -1 "$_r/results.jsonl" 2> /dev/null); _e=$(grep -c "\"row\":\"env-after\"" "$_r/results.jsonl" 2> /dev/null)'
		cat > "$_ds/kldload" <<EOF
#!/bin/sh
$_lastrec
echo "kldload \$* | envafter=\$_e | \$_l" >> "$T/drv-calls"
case "\${DRV_HANG:-}:\$1" in btload:*ng_ubt*) exec sleep 60 ;; esac
# linuxkpi_wlan declares a dependency on linuxkpi: the kernel loads it first, on its own
case "\$1" in *linuxkpi_wlan*) grep -qx linuxkpi "$T/loaded" || echo linuxkpi >> "$T/loaded" ;; esac
_b=\${1##*/}; echo "\${_b%.ko}" >> "$T/loaded"
EOF
		cat > "$_ds/kldunload" <<EOF
#!/bin/sh
$_lastrec
echo "kldunload \$* | envafter=\$_e | \$_l" >> "$T/drv-calls"
case "\${DRV_HANG:-}:\$*" in unload:*ng_ubt*) exec sleep 60 ;; esac
[ "\$1" = -n ] && shift
_b=\${1%.ko}; grep -vx "\$_b" "$T/loaded" > "$T/loaded.n"; mv "$T/loaded.n" "$T/loaded"
EOF
		cat > "$_ds/kldstat" <<EOF
#!/bin/sh
if [ "\$1 \$2" = "-q -n" ]; then _b=\${3%.ko}; grep -qx "\$_b" "$T/loaded"; exit; fi
[ "\${DRV_KLDSTAT:-}" = fail ] && [ "\$1" = -v ] && exit 1
exec "$S/kldstat" "\$@"
EOF
		cat > "$_ds/sysctl" <<EOF
#!/bin/sh
case "\$*" in
"-n kern.bootfile") echo "$_dk/kernel" ;;
"-n net.wlan.devices") grep -qx if_mt7925 "$T/loaded" && echo mt7925x0 ;;
*) exec "$S/sysctl" "\$@" ;;
esac
EOF
		# DRV_BT: attach (ng_ubt attaches the card anyway), reset (the HCI_Reset 0x0c line of every boot since 2026-12-17)
		cat > "$_ds/dmesg" <<EOF
#!/bin/sh
"$S/dmesg"
if grep -qx ng_ubt "$T/loaded"; then
	case "\${DRV_BT:-}" in
	attach) echo "ubt0: <MediaTek Inc. WirelessDevice, class 239/2, rev 2.10/1.00, addr 1> on usbus5" ;;
	reset) echo "ng_hci_process_command_complete: ubt0hci - HCI command failed, OGF=0x3, OCF=0x3, status=0xc" ;;
	reset0) echo "ng_hci_process_command_complete: ubt0hci - HCI command failed, OGF=0x3, OCF=0x3, status=0x0c" ;;
	esac
fi
grep -qx if_mt7925 "$T/loaded" && echo "mt7925x0: <MediaTek MT7925 stand-in> mem 0x73a00000-0x73bfffff at device 0.0 on pci9"
# what the card does while wlan0 scans (DRV_WIFI=fwscan) and after usbconfig has looked at it (DRV_BT=late)
[ ! -e "$T/fw-scan-error" ] || echo "mt7925x0: firmware load failed: timeout"
[ ! -e "$T/late-attach" ] || echo "ubt0: <MediaTek Inc. WirelessDevice, class 239/2, rev 2.10/1.00, addr 1> on usbus5"
exit 0
EOF
		# DRV_BT=gone: the ugen device of 13d3:3630 is no longer listed once ng_ubt is loaded
		cat > "$_ds/usbconfig" <<EOF
#!/bin/sh
_gone=0; [ "\${DRV_BT:-}" = gone ] && grep -qx ng_ubt "$T/loaded" && _gone=1
case "\$*" in
list) case "\${DRV_HANG:-}" in usbfailpre) echo "usbconfig: cannot open /dev/usb" >&2; exit 1 ;; usbfailpost) if grep -qx ng_ubt "$T/loaded"; then echo "usbconfig: cannot open /dev/usb" >&2; exit 1; fi ;; esac
	case "\${DRV_HANG:-}" in usbpre) exec sleep 60 ;; usbpost) grep -qx ng_ubt "$T/loaded" && exec sleep 60 ;; esac
	[ "\${DRV_BT:-}" = late ] && grep -qx ng_ubt "$T/loaded" && : > "$T/late-attach"
	echo "ugen0.1: <Generic XHCI root HUB> at usbus0, cfg=0 md=HOST spd=SUPER (5.0Gbps) pwr=SAVE (0mA)"
	[ "\$_gone" = 1 ] || echo "ugen5.2: <MediaTek Inc. Wireless_Device> at usbus5, cfg=0 md=HOST spd=HIGH (480Mbps) pwr=ON (100mA)" ;;
"-d ugen0.1 dump_device_desc") printf '  idVendor = 0x0000 \n  idProduct = 0x0000 \n' ;;
"-d ugen5.2 dump_device_desc") [ "\$_gone" = 1 ] && exit 1; [ "\${DRV_HANG:-}" = usbdesc ] && exec sleep 60; if [ "\${DRV_HANG:-}" = usbfaildesc ]; then echo "usbconfig: cannot read the device" >&2; exit 1; fi; printf '  idVendor = 0x13d3 \n  idProduct = 0x3630 \n' ;;
*) exit 1 ;;
esac
EOF
		for _x in ngctl hccontrol; do printf '#!/bin/sh\necho "%s $*" >> "%s/drv-calls"\n' "$_x" "$T" > "$_ds/$_x"; done
		cat > "$_ds/ifconfig" <<EOF
#!/bin/sh
[ "\$*" = "$GUARD_WIFI_IF" ] && { [ -e "$T/wlan-created" ]; exit; }
$_lastrec
echo "ifconfig \$* | envafter=\$_e | \$_l" >> "$T/drv-calls"
case "\$*" in
"$GUARD_WIFI_IF create wlandev mt7925x0") : > "$T/wlan-created"; if [ "\${DRV_WIFI:-}" = createhang ]; then exec sleep 60; fi ;;
"$GUARD_WIFI_IF create wlandev "*) exit 1 ;;
"$GUARD_WIFI_IF up scan") [ "\${DRV_HANG:-}" = scan ] && exec sleep 60; [ "\${DRV_WIFI:-}" = fwscan ] && : > "$T/fw-scan-error"; [ "\${DRV_WIFI:-}" = emptyscan ] && { printf 'scan:\n    SSID/MESH ID    BSSID              CHAN RATE    S:N     INT CAPS\n'; exit 0; }; printf 'SSID/MESH ID    BSSID              CHAN RATE    S:N     INT CAPS\nkit-ap          00:11:22:33:44:66    6   54M  -40:-95  100 EP\n' ;;
"$GUARD_WIFI_IF destroy") rm -f "$T/wlan-created" ;;
*) exit 1 ;;
esac
EOF
		chmod 0755 "$_ds"/*
		drvrun() {	# drvrun <name>: the one-shot with both driver stages and both switches, the stubs above first in PATH
			echo > "$T/loaded"; : > "$T/drv-calls"; rm -f "$T/wlan-created" "$T/fw-scan-error" "$T/late-attach"; DRV_WORK=$T/work-drv-$1; export DRV_WORK
			[ -z "${DRV_PRELOAD:-}" ] || echo "$DRV_PRELOAD" >> "$T/loaded"	# modules that are loaded before the run
			RC_EXTRA="nvidia_native_tools_testboot_mods=${DRV_MODS:-$_dm} nvidia_native_tools_testboot_fw_root=$T/fwroot nvidia_native_tools_testboot_probe_timeout=3 nvidia_native_tools_testboot_settle=1 nvidia_native_tools_testboot_bt=YES nvidia_native_tools_testboot_wifi=YES ${DRV_EXTRA:-}" \
			    rcrun "$T/work-drv-$1" "$T/copyout-drv-$1" "$T/return" "$_ds"
		}
		DR=$(drvrun ok); reap_stub_children
		if [ -z "$DR" ] || [ ! -f "$DR/summary.json" ]; then no "the one-shot with the driver stages made no summary: $(tail -5 "$T/work-drv-ok.out" 2> /dev/null)"; else
			[ "$(tr '\n' ' ' < "$DR/planned-optional.txt" 2> /dev/null)" = "bt-mt7925 wifi-mt7925 " ] && ok "rc one-shot: with both switches planned-optional.txt plans bt-mt7925 and wifi-mt7925" || no "rc one-shot: planned-optional.txt is '$(cat "$DR/planned-optional.txt" 2> /dev/null)'"
			/usr/local/bin/python3 -I -c 'import json,sys; p=json.load(open(sys.argv[1]))["planned"]; sys.exit(0 if p[-3:] == ["bt-mt7925", "wifi-mt7925", "done"] else 1)' "$DR/summary.json" && ok "rc one-shot: the summary of the run with both switches plans both rows" || no "rc one-shot: the summary does not plan both driver rows"
			[ "$(st bt-mt7925 "$DR")" = pass ] && ok "rc one-shot: bt-mt7925 passes: no ubt attach, no HCI_Reset 0x0c, the ugen device stays listed" || no "rc one-shot: bt-mt7925 is '$(st bt-mt7925 "$DR")': $(rowf "$DR/summary.json" bt-mt7925 detail)"
			_btd=$(rowf "$DR/summary.json" bt-mt7925 detail)
			printf '%s' "$_btd" | grep -q "ugen5.2" && printf '%s' "$_btd" | grep -q "$(sha256 -q "$T/btdir/$GUARD_BT_FW_NAME")" && printf '%s' "$_btd" | grep -q 'not installed' \
			    && ok "rc one-shot: bt-mt7925 names the ugen device and records the firmware image as present, hashed and not installed" || no "rc one-shot: the bt-mt7925 detail: $_btd"
			[ ! -e "$T/fwroot$GUARD_BT_FW_DIR/$GUARD_BT_FW_NAME" ] && ok "rc one-shot: the Bluetooth firmware is not installed (no loader yet)" || no "rc one-shot: the Bluetooth firmware was installed"
			grep -Eq '^(ngctl|hccontrol)' "$T/drv-calls" && no "rc one-shot: bt-mt7925 ran ngctl or hccontrol: $(grep -E '^(ngctl|hccontrol)' "$T/drv-calls" | head -2)" || ok "rc one-shot: bt-mt7925 runs no HCI command (that belongs to the future loader row)"
			[ "$(st wifi-mt7925 "$DR")" = pass ] && ok "rc one-shot: wifi-mt7925 passes with the stage and the stubs" || no "rc one-shot: wifi-mt7925 is '$(st wifi-mt7925 "$DR")': $(rowf "$DR/summary.json" wifi-mt7925 detail)"
			[ "$(st env-after "$DR")" = pass ] && [ "$(st env-after-delta "$DR")" = pass ] && ok "rc one-shot: env-after and env-after-delta pass: the LinuxKPI load is not counted against the native rows" || no "rc one-shot: env-after is $(st env-after "$DR"), env-after-delta $(st env-after-delta "$DR")"
			_ord=$(sed -n 's/^{"row":"\([^"]*\)".*/\1/p' "$DR/results.jsonl" | awk '!seen[$0]++')
			_ia=$(printf '%s\n' "$_ord" | grep -nx env-after-delta | cut -d: -f1); _ib=$(printf '%s\n' "$_ord" | grep -nx bt-mt7925 | cut -d: -f1); _iw=$(printf '%s\n' "$_ord" | grep -nx wifi-mt7925 | cut -d: -f1)
			[ -n "$_ia" ] && [ -n "$_ib" ] && [ -n "$_iw" ] && [ "$_ia" -lt "$_ib" ] && [ "$_ib" -lt "$_iw" ] && ok "rc one-shot: bt-mt7925 comes after env-after-delta and wifi-mt7925 after bt-mt7925" || no "rc one-shot: the order is env-after-delta ${_ia:-?}, bt-mt7925 ${_ib:-?}, wifi-mt7925 ${_iw:-?}"
			_bd=$(sed -n 's/^{"row":"\([^"]*\)".*/\1/p' "$DR/results.jsonl" | grep -B1 -x done | head -1)
			[ "$_bd" = wifi-mt7925 ] && ok "rc one-shot: wifi-mt7925 is the last record before done" || no "rc one-shot: the record before done is '$_bd'"
			_nr=$(grep -cE '^(kldload|kldunload) .*(ng_ubt|mt76_core|if_mt7925|linuxkpi_wlan)|^ifconfig' "$T/drv-calls")
			_bad=$(grep -E '^(kldload|kldunload) .*(ng_ubt|mt76_core|if_mt7925|linuxkpi_wlan)|^ifconfig' "$T/drv-calls" | grep -vE '\| \{"row":"(bt|wifi)-mt7925","status":"running"' | head -2)
			[ "$_nr" -ge 10 ] && [ -z "$_bad" ] && ok "rc one-shot: a running row of the driver row was written before each of its $_nr risky steps" || no "rc one-shot: $_nr risky steps, not each after a running row: $_bad"
			grep -q '^kldload linuxkpi_wlan | envafter=1 ' "$T/drv-calls" && ! grep -E '^kldload .*linuxkpi' "$T/drv-calls" | grep -q 'envafter=0' && ok "rc one-shot: linuxkpi_wlan is loaded by name from kernel.test, only after env-after was recorded" || no "rc one-shot: the LinuxKPI load: $(grep linuxkpi "$T/drv-calls" | head -2)"
			grep -q '^ifconfig wlan0 create wlandev mt7925x0 ' "$T/drv-calls" && ok "rc one-shot: wlan0 is created on the device named by the attach line (mt7925x0)" || no "rc one-shot: the wlan create: $(grep 'create' "$T/drv-calls")"
			_ul=$(grep -E '^kldunload' "$T/drv-calls" | sed 's/ |.*//' | tr '\n' ' ')
			[ "$_ul" = "kldunload -n ng_ubt.ko kldunload -n if_mt7925.ko kldunload -n mt76_core.ko kldunload -n linuxkpi_wlan.ko kldunload -n linuxkpi.ko " ] && ok "rc one-shot: the modules, and the linuxkpi that linuxkpi_wlan pulled in, are unloaded in reverse order" || no "rc one-shot: the unloads were: $_ul"
			grep -Eqx 'ng_ubt|mt76_core|if_mt7925|linuxkpi_wlan|linuxkpi' "$T/loaded" && no "rc one-shot: a driver module is still loaded: $(tr '\n' ' ' < "$T/loaded")" || ok "rc one-shot: no driver module is left loaded after the rows"
			rowf "$DR/summary.json" wifi-mt7925 detail | grep -q 'LinuxKPI' && /usr/local/bin/python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); sys.exit(0 if d["linuxkpi_rows"] == ["wifi-mt7925"] and "wifi-mt7925" not in d["native_rows"] else 1)' "$DR/summary.json" && ok "rc one-shot: wifi-mt7925 says it runs on LinuxKPI and the summary keeps it out of the native rows" || no "rc one-shot: wifi-mt7925 detail: $(rowf "$DR/summary.json" wifi-mt7925 detail)"
		fi
		# what bt-mt7925 must catch: ng_ubt attaching the card, the HCI_Reset 0x0c line, the ugen device going away
		for _c in attach:'ubt attach' reset:'HCI_Reset' reset0:'HCI_Reset' gone:'13d3:3630 is no longer'; do
			_cb=${_c%%:*}; _cw=${_c#*:}
			DB=$(DRV_BT=$_cb; export DRV_BT; drvrun "bt-$_cb"); reap_stub_children
			_bdd=$(rowf "$DB/summary.json" bt-mt7925 detail 2> /dev/null)
			[ "$(st bt-mt7925 "$DB")" = fail ] && printf '%s' "$_bdd" | grep -q "$_cw" && ok "rc one-shot: bt-mt7925 fails when $_cb ($_cw), and unloads" || no "rc one-shot: with $_cb bt-mt7925 is '$(st bt-mt7925 "$DB")': $_bdd"
			grep -qx ng_ubt "$T/loaded" && no "rc one-shot: ng_ubt is left loaded after the $_cb case" || :
		done
		# timeouts: a load and a scan that never return are stopped at the deadline, the row fails and says so, what was
		# loaded is unloaded and the run reaches done
		for _h in btload scan; do
			case $_h in btload) _hr=bt-mt7925 ;; scan) _hr=wifi-mt7925 ;; esac
			DH=$(DRV_HANG=$_h; export DRV_HANG; drvrun "hang-$_h"); reap_stub_children
			_hd=$(rowf "$DH/summary.json" "$_hr" detail 2> /dev/null)
			[ "$(st "$_hr" "$DH")" = fail ] && printf '%s' "$_hd" | grep -q 'stopped after 3 s.*timed out' && ok "rc one-shot: a $_h that never returns is stopped at the deadline and $_hr fails, timed out" || no "rc one-shot: a hung $_h gave $_hr '$(st "$_hr" "$DH")': $_hd"
			[ "$(st done "$DH")" = info ] && ! grep -Eqx 'ng_ubt|mt76_core|if_mt7925|linuxkpi_wlan|linuxkpi' "$T/loaded" && ok "rc one-shot: after a hung $_h nothing is left loaded and the run reaches done" || no "rc one-shot: after a hung $_h: done $(st done "$DH"), loaded $(tr '\n' ' ' < "$T/loaded")"
		done
		[ "$(st wifi-mt7925 "$DH")" = fail ] && [ ! -e "$T/wlan-created" ] && ok "rc one-shot: wlan0 is destroyed after a hung scan" || no "rc one-shot: wlan0 is left after a hung scan"
		# an unload that never returns is reported as a timeout, not as "exit 0"
		DU=$(DRV_HANG=unload; export DRV_HANG; drvrun hang-unload); reap_stub_children
		_ud=$(rowf "$DU/summary.json" bt-mt7925 detail 2> /dev/null)
		[ "$(st bt-mt7925 "$DU")" = fail ] && printf '%s' "$_ud" | grep -q 'unload of ng_ubt.ko was stopped after 3 s (exit 124): timed out' && ! printf '%s' "$_ud" | grep -q 'exit 0' && ok "rc one-shot: an unload that never returns fails bt-mt7925 as timed out, not as exit 0" || no "rc one-shot: a hung unload gave '$(st bt-mt7925 "$DU")': $_ud"
		# the dmesg that decides is the one after the last step: a firmware error during the scan, an attach after usbconfig
		DF=$(DRV_WIFI=fwscan; export DRV_WIFI; drvrun fwscan); reap_stub_children
		_fd=$(rowf "$DF/summary.json" wifi-mt7925 detail 2> /dev/null)
		[ "$(st wifi-mt7925 "$DF")" = fail ] && printf '%s' "$_fd" | grep -qi 'firmware' && ok "rc one-shot: a firmware error that appears while wlan0 scans fails wifi-mt7925" || no "rc one-shot: a firmware error during the scan gave wifi-mt7925 '$(st wifi-mt7925 "$DF")': $_fd"
		DL=$(DRV_BT=late; export DRV_BT; drvrun btlate); reap_stub_children
		_ld=$(rowf "$DL/summary.json" bt-mt7925 detail 2> /dev/null)
		[ "$(st bt-mt7925 "$DL")" = fail ] && printf '%s' "$_ld" | grep -q 'ubt attach' && ok "rc one-shot: a ubt attach that appears after usbconfig looked at the card fails bt-mt7925" || no "rc one-shot: a late ubt attach gave bt-mt7925 '$(st bt-mt7925 "$DL")': $_ld"
		# a usbconfig that never returns is reported as hung, not as a card that is missing (after the load, and before it)
		DU1=$(DRV_HANG=usbpost; export DRV_HANG; drvrun usbpost); reap_stub_children
		_u1=$(rowf "$DU1/summary.json" bt-mt7925 detail 2> /dev/null)
		[ "$(st bt-mt7925 "$DU1")" = fail ] && printf '%s' "$_u1" | grep -q 'usbconfig list was stopped after 3 s (exit 124): timed out' && ! printf '%s' "$_u1" | grep -q 'no longer listed' && ok "rc one-shot: a usbconfig that hangs after the load fails bt-mt7925 as timed out, not as a missing device" || no "rc one-shot: a hung usbconfig after the load gave bt-mt7925 '$(st bt-mt7925 "$DU1")': $_u1"
		# a usbconfig that fails (exit 1, not a timeout) is reported as failed with its exit status and its message, never as hardware that is missing
		for _uf in usbfailpre usbfailpost; do
			DUF=$(DRV_HANG=$_uf; export DRV_HANG; drvrun "$_uf"); reap_stub_children
			_uft=$(rowf "$DUF/summary.json" bt-mt7925 detail 2> /dev/null)
			[ "$(st bt-mt7925 "$DUF")" = fail ] && printf '%s' "$_uft" | grep -q 'usbconfig failed: 1 usbconfig: cannot open /dev/usb' && ! printf '%s' "$_uft" | grep -q 'no longer listed\|no ugen device' && ok "rc one-shot: a usbconfig list that exits 1 ($_uf) fails bt-mt7925 as usbconfig failed with its status and message" || no "rc one-shot: a failing usbconfig ($_uf) gave bt-mt7925 '$(st bt-mt7925 "$DUF")': $_uft"
		done
		DUD=$(DRV_HANG=usbfaildesc; export DRV_HANG; drvrun usbfaildesc); reap_stub_children
		_ud2=$(rowf "$DUD/summary.json" bt-mt7925 detail 2> /dev/null)
		[ "$(st bt-mt7925 "$DUD")" = fail ] && printf '%s' "$_ud2" | grep -q 'usbconfig failed: 1 usbconfig: cannot read the device (usbconfig -d ugen5.2 dump_device_desc)' && ! printf '%s' "$_ud2" | grep -q 'no longer listed\|no ugen device' && ok "rc one-shot: a usbconfig dump that exits 1 (list answered) fails bt-mt7925 as usbconfig failed, not as a missing device" || no "rc one-shot: a failing usbconfig dump gave bt-mt7925 '$(st bt-mt7925 "$DUD")': $_ud2"
		DU3=$(DRV_HANG=usbdesc; export DRV_HANG; drvrun usbdesc); reap_stub_children
		_u3=$(rowf "$DU3/summary.json" bt-mt7925 detail 2> /dev/null)
		[ "$(st bt-mt7925 "$DU3")" = fail ] && printf '%s' "$_u3" | grep -q 'usbconfig -d ugen5.2 dump_device_desc was stopped after 3 s (exit 124): timed out' && ! printf '%s' "$_u3" | grep -q 'no longer listed' && ok "rc one-shot: a usbconfig dump that hangs (list answered) fails bt-mt7925 as timed out, not as a missing device" || no "rc one-shot: a hung usbconfig dump gave bt-mt7925 '$(st bt-mt7925 "$DU3")': $_u3"
		DU2=$(DRV_HANG=usbpre; export DRV_HANG; drvrun usbpre); reap_stub_children
		_u2=$(rowf "$DU2/summary.json" bt-mt7925 detail 2> /dev/null)
		[ "$(st bt-mt7925 "$DU2")" = fail ] && printf '%s' "$_u2" | grep -q 'usbconfig list was stopped after 3 s (exit 124): timed out' && ! grep -Eq '^kldload .*ng_ubt' "$T/drv-calls" && ok "rc one-shot: a usbconfig that hangs before the load fails bt-mt7925 as timed out and nothing is loaded" || no "rc one-shot: a hung usbconfig before the load gave bt-mt7925 '$(st bt-mt7925 "$DU2")': $_u2"
		# a scan that prints nothing is a scan of no network, never of -1
		# and a scan that heard nothing proves nothing: it fails unless the row is told that no network is acceptable
		DF0=$(DRV_WIFI=emptyscan; export DRV_WIFI; drvrun emptyfail); reap_stub_children
		_e0=$(rowf "$DF0/summary.json" wifi-mt7925 detail 2> /dev/null)
		[ "$(st wifi-mt7925 "$DF0")" = fail ] && printf '%s' "$_e0" | grep -q 'heard no network' && printf '%s' "$_e0" | grep -q 'wifi_empty_ok=YES' && ok "rc one-shot: an empty scan fails wifi-mt7925 and names the setting that accepts it" || no "rc one-shot: an empty scan by default gave wifi-mt7925 '$(st wifi-mt7925 "$DF0")': $_e0"
		DE=$(DRV_WIFI=emptyscan DRV_EXTRA=nvidia_native_tools_testboot_wifi_empty_ok=YES; export DRV_WIFI DRV_EXTRA; drvrun emptyscan); reap_stub_children
		_ed=$(rowf "$DE/summary.json" wifi-mt7925 detail 2> /dev/null)
		[ "$(st wifi-mt7925 "$DE")" = pass ] && printf '%s' "$_ed" | grep -q 'scanned 0 network(s)' && ! printf '%s' "$_ed" | grep -q -- '-1' && ! printf '%s' "$_ed" | grep -q 'firmware loaded' && printf '%s' "$_ed" | grep -q 'no firmware error' && printf '%s' "$_ed" | grep -q 'scan, wlan0 scanned 0 network' && ok "rc one-shot: an empty scan (a scan: line and the column header only) is reported as 0 networks, and the firmware is claimed only as without error" || no "rc one-shot: an empty scan gave wifi-mt7925 '$(st wifi-mt7925 "$DE")': $_ed"
		# the preflight of both rows checks every module before the first load: a later module of the stage that is already
		# loaded leaves nothing loaded by the row and nothing unloaded
		_dm2=$T/mods-drv2; rm -rf "$_dm2"; cp -R "$_dm" "$_dm2"; rm -rf "$_dm2/bt"; mkdir "$_dm2/bt"
		cp "$T/btdir/ng_ubt.ko" "$_dm2/bt/ng_ubt.ko"; cp "$T/btdir/ng_ubt.ko" "$_dm2/bt/ubt_aux.ko"; cp "$T/btdir/$GUARD_BT_FW_NAME" "$_dm2/bt/"
		( cd "$_dm2/bt" && for _f in ng_ubt.ko ubt_aux.ko "$GUARD_BT_FW_NAME"; do printf 'SHA256 (%s) = %s\n' "$_f" "$(sha256 -q "$_f")"; done > SHA256.txt )
		DP=$(DRV_MODS=$_dm2; DRV_PRELOAD=ubt_aux; export DRV_MODS DRV_PRELOAD; drvrun preload); reap_stub_children
		_pd=$(rowf "$DP/summary.json" bt-mt7925 detail 2> /dev/null)
		[ "$(st bt-mt7925 "$DP")" = fail ] && printf '%s' "$_pd" | grep -q 'ubt_aux.ko is already loaded' && ! grep -Eq '^(kldload|kldunload) .*ng_ubt' "$T/drv-calls" && grep -qx ubt_aux "$T/loaded" && ! grep -qx ng_ubt "$T/loaded" && ok "rc one-shot: a later module of the Bluetooth stage that is already loaded: no module of the stage is loaded or unloaded" || no "rc one-shot: the preloaded second module: bt-mt7925 '$(st bt-mt7925 "$DP")': $_pd; calls $(grep -E 'ng_ubt' "$T/drv-calls" | head -2 | tr '\n' ';')"
		# a module listing that cannot be read before the row means nothing can be told apart afterwards: nothing is loaded
		DK=$(DRV_KLDSTAT=fail; export DRV_KLDSTAT; drvrun kldfail); reap_stub_children
		_kd=$(rowf "$DK/summary.json" bt-mt7925 detail 2> /dev/null); _kw=$(rowf "$DK/summary.json" wifi-mt7925 detail 2> /dev/null)
		[ "$(st bt-mt7925 "$DK")" = fail ] && [ "$(st wifi-mt7925 "$DK")" = fail ] && printf '%s%s' "$_kd" "$_kw" | grep -q 'module listing' && ! grep -Eq '^kld(un)?load .*(ng_ubt|mt76_core|if_mt7925|linuxkpi)' "$T/drv-calls" \
		    && ok "rc one-shot: when the module listing cannot be read both rows fail before any load or unload of theirs" || no "rc one-shot: an unreadable module listing gave bt '$(st bt-mt7925 "$DK")' wifi '$(st wifi-mt7925 "$DK")': $_kd / $_kw; calls $(grep -E 'ng_ubt|mt76|linuxkpi' "$T/drv-calls" | head -3 | tr '\n' ';')"
		# wlan0 that exists after a create that never returned is destroyed
		DC=$(DRV_WIFI=createhang; export DRV_WIFI; drvrun createhang); reap_stub_children
		_cd=$(rowf "$DC/summary.json" wifi-mt7925 detail 2> /dev/null)
		[ "$(st wifi-mt7925 "$DC")" = fail ] && printf '%s' "$_cd" | grep -q 'timed out' && [ ! -e "$T/wlan-created" ] && ok "rc one-shot: a wlan0 create that never returns fails wifi-mt7925 as timed out and wlan0 is destroyed" || no "rc one-shot: a hung create gave wifi-mt7925 '$(st wifi-mt7925 "$DC")', wlan0 $([ -e "$T/wlan-created" ] && echo left || echo gone): $_cd"
		DP2=$(DRV_PRELOAD=if_mt7925; export DRV_PRELOAD; drvrun preload2); reap_stub_children
		_pd2=$(rowf "$DP2/summary.json" wifi-mt7925 detail 2> /dev/null)
		[ "$(st wifi-mt7925 "$DP2")" = fail ] && printf '%s' "$_pd2" | grep -q 'already loaded' && ! grep -Eq '^kld(un)?load .*(linuxkpi_wlan|mt76_core)' "$T/drv-calls" && ok "rc one-shot: a Wi-Fi module that is already loaded: no other module of the row is loaded or unloaded" || no "rc one-shot: the preloaded Wi-Fi module: wifi-mt7925 '$(st wifi-mt7925 "$DP2")': $_pd2"
	elif [ -z "$MT76" ] || [ -z "$KSRC" ]; then
		skip wifi-driver-row "NVNT_MT76 or NVNT_KERNEL_TEST" "the driver-row run needs the Wi-Fi fixture and the fixture kernel.test, built from them"
	else
		no "the driver-row run needs the Wi-Fi fixture ($T/wifidir) and the fixture kernel.test ($T/wkernel)"
	fi
	# A run that failed must not leave the RM message rule in the kernel
	# environment: there was none before it, and there must be none after it.
	mkdir -p "$T/stubs-fail"
	cat > "$T/stubs-fail/kldload" <<'EOF'
#!/bin/sh
exit 1
EOF
	chmod 0755 "$T/stubs-fail/kldload"
	echo > "$T/loaded"
	rm -f "$T/kenv-fail.value"
	rcrun "$T/work-fail" "$T/copyout-fail" "$T/return" "$T/stubs-fail" "$T/kenv-fail.value" >/dev/null 2>&1
	_kf=$(ls -d "$T/work-fail"/* 2> /dev/null | head -1)
	if ! grep -q '"row":"rm-msg","status":"pass"' "$_kf/results.jsonl" 2> /dev/null; then
		no "the run that had to fail never put the RM message rule in place: the check proves nothing"
	elif [ -e "$T/kenv-fail.value" ]; then
		no "a run that failed left the RM message rule in the kernel environment: $(cat "$T/kenv-fail.value" 2>/dev/null)"
	else
		ok "a run that failed left no RM message rule in the kernel environment (the rule was in place before the failure)"
	fi
	# The restore must not have been refused by kenv (the boot 9 failure: an
	# option kenv does not have): its log is empty, and the stub of kenv
	# refuses an unknown option like the real one.
	if [ -s "$_kf/rm-msg-restore.txt" ]; then
		no "the restore of the RM message rule was refused by kenv: $(cat "$_kf/rm-msg-restore.txt")"
	else
		ok "the restore of the RM message rule drew no message from kenv"
	fi
	KENV_VALUE_FILE="$T/kenv-d.value" "$S/kenv" -d hw.nvidia.registry.RmMsg >/dev/null 2>&1 && no "the kenv stub accepts -d, which the real kenv refuses" || ok "the kenv stub refuses -d like the real kenv"
	# A run with no value before it and a clean finish: rm-msg-off passes
	# and no value stays.
	if grep -q '"row":"rm-msg-off","status":"fail"' "$_kf/results.jsonl" 2> /dev/null; then
		no "rm-msg-off failed in a run that had no value before it: $(grep '"row":"rm-msg-off"' "$_kf/results.jsonl")"
	else
		ok "rm-msg-off does not fail in a run that had no value before it"
	fi
	# A value another administrator puts there while the run is going is left
	# alone: only the value the run itself put there is taken away.
	mkdir -p "$T/stubs-other"
	cat > "$T/stubs-other/kldload" <<'EOF'
#!/bin/sh
# another administrator changes the value while the run is going
printf 'another administrators value' > "$KENV_VALUE_FILE"
exit 1
EOF
	chmod 0755 "$T/stubs-other/kldload"
	echo > "$T/loaded"
	rm -f "$T/kenv-other.value"
	rcrun "$T/work-other" "$T/copyout-other" "$T/return" "$T/stubs-other" "$T/kenv-other.value" >/dev/null 2>&1
	_ko=$(cat "$T/kenv-other.value" 2>/dev/null)
	_ko2=$(ls -d "$T/work-other"/* 2> /dev/null | head -1)
	if ! grep -q '"row":"rm-msg","status":"pass"' "$_ko2/results.jsonl" 2> /dev/null; then
		no "the run that had to fail never put the RM message rule in place: the check proves nothing"
	elif [ "$_ko" = "another administrators value" ]; then
		ok "a value another administrator put there while the run was going is left alone"
	else
		no "the value another administrator put there is '${_ko:-gone}'"
	fi
	# the GB10: the rc one-shot loads gb10smmu.ko before nvidia.ko when pciconf -l lists 10de:2e12 at run time, and
	# loads nothing when the stage has no gb10smmu.ko, when the boot uses the in-kernel IOMMU, or when the PCI ids cannot
	# be read; on another machine it does not load gb10smmu.ko at all.
	cp "$T/mods/nvidia.ko" "$T/mods/gb10smmu.ko"
	cp "$T/kitroot/SHA256.txt" "$T/kitroot/SHA256.nosmmu"
	printf 'SHA256 (gb10smmu.ko) = %s\n' "$(sha256 -q "$T/mods/gb10smmu.ko")" >> "$T/kitroot/SHA256.txt"
	mkdir -p "$T/stubs-gb10" "$T/stubs-gb10-iommu" "$T/stubs-gb10-nopci"
	cat > "$T/stubs-gb10/pciconf" <<'EOF'
#!/bin/sh
case "$*" in
-l) printf 'vgapci0@pci15:1:0:0:\tclass=0x030000 rev=0xa1 hdr=0x00 vendor=0x10de device=0x2e12 subvendor=0x10de subdevice=0x21ec\n' ;;
*) exit 0 ;;
esac
EOF
	printf '#!/bin/sh\nexit 1\n' > "$T/stubs-gb10-nopci/pciconf"
	cp "$T/stubs-gb10/pciconf" "$T/stubs-gb10-iommu/pciconf"
	cat > "$T/stubs-gb10-iommu/sysctl" <<EOF
#!/bin/sh
case "\$*" in
"-n hw.iommu.dma") echo 1 ;;
*) exec "$S/sysctl" "\$@" ;;
esac
EOF
	chmod 0755 "$T/stubs-gb10/pciconf" "$T/stubs-gb10-nopci/pciconf" "$T/stubs-gb10-iommu/pciconf" "$T/stubs-gb10-iommu/sysctl"
	gb10run() {	# gb10run <name> <stub dir or empty>: one run, the rows in $T/gb10-<name>.rows, the loaded modules in $T/gb10-<name>.loaded
		echo > "$T/loaded"; rm -f "$T/kenv-gb10.value"
		rcrun "$T/work-gb10-$1" "$T/copyout-gb10-$1" "$T/return" "$2" "$T/kenv-gb10.value" > /dev/null 2>&1
		cat "$(ls -d "$T/work-gb10-$1"/* 2> /dev/null | head -1)/results.jsonl" > "$T/gb10-$1.rows" 2> /dev/null
		grep -v '^$' "$T/loaded" > "$T/gb10-$1.loaded"
	}
	gb10row() { grep -q "\"row\":\"$2\",\"status\":\"$3\"" "$T/gb10-$1.rows" 2> /dev/null; }
	gb10run on "$T/stubs-gb10"
	gb10row on gb10smmu-detect info && ok "gb10 rc: a GB10 in the PCI ids is detected (row gb10smmu-detect)" || no "gb10 rc: no gb10smmu-detect row for a GB10"
	gb10row on hash-gb10smmu.ko pass && ok "gb10 rc: the staged gb10smmu.ko is checked against its hash" || no "gb10 rc: no passing hash row for gb10smmu.ko"
	gb10row on ko-native-gb10smmu pass && ok "gb10 rc: gb10smmu.ko is checked for the Linux layer" || no "gb10 rc: no passing ko-native-gb10smmu row"
	gb10row on load-gb10smmu pass && ok "gb10 rc: gb10smmu.ko is loaded" || no "gb10 rc: gb10smmu.ko is not loaded: $(cat "$T/gb10-on.loaded" | tr '\n' ' ')"
	[ "$(sed -n 1p "$T/gb10-on.loaded")" = gb10smmu ] && grep -qx nvidia "$T/gb10-on.loaded" && ok "gb10 rc: gb10smmu is the first module loaded, before nvidia ($(tr '\n' ' ' < "$T/gb10-on.loaded"))" || no "gb10 rc: the load order on a GB10 is: $(tr '\n' ' ' < "$T/gb10-on.loaded")"
	gb10run iommu "$T/stubs-gb10-iommu"
	gb10row iommu iommu-conflict fail && ok "gb10 rc: hw.iommu.dma=1 on a GB10 is a failed row (iommu-conflict)" || no "gb10 rc: no iommu-conflict failure with hw.iommu.dma=1"
	[ ! -s "$T/gb10-iommu.loaded" ] && ok "gb10 rc: nothing is loaded when the in-kernel IOMMU is in use" || no "gb10 rc: modules loaded with the in-kernel IOMMU: $(tr '\n' ' ' < "$T/gb10-iommu.loaded")"
	gb10run nopci "$T/stubs-gb10-nopci"
	gb10row nopci gb10smmu-detect fail && ok "gb10 rc: PCI ids that cannot be read are a failed row (gb10smmu-detect), not 'not a GB10'" || no "gb10 rc: unreadable PCI ids are not a failed row"
	[ ! -s "$T/gb10-nopci.loaded" ] && ok "gb10 rc: nothing is loaded when the PCI ids cannot be read" || no "gb10 rc: modules loaded without PCI ids: $(tr '\n' ' ' < "$T/gb10-nopci.loaded")"
	gb10run other ""
	gb10row other gb10smmu-detect info && ! grep -qx gb10smmu "$T/gb10-other.loaded" && grep -qx nvidia "$T/gb10-other.loaded" && ok "gb10 rc: on another machine (device 0x2d04) gb10smmu.ko is staged and not loaded; nvidia is" || no "gb10 rc: another machine loaded: $(tr '\n' ' ' < "$T/gb10-other.loaded")"
	rm -f "$T/mods/gb10smmu.ko"; cp "$T/kitroot/SHA256.nosmmu" "$T/kitroot/SHA256.txt"
	gb10run missing "$T/stubs-gb10"
	gb10row missing gb10smmu-missing fail && ok "gb10 rc: a GB10 whose stage has no gb10smmu.ko is a failed row (gb10smmu-missing)" || no "gb10 rc: no gb10smmu-missing failure"
	[ ! -s "$T/gb10-missing.loaded" ] && ok "gb10 rc: nothing is loaded on a GB10 without gb10smmu.ko" || no "gb10 rc: modules loaded without gb10smmu.ko: $(tr '\n' ' ' < "$T/gb10-missing.loaded")"
	# the hand-over of the copy to the owner, on its own: the function of the rc script, taken out of it
	sed -n '/^own_run()/,/^}/p' "$KIT/nvidia_native_tools_testboot" > "$T/own_run.sh"
	if [ -s "$T/own_run.sh" ]; then
		. "$T/own_run.sh"
		nvidia_native_tools_testboot_owner=$(id -un)
		# a run directory that is a link in its place: the directory it points at must not be touched
		mkdir -p "$T/own-target"; chmod 0700 "$T/own-target"
		ln -s "$T/own-target" "$T/own-link"
		own_run "$T/own-link" "1:2" > "$T/own-link.out" 2>&1
		[ "$(stat -f %Lp "$T/own-target")" = 700 ] && ok "own_run: a run directory that is a link is not touched" || no "own_run: the directory the link points at is mode $(stat -f %Lp "$T/own-target")"
		# a file with more than one link is not given away: it is a file the owner could have planted
		printf 'planted\n' > "$T/own-sentinel"; chmod 0644 "$T/own-sentinel"
		mkdir -p "$T/own-dir"; printf 'x\n' > "$T/own-dir/f"; ln "$T/own-sentinel" "$T/own-dir/hard"
		own_run "$T/own-dir" "$(stat -f '%d:%i' "$T/own-dir")" > "$T/own-dir.out" 2>&1
		[ "$(stat -f %Lp "$T/own-sentinel")" = 644 ] && ok "own_run: a file with more than one link is left alone" || no "own_run: the planted link was given away: the sentinel is mode $(stat -f %Lp "$T/own-sentinel")"
		[ "$(stat -f %Lp "$T/own-dir/f")" = 600 ] && ok "own_run: the files of the run are 0600" || no "own_run: the file of the run is mode $(stat -f %Lp "$T/own-dir/f")"
		[ "$(stat -f %Lp "$T/own-dir")" = 700 ] && ok "own_run: the run directory is 0700" || no "own_run: the run directory is mode $(stat -f %Lp "$T/own-dir")"
		# a chown that fails: the message names the directory, and the run stays as it is
		mkdir -m 0700 "$T/own-fail"; printf 'x\n' > "$T/own-fail/f"
		nvidia_native_tools_testboot_owner=nosuchuserhere
		own_run "$T/own-fail" "$(stat -f '%d:%i' "$T/own-fail")" > "$T/own-fail.out" 2>&1
		grep -q "the run directory $T/own-fail could not be given to nosuchuserhere" "$T/own-fail.out" \
		    && ok "own_run: a failed chown says which directory could not be given" \
		    || no "own_run: the failed chown is not reported with the directory: $(cat "$T/own-fail.out")"
		[ "$(stat -f %Lp "$T/own-fail")" = 700 ] && ok "own_run: a failed chown leaves the run directory as it was" || no "own_run: the run directory is mode $(stat -f %Lp "$T/own-fail")"
		nvidia_native_tools_testboot_owner=$(id -un)
	else
		no "own_run: the function of the rc script could not be read"
	fi
	# a copy-out path with a symbolic link in it is refused; the run stays in the boot environment
	mkdir -p "$T/elsewhere"; ln -s "$T/elsewhere" "$T/linked"
	RUN2=$(rcrun "$T/work2" "$T/linked/out" "$T/return")
	reap_stub_children
	[ -z "$(ls "$T/elsewhere")" ] && grep -q 'COULD NOT copy' "$RUN2/rc.log" && ok "rc one-shot: a copy-out through a symbolic link is refused" || no "rc one-shot: the copy went through the symbolic link ($(ls "$T/elsewhere"))"
	# a failed return still leaves its record in the copy-out
	printf '#!/bin/sh\necho "bectl activate failed"\nexit 1\n' > "$T/return-bad"; chmod 0755 "$T/return-bad"
	RUN3=$(rcrun "$T/work3" "$T/copyout3" "$T/return-bad")
	reap_stub_children
	grep -q 'bectl activate failed' "$T/copyout3/$(basename "$RUN3")/testboot-return.txt" 2> /dev/null && ok "rc one-shot: a failed return is recorded in the copy-out" || no "rc one-shot: the failed return is not in the copy-out"
	# the chown of the copy fails: the log says which directory could not be given, and the run stays as it is
	echo > "$T/loaded"
	RC_CHOWN_FAIL=1; export RC_CHOWN_FAIL
	RUN3b=$(rcrun "$T/work3b" "$T/copyout3b" "$T/return")
	unset RC_CHOWN_FAIL
	reap_stub_children
	_c3b=$T/copyout3b/$(basename "$RUN3b")
	grep -q "the run directory $_c3b could not be given to kitowner" "$RUN3b/rc.log" 2> /dev/null \
	    && ok "rc one-shot: a failed chown of the copy says which directory could not be given" \
	    || no "rc one-shot: the failed chown is not reported with the directory: $(grep 'could not be given' "$RUN3b/rc.log" 2> /dev/null)"
	[ "$(stat -f %Lp "$_c3b" 2> /dev/null)" = 700 ] && ok "rc one-shot: a failed chown leaves the copy as it was" || no "rc one-shot: the copy is mode $(stat -f %Lp "$_c3b" 2> /dev/null)"
	# a module that does not load: the rows after it are not-run
	mkdir -p "$T/kfail"; printf '#!/bin/sh\necho "kldload: cannot load $1" >&2\nexit 1\n' > "$T/kfail/kldload"; chmod 0755 "$T/kfail/kldload"
	echo > "$T/loaded"
	RUN4=$(rcrun "$T/work4" "$T/copyout4" "$T/return" "$T/kfail")
	reap_stub_children
	_bad=
	for _r in gpu-node root-open gpu-verify nvidiactl-open modeset-open nvrm-info nvrm-info-native nvrm-info-no-new-module cuda-mem nvrm-s2-memory nvrm-s3-channel nvrm-s4-launch nvk-nvrm-vulkan; do
		[ "$(st "$_r" "$RUN4")" = not-run ] || _bad="$_bad $_r=$(st "$_r" "$RUN4")"
	done
	[ -z "$_bad" ] && ok "rc one-shot: after a failed load every later row is not-run" || no "rc one-shot: after a failed load:$_bad"
	# a dead-man timer that is not pending: nothing is loaded
	mkdir -p "$T/dmfail"; printf '#!/bin/sh\nexit 1\n' > "$T/dmfail/shutdown"; chmod 0755 "$T/dmfail/shutdown"
	echo > "$T/loaded"
	RC_SHUTDOWN=$T/dmfail/shutdown
	RUN5=$(rcrun "$T/work5" "$T/copyout5" "$T/return")
	unset RC_SHUTDOWN
	reap_stub_children
	[ -z "$(tr -d '\n' < "$T/loaded")" ] && [ "$(st deadman "$RUN5")" = fail ] && [ "$(st load-nvidia "$RUN5")" = not-run ] && grep -q '"verdict": "fail"' "$RUN5/summary.json" \
	    && ok "rc one-shot: without a pending dead-man timer nothing is loaded and the verdict is fail" || no "rc one-shot: dead-man not pending: loaded '$(tr '\n' ' ' < "$T/loaded")', deadman $(st deadman "$RUN5"), load-nvidia $(st load-nvidia "$RUN5")"
	# an evidence file that claims pass is not trusted
	cp "$T/kitroot/static-rows/render-uapi" "$T/render-uapi.save"; chmod u+w "$T/kitroot/static-rows/render-uapi"; printf 'pass\nplanted\n' > "$T/kitroot/static-rows/render-uapi"
	echo > "$T/loaded"
	RUN6=$(rcrun "$T/work6" "$T/copyout6" "$T/return")
	reap_stub_children
	cp "$T/render-uapi.save" "$T/kitroot/static-rows/render-uapi"
	[ "$(st render-uapi "$RUN6")" = error ] && ok "rc one-shot: a static row whose evidence says pass is an error" || no "rc one-shot: render-uapi with a planted pass is $(st render-uapi "$RUN6")"
	[ "$(st load-nvidia_gsp_ga10x_fw "$RUN4")" = fail ] && ok "rc one-shot: the failed load is a fail row" || no "rc one-shot: load-nvidia_gsp_ga10x_fw is $(st load-nvidia_gsp_ga10x_fw "$RUN4")"

	# Exact-pid cancellation: the recorded child dies, while an earlier same-named decoy stays alive.
	cat > "$T/return-hold" <<EOF
#!/bin/sh
_c=\$(tail -1 "$T/shutdown-children" 2> /dev/null)
printf '%s %s\n' "\$_c" "\$(ps -o uid= -o comm= -p "\$_c" 2> /dev/null | tr -d ' ')" > "$T/hold-seen"
exit 3
EOF
	chmod 0755 "$T/return-hold"; rm -f "$T/hold-seen"
	echo > "$T/loaded"
	"$SENT/shutdown-child/shutdown" 300 &
	DM_DECOY=$!
	RUNC=$(rcrun "$T/work-cancel" "$T/copyout-cancel" "$T/return-hold")
	_cancel_pid=$(sed -n 's/.*\[pid \([0-9][0-9]*\)\].*/\1/p' "$RUNC/deadman.txt" 2> /dev/null | head -1)
	case $_cancel_pid in
	'' | *[!0-9]*) no "exact-pid cancellation: no numeric child pid was recorded" ;;
	*)
		[ "$(cat "$T/hold-seen" 2> /dev/null)" = "$_cancel_pid $(id -u)shutdown" ] && ok "the recorded child $_cancel_pid was a live shutdown of ours just before the cancel" || no "the recorded child was not a live shutdown before the cancel: '$(cat "$T/hold-seen" 2> /dev/null)'"
		[ -z "$(ps -o uid= -o comm= -p "$_cancel_pid" 2> /dev/null | tr -d ' ')" ] && ok "exact-pid cancellation killed the recorded child $_cancel_pid" || no "exact-pid cancellation left child $_cancel_pid alive"
		[ "$(ps -o uid= -o comm= -p "$DM_DECOY" 2> /dev/null | tr -d ' ')" = "$(id -u)shutdown" ] && ok "exact-pid cancellation leaves the same-named decoy $DM_DECOY alive" || no "exact-pid cancellation killed or lost the decoy $DM_DECOY"
		grep -qF "killed only the confirmed dead-man shutdown pid $_cancel_pid" "$RUNC/results.jsonl" && ok "exact-pid cancellation records the confirmed pid" || no "exact-pid cancellation has no exact-pid row"
		;;
	esac
	grep -q 'nvidia_native_tools_testboot dead-man' "$T/shutdown-args" && ok "the foreground stub receives the dead-man wall message" || no "the foreground stub did not receive the dead-man wall message"
	reap_stub_children
	kill "$DM_DECOY" 2> /dev/null || :; wait "$DM_DECOY" 2> /dev/null || :; DM_DECOY=

	# A child that exited before cancellation is named in a fail row, and no other process is killed.
	cat > "$T/return-gone" <<EOF
#!/bin/sh
_gone=\$(tail -1 "$T/shutdown-children" 2> /dev/null)
case \$_gone in '' | *[!0-9]*) ;; *) kill "\$_gone" 2> /dev/null || : ;; esac
exit 3
EOF
	chmod 0755 "$T/return-gone"
	echo > "$T/loaded"
	RUNG=$(rcrun "$T/work-gone" "$T/copyout-gone" "$T/return-gone")
	grep -q '"row":"deadman-cancel","status":"fail","detail":"dead-man pid .* is no longer a shutdown owned by uid .*; killed nothing"' "$RUNG/results.jsonl" \
	    && ok "cancellation of an already-gone pid says so and kills nothing" || no "cancellation of an already-gone pid did not produce the refusal row"
	reap_stub_children
	# A pid with a leading zero is not the pid it looks like: the shell's ps reads "08" as the pid 8, so the dead-man
	# would be confirmed (and another process killed) on a pid the caller never named.  The stub ps answers for every
	# pid, so only the check itself can refuse one.
	mkdir -p "$T/psstub"
	printf '#!/bin/sh\necho "$(id -u)shutdown"\n' > "$T/psstub/ps"
	chmod 0755 "$T/psstub/ps"
	sed -n '/^dm_confirm[[:space:]]*()/,/^}/p' "$KIT/nvidia_native_tools_testboot" > "$T/dm_confirm.fn"
	[ -s "$T/dm_confirm.fn" ] && ok "the dead-man pid confirmation is in the rc script" || no "dm_confirm is missing from the rc script"
	sh -c 'PATH="$1:$PATH"; . "$2"; dm_confirm "$3" "$4"' dm "$T/psstub" "$T/dm_confirm.fn" 12345 "$(id -u)"
	[ $? -eq 0 ] && ok "the dead-man confirms a plain pid (control: the stub and the check agree)" || no "the dead-man refused the plain pid 12345: the stub or the check is wrong"
	for _p in 08 09 010 0; do
		sh -c 'PATH="$1:$PATH"; . "$2"; dm_confirm "$3" "$4"' dm "$T/psstub" "$T/dm_confirm.fn" "$_p" "$(id -u)"
		[ $? -ne 0 ] && ok "the dead-man confirms no pid with a leading zero ('$_p')" || no "the dead-man confirmed the pid '$_p': the shell's ps reads it as another pid"
	done
	# the dead-man minutes refuse a leading zero as well (that check was already there): the row fails, the run ends
	# and the return to the safe boot environment is called
	RC_EXTRA="nvidia_native_tools_testboot_deadman=08"
	RUND=$(rcrun "$T/work-dm08" "$T/copyout-dm08" "$T/return")
	RC_EXTRA=
	reap_stub_children
	_d=$(rowf "$RUND/summary.json" deadman detail 2> /dev/null)
	[ "$(st deadman "$RUND")" = fail ] && printf '%s' "$_d" | grep -q 'not a positive number of minutes' && [ "$(st done "$RUND")" = info ] && [ "$(cat "$T/returned" 2> /dev/null)" = "testboot-return cloudbsd-current" ] && ok "rc one-shot: a dead-man value with a leading zero ('08') fails the deadman row; the run ends and the return is called" || no "rc one-shot: the dead-man value '08': deadman '$(st deadman "$RUND")' $_d, done '$(st done "$RUND")', returned '$(cat "$T/returned" 2> /dev/null)'"

	# G3: replace the sole real-path literal in a copy, then run that copy as non-root with no override.
	RC_G3=$T/rc-g3-sentinel
	_real_count=$(grep -oF '/sbin/shutdown' "$KIT/nvidia_native_tools_testboot" | wc -l | tr -d ' ')
	_g3_ready=1
	if [ "$_real_count" != 1 ]; then
		no "G3 requires exactly one real shutdown path in the original, found $_real_count"
		_g3_ready=0
	else
		sed "s|/sbin/shutdown|$SENT2/real-shutdown|" "$KIT/nvidia_native_tools_testboot" > "$RC_G3"
		_copy_count=$(grep -oF '/sbin/shutdown' "$RC_G3" | wc -l | tr -d ' ')
		if [ "$_copy_count" != 0 ] || cmp -s "$KIT/nvidia_native_tools_testboot" "$RC_G3"; then
			no "G3 sentinel substitution did not make a distinct copy without the real path"
			_g3_ready=0
		else
			ok "G3 control copy has no real shutdown path and differs from the original"
		fi
	fi
	rm -f "$SENT2/hits"
	if [ "$_g3_ready" = 1 ]; then
		RC_SCRIPT=$RC_G3; RC_UNSET_SHUTDOWN=1
		RUN_G3=$(rcrun "$T/work-g3" "$T/copyout-g3" "$T/return-hold")
		unset RC_SCRIPT RC_UNSET_SHUTDOWN
		if [ -n "$RUN_G3" ] && [ -f "$RUN_G3/results.jsonl" ]; then
			grep -q '"row":"deadman","status":"fail","detail":"REFUSED: not calling shutdown: uid [0-9][0-9]* is not 0: this boot is NOT protected against a hang"' "$RUN_G3/results.jsonl" \
			    && ok "G3 non-root onestart refuses the real default, names uid, keeps the suffix" || no "G3 did not produce the uid refusal row: $(grep '"row":"deadman"' "$RUN_G3/results.jsonl")"
			[ "$(grep -c '"row":"deadman",' "$RUN_G3/results.jsonl")" = 1 ] && ok "G3 refusal writes one deadman row" || no "G3 refusal did not write exactly one deadman row"
			grep -q '"row":"deadman-cancel","status":"fail","detail":"no confirmed dead-man shutdown pid was recorded; killed nothing"' "$RUN_G3/results.jsonl" \
			    && ok "cancellation with no recorded pid says so and kills nothing" || no "cancellation with no recorded pid did not produce the refusal row"
		else
			no "G3 sentinel copy made no run directory"
		fi
		# at an rc boot (autoboot=yes) a stub override is ignored: the real conditions apply (here the uid fails), the stub is not called
		: > "$T/shutdown-args"
		RC_SCRIPT=$RC_G3; RC_EXTRA="autoboot=yes rc_fast=yes"
		RUN_F1=$(rcrun "$T/work-f1" "$T/copyout-f1" "$T/return")
		unset RC_SCRIPT RC_EXTRA
		reap_stub_children
		grep -q '"row":"deadman","status":"fail","detail":"REFUSED: not calling shutdown: uid [0-9][0-9]* is not 0' "$RUN_F1/results.jsonl" 2> /dev/null && [ ! -s "$T/shutdown-args" ] && [ ! -s "$SENT2/hits" ] \
		    && ok "at an rc boot the stub override is ignored: refused by the real conditions, stub never called" || no "the stub override was honoured at an rc boot: $(grep '"row":"deadman"' "$RUN_F1/results.jsonl" 2> /dev/null) args '$(cat "$T/shutdown-args")'"
		# a lock file stops the arm before shutdown is called
		: > "$T/shutdown-args"; : > "$T/lockf"
		RC_LOCK=$T/lockf
		RUN_F4=$(rcrun "$T/work-f4" "$T/copyout-f4" "$T/return")
		unset RC_LOCK
		reap_stub_children
		grep -q '"row":"deadman","status":"fail","detail":"the dead-man timer is not pending (lock file .* exists): shutdown was not called: this boot is NOT protected against a hang"' "$RUN_F4/results.jsonl" 2> /dev/null && [ ! -s "$T/shutdown-args" ] \
		    && ok "a lock file is checked before shutdown is called (stub not called)" || no "lock file: stub called or wrong row: $(grep '"row":"deadman"' "$RUN_F4/results.jsonl" 2> /dev/null) args '$(cat "$T/shutdown-args")'"
		# G3 (fix 3): an override that is not an absolute, executable, non-setuid file is not a stub: the real conditions apply (non-root: refused)
		cp "$nvidia_native_tools_testboot_shutdown" "$T/shutdown-stub-suid"; chmod 4755 "$T/shutdown-stub-suid"	# a file mode on our own copy of the stub
		for _ov in "true:true" "relative:stubs/shutdown-rel" "setuid:$T/shutdown-stub-suid"; do
			_on=${_ov%%:*}; _ow=${_ov#*:}
			: > "$T/shutdown-args"; rm -f "$SENT2/hits"
			RC_SCRIPT=$RC_G3; RC_SHUTDOWN=$_ow
			RUN_OV=$(rcrun "$T/work-ov-$_on" "$T/copyout-ov-$_on" "$T/return")
			unset RC_SCRIPT RC_SHUTDOWN
			reap_stub_children
			grep -q '"row":"deadman","status":"fail","detail":"REFUSED: not calling shutdown: ' "$RUN_OV/results.jsonl" 2> /dev/null && [ ! -s "$T/shutdown-args" ] && [ ! -e "$SENT2/hits" ] && [ ! -e "$SENT/hits" ] \
			    && ok "G3 override '$_ow' ($_on) is refused as non-root: REFUSED row, empty stub log, no sentinel hit" || no "G3 override $_on: wrong row or the stub/sentinel was reached: $(grep '"row":"deadman"' "$RUN_OV/results.jsonl" 2> /dev/null) args '$(cat "$T/shutdown-args")'"
		done
		rm -f "$T/shutdown-stub-suid"
	fi
	[ ! -s "$SENT2/hits" ] && ok "G3 refusal never reaches the substituted real-path sentinel" || no "G3 refusal reached the substituted real-path sentinel"

	# G5/M1: replacing the variable call with a bare command must hit the PATH sentinel.
	RC_M1=$T/rc-m1-bare
	sed 's/^\([[:space:]]*\)"\$nvidia_native_tools_testboot_shutdown" -r /\1shutdown -r /' "$KIT/nvidia_native_tools_testboot" > "$RC_M1"
	# The bare-call mutant runs only when the PATH sentinel is first and the real shutdown cannot be found before it
	_m1_path=$S:$PATH
	if [ "${PATH%%:*}" != "$SENT" ] || [ ! -x "$SENT/shutdown" ] || [ -e "$S/shutdown" ] || [ "$(PATH=$_m1_path command -v shutdown)" != "$SENT/shutdown" ]; then
		no "The PATH sentinel is not first with an executable shutdown: mutant M1 is not run"
	elif cmp -s "$KIT/nvidia_native_tools_testboot" "$RC_M1" || ! sh -n "$RC_M1"; then
		no "control: mutant M1 was not made as a distinct valid shell copy"
	else
		ok "The PATH sentinel is first and holds an executable shutdown before mutant M1 runs"
		: > "$SENT/hits"
		RC_SCRIPT=$RC_M1
		RUN_M1=$(rcrun "$T/work-m1" "$T/copyout-m1" "$T/return")
		unset RC_SCRIPT
		reap_stub_children
		if grep -q '^REACHED .*shutdown -r ' "$SENT/hits"; then
			ok "control: mutant M1 is seen"
		else
			no "control: mutant M1 is not seen"
		fi
		mv "$SENT/hits" "$T/mutant-M1.hits"
	fi

	# G5/M2: the same sentinel-only copy with its refusal block disabled must hit the second sentinel.
	RC_M2=$T/rc-m2-no-guard
	sed 's/if ! deadman_allowed; then/if false; then/' "$RC_G3" > "$RC_M2"
	if cmp -s "$RC_G3" "$RC_M2" || ! sh -n "$RC_M2"; then
		no "control: mutant M2 was not made as a distinct valid shell copy"
	else
		: > "$SENT2/hits"
		RC_SCRIPT=$RC_M2; RC_UNSET_SHUTDOWN=1
		RUN_M2=$(rcrun "$T/work-m2" "$T/copyout-m2" "$T/return")
		unset RC_SCRIPT RC_UNSET_SHUTDOWN
		reap_stub_children
		if grep -q '^REAL REACHED -r ' "$SENT2/hits"; then
			ok "control: mutant M2 is seen"
		else
			no "control: mutant M2 is not seen"
		fi
		mv "$SENT2/hits" "$T/mutant-M2.hits"
	fi

	# G5/M3: a planted pattern kill makes the same G4 static contract fail.  This copy is never run.
	RC_M3=$T/rc-m3-pattern-cancel
	sed '/^deadman_cancel()$/a\
\	pkill -f "nvidia_native_tools_testboot dead-man" > /dev/null 2>\&1 || :' "$KIT/nvidia_native_tools_testboot" > "$RC_M3"
	if cmp -s "$KIT/nvidia_native_tools_testboot" "$RC_M3"; then
		no "control: mutant M3 does not differ from the original"
	elif guard_static "$RC_M3" "$T/m3-static.out"; then
		no "control: mutant M3 survived G4"
	elif [ "$(cat "$T/m3-static.out")" = "pgrep/pkill remains" ]; then
		ok "control: mutant M3 is seen (G4 fails for the pkill rule only)"
	else
		no "control: mutant M3 failed G4 for another reason too: $(tr '\n' ';' < "$T/m3-static.out")"
	fi

	# G5/M4: the call rewritten as a bare call after "if !" is seen by the bare-call detector (and only that rule).  Never run.
	RC_M4=$T/rc-m4-if-bare
	sed 's/^\([[:space:]]*\)"\$nvidia_native_tools_testboot_shutdown" -r .*$/\1if ! shutdown -r "+$N" "m"; then :; fi/' "$KIT/nvidia_native_tools_testboot" > "$RC_M4"
	if cmp -s "$KIT/nvidia_native_tools_testboot" "$RC_M4"; then
		no "control: mutant M4 does not differ from the original"
	elif bare_shutdown "$KIT/nvidia_native_tools_testboot"; then
		no "control: the bare-call detector fires on the real rc script"
	elif bare_shutdown "$RC_M4"; then
		ok "control: mutant M4 is seen"
	else
		no "control: mutant M4 is not seen by the bare-call detector"
	fi

	# G1 (fix 3): quoted and evaluated calls are seen; the allowlisted lines, comments and row/echo/printf messages are not.  Never run.
	RC_M6=$T/rc-m6-sh-c
	{ cat "$KIT/nvidia_native_tools_testboot"; printf '%s\n' 'sh -c "shutdown -r now"'; } > "$RC_M6"
	RC_M7=$T/rc-m7-eval
	{ cat "$KIT/nvidia_native_tools_testboot"; printf '%s\n' "eval 'shutdown -r now'"; } > "$RC_M7"
	for _mm in M6:$RC_M6 M7:$RC_M7; do
		_mn=${_mm%%:*}; _mf=${_mm#*:}
		if cmp -s "$KIT/nvidia_native_tools_testboot" "$_mf"; then
			no "control: mutant $_mn does not differ from the original"
		elif bare_shutdown "$_mf" && [ "$(bare_shutdown_lines "$_mf" | wc -l | tr -d ' ')" = 1 ]; then
			ok "control: mutant $_mn is seen (only the planted line is reported)"
		else
			no "control: mutant $_mn is not seen by the bare-call detector: '$(bare_shutdown_lines "$_mf")'"
		fi
	done
	RC_CLEAN=$T/rc-clean-words
	{
		cat "$KIT/nvidia_native_tools_testboot"
		printf '%s\n' '# a comment: shutdown -r now, then if ! shutdown -r +1' \
		    'row deadman fail "message with shutdown -r now and sh -c shutdown in it"' \
		    'echo "shutdown -r now" >&2' \
		    "printf '%s\\n' 'eval shutdown -r now'"
	} > "$RC_CLEAN"
	if cmp -s "$KIT/nvidia_native_tools_testboot" "$RC_CLEAN"; then
		no "control: the clean-words copy does not differ from the original"
	elif bare_shutdown "$RC_CLEAN"; then
		no "control: the detector flags comments, allowlisted lines or row/echo/printf messages: '$(bare_shutdown_lines "$RC_CLEAN")'"
	else
		ok "control: comments, the allowlisted lines and row/echo/printf messages that hold the word shutdown are not flagged"
	fi

# --- the uvm rows: a native nvidia-uvm.ko staged by make-be.sh -u and -t is loaded after nvidia.ko,
# its three rows run, and it is unloaded again --------------------------------------------------------------------
mkuvm() {	# mkuvm <dir> <nvidia-uvm.ko to stage>: the three uvm-bsd programs as FreeBSD ELF stand-ins, and the hash list
	rm -rf "$1"; mkdir -p "$1/src"
	cat > "$1/src/ioctl.c" <<'EOF'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
int main(void) {
	const char *m = getenv("FAKE_UVM");
	if (m != NULL && strcmp(m, "ioctl-hang") == 0) sleep(60);
	if (m != NULL && strcmp(m, "ioctl-fail") == 0) { puts("FAIL ioctl.c:1: a check failed"); puts("uvm_ioctl_test: 3 passed, 1 failed"); return 1; }
	puts("uvm_ioctl_test: 7 passed, 0 failed");
	return 0;
}
EOF
	cat > "$1/src/probe.c" <<'EOF'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv) {
	const char *m = getenv("FAKE_UVM");
	int i;
	printf("{\"args\":\"");
	for (i = 1; i < argc; i++) printf("%s ", argv[i]);
	puts("\"}");
	puts("{\"row\":\"stranger\",\"ok\":true,\"expected\":\"refused\",\"refusal\":true}");
	if (m == NULL || strcmp(m, "probe-nopos") != 0)
		puts("{\"row\":\"owner\",\"ok\":true,\"expected\":\"not refused\",\"refusal\":false}");
	if (m != NULL && strcmp(m, "probe-notok") == 0) puts("{\"row\":\"x\",\"ok\":false}");
	puts("{\"summary\":true}");
	return 0;
}
EOF
	cat > "$1/src/race.c" <<'EOF'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
int main(int argc, char **argv) {
	const char *m = getenv("FAKE_UVM");
	int n, i;
	printf("{\"args\":\"");
	for (i = 1; i < argc; i++) printf("%s ", argv[i]);
	puts("\"}");
	if (m != NULL && strcmp(m, "race-hang") == 0) sleep(60);
	for (n = 1; n <= 5; n++)
		printf("{\"schema\":\"uvm-owner-race/1\",\"loop\":%d,\"what\":\"w%d\",\"iterations_a\":10,\"iterations_b\":10,\"open_failed\":0,\"failed\":false,\"vacuous\":%s}\n",
		    n, n, (m != NULL && strcmp(m, "race-vacuous") == 0 && n == 3) ? "true" : "false");
	return 0;
}
EOF
	cc -o "$1/uvm_ioctl_test" "$1/src/ioctl.c" && cc -o "$1/uvm_owner_probe" "$1/src/probe.c" && cc -o "$1/uvm_owner_race" "$1/src/race.c" || return 1
	rm -rf "$1/src"
	: > "$1/SHA256.txt"
	for _uf in uvm_ioctl_test uvm_owner_probe uvm_owner_race; do printf 'SHA256 (%s) = %s\n' "$_uf" "$(sha256 -q "$1/$_uf")" >> "$1/SHA256.txt"; done
	if [ -n "${2:-}" ]; then cp "$2" "$1/nvidia-uvm.ko"; chmod u+w "$1/nvidia-uvm.ko"; printf 'SHA256 (nvidia-uvm.ko) = %s\n' "$(sha256 -q "$1/nvidia-uvm.ko")" >> "$1/SHA256.txt"; fi
}
UVMT=$T/uvm-tests
if mkuvm "$UVMT" "$STAGE/nvidia.ko"; then
	_u=$(guard_uvm_stage "$UVMT"); _us=$?
	[ "$_us" = 0 ] && [ "$(printf '%s\n' "$_u" | grep -c .)" = 4 ] && ok "guard_uvm_stage: the module and the three programs, each equal to its hash, pass and are listed" || no "guard_uvm_stage: the good directory gave $_us: $_u"
	cp -R "$UVMT" "$T/uvm-bad1"; printf 'x' >> "$T/uvm-bad1/uvm_owner_race"
	_u=$(guard_uvm_stage "$T/uvm-bad1"); _us=$?
	[ "$_us" = 1 ] && printf '%s' "$_u" | grep -q 'uvm_owner_race differs from the list' && ok "guard_uvm_stage: a program that differs from its hash fails and is named" || no "guard_uvm_stage: the changed program gave $_us: $_u"
	cp -R "$UVMT" "$T/uvm-bad2"; rm "$T/uvm-bad2/uvm_owner_probe"
	_u=$(guard_uvm_stage "$T/uvm-bad2"); _us=$?
	[ "$_us" = 1 ] && printf '%s' "$_u" | grep -q 'missing .*uvm_owner_probe' && ok "guard_uvm_stage: a listed program that is missing fails" || no "guard_uvm_stage: the missing program gave $_us: $_u"
	cp -R "$UVMT" "$T/uvm-bad3"; grep -v 'nvidia-uvm.ko' "$T/uvm-bad3/SHA256.txt" > "$T/uvm-bad3/x"; mv "$T/uvm-bad3/x" "$T/uvm-bad3/SHA256.txt"
	_u=$(guard_uvm_stage "$T/uvm-bad3"); _us=$?
	[ "$_us" = 1 ] && printf '%s' "$_u" | grep -q 'does not list nvidia-uvm.ko' && ok "guard_uvm_stage: a list without the module fails" || no "guard_uvm_stage: the short list gave $_us: $_u"

	# make-be.sh: a native module with its programs is staged (and has no static rows); the refusals
	_UB=$T/uvm-be; _UBK=$T/native-uvm.ko; cp "$STAGE/nvidia.ko" "$_UBK"
	mkclone "$T/clone-uvm/root"
	env GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-uvm/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -m "$STAGE" -u "$_UBK" -t "$UVMT" -D 20990110 > "$T/mb-uvm.out" 2>&1
	expect_msg 0 $? "make-be.sh: a native nvidia-uvm.ko with its test programs is accepted" "$(tail -3 "$T/mb-uvm.out")"
	_R2=$T/clone-uvm/root; _M2=$_R2/boot/modules.nvnative-test/uvm
	for _uf in nvidia-uvm.ko uvm_ioctl_test uvm_owner_probe uvm_owner_race SHA256.txt; do
		[ -f "$_M2/$_uf" ] && ok "make-be.sh: uvm/$_uf is installed" || no "make-be.sh: uvm/$_uf is not installed"
	done
	cmp -s "$_UBK" "$_M2/nvidia-uvm.ko" && ok "make-be.sh: the installed nvidia-uvm.ko is the one given with -u" || no "make-be.sh: uvm/nvidia-uvm.ko differs from -u"
	for _r in uvm-ioctl-suite uvm-owner-probe uvm-owner-race; do
		[ ! -e "$_R2/usr/local/share/nvidia-native-tools-test/static-rows/$_r" ] && ok "make-be.sh: a native module leaves no static row for $_r (the boot runs it)" || no "make-be.sh: a static row for $_r exists although the module is native"
	done
	[ -f "$_R2/usr/local/share/nvidia-native-tools-test/static-rows/prime-import" ] && ok "make-be.sh: the PRIME row stays a static row" || no "make-be.sh: no static row for prime-import"
	grep -q '^uvm rows: ' "$T/mb-uvm.out" && ok "make-be.sh says that the uvm rows run at boot" || no "make-be.sh does not say that the uvm rows run at boot"
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$_R2" -U -s "$SHAFILE" > "$T/cb-uvm.out" 2>&1
	_cbf=$(grep '^FAIL' "$T/cb-uvm.out" | grep -v 'differs from the one of commit' | grep -v 'the clone records' | grep -v 'does not equal its VENDOR pin' | grep -v "$ENV_FAIL_RE")
	[ -z "$_cbf" ] && ok "check-be.sh: a clone with a native uvm/ passes every check but the commit comparison" || no "check-be.sh on the clone with uvm/: $_cbf"
	grep -q '^ok   uvm/ holds the module, the three programs and the list' "$T/cb-uvm.out" && grep -q '^ok   row uvm-owner-race runs at boot' "$T/cb-uvm.out" && ok "check-be.sh: uvm/ and the missing static rows are checked" || no "check-be.sh did not check uvm/: $(grep uvm "$T/cb-uvm.out" | head -3)"
	# a Linux-dependent module in uvm/ is a FAIL; so is a changed program, an extra file, a symbolic link
	mkdir -p "$T/uvm-stubs-linux"
	cat > "$T/uvm-stubs-linux/kldxref" <<'EOF'
#!/bin/sh
for _d do :; done
for _k in "$_d"/*; do
	_n=${_k##*/}; printf '  module %s\n    depends on kernel.\n' "${_n%.ko}"
	case $_n in nvidia-uvm.ko) printf '    depends on linux64elf.\n' ;; esac
done
EOF
	chmod 0755 "$T/uvm-stubs-linux/kldxref"
	env NVNT_TEST_PATH="$T/uvm-stubs-linux" TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$_R2" -U -s "$SHAFILE" > "$T/cb-uvm-linux.out" 2>&1
	grep -q '^FAIL uvm/nvidia-uvm.ko depends on .*linux64elf' "$T/cb-uvm-linux.out" && ok "check-be.sh: a Linux-dependent nvidia-uvm.ko in uvm/ is a FAIL" || no "check-be.sh did not FAIL on a Linux-dependent nvidia-uvm.ko: $(grep -i 'uvm' "$T/cb-uvm-linux.out" | head -3)"
	chmod u+w "$_M2" "$_M2"/*; printf 'x' >> "$_M2/uvm_owner_race"
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$_R2" -U -s "$SHAFILE" > "$T/cb-uvm-hash.out" 2>&1
	grep -q '^FAIL uvm/: .*uvm_owner_race differs from the list' "$T/cb-uvm-hash.out" && ok "check-be.sh: a changed uvm program is a FAIL" || no "check-be.sh did not FAIL on a changed uvm program"
	cp "$UVMT/uvm_owner_race" "$_M2/uvm_owner_race"; : > "$_M2/extra"
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$_R2" -U -s "$SHAFILE" > "$T/cb-uvm-extra.out" 2>&1
	grep -q '^FAIL uvm/ does not hold exactly' "$T/cb-uvm-extra.out" && ok "check-be.sh: an extra file in uvm/ is a FAIL" || no "check-be.sh did not FAIL on an extra file in uvm/"
	rm -f "$_M2/extra"

	# make-be.sh refusals: a native module without its programs, programs without a native module, a Linux module
	# with programs, a program that differs from its hash, a program that is missing
	mkclone "$T/clone-uvm2/root"
	env GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-uvm2/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -m "$STAGE" -u "$_UBK" -D 20990111 > "$T/mb-uvm2.out" 2>&1
	expect 1 $? "make-be.sh refuses a native nvidia-uvm.ko without -t"
	grep -q 'need the uvm-bsd test programs' "$T/mb-uvm2.out" && ok "make-be.sh: the refusal of a native module without -t says what is missing" || no "make-be.sh: the refusal text is $(cat "$T/mb-uvm2.out" | tail -2)"
	env GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-uvm2/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -m "$STAGE" -t "$UVMT" -D 20990111 > "$T/mb-uvm3.out" 2>&1
	expect 2 $? "make-be.sh refuses -t without -u"
	[ -f "$T/synthetic-uvm.ko" ] || no "the Linux-dependent control module of the earlier test is missing"
	mkclone "$T/clone-uvm3/root"
	env GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-uvm3/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 NVNT_TEST_PATH="$T/classify-stub" GB10_WORK="$WORK" sh "$KIT/make-be.sh" -m "$STAGE" -u "$T/synthetic-uvm.ko" -t "$UVMT" -D 20990112 > "$T/mb-uvm4.out" 2>&1
	expect 1 $? "make-be.sh refuses -t with a Linux-dependent nvidia-uvm.ko (it is never installed)"
	grep -q 'needs-linux' "$T/mb-uvm4.out" && ok "make-be.sh: the refusal names the status needs-linux" || no "make-be.sh: refusal text is $(tail -2 "$T/mb-uvm4.out")"
	grep -q 'drop -t' "$T/mb-uvm4.out" && ok "make-be.sh: the -t refusal says to drop -t or pass a native module" || no "make-be.sh: the -t refusal does not say what to do: $(tail -2 "$T/mb-uvm4.out")"
	mkclone "$T/clone-uvm5/root"
	env GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-uvm5/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -m "$STAGE" -d "$_UBK" -D 20990114 > "$T/mb-uvm7.out" 2>&1
	[ "$(head -1 "$T/clone-uvm5/root/usr/local/share/nvidia-native-tools-test/static-rows/prime-import" 2> /dev/null)" = not-available ] && grep -q 'no PRIME row' "$T/clone-uvm5/root/usr/local/share/nvidia-native-tools-test/static-rows/prime-import" && ok "make-be.sh: a native -d module gives the PRIME row not-available (never the status native)" || no "make-be.sh: the PRIME row of a native -d module is $(head -1 "$T/clone-uvm5/root/usr/local/share/nvidia-native-tools-test/static-rows/prime-import" 2> /dev/null)"
	cp -R "$UVMT" "$T/uvm-bad4"; printf 'x' >> "$T/uvm-bad4/uvm_ioctl_test"
	mkclone "$T/clone-uvm4/root"
	env GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-uvm4/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -m "$STAGE" -u "$_UBK" -t "$T/uvm-bad4" -D 20990113 > "$T/mb-uvm5.out" 2>&1
	expect 1 $? "make-be.sh refuses a uvm test program that differs from its hash"
	cp -R "$UVMT" "$T/uvm-bad5"; rm "$T/uvm-bad5/uvm_owner_probe"
	env GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-uvm4/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -m "$STAGE" -u "$_UBK" -t "$T/uvm-bad5" -D 20990113 > "$T/mb-uvm6.out" 2>&1
	expect 1 $? "make-be.sh refuses a missing uvm test program"
	grep -q 'uvm_owner_probe is missing' "$T/mb-uvm6.out" && ok "make-be.sh: the missing program is named" || no "make-be.sh: refusal text is $(tail -2 "$T/mb-uvm6.out")"

	# the one-shot with uvm/ staged, run in the foreground with stubbed system commands
	mkdir -p "$T/uvm-stubs"
	cat > "$T/uvm-stubs/kldunload" <<EOF
#!/bin/sh
echo "\$*" >> "$T/kldunload.log"
grep -vx "\$1" "$T/loaded" > "$T/loaded.new"; mv "$T/loaded.new" "$T/loaded"
EOF
	cat > "$T/uvm-stubs/chroot" <<'EOF'
#!/bin/sh
# the stand-in of chroot(8) -u nobody -g GID / prog: the host test is not root, so it runs the program as it is
echo "$*" >> "$CHROOT_ARGS"
while [ "$#" -gt 0 ]; do case $1 in -u | -g) shift 2 ;; /) shift; break ;; *) break ;; esac; done
exec "$@"
EOF
	# kldstat as the kernel prints it: the file and, below it, the module record of the same module
	cat > "$T/uvm-stubs/kldstat" <<EOF
#!/bin/sh
if [ "\$*" = "-v" ]; then
	"$S/kldstat" -v
	if grep -qx nvidia-uvm "$T/loaded"; then echo "                1 nvidia_uvm"; fi
	exit 0
fi
exec "$S/kldstat" "\$@"
EOF
	# stat(1) for the RM node: the group of the fake node is FAKE_NODE_GROUP ("gid,name", default 44,video), whatever /dev/null has
	cat > "$T/uvm-stubs/stat" <<'EOF'
#!/bin/sh
for _a do :; done
case $_a in */nvidiactl) [ -e "$_a" ] && { echo "${FAKE_NODE_GROUP:-44,video}" | tr , ' '; exit 0; } ;; esac
exec /usr/bin/stat "$@"
EOF
	cat > "$T/uvm-stubs/timeout" <<'TMEOF'
#!/bin/sh
# records what reaches timeout(1) (the real one runs): the test reads the deadline each program was given
echo "$*" >> "$TIMEOUT_LOG"
exec /usr/bin/timeout "$@"
TMEOF
	TIMEOUT_LOG=$T/timeout.log; export TIMEOUT_LOG
	CHROOT_ARGS=$T/chroot.args; export CHROOT_ARGS
	chmod 0755 "$T/uvm-stubs/kldunload" "$T/uvm-stubs/chroot" "$T/uvm-stubs/kldstat" "$T/uvm-stubs/stat" "$T/uvm-stubs/timeout"
	uvmrun() {	# uvmrun <name> <FAKE_UVM mode or -> <mods dir> [extra rc variables]: one run; sets URUN to the run directory
		: > "$T/loaded"; : > "$T/kldunload.log"; : > "$T/chroot.args"; : > "$T/timeout.log"; rm -f "$T/returned"
		ln -sf /dev/null "$T/dev/nvidia-uvm"
		RC_EXTRA="FAKE_UVM=${2:--} nvidia_native_tools_testboot_mods=$3 ${4:-}"
		RC_OWNER=kitowner
		URUN=$(rcrun "$T/work-$1" "$T/copyout-$1" "$T/return" "${5:-$T/uvm-stubs}")
		RC_EXTRA=
		reap_stub_children
	}
	ust() { /usr/local/bin/python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); print([r["status"] for r in d["rows"] if r["name"]==sys.argv[2]][0])' "$URUN/summary.json" "$1" 2> /dev/null; }
	_UM=$T/mods-uvm; rm -rf "$_UM"; cp -R "$T/mods" "$_UM"; mkdir "$_UM/uvm"; cp "$UVMT"/nvidia-uvm.ko "$UVMT"/uvm_ioctl_test "$UVMT"/uvm_owner_probe "$UVMT"/uvm_owner_race "$UVMT"/SHA256.txt "$_UM/uvm/"
	uvmrun good - "$_UM"
	if [ -z "$URUN" ]; then no "the uvm one-shot made no run directory: $(cat "$T/work-good.out")"; else
		for _p in uvm-node-group:pass ko-native-nvidia-uvm:pass load-nvidia-uvm:pass uvm-node:pass env-uvm-loaded:pass env-uvm-delta:pass uvm-ioctl-suite:pass uvm-owner-probe:pass uvm-owner-race:pass uvm-leftovers:pass uvm-unload:pass env-uvm-unloaded-delta:pass env-after-delta:pass done:info; do
			_r=${_p%%:*}; _w=${_p#*:}; _g=$(ust "$_r")
			[ "$_g" = "$_w" ] && ok "uvm one-shot: row $_r is $_w" || no "uvm one-shot: row $_r is '${_g:-missing}', wanted $_w ($(grep "\"row\":\"$_r\"" "$URUN/results.jsonl" | tail -1 | cut -c1-240))"
		done
		_ln() { grep -n "\"row\":\"$1\"" "$URUN/results.jsonl" | head -1 | cut -d: -f1; }
		[ "$(_ln load-nvidia-modeset)" -lt "$(_ln load-nvidia-uvm)" ] && [ "$(_ln load-nvidia-uvm)" -lt "$(_ln uvm-ioctl-suite)" ] && [ "$(_ln uvm-owner-race)" -lt "$(_ln uvm-unload)" ] && ok "uvm one-shot: nvidia-uvm.ko is loaded after nvidia-modeset.ko, the rows run, then it is unloaded" || no "uvm one-shot: the order of the load, the rows and the unload is wrong"
		_ng=44
		grep -q -- "-u nobody -g $_ng /" "$T/chroot.args" && grep -q -- "-g $_ng " "$URUN/uvm-owner-probe.out" && grep -q -- "-g $_ng " "$URUN/uvm-owner-race.out" && ok "uvm one-shot: the ioctl suite, the probe and the race loops are given the group of the RM nodes ($_ng), read from the node" || no "uvm one-shot: the node group $_ng is not passed: chroot '$(cat "$T/chroot.args")', probe '$(head -1 "$URUN/uvm-owner-probe.out")'"
		grep -q 'nvidia_uvm' "$URUN/env-uvm-loaded.kldstat" && ok "uvm one-shot: the listing holds the file and the module record of nvidia-uvm (the delta compares them as one module)" || no "uvm one-shot: the kldstat stub printed no module record"
		[ "$(cat "$T/kldunload.log")" = "nvidia-uvm" ] && ok "uvm one-shot: the only module unloaded is nvidia-uvm" || no "uvm one-shot: kldunload calls: $(cat "$T/kldunload.log")"
		grep -q 'nvidia-uvm' "$T/loaded" && no "uvm one-shot: nvidia-uvm is still loaded at the end" || ok "uvm one-shot: nvidia-uvm is not loaded at the end"
		[ -f "$URUN/uvm-ioctl-suite.execs" ] && [ -f "$URUN/uvm-owner-probe.execs" ] && grep -q '/uvm/uvm_ioctl_test is a FreeBSD-branded ELF' "$URUN/uvm-ioctl-suite.execs" && ok "uvm one-shot: the ioctl suite and the probe are traced (the exec check saw the program)" || no "uvm one-shot: no exec record of the ioctl suite"
		grep -q '"row":"uvm-ioctl-suite","status":"pass"' "$URUN/results.jsonl" && [ ! -e "$T/kitroot/static-rows/uvm-ioctl-suite.used" ] && ok "uvm one-shot: the uvm rows come from the run, not from a static row" || no "uvm one-shot: static row used"
	fi
	# a failing program fails its row only; the module is still unloaded
	for _c in "ioctl-fail:uvm-ioctl-suite:1 check(s) failed" "probe-nopos:uvm-owner-probe:no positive owner row" "probe-notok:uvm-owner-probe:not ok" "race-vacuous:uvm-owner-race:loop 3 did too little"; do
		_m=${_c%%:*}; _rest=${_c#*:}; _r=${_rest%%:*}; _pat=${_rest#*:}
		uvmrun "f-$_m" "$_m" "$_UM"
		_g=$(ust "$_r"); _d=$(rowf "$URUN/summary.json" "$_r" detail)
		[ "$_g" = fail ] && printf '%s' "$_d" | grep -q "$_pat" && ok "uvm one-shot: $_m fails row $_r with its reason" || no "uvm one-shot: $_m gave $_r '$_g': $_d"
		[ "$(ust uvm-unload)" = pass ] && [ "$(ust done)" = info ] && ok "uvm one-shot: after $_m the module is unloaded and the run completes" || no "uvm one-shot: after $_m the run did not unload or complete"
	done
	# the group of the RM nodes cannot be read (no nvidiactl): the rows are not run, the module is not loaded
	rm -rf "$T/dev-nogrp"; mkdir -p "$T/dev-nogrp"; ln -s /dev/null "$T/dev-nogrp/nvidia1"; ln -s /dev/null "$T/dev-nogrp/nvidia-modeset"; ln -s /dev/null "$T/dev-nogrp/nvidia-uvm"
	uvmrun nogrp - "$_UM" "nvidia_native_tools_testboot_devdir=$T/dev-nogrp"
	[ "$(ust uvm-node-group)" = fail ] && [ "$(ust uvm-ioctl-suite)" = not-run ] && ! grep -q 'nvidia-uvm' "$T/loaded" && ok "uvm one-shot: an unreadable node group fails uvm-node-group and runs no uvm row" || no "uvm one-shot: no node group: '$(ust uvm-node-group)' ioctl '$(ust uvm-ioctl-suite)'"
	# the group of the RM nodes is refused when it is gid 0 / wheel (the privileged groups), and when it is not one the
	# administrator expects; nothing is loaded and no uvm row runs; a group in the expected set is accepted
	for _c in "0,wheel:privileged" "5,operator:privileged" "9,kmem:privileged" "200,gpu:not in the expected set"; do
		_gv=${_c%%:*}; _gp=${_c#*:}
		uvmrun "grp-${_gv%%,*}" "-" "$_UM" "FAKE_NODE_GROUP=$_gv"
		_d=$(rowf "$URUN/summary.json" uvm-node-group detail)
		[ "$(ust uvm-node-group)" = fail ] && printf '%s' "$_d" | grep -q "$_gp" && [ "$(ust uvm-ioctl-suite)" = not-run ] && ! grep -q 'nvidia-uvm' "$T/loaded" && [ ! -s "$T/chroot.args" ] && ok "uvm one-shot: the node group '$_gv' fails closed ($_gp): no uvm row runs, nothing is loaded" || no "uvm one-shot: the node group '$_gv': '$(ust uvm-node-group)' $_d, ioctl '$(ust uvm-ioctl-suite)'"
	done
	uvmrun grp2 - "$_UM" "FAKE_NODE_GROUP=200,gpu nvidia_native_tools_testboot_node_groups=video,gpu"
	[ "$(ust uvm-node-group)" = pass ] && [ "$(ust uvm-ioctl-suite)" = pass ] && ok "uvm one-shot: a group named in nvidia_native_tools_testboot_node_groups is accepted" || no "uvm one-shot: the expected group 'gpu' gave '$(ust uvm-node-group)' / ioctl '$(ust uvm-ioctl-suite)'"
	uvmrun grp3 - "$_UM" "FAKE_NODE_GROUP=200,gpu nvidia_native_tools_testboot_node_groups=video,200"
	[ "$(ust uvm-node-group)" = pass ] && ok "uvm one-shot: an expected group can be named by its number" || no "uvm one-shot: the group given by number gave '$(ust uvm-node-group)'"
	# a group number with a leading zero is refused before it is used: "00" is gid 0 (the privileged group) written in
	# another way, and the rule that refuses gid 0 compares the number as it is, so it would not see it.  The row says
	# what the number is (the privileged group) and where the administrator changes it (hw.nvidia.gpu_gid), and it does
	# not call the group an unknown value: it is known, it is just written in a way the kit cannot use.  The group is
	# read, so the node exists; nothing is loaded and no uvm row runs, and the run goes on to the return.
	uvmrun grp-lz - "$_UM" "FAKE_NODE_GROUP=00,gpu nvidia_native_tools_testboot_node_groups=video,gpu"
	_d=$(rowf "$URUN/summary.json" uvm-node-group detail)
	[ "$(ust uvm-node-group)" = fail ] && printf '%s' "$_d" | grep -q 'privileged' && printf '%s' "$_d" | grep -q 'hw.nvidia.gpu_gid' && ! printf '%s' "$_d" | grep -q 'unknown value' && [ "$(ust uvm-ioctl-suite)" = not-run ] && ! grep -q 'nvidia-uvm' "$T/loaded" && [ ! -s "$T/chroot.args" ] && [ "$(ust done)" = info ] && [ "$(cat "$T/returned" 2> /dev/null)" = "testboot-return cloudbsd-current" ] && ok "uvm one-shot: a node group with a leading zero ('00') is refused: the row names the privileged group and hw.nvidia.gpu_gid, no uvm row runs, nothing is loaded, no test user is given the group, and the run ends with the return" || no "uvm one-shot: the node group '00,gpu': '$(ust uvm-node-group)' $_d, ioctl '$(ust uvm-ioctl-suite)', done '$(ust done)', returned '$(cat "$T/returned" 2> /dev/null)', loaded $(cat "$T/loaded")"
	# a group that is not a number at all is refused the same way
	uvmrun grp-nan - "$_UM" "FAKE_NODE_GROUP=gpu,video nvidia_native_tools_testboot_node_groups=video"
	_d=$(rowf "$URUN/summary.json" uvm-node-group detail)
	[ "$(ust uvm-node-group)" = fail ] && printf '%s' "$_d" | grep -q 'is not a number' && [ "$(ust uvm-ioctl-suite)" = not-run ] && ! grep -q 'nvidia-uvm' "$T/loaded" && [ ! -s "$T/chroot.args" ] && ok "uvm one-shot: a node group that is not a number ('gpu') is refused: no uvm row runs, nothing is loaded" || no "uvm one-shot: the node group 'gpu,video': '$(ust uvm-node-group)' $_d, ioctl '$(ust uvm-ioctl-suite)', loaded $(cat "$T/loaded")"
	# a privileged group is refused by its own rule even when the administrator names it in _node_groups: the allow-list
	# would accept it, so this is the case where the privileged rule is the only guard
	for _c in "0,wheel:video,wheel" "5,operator:video,operator" "2,kmem:video,kmem" "3,sys:video,3" "4,tty:tty"; do
		_gv=${_c%%:*}; _gl=${_c#*:}
		uvmrun "grpp-${_gv%%,*}" "-" "$_UM" "FAKE_NODE_GROUP=$_gv nvidia_native_tools_testboot_node_groups=$_gl"
		_d=$(rowf "$URUN/summary.json" uvm-node-group detail)
		[ "$(ust uvm-node-group)" = fail ] && printf '%s' "$_d" | grep -q 'privileged group' && [ "$(ust uvm-ioctl-suite)" = not-run ] && ! grep -q 'nvidia-uvm' "$T/loaded" && [ ! -s "$T/chroot.args" ] && ok "uvm one-shot: the privileged group '$_gv' is refused although _node_groups names it ($_gl): nothing is loaded, no uvm row runs" || no "uvm one-shot: the privileged group '$_gv' with _node_groups=$_gl: '$(ust uvm-node-group)' $_d, ioctl '$(ust uvm-ioctl-suite)', loaded $(cat "$T/loaded")"
	done
	# a value that is not a number in the deadline arithmetic fails the race row (a bad race duration: that row only; a bad
	# probe deadline: every row that would run a program, see the pt loop above): the shell survives, the run ends, the
	# return to the safe boot environment is called.  A value that is not a number, a value that is out of range and a
	# value with a leading zero are three faults, and the row says which one it is.  A value that is not a number at all
	# is not a number with a leading zero: "08x" stays invalid when the zero is taken away, so the row must not tell
	# the operator to write it without one.
	for _c in "nvidia_native_tools_testboot_uvm_race_seconds=20s" "nvidia_native_tools_testboot_probe_timeout=abc" "nvidia_native_tools_testboot_uvm_race_seconds=" \
	    "nvidia_native_tools_testboot_uvm_race_seconds=08x" "nvidia_native_tools_testboot_probe_timeout=08s"; do
		uvmrun "num-$(printf %s "$_c" | tr -c 'A-Za-z0-9' _)" - "$_UM" "$_c"
		_d=$(rowf "$URUN/summary.json" uvm-owner-race detail)
		[ "$(ust uvm-owner-race)" = fail ] && printf '%s' "$_d" | grep -q 'is not a number' && ! printf '%s' "$_d" | grep -q 'has a leading zero' && [ "$(ust done)" = info ] && [ "$(cat "$T/returned" 2> /dev/null)" = "testboot-return cloudbsd-current" ] && ok "uvm one-shot: $_c fails the race row only; the run ends and the return is called" || no "uvm one-shot: $_c: race '$(ust uvm-owner-race)' $_d, done '$(ust done)', returned '$(cat "$T/returned" 2> /dev/null)'"
		[ "$(ust uvm-unload)" = pass ] && ok "uvm one-shot: with $_c the module is still unloaded" || no "uvm one-shot: with $_c the unload is '$(ust uvm-unload)'"
	done
	for _c in "nvidia_native_tools_testboot_uvm_race_seconds=0" "nvidia_native_tools_testboot_uvm_race_seconds=99999999" "nvidia_native_tools_testboot_probe_timeout=0"; do
		uvmrun "num-$(printf %s "$_c" | tr -c 'A-Za-z0-9' _)" - "$_UM" "$_c"
		_d=$(rowf "$URUN/summary.json" uvm-owner-race detail)
		[ "$(ust uvm-owner-race)" = fail ] && printf '%s' "$_d" | grep -q 'is out of range' && [ "$(ust done)" = info ] && [ "$(cat "$T/returned" 2> /dev/null)" = "testboot-return cloudbsd-current" ] && ok "uvm one-shot: $_c fails the race row only; the run ends and the return is called" || no "uvm one-shot: $_c: race '$(ust uvm-owner-race)' $_d, done '$(ust done)', returned '$(cat "$T/returned" 2> /dev/null)'"
		[ "$(ust uvm-unload)" = pass ] && ok "uvm one-shot: with $_c the module is still unloaded" || no "uvm one-shot: with $_c the unload is '$(ust uvm-unload)'"
	done
	# a value with more digits than the range has is out of range, and it is refused before the shell's integer
	# comparison sees it: that comparison answers "out of range" on the terminal and writes a diagnostic, and the
	# check is there to keep the return path whole.  The row says out of range and the run goes on to the return.
	uvmrun num-big - "$_UM" "nvidia_native_tools_testboot_uvm_race_seconds=99999999999999999999"
	_d=$(rowf "$URUN/summary.json" uvm-owner-race detail)
	[ "$(ust uvm-owner-race)" = fail ] && printf '%s' "$_d" | grep -q 'is out of range' && [ -s "$URUN/rc.log" ] && ! grep -q ': out of range' "$URUN/rc.log" && [ "$(ust done)" = info ] && [ "$(cat "$T/returned" 2> /dev/null)" = "testboot-return cloudbsd-current" ] && ok "uvm one-shot: a 20-digit race value fails the race row as out of range, without an integer diagnostic, and the return is called" || no "uvm one-shot: a 20-digit race value: race '$(ust uvm-owner-race)' $_d, done '$(ust done)', returned '$(cat "$T/returned" 2> /dev/null)', the run said: $(grep ': out of range' "$T/work-num-big.out" 2> /dev/null | head -1)"
	[ "$(ust uvm-unload)" = pass ] && ok "uvm one-shot: with a 20-digit race value the module is still unloaded" || no "uvm one-shot: with a 20-digit race value the unload is '$(ust uvm-unload)'"
	# a number with a leading zero is refused by the same check, and it must be: the shell's arithmetic reads "08" as an
	# octal constant, "08" is not a valid one, and the arithmetic then ends the shell (and with it the return to the
	# safe boot environment); "010" is a valid octal constant but the wrong number (10 written as octal is 8).  The row
	# fails, the run ends, the return is called: the shell is not ended.  The row says the value has a leading zero and
	# does not call it out of range: "010" is a number and it is in range.  "00" is refused as well: it is a leading
	# zero, and the zero itself is not a number of seconds.
	for _c in "nvidia_native_tools_testboot_uvm_race_seconds=08" "nvidia_native_tools_testboot_uvm_race_seconds=09" "nvidia_native_tools_testboot_uvm_race_seconds=010" \
	    "nvidia_native_tools_testboot_uvm_race_seconds=00" "nvidia_native_tools_testboot_probe_timeout=08" "nvidia_native_tools_testboot_probe_timeout=09" \
	    "nvidia_native_tools_testboot_probe_timeout=010" "nvidia_native_tools_testboot_probe_timeout=00"; do
		uvmrun "lz-$(printf %s "$_c" | tr -c 'A-Za-z0-9' _)" - "$_UM" "$_c"
		_d=$(rowf "$URUN/summary.json" uvm-owner-race detail)
		[ "$(ust uvm-owner-race)" = fail ] && printf '%s' "$_d" | grep -q 'has a leading zero: write it without a leading zero' && ! printf '%s' "$_d" | grep -q 'is out of range' && [ "$(ust done)" = info ] && [ "$(cat "$T/returned" 2> /dev/null)" = "testboot-return cloudbsd-current" ] && ok "uvm one-shot: $_c fails the race row only; the run ends and the return is called" || no "uvm one-shot: $_c: race '$(ust uvm-owner-race)' $_d, done '$(ust done)', returned '$(cat "$T/returned" 2> /dev/null)', summary $([ -f "$URUN/summary.json" ] && echo present || echo missing)"
		[ "$(ust uvm-unload)" = pass ] && ok "uvm one-shot: with $_c the module is still unloaded" || no "uvm one-shot: with $_c the unload is '$(ust uvm-unload)'"
	done
	# the deadline (_probe_timeout) is validated ONCE and every program runs under the validated value only.  timeout(1)
	# reads 0, 00, 0s, 0.0 and nan as "no limit", so a hanging program would hold the run, and the return to the safe boot
	# environment, for ever.  For each of these values, and for -1, an empty value and a value above the bound, all three
	# uvm rows fail and say the program is not started (the stand-in programs and chroot leave no trace: they never ran),
	# the unload still runs under the default, the run ends, and the return is called.  The control is the same run with
	# a good value, which starts every program (below, "num-ok").
	uvmrun num-ok - "$_UM" "nvidia_native_tools_testboot_probe_timeout=30"
	[ "$(ust uvm-ioctl-suite)" = pass ] && [ "$(ust uvm-owner-probe)" = pass ] && [ "$(ust uvm-owner-race)" = pass ] && [ -s "$T/chroot.args" ] && [ -e "$URUN/uvm-owner-probe.out" ] && grep -q -- '^-k 5 30 chroot .*uvm_ioctl_test' "$T/timeout.log" && grep -q -- '^-k 5 30 .*uvm_owner_probe' "$T/timeout.log" && grep -q -- '^-k 5 130 .*uvm_owner_race' "$T/timeout.log" && grep -q -- '^-k 5 30 kldunload nvidia-uvm$' "$T/timeout.log" && ! grep -q "FAIL BOOT_PROBE_TIMEOUT" "$URUN/nvrm-info/results.txt" && ok "uvm one-shot: with a good deadline (30) the three programs are started and pass, under timeout -k 5 30 (the race 5 x 20 + 30 = 130, the unload 30; control of the deadline tests)" || no "uvm one-shot: the control with a deadline of 30: ioctl '$(ust uvm-ioctl-suite)', probe '$(ust uvm-owner-probe)', race '$(ust uvm-owner-race)'"
	_ptn=0
	for _v in 0 00 0s 0.0 nan -1 '' 86401 9223372036854775808 18446744073709551617; do
		_ptn=$((_ptn + 1))
		uvmrun "pt$_ptn" - "$_UM" "nvidia_native_tools_testboot_probe_timeout=$_v"
		_bad=
		case $_v in 00) _pp='has a leading zero' ;; 0 | 86401 | 9223372036854775808 | 18446744073709551617) _pp='is out of range' ;; *) _pp='is not a number' ;; esac
		for _r in uvm-ioctl-suite uvm-owner-probe uvm-owner-race; do
			_d=$(rowf "$URUN/summary.json" "$_r" detail)
			[ "$(ust "$_r")" = fail ] && printf '%s' "$_d" | grep -qE "$_pp.*the program is not started" && [ ! -e "$URUN/$_r.out" ] || _bad="$_bad $_r('$(ust "$_r")': $_d)"
		done
		[ -z "$_bad" ] && [ ! -s "$T/chroot.args" ] && ok "uvm one-shot: a deadline of '$_v' fails the three uvm rows and none of the programs is started" || no "uvm one-shot: a deadline of '$_v':$_bad chroot '$(cat "$T/chroot.args")'"
		[ -z "$(grep -v 'kldunload nvidia-uvm$' "$T/timeout.log")" ] && grep -q "FAIL BOOT_PROBE_TIMEOUT='invalid' is not a number" "$URUN/nvrm-info/results.txt" && [ "$(ust nvrm-info)" = fail ] && grep -q "^== .*nvidia_native_tools_testboot_probe_timeout" "$URUN/rc.log" && ok "uvm one-shot: with a deadline of '$_v' timeout(1) is called for nothing but the unload, and the nvrm-info probes are refused by their own check" || no "uvm one-shot: with a deadline of '$_v' timeout(1) was called with: $(grep -v 'kldunload nvidia-uvm$' "$T/timeout.log" | head -3 | tr '\n' ';'); nvrm-info: $(grep BOOT_PROBE_TIMEOUT "$URUN/nvrm-info/results.txt" | head -1)"
		[ "$(ust done)" = info ] && [ "$(cat "$T/returned" 2> /dev/null)" = "testboot-return cloudbsd-current" ] && ok "uvm one-shot: with a deadline of '$_v' the run ends and the return is called" || no "uvm one-shot: with a deadline of '$_v': done '$(ust done)', returned '$(cat "$T/returned" 2> /dev/null)'"
		[ "$(ust uvm-unload)" = pass ] && [ "$(cat "$T/kldunload.log")" = nvidia-uvm ] && grep -q -- '^-k 5 120 kldunload nvidia-uvm$' "$T/timeout.log" && rowf "$URUN/summary.json" uvm-unload detail | grep -q 'the default 120 s' && ok "uvm one-shot: with a deadline of '$_v' the module is still unloaded, under the default deadline (timeout -k 5 120)" || no "uvm one-shot: with a deadline of '$_v' the unload is '$(ust uvm-unload)'"
	done
	# the case the value is for: a program that never returns, with a deadline of no limit, must not hold the run
	uvmrun pt-hang ioctl-hang "$_UM" "nvidia_native_tools_testboot_probe_timeout=0"
	_d=$(rowf "$URUN/summary.json" uvm-ioctl-suite detail)
	[ "$(ust uvm-ioctl-suite)" = fail ] && printf '%s' "$_d" | grep -q 'the program is not started' && [ "$(ust done)" = info ] && [ "$(cat "$T/returned" 2> /dev/null)" = "testboot-return cloudbsd-current" ] && ok "uvm one-shot: a hanging ioctl suite with a deadline of 0 is not started, and the run reaches the return" || no "uvm one-shot: the hanging ioctl suite with a deadline of 0: '$(ust uvm-ioctl-suite)' $_d, done '$(ust done)'"
	# an unload that never returns is stopped at its own deadline: a failed row, then the run goes on to the return
	rm -rf "$T/uvm-stubs-hang"; cp -R "$T/uvm-stubs" "$T/uvm-stubs-hang"
	printf '#!/bin/sh\nexec sleep 60\n' > "$T/uvm-stubs-hang/kldunload"; chmod 0755 "$T/uvm-stubs-hang/kldunload"
	uvmrun unl - "$_UM" "nvidia_native_tools_testboot_probe_timeout=2" "$T/uvm-stubs-hang"
	_d=$(rowf "$URUN/summary.json" uvm-unload detail)
	[ "$(ust uvm-unload)" = fail ] && printf '%s' "$_d" | grep -q 'stopped after 2 s' && [ "$(ust done)" = info ] && [ "$(cat "$T/returned" 2> /dev/null)" = "testboot-return cloudbsd-current" ] && ok "uvm one-shot: a hanging unload is stopped at its deadline, recorded as a fail, and the run goes on to the return" || no "uvm one-shot: the hanging unload: '$(ust uvm-unload)' $_d, done '$(ust done)', returned '$(cat "$T/returned" 2> /dev/null)'"
	# a program that hangs is stopped at its deadline and its row says so
	uvmrun hang "ioctl-hang" "$_UM" "nvidia_native_tools_testboot_probe_timeout=2"
	_d=$(rowf "$URUN/summary.json" uvm-ioctl-suite detail)
	[ "$(ust uvm-ioctl-suite)" = fail ] && printf '%s' "$_d" | grep -q 'stopped after 2 s' && ok "uvm one-shot: a hanging ioctl suite is stopped at its deadline and the row says so" || no "uvm one-shot: the hang gave '$(ust uvm-ioctl-suite)': $_d"
	uvmrun hang2 "race-hang" "$_UM" "nvidia_native_tools_testboot_probe_timeout=2 nvidia_native_tools_testboot_uvm_race_seconds=1"
	_d=$(rowf "$URUN/summary.json" uvm-owner-race detail)
	[ "$(ust uvm-owner-race)" = fail ] && printf '%s' "$_d" | grep -q 'stopped after 7 s' && ok "uvm one-shot: hanging race loops are stopped after 5 x seconds + the deadline and the row says so" || no "uvm one-shot: the race hang gave '$(ust uvm-owner-race)': $_d"
	# a missing test program is a failed row naming the file; the others still run; nothing crashes
	_UM2=$T/mods-uvm-missing; rm -rf "$_UM2"; cp -R "$_UM" "$_UM2"; rm "$_UM2/uvm/uvm_owner_race"
	uvmrun miss - "$_UM2"
	_d=$(rowf "$URUN/summary.json" uvm-owner-race detail)
	[ "$(ust uvm-owner-race)" = fail ] && printf '%s' "$_d" | grep -q 'uvm_owner_race is missing' && ok "uvm one-shot: a missing test program is a failed row that names it" || no "uvm one-shot: the missing program gave '$(ust uvm-owner-race)': $_d"
	[ "$(ust uvm-ioctl-suite)" = pass ] && [ "$(ust uvm-owner-probe)" = pass ] && [ "$(ust uvm-unload)" = pass ] && [ "$(ust done)" = info ] && ok "uvm one-shot: with a program missing the other rows still run and the module is unloaded" || no "uvm one-shot: a missing program stopped the other rows"
	# a changed program is a failed row (not run)
	_UM3=$T/mods-uvm-hash; rm -rf "$_UM3"; cp -R "$_UM" "$_UM3"; printf 'x' >> "$_UM3/uvm/uvm_ioctl_test"
	uvmrun hash - "$_UM3"
	_d=$(rowf "$URUN/summary.json" uvm-ioctl-suite detail)
	[ "$(ust uvm-ioctl-suite)" = fail ] && printf '%s' "$_d" | grep -q 'not the hash' && ok "uvm one-shot: a test program that is not its hash is a failed row" || no "uvm one-shot: the changed program gave '$(ust uvm-ioctl-suite)': $_d"
	# a module that is not its hash is never loaded
	_UM4=$T/mods-uvm-kohash; rm -rf "$_UM4"; cp -R "$_UM" "$_UM4"; chmod u+w "$_UM4/uvm/nvidia-uvm.ko"; printf 'x' >> "$_UM4/uvm/nvidia-uvm.ko"
	uvmrun kohash - "$_UM4"
	[ "$(ust load-nvidia-uvm)" = fail ] && [ "$(ust uvm-ioctl-suite)" = not-run ] && ! grep -q 'nvidia-uvm' "$T/loaded" && ok "uvm one-shot: a module that is not its hash is not loaded, and its rows are not run" || no "uvm one-shot: the changed module: load '$(ust load-nvidia-uvm)', ioctl '$(ust uvm-ioctl-suite)', loaded $(cat "$T/loaded")"
	# a Linux-dependent module that reaches the boot is refused: ko-native-nvidia-uvm fails, nothing is loaded
	cp "$T/uvm-stubs/kldunload" "$T/uvm-stubs/chroot" "$T/uvm-stubs/stat" "$T/uvm-stubs/kldstat" "$T/uvm-stubs-linux/"
	uvmrun linux - "$_UM" "" "$T/uvm-stubs-linux"
	_d=$(rowf "$URUN/summary.json" ko-native-nvidia-uvm detail)
	[ "$(ust ko-native-nvidia-uvm)" = fail ] && printf '%s' "$_d" | grep -q 'linux64elf' && ! grep -q 'nvidia-uvm' "$T/loaded" && [ "$(ust uvm-ioctl-suite)" = not-run ] && [ ! -s "$T/kldunload.log" ] && ok "uvm one-shot: a Linux-dependent nvidia-uvm.ko is refused at boot: never loaded, its rows not run, nothing unloaded" || no "uvm one-shot: the Linux-dependent module: ko-native '$(ust ko-native-nvidia-uvm)' $_d, ioctl '$(ust uvm-ioctl-suite)', loaded $(cat "$T/loaded")"
	[ "$(ust done)" = info ] && ok "uvm one-shot: the run with a refused module still completes" || no "uvm one-shot: the refused module run did not complete"
	# without uvm/ the three rows stay static rows, as before, and nothing is loaded or unloaded for them
	uvmrun nouvm - "$T/mods"
	[ "$(ust uvm-ioctl-suite)" = not-available ] && [ ! -s "$T/kldunload.log" ] && ! grep -q 'nvidia-uvm' "$T/loaded" && ok "uvm one-shot: without uvm/ the uvm rows are static rows and nothing is loaded or unloaded" || no "uvm one-shot: without uvm/ the ioctl row is '$(ust uvm-ioctl-suite)'"
	# a module in an NVK stage list is refused (the .ko exemption is the uvm stage's only)
	mknvk "$T/nvk-ko"; cp "$STAGE/nvidia.ko" "$T/nvk-ko/lib/evil.ko"; printf 'SHA256 (lib/evil.ko) = %s\n' "$(sha256 -q "$T/nvk-ko/lib/evil.ko")" >> "$T/nvk-ko/SHA256.txt"
	_u=$(guard_nvk_stage "$T/nvk-ko"); _us=$?
	[ "$_us" = 1 ] && printf '%s' "$_u" | grep -q 'is a module' && ok "guard_nvk_stage: a .ko in the NVK list is refused" || no "guard_nvk_stage: a .ko in the list gave $_us: $_u"
else
	no "mkuvm could not build the uvm stand-ins (cc)"
fi
fi

# (g) static checks
for _f in make-be.sh check-be.sh bare-shutdown-check.sh guard.sh nvidia_native_tools_testboot gpu-detect.sh testboot-return; do
	sh -n "$KIT/$_f" && ok "$_f is valid sh" || no "$_f has a syntax error"
done
sh -n "$repo/tests/libnvrm/build-probes.sh" && ok "build-probes.sh is valid sh" || no "build-probes.sh has a syntax error"
/usr/local/bin/python3 -I -c "import sys; compile(open(sys.argv[1]).read(), sys.argv[1], \"exec\")" "$KIT/summarize.py" 2> /dev/null && ok "summarize.py compiles" || no "summarize.py does not compile"
grep -v '^[[:space:]]*#' "$KIT/nvidia_native_tools_testboot" | grep -vxE '[[:space:]]*if timeout -k 5 "\$_ut" kldunload nvidia-uvm > "\$OUT/nvidia-uvm-unload\.txt" 2>&1; then[[:space:]]*' | grep -vxE '[[:space:]]*timeout -k 5 "\$PT" kldunload -n "\$2" > "\$OUT/\$1\.unload-\$2\.txt" 2>&1	# check-be: driver-unload[[:space:]]*' | grep -E 'kldload[^"]*linux|kldunload|bectl activate' > /dev/null && no "the rc script loads a linux module by a literal name, unloads other than through the nvidia-uvm line and drv_unload, or activates a BE" || ok "the rc script loads no linux module by a literal name, unloads only through the nvidia-uvm line and drv_unload, activates no BE"
# the filter that allows the one unload of nvidia-uvm exempts that exact line only: an rc script that adds another unload, a
# Linux load or a BE activation on the same line, or elsewhere, is still caught (the filter of check-be.sh, run on copies)
rc_allow_filter() { grep -v '^[[:space:]]*#' "$1" | grep -vxE '[[:space:]]*if timeout -k 5 "\$_ut" kldunload nvidia-uvm > "\$OUT/nvidia-uvm-unload\.txt" 2>&1; then[[:space:]]*' | grep -vxE '[[:space:]]*timeout -k 5 "\$PT" kldunload -n "\$2" > "\$OUT/\$1\.unload-\$2\.txt" 2>&1	# check-be: driver-unload[[:space:]]*' | grep -Eq 'kldload[^"]*linux|kldunload|bectl activate'; }
rc_allow_filter "$KIT/nvidia_native_tools_testboot" && no "the allow filter flags the real rc script" || ok "the allow filter passes the real rc script (the unload of nvidia-uvm and the one of drv_unload, nothing else)"
for _v in 'kldunload nvidia-uvm; kldunload nvidia' 'kldload linux64 && kldunload nvidia-uvm' 'kldunload nvidia-uvm && bectl activate x' 'kldunload nvidia' '	if timeout -k 5 "$PT" kldunload -n "$2" > "$OUT/$1.unload-$2.txt" 2>&1; then kldunload nvidia; fi'; do
	{ cat "$KIT/nvidia_native_tools_testboot"; printf '%s\n' "$_v"; } > "$T/rc-allow-copy"
	rc_allow_filter "$T/rc-allow-copy" && ok "the allow filter catches an rc script with the line: $_v" || no "the allow filter lets through: $_v"
done
# the README states the rule of the guard, not the history of the change that made it
grep -n '2026-11-23' "$repo/README.md" > /dev/null && no "the README tells the history of the guard instead of its rule" || ok "the README states the rule of the guard, not the history of the change"

# G4: run the complete static contract on the real rc, not on either sentinel copy.
if guard_static "$KIT/nvidia_native_tools_testboot" "$T/g4-static.out"; then
	ok "G4 static real-path, boot/BE/marker, exact-pid and no-pattern-kill checks pass"
else
	no "G4 static checks failed: $(tr '\n' ';' < "$T/g4-static.out")"
fi

# the pure decision function, run as a table; every single-condition failure refuses, only the all-true row passes
_dm_want="1 1 1 1 1 1 1 1 0"
_dm_got=$(dm_table "$KIT/nvidia_native_tools_testboot")
[ "$_dm_got" = "$_dm_want" ] && ok "dm_decide table: every single-condition failure refuses, only the all-true row returns 0 ($_dm_got)" || no "dm_decide table is '$_dm_got', not '$_dm_want'"
_mk_mutant() {	# _mk_mutant <name> <sed expression>: a copy of the rc with one decision condition changed, cmp-checked distinct
	sed "$2" "$KIT/nvidia_native_tools_testboot" > "$T/rc-mut-$1"
	if cmp -s "$KIT/nvidia_native_tools_testboot" "$T/rc-mut-$1"; then no "control: dm_decide mutant $1 does not differ from the original"; return 1; fi
	_got=$(dm_table "$T/rc-mut-$1")
	if [ "$_got" != "$_dm_want" ]; then ok "control: dm_decide mutant $1 is seen as a wrong table ($_got)"; else no "control: dm_decide mutant $1 gives the right table: it is not seen"; fi
}
_mk_mutant uid-dropped 's/if \[ "\$1" != 0 \]; then/if false; then/'
_mk_mutant autoboot-flipped 's/if \[ "\$2" != yes \]; then/if [ "$2" = yes ]; then/'
_mk_mutant rc_fast-dropped 's/if \[ "\$3" != yes \]; then/if false; then/'
_mk_mutant be-dropped 's/if \[ -z "\$6" \] || \[ "\$6" != "\$5" \]; then/if false; then/'

# G6: make-be.sh has no shutdown command; a planted command proves the check can fail.
if grep -v '^[[:space:]]*#' "$KIT/make-be.sh" | sed 's/"[^"]*"//g' | grep -Eq '(^|[;&|()])[[:space:]]*shutdown([[:space:]]|$)'; then
	no "G6 make-be.sh contains a shutdown command"
else
	ok "G6 make-be.sh contains no shutdown command"
fi
{ cat "$KIT/make-be.sh"; printf '\nshutdown -r +1 "planted G6 control"\n'; } > "$T/make-be-shutdown-mutant"
if grep -v '^[[:space:]]*#' "$T/make-be-shutdown-mutant" | sed 's/"[^"]*"//g' | grep -Eq '(^|[;&|()])[[:space:]]*shutdown([[:space:]]|$)'; then
	ok "G6 control: a planted make-be.sh shutdown command is seen"
else
	no "G6 control: a planted make-be.sh shutdown command is not seen"
fi

# G2: M1's deliberate hit was moved aside after its control; any other PATH-sentinel hit is a failure.
if [ ! -s "$SENT/hits" ]; then
	ok "G2 no unexpected path reached the shutdown sentinel"
else
	no "G2 unexpected shutdown sentinel hits: $(cat "$SENT/hits")"
fi

# the boot comparison against the real boot capture of 2026-11-22: its own result is counted here
_bf=$(sh "$repo/tests/libnvrm/boot_fixture_test.sh" "$T" 2>&1); _bfrc=$?
printf '%s\n' "$_bf" | grep '^skipped '
[ "$_bfrc" = 0 ] && ok "boot_fixture_test.sh: boot_compare.py fails the old capture, passes the derived one, fails every mutation ($(printf '%s\n' "$_bf" | grep -c '^ok') ok)" || no "boot_fixture_test.sh: $_bfrc failure(s): $(printf '%s\n' "$_bf" | grep '^FAIL' | head -3)"

# the documented standalone run (no argument) works on a fresh checkout, which has no tmp/, and says so when it cannot
_fc=$T/fresh-checkout
mkdir -p "$_fc/tests/libnvrm" "$_fc/tests/data" "$_fc/lib/libnvrm"
cp "$repo/tests/libnvrm/boot_fixture_test.sh" "$repo/tests/libnvrm/boot_compare.py" "$repo/tests/libnvrm/boot_bar_test.py" "$repo/tests/libnvrm/board-altra-rtx5060ti.env" "$_fc/tests/libnvrm/"
cp -R "$repo/tests/data/nvrm-info-boot-20261122T095018Z" "$_fc/tests/data/"
# the chip family table: the boot fixture test translates the recorded family
# value to the chip family this table gives for the classes of the capture
cp -R "$repo/lib/libnvrm/chips" "$_fc/lib/libnvrm/"
cp "$repo/SOURCES" "$_fc/"
_fo=$(cd "$_fc" && sh tests/libnvrm/boot_fixture_test.sh 2>&1); _forc=$?
printf '%s\n' "$_fo" | grep '^skipped '
[ "$_forc" = 0 ] && [ -d "$_fc/tmp" ] && printf '%s\n' "$_fo" | grep -q '^== boot_fixture_test: 0 failures' && ok "boot_fixture_test.sh with no argument on a checkout without tmp/ runs and exits 0" || no "boot_fixture_test.sh with no argument on a fresh checkout: rc=$_forc: $(printf '%s\n' "$_fo" | tail -2)"
_fo=$(sh "$repo/tests/libnvrm/boot_fixture_test.sh" /dev/null/nope 2>&1); _forc=$?
[ "$_forc" = 99 ] && printf '%s\n' "$_fo" | grep -q 'cannot create a scratch directory under /dev/null/nope' && ok "boot_fixture_test.sh: a scratch directory that cannot be made exits 99 with a message (not a failure count)" || no "boot_fixture_test.sh with an unusable scratch dir: rc=$_forc: $_fo"

# make-be.sh's EXIT trap with a scratch directory the clone's umount has already emptied of its mount point: exit status
# of the run is kept (0) and the scratch directory goes (it used to exit 1 and leave /var/run/nvnt.* behind)
_cl=$T/cleanup-fn.sh
sed -n '/^cleanup() {$/,/^}$/p' "$KIT/make-be.sh" > "$_cl"
_sd=$T/cleanup-scratch; mkdir -p "$_sd"; : > "$_sd/devd-loaders.txt"; : > "$_sd/rc-offenders.txt"
sh -c 'set -eu; . "$1"; BE_MADE=1; BE_DONE=1; BE=x; BECTL=false; SCRATCH=$2; MNTBASE=$2; MNT=$2/root; SR=$2/static-rows; trap cleanup EXIT; exit 0' sh "$_cl" "$_sd" > "$T/cleanup-run.out" 2>&1; _clrc=$?
[ "$_clrc" = 0 ] && [ ! -e "$_sd" ] && ok "make-be.sh: the EXIT cleanup of a good run exits 0 and removes the scratch directory (mount point already gone)" || no "make-be.sh cleanup: rc=$_clrc, scratch left: $(ls "$_sd" 2>&1) $(cat "$T/cleanup-run.out")"
sh -c 'set -eu; . "$1"; BE_MADE=1; BE_DONE=1; BE=x; BECTL=false; SCRATCH=$2; MNTBASE=$2; MNT=$2/root; SR=$2/static-rows; trap cleanup EXIT; exit 7' sh "$_cl" "$T/cleanup-scratch2" > "$T/cleanup-run2.out" 2>&1; _clrc=$?
[ "$_clrc" = 7 ] && ok "make-be.sh: the EXIT cleanup keeps a failing run's exit status" || no "make-be.sh cleanup: a run that exits 7 left rc=$_clrc"

_skipped=$({ wc -l < "$T/skipped.rows"; } 2> /dev/null | tr -d ' ')
echo "native_tools_kit_test: $pass passed, $fail failed, ${_skipped:-0} skipped"
[ "$fail" = 0 ]

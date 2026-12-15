#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# drm_golden_testboot_test.sh - the test-boot kit of the arm64 golden
# (tests/drm-golden-testboot, Track #2381) in its dry run: the rc script runs
# with _harness set, which swaps the real host for canned pciconf, sysctl and
# kldstat answers, the scripted ioctl layer of tests/drm-golden for the driver,
# a stub for the seat tool and a stub for testboot-return.  No module is loaded,
# no device is opened and nothing reboots.  summarize.sh then reads the run.
#
# Run: sh tests/drm_golden_testboot_test.sh   (TMPDIR must name a scratch directory)
set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
KIT=${DRM_GOLDEN_KIT:-$REPO/tests/drm-golden-testboot}	# DRM_GOLDEN_KIT: another copy of the kit, to see a case fail on it
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
W=$(mktemp -d "$TMPDIR/drm-golden-testboot-test.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT HUP INT QUIT TERM

FAILS=0
ok() { printf 'ok   %s\n' "$1"; }
bad() { FAILS=$((FAILS + 1)); printf 'FAIL %s\n' "$1"; }

DRIVER_MAJOR=580
NVIDIA_LINE='vgapci0@pci0:1:0:0:	class=0x030000 rev=0xa1 hdr=0x00 vendor=0x10de device=0x2d04 subvendor=0x1043 subdevice=0x8a1e'
OTHER_LINE='vgapci1@pci0:3:0:0:	class=0x030000 rev=0xcf hdr=0x00 vendor=0x1002 device=0x747e subvendor=0x1002 subdevice=0x0e0b'

for f in drm_golden_testboot summarize.sh stage_root.sh; do
	sh -n "$KIT/$f" 2> /dev/null && ok "$f parses" || bad "$f does not parse"
done
HEADSHA=$(git -C "$REPO" rev-parse HEAD)

# bare shutdown: the kit never calls shutdown(8); testboot-return is the one way back.
. "$REPO/tests/seat-drm-testboot/bare-shutdown-check.sh"
[ -z "$(bare_shutdown_lines "$KIT/drm_golden_testboot")" ] \
	&& ok "the rc script never calls shutdown" || bad "the rc script has a bare shutdown call"

# mkdigests DIR COMMIT: the digest list of the staged modules of DIR (what stage_root.sh writes), for COMMIT.
mkdigests() {
	{
		for _m in nvidia nvidia-modeset nvidia-drm; do
			[ -f "$1/mods/$_m/$_m.ko" ] && printf 'SHA256 (%s/%s.ko) = %s\n' "$_m" "$_m" "$(sha256 -q "$1/mods/$_m/$_m.ko")"
		done
		printf 'COMMIT = %s\n' "$2"
	} > "$1/digests"
	chmod 644 "$1/digests"
}

# once DIR: the return program ran exactly once.
once() { [ "$(cat "$1/return.count" 2> /dev/null | wc -l | tr -d ' ')" = 1 ]; }
never() { [ ! -e "$1/return.count" ] && [ ! -e "$1/return.args" ]; }

# mkharness DIR [pciconf lines...]: a dry-run host with a staged module set, a seat stub and a
# testboot-return stub that records whether the results were complete when it was called.
mkharness() {
	_d=$1
	shift
	mkdir -p "$_d/h/sysctl" "$_d/h/sysctl-tree" "$_d/mods" "$_d/logs"
	printf '%s\n' "$@" > "$_d/h/pciconf.txt"
	printf '%s\n' "$DRIVER_MAJOR" > "$_d/h/sysctl/hw.nvidia.version_major"
	printf 'hw.nvidiadrm.modeset: 1\n' > "$_d/h/sysctl-tree/hw.nvidiadrm"
	printf 'hw.nvidiamodeset.seat_granted: 0\n' > "$_d/h/sysctl-tree/hw.nvidiamodeset"
	printf 'Id Refs Address Size Name\n 1 1 0x1 0x1 nvidia-drm.ko\n' > "$_d/h/kldstat-v.txt"
	printf 'crw-rw----  1 0 5 0x1 /dev/dri/card1\n' > "$_d/h/nodes.txt"
	printf revoked > "$_d/h/seat.state"
	cat > "$_d/h/seat-tool" <<'SEAT'
#!/bin/sh
if [ "$1" = grant ]; then printf granted > "$DRM_GOLDEN_FAKE_SEAT"; else printf revoked > "$DRM_GOLDEN_FAKE_SEAT"; fi
SEAT
	for _m in nvidia nvidia-modeset nvidia-drm; do
		mkdir -p "$_d/mods/$_m"
		printf 'ko %s\n' "$_m" > "$_d/mods/$_m/$_m.ko"
	done
	mkdigests "$_d" "$HEADSHA"
	cat > "$_d/return.sh" <<RET
#!/bin/sh
echo "\$*" > "$_d/return.args"
echo called >> "$_d/return.count"
if grep -q '"row":"done"' "$_d"/logs/drm-golden-*/results.jsonl; then echo complete > "$_d/return.state"; else echo incomplete > "$_d/return.state"; fi
exit \${RETURN_EXIT:-0}
RET
	chmod 755 "$_d/return.sh" "$_d/h/seat-tool"
}

# runkit DIR [VAR=VALUE...]: the rc script in its dry run.
runkit() {
	_d=$1
	shift
	env drm_golden_testboot_harness="$_d/h" drm_golden_testboot_user="$(id -un)" \
	    drm_golden_testboot_repo="$REPO" drm_golden_testboot_moddir="$_d/mods" \
	    drm_golden_testboot_logroot="$_d/logs" drm_golden_testboot_digests="$_d/digests" \
	    drm_golden_testboot_return="$_d/return.sh" \
	    drm_golden_testboot_version="$_d/none" "$@" sh "$KIT/drm_golden_testboot" onestart > "$_d/kit.out" 2>&1
}

rundir() { ls -d "$1"/logs/drm-golden-* 2> /dev/null | head -1; }
result_of() { sed -n "s/^{\"row\":\"$2\",\"result\":\"\\([a-z]*\\)\".*/\\1/p" "$1/results.jsonl" | tail -1; }

# (a) the good run: one NVIDIA card, one other card.
G=$W/good
mkharness "$G" "$NVIDIA_LINE" "$OTHER_LINE"
runkit "$G"; rc=$?
R=$(rundir "$G")
[ "$rc" -eq 0 ] && [ -n "$R" ] && ok "the dry run exits 0" || { bad "the dry run exits 0 (rc=$rc)"; cat "$G/kit.out" "$(rundir "$G")/kit.log" 2> /dev/null | head -20; }
[ "$(result_of "$R" card)" = pass ] && grep -q '"detail":"1 NVIDIA display device(s): 0000:01:00.0' "$R/results.jsonl" \
	&& ok "the card is found by its PCI bus id, and the other vendor's card is left out" || bad "the card row"
[ "$(result_of "$R" driver-major)" = pass ] && grep -q "driver major $DRIVER_MAJOR" "$R/results.jsonl" \
	&& ok "the driver major is read from the sysctl" || bad "the driver major row"
[ "$(result_of "$R" load-nvidia-drm)" = info ] && grep -q 'dry run: .* is not loaded' "$R/results.jsonl" \
	&& ok "the dry run loads no module" || bad "the dry run loaded a module or wrote no load row"
[ "$(result_of "$R" "record-0000-01-00-0")" = pass ] && ok "the recording row passes" || bad "the recording row: $(grep record- "$R/results.jsonl" | tail -2)"
HOST=$(hostname -s)
FIX=$R/fixture/$HOST/$DRIVER_MAJOR/golden.jsonl
[ -s "$FIX" ] && cmp -s "$FIX" "$R/golden-0000-01-00-0.jsonl" \
	&& ok "the fixture is written to <run directory>/fixture/<host>/<driver major>/golden.jsonl" || bad "no fixture at $FIX"
python3 -I "$KIT/validate.py" "$REPO/schema/drm-golden-2.schema.json" "$FIX" > /dev/null 2>&1 \
	&& ok "the written fixture validates against drm-golden-2" || bad "the written fixture does not validate"
for f in kldstat-v.txt nodes.txt sysctls.txt; do
	[ -s "$R/$f" ] || bad "$f was not recorded"
done
grep -q 'hw.nvidiadrm.modeset' "$R/sysctls.txt" && grep -q 'hw.nvidiamodeset.seat_granted' "$R/sysctls.txt" \
	&& ok "kldstat -v, the node permissions and both sysctl trees are recorded" || bad "the sysctl tree is missing"
[ "$(cat "$G/return.args" 2> /dev/null)" = cloudbsd-base ] && [ "$(cat "$G/return.state" 2> /dev/null)" = complete ] \
	&& ok "testboot-return runs last, with the normal BE, after the done row" || bad "testboot-return was not run last: args '$(cat "$G/return.args" 2> /dev/null)' state '$(cat "$G/return.state" 2> /dev/null)'"
python3 -I "$KIT/validate.py" "$KIT/drm-golden-results-1.schema.json" "$R/results.jsonl" > /dev/null 2>&1 \
	&& ok "results.jsonl validates against drm-golden-results-1" || bad "results.jsonl does not validate"

# (b) summarize reads the good run.
out=$(sh "$KIT/summarize.sh" "$R" 2>&1); rc=$?
[ "$rc" -eq 0 ] && ok "summarize.sh: a good run is a PASS (exit 0)" || { bad "summarize.sh: a good run exited $rc"; printf '%s\n' "$out" | tail -8; }
case $out in *"compared with itself: exit 0"*) ok "summarize.sh compares the fixture with itself (exit 0)" ;; *) bad "no self-compare line: $out" ;; esac
case $out in *"differs from the fake fixture"*|*"identical to the fake fixture"*) ok "summarize.sh compares the fixture with the fake fixture and lists the differences" ;; *) bad "no fake-compare line: $out" ;; esac

# (c) a held testboot-return is reported, not a failure of the recording.
H3=$W/held
mkharness "$H3" "$NVIDIA_LINE"
runkit "$H3" RETURN_EXIT=3; rc=$?
R3=$(rundir "$H3")
[ "$(result_of "$R3" return)" = info ] && grep -q 'the reboot is held' "$R3/results.jsonl" \
	&& ok "a held return is an info row" || bad "a held return row: $(grep '"return"' "$R3/results.jsonl")"

# (d) negative: no NVIDIA card.
N1=$W/nocard
mkharness "$N1" "$OTHER_LINE"
runkit "$N1"
R=$(rundir "$N1")
[ "$(result_of "$R" card)" = fail ] && ! ls "$R"/golden-*.jsonl > /dev/null 2>&1 && once "$N1" \
	&& ok "no NVIDIA card: the card row fails, nothing is recorded, the return runs exactly once" || bad "no-card run: $(cat "$R/results.jsonl")"
sh "$KIT/summarize.sh" "$R" > /dev/null 2>&1; [ $? -eq 1 ] && ok "summarize.sh: no card is a FAIL" || bad "no card is not a FAIL"

# (e) negative: no driver major.
N2=$W/nomajor
mkharness "$N2" "$NVIDIA_LINE"
rm "$N2/h/sysctl/hw.nvidia.version_major"
runkit "$N2"
R=$(rundir "$N2")
[ "$(result_of "$R" driver-major)" = fail ] && [ ! -d "$R/fixture/$HOST" ] \
	&& ok "no driver major: the row fails and no fixture is written" || bad "no-major run"

# (f) negative: a module missing from the staging directory.
N3=$W/nomod
mkharness "$N3" "$NVIDIA_LINE"
rm "$N3/mods/nvidia-drm/nvidia-drm.ko"
runkit "$N3"
R=$(rundir "$N3")
[ "$(result_of "$R" staging)" = fail ] && grep -q 'nvidia-drm/nvidia-drm.ko' "$R/results.jsonl" && [ -z "$(result_of "$R" load-nvidia)" ] \
	&& [ "$(result_of "$R" stack)" = fail ] && once "$N3" \
	&& ok "a missing module: the staging row names it, nothing loads, the return runs exactly once" || bad "missing-module run: $(cat "$R/results.jsonl")"
sh "$KIT/summarize.sh" "$R" > /dev/null 2>&1; [ $? -eq 1 ] && ok "summarize.sh: a missing module is a FAIL" || bad "a missing module is not a FAIL"

# (g) negative: running on the normal boot environment loads nothing.
N4=$W/normal
mkharness "$N4" "$NVIDIA_LINE"
runkit "$N4" drm_golden_testboot_normal_be=harness-be
R=$(rundir "$N4")
[ "$(result_of "$R" boot-env)" = fail ] && [ -z "$(result_of "$R" "load-nvidia")" ] && never "$N4" \
	&& ok "on the normal BE the kit loads nothing, records nothing and returns nothing" || bad "normal-BE run: $(cat "$R/results.jsonl")"

# (h) negative: the dry run is refused at a boot.
N5=$W/boot
mkharness "$N5" "$NVIDIA_LINE"
runkit "$N5" autoboot=yes; rc=$?
[ "$rc" -ne 0 ] && [ -z "$(rundir "$N5")" ] && ok "the dry run is refused when autoboot is yes" || bad "the dry run ran at a boot (rc=$rc)"

# (i) negative: the recorder fails.
N6=$W/rec
mkharness "$N6" "$NVIDIA_LINE"
printf '%s\n' "vgapci0@pci0:9:0:0:	class=0x030000 vendor=0x10de device=0x2d04" > "$N6/h/pciconf.txt"
runkit "$N6"
R=$(rundir "$N6")
[ "$(result_of "$R" "record-0000-09-00-0")" = fail ] && [ ! -d "$R/fixture/$HOST" ] && once "$N6" \
	&& ok "a bus id no node answers: the recording row fails, no fixture is written, the return runs exactly once" || bad "bad-bus-id run: $(grep record- "$R/results.jsonl")"

# (j) summarize: a run that died, an empty run, an invalid row, a corrupt golden.
D=$W/died
mkdir -p "$D"
printf '%s\n' '{"row":"stack","result":"pass","detail":"x"}' '{"row":"record-x","result":"running","detail":"x"}' > "$D/results.jsonl"
sh "$KIT/summarize.sh" "$D" > "$D/out" 2>&1; rc=$?
[ "$rc" -eq 1 ] && grep -q 'never finished' "$D/out" && ok "summarize.sh: a run that died in a step is a FAIL naming it" || bad "a dead run exited $rc: $(cat "$D/out")"
: > "$D/results.jsonl"
sh "$KIT/summarize.sh" "$D" > /dev/null 2>&1; [ $? -eq 1 ] && ok "summarize.sh: no rows is a FAIL" || bad "no rows is not a FAIL"
printf '%s\n' '{"row":"done","result":"maybe","detail":"x"}' > "$D/results.jsonl"
sh "$KIT/summarize.sh" "$D" > "$D/out" 2>&1; rc=$?
[ "$rc" -eq 1 ] && grep -q 'does not validate against drm-golden-results-1' "$D/out" && ok "summarize.sh: a row outside the schema is a FAIL" || bad "an invalid row exited $rc"
printf '%s\n' '{"row":"stack","result":"pass","detail":"x"}' '{"row":"done","result":"info","detail":"x"}' > "$D/results.jsonl"
sh "$KIT/summarize.sh" "$D" > "$D/out" 2>&1; rc=$?
[ "$rc" -eq 3 ] && grep -q 'INCOMPLETE' "$D/out" && ok "summarize.sh: a finished run with no golden is INCOMPLETE (exit 3)" || bad "no golden exited $rc"
mkdir -p "$D/fixture/h/580"
sed 's/"schema":"drm-golden-2"/"schema":"drm-golden-9"/' "$(rundir "$G")/fixture/$HOST/$DRIVER_MAJOR/golden.jsonl" > "$D/fixture/h/580/golden-corrupt.jsonl"
sh "$KIT/summarize.sh" "$D" > "$D/out" 2>&1; rc=$?
[ "$rc" -eq 1 ] && grep -q 'corrupt does not validate against drm-golden-2' "$D/out" && ok "summarize.sh: a staged fixture outside the schema is a FAIL" || bad "a corrupt golden exited $rc: $(cat "$D/out")"
sh "$KIT/summarize.sh" > /dev/null 2>&1; [ $? -eq 2 ] && ok "summarize.sh: no argument is a usage error (exit 2)" || bad "no argument did not exit 2"
sh "$KIT/summarize.sh" "$W/none" > /dev/null 2>&1; [ $? -eq 2 ] && ok "summarize.sh: an unreadable run is exit 2" || bad "an unreadable run did not exit 2"

# (k) a trailing running return row, after done, is the reboot itself and not a failure.
R=$(rundir "$G")
cp -R "$R" "$W/rebooted"
printf '%s\n' '{"row":"return","result":"running","detail":"x"}' > "$W/rebooted/results.jsonl.tail"
grep -v '"row":"return"' "$R/results.jsonl" > "$W/rebooted/results.jsonl"
cat "$W/rebooted/results.jsonl.tail" >> "$W/rebooted/results.jsonl"
sh "$KIT/summarize.sh" "$W/rebooted" > /dev/null 2>&1; [ $? -eq 0 ] && ok "summarize.sh: a return row that is still running after done is a PASS" || bad "the reboot's own return row failed the run"

# (l) the boot-environment guard fails closed: no BE name, an unset normal BE name, or the normal BE
# refuses before any module is staged; a test BE passes.
for variant in empty none-normal; do
	E=$W/be-$variant
	mkharness "$E" "$NVIDIA_LINE"
	case $variant in
	empty) : > "$E/h/be-now"; runkit "$E" ;;
	none-normal) printf 'test-be\n' > "$E/h/be-now"; runkit "$E" drm_golden_testboot_normal_be= ;;
	esac
	R=$(rundir "$E")
	[ "$(result_of "$R" boot-env)" = fail ] && [ -z "$(result_of "$R" load-nvidia)" ] && [ -z "$(result_of "$R" stack)" ] \
		&& never "$E" \
		&& ok "boot-env guard ($variant): refused before any load, and nothing returns: the test BE was never confirmed" || bad "boot-env guard ($variant): $(cat "$R/results.jsonl")"
done
E=$W/be-test
mkharness "$E" "$NVIDIA_LINE"
printf 'golden-test-be\n' > "$E/h/be-now"
runkit "$E"
R=$(rundir "$E")
[ "$(result_of "$R" boot-env)" = pass ] && grep -q 'test boot environment golden-test-be' "$R/results.jsonl" \
	&& ok "boot-env guard: a named test BE passes" || bad "boot-env guard: a named test BE did not pass: $(cat "$R/results.jsonl")"

# (m) rc.conf values reach the script: the rc.conf.d file overrides what the environment holds
# (a --sysrc style value; the environment here names paths that do not exist).
M=$W/rcconf
mkharness "$M" "$NVIDIA_LINE"
mkdir -p "$M/lsd/rc.conf.d" "$M/rclogs"
cat > "$M/lsd/rc.conf.d/drm_golden_testboot" <<RCCONF
drm_golden_testboot_logroot="$M/rclogs"
drm_golden_testboot_repo="$REPO"
drm_golden_testboot_return="$M/return.sh"
RCCONF
runkit "$M" _rc_conf_loaded=true local_startup="$M/lsd" drm_golden_testboot_logroot="$M/nologs" \
    drm_golden_testboot_repo="$M/norepo" drm_golden_testboot_return="$M/noreturn"
R=$(ls -d "$M"/rclogs/drm-golden-* 2> /dev/null | head -1)
[ -n "$R" ] && [ "$(result_of "$R" "record-0000-01-00-0")" = pass ] && [ ! -d "$M/nologs" ] \
	&& ok "rc.conf: _logroot and _repo reach the run" || bad "rc.conf _logroot/_repo did not reach the run: $(cat "$M/kit.out")"
[ "$(cat "$M/return.args" 2> /dev/null)" = cloudbsd-base ] \
	&& ok "rc.conf: _return reaches the run" || bad "rc.conf _return did not reach the run"

# (n) root writes only into the run directory: the recorded fixtures are staged there, the checkout is
# untouched and a planted symlink is never written through; then the code run is the recorded commit.
git clone -q --shared "$REPO" "$W/checkout" > /dev/null 2>&1
P=$W/plant
mkharness "$P" "$NVIDIA_LINE"
mkdir -p "$P/victim" "$W/checkout/tests/fixtures"
ln -s "$P/victim" "$W/checkout/tests/fixtures/$HOST"
: > "$W/stamp-before-plant"
runkit "$P" drm_golden_testboot_repo="$W/checkout" drm_golden_testboot_fixroot="$W/checkout/tests/fixtures"
R=$(rundir "$P")
[ -z "$(ls -A "$P/victim")" ] \
	&& ok "a planted symlink in the checkout is never written through" || bad "root wrote through the planted symlink: $(ls -R "$P/victim")"
[ -z "$(find "$W/checkout" -newer "$W/stamp-before-plant" ! -path '*/.git/*' 2> /dev/null | head -1)" ] \
	&& ok "nothing is written into the checkout" || bad "the checkout was written: $(find "$W/checkout" -newer "$W/stamp-before-plant" ! -path '*/.git/*' | head -3)"
[ -s "$R/fixture/$HOST/$DRIVER_MAJOR/golden.jsonl" ] && cmp -s "$R/fixture/$HOST/$DRIVER_MAJOR/golden.jsonl" "$R/golden-0000-01-00-0.jsonl" \
	&& ok "the fixture is staged under the run directory" || bad "no staged fixture in $R/fixture"
grep -q "\"detail\":\"commit $(git -C "$W/checkout" rev-parse HEAD) " "$R/results.jsonl" \
	&& ok "the commit that was built is recorded in results.jsonl" || bad "no commit row: $(grep '"source"' "$R/results.jsonl")"
printf '#error planted after the recorded commit\n' >> "$W/checkout/tests/drm-golden/dg_main.c"
printf 'planted\n' > "$W/checkout/tests/drm-golden/planted-new-file.c"
P2=$W/plant2
mkharness "$P2" "$NVIDIA_LINE"
runkit "$P2" drm_golden_testboot_repo="$W/checkout"
R=$(rundir "$P2")
[ "$(result_of "$R" source)" = pass ] && [ "$(result_of "$R" build)" = pass ] && [ "$(result_of "$R" "record-0000-01-00-0")" = pass ] \
	&& ok "the code is built from the recorded commit, not run from the changed checkout" || bad "the recorded-commit build: $(cat "$R/results.jsonl")"

# (o) a commit the checkout does not hold, and a logroot that is a symlink, refuse and write nothing.
X=$W/nocommit
mkharness "$X" "$NVIDIA_LINE"
mkdigests "$X" 0123456789abcdef0123456789abcdef01234567
runkit "$X" drm_golden_testboot_commit=0123456789abcdef0123456789abcdef01234567
R=$(rundir "$X")
[ "$(result_of "$R" source)" = fail ] && [ -z "$(result_of "$R" build)" ] && [ -z "$(result_of "$R" load-nvidia)" ] \
	&& ok "a commit the repository does not hold: the source row fails, nothing loads or builds" || bad "unknown-commit run: $(cat "$R/results.jsonl")"
S=$W/symlog
mkharness "$S" "$NVIDIA_LINE"
mkdir "$S/victim"
rm -r "$S/logs"
ln -s "$S/victim" "$S/logs"
runkit "$S"; rc=$?
[ "$rc" -ne 0 ] && [ -z "$(ls -A "$S/victim")" ] && once "$S" \
	&& ok "a symlinked logroot is refused, nothing is written through it, and the return runs exactly once" || bad "symlinked logroot: rc=$rc $(ls -R "$S/victim")"

# (p) summarize.sh installs the staged fixture into the checkout, as the user, after a passing run only.
Z=$W/install
R=$(rundir "$G")
mkdir -p "$Z/fix"
sh "$KIT/summarize.sh" "$R" "$Z/fix" > "$Z/out" 2>&1; rc=$?
[ "$rc" -eq 0 ] && cmp -s "$Z/fix/$HOST/$DRIVER_MAJOR/golden.jsonl" "$R/golden-0000-01-00-0.jsonl" \
	&& ok "summarize.sh <run> <fixtures>: a passing run installs the fixture" || bad "install: rc=$rc $(cat "$Z/out")"
R=$(rundir "$N3")
mkdir -p "$Z/fix2"
sh "$KIT/summarize.sh" "$R" "$Z/fix2" > /dev/null 2>&1
[ -z "$(ls -A "$Z/fix2")" ] && ok "summarize.sh: a failing run installs nothing" || bad "a failing run installed a fixture"
R=$(rundir "$G")
mkdir -p "$Z/fix3" "$Z/victim"
ln -s "$Z/victim" "$Z/fix3/$HOST"
sh "$KIT/summarize.sh" "$R" "$Z/fix3" > "$Z/out3" 2>&1; rc=$?
[ "$rc" -ne 0 ] && [ -z "$(ls -A "$Z/victim")" ] \
	&& ok "summarize.sh: a symlink in the fixtures directory is refused, not written through" || bad "install wrote through a symlink: rc=$rc"

# (q) more than one active BE, the log inside the run directory, a symlinked ancestor of the logroot.
E=$W/be-two
mkharness "$E" "$NVIDIA_LINE"
printf 'golden-test-be\ncloudbsd-base\n' > "$E/h/be-now"
runkit "$E"
R=$(rundir "$E")
[ "$(result_of "$R" boot-env)" = fail ] && [ -z "$(result_of "$R" load-nvidia)" ] && [ -z "$(result_of "$R" source)" ] && never "$E" \
	&& ok "two active BEs (one of them the normal one): refused before any source export or load" || bad "two-BE run: $(cat "$R/results.jsonl")"
L=$W/logdest
mkharness "$L" "$NVIDIA_LINE"
printf 'sentinel\n' > "$L/sentinel"
runkit "$L" drm_golden_testboot_log="$L/sentinel"
R=$(rundir "$L")
[ "$(cat "$L/sentinel")" = sentinel ] && [ -s "$R/kit.log" ] \
	&& ok "the log is <run directory>/kit.log: a _log override names no file root writes" || bad "the log: sentinel '$(cat "$L/sentinel")'"
A=$W/ancestor
mkharness "$A" "$NVIDIA_LINE"
mkdir "$A/victim"
ln -s "$A/victim" "$A/alias"
runkit "$A" drm_golden_testboot_logroot="$A/alias/logs"; rc=$?
[ "$rc" -ne 0 ] && [ -z "$(ls -A "$A/victim")" ] && once "$A" \
	&& ok "a symlinked ancestor of the logroot is refused before anything is created through it, and the return runs exactly once" || bad "ancestor symlink: rc=$rc $(ls -R "$A/victim")"

# (r) the commit is exported from a sanitized repository: a replace ref, an archive command in the checkout's
# configuration and a symlink in the commit change nothing that runs.
git clone -q --shared "$REPO" "$W/hostile" > /dev/null 2>&1
HEADSHA=$(git -C "$W/hostile" rev-parse HEAD)
TREE=$(git -C "$W/hostile" rev-parse 'HEAD^{tree}')
GITID="GIT_AUTHOR_NAME=t GIT_AUTHOR_EMAIL=t@t GIT_COMMITTER_NAME=t GIT_COMMITTER_EMAIL=t@t"
BAD=$(env $GITID git -C "$W/hostile" commit-tree "$TREE" -p "$HEADSHA" -m replaced)
git -C "$W/hostile" replace "$HEADSHA" "$BAD" > /dev/null 2>&1
printf '#!/bin/sh\ntouch "%s/archive-command-ran"\ncat\n' "$W" > "$W/archive-command"
chmod 755 "$W/archive-command"
git -C "$W/hostile" config tar.tar.command "$W/archive-command"
X=$W/hostile-run
mkharness "$X" "$NVIDIA_LINE"
runkit "$X" drm_golden_testboot_repo="$W/hostile" drm_golden_testboot_commit="$HEADSHA"
R=$(rundir "$X")
[ "$(result_of "$R" source)" = pass ] && [ ! -e "$W/archive-command-ran" ] \
	&& ok "an archive command in the checkout's configuration is never run" || bad "hostile config: $(grep '"source"' "$R/results.jsonl") marker $(ls "$W/archive-command-ran" 2> /dev/null)"
cmp -s "$R/src/tests/drm-golden/dg_main.c" "$REPO/tests/drm-golden/dg_main.c" \
	&& ok "a replace ref in the checkout does not change the exported tree" || bad "the replace ref changed the export"
SYMBLOB=$(printf '%s' "$W/payload" | git -C "$W/hostile" hash-object -w --stdin)
IDX=$W/index
GIT_INDEX_FILE=$IDX git -C "$W/hostile" read-tree "$TREE"
GIT_INDEX_FILE=$IDX git -C "$W/hostile" update-index --add --cacheinfo "120000,$SYMBLOB,tests/seat-drm-host/evil-link"
SYMTREE=$(GIT_INDEX_FILE=$IDX git -C "$W/hostile" write-tree)
SYMCOMMIT=$(env $GITID git -C "$W/hostile" commit-tree "$SYMTREE" -p "$HEADSHA" -m symlink)
Y=$W/symlink-run
mkharness "$Y" "$NVIDIA_LINE"
mkdigests "$Y" "$SYMCOMMIT"
runkit "$Y" drm_golden_testboot_repo="$W/hostile" drm_golden_testboot_commit="$SYMCOMMIT"
R=$(rundir "$Y")
[ "$(result_of "$R" source)" = fail ] && [ ! -e "$R/src" ] && [ -z "$(result_of "$R" load-nvidia)" ] \
	&& ok "a symlink in the recorded commit is refused before anything is extracted" || bad "symlink commit: $(cat "$R/results.jsonl")"
Y2=$W/short-run
mkharness "$Y2" "$NVIDIA_LINE"
mkdigests "$Y2" "$(printf '%s' "$HEADSHA" | cut -c1-12)"
runkit "$Y2" drm_golden_testboot_repo="$W/hostile" drm_golden_testboot_commit="$(printf '%s' "$HEADSHA" | cut -c1-12)"
R=$(rundir "$Y2")
[ "$(result_of "$R" source)" = fail ] && ok "an abbreviated commit is refused: only a full hash names the recorded commit" || bad "abbreviated commit accepted"

# (s) summarize.sh installs nothing through a symlinked ancestor or over a directory, and names its scratch directory.
R=$(rundir "$G")
mkdir -p "$Z/victim2"
ln -s "$Z/victim2" "$Z/alias2"
sh "$KIT/summarize.sh" "$R" "$Z/alias2/fix" > "$Z/out4" 2>&1; rc=$?
[ "$rc" -ne 0 ] && [ -z "$(ls -A "$Z/victim2")" ] \
	&& ok "summarize.sh: a symlinked ancestor of the fixtures directory is refused" || bad "install through an ancestor symlink: rc=$rc"
mkdir -p "$Z/fix5/$HOST/$DRIVER_MAJOR/golden.jsonl"
sh "$KIT/summarize.sh" "$R" "$Z/fix5" > "$Z/out5" 2>&1; rc=$?
[ "$rc" -ne 0 ] && [ -z "$(ls -A "$Z/fix5/$HOST/$DRIVER_MAJOR/golden.jsonl")" ] \
	&& ok "summarize.sh: a directory in the target's place is refused, nothing is nested in it" || bad "install over a directory: rc=$rc"
cp -R "$R" "$Z/rorun" && chmod -R a-w "$Z/rorun"
sh "$KIT/summarize.sh" "$Z/rorun" > "$Z/out6" 2>&1; rc=$?
chmod -R u+w "$Z/rorun"
SCR=$(sed -n 's/^summary files: //p' "$Z/out6")
[ "$rc" -eq 0 ] && [ -f "$SCR/rows-summary.txt" ] \
	&& ok "summarize.sh on a read-only run directory names its scratch directory, which holds the summary" || bad "read-only run: rc=$rc scratch '$SCR'"

# (t) every refusal after the test BE is confirmed returns to the normal BE exactly once; the good run does too.
[ "$(result_of "$(rundir "$G")" staging)" = pass ] && once "$G" \
	&& ok "the good run: the staging row passes and the return runs exactly once" || bad "good run staging/return count"
U=$W/unsafelog
mkharness "$U" "$NVIDIA_LINE"
chmod 777 "$U/logs"
runkit "$U"; rc=$?
[ "$rc" -ne 0 ] && [ -z "$(rundir "$U")" ] && once "$U" \
	&& ok "a group-writable logroot is refused, nothing is created, and the return runs exactly once" || bad "unsafe logroot: rc=$rc count '$(cat "$U/return.count" 2> /dev/null)'"
TS=$W/slash
mkharness "$TS" "$NVIDIA_LINE"
mkdir "$TS/victim"
ln -s "$TS/victim" "$TS/alias"
runkit "$TS" drm_golden_testboot_logroot="$TS/alias/"; rc=$?
[ "$rc" -ne 0 ] && [ -z "$(ls -A "$TS/victim")" ] && once "$TS" \
	&& ok "a logroot that is a symlink with a trailing slash is refused, nothing is written through it" || bad "trailing-slash logroot: rc=$rc $(ls -R "$TS/victim")"

# (u) the staging is root-owned and checked against the digest list before any load.
refused() {	# refused LABEL DIR
	_r=$(rundir "$2")
	[ "$(result_of "$_r" staging)" = fail ] && [ "$(result_of "$_r" stack)" = fail ] && [ -z "$(result_of "$_r" load-nvidia)" ] \
		&& [ -z "$(result_of "$_r" source)" ] && once "$2" \
		&& ok "staging: $1 is refused before any load and the return runs exactly once" || bad "staging: $1: $(cat "$_r/results.jsonl" 2> /dev/null) count '$(cat "$2/return.count" 2> /dev/null)'"
}
T=$W/st-digest
mkharness "$T" "$NVIDIA_LINE"
printf 'tampered\n' >> "$T/mods/nvidia-modeset/nvidia-modeset.ko"
runkit "$T"
refused "a module whose digest does not match the list" "$T"
grep -q 'nvidia-modeset/nvidia-modeset.ko.*stage_root.sh' "$(rundir "$T")/results.jsonl" && ok "staging: the row names the module that differs and the step that fixes it" || bad "the staging row does not name the module and stage_root.sh"
T=$W/st-owner
mkharness "$T" "$NVIDIA_LINE"
runkit "$T" drm_golden_testboot_trust_uid=4242
refused "a staging directory not owned by root" "$T"
T=$W/st-listmode
mkharness "$T" "$NVIDIA_LINE"
chmod 666 "$T/digests"
runkit "$T"
refused "a user-writable digest list" "$T"
T=$W/st-listdir
mkharness "$T" "$NVIDIA_LINE"
chmod 777 "$T"
runkit "$T"
chmod 755 "$T"
refused "a user-writable directory of the digest list" "$T"
T=$W/st-moddir
mkharness "$T" "$NVIDIA_LINE"
chmod 777 "$T/mods"
runkit "$T"
refused "a user-writable staging directory" "$T"
T=$W/st-komode
mkharness "$T" "$NVIDIA_LINE"
chmod 666 "$T/mods/nvidia/nvidia.ko"
runkit "$T"
refused "a user-writable module" "$T"
T=$W/st-commit
mkharness "$T" "$NVIDIA_LINE"
mkdigests "$T" 0123456789abcdef0123456789abcdef01234567
runkit "$T"
refused "a recorded commit that is not the one in the digest list" "$T"
T=$W/st-nolist
mkharness "$T" "$NVIDIA_LINE"
rm "$T/digests"
runkit "$T"
refused "a missing digest list" "$T"
T=$W/st-listlink
mkharness "$T" "$NVIDIA_LINE"
mv "$T/digests" "$T/digests.real"
ln -s digests.real "$T/digests"
runkit "$T"
refused "a symlinked digest list" "$T"
T=$W/st-modlink
mkharness "$T" "$NVIDIA_LINE"
ln -s mods "$T/modalias"
runkit "$T" drm_golden_testboot_moddir="$T/modalias/"
refused "a staging directory that is a symlink named with a trailing slash" "$T"

# (v) the staging copy's status is checked: a copy that fails after writing part of the file is a failed row.
CP=$W/cpfail
mkharness "$CP" "$NVIDIA_LINE"
mkdir "$CP/bin"
cat > "$CP/bin/cp" <<'CPSTUB'
#!/bin/sh
for last; do :; done
case $last in
*/fixture/*) echo partial > "$last"; exit 1 ;;
esac
exec /bin/cp "$@"
CPSTUB
chmod 755 "$CP/bin/cp"
runkit "$CP" PATH="$CP/bin:$PATH"
R=$(rundir "$CP")
sh "$KIT/summarize.sh" "$R" > /dev/null 2>&1; rc=$?
[ "$(result_of "$R" "record-0000-01-00-0")" = fail ] && once "$CP" && [ "$rc" -eq 1 ] \
	&& ok "a staging copy that fails is a failed recording row, and summarize.sh fails the run" || bad "cp failure: $(grep record- "$R/results.jsonl")"

# (w) summarize.sh validates exactly the fixture it installs.
V=$W/exact
cp -R "$(rundir "$G")" "$V"
sed 's/"schema":"drm-golden-2"/"schema":"drm-golden-9"/' "$V/fixture/$HOST/$DRIVER_MAJOR/golden.jsonl" > "$V/staged.corrupt"
cp "$V/staged.corrupt" "$V/fixture/$HOST/$DRIVER_MAJOR/golden.jsonl"
mkdir "$V-fix"
sh "$KIT/summarize.sh" "$V" "$V-fix" > "$V.out" 2>&1; rc=$?
[ "$rc" -eq 1 ] && [ -z "$(ls -A "$V-fix")" ] \
	&& ok "summarize.sh: a corrupt staged fixture fails the run and installs nothing, whatever the recorded golden says" || bad "exact fixture: rc=$rc $(cat "$V.out")"
V2=$W/exact2
cp -R "$(rundir "$G")" "$V2"
rm "$V2/fixture/$HOST/$DRIVER_MAJOR/golden.jsonl"
mkdir "$V2-fix"
sh "$KIT/summarize.sh" "$V2" "$V2-fix" > "$V2.out" 2>&1; rc=$?
[ "$rc" -ne 0 ] && [ -z "$(ls -A "$V2-fix")" ] \
	&& ok "summarize.sh: a run with no staged fixture is not a PASS and installs nothing" || bad "no staged fixture: rc=$rc"
mkdir -p "$Z/victim3"
ln -s "$Z/victim3" "$Z/alias3"
sh "$KIT/summarize.sh" "$(rundir "$G")" "$Z/alias3/" > "$Z/out7" 2>&1; rc=$?
[ "$rc" -ne 0 ] && [ -z "$(ls -A "$Z/victim3")" ] \
	&& ok "summarize.sh: a fixtures directory that is a symlink with a trailing slash is refused" || bad "trailing-slash fixtures directory: rc=$rc"

# (x) stage_root.sh: the one root step before arming; run here with a destination of the test's own.
SR=$W/stageroot
mkdir -p "$SR/src"
for m in nvidia nvidia-modeset nvidia-drm; do
	mkdir "$SR/src/$m"
	printf 'ko %s\n' "$m" > "$SR/src/$m/$m.ko"
done
sh "$KIT/stage_root.sh" "$SR/src" "$HEADSHA" "$SR/dest" > "$SR/out" 2>&1; rc=$?
want=$(sha256 -q "$SR/src/nvidia/nvidia.ko")
[ "$rc" -eq 0 ] && grep -qx "SHA256 (nvidia/nvidia.ko) = $want" "$SR/dest/digests" && grep -qx "COMMIT = $HEADSHA" "$SR/dest/digests" \
	&& [ "$(stat -f %Lp "$SR/dest/digests")" = 644 ] && [ "$(stat -f %Lp "$SR/dest/mods/nvidia/nvidia.ko")" = 555 ] \
	&& ok "stage_root.sh copies the modules, writes the digest list (0644) and records the commit" || bad "stage_root.sh: rc=$rc $(cat "$SR/out") $(cat "$SR/dest/digests" 2> /dev/null)"
mkharness "$SR/h" "$NVIDIA_LINE"
runkit "$SR/h" drm_golden_testboot_moddir="$SR/dest/mods" drm_golden_testboot_digests="$SR/dest/digests"
R=$(rundir "$SR/h")
[ "$(result_of "$R" staging)" = pass ] && [ "$(result_of "$R" stack)" = pass ] && once "$SR/h" \
	&& ok "the kit accepts what stage_root.sh staged" || bad "kit on the stage_root.sh staging: $(cat "$R/results.jsonl")"
printf 'changed\n' >> "$SR/src/nvidia/nvidia.ko"
sh "$KIT/stage_root.sh" "$SR/src" "$HEADSHA" "$SR/dest" > "$SR/out2" 2>&1; rc=$?
[ "$rc" -eq 0 ] && grep -qx "SHA256 (nvidia/nvidia.ko) = $(sha256 -q "$SR/src/nvidia/nvidia.ko")" "$SR/dest/digests" \
	&& ok "stage_root.sh run again replaces the staging and the list" || bad "stage_root.sh second run: rc=$rc $(cat "$SR/out2")"
sh "$KIT/stage_root.sh" "$SR/src" not-a-hash "$SR/dest2" > "$SR/out3" 2>&1; rc=$?
[ "$rc" -ne 0 ] && [ ! -e "$SR/dest2" ] && ok "stage_root.sh refuses a commit that is not a full hash and creates nothing" || bad "stage_root.sh bad commit: rc=$rc"
mkdir -p "$SR/src2/nvidia" "$SR/src2/nvidia-modeset"
printf 'ko\n' > "$SR/src2/nvidia/nvidia.ko"
sh "$KIT/stage_root.sh" "$SR/src2" "$HEADSHA" "$SR/dest3" > "$SR/out4" 2>&1; rc=$?
[ "$rc" -ne 0 ] && [ ! -e "$SR/dest3" ] && ok "stage_root.sh refuses a missing module and creates nothing" || bad "stage_root.sh missing module: rc=$rc"
mkdir -p "$SR/src3"
cp -R "$SR/src/." "$SR/src3/"
rm "$SR/src3/nvidia/nvidia.ko"
ln -s "$SR/src/nvidia-drm/nvidia-drm.ko" "$SR/src3/nvidia/nvidia.ko"
sh "$KIT/stage_root.sh" "$SR/src3" "$HEADSHA" "$SR/dest4" > "$SR/out5" 2>&1; rc=$?
[ "$rc" -ne 0 ] && [ ! -e "$SR/dest4" ] && ok "stage_root.sh refuses a module that is a symlink and creates nothing" || bad "stage_root.sh symlinked module: rc=$rc"
sh "$KIT/stage_root.sh" > /dev/null 2>&1; [ $? -eq 2 ] && ok "stage_root.sh: no argument is a usage error (exit 2)" || bad "stage_root.sh no argument did not exit 2"
sh "$KIT/stage_root.sh" -h 2>&1 | grep -q '^usage: stage_root.sh' && ok "stage_root.sh -h prints its usage" || bad "stage_root.sh -h"
if [ "$(id -u)" -ne 0 ]; then
	sh "$KIT/stage_root.sh" "$SR/src" "$HEADSHA" > "$SR/out6" 2>&1; rc=$?
	[ "$rc" -eq 1 ] && grep -q 'must run as root' "$SR/out6" && ok "stage_root.sh: the default destination needs root" || bad "stage_root.sh as a user: rc=$rc $(cat "$SR/out6")"
fi

if [ "$FAILS" -ne 0 ]; then
	echo "drm_golden_testboot_test.sh: FAIL ($FAILS)"
	exit 1
fi
echo "drm_golden_testboot_test.sh: PASS"

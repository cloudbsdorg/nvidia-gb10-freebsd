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
KIT=$REPO/tests/drm-golden-testboot
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
W=$(mktemp -d "$TMPDIR/drm-golden-testboot-test.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT HUP INT QUIT TERM

FAILS=0
ok() { printf 'ok   %s\n' "$1"; }
bad() { FAILS=$((FAILS + 1)); printf 'FAIL %s\n' "$1"; }

DRIVER_MAJOR=580
NVIDIA_LINE='vgapci0@pci0:1:0:0:	class=0x030000 rev=0xa1 hdr=0x00 vendor=0x10de device=0x2d04 subvendor=0x1043 subdevice=0x8a1e'
OTHER_LINE='vgapci1@pci0:3:0:0:	class=0x030000 rev=0xcf hdr=0x00 vendor=0x1002 device=0x747e subvendor=0x1002 subdevice=0x0e0b'

for f in drm_golden_testboot summarize.sh; do
	sh -n "$KIT/$f" 2> /dev/null && ok "$f parses" || bad "$f does not parse"
done

# bare shutdown: the kit never calls shutdown(8); testboot-return is the one way back.
. "$REPO/tests/seat-drm-testboot/bare-shutdown-check.sh"
[ -z "$(bare_shutdown_lines "$KIT/drm_golden_testboot")" ] \
	&& ok "the rc script never calls shutdown" || bad "the rc script has a bare shutdown call"

# mkharness DIR [pciconf lines...]: a dry-run host with a staged module set, a seat stub and a
# testboot-return stub that records whether the results were complete when it was called.
mkharness() {
	_d=$1
	shift
	mkdir -p "$_d/h/sysctl" "$_d/h/sysctl-tree" "$_d/mods" "$_d/logs" "$_d/fix"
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
	cat > "$_d/return.sh" <<RET
#!/bin/sh
echo "\$*" > "$_d/return.args"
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
	    drm_golden_testboot_logroot="$_d/logs" drm_golden_testboot_fixroot="$_d/fix" \
	    drm_golden_testboot_return="$_d/return.sh" drm_golden_testboot_log="$_d/kit.log" \
	    drm_golden_testboot_version="$_d/none" "$@" sh "$KIT/drm_golden_testboot" onestart > "$_d/kit.out" 2>&1
}

rundir() { ls -d "$1"/logs/drm-golden-* 2> /dev/null | head -1; }
result_of() { sed -n "s/^{\"row\":\"$2\",\"result\":\"\\([a-z]*\\)\".*/\\1/p" "$1/results.jsonl" | tail -1; }

# (a) the good run: one NVIDIA card, one other card.
G=$W/good
mkharness "$G" "$NVIDIA_LINE" "$OTHER_LINE"
runkit "$G"; rc=$?
R=$(rundir "$G")
[ "$rc" -eq 0 ] && [ -n "$R" ] && ok "the dry run exits 0" || { bad "the dry run exits 0 (rc=$rc)"; cat "$G/kit.out" "$G/kit.log" 2> /dev/null | head -20; }
[ "$(result_of "$R" card)" = pass ] && grep -q '"detail":"1 NVIDIA display device(s): 0000:01:00.0' "$R/results.jsonl" \
	&& ok "the card is found by its PCI bus id, and the other vendor's card is left out" || bad "the card row"
[ "$(result_of "$R" driver-major)" = pass ] && grep -q "driver major $DRIVER_MAJOR" "$R/results.jsonl" \
	&& ok "the driver major is read from the sysctl" || bad "the driver major row"
[ "$(result_of "$R" load-nvidia-drm)" = info ] && grep -q 'dry run: .* is not loaded' "$R/results.jsonl" \
	&& ok "the dry run loads no module" || bad "the dry run loaded a module or wrote no load row"
[ "$(result_of "$R" "record-0000-01-00-0")" = pass ] && ok "the recording row passes" || bad "the recording row: $(grep record- "$R/results.jsonl" | tail -2)"
HOST=$(hostname -s)
FIX=$G/fix/$HOST/$DRIVER_MAJOR/golden.jsonl
[ -s "$FIX" ] && cmp -s "$FIX" "$R/golden-0000-01-00-0.jsonl" \
	&& ok "the fixture is written to <fixroot>/<host>/<driver major>/golden.jsonl" || bad "no fixture at $FIX"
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
[ "$(result_of "$R" card)" = fail ] && ! ls "$R"/golden-*.jsonl > /dev/null 2>&1 && [ -f "$N1/return.args" ] \
	&& ok "no NVIDIA card: the card row fails, nothing is recorded, the return still runs" || bad "no-card run: $(cat "$R/results.jsonl")"
sh "$KIT/summarize.sh" "$R" > /dev/null 2>&1; [ $? -eq 1 ] && ok "summarize.sh: no card is a FAIL" || bad "no card is not a FAIL"

# (e) negative: no driver major.
N2=$W/nomajor
mkharness "$N2" "$NVIDIA_LINE"
rm "$N2/h/sysctl/hw.nvidia.version_major"
runkit "$N2"
R=$(rundir "$N2")
[ "$(result_of "$R" driver-major)" = fail ] && [ ! -d "$N2/fix/$HOST" ] \
	&& ok "no driver major: the row fails and no fixture is written" || bad "no-major run"

# (f) negative: a module missing from the staging directory.
N3=$W/nomod
mkharness "$N3" "$NVIDIA_LINE"
rm "$N3/mods/nvidia-drm/nvidia-drm.ko"
runkit "$N3"
R=$(rundir "$N3")
[ "$(result_of "$R" load-nvidia-drm)" = fail ] && [ "$(result_of "$R" stack)" = fail ] && [ -f "$N3/return.args" ] \
	&& ok "a missing module: the load row and the stack row fail, the return still runs" || bad "missing-module run: $(cat "$R/results.jsonl")"
sh "$KIT/summarize.sh" "$R" > /dev/null 2>&1; [ $? -eq 1 ] && ok "summarize.sh: a missing module is a FAIL" || bad "a missing module is not a FAIL"

# (g) negative: running on the normal boot environment loads nothing.
N4=$W/normal
mkharness "$N4" "$NVIDIA_LINE"
runkit "$N4" drm_golden_testboot_normal_be=harness-be
R=$(rundir "$N4")
[ "$(result_of "$R" boot-env)" = fail ] && [ -z "$(result_of "$R" "load-nvidia")" ] \
	&& ok "on the normal BE the kit loads nothing and records nothing" || bad "normal-BE run: $(cat "$R/results.jsonl")"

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
[ "$(result_of "$R" "record-0000-09-00-0")" = fail ] && [ ! -d "$N6/fix/$HOST" ] \
	&& ok "a bus id no node answers: the recording row fails and no fixture is written" || bad "bad-bus-id run: $(grep record- "$R/results.jsonl")"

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
sed 's/"schema":"drm-golden-2"/"schema":"drm-golden-9"/' "$G/fix/$HOST/$DRIVER_MAJOR/golden.jsonl" > "$D/golden-corrupt.jsonl"
sh "$KIT/summarize.sh" "$D" > "$D/out" 2>&1; rc=$?
[ "$rc" -eq 1 ] && grep -q 'corrupt does not validate against drm-golden-2' "$D/out" && ok "summarize.sh: a golden outside the schema is a FAIL" || bad "a corrupt golden exited $rc: $(cat "$D/out")"
sh "$KIT/summarize.sh" > /dev/null 2>&1; [ $? -eq 2 ] && ok "summarize.sh: no argument is a usage error (exit 2)" || bad "no argument did not exit 2"
sh "$KIT/summarize.sh" "$W/none" > /dev/null 2>&1; [ $? -eq 2 ] && ok "summarize.sh: an unreadable run is exit 2" || bad "an unreadable run did not exit 2"

# (k) a trailing running return row, after done, is the reboot itself and not a failure.
R=$(rundir "$G")
cp -R "$R" "$W/rebooted"
printf '%s\n' '{"row":"return","result":"running","detail":"x"}' > "$W/rebooted/results.jsonl.tail"
grep -v '"row":"return"' "$R/results.jsonl" > "$W/rebooted/results.jsonl"
cat "$W/rebooted/results.jsonl.tail" >> "$W/rebooted/results.jsonl"
sh "$KIT/summarize.sh" "$W/rebooted" > /dev/null 2>&1; [ $? -eq 0 ] && ok "summarize.sh: a return row that is still running after done is a PASS" || bad "the reboot's own return row failed the run"

if [ "$FAILS" -ne 0 ]; then
	echo "drm_golden_testboot_test.sh: FAIL ($FAILS)"
	exit 1
fi
echo "drm_golden_testboot_test.sh: PASS"

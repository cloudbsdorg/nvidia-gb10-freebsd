#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# native_tools_kit_test.sh, part 8 of 8: static checks
# Sourced by native_tools_kit_test.sh; not a program of its own.
#

# (g) static checks
for _f in make-be.sh check-be.sh bare-shutdown-check.sh guard.sh nvidia_native_tools_testboot gpu-detect.sh testboot-return; do
	sh -n "$KIT/$_f" && ok "$_f is valid sh" || no "$_f has a syntax error"
done
sh -n "$repo/tests/libnvrm/build-probes.sh" && ok "build-probes.sh is valid sh" || no "build-probes.sh has a syntax error"
/usr/local/bin/python3 -I -c "import sys; compile(open(sys.argv[1]).read(), sys.argv[1], \"exec\")" "$KIT/summarize.py" 2> /dev/null && ok "summarize.py compiles" || no "summarize.py does not compile"
grep -v '^[[:space:]]*#' "$KIT/nvidia_native_tools_testboot" | grep -vxE '[[:space:]]*if timeout -k 5 "\$_ut" kldunload nvidia-uvm > "\$OUT/nvidia-uvm-unload\.txt" 2>&1; then[[:space:]]*' | grep -E 'kldload[^"]*linux|kldunload|bectl activate' > /dev/null && no "the rc script loads a linux module, unloads a module other than nvidia-uvm or activates a BE" || ok "the rc script loads no linux module, unloads nothing, activates no BE"
# the filter that allows the one unload of nvidia-uvm exempts that exact line only: an rc script that adds another unload, a
# Linux load or a BE activation on the same line, or elsewhere, is still caught (the filter of check-be.sh, run on copies)
rc_allow_filter() { grep -v '^[[:space:]]*#' "$1" | grep -vxE '[[:space:]]*if timeout -k 5 "\$_ut" kldunload nvidia-uvm > "\$OUT/nvidia-uvm-unload\.txt" 2>&1; then[[:space:]]*' | grep -Eq 'kldload[^"]*linux|kldunload|bectl activate'; }
rc_allow_filter "$KIT/nvidia_native_tools_testboot" && no "the allow filter flags the real rc script" || ok "the allow filter passes the real rc script (one unload of nvidia-uvm, nothing else)"
for _v in 'kldunload nvidia-uvm; kldunload nvidia' 'kldload linux64 && kldunload nvidia-uvm' 'kldunload nvidia-uvm && bectl activate x' 'kldunload nvidia'; do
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

# F3: the pure decision function, run as a table; every single-condition failure refuses, only the all-true row passes
_dm_want="1 1 1 1 1 1 1 1 0"
_dm_got=$(dm_table "$KIT/nvidia_native_tools_testboot")
[ "$_dm_got" = "$_dm_want" ] && ok "F3 dm_decide table: every single-condition failure refuses, only the all-true row returns 0 ($_dm_got)" || no "F3 dm_decide table is '$_dm_got', not '$_dm_want'"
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

# the boot comparison against the real boot capture of 2026-11-22 (Track #2362): its own result is counted here
_bf=$(sh "$repo/tests/libnvrm/boot_fixture_test.sh" "$T" 2>&1); _bfrc=$?
[ "$_bfrc" = 0 ] && ok "boot_fixture_test.sh: boot_compare.py fails the old capture, passes the derived one, fails every mutation ($(printf '%s\n' "$_bf" | grep -c '^ok') ok)" || no "boot_fixture_test.sh: $_bfrc failure(s): $(printf '%s\n' "$_bf" | grep '^FAIL' | head -3)"

# the documented standalone run (no argument) works on a fresh checkout, which has no tmp/, and says so when it cannot
_fc=$T/fresh-checkout
mkdir -p "$_fc/tests/libnvrm" "$_fc/tests/data" "$_fc/lib/libnvrm"
cp "$repo/tests/libnvrm/boot_fixture_test.sh" "$repo/tests/libnvrm/boot_compare.py" "$repo/tests/libnvrm/board-amp001.env" "$_fc/tests/libnvrm/"
cp -R "$repo/tests/data/nvrm-info-boot-20261122T095018Z" "$_fc/tests/data/"
# the chip family table: the boot fixture test translates the recorded family
# value to the chip family this table gives for the classes of the capture
cp -R "$repo/lib/libnvrm/chips" "$_fc/lib/libnvrm/"
cp "$repo/SOURCES" "$_fc/"
_fo=$(cd "$_fc" && sh tests/libnvrm/boot_fixture_test.sh 2>&1); _forc=$?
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

echo "native_tools_kit_test: $pass passed, $fail failed"
[ "$fail" = 0 ]

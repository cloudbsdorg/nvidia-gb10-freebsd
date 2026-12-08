#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# linux_bridge_kit_test.sh, part 1 of 4: summarize and recorder
# Sourced by linux_bridge_kit_test.sh; not a program of its own.
#

guard_harness_ok() {
	[ -n "$1" ] && [ "$1" != /sbin/shutdown ] && [ -f "$1" ] && [ -x "$1" ] && [ ! -u "$1" ]
}
if ! guard_harness_ok "$linux_bridge_testboot_shutdown"; then
	echo "guard: the harness left linux_bridge_testboot_shutdown at /sbin/shutdown" >&2
	exit 1
fi
guard_harness_ok /sbin/shutdown && fail "G1 control: the real default passed the harness assertion" || pass "G1: PATH sentinel and non-setuid stub are set before kit code; the real-default control is seen"

for f in linux_bridge_testboot summarize.sh make-be.sh bare-shutdown-check.sh; do
	sh -n "$KIT/$f" && pass "$f parses" || fail "$f has a syntax error"
done

row() { printf '{"row":"%s","result":"%s","detail":"%s"}\n' "$1" "$2" "$3"; }
H1=1111111111111111111111111111111111111111111111111111111111111111
good_rows() {	# good_rows <kit commit> <loaded hash of nvidia.ko>
	row start info "2026-11-22T00:00:00Z host kit $1"
	for m in nvidia.ko nvidia-modeset.ko nvidia_linux.ko nvidia_modeset_linux.ko; do
		row HASH-staged info "$m $H1"
		if [ "$m" = nvidia.ko ]; then row HASH-loaded info "$m $2"; else row HASH-loaded info "$m $H1"; fi
	done
	for r in $(sh "$KIT/summarize.sh" --required); do row "$r" pass ok; done
	row C4-modeset pass ok
	row C4-nvidia pass ok
	row done info end
}
good_rows abc123 "$H1" > "$TMPD/good.jsonl"
for m in nvidia.ko nvidia-modeset.ko nvidia_linux.ko nvidia_modeset_linux.ko; do echo "$H1 $m"; done > "$TMPD/armed.sha256"
sed 's/"row":"C1-veto-nvidia","result":"pass"/"row":"C1-veto-nvidia","result":"fail"/' "$TMPD/good.jsonl" > "$TMPD/fail.jsonl"
{ row start info "x kit abc123"; row A1-modeset pass ok; row B4-cuda running cuda; } > "$TMPD/died.jsonl"
{ row start info "x kit abc123"; row A1 skip no; row done info end; } > "$TMPD/nopass.jsonl"
sh "$KIT/summarize.sh" "$TMPD/good.jsonl" > /dev/null && pass "a finished clean run is OK" || fail "a good run was refused"
sh "$KIT/summarize.sh" "$TMPD/fail.jsonl" > /dev/null && fail "plant: a failed row was accepted" || pass "plant: a failed row is refused"
sh "$KIT/summarize.sh" "$TMPD/died.jsonl" > /dev/null && fail "plant: a run that died in a step was accepted" || pass "plant: a trailing running row is refused"
grep -v 'C1-veto-modeset\|B2-modeset_linux' "$TMPD/good.jsonl" > "$TMPD/nomodeset.jsonl"
sh "$KIT/summarize.sh" "$TMPD/nomodeset.jsonl" > /dev/null && fail "plant: a run without the modeset provider rows was accepted" || pass "plant: a run without the modeset rows is refused"
sed 's/"row":"A4-nvrm-info","result":"pass"/"row":"A4-nvrm-info","result":"skip"/' "$TMPD/good.jsonl" > "$TMPD/skipped.jsonl"
sh "$KIT/summarize.sh" "$TMPD/skipped.jsonl" 2>&1 | grep -q 'cannot be waived' && sh "$KIT/summarize.sh" "$TMPD/skipped.jsonl" 2>&1 | grep -q 'make-be.sh -i and -p' && pass "the failure for a skipped nvrm-info row says it cannot be waived and names the make-be.sh flags" || fail "the skipped-row failure does not say how to fix it"
sed 's/"row":"B4-cuda","result":"pass"/"row":"B4-cuda","result":"skip"/' "$TMPD/good.jsonl" > "$TMPD/cudaskip0.jsonl"
sh "$KIT/summarize.sh" "$TMPD/cudaskip0.jsonl" 2>&1 | grep -q 'SUMMARIZE_ALLOW_SKIP=B4-cuda' && pass "the failure for a skipped B4-cuda names the waiver, by row" || fail "the B4-cuda skip failure does not name the waiver"
sh "$KIT/summarize.sh" "$TMPD/fail.jsonl" 2>&1 | grep -q 'make-be.sh\|SUMMARIZE_ALLOW_SKIP' && fail "a failed C1 row gets a make-be or skip hint" || pass "a failed row gets no skip or make-be hint"
sh "$KIT/summarize.sh" "$TMPD/skipped.jsonl" > /dev/null && fail "plant: a skipped required row was accepted" || pass "plant: a skipped required row is refused"
SUMMARIZE_ALLOW_SKIP=1 sh "$KIT/summarize.sh" "$TMPD/skipped.jsonl" > "$TMPD/w1.out" 2>&1 && fail "plant: SUMMARIZE_ALLOW_SKIP=1 waived a row" || { grep -q 'only B4-cuda may be waived' "$TMPD/w1.out" && pass "SUMMARIZE_ALLOW_SKIP=1 (a blanket waiver) is refused and says which row may be waived" || fail "the blanket waiver is refused without the reason: $(head -2 "$TMPD/w1.out")"; }
SUMMARIZE_ALLOW_SKIP=A4-nvrm-info sh "$KIT/summarize.sh" "$TMPD/skipped.jsonl" > /dev/null 2>&1 && fail "plant: the nvrm-info row was waived" || pass "plant: A4-nvrm-info cannot be waived"
sed 's/"row":"C1-veto-nvidia","result":"pass"/"row":"C1-veto-nvidia","result":"skip"/' "$TMPD/good.jsonl" > "$TMPD/vetoskip.jsonl"
for w in C1-veto-nvidia C1-veto-modeset B2-refs-nvidia "B4-cuda C1-veto-nvidia"; do
	SUMMARIZE_ALLOW_SKIP=$w sh "$KIT/summarize.sh" "$TMPD/vetoskip.jsonl" > /dev/null 2>&1 && fail "plant: a skipped veto row was waived with [$w]" || pass "plant: a skipped veto row cannot be waived with [$w]"
done
sed 's/"row":"B4-cuda","result":"pass"/"row":"B4-cuda","result":"skip"/' "$TMPD/good.jsonl" > "$TMPD/cudaskip.jsonl"
SUMMARIZE_ALLOW_SKIP=B4-cuda sh "$KIT/summarize.sh" "$TMPD/cudaskip.jsonl" > "$TMPD/w2.out" 2>&1 && grep -q '^PARTIAL' "$TMPD/w2.out" && ! grep -q '^OK' "$TMPD/w2.out" && pass "a skipped B4-cuda is waivable by name and the verdict is PARTIAL, not OK" || fail "B4-cuda waiver: $(tail -2 "$TMPD/w2.out")"
sh "$KIT/summarize.sh" "$TMPD/cudaskip.jsonl" > /dev/null 2>&1 && fail "plant: a skipped B4-cuda was accepted with no waiver" || pass "plant: a skipped B4-cuda needs the waiver"
# arguments: --kit and --hashes go together, and nothing may follow the results file
sh "$KIT/summarize.sh" --kit abc123 "$TMPD/good.jsonl" > /dev/null 2>&1 && fail "plant: --kit without --hashes was accepted" || pass "plant: --kit without --hashes is refused"
sh "$KIT/summarize.sh" --hashes "$TMPD/armed.sha256" "$TMPD/good.jsonl" > /dev/null 2>&1 && fail "plant: --hashes without --kit was accepted" || pass "plant: --hashes without --kit is refused"
sh "$KIT/summarize.sh" "$TMPD/good.jsonl" --kit def456 > /dev/null 2>&1 && fail "plant: options after the results file were silently dropped" || pass "plant: arguments after the results file are refused"
sed 's/"row":"B3-nvkms-ioctl","result":"pass"/"row":"B3-nvkms-ioctl","result":"skip"/' "$TMPD/good.jsonl" > "$TMPD/b3skip.jsonl"
sh "$KIT/summarize.sh" "$TMPD/b3skip.jsonl" 2>&1 | grep -q 'nvidia_modeset_linux is not loaded' && pass "a skipped B3-nvkms-ioctl names nvidia_modeset_linux" || fail "the B3 skip hint does not name the provider"
# provenance: kit commit and staged against loaded hashes
sed 's/ kit abc123/ kit unknown/' "$TMPD/good.jsonl" > "$TMPD/nokit.jsonl"
sh "$KIT/summarize.sh" "$TMPD/nokit.jsonl" > /dev/null 2>&1 && fail "plant: a run with no kit commit was accepted" || pass "plant: a run whose start row has no kit commit is refused"
grep -v '^{"row":"start"' "$TMPD/good.jsonl" > "$TMPD/nostart.jsonl"
sh "$KIT/summarize.sh" "$TMPD/nostart.jsonl" > /dev/null 2>&1 && fail "plant: a run with no start row was accepted" || pass "plant: a run with no start row is refused"
H2=2222222222222222222222222222222222222222222222222222222222222222
good_rows abc123 "$H2" > "$TMPD/stale.jsonl"
sh "$KIT/summarize.sh" "$TMPD/stale.jsonl" > "$TMPD/stale.out" 2>&1 && fail "plant: a loaded nvidia.ko that is not the staged one was accepted" || { grep -q 'is not the staged one' "$TMPD/stale.out" && pass "plant: a loaded module that is not the staged one is refused" || fail "stale-module refusal without the reason: $(tail -1 "$TMPD/stale.out")"; }
grep -v 'HASH-loaded' "$TMPD/good.jsonl" > "$TMPD/noloaded.jsonl"
sh "$KIT/summarize.sh" "$TMPD/noloaded.jsonl" > /dev/null 2>&1 && fail "plant: a run with no loaded-module hashes was accepted" || pass "plant: a run with no loaded-module hashes is refused"
sh "$KIT/summarize.sh" --kit abc123 --hashes "$TMPD/armed.sha256" "$TMPD/good.jsonl" > "$TMPD/prov.out" 2>&1 && grep -q '^OK' "$TMPD/prov.out" && pass "--kit and --hashes that match the results give OK" || fail "matching --kit/--hashes: $(tail -2 "$TMPD/prov.out")"
sh "$KIT/summarize.sh" --kit def456 --hashes "$TMPD/armed.sha256" "$TMPD/good.jsonl" > /dev/null 2>&1 && fail "plant: results of another kit were accepted" || pass "plant: results from another kit commit are refused"
sed "s/^$H1 nvidia.ko/$H2 nvidia.ko/" "$TMPD/armed.sha256" > "$TMPD/armed2.sha256"
sh "$KIT/summarize.sh" --kit abc123 --hashes "$TMPD/armed2.sha256" "$TMPD/good.jsonl" > /dev/null 2>&1 && fail "plant: results of other modules were accepted" || pass "plant: results that do not match the armed hash list are refused"
# C4: the unloads after the providers are required unless nvidia_drm holds the core (C4-core skipped)
grep -v 'C4-nvidia' "$TMPD/good.jsonl" > "$TMPD/noc4.jsonl"
sh "$KIT/summarize.sh" "$TMPD/noc4.jsonl" > /dev/null 2>&1 && fail "plant: a run with no C4-nvidia row was accepted" || pass "plant: a run without C4-nvidia is refused when nvidia_drm is absent"
{ grep -v 'C4-nvidia\|C4-modeset\|"row":"done"' "$TMPD/good.jsonl"; row C4-core skip "nvidia_drm is loaded; the core stays"; row done info end; } > "$TMPD/drm.jsonl"
sh "$KIT/summarize.sh" "$TMPD/drm.jsonl" > /dev/null 2>&1 && pass "with nvidia_drm loaded (C4-core skipped) the C4 rows are not required" || fail "a nvidia_drm run was refused for its C4 rows"
sh "$KIT/summarize.sh" "$TMPD/nopass.jsonl" > /dev/null && fail "plant: a run with no pass row was accepted" || pass "plant: a run with no pass row is refused"

# make-be.sh: the dry run changes nothing and puts no Linux module in kld_list
out=$(sh "$KIT/make-be.sh" -b base --dry-run -t "$TMPD/none" 2>&1) && pass "dry run succeeds" || fail "dry run failed: $out"
case $out in *'linux_bridge_testboot.marker: nvidia-linux-bridge-test-'*'(mode 0444)'*) pass "G6: the dry run writes the marker with the BE name and mode 0444" ;; *) fail "G6: the dry run has no marker write with its BE name" ;; esac
# has_bare_shutdown FILE: 0 when a bare shutdown command word remains.  The one detector is
# bare_shutdown_lines in the kit's bare-shutdown-check.sh; an unreadable file counts as bare.
. "$KIT/bare-shutdown-check.sh"
has_bare_shutdown() {
	[ -n "$(bare_shutdown_lines "$1")" ]
}
make_be_guard_ok() {
	! has_bare_shutdown "$1"
}
make_be_guard_ok "$KIT/make-be.sh" && pass "G6: make-be.sh has no bare shutdown command" || fail "G6: make-be.sh has a bare shutdown command"
cp "$KIT/make-be.sh" "$TMPD/make-be-shutdown"
printf '\nshutdown -r now\n' >> "$TMPD/make-be-shutdown"
! cmp -s "$KIT/make-be.sh" "$TMPD/make-be-shutdown" && { make_be_guard_ok "$TMPD/make-be-shutdown" && fail "G6 control: a planted make-be.sh shutdown command was not seen" || pass "G6 control: a planted make-be.sh shutdown command is seen"; } || fail "G6 control: the make-be.sh mutant did not differ"
case $out in *'linux_enable=NO'*) pass "the clone sets linux_enable=NO" ;; *) fail "no linux_enable=NO in the plan" ;; esac
case $out in *'kld_list="nvidia_gsp_ga10x_fw nvidia nvidia-modeset"'*) pass "kld_list is the native modules only, by file name" ;; *) fail "unexpected kld_list in the plan" ;; esac
case $out in *'testboot-return'*) pass "the plan installs testboot-return" ;; *) fail "the plan does not install testboot-return" ;; esac
case $out in *'kldxref'*) pass "the plan runs kldxref on the staged directory" ;; *) fail "the plan has no kldxref" ;; esac
case $out in *'cp '*nvidia_linux.ko*) pass "nvidia_linux.ko is staged" ;; *) fail "nvidia_linux.ko is not staged" ;; esac
for bad in linux64 linux_common nvidia_linux nvidia_modeset_linux nvidia_uvm; do
	sh "$KIT/make-be.sh" -b base --dry-run -k "nvidia $bad" > /dev/null 2>&1 && fail "plant: -k with $bad was accepted" || pass "plant: -k with $bad is refused"
done
sh "$KIT/make-be.sh" --dry-run > /dev/null 2>&1 && fail "plant: no -b was accepted" || pass "plant: a missing -b is refused"
sh "$KIT/make-be.sh" -b base --dry-run -i /x > /dev/null 2>&1 && fail "plant: -i without -p was accepted" || pass "plant: -i without -p is refused"
sh "$KIT/make-be.sh" -b base --dry-run -V 'a;b' > /dev/null 2>&1 && fail "plant: a bad -V was accepted" || pass "plant: a bad -V is refused"

# recorder structure, as functions that a mutant of the recorder must fail
K=$KIT/linux_bridge_testboot
# order_ok FILE: the no-Linux row precedes the Linuxulator load; the modeset
# veto precedes the modeset provider's unload; the nvidia veto comes after
# nvidia-modeset is unloaded (so nvidia_linux is the only holder of nvidia) and
# before nvidia_linux is unloaded.
order_ok() {
	a=$(grep -n 'row A2-no-linux ' "$1" | head -1 | cut -d: -f1)
	b=$(grep -n 'service linux onestart' "$1" | head -1 | cut -d: -f1)
	vm=$(grep -n 'veto C1-veto-modeset' "$1" | head -1 | cut -d: -f1)
	um=$(grep -n 'kldunload nvidia_modeset_linux' "$1" | head -1 | cut -d: -f1)
	xm=$(grep -n 'kldunload nvidia-modeset' "$1" | head -1 | cut -d: -f1)
	vn=$(grep -n 'veto C1-veto-nvidia nvidia nvidia' "$1" | head -1 | cut -d: -f1)
	un=$(grep -n 'kldunload nvidia_linux' "$1" | head -1 | cut -d: -f1)
	[ -n "$a" ] && [ -n "$b" ] && [ -n "$vm" ] && [ -n "$um" ] && [ -n "$xm" ] && [ -n "$vn" ] && [ -n "$un" ] || return 1
	[ "$a" -lt "$b" ] && [ "$vm" -lt "$um" ] && [ "$xm" -lt "$vn" ] && [ "$vn" -lt "$un" ]
}
order_ok "$K" && pass "the recorder runs phase A before the Linuxulator load and the veto before the provider unload" || fail "recorder order"
# move_line FILE PATTERN AFTER: the first line matching PATTERN is moved to just after the first line matching AFTER
move_line() {
	awk -v pat="$2" -v aft="$3" 'NR == FNR { if (!held && $0 ~ pat) { held = $0; hn = FNR } next }
	    FNR == hn { next } { print } !done && $0 ~ aft { print held; done = 1 }' "$1" "$1"
}
# plant 1: the Linuxulator load moved above the no-Linux row (and the mutant still has the line)
move_line "$K" 'service linux onestart' 'row start info' > "$TMPD/mut1"
grep -q 'service linux onestart' "$TMPD/mut1" && pass "plant 1 really moves the line (it is still there)" || fail "plant 1 deleted the line instead of moving it"
order_ok "$TMPD/mut1" && fail "plant: a recorder that loads linux64 first passed the order check" || pass "plant: loading linux64 first fails the order check"
# plant 2: the nvidia veto moved above the nvidia-modeset unload (nvidia-modeset still holds nvidia)
move_line "$K" 'veto C1-veto-nvidia nvidia nvidia' 'kldunload nvidia_modeset_linux' > "$TMPD/mut2"
grep -q 'veto C1-veto-nvidia nvidia nvidia' "$TMPD/mut2" && pass "plant 2 really moves the line" || fail "plant 2 deleted the line"
order_ok "$TMPD/mut2" && fail "plant: a nvidia veto while nvidia-modeset still holds nvidia passed" || pass "plant: the nvidia veto before the modeset unload fails the order check"
# plant 3: the modeset veto moved below the modeset provider's unload
move_line "$K" 'veto C1-veto-modeset nvidia-modeset' 'kldunload nvidia_modeset_linux' > "$TMPD/mut-veto-modeset"
grep -q 'veto C1-veto-modeset nvidia-modeset' "$TMPD/mut-veto-modeset" && pass "plant 3 really moves the line" || fail "plant 3 deleted the line"
order_ok "$TMPD/mut-veto-modeset" && fail "plant: a modeset veto after the provider unload passed" || pass "plant: the modeset veto after the provider unload fails the order check"
# the Refs evidence of the veto: refs_row passes only when the provider added exactly one
# reference (a provider with no MODULE_DEPEND, or one that raced another holder, does not)
refs_case() {	# refs_case <before> <after>: the result word refs_row writes
	: > "$TMPD/refs.jsonl"
	env LINUX_BRIDGE_TESTBOOT_SOURCE_ONLY=1 sh -c '
		. "$1"; OUT=$2; sync() { :; }
		refs_row B2-refs-nvidia nvidia "$3" "$4" nvidia_linux' sh "$K" "$TMPD" "$1" "$2" > /dev/null 2>&1
	mv "$TMPD/results.jsonl" "$TMPD/refs.jsonl" 2> /dev/null
	sed -n 's/^{"row":"B2-refs-nvidia","result":"\([a-z]*\)".*/\1/p' "$TMPD/refs.jsonl"
}
[ "$(refs_case 1 2)" = pass ] && pass "refs_row: one more reference after the provider loads passes" || fail "refs_row: 1 -> 2 is not a pass"
[ "$(refs_case 1 1)" = fail ] && pass "plant: a provider that adds no reference (no MODULE_DEPEND) fails the Refs row" || fail "plant: 1 -> 1 was accepted"
[ "$(refs_case 1 3)" = fail ] && pass "plant: two extra references (another holder) fail the Refs row" || fail "plant: 1 -> 3 was accepted"
[ "$(refs_case "" 2)" = fail ] && pass "plant: an unreadable Refs column fails the row" || fail "plant: an unreadable before value was accepted"
[ "$(refs_case 1 x)" = fail ] && pass "plant: a non-numeric Refs value fails the row" || fail "plant: a non-numeric after value was accepted"
# the recorder reads the count before the provider's kldload and after it, for both providers
refs_struct_ok() {	# refs_struct_ok <recorder>: for each provider the count is read before the rc script runs and its row follows
	for pair in 'r0=\$(refs_of nvidia)|refs_row B2-refs-nvidia ' 'm0=\$(refs_of nvidia-modeset)|refs_row B2-refs-modeset '; do
		_b=$(grep -n "_${pair%%|*}" "$1" | head -1 | cut -d: -f1)
		_l=$(grep -n 'service nvidia_linux onestart' "$1" | head -1 | cut -d: -f1)
		_a=$(grep -n "${pair##*|}" "$1" | awk -F: -v l="${_l:-0}" '$1 > l { print $1; exit }')
		[ -n "$_b" ] && [ -n "$_l" ] && [ -n "$_a" ] && [ "$_b" -lt "$_l" ] && [ "$_l" -lt "$_a" ] || return 1
	done
}
refs_struct_ok "$K" && pass "the recorder reads Refs before and after each provider's kldload" || fail "the recorder does not read Refs around the provider loads"
sed 's/refs_row B2-refs/: B2-refs/' "$K" > "$TMPD/mut-norefs"
refs_struct_ok "$TMPD/mut-norefs" && fail "plant: a recorder without the Refs rows passed the structure check" || pass "plant: a recorder without the Refs rows fails the structure check"
# plant: only the nvidia row deleted (the modeset row after it must not stand in for it)
sed 's/refs_row B2-refs-nvidia /: B2-refs-nvidia /' "$K" > "$TMPD/mut-onerow"
cmp -s "$K" "$TMPD/mut-onerow" && fail "plant: the one-row sed changed nothing" || { refs_struct_ok "$TMPD/mut-onerow" && fail "plant: a recorder without the nvidia Refs row passed the structure check" || pass "plant: deleting only the nvidia Refs row fails the structure check"; }
# the failure detail points at the before/after snapshots, and summarize.sh hints at them
refs_case 1 3 > /dev/null
grep -q 'refs-B2-refs-nvidia' "$TMPD/refs.jsonl" && pass "a failed Refs row names the kldstat snapshots" || fail "a failed Refs row does not name the snapshots"
sed 's/"row":"B2-refs-nvidia","result":"pass","detail":"ok"/"row":"B2-refs-nvidia","result":"fail","detail":"kldstat Refs of nvidia: 1 before, 3 after"/' "$TMPD/good.jsonl" > "$TMPD/refsfail.jsonl"
sh "$KIT/summarize.sh" "$TMPD/refsfail.jsonl" 2>&1 | grep -q 'refs-B2-refs-nvidia-before' && pass "summarize.sh hints at the Refs snapshots for a failed Refs row" || fail "no snapshot hint for a failed Refs row"
sed 's/"row":"B2-modeset_linux","result":"pass"/"row":"B2-modeset_linux","result":"skip"/' "$TMPD/good.jsonl" > "$TMPD/mskip.jsonl"
sh "$KIT/summarize.sh" "$TMPD/mskip.jsonl" 2>&1 | grep -q 'nvidia-modeset (the file name) to kld_list' && pass "a skipped B2-modeset_linux gets the kld_list hint naming the file" || fail "no hint for a skipped B2-modeset_linux"
move_line "$K" '_r0=.*refs_of nvidia[)]' 'service nvidia_linux onestart' > "$TMPD/mut-lateref" 2> /dev/null
grep -q '_r0=.*refs_of nvidia[)]' "$TMPD/mut-lateref" && ! cmp -s "$K" "$TMPD/mut-lateref" && pass "plant: the late-read mutant moved the line and kept it" || fail "plant: the late-read mutant lost or kept the line in place"
refs_struct_ok "$TMPD/mut-lateref" && fail "plant: reading the Refs after the load passed the structure check" || pass "plant: reading the Refs after the load fails the structure check"
# a Refs row that failed because the provider did not load has no snapshots: no snapshot hint
sed 's/"row":"B2-refs-nvidia","result":"pass","detail":"ok"/"row":"B2-refs-nvidia","result":"fail","detail":"nvidia_linux did not load: no reference count"/' "$TMPD/good.jsonl" > "$TMPD/refsnoload.jsonl"
sh "$KIT/summarize.sh" "$TMPD/refsnoload.jsonl" 2>&1 | grep -q 'refs-B2-refs-nvidia-after' && fail "a Refs row that failed on a load failure gets the snapshot hint" || pass "a Refs row that failed on a load failure gets no snapshot hint"
# the verdict needs the Refs rows: a run without them is refused
grep -v 'B2-refs' "$TMPD/good.jsonl" > "$TMPD/norefs.jsonl"
sh "$KIT/summarize.sh" "$TMPD/norefs.jsonl" > /dev/null && fail "plant: a run without the Refs rows was accepted" || pass "plant: a run without the Refs rows is refused"
# kldunload takes FILE names: the hyphenated modules must not be named by module name
if grep -Eq 'kldunload (nvidia_modeset|nvidia_uvm)([^_A-Za-z]|$)' "$K"; then fail "the recorder unloads nvidia_modeset or nvidia_uvm by module name (kldunload takes the file name)"; else pass "the recorder unloads by file name"; fi
printf 'kldunload nvidia_modeset > x\n' > "$TMPD/mut3"
grep -Eq 'kldunload (nvidia_modeset|nvidia_uvm)([^_A-Za-z]|$)' "$TMPD/mut3" && pass "plant: the module-name check matches a module-name kldunload" || fail "plant: the module-name check cannot fire"
grep -q 'Device busy' "$K" && pass "the veto row asserts the reason (Device busy)" || fail "the veto row does not assert the reason"
grep -q 'boot_nvrm_info.sh' "$K" && pass "the nvrm-info proof is run in phase A" || fail "no nvrm-info proof"
# no developer home directory or user name in the kit, no mkdir -p on the run directory
_home_pattern=/$(printf 'home')/
_user_pattern=mla$(printf 'pointe')
if grep -n -e "$_home_pattern" -e "$_user_pattern" "$KIT"/linux_bridge_testboot "$KIT"/make-be.sh "$KIT"/summarize.sh; then fail "a home directory or user name is stored in the kit"; else pass "no home directory or user name in the kit"; fi
grep -q 'mkdir -p "$OUT"' "$K" && fail "the run directory is made with mkdir -p (follows a planted symlink)" || pass "the run directory is made with mktemp"
# behavioural plant: a planted symlink in the log root must not be followed
mkdir -p "$TMPD/lr" "$TMPD/bin"
chmod 755 "$TMPD/lr"
for c in kldstat kldunload kldload service sync dmesg; do printf '#!/bin/sh\nexit 0\n' > "$TMPD/bin/$c"; chmod +x "$TMPD/bin/$c"; done
mkdir -p "$TMPD/rcconfd"
echo abc123 > "$TMPD/kit.version"
export TMPD
printf '#!/bin/sh\necho "$@" > "$TMPD/return.args"\nexit 0\n' > "$TMPD/bin/testboot-return"; chmod +x "$TMPD/bin/testboot-return"
printf '#!/bin/sh\necho 20260101T000000Z\n' > "$TMPD/bin/date"; chmod +x "$TMPD/bin/date"
echo victim > "$TMPD/victim"
ln -s "$TMPD/victim" "$TMPD/lr/linux-bridge-20260101T000000Z"
run_kit() {	# run_kit <logroot> [recorder]: source the recorder with rc.subr stubbed out, call its start
	env PATH="$TMPD/bin:$PATH" LINUX_BRIDGE_TESTBOOT_SOURCE_ONLY=1 \
	    LB_RUN_DEADMAN="${RUN_DEADMAN:-0}" LB_RUN_UNSET_SHUTDOWN="${RUN_UNSET_SHUTDOWN:-0}" \
	    LB_RUN_AUTOBOOT="${RUN_AUTOBOOT:-}" LB_RUN_RC_FAST="${RUN_RC_FAST:-}" LB_RUN_RC_ARG="${RUN_RC_ARG:-onestart}" \
	    LB_RUN_COPYOUT="${RUN_COPYOUT:-$TMPD/copyout}" LB_RUN_OVERRIDE="${RUN_OVERRIDE:-}" sh -c '
		[ "$LB_RUN_UNSET_SHUTDOWN" != 1 ] || unset linux_bridge_testboot_shutdown
		[ -z "$LB_RUN_OVERRIDE" ] || linux_bridge_testboot_shutdown=$LB_RUN_OVERRIDE
		. "$2"
		linux_bridge_testboot_logroot="$1"
		linux_bridge_testboot_owner=$(id -u)
		linux_bridge_testboot_nvrm_info=/nonexistent/nvrm-info
		linux_bridge_testboot_nvrm_proof=/nonexistent/boot_nvrm_info.sh
		linux_bridge_testboot_deadman=$LB_RUN_DEADMAN
		linux_bridge_testboot_lockfile=$TMPD/no-shutdown-lock
		linux_bridge_testboot_marker=$TMPD/test-boot.marker
		linux_bridge_testboot_bectl=$TMPD/bin/bectl
		autoboot=$LB_RUN_AUTOBOOT
		rc_fast=$LB_RUN_RC_FAST
		rc_arg=$LB_RUN_RC_ARG
		linux_bridge_testboot_rcconfd=$TMPD/rcconfd
		linux_bridge_testboot_return=$TMPD/bin/testboot-return
		linux_bridge_testboot_normal_be=normal-be
		linux_bridge_testboot_copyout=$LB_RUN_COPYOUT
		linux_bridge_testboot_hashes=$TMPD/nohashes
		linux_bridge_testboot_version=$TMPD/kit.version
		linux_bridge_testboot_start' sh "$1" "${2:-$K}" 2>&1
}
latest_results() { ls -1 "$1"/linux-bridge-*/results.jsonl 2> /dev/null | tail -1; }

# G3: replace the sole real-path literal with a second sentinel before any
# default-shutdown run. A non-root onestart must refuse before calling it.
G3COPY=$TMPD/linux_bridge_testboot.sentinel
_real_count=$(grep -Fo '/sbin/shutdown' "$K" | wc -l | tr -d ' ')
[ "$_real_count" = 1 ] && pass "G3: the original recorder has exactly one real-shutdown literal" || fail "G3: expected one real-shutdown literal, got $_real_count"
sed "s|/sbin/shutdown|$SENT2/real-shutdown|" "$K" > "$G3COPY"
_copy_count=$(grep -Fo '/sbin/shutdown' "$G3COPY" | wc -l | tr -d ' ')
_g3safe=0
if [ "$_real_count" = 1 ] && [ "$_copy_count" = 0 ] && ! cmp -s "$K" "$G3COPY"; then
	_g3safe=1
	pass "G3: the sentinel substitution differs and leaves no real-shutdown literal"
else
	fail "G3: the sentinel substitution was not proven safe"
fi
RUN_COPYOUT=$TMPD/guard-copyout
if [ "$(id -u)" = 0 ]; then
	fail "G3: the real-default refusal test must run as the current non-root user"
elif [ "$_g3safe" = 1 ]; then
	mkdir -p "$TMPD/g3"
	RUN_DEADMAN=1
	RUN_UNSET_SHUTDOWN=1
	RUN_AUTOBOOT=
	RUN_RC_ARG=onestart
	run_kit "$TMPD/g3" "$G3COPY" > "$TMPD/g3.out" || true
	_g3res=$(latest_results "$TMPD/g3")
	if [ ! -s "$SENT2/hits" ] && grep -q '"row":"deadman","result":"fail","detail":"REFUSED: not calling shutdown: uid ' "$_g3res"; then
		pass "G3: the real default is refused on non-root onestart, names uid, and does not hit the sentinel"
	else
		fail "G3: non-root refusal or its uid detail is missing, or the sentinel was hit"
	fi
	# Fake every non-uid condition as far as an unprivileged test can: boot
	# context, marker, and the next-boot BE. The uid refusal must still win.
	printf 'guard-be\n' > "$TMPD/test-boot.marker"
	printf '#!/bin/sh\n[ "$1 $2" = "list -H" ] || exit 1\nprintf "guard-be\\tN\\n"\n' > "$TMPD/bin/bectl"
	chmod 755 "$TMPD/bin/bectl"
	mkdir -p "$TMPD/g3-all"
	RUN_AUTOBOOT=yes
	RUN_RC_FAST=yes
	RUN_RC_ARG=start
	run_kit "$TMPD/g3-all" "$G3COPY" > "$TMPD/g3-all.out" || true
	_g3allres=$(latest_results "$TMPD/g3-all")
	if [ ! -s "$SENT2/hits" ] && grep -q '"row":"deadman","result":"fail","detail":"REFUSED: not calling shutdown: uid .*this boot is NOT protected against a hang' "$_g3allres"; then
		pass "G3: faked boot and matching BE conditions do not bypass the non-root uid refusal, and the row says the boot is not protected"
	else
		fail "G3: refusal with boot and BE conditions faked did not name uid, lacked the suffix, or the sentinel was hit"
	fi
	# F1: at a boot (autoboot, rc_fast, start) a stub override is ignored: the real conditions
	# apply, so the non-root uid refuses and the stub is not called.
	mkdir -p "$TMPD/g3-bootstub"
	: > "$LB_STUB_LOG"
	RUN_UNSET_SHUTDOWN=0
	run_kit "$TMPD/g3-bootstub" "$G3COPY" > "$TMPD/g3-bootstub.out" || true
	_g3bsres=$(latest_results "$TMPD/g3-bootstub")
	if [ ! -s "$SENT2/hits" ] && [ ! -s "$LB_STUB_LOG" ] && grep -q '"row":"deadman","result":"fail","detail":"REFUSED: not calling shutdown: uid ' "$_g3bsres"; then
		pass "F1: at an rc boot the stub override is ignored, the real conditions refuse (uid) and the stub is not called"
	else
		fail "F1: at an rc boot the stub override was honoured or the sentinel was hit"
	fi
	# G3 overrides: an override that is not a safe absolute stub is refused (REFUSED row, empty
	# stub log, no sentinel hit).  The setuid file is only a mode on a copy of our own stub.
	cp "$GUARD/shutdown-stub" "$GUARD/shutdown-suid" && chmod u+s "$GUARD/shutdown-suid"
	RUN_UNSET_SHUTDOWN=0
	RUN_AUTOBOOT=
	RUN_RC_FAST=
	RUN_RC_ARG=onestart
	if [ -u "$GUARD/shutdown-suid" ]; then
		for _g3o in true relative setuid; do
			case $_g3o in
			true) RUN_OVERRIDE=true ;;
			relative) RUN_OVERRIDE=shutdown-stub ;;
			setuid) RUN_OVERRIDE=$GUARD/shutdown-suid ;;
			esac
			mkdir -p "$TMPD/g3o-$_g3o"
			: > "$LB_STUB_LOG"
			run_kit "$TMPD/g3o-$_g3o" "$G3COPY" > "$TMPD/g3o-$_g3o.out" || true
			_g3ores=$(latest_results "$TMPD/g3o-$_g3o")
			if [ ! -s "$SENT2/hits" ] && [ ! -s "$LB_STUB_LOG" ] && [ -n "$_g3ores" ] &&
			    grep -q '"row":"deadman","result":"fail","detail":"REFUSED: not calling shutdown: ' "$_g3ores"; then
				pass "G3: override '$_g3o' is refused: REFUSED row, empty stub log, no sentinel hit"
			else
				fail "G3: override '$_g3o' was not refused, called the stub or hit the sentinel"
			fi
		done
	else
		fail "G3: could not make the setuid stub copy"
	fi
	RUN_OVERRIDE=
	# the decided hand-run stub case: an absolute non-setuid stub is used outside a boot
	mkdir -p "$TMPD/g3o-hand"
	: > "$LB_STUB_LOG"
	run_kit "$TMPD/g3o-hand" "$G3COPY" > "$TMPD/g3o-hand.out" || true
	_g3hres=$(latest_results "$TMPD/g3o-hand")
	if [ ! -s "$SENT2/hits" ] && [ -s "$LB_STUB_LOG" ] && [ -n "$_g3hres" ] && grep -q 'stubbed shutdown' "$_g3hres"; then
		pass "G3 control: same stub on a hand run is used (decided: a stub cannot reboot)"
	else
		fail "G3 control: the stub on a hand run was not used"
	fi
	RUN_UNSET_SHUTDOWN=1
else
	fail "G3: runtime refusal was not run because the sentinel copy was unsafe"
fi
RUN_DEADMAN=0
RUN_UNSET_SHUTDOWN=0
RUN_AUTOBOOT=
RUN_RC_FAST=
RUN_RC_ARG=onestart


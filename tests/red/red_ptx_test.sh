#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# red_ptx_test.sh - the engine of the PTX red set (tests/red/run-ptx.sh)
# against a fake compiler (fixtures/fake_ptxc.sh): it passes when an entry is
# red for its recorded reason, tells "now passes", "red for another reason"
# and "only partly built", tells a check that cannot judge from one that can,
# and refuses what it cannot read.  Each check is shown twice: a compiler
# that behaves as the entry records makes it pass, one that does not makes
# it fail.
# usage: sh tests/red/red_ptx_test.sh      (TMPDIR names a scratch directory)

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
: "${TMPDIR:?set TMPDIR to the scratch directory}"
W=$(mktemp -d "$TMPDIR/red-ptx-test.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT INT TERM
PASS=0
FAIL=0
EXIT_OK=0
EXIT_MISMATCH=1
EXIT_ERROR=2
ok() { PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }

# compiler MODEL: a command that is the fake compiler in that model
compiler() {
	_c=$W/cc-$(printf '%s' "$1" | tr -c 'A-Za-z0-9' '_')
	printf '#!/bin/sh\nFAKE_PTXC_MODEL=%s exec sh "%s" "$@"\n' "$1" "$HERE/fixtures/fake_ptxc.sh" >"$_c"
	chmod +x "$_c"
	echo "$_c"
}
# table NAME ENTRY...: a table of the fake compiler
table() {
	_t=$W/$1.tab
	shift
	printf '@area fake\n@lib fake\n' >"$_t"
	for _e in "$@"; do printf '%s\n' "$_e" >>"$_t"; done
	echo "$_t"
}
# check NAME MODEL WANTED-EXIT PATTERN TABLE
check() {
	RED_PTX_COMPILER=$(compiler "$2") sh "$HERE/run-ptx.sh" "$5" >"$W/out" 2>&1
	_rc=$?
	if [ "$_rc" -eq "$3" ] && grep -q -- "$4" "$W/out"; then
		ok "$1"
	else
		bad "$1 (exit $_rc, wanted $3 with: $4)"
		sed -n '1,8p' "$W/out"
	fi
}

ONE='a-1 | fakeop | form-refused | s | the form is built | form=stmt:fakeop.u32 %r1,%r2; => fakeop ;; ctl=stmt:add.u32 %r1,%r2,%r3;'
t=$(table one "$ONE")
check "a refused form is red for its reason" only:fakeop $EXIT_OK "1 red for their reason" "$t"
check "a form that compiles is reported as now passing" right $EXIT_MISMATCH "NOW PASSES a-1" "$t"
check "a refusal with other words is told as another reason" only:fakeop $EXIT_MISMATCH "MISMATCH a-1" "$(table words2 "${ONE%=> fakeop*}=> other words ;; ctl=stmt:add.u32 %r1,%r2,%r3;")"
check "a base that the compiler refuses is an error" refuse $EXIT_ERROR "CONTROL" "$t"
check "a neighbour that the compiler refuses is an error" only:add.u32 $EXIT_ERROR "the neighbour is refused" "$t"
check "a fault of the compiler is an error" fault $EXIT_ERROR "ERROR" "$t"

BLUNT='a-2 | fakeop | form-refused | s | the form is built | form=stmt:fakeop.u32 %r1,%r2; => fakeop ;; grows=no'
check "a check that cannot fail is an error" only:fakeop $EXIT_ERROR "against the model noop" "$(table blunt "$BLUNT")"

TWO='a-3 | fakeop | form-refused | s | both forms are built | form=stmt:fakeop.u32 %r1,%r2; => op.u32 ;; form=stmt:otherop.u32 %r1,%r2; => op.u32'
check "two forms refused are red" only:op.u32 $EXIT_OK "1 red for their reason" "$(table two "$TWO")"
check "a form built and another refused is told as partly built" only:otherop $EXIT_MISMATCH "PARTLY" "$(table two2 "$TWO")"

EFF='a-4 | .cap | effect-absent | s | the cap holds | pressure=100 ;; form=entry:.maxnreg 32 ;; json=gprs<=32'
check "a form that is accepted and ignored is red for effect-absent" ignore $EXIT_OK "1 red for their reason" "$(table eff "$EFF")"
check "a form that takes effect is reported as now passing" right $EXIT_MISMATCH "NOW PASSES a-4" "$(table eff2 "$EFF")"
check "an effect-absent entry whose form is refused is another reason" only:maxnreg $EXIT_MISMATCH "MISMATCH a-4" "$(table eff3 "$EFF")"

EX='a-5 | x | no-known-path: nobody knows how | s | it works | -
a-6 | y | needs-hardware: the clock needs the card | s | it runs | -'
check "an exempt entry is skipped" right $EXIT_OK "2 skipped" "$(table ex "$EX")"
check "the exemption says why" right $EXIT_OK "needs-hardware: the clock needs the card" "$(table ex2 "$EX")"

check "an unknown reason is an error" right $EXIT_ERROR "not one of the list" "$(table rs 'a-7 | x | because | s | p | form=stmt:x;')"
check "an unknown item is an error" right $EXIT_ERROR "unknown item" "$(table it 'a-8 | x | form-refused | s | p | form=stmt:x; ;; colour=red')"
check "a line with five fields is an error" right $EXIT_ERROR "six wanted" "$(table fl 'a-9 | x | form-refused | s | p')"

printf '%d passed, %d failed\n' "$PASS" "$FAIL"
[ "$FAIL" -eq 0 ]

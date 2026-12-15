#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# native_rows_char_test.sh - characterization of the rows the native-tools test-boot kit writes and reads today
# (Track #2371): what summarize.py makes of a results.jsonl.  It pins what must not change when the rows get a
# native or linux label: the planned rows, the verdict rules and the exit codes.  It also pins the gap the label
# closed: a row of the linux layer on a planned row was read as a native pass (exit 0, 41 native rows); the label
# commit turned those lines (exit 1, 40 native rows, the linux row listed in answered_rows).
#
# Run: TMPDIR=<scratch dir> sh tests/native_rows_char_test.sh
# TMPDIR must name an existing scratch directory; the system /tmp is never used.

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
case $TMPDIR in
/*) ;;
*) echo "native_rows_char_test: TMPDIR must be absolute" >&2; exit 99 ;;
esac
repo=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
KIT=$repo/tests/native-tools-testboot
PY="/usr/local/bin/python3 -I"
SUMM="$PY $KIT/summarize.py"
T=$(mktemp -d "$TMPDIR/native-rows-char.XXXXXX") || exit 99
trap 'rm -rf "$T"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

PASS=0
FAIL=0
ok() { PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
no() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }
expect() {	# expect <want> <got> <what>
	if [ "$1" = "$2" ]; then ok "$3"; else no "$3 (got $2, want $1)"; fi
}

planned=$($SUMM --planned)

# mkrun <dir> <status of every planned row but done> [<row>=<status>[:<layer>] ...]: a run in which every planned row
# has the status and the layer native; a named row gets the given status (and layer) instead.  Each row is written
# once, so no case depends on how a repeated row is read.
mkrun() {
	_dir=$1; _def=$2; shift 2
	mkdir -p "$_dir"; : > "$_dir/results.jsonl"
	for _r in $planned; do
		_s=$_def
		[ "$_r" = done ] && _s=info
		_l=native
		for _o in "$@"; do
			[ "${_o%%=*}" = "$_r" ] || continue
			_v=${_o#*=}; _s=${_v%%:*}
			case $_v in *:*) _l=${_v#*:} ;; esac
		done
		printf '{"row":"%s","status":"%s","detail":"d","layer":"%s","schema_version":1}\n' "$_r" "$_s" "$_l" >> "$_dir/results.jsonl"
	done
}
field() {	# field <summary.json> <python expression over d>
	$PY -c 'import json,sys; d=json.load(open(sys.argv[1])); print(eval(sys.argv[2]))' "$1" "$2"
}

expect 42 "$(echo $planned | wc -w | tr -d ' ')" "the kit plans 42 rows"
expect deadman "$(echo $planned | cut -d' ' -f1)" "the first planned row is deadman"
expect done "$(echo $planned | awk '{print $NF}')" "the last planned row is done"

mkrun "$T/pass" pass
$SUMM "$T/pass" > "$T/pass.out"; expect 0 $? "a run in which every planned row passed exits 0"
expect PASS "$(tail -1 "$T/pass.out")" "that run ends with PASS"
expect pass "$(field "$T/pass/summary.json" "d['verdict']")" "its verdict is pass"
expect pass "$(field "$T/pass/summary.json" "d['native_verdict']")" "its native_verdict is pass"
expect 41 "$(field "$T/pass/summary.json" "len(d['native_rows'])")" "41 rows ran (every planned row but done)"

mkrun "$T/skip" not-available
$SUMM "$T/skip" > "$T/skip.out"; expect 3 $? "a run with not-available rows exits 3"
expect INCOMPLETE "$(tail -1 "$T/skip.out")" "that run ends with INCOMPLETE"

case " $planned " in *" nvrm-info "*) ok "nvrm-info is a planned row" ;; *) no "nvrm-info is not a planned row" ;; esac
mkrun "$T/fail" pass nvrm-info=fail
$SUMM "$T/fail" > "$T/fail.out"; expect 1 $? "a failed row exits 1"
expect FAIL "$(tail -1 "$T/fail.out")" "that run ends with FAIL"
expect nvrm-info "$(field "$T/fail/summary.json" "','.join(d['failed_rows'])")" "the failed row is named"

mkrun "$T/failskip" pass nvrm-info=fail nvrm-s2-memory=not-available
$SUMM "$T/failskip" > /dev/null; expect 1 $? "a failed row and a not-available row together exit 1 (fail beats incomplete)"
mkrun "$T/oneskip" pass nvrm-s2-memory=not-available
$SUMM "$T/oneskip" > /dev/null; expect 3 $? "one not-available row among passes exits 3"
expect nvrm-s2-memory "$(field "$T/oneskip/summary.json" "','.join(d['skipped_rows'])")" "the skipped row is named"
mkrun "$T/gone" pass
grep -v '"row":"gpu-verify"' "$T/gone/results.jsonl" > "$T/gone/x"; mv "$T/gone/x" "$T/gone/results.jsonl"
$SUMM "$T/gone" > /dev/null; expect 1 $? "a planned row the run never wrote, with no row failed, exits 1"
expect error "$(field "$T/gone/summary.json" "[r['status'] for r in d['rows'] if r['name']=='gpu-verify'][0]")" "that row reads as an error"

mkrun "$T/lin" pass nvrm-info=pass:linux
$SUMM "$T/lin" > "$T/lin.out"; _rc=$?
# the gap is closed (Track #2371): the layer is read, so a linux row on a planned row is a fail, not a native pass
expect 1 "$_rc" "a linux row on a planned row gives exit 1 (it was exit 0 before the label)"
expect fail "$(field "$T/lin/summary.json" "d['native_verdict']")" "its native_verdict is fail (it was pass)"
expect 40 "$(field "$T/lin/summary.json" "len(d['native_rows'])")" "it counts 40 native rows, the linux row left out (it was 41)"
expect nvrm-info "$(field "$T/lin/summary.json" "','.join(d['answered_rows'])")" "the linux row is kept, listed as a planned row the linux layer wrote"

mkdir -p "$T/nodir"
$SUMM "$T/nodir/none" > /dev/null 2> "$T/nodir.err"; expect 2 $? "a missing run directory exits 2"
grep -q "usage: summarize.py" "$T/nodir.err" && ok "and it prints the usage line" || no "and it prints the usage line ($(head -1 "$T/nodir.err"))"

printf '\n%s passed, %s failed\n' "$PASS" "$FAIL"
[ "$FAIL" -eq 0 ]

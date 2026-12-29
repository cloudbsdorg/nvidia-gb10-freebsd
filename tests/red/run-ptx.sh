#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# run-ptx.sh - the red set of the PTX compiler: one test for every row of the
# CUDA coverage inventory (docs/coverage/native-cuda.jsonl, area ptx) that
# says "missing" and has an entry in ptx.tab (the ids in tests/red/UNCOVERED
# have none yet: they are listed exceptions, not tested rows).  Same idea as run.sh (read its header first), but the
# thing under test is the compiler (nvptx-compile), not a library.
#
# WHAT AN ENTRY IS.  A small PTX module made of a base that compiles today
# and the form of the row.  The runner builds the module, hands it to the
# compiler and compares what happens with the recorded reason:
#   form-refused  the compiler refuses the form (status 1) and its diagnostic
#                 holds the text the entry records
#   effect-absent the compiler accepts the form and ignores what it means: the
#                 checks of the built form fail (a .maxnreg that does not cap
#                 the registers)
# A row that cannot have a red test says why, as in run.sh:
#   no-known-path: <why>   needs-hardware: <why>      (contract field: -)
#
# THE TABLE.  tests/red/ptx.tab, @each generators as in run.sh.  An entry is
# one line of six fields separated by " | " (blank, bar, blank: a bar inside
# PTX, as in a predicate pair, is written without blanks):
#   id | symbol | reason | section | promise | contract
# The contract is a list of items separated by " ;; ".  PTX is written in it
# as in a file; a ";" ends a statement.
#   sm=N          shader model the compiler is asked for (default 120)
#   target=T      the .target line (default sm_N; sm_90a for the a variants)
#   base=S        statements of every program of the entry
#   top=S         module text before the kernel (functions, globals)
#   entry=S       text between the parameters and the "{" of the kernel
#   pressure=N    N values live at once are added to the base: a program
#                 that needs many registers
#   form=POS:S => TEXT   a form of the row.  POS is stmt (statements of the
#                 kernel), top (module text) or entry (kernel header text);
#                 TEXT is what the refusal says (optional).  Every form is
#                 compiled alone beside the base.  The row is done when all
#                 forms of the entry compile.
#   ctl=POS:S     a neighbour that is valid today: it must compile, which
#                 shows that the refusal is about the form
#   lowers=A,B    when built, the dry report names these forms as lowered
#   json=F<=N     when built, field F of the first kernel of --json is
#                 <=, >=, <, >, == or != N
#   grows=no      statement forms are expected to make the code grow
#                 (code_bytes of the form beats that of the base): switch
#                 it off for a form that builds to nothing
#   says=TEXT     text for the forms that name none
# Every entry needs one check of the built form: grows (the default for a
# statement form), lowers or json.  The engine proves the checks sharp in
# --selftest (and before every run): against a model that builds the form
# right they pass; against one that accepts and does nothing they fail;
# against one that refuses everything the base itself fails.
#
# EXIT.  0: every entry is red for its recorded reason (or skipped with a
# reason).  1: an entry now passes, is built wrong, is red for another
# reason or only partly built.  2: an error (no compiler, a table that cannot
# be read, a base the compiler refuses, a check that cannot tell right from
# wrong, a fault of the compiler).
#
# USAGE.  sh tests/red/run-ptx.sh [--selftest] [TABLE.tab ...]
#         (default: tests/red/ptx.tab)   TMPDIR names a scratch directory.
#         The compiler: RED_PTX_COMPILER, else CUDA_NATIVE_PTX_COMPILER, else
#         nvptx-compile in the PATH of the caller (a name without a slash is
#         looked up there).  --selftest needs none.

CALLER_PATH=$PATH
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
: "${TMPDIR:?set TMPDIR to the scratch directory}"
W=$(mktemp -d "$TMPDIR/red-ptx.XXXXXXXX") || exit 2
trap 'rm -rf "$W"' EXIT INT TERM

EXIT_OK=0
EXIT_MISMATCH=1
EXIT_ERROR=2
DEFAULT_SM=120
REGS_PRESSURE_SLACK=8

die() {
	echo "error: $*" >&2
	exit "$EXIT_ERROR"
}

# ---- the contract of an entry becomes files in a directory -------------------
# parse_entry DIR CONTRACT: one file for each kind of item
parse_entry() {
	_d=$1
	mkdir -p "$_d"
	: >"$_d/forms"
	: >"$_d/ctls"
	: >"$_d/lowers"
	: >"$_d/json"
	printf '%s' "$DEFAULT_SM" >"$_d/sm"
	: >"$_d/target"
	: >"$_d/base"
	: >"$_d/top"
	: >"$_d/entry"
	: >"$_d/says"
	: >"$_d/pressure"
	: >"$_d/grows"
	printf '%s\n' "$2" | awk -v d="$_d" '
	function put(file, text) { printf "%s\n", text >> (d "/" file); close(d "/" file) }
	function setf(file, text) { printf "%s", text > (d "/" file); close(d "/" file) }
	{
		n = split($0, it, / ;; /)
		for (i = 1; i <= n; i++) {
			at = index(it[i], "=")
			if (at == 0) { print "an item without =: " it[i] > "/dev/stderr"; exit 1 }
			k = substr(it[i], 1, at - 1); v = substr(it[i], at + 1)
			if (k == "form") put("forms", v)
			else if (k == "ctl") put("ctls", v)
			else if (k == "lowers" || k == "json") put(k, v)
			else if (k ~ /^(sm|target|base|top|entry|says|pressure|grows)$/) setf(k, v)
			else { print "unknown item " k > "/dev/stderr"; exit 1 }
		}
	}' || return 1
}

# ---- one program --------------------------------------------------------------
# pressure_body N: N loads whose values are all alive until the sum at the end
pressure_body() {
	_pn=$1
	_pi=0
	while [ "$_pi" -lt "$_pn" ]; do
		echo "ld.volatile.global.u32 %q$_pi,[%rd0+$((_pi * 4))];"
		_pi=$((_pi + 1))
	done
	echo "mov.u32 %q$_pn,0;"
	_pi=$((_pn - 1))
	while [ "$_pi" -ge 0 ]; do
		echo "mad.lo.u32 %q$_pn,%q$_pn,%q$_pi,%q$_pi;"
		_pi=$((_pi - 1))
	done
	echo "st.global.u32 [%rd0],%q$_pn;"
}

# make_prog DIR POS TEXT: the module of the entry with a form or a neighbour
# at POS (stmt, top or entry); no POS: the base alone.  On standard output.
make_prog() {
	_d=$1
	_pos=$2
	_text=$3
	_target=$(cat "$_d/target")
	[ -n "$_target" ] || _target=sm_$(cat "$_d/sm")
	_top=$(cat "$_d/top")
	_entry=$(cat "$_d/entry")
	_stmt=
	case $_pos in
	top) _top="$_top $_text" ;;
	entry) _entry="$_entry $_text" ;;
	stmt) _stmt=$_text ;;
	esac
	_np=$(cat "$_d/pressure")
	printf '.version 8.8\n.target %s\n.address_size 64\n%s\n' "$_target" "$(printf '%s' "$_top" | sed 's/;/;\n/g')"
	printf '.visible .entry k(.param .u64 p) %s\n{\n' "$_entry"
	printf '.reg .b32 %%r<16>; .reg .b64 %%rd<8>; .reg .pred %%p<8>; .reg .f32 %%f<8>;\n'
	printf '.reg .f64 %%fd<4>; .reg .b16 %%h<8>;\n'
	[ -z "$_np" ] || printf '.reg .b32 %%q<%d>;\n' $((_np + REGS_PRESSURE_SLACK))
	printf 'ld.param.u64 %%rd0,[p];\n'
	[ -z "$_np" ] || pressure_body "$_np"
	printf '%s\n%s\nret;\n}\n' "$(sed 's/;/;\n/g' "$_d/base")" "$(printf '%s' "$_stmt" | sed 's/;/;\n/g')"
}

# ---- asking the compiler ------------------------------------------------------
# compile COMPILER DIR POS TEXT MODE OUT: MODE is json or dry; the answer is
# in OUT.out, the diagnostic in OUT.err, the status in OUT.rc
compile() {
	make_prog "$2" "$3" "$4" >"$6.ptx"
	case $5 in
	json) "$1" --sm "$(cat "$2/sm")" --json <"$6.ptx" >"$6.out" 2>"$6.err" ;;
	dry) "$1" --sm "$(cat "$2/sm")" --dry --json <"$6.ptx" >"$6.out" 2>"$6.err" ;;
	*) die "compile: unknown mode $5" ;;
	esac
	echo $? >"$6.rc"
}

# jfield FILE FIELD: the first number of that name in a json answer
jfield() {
	sed -n "s/.*\"$2\":\\([0-9][0-9]*\\).*/\\1/p" "$1" | sed -n 1p
}

# lowered FILE NAME: yes when the dry report names the form as lowered
lowered() {
	tr '{' '\n' <"$1" | awk -v n="$2" 'index($0, "\"name\":\"" n "\"") && /"lowered":true/ { f = 1 } END { exit !f }'
}

# compare VALUE OP NUMBER
compare() {
	awk -v a="$1" -v b="$3" -v op="$2" 'BEGIN {
		if (op == "<=") r = (a + 0 <= b + 0); else if (op == ">=") r = (a + 0 >= b + 0)
		else if (op == "<") r = (a + 0 < b + 0); else if (op == ">") r = (a + 0 > b + 0)
		else if (op == "==") r = (a + 0 == b + 0); else if (op == "!=") r = (a + 0 != b + 0)
		else r = 0
		exit !r }'
}

# ---- the checks of a built form ----------------------------------------------
# check_json DIR OUT: every json= item holds for the answer in OUT.out
check_json() {
	while IFS= read -r _c; do
		[ -n "$_c" ] || continue
		_f=$(printf '%s' "$_c" | sed 's/[<>=!].*//')
		_op=$(printf '%s' "$_c" | sed 's/^[A-Za-z_0-9]*\([<>=!]*\).*/\1/')
		_n=$(printf '%s' "$_c" | sed 's/^[A-Za-z_0-9]*[<>=!]*//')
		_v=$(jfield "$2.out" "$_f")
		[ -n "$_v" ] && compare "$_v" "$_op" "$_n" || {
			echo "the answer has $_f=${_v:-none}, the check says $_c"
			return 1
		}
	done <"$1/json"
	return 0
}

# check_lowers DIR OUT: the dry report names every form of lowers= as lowered
check_lowers() {
	_names=$(tr ',' ' ' <"$1/lowers")
	for _n in $_names; do
		lowered "$2.out" "$_n" || {
			echo "the dry report does not show $_n as lowered"
			return 1
		}
	done
	return 0
}

# check_grows DIR POS BASEOUT OUT: the code of the form beats the base's
check_grows() {
	[ "$2" = "stmt" ] || return 0
	[ "$(cat "$1/grows")" = no ] && return 0
	_have=$(jfield "$4.out" code_bytes)
	_base=$(jfield "$3.out" code_bytes)
	compare "${_have:-0}" ">" "${_base:-0}" || {
		echo "the code did not grow: ${_have:-none} bytes against ${_base:-none} of the base"
		return 1
	}
	return 0
}

# ---- the judgement of an entry -----------------------------------------------
# say what happened with one form: prints REFUSED, REFUSED-OTHER, BUILT,
# BUILT-WRONG or ERROR, and the detail on the next line
# judge_form COMPILER DIR POS TEXT SAYS N
judge_form() {
	_o=$W/form.$6
	compile "$1" "$2" "$3" "$4" json "$_o"
	_rc=$(cat "$_o.rc")
	case $_rc in
	"$EXIT_OK") ;;
	1)
		if [ -z "$5" ] || grep -qF -- "$5" "$_o.err"; then
			echo REFUSED
		else
			echo REFUSED-OTHER
		fi
		head -c 200 "$_o.err" | tr '\n' ' '
		echo
		return
		;;
	*) echo ERROR; echo "status $_rc: $(head -c 200 "$_o.err" | tr '\n' ' ')"; return ;;
	esac
	_why=$(check_built "$1" "$2" "$3" "$4" "$_o")
	if [ -n "$_why" ]; then
		echo BUILT-WRONG
		echo "$_why"
	else
		echo BUILT
		echo
	fi
}

# check_built COMPILER DIR POS TEXT OUT: the reasons the built form is wrong
check_built() {
	_w=$(check_json "$2" "$5") || { echo "$_w"; return; }
	_w=$(check_grows "$2" "$3" "$W/base" "$5") || { echo "$_w"; return; }
	if [ -s "$2/lowers" ]; then
		compile "$1" "$2" "$3" "$4" dry "$5.dry"
		_w=$(check_lowers "$2" "$5.dry") || { echo "$_w"; return; }
	fi
}

# judge COMPILER DIR: the outcome of the entry on the first line of the answer
# (CONTROL, ERROR, REFUSED, REFUSED-OTHER, BUILT, BUILT-WRONG, PARTLY), then
# the detail
judge() {
	_comp=$1
	_d=$2
	compile "$_comp" "$_d" "" "" json "$W/base"
	[ "$(cat "$W/base.rc")" -le 1 ] || {
		echo ERROR
		echo "the compiler failed on the base: $(head -c 200 "$W/base.err" | tr '\n' ' ')"
		return
	}
	[ "$(cat "$W/base.rc")" -eq "$EXIT_OK" ] || {
		echo CONTROL
		echo "the base is refused: $(head -c 200 "$W/base.err" | tr '\n' ' ')"
		return
	}
	_k=0
	while IFS= read -r _c; do
		[ -n "$_c" ] || continue
		_k=$((_k + 1))
		compile "$_comp" "$_d" "${_c%%:*}" "${_c#*:}" json "$W/ctl.$_k"
		[ "$(cat "$W/ctl.$_k.rc")" -eq "$EXIT_OK" ] || {
			echo CONTROL
			echo "the neighbour is refused: ${_c#*:}: $(head -c 200 "$W/ctl.$_k.err" | tr '\n' ' ')"
			return
		}
	done <"$_d/ctls"
	judge_forms "$_comp" "$_d"
}

# judge_forms COMPILER DIR: the outcome over every form
judge_forms() {
	_n=0
	_seen=
	_detail=
	while IFS= read -r _line; do
		[ -n "$_line" ] || continue
		_n=$((_n + 1))
		_pt=${_line%% => *}
		_says=
		[ "$_pt" = "$_line" ] || _says=${_line#* => }
		[ -n "$_says" ] || _says=$(cat "$2/says")
		_r=$(judge_form "$1" "$2" "${_pt%%:*}" "${_pt#*:}" "$_says" "$_n")
		_o=$(printf '%s\n' "$_r" | sed -n 1p)
		_x=$(printf '%s\n' "$_r" | sed -n 2p)
		case " $_seen " in *" $_o "*) ;; *) _seen="$_seen $_o" ;; esac
		_detail="$_detail [$_pt] $_x"
	done <"$2/forms"
	[ "$_n" -gt 0 ] || { echo ERROR; echo "the entry has no form"; return; }
	set -- $_seen
	if [ "$#" -gt 1 ]; then
		echo PARTLY
	else
		echo "$1"
	fi
	echo "$_detail"
}

# ---- the self test: right and wrong compilers ---------------------------------
fake() {
	_f=$W/fake-$1
	printf '#!/bin/sh\nFAKE_PTXC_MODEL=%s exec sh "%s" "$@"\n' "$2" "$HERE/fixtures/fake_ptxc.sh" >"$_f"
	chmod +x "$_f"
	echo "$_f"
}

# expect_outcome ID MODEL WANTED DIR: the entry against one model
expect_outcome() {
	_got=$(judge "$(fake "$2" "$2")" "$4" | sed -n 1p)
	[ "$_got" = "$3" ] && return 0
	echo "selftest: $1: against the model $2 the entry says $_got, it must say $3" >&2
	return 1
}

# selftest_entry ID DIR: the checks of the entry tell right from wrong
selftest_entry() {
	_bad=0
	expect_outcome "$1" right BUILT "$2" || _bad=1
	expect_outcome "$1" noop BUILT-WRONG "$2" || _bad=1
	expect_outcome "$1" refuse CONTROL "$2" || _bad=1
	if grep -q "^gprs" "$2/json"; then
		expect_outcome "$1" ignore BUILT-WRONG "$2" || _bad=1
	fi
	return $_bad
}

# ---- the table ---------------------------------------------------------------
# entries TABLE: one entry per line, fields separated by a tab
entries() {
	awk -f "$HERE/expand.awk" "$1" | awk -F' [|] ' -v t="$1" '
	/^[ \t]*#/ || /^[ \t]*$/ || /^@(area|lib|prelude)/ { next }
	NF != 6 { print t ": line " NR ": " NF " fields, six wanted: " $0 > "/dev/stderr"; bad = 1; next }
	{ printf "%s\t%s\t%s\t%s\t%s\t%s\n", $1, $2, $3, $4, $5, $6 }
	END { exit bad }'
}

TAB=$(printf '\t')
MODE=run
if [ "${1:-}" = "--selftest" ]; then
	MODE=selftest
	shift
fi
[ "$#" -gt 0 ] || set -- "$HERE/ptx.tab"

COMPILER=${RED_PTX_COMPILER:-${CUDA_NATIVE_PTX_COMPILER:-nvptx-compile}}
case $COMPILER in
*/*) ;;
*) COMPILER=$(PATH=$CALLER_PATH command -v "$COMPILER") ;;
esac
[ "$MODE" = selftest ] || [ -x "$COMPILER" ] || die "no PTX compiler: set RED_PTX_COMPILER to nvptx-compile"

total=0
red=0
skipped=0
mismatch=0
errors=0
N=0
for table in "$@"; do
	entries "$table" >"$W/entries" || die "$table cannot be read"
	while IFS="$TAB" read -r id symbol reason section promise contract; do
		N=$((N + 1))
		case $reason in
		no-known-path:* | needs-hardware:*)
			echo "skipped $id $symbol $reason"
			skipped=$((skipped + 1))
			continue
			;;
		form-refused | effect-absent) ;;
		*) echo "error: $id: the reason $reason is not one of the list" >&2; errors=$((errors + 1)); continue ;;
		esac
		total=$((total + 1))
		E=$W/e$N
		parse_entry "$E" "$contract" 2>"$W/parse.err" || {
			echo "error: $id: $(cat "$W/parse.err")" >&2
			errors=$((errors + 1))
			continue
		}
		selftest_entry "$id" "$E" || { errors=$((errors + 1)); continue; }
		echo "selftest-ok $id"
		[ "$MODE" = selftest ] && continue
		out=$(judge "$COMPILER" "$E")
		got=$(printf '%s\n' "$out" | sed -n 1p)
		detail=$(printf '%s\n' "$out" | sed -n '2,$p')
		case "$reason:$got" in
		form-refused:REFUSED | effect-absent:BUILT-WRONG)
			echo "red-ok $id $symbol"
			red=$((red + 1))
			;;
		*:CONTROL | *:ERROR)
			echo "error: $id: $got: $detail" >&2
			errors=$((errors + 1))
			;;
		*:BUILT) echo "NOW PASSES $id $symbol: the row can move to covered" >&2; mismatch=$((mismatch + 1)) ;;
		*) echo "MISMATCH $id $symbol: recorded $reason, met $got: $detail" >&2; mismatch=$((mismatch + 1)) ;;
		esac
	done <"$W/entries"
done
echo "red set (ptx): $total entries, $red red for their reason, $skipped skipped, $mismatch changed, $errors errors"
[ "$errors" -eq 0 ] || exit "$EXIT_ERROR"
[ "$mismatch" -eq 0 ] || exit "$EXIT_MISMATCH"
exit "$EXIT_OK"

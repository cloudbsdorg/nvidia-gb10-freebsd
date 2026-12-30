#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# device_target_test.sh - the target of the PTX of the device programs (device/device_target.h): what the programs ask the card for, what
# the compiler is asked about, and that no program has a fixed target of its own.
#   1. device/device_target_test.c: the target of a card, with a scripted driver and a scripted compiler (see the file);
#   2. the sources: every program that loads a module takes its text through device_ptx_text; a program that keeps a fixed target says
#      why in a line "device_target: fixed because ..."; the scan is tried on a program that does neither and must refuse it;
#   3. the compiler's judgement for every capability of the chip tables of libnvrm (compute rows of lib/libnvrm/chips): where
#      NVPTX_COMPILE names the compiler and DEVICE_TARGET_PROGS a directory with the built programs, each exercise is dumped for each
#      capability (DEVICE_PTX_SM, DEVICE_PTX_DUMP) and the dump is compiled for the target it names: it is accepted, or refused with a
#      message that names the form, or the exercise says it is not of that generation (it ends with status 77: SKIPPED by name).  A
#      refusal with no message, or any other status, fails.  Without them this part is said to be skipped, and the exit status is 3.
# usage: TMPDIR=<scratch> sh device_target_test.sh
# Exit 0 all held; 1 one failed; 3 nothing failed and the compiler cases were skipped.
set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
export PATH LC_ALL=C
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/../.." && pwd)
: "${TMPDIR:?set TMPDIR to a scratch directory}"
W=$(mktemp -d "$TMPDIR/device-target.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT
fail=0
skipped=0
ok() { echo "ok   $*"; }
no() { echo "FAIL $*"; fail=$((fail + 1)); }
INC=$REPO/lib/cuda-native/sdk/include
D=$HERE/device

# 1. the target of a card
cc -std=gnu11 -Wall -Wextra -Werror -isystem "$INC" -I"$D" "$D/device_target_test.c" -o "$W/t" 2> "$W/cc.err" ||
    { cat "$W/cc.err"; no "device_target_test.c does not compile"; exit 1; }
( cd "$W" && ./t ) > "$W/t.out" 2>&1
rc=$?
cat "$W/t.out"
[ "$rc" = 0 ] && ok "the cases of the target of a card pass" || no "the cases of the target of a card fail (rc $rc)"

# the state of device_target.h is one object for a program of C and C++ files: the symbol has the same name in both languages
printf '#include "device_target.h"\nvoid *state_of(void) { return device_target_state(); }\n' > "$W/linkage.c"
cp "$W/linkage.c" "$W/linkage.cc"
if cc -std=gnu11 -isystem "$INC" -I"$D" -c "$W/linkage.c" -o "$W/linkage_c.o" 2> /dev/null && c++ -std=c++20 -isystem "$INC" -I"$D" -c "$W/linkage.cc" -o "$W/linkage_cc.o" 2> "$W/cxx.err"; then
	c_symbol=$(nm "$W/linkage_c.o" | awk '$3 ~ /device_target_shared$/ { print $3 }')
	cc_symbol=$(nm "$W/linkage_cc.o" | awk '$3 ~ /device_target_shared$/ { print $3 }')
	[ -n "$c_symbol" ] && [ "$c_symbol" = "$cc_symbol" ] && ok "the state of device_target.h has one name in C and in C++ ($c_symbol)" || no "the state of device_target.h is named '$c_symbol' in C and '$cc_symbol' in C++: a minimum stated in one is not seen by the other"
else
	no "device_target.h does not compile in C and C++: $(head -2 "$W/cxx.err")"
fi
# 2. the sources: a program that loads a module asks for the target of the card, or says why it does not
code_of() { # code_of FILE: the text of the file with its comments taken out (a word in a comment is not a call)
	awk 'BEGIN { c = 0 } { line = $0; out = ""; while (length(line) > 0) { if (c) { i = index(line, "*/"); if (i == 0) { line = "" } else { line = substr(line, i + 2); c = 0 } } else { i = index(line, "/*"); j = index(line, "//"); if (j > 0 && (i == 0 || j < i)) { out = out substr(line, 1, j - 1); line = "" } else if (i > 0) { out = out substr(line, 1, i - 1); line = substr(line, i + 2); c = 1 } else { out = out line; line = "" } } } print out }' "$1"
}
scan() { # scan FILE: 0 when the program does not bypass the target
	code_of "$1" > "$W/code.txt"
	grep -q 'cuModuleLoadData(\|__cudaRegisterFatBinary(' "$W/code.txt" || return 0
	grep -q 'device_target: fixed because [a-z]' "$1" && return 0
	grep -q 'cuModuleLoadData([^,]*, *"' "$W/code.txt" && return 1
	grep -q 'device_ptx_text(' "$W/code.txt" && return 0
	return 1
}
for f in "$D"/*.c "$D"/*.cc; do
	case $f in *_stand_in.c | *_test.c) continue ;; esac
	scan "$f" && ok "$(basename "$f"): its module is built for the target of the card, or it says why not" || no "$(basename "$f") loads a module with a target of its own and does not say why (device_ptx_text, or a line 'device_target: fixed because ...')"
done
# a program that has a main and retargets a text states the lowest target it runs on (device_requires): without one the text's own target
# is its minimum and the exercise is skipped on every lower card
stated() { # stated FILE: 0 when the program with a main that retargets a text states its minimum
	grep -q 'device_ptx_text(' "$1" || return 0
	grep -q '^main(' "$1" || return 0
	grep -q 'device_requires(' "$1"
}
for f in "$D"/*.c "$D"/*.cc; do
	case $f in *_stand_in.c | *_test.c) continue ;; esac
	stated "$f" && ok "$(basename "$f"): it states the lowest target of its exercise, or has no main of its own" || no "$(basename "$f") retargets a text and states no minimum (device_requires)"
done
printf 'int\nmain(void)\n{\n\tconst char *t = device_ptx_text(x, y, 8);\n}\n' > "$W/nomin.c"
stated "$W/nomin.c" && no "the check of the stated minimum accepts a program with none (it cannot fail)" || ok "the check of the stated minimum refuses a program with none"
printf 'int main(void) { cuModuleLoadData(&m, ".target sm_120"); }\n' > "$W/bypass.c"
scan "$W/bypass.c" && no "the scan accepts a program that loads a module with its own target (it cannot fail)" ||
    ok "the scan refuses a program that loads a module with its own target"
printf '/* device_target: fixed because this exercise is of one generation only */\nint main(void) { cuModuleLoadData(&m, ".target sm_120"); }\n' > "$W/said.c"
printf '/* the text comes from device_ptx_text( in the other file */\nint main(void) { cuModuleLoadData(&m, text); }\n' > "$W/comment.c"
scan "$W/comment.c" && no "the scan accepts a comment that names device_ptx_text( beside a load (it cannot fail)" ||
    ok "the scan refuses a comment that names device_ptx_text( beside a load that does not call it"
printf 'int main(void) { t = device_ptx_text(a, b, 8); cuModuleLoadData(&m, ".target sm_120"); }\n' > "$W/beside.c"
scan "$W/beside.c" && no "the scan accepts a literal module beside a call of device_ptx_text (it cannot fail)" ||
    ok "the scan refuses a module with a literal text beside a call of device_ptx_text"
scan "$W/said.c" && ok "the scan accepts a fixed target that says why" || no "the scan refuses a fixed target that says why"
# the table of the exercises of one generation: each row gives its reason
if awk '/^static const struct \{$/ { inside = 1 } inside && /^\t\{ "/ { if ($0 !~ /, "[a-zA-Z]/) bad = 1 } /^};$/ { inside = 0 } END { exit bad }' "$D/device_math.c"; then
	ok "every exercise of one generation in device_math.c gives its reason"
else
	no "a row of the generations of device_math.c has no reason"
fi

# 3. the compiler's judgement for each capability of the tables, against the table of refusals (device/device_target_refusals.tsv): the
# number of refusals is an expectation, not an observation.  A refusal the table does not name fails, a row of the table that compiles fails,
# and a refusal whose message lacks the fragment of its row fails.
# the capabilities are the compiled registry's (device/device_capabilities.c, linked with libnvrm), not the text of the chip files
caps=
if [ -n "${DEVICE_TARGET_PROGS:-}" ] && [ -x "$DEVICE_TARGET_PROGS/device_capabilities" ]; then
	caps=$("$DEVICE_TARGET_PROGS/device_capabilities" | sort -un | tr '\n' ' ')
	expected_caps=$(grep -v '^#' "$D/device_target_capabilities.txt" | sort -un | tr '\n' ' ')
	missing=
	invented=
	for c in $expected_caps; do case " $caps " in *" $c "*) ;; *) missing="$missing $c" ;; esac; done
	for c in $caps; do case " $expected_caps " in *" $c "*) ;; *) invented="$invented $c" ;; esac; done
	if [ -z "$missing$invented" ] && [ -n "$caps" ]; then
		ok "the registry knows exactly the capabilities of device_target_capabilities.txt: $caps"
	else
		no "the registry and device_target_capabilities.txt differ: missing${missing:- none}; invented${invented:- none} (registry: $caps)"
	fi
else
	echo "skip the registry cases: no device_capabilities in DEVICE_TARGET_PROGS (device_target_programs.sh builds it against libnvrm.a)"
	skipped=1
fi
table=$D/device_target_refusals.tsv
expected() { # expected CAP PROG ARG: prints the fragment of the row of the table that expects a refusal here, nothing when none does
	awk -F'\t' -v cap="$1" -v prog="$2" -v arg="$3" '$0 !~ /^#/ && $1 == prog && $2 == arg { n = split($3, c, ","); for (i = 1; i <= n; i++) if ($3 == "all" || c[i] == cap) { print $5; exit } }' "$table"
}
library_expected() { # library_expected CAP PROG ARG: the fragment of the library's refusal the table expects, "accepted" when none
	awk -F'\t' -v cap="$1" -v prog="$2" -v arg="$3" 'BEGIN { found = "accepted" } $0 !~ /^#/ && $1 == prog && $2 == arg { n = split($3, c, ","); for (i = 1; i <= n; i++) if ($3 == "all" || c[i] == cap) found = $7 } END { print found }' "$table"
}
library_problem() { # library_problem SM PROG ARG: what is wrong with the library's verdict on the module of the last judge, or nothing
	_t=$(sed -n 's/^\.target sm_\([0-9]*\)[af]\{0,1\}.*/\1/p' "$W/x.ptx" | head -1)
	_got=$(CUDA_NATIVE_PTX_COMPILER="$NVPTX_COMPILE" "$DEVICE_TARGET_PROGS/library_compile" "$_t" < "$W/x.ptx" 2>&1 | head -1)
	_want=$(library_expected "$1" "$2" "$3")
	case "$_want:$_got" in
	accepted:accepted) ;;
	accepted:*) echo "sm_$1 $2 $3: the library does not accept it ($_got), and the table says it does" ;;
	*:accepted) echo "sm_$1 $2 $3: the library accepts it, and the table expects a refusal ('$_want')" ;;
	*:*"$_want"*) ;;
	*) echo "sm_$1 $2 $3: the library refuses it for another reason than '$_want': $_got" ;;
	esac
}
judge() { # judge SM PROG ARG: one exercise at one capability: accepted, skipped, refused: MESSAGE, or fault: WHY
	rm -f "$W/x.ptx"
	env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_PTX_COMPILER="$NVPTX_COMPILE" DEVICE_PTX_SM="$1" DEVICE_PTX_DUMP="$W/x.ptx" \
	    "$DEVICE_TARGET_PROGS/$2" $3 > "$W/prog.out" 2>&1
	status=$?
	[ "$status" = 77 ] && { grep -q "no lower target is stated" "$W/prog.out" && echo "fault: skipped because the program states no minimum: $(grep SKIPPED "$W/prog.out")" || echo skipped; return; }
	[ "$status" = 0 ] && [ -s "$W/x.ptx" ] || { echo "fault: status $status, no module text: $(head -1 "$W/prog.out")"; return; }
	target=$(sed -n 's/^\.target sm_\([0-9]*[af]\{0,1\}\).*/\1/p' "$W/x.ptx" | head -1)
	if "$NVPTX_COMPILE" --sm "${target%[af]}" < "$W/x.ptx" > /dev/null 2> "$W/c.err"; then echo accepted
	elif [ -s "$W/c.err" ]; then echo "refused: $(head -1 "$W/c.err")"
	else echo "fault: refused with no message"; fi
}
if [ -n "${NVPTX_COMPILE:-}" ] && [ -n "${DEVICE_TARGET_PROGS:-}" ] && [ -n "$caps" ] && [ -f "$table" ]; then
	names=$(env CUDA_NATIVE_BACKEND=fake "$DEVICE_TARGET_PROGS/device_math" nothing 2>&1 >/dev/null | sed -n '/^[a-z]/p' | sed 's/ .*//' | grep -v '^device_math:' | grep -v '^scalar_selftest$' | sort -u)
	for sm in $caps; do
		accepted=0; refused=0; skipped_here=0; bad_here=0
		for exercise in $(echo "$names" | sed 's/^/device_math:/') device_ptx: device_directives: occupancy_blocks:; do
			prog=${exercise%%:*}; arg=${exercise#*:}
			verdict=$(judge "$sm" "$prog" "$arg")
			want=$(expected "$sm" "$prog" "$arg")
			case "$verdict" in
			accepted | refused*)
				[ -x "$DEVICE_TARGET_PROGS/library_compile" ] && problem=$(library_problem "$sm" "$prog" "$arg") || problem=
				[ -z "$problem" ] || { echo "  $problem"; bad_here=$((bad_here + 1)); } ;;
			esac
			case "$verdict" in
			skipped)
				skipped_here=$((skipped_here + 1))
				[ -z "$want" ] || { echo "  sm_$sm $prog $arg: skipped by name, and the table expects a refusal ('$want')"; bad_here=$((bad_here + 1)); } ;;
			accepted)
				accepted=$((accepted + 1))
				[ -z "$want" ] || { echo "  sm_$sm $prog $arg: compiles, and the table expects a refusal ('$want')"; bad_here=$((bad_here + 1)); } ;;
			refused*)
				refused=$((refused + 1))
				if [ -z "$want" ]; then
					echo "  sm_$sm $prog $arg: $verdict, and the table does not expect a refusal"; bad_here=$((bad_here + 1))
				else
					case "$verdict" in *"$want"*) ;; *) echo "  sm_$sm $prog $arg: refused for another reason than '$want': $verdict"; bad_here=$((bad_here + 1)) ;; esac
				fi ;;
			*) echo "  sm_$sm $prog $arg: $verdict"; bad_here=$((bad_here + 1)) ;;
			esac
		done
		if [ "$bad_here" = 0 ] && [ $((accepted + refused)) -gt 0 ]; then
			ok "capability $sm: $accepted accepted, $refused refused as the table of refusals says, $skipped_here skipped by name as of another generation"
		else
			no "capability $sm: $bad_here exercises against the table of refusals ($accepted accepted, $refused refused, $skipped_here skipped)"
		fi
	done
	# controls of the library judgement: the library refuses a text of no instruction anybody knows, and a table that expects a refusal
	# where the library accepts is reported
	if [ -x "$DEVICE_TARGET_PROGS/library_compile" ]; then
		got=$(printf '.version 8.0\n.target sm_86\n.address_size 64\n.visible .entry k()\n{ nonsense.f32 x; ret; }\n' | CUDA_NATIVE_PTX_COMPILER="$NVPTX_COMPILE" "$DEVICE_TARGET_PROGS/library_compile" 86 2>&1 | head -1)
		case $got in refused:*) ok "the library judgement can refuse: $got" ;; *) no "the library accepts a text of no known instruction ($got)" ;; esac
		real_table=$table
		table=$W/library-control.tsv
		printf 'device_math\tadd\tall\tcompiler\tadd.rn.f16x2\tx\tnot-a-word-of-the-library\n' > "$table"
		judge 86 device_math add > /dev/null
		report=$(library_problem 86 device_math add)
		case $report in *"the library accepts it, and the table expects a refusal"*) ok "a table that expects a refusal where the library accepts is reported" ;; *) no "the library judgement does not notice a wrong table ($report)" ;; esac
		table=$real_table
	else
		echo "skip the library judgement: no library_compile in DEVICE_TARGET_PROGS (device_target_programs.sh builds it)"
		skipped=1
	fi
else
	echo "skip the compiler cases: NVPTX_COMPILE (the compiler), DEVICE_TARGET_PROGS (a directory with the built programs) are not both set, or no capability was found in the chip tables"
	skipped=1
fi
if [ "$fail" -ne 0 ]; then echo "device_target_test: $fail FAILED"; exit 1; fi
[ "$skipped" -eq 0 ] && { echo "device_target_test: PASS"; exit 0; }
echo "device_target_test: PASS, the compiler cases were skipped"
exit 3

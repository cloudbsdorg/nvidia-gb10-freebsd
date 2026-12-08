#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_native_toolchain_test.sh, part 4 of 18: llvm decision
# Sourced by cuda_native_toolchain_test.sh; not a program of its own.
#


# ---- the rest needs LLVM 23 ------------------------------------------------
# The minimum version is the one mksdk.sh enforces.
llvm_min=$(sed -n 's/^LLVM_MIN=\([0-9][0-9]*\)$/\1/p' "$CN/mksdk.sh")
if [ -z "$llvm_min" ]; then
	bad "mksdk.sh states LLVM_MIN"
	finish
fi
man_llvm_min=$(sed -n 's/^The compiler is clang from LLVM \([0-9][0-9]*\)$/\1/p' "$MAN")
[ -n "$man_llvm_min" ] && [ "$man_llvm_min" = "$llvm_min" ]
expect_rc "the man page LLVM minimum equals mksdk.sh LLVM_MIN ($llvm_min)" $? 0
man_status=$(mandoc -T ascii "$MAN" | col -b | sed -n '/^EXIT STATUS$/,/^EXAMPLES$/p' | tr '\n' ' ' | sed 's/  */ /g')
printf '%s\n' "$man_status" |
    grep -Fq 'With --check-llvm, mksdk.sh exits 0 when the LLVM install is usable and 2 otherwise, including a usage error.' &&
    ! printf '%s\n' "$man_status" | grep -Fq 'Both outcomes print'
expect_rc "the man page documents the --check-llvm outcome once" $? 0

# llvm_decision MKSDK OUTFILE: classify the --check-llvm answer as run, skip
# or broken; stdout goes to OUTFILE and stderr to OUTFILE.err.
# Time: O(check-llvm output).  Space: O(1) beyond its output files.
llvm_decision() {
	_llvm_mksdk=$1
	_llvm_out=$2
	sh "$_llvm_mksdk" --check-llvm >"$_llvm_out" 2>"$_llvm_out.err"
	_llvm_rc=$?
	_llvm_lines=$(wc -l <"$_llvm_out" 2>/dev/null)
	_llvm_shape=0
	[ "$_llvm_lines" -eq 1 ] &&
	    grep -Eq '^llvm: .* clang ([0-9]+|unknown)$' "$_llvm_out" && _llvm_shape=1
	if [ "$_llvm_rc" -eq 0 ] && [ "$_llvm_shape" -eq 1 ]; then
		printf 'run\n'
	elif [ "$_llvm_rc" -eq 2 ] && [ "$_llvm_shape" -eq 1 ] &&
	    grep -q '^mksdk: ' "$_llvm_out.err"; then
		printf 'skip\n'
	else
		printf 'broken\n'
	fi
}

# A syntax error also exits 2; it must never turn into a no-LLVM skip.
cp -R "$CN" "$W/cn-broken"
fi_line=$(grep -n -m 1 '^[[:space:]]*fi[[:space:]]*$' "$W/cn-broken/mksdk.sh")
fi_line=${fi_line%%:*}
[ -n "$fi_line" ] && sed -i '' "${fi_line}d" "$W/cn-broken/mksdk.sh"
sh -n "$W/cn-broken/mksdk.sh" >"$W/broken-syntax.out" 2>&1
broken_syntax_rc=$?
broken_decision=$(llvm_decision "$W/cn-broken/mksdk.sh" "$W/broken-llvm.out")
[ -n "$fi_line" ] && [ "$broken_syntax_rc" -ne 0 ] && [ "$broken_decision" = broken ]
expect_rc "a syntactically broken mksdk.sh --check-llvm is a failure, not a skip" $? 0

decision=$(llvm_decision "$CN/mksdk.sh" "$W/llvm-check.out")
found_major=$(sed -n 's/^llvm: .* clang \([0-9][0-9]*\)$/\1/p' "$W/llvm-check.out")
case $decision in
skip)
	echo "skip: no clang $llvm_min or later at $CXX (found ${found_major:-unknown}; pkg install llvm$llvm_min, or set LLVM); the checks below did not run"
	printf '%d passed, %d failed, %d skipped\n' "$PASS" "$FAIL" "$SKIP"
	[ "$FAIL" -eq 0 ] && exit 77
	finish
	;;
broken)
	bad "mksdk.sh --check-llvm gives a usable answer"
	finish
	;;
run)
	;;
esac
if [ ! -x "$CXX" ]; then
	echo "skip: no executable clang++ at $CXX; the checks below did not run"
	printf '%d passed, %d failed, %d skipped\n' "$PASS" "$FAIL" "$SKIP"
	[ "$FAIL" -eq 0 ] && exit 77
	finish
fi

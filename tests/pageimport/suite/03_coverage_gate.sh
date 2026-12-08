#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# pageimport_test.sh, part 3 of 3: coverage gate
# Sourced by pageimport_test.sh; not a program of its own.
#

# --- coverage gate: every line of the pure core must run (testing standard, rule 4) ---
# Branch coverage is reported and not gated, on purpose (docs/PRIME-IMPORT.md
# 7.7): the argument guards test several pointers on one line, and the
# mutants above (one per decision of the core) cover what a branch gate
# would.  Lines are gated at 100 percent, and the gate has a self-test: a
# header with a line that never runs must fail it.
# cov_missed <header dir> <program source>: print the number of lines of
# nv_pageimport.h that never ran, or "error".
cov_missed() {
	_cd=$1
	rm -f "$_cd/p.profraw" "$_cd/p.profdata" "$_cd/report"
	if cc -std=c99 -O0 -fprofile-instr-generate -fcoverage-mapping -I"$_cd" -o "$_cd/prog" "$TESTROOT/pi_test.c" 2> "$_cd/cc.err" \
	    && LLVM_PROFILE_FILE="$_cd/p.profraw" "$_cd/prog" > /dev/null 2>&1 \
	    && llvm-profdata merge -o "$_cd/p.profdata" "$_cd/p.profraw" 2>> "$_cd/cc.err" \
	    && llvm-cov report "$_cd/prog" -instr-profile="$_cd/p.profdata" "$_cd/nv_pageimport.h" > "$_cd/report" 2>> "$_cd/cc.err"; then
		awk '$1 ~ /nv_pageimport\.h$/ { print $9 }' "$_cd/report"
	else
		echo error
	fi
}
if command -v llvm-cov > /dev/null 2>&1 && command -v llvm-profdata > /dev/null 2>&1; then
	_c="$TESTROOT/cov"
	mkdir -p "$_c"
	cp "$HEADER" "$_c/nv_pageimport.h"
	_missed=$(cov_missed "$_c")
	if [ "$_missed" = 0 ]; then
		ok "coverage gate: every line of nv_pageimport.h runs ($(awk '$1 ~ /nv_pageimport\.h$/ { print $10 " lines, " $13 " branches" }' "$_c/report"))"
	else
		case $_missed in
		error) fail "coverage gate: the instrumented build or run failed: $(head -2 "$_c/cc.err" | tr '\n' ' ')" ;;
		*) fail "coverage gate: ${_missed:-?} lines of nv_pageimport.h never run" ;;
		esac
		llvm-cov show "$_c/prog" -instr-profile="$_c/p.profdata" "$_c/nv_pageimport.h" 2>/dev/null | grep -E '^ +[0-9]+\| +0\|' | head -10
	fi
	# self-test: a header with a function nothing calls must be caught
	_d="$TESTROOT/cov-plant"
	mkdir -p "$_d"
	sed -e 's|^#endif /\* _NV_PAGEIMPORT_H_ \*/|static inline int nvpi_planted_dead(int x)\n{\n\tif (x)\n\t\treturn (1);\n\treturn (0);\n}\n\n#endif /* _NV_PAGEIMPORT_H_ */|' "$HEADER" > "$_d/nv_pageimport.h"
	if cmp -s "$HEADER" "$_d/nv_pageimport.h"; then
		fail "coverage gate self-test: the planted header equals the original (stale test)"
	else
		_pm=$(cov_missed "$_d")
		case $_pm in
		error) fail "coverage gate self-test: the planted header did not build or run: $(head -2 "$_d/cc.err" | tr '\n' ' ')" ;;
		''|0) fail "coverage gate self-test: a header with a line that never runs passed the gate ($_pm)" ;;
		*) ok "coverage gate self-test: a planted line that never runs is caught ($_pm lines)" ;;
		esac
	fi
else
	fail "coverage gate: llvm-cov and llvm-profdata are required"
fi

echo "pageimport_test: passed $PASSED, failed $FAILED"
[ "$FAILED" -eq 0 ] && echo "PASS"
[ "$FAILED" -eq 0 ]

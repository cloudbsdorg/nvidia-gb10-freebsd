#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_native_fp16_test.sh - cuda_fp16.h and cuda_bf16.h (Track #2433).
#
# Steps:
# - mklibs.sh builds the libraries, then mksdk.sh builds the SDK tree from
#   lib/cuda-native;
# - for each test input (tests/cuda-native/fp16_test.cu and bf16_test.cu):
#   - the host path: the input is compiled for the host, linked against the
#     stub libcudart and run; every check of main() prints "ok" or "FAIL" and
#     the run's exit status is the number of failures;
#   - the device path: the input is compiled to PTX for one architecture and
#     every kernel is grepped for the instruction its "// isa:" line names,
#     and for the absence of what its "// isa-no:" line names;
# - both headers in one translation unit: both_test.cu compiles and runs, and
#   both_test_negative.cu is a compile that must fail;
# - a C compile of each public header: exactly one error, the guard;
# - the size budget of the headers (at most 400 lines each);
# - the provenance: the repository header on every file of this part.
#
# Every check prints "ok", "FAIL" or "skip".  The summary counts all three.
# Exit status: the number of failures (at most 76, so it never reads as 77),
# 77 when LLVM 23 is missing and every check that ran passed, 99 when the
# setup failed.
# Run: sh tests/cuda_native_fp16_test.sh
# Env: LLVM (default /usr/local/llvm23), CUDA_NATIVE_CLANG (the compiler,
# default $LLVM/bin/clang++), TMPDIR (scratch, default <repo>/tmp),
# CUDA_NATIVE_FP16_ARCH (default sm_120).

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
LLVM=${LLVM:-/usr/local/llvm23}
CXX=${CUDA_NATIVE_CLANG:-$LLVM/bin/clang++}
CC=${CUDA_NATIVE_CC:-$(dirname -- "$CXX")/clang}
ARCH=${CUDA_NATIVE_FP16_ARCH:-sm_120}
export LLVM

if [ ! -x "$CXX" ]; then
	echo "skip $CXX is missing; the fp16 checks need clang 23 or later"
	echo "     with the NVPTX target; set CUDA_NATIVE_CLANG=/path/to/clang++"
	echo "     (or LLVM to its prefix)"
	echo "0 passed, 0 failed, 1 skipped"
	exit 77
fi

SCRATCH=${TMPDIR:-$REPO/tmp}
mkdir -p "$SCRATCH" || {
	echo "setup: cannot create the scratch directory $SCRATCH;" >&2
	echo "setup: set TMPDIR to a writable path" >&2
	exit 99
}
W=$(mktemp -d "$SCRATCH/cuda-native-fp16.XXXXXXXX") || {
	echo "setup: cannot make a scratch directory under $SCRATCH;" >&2
	echo "setup: set TMPDIR to a writable path" >&2
	exit 99
}
trap 'rm -rf "$W"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

PASS=0
FAIL=0
SKIP=0
ok() { PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }
skip_check() { SKIP=$((SKIP + 1)); printf 'skip %s\n' "$1"; }
# expect_rc NAME RC WANT: rc captured by the caller on its own line before.
expect_rc() {
	if [ "$2" -eq "$3" ]; then ok "$1"; else bad "$1 (rc=$2, want $3)"; fi
}
finish() {
	printf '%d passed, %d failed, %d skipped\n' "$PASS" "$FAIL" "$SKIP"
	[ "$FAIL" -le 76 ] || FAIL=76
	exit "$FAIL"
}

CN=$REPO/lib/cuda-native
K=$REPO/tests/cuda-native
INC=$CN/sdk/include

# ---- the SDK tree ---------------------------------------------------------
# The libraries the tree carries are built first (mklibs.sh), as in
# cuda_native_nvcc_test.sh; mksdk.sh copies them from CUDA_NATIVE_LIBDIR, which
# is always the directory built here, never one inherited from the caller.
sh "$CN/mklibs.sh" "$W/libs" >"$W/mklibs.out" 2>"$W/mklibs.err"
rc=$?
[ $rc -eq 0 ] || { bad "mklibs.sh builds the libraries the SDK tree carries (rc=$rc)"; sed -n 1,10p "$W/mklibs.err"; finish; }
CUDA_NATIVE_LIBDIR=$W/libs
export CUDA_NATIVE_LIBDIR
# The SDK is built by the clang the suite compiles with, so the libdevice
# at the SDK root is the one of its major (cuda-native-toolchain(7)).
CUDA_NATIVE_CLANG=$CXX sh "$CN/mksdk.sh" "$W/sdk" >"$W/mksdk.out" 2>"$W/mksdk.err"
rc=$?
expect_rc "mksdk.sh builds the SDK tree" $rc 0
[ $rc -eq 0 ] || { sed -n 1,10p "$W/mksdk.err"; finish; }
SDK=$W/sdk

# ---- the linker: the host link uses -fuse-ld=lld --------------------------
HAVE_LLD=0
if command -v ld.lld >/dev/null 2>&1 || [ -x "$LLVM/bin/ld.lld" ]; then
	HAVE_LLD=1
else
	skip_check "ld.lld is missing; install lld (pkg install lld) or put it on PATH; the host link uses -fuse-ld=lld"
fi

# ---- the size budget: a header is at most 400 lines ------------------------
for h in "$INC"/cuda_fp16.h "$INC"/cuda_bf16.h "$INC"/cuda_native/base16.h \
    "$INC"/cuda_native/arith16.h "$INC"/cuda_native/arith_helpers16.h \
    "$INC"/cuda_native/compare16.h "$INC"/cuda_native/compare_helpers16.h "$INC"/cuda_native/sat16.h \
    "$INC"/cuda_native/operators16.h \
    "$INC"/cuda_native/fp16/*.h "$INC"/cuda_native/bf16/*.h "$K"/check.h; do
	[ -f "$h" ] || continue
	n=$(wc -l <"$h")
	if [ "$n" -le 400 ]; then
		ok "$(basename "$h") has $n lines (at most 400)"
	else
		bad "$(basename "$h") has $n lines (at most 400)"
	fi
done

# ---- the provenance: every file of this part carries the repository header --
for f in "$INC"/cuda_fp16.h "$INC"/cuda_bf16.h "$INC"/cuda_native/base16.h \
    "$INC"/cuda_native/arith16.h "$INC"/cuda_native/arith_helpers16.h \
    "$INC"/cuda_native/compare16.h "$INC"/cuda_native/compare_helpers16.h "$INC"/cuda_native/sat16.h \
    "$INC"/cuda_native/operators16.h \
    "$INC"/cuda_native/fp16/*.h "$INC"/cuda_native/bf16/*.h \
    "$K"/check.h "$K"/fp16_test.cu "$K"/bf16_test.cu "$K"/both_test.cu \
    "$K"/both_test_negative.cu "$K"/optout_negative.cu "$K"/optout_positive.cu \
    "$K"/operators_optout.cu \
    "$HERE"/cuda_native_fp16_test.sh
do
	[ -f "$f" ] || continue
	if grep -q 'Copyright (c) 2026 REVYTECH, Inc\.' "$f" &&
	    grep -q 'SPDX-License-Identifier: BSD-2-Clause' "$f" &&
	    ! grep -Eiq 'nvidia[[:space:]]+corp' "$f"; then
		ok "$(basename "$f") carries the REVYTECH header"
	else
		bad "$(basename "$f") lacks the REVYTECH header, or names an NVIDIA copyright"
	fi
done

# ---- a C compile of each public header: exactly one error, the guard -------
for h in cuda_fp16 cuda_bf16; do
	if [ ! -x "$CC" ]; then
		skip_check "the C compile of $h.h ($CC is missing)"
		continue
	fi
	printf '#include <%s.h>\n' "$h" >"$W/c_$h.c"
	"$CC" -x c -fsyntax-only -I"$INC" "$W/c_$h.c" >"$W/c_$h.log" 2>&1
	rc=$?
	nerr=$(grep -c 'error:' "$W/c_$h.log")
	if [ $rc -ne 0 ] && [ "$nerr" -eq 1 ]; then
		ok "$h.h in a C file gives exactly one error (the guard)"
	else
		bad "$h.h in a C file: rc=$rc, $nerr errors (want 1)"
		sed -n 1,10p "$W/c_$h.log"
	fi
done

# ---- the host path and the device path, of every test input ----------------
for t in fp16_test bf16_test; do
	if [ "$HAVE_LLD" -eq 1 ]; then
		"$CXX" -O2 -Werror -Wno-unknown-cuda-version -std=c++17 -x cuda --cuda-path="$SDK" \
		    --cuda-gpu-arch="$ARCH" --cuda-host-only "$K/$t.cu" \
		    -L"$SDK/lib64" -Wl,-rpath,"$SDK/lib64" -lcudart \
		    -fuse-ld=lld -o "$W/$t.host" >"$W/$t.host.log" 2>&1
		rc=$?
		expect_rc "$t.cu compiles for the host" $rc 0
		[ $rc -eq 0 ] || sed -n 1,20p "$W/$t.host.log"
		if [ $rc -eq 0 ]; then
			"$W/$t.host" >"$W/$t.host.out" 2>&1
			rc=$?
			hpass=$(grep -c '^ok ' "$W/$t.host.out")
			hfail=$(grep -c '^FAIL ' "$W/$t.host.out")
			if [ $rc -eq 0 ] && [ "$hfail" -eq 0 ] &&
			    [ "$hpass" -gt 0 ]; then
				ok "the $t host run passes every check ($hpass checks)"
			else
				bad "the $t host run: $hpass passed, $hfail failed (exit $rc)"
				grep '^FAIL ' "$W/$t.host.out" | sed -n 1,20p
			fi
		fi
	else
		skip_check "the $t host compile and run (no lld)"
	fi

	"$CXX" -O2 -std=c++17 -x cuda --cuda-path="$SDK" \
	    --cuda-gpu-arch="$ARCH" --cuda-device-only -S \
	    -o "$W/$t.ptx" "$K/$t.cu" >"$W/$t.dev.log" 2>&1
	rc=$?
	expect_rc "$t.cu compiles to PTX for $ARCH" $rc 0
	[ $rc -eq 0 ] || sed -n 1,20p "$W/$t.dev.log"
	[ $rc -eq 0 ] || continue

	# kernel_ptx NAME: the PTX of one kernel, from its .entry to the next.
	kernel_ptx() {
		awk -v name="$1" '
		    /^\.visible \.entry / { in_k = (index($0, ".entry " name "(") > 0) }
		    in_k { print }
		' "$W/$t.ptx"
	}
	isa_count=0
	isa_bad=0
	grep '^// isa: ' "$K/$t.cu" | sed 's|^// isa: ||' >"$W/$t.isa"
	while IFS='|' read -r kname instr; do
		[ -n "$kname" ] || continue
		isa_count=$((isa_count + 1))
		kernel_ptx "$kname" >"$W/k.ptx"
		if [ ! -s "$W/k.ptx" ]; then
			bad "$kname: no .entry in the PTX"
			isa_bad=$((isa_bad + 1))
		elif grep -qE -- "$instr" "$W/k.ptx"; then
			:
		else
			bad "$kname: expected an instruction matching /$instr/ (the // isa: line in $t.cu)"
			sed -n 1,12p "$W/k.ptx"
			isa_bad=$((isa_bad + 1))
		fi
	done <"$W/$t.isa"
	if [ "$isa_count" -eq 0 ]; then
		bad "no '// isa:' lines in $t.cu, so no kernel was checked"
	elif [ "$isa_bad" -eq 0 ]; then
		ok "every one of the $isa_count kernels of $t lowers to its instruction"
	fi

	no_count=0
	no_bad=0
	grep '^// isa-no: ' "$K/$t.cu" | sed 's|^// isa-no: ||' >"$W/$t.isano"
	while IFS='|' read -r kname instr; do
		[ -n "$kname" ] || continue
		no_count=$((no_count + 1))
		kernel_ptx "$kname" >"$W/k.ptx"
		if [ ! -s "$W/k.ptx" ]; then
			bad "$kname: no .entry in the PTX"
			no_bad=$((no_bad + 1))
		elif grep -qE -- "$instr" "$W/k.ptx"; then
			bad "$kname: contains /$instr/, which the // isa-no: line in $t.cu forbids"
			no_bad=$((no_bad + 1))
		fi
	done <"$W/$t.isano"
	if [ "$no_count" -gt 0 ] && [ "$no_bad" -eq 0 ]; then
		ok "every one of the $no_count forbidden instructions stays out"
	fi
done

# ---- the bfloat16 sm_70 fallback: no bf16 instruction below sm_80 --------
"$CXX" -O2 -std=c++17 -x cuda --cuda-path="$SDK" \
    --cuda-gpu-arch=sm_70 --cuda-device-only -S -o "$W/bf16.sm70.ptx" \
    "$K/bf16_test.cu" >"$W/bf16.sm70.log" 2>&1
rc=$?
expect_rc "bf16_test.cu compiles to PTX for sm_70" $rc 0
[ $rc -eq 0 ] || sed -n 1,20p "$W/bf16.sm70.log"
if [ $rc -eq 0 ]; then
	if grep -qE '\.bf16' "$W/bf16.sm70.ptx"; then
		bad "the sm_70 PTX of bf16_test.cu carries a bfloat16 instruction"
		grep -nE '\.bf16' "$W/bf16.sm70.ptx" | sed -n 1,5p
	else
		ok "the sm_70 PTX of bf16_test.cu carries no bfloat16 instruction"
	fi
	if grep -qE 'add\.f32' "$W/bf16.sm70.ptx" &&
	    grep -qE 'mul\.f32' "$W/bf16.sm70.ptx"; then
		ok "the sm_70 fallback of bf16_test.cu is the binary32 one"
	else
		bad "the sm_70 fallback of bf16_test.cu does not use add.f32/mul.f32"
	fi
fi

# ---- no half division in the headers: PTX has none ------------------------
if grep -rnE 'div\.rn\.f16' "$INC" >"$W/div.log" 2>&1; then
	bad "a header carries div.rn.f16, which PTX does not have"
	sed -n 1,5p "$W/div.log"
else
	ok "no header carries div.rn.f16 (PTX has no half division)"
fi

# ---- the fp16 max/min sm_80 fallback: no max/min.f16 below sm_80 ----------
"$CXX" -O2 -std=c++17 -x cuda --cuda-path="$SDK" \
    --cuda-gpu-arch=sm_70 --cuda-device-only -S -o "$W/fp16.sm70.ptx" \
    "$K/fp16_test.cu" >"$W/fp16.sm70.log" 2>&1
rc=$?
expect_rc "fp16_test.cu compiles to PTX for sm_70" $rc 0
[ $rc -eq 0 ] || sed -n 1,20p "$W/fp16.sm70.log"
if [ $rc -eq 0 ]; then
	if grep -qE '(max|min)\.f16' "$W/fp16.sm70.ptx"; then
		bad "the sm_70 PTX of fp16_test.cu carries max.f16 or min.f16"
		grep -nE '(max|min)\.f16' "$W/fp16.sm70.ptx" | sed -n 1,5p
	else
		ok "the sm_70 PTX of fp16_test.cu carries no max/min.f16"
	fi
fi

# ---- the bf16 sm_80 boundary: fma and cvt from sm_80, no add/sub/mul ------
"$CXX" -O2 -std=c++17 -x cuda --cuda-path="$SDK" \
    --cuda-gpu-arch=sm_80 --cuda-device-only -S -o "$W/bf16.sm80.ptx" \
    "$K/bf16_test.cu" >"$W/bf16.sm80.log" 2>&1
rc=$?
expect_rc "bf16_test.cu compiles to PTX for sm_80" $rc 0
[ $rc -eq 0 ] || sed -n 1,20p "$W/bf16.sm80.log"
if [ $rc -eq 0 ]; then
	for instr in 'fma\.rn\.bf16' 'cvt\.rn\.bf16\.f32'; do
		if grep -qE -- "$instr" "$W/bf16.sm80.ptx"; then
			ok "the sm_80 PTX keeps /$instr/"
		else
			bad "the sm_80 PTX lost /$instr/"
		fi
	done
	for instr in 'add\.rn\.bf16' 'sub\.rn\.bf16' 'mul\.rn\.bf16' \
	    'set\..*\.bf16' 'fma\.rn\.sat\.bf16' \
	    'cvt\.rn\.bf16\.(s64|u64|f64)'; do
		if grep -qE -- "$instr" "$W/bf16.sm80.ptx"; then
			bad "the sm_80 PTX carries /$instr/, which needs sm_90"
			grep -nE -- "$instr" "$W/bf16.sm80.ptx" | sed -n 1,5p
		else
			ok "the sm_80 PTX keeps out /$instr/"
		fi
	done
fi

# ---- the check harness reports a failure unambiguously --------------------
cat >"$W/check_probe.cpp" <<'EOF'
#include "check.h"
int main(void)
{
	truth("probe", 0);
	bits("bits", 1u, 2u);
	return cn_fail;
}
EOF
"$CXX" -O2 -std=c++17 -I"$K" -o "$W/check_probe" "$W/check_probe.cpp" \
    >"$W/check_probe.log" 2>&1
rc=$?
expect_rc "the check harness compiles on its own" $rc 0
if [ $rc -eq 0 ]; then
	"$W/check_probe" >"$W/check_probe.out" 2>&1
	rc=$?
	expect_rc "the check harness exits with its failure count" $rc 2
	if grep -q 'FAIL probe: the asserted condition is false' \
	    "$W/check_probe.out" &&
	    grep -q 'FAIL bits: got 0x1, want 0x2' "$W/check_probe.out"; then
		ok "the check harness names what failed and what was wanted"
	else
		bad "the check harness diagnostic does not say what failed"
		sed -n 1,10p "$W/check_probe.out"
	fi
else
	sed -n 1,10p "$W/check_probe.log"
fi

# ---- both headers in one translation unit ---------------------------------
if [ "$HAVE_LLD" -eq 1 ]; then
	"$CXX" -O2 -Werror -Wno-unknown-cuda-version -std=c++17 -x cuda --cuda-path="$SDK" \
	    --cuda-gpu-arch="$ARCH" --cuda-host-only "$K/both_test.cu" \
	    -L"$SDK/lib64" -Wl,-rpath,"$SDK/lib64" -lcudart -fuse-ld=lld \
	    -o "$W/both.host" >"$W/both.host.log" 2>&1
	rc=$?
	expect_rc "both_test.cu compiles for the host" $rc 0
	[ $rc -eq 0 ] || sed -n 1,20p "$W/both.host.log"
	if [ $rc -eq 0 ]; then
		"$W/both.host" >"$W/both.host.out" 2>&1
		rc=$?
		hpass=$(grep -c '^ok ' "$W/both.host.out")
		hfail=$(grep -c '^FAIL ' "$W/both.host.out")
		if [ $rc -eq 0 ] && [ "$hfail" -eq 0 ] && [ "$hpass" -gt 0 ]; then
			ok "the both-header run passes every check ($hpass checks)"
		else
			bad "the both-header run: $hpass passed, $hfail failed (exit $rc)"
			grep '^FAIL ' "$W/both.host.out" | sed -n 1,20p
		fi
	fi
else
	skip_check "the both-header host compile and run (no lld)"
fi

"$CXX" -O2 -Werror -Wno-unknown-cuda-version -std=c++17 -x cuda --cuda-path="$SDK" \
    --cuda-gpu-arch="$ARCH" --cuda-host-only -fsyntax-only \
    "$K/both_test_negative.cu" >"$W/neg.log" 2>&1
rc=$?
if [ $rc -ne 0 ] && grep -q 'no matching constructor' "$W/neg.log" &&
    grep -q '__nv_bfloat16_raw' "$W/neg.log"; then
	ok "both_test_negative.cu is refused (a bfloat16 raw view is not a half raw view)"
else
	bad "both_test_negative.cu: rc=$rc; want a refusal naming __nv_bfloat16_raw"
	sed -n 1,10p "$W/neg.log"
fi

# The positive twin of that compile: the same construction from the family's
# own raw view must be accepted, so the refusal above is the type and not a
# broken header.
sed 's/__nv_bfloat16_raw/__half_raw/' "$K/both_test_negative.cu" \
    >"$W/neg_ok.cu"
"$CXX" -O2 -Werror -Wno-unknown-cuda-version -std=c++17 -x cuda --cuda-path="$SDK" \
    --cuda-gpu-arch="$ARCH" --cuda-host-only -fsyntax-only "$W/neg_ok.cu" \
    >"$W/neg_ok.log" 2>&1
rc=$?
expect_rc "the same construction from __half_raw compiles" $rc 0
[ $rc -eq 0 ] || sed -n 1,10p "$W/neg_ok.log"

# ---- the conversion opt-out macros ----------------------------------------
OPTOUT="-D__CUDA_NO_HALF_CONVERSIONS__ -D__CUDA_NO_BFLOAT16_CONVERSIONS__"
"$CXX" -O2 -Werror -Wno-unknown-cuda-version -std=c++17 -x cuda --cuda-path="$SDK" \
    --cuda-gpu-arch="$ARCH" --cuda-host-only $OPTOUT -fsyntax-only \
    "$K/optout_negative.cu" >"$W/optout.log" 2>&1
rc=$?
if [ $rc -ne 0 ] && grep -q 'no matching constructor' "$W/optout.log"; then
	ok "optout_negative.cu is refused (the float constructors are gone)"
else
	bad "optout_negative.cu: rc=$rc; want a refusal of __half(1.0f)"
	sed -n 1,10p "$W/optout.log"
fi

"$CXX" -O2 -Werror -Wno-unknown-cuda-version -std=c++17 -x cuda --cuda-path="$SDK" \
    --cuda-gpu-arch="$ARCH" --cuda-host-only $OPTOUT -fsyntax-only \
    "$K/optout_positive.cu" >"$W/optout_ok.log" 2>&1
rc=$?
expect_rc "optout_positive.cu still builds a value from its raw view" $rc 0
[ $rc -eq 0 ] || sed -n 1,10p "$W/optout_ok.log"

# ---- the C++ operators and their opt-out macros ---------------------------
# The selector list is written once; each case's macro and the other three
# are derived from it.
ALL="HALF:__CUDA_NO_HALF_OPERATORS__ HALF2:__CUDA_NO_HALF2_OPERATORS__ \
    BF16:__CUDA_NO_BFLOAT16_OPERATORS__ BF162:__CUDA_NO_BFLOAT162_OPERATORS__"

# One negative per operator macro: the matching selector and macro, the two
# conversion opt-outs (so no float fallback remains), exactly one refusal.
for pair in $ALL; do
	sel=${pair%%:*}
	macro=${pair#*:}
	"$CXX" -O2 -Werror -Wno-unknown-cuda-version -std=c++17 -x cuda --cuda-path="$SDK" \
	    --cuda-gpu-arch="$ARCH" --cuda-host-only $OPTOUT \
	    -D"OPS_$sel" -D"$macro" -fsyntax-only \
	    "$K/operators_optout.cu" >"$W/ops_neg_$sel.log" 2>&1
	rc=$?
	nerr=$(grep -c 'invalid operands' "$W/ops_neg_$sel.log")
	if [ $rc -ne 0 ] && [ "$nerr" -eq 1 ]; then
		ok "$macro takes its operators away ($sel refused once)"
	else
		bad "$macro: rc=$rc, $nerr 'invalid operands' (want 1; rc=0 means the macro did not remove its operators, and a reworded compiler diagnostic means the grep pattern here needs updating)"
		sed -n 1,10p "$W/ops_neg_$sel.log"
	fi
done

# The complement of each negative: the other three macros defined, the case's
# operators present, so the same expression must compile.
for pair in $ALL; do
	sel=${pair%%:*}
	OTHERS=""
	for other in $ALL; do
		osel=${other%%:*}
		omacro=${other#*:}
		[ "$osel" = "$sel" ] && continue
		OTHERS="$OTHERS -D$omacro"
	done
	"$CXX" -O2 -Werror -Wno-unknown-cuda-version -std=c++17 -x cuda --cuda-path="$SDK" \
	    --cuda-gpu-arch="$ARCH" --cuda-host-only $OPTOUT $OTHERS \
	    -D"OPS_$sel" -fsyntax-only "$K/operators_optout.cu" \
	    >"$W/ops_ok_$sel.log" 2>&1
	rc=$?
	expect_rc "the operators of $sel survive the other three macros" $rc 0
	[ $rc -eq 0 ] || sed -n 1,10p "$W/ops_ok_$sel.log"
done

# A bare compile stops with the selector guard; a selected compile without
# the conversion opt-outs stops with the conversion guard.
"$CXX" -O2 -Werror -Wno-unknown-cuda-version -std=c++17 -x cuda --cuda-path="$SDK" \
    --cuda-gpu-arch="$ARCH" --cuda-host-only $OPTOUT -fsyntax-only \
    "$K/operators_optout.cu" >"$W/ops_bare_sel.log" 2>&1
rc=$?
if [ $rc -ne 0 ] && grep -q 'define one of OPS_' "$W/ops_bare_sel.log"; then
	ok "operators_optout.cu without a selector says which to define"
else
	bad "operators_optout.cu without a selector: rc=$rc, want the #error"
	sed -n 1,10p "$W/ops_bare_sel.log"
fi

"$CXX" -O2 -Werror -Wno-unknown-cuda-version -std=c++17 -x cuda --cuda-path="$SDK" \
    --cuda-gpu-arch="$ARCH" --cuda-host-only -DOPS_HALF -fsyntax-only \
    "$K/operators_optout.cu" >"$W/ops_bare_conv.log" 2>&1
rc=$?
if [ $rc -ne 0 ] && grep -q '__CUDA_NO_HALF_CONVERSIONS__' \
    "$W/ops_bare_conv.log"; then
	ok "operators_optout.cu without the conversion opt-outs says so"
else
	bad "operators_optout.cu without the conversion opt-outs: rc=$rc, want the #error"
	sed -n 1,10p "$W/ops_bare_conv.log"
fi

# ---- cuda_bf16.h alone: no declaration is left without its definition -----
printf '#include <cuda_bf16.h>\nint main(void) { __half h(1.0f); return (int)h.__x; }\n' \
    >"$W/bf16_only.cu"
if [ "$HAVE_LLD" -eq 1 ]; then
	"$CXX" -O2 -Werror -Wno-unknown-cuda-version -std=c++17 -x cuda --cuda-path="$SDK" \
	    --cuda-gpu-arch="$ARCH" --cuda-host-only "$W/bf16_only.cu" \
	    -L"$SDK/lib64" -Wl,-rpath,"$SDK/lib64" -lcudart -fuse-ld=lld \
	    -o "$W/bf16_only" >"$W/bf16_only.log" 2>&1
	rc=$?
	expect_rc "cuda_bf16.h alone defines what it declares" $rc 0
	[ $rc -eq 0 ] || sed -n 1,10p "$W/bf16_only.log"
else
	skip_check "cuda_bf16.h alone (no lld)"
fi

finish

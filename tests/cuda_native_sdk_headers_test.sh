#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_native_sdk_headers_test.sh - the SDK headers ggml-cuda needs besides
# the half types (Track #2433): <cooperative_groups.h> and
# <cooperative_groups/reduce.h> and <cuda_pipeline.h> (<nvml.h> and the
# libnvidia-ml shim have their own suite, tests/libnvidia_ml_test.sh).
#
# Steps: mklibs.sh and mksdk.sh build the tree; the size budget and the
# provenance of every header of this part; for each test input
# (tests/cuda-native/cg_test.cu and pipeline_test.cu) a device compile to PTX
# with -Wall -Werror in C++14 and C++17, a host compile, and a grep of each
# kernel for the instruction its "// isa:" line names and against the one its
# "// isa-no:" line forbids, and, for a target below sm_80, against the one its
# "// old-isa-no:" line forbids; the negative inputs fail to compile with the
# message they name ("// expect-error:"); a C compile of each C++ header gives
# the guard error.
#
# Every check prints "ok", "FAIL" or "skip".  Exit status: the number of
# failures (at most 76), 77 when no clang with NVPTX is installed, 99 when
# the setup failed.
# Run: sh tests/cuda_native_sdk_headers_test.sh
# Env: LLVM (default /usr/local/llvm23), CUDA_NATIVE_CLANG (default
# $LLVM/bin/clang++), TMPDIR (scratch, default <repo>/tmp), CUDA_NATIVE_ARCH
# (default sm_120).

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
LLVM=${LLVM:-/usr/local/llvm23}
CXX=${CUDA_NATIVE_CLANG:-$LLVM/bin/clang++}
CC=${CUDA_NATIVE_CC:-$(dirname -- "$CXX")/clang}
ARCH=${CUDA_NATIVE_ARCH:-sm_120}
export LLVM

if [ ! -x "$CXX" ]; then
	echo "skip $CXX is missing; these checks need clang 21 or later with the NVPTX target"
	echo "     set CUDA_NATIVE_CLANG=/path/to/clang++ (or LLVM to its prefix)"
	echo "0 passed, 0 failed, 1 skipped"
	exit 77
fi

SCRATCH=${TMPDIR:-$REPO/tmp}
mkdir -p "$SCRATCH" || {
	echo "setup: cannot create the scratch directory $SCRATCH; set TMPDIR to a writable path" >&2
	exit 99
}
W=$(mktemp -d "$SCRATCH/cuda-native-headers.XXXXXXXX") || {
	echo "setup: cannot make a scratch directory under $SCRATCH; set TMPDIR to a writable path" >&2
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
# The headers of this part, relative to the include directory.
HEADERS="cooperative_groups.h cooperative_groups/reduce.h cuda_native/cg/base.h cuda_native/cg/tile.h
    cuda_pipeline.h cuda_pipeline_primitives.h nvml.h"
TESTS="cg_test pipeline_test"
# The architecture below sm_80, for the inputs that name what it must not have.
OLD_ARCH=sm_75

# ---- the SDK tree ---------------------------------------------------------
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

# ---- the size budget and the provenance ------------------------------------
for h in $HEADERS; do
	f=$INC/$h
	if [ ! -f "$f" ]; then
		bad "$h exists in the SDK sources"
		continue
	fi
	n=$(wc -l <"$f")
	if [ "$n" -le 400 ]; then ok "$h has $n lines (at most 400)"; else bad "$h has $n lines (at most 400)"; fi
	if grep -q 'Copyright (c) 2026 REVYTECH, Inc\.' "$f" &&
	    grep -q 'SPDX-License-Identifier: BSD-2-Clause' "$f" &&
	    ! grep -Eiq 'nvidia[[:space:]]+corp' "$f"; then
		ok "$h carries the REVYTECH header"
	else
		bad "$h lacks the REVYTECH header, or names an NVIDIA copyright"
	fi
	[ -f "$SDK/include/$h" ]
	expect_rc "the SDK tree installs $h" $? 0
done

# ---- libnvidia-ml is in the tree, next to the runtime ----------------------
[ -f "$SDK/lib64/libnvidia-ml.so.1" ] && [ -L "$SDK/lib64/libnvidia-ml.so" ] &&
    [ -L "$SDK/lib64/stubs/libnvidia-ml.so" ]
expect_rc "the SDK tree carries libnvidia-ml.so.1 with its links in lib64 and lib64/stubs" $? 0
nm -D --defined-only "$SDK/lib64/libnvidia-ml.so.1" 2>/dev/null | grep -q ' T nvmlInit_v2@@NVML_1.0$'
expect_rc "the libnvidia-ml of the tree exports nvmlInit_v2" $? 0
mkdir "$W/libs-nonvml" &&
    (cd "$W/libs" && cp libcuda.so.1 libcudart.so.13 libcudart_static.a libcudadevrt.a \
    cuda_native_devrt.h "$W/libs-nonvml/")
CUDA_NATIVE_LIBDIR=$W/libs-nonvml sh "$CN/mksdk.sh" "$W/sdk-nonvml" >/dev/null 2>"$W/nonvml.err"
[ $? -eq 2 ] && [ ! -e "$W/sdk-nonvml" ] && grep -q 'libnvidia-ml.so.1 is missing' "$W/nonvml.err"
expect_rc "mksdk.sh refuses a library directory with no libnvidia-ml.so.1 and builds nothing" $? 0

# ---- a C compile of each C++ header: exactly one error, the guard ----------
for h in cooperative_groups.h cooperative_groups/reduce.h cuda_pipeline.h; do
	if [ ! -x "$CC" ]; then
		skip_check "the C compile of $h ($CC is missing)"
		continue
	fi
	printf '#include <%s>\n' "$h" >"$W/c.c"
	"$CC" -x c -fsyntax-only -I"$INC" "$W/c.c" >"$W/c.log" 2>&1
	rc=$?
	nerr=$(grep -c 'error:' "$W/c.log")
	if [ $rc -ne 0 ] && [ "$nerr" -eq 1 ]; then
		ok "$h in a C file gives exactly one error (the guard)"
	else
		bad "$h in a C file: rc=$rc, $nerr errors (want 1)"
		sed -n 1,10p "$W/c.log"
	fi
done

# ---- device and host compiles, and the instruction of each kernel ----------
# kernel_ptx FILE NAME: the PTX of one kernel, from its .entry to the next.
kernel_ptx() {
	awk -v name="$2" '
	    /^\.visible \.entry / { in_k = (index($0, ".entry " name "(") > 0) }
	    in_k { print }
	' "$1"
}
# check_lines KIND T PTX: every "// isa:" (KIND=isa) or "// isa-no:" line of
# the input T against the PTX.
check_lines() {
	_kind=$1 _t=$2 _ptx=$3
	_n=0 _badn=0
	grep "^// $_kind: " "$K/$_t.cu" | sed "s|^// $_kind: ||" >"$W/$_t.$_kind"
	while IFS='|' read -r kname instr; do
		[ -n "$kname" ] || continue
		_n=$((_n + 1))
		kernel_ptx "$_ptx" "$kname" >"$W/k.ptx"
		if [ ! -s "$W/k.ptx" ]; then
			bad "$_t $kname: no .entry in the PTX"
			_badn=$((_badn + 1))
		elif [ "$_kind" = isa ] && ! grep -qE -- "$instr" "$W/k.ptx"; then
			bad "$_t $kname: expected an instruction matching /$instr/"
			_badn=$((_badn + 1))
		elif [ "$_kind" != isa ] && grep -qE -- "$instr" "$W/k.ptx"; then
			bad "$_t $kname: contains /$instr/, which the input forbids"
			_badn=$((_badn + 1))
		fi
	done <"$W/$_t.$_kind"
	if [ "$_n" -eq 0 ]; then
		[ "$_kind" != isa ] || bad "no '// isa:' lines in $_t.cu, so no kernel was checked"
	elif [ "$_badn" -eq 0 ]; then
		ok "$_t: every one of the $_n $_kind lines holds"
	fi
}
for t in $TESTS; do
	if [ ! -f "$K/$t.cu" ]; then
		bad "$t.cu exists"
		continue
	fi
	for std in c++14 c++17; do
		"$CXX" -O2 -Wall -Werror -Wno-unknown-cuda-version -std=$std -x cuda \
		    --cuda-path="$SDK" --cuda-gpu-arch="$ARCH" --cuda-device-only -S \
		    -o "$W/$t.$std.ptx" "$K/$t.cu" >"$W/$t.$std.log" 2>&1
		rc=$?
		expect_rc "$t.cu compiles to PTX for $ARCH with -Wall -Werror ($std)" $rc 0
		[ $rc -eq 0 ] || sed -n 1,20p "$W/$t.$std.log"
	done
	"$CXX" -O0 -Wall -Werror -Wno-unknown-cuda-version -std=c++17 -x cuda \
	    --cuda-path="$SDK" --cuda-gpu-arch="$ARCH" --cuda-device-only -S \
	    -o "$W/$t.O0.ptx" "$K/$t.cu" >"$W/$t.O0.log" 2>&1
	expect_rc "$t.cu compiles to PTX at -O0" $? 0
	"$CXX" -O2 -Wall -Werror -Wno-unknown-cuda-version -std=c++17 -x cuda \
	    --cuda-path="$SDK" --cuda-gpu-arch="$ARCH" --cuda-host-only -fsyntax-only \
	    "$K/$t.cu" >"$W/$t.host.log" 2>&1
	rc=$?
	expect_rc "$t.cu compiles for the host" $rc 0
	[ $rc -eq 0 ] || sed -n 1,20p "$W/$t.host.log"
	if [ -s "$W/$t.c++17.ptx" ]; then
		check_lines isa "$t" "$W/$t.c++17.ptx"
		check_lines isa-no "$t" "$W/$t.c++17.ptx"
	fi
	# What a target below sm_80 must not have: "// old-isa-no:" lines.
	if grep -q '^// old-isa-no: ' "$K/$t.cu"; then
		"$CXX" -O2 -Wall -Werror -Wno-unknown-cuda-version -std=c++17 -x cuda \
		    --cuda-path="$SDK" --cuda-gpu-arch="$OLD_ARCH" --cuda-device-only -S \
		    -o "$W/$t.old.ptx" "$K/$t.cu" >"$W/$t.old.log" 2>&1
		rc=$?
		expect_rc "$t.cu compiles to PTX for $OLD_ARCH (no asynchronous copy)" $rc 0
		[ $rc -eq 0 ] || sed -n 1,20p "$W/$t.old.log"
		[ $rc -ne 0 ] || check_lines old-isa-no "$t" "$W/$t.old.ptx"
	fi
done

# ---- the copy below sm_80 is plain C++: run it on the host ------------------
# The device keywords are defined away, so the header takes its path for a
# target without an asynchronous copy, and every byte of every copy is checked.
"$CXX" -x c++ -std=c++17 -Wall -Wextra -Werror -D__device__= -D__forceinline__=inline \
    -I"$SDK/include" -o "$W/pipeline_host" "$K/pipeline_host_test.cpp" >"$W/pipeline_host.log" 2>&1
rc=$?
expect_rc "pipeline_host_test.cpp compiles as plain C++ with -Wall -Wextra -Werror" $rc 0
if [ $rc -eq 0 ]; then
	"$W/pipeline_host" >"$W/pipeline_host.out" 2>&1
	rc=$?
	hok=$(grep -c '^ok ' "$W/pipeline_host.out")
	if [ $rc -eq 0 ] && [ "$hok" -gt 0 ] && ! grep -q '^FAIL ' "$W/pipeline_host.out"; then
		ok "every byte of every copy of the fallback is right ($hok checks)"
	else
		bad "the fallback copy: $hok ok, exit $rc"
		grep '^FAIL ' "$W/pipeline_host.out" | sed -n 1,10p
	fi
else
	sed -n 1,20p "$W/pipeline_host.log"
fi

# ---- the arithmetic of the Cooperative Groups headers, by value ---------------
# cg_host_test.cpp runs the headers' own code for one thread on the host
# through cg_host_shim.h: ranks, sizes, validity, lanes, masks and operators.
"$CXX" -x c++ -std=c++17 -Wall -Wextra -Werror -Wno-unused-function -Wno-unused-variable \
    -I"$SDK/include" -I"$K" -o "$W/cg_host" "$K/cg_host_test.cpp" >"$W/cg_host.log" 2>&1
rc=$?
expect_rc "cg_host_test.cpp compiles on the host with the headers' own code" $rc 0
if [ $rc -eq 0 ]; then
	"$W/cg_host" >"$W/cg_host.out" 2>&1
	rc=$?
	hok=$(grep -c '^ok ' "$W/cg_host.out")
	if [ $rc -eq 0 ] && [ "$hok" -gt 0 ] && ! grep -q '^FAIL ' "$W/cg_host.out"; then
		ok "the ranks, sizes, lanes, masks and operators of the groups are right ($hok checks)"
	else
		bad "the Cooperative Groups arithmetic: $hok ok, exit $rc"
		grep '^FAIL ' "$W/cg_host.out" | sed -n 1,10p
	fi
else
	sed -n 1,20p "$W/cg_host.log"
fi

# ---- the negative inputs: each must fail with the message it names ---------
for n in "$K"/*_negative.cu; do
	[ -f "$n" ] || continue
	case $(basename "$n") in
	cg_*) ;;
	*) continue ;;
	esac
	want=$(sed -n 's|^// expect-error: ||p' "$n" | sed -n 1p)
	"$CXX" -Wno-unknown-cuda-version -std=c++17 -x cuda --cuda-path="$SDK" \
	    --cuda-gpu-arch="$ARCH" --cuda-device-only -S -o "$W/neg.ptx" "$n" >"$W/neg.log" 2>&1
	rc=$?
	[ $rc -ne 0 ] && [ -n "$want" ] && grep -Fq -- "$want" "$W/neg.log"
	expect_rc "$(basename "$n") fails to compile with: $want" $? 0
done

finish

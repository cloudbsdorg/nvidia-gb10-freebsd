#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_native_hdr_lib.sh - the steps the SDK header suites share.
# A suite sources this file, then calls its functions:
#
#   hdr_setup NAME      the scratch directory, the libraries, the SDK tree
#   hdr_budget FILE...  each file has at most 400 lines (headers)
#   hdr_provenance FILE...   the repository header on each file
#   hdr_c_guard HEADER  a C compile of <HEADER> gives exactly one error
#   hdr_host NAME SRC [FLAGS]    compile SRC for the host, link, run it
#   hdr_refused NAME SRC PATTERN [FLAGS]   a host compile of SRC must fail
#                       with a diagnostic matching PATTERN
#   hdr_unresolved NAME SRC SYMBOL [FLAGS]   a host link of SRC must fail
#                       with an undefined symbol SYMBOL (a declared entry
#                       point the runtime does not define yet)
#   hdr_isa NAME SRC ARCH        compile SRC to PTX for ARCH; check its lines
#   hdr_ptx_refused NAME SRC ARCH PATTERN [FLAGS]   a device compile of SRC
#                       for ARCH must fail with a diagnostic matching PATTERN
#   hdr_ptx NAME SRC ARCH OUT [FLAGS]   compile SRC to PTX for ARCH into OUT
#   hdr_finish          the summary line and the exit status
#
# The device checks read two kinds of line in SRC:
#   // isa: KERNEL|REGEX      the kernel's PTX has a line matching REGEX
#   // isa-no: KERNEL|REGEX   the kernel's PTX has no line matching REGEX
#
# Every check prints "ok", "FAIL" or "skip".  Exit status: the number of
# failures (at most 76, so it never reads as 77), 77 when LLVM is missing
# and every check that ran passed, 99 when the setup failed.
# Env: LLVM (default /usr/local/llvm23), CUDA_NATIVE_CLANG (the compiler,
# default $LLVM/bin/clang++), TMPDIR (scratch, default <repo>/tmp),
# CUDA_NATIVE_HDR_ARCH (default sm_120).

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
LLVM=${LLVM:-/usr/local/llvm23}
CXX=${CUDA_NATIVE_CLANG:-$LLVM/bin/clang++}
CC=${CUDA_NATIVE_CC:-$(dirname -- "$CXX")/clang}
ARCH=${CUDA_NATIVE_HDR_ARCH:-sm_120}
export LLVM
CN=$REPO/lib/cuda-native
K=$REPO/tests/cuda-native
INC=$CN/sdk/include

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

# hdr_setup_failed WHAT: the setup could not build the SDK tree; exit 99, which
# is not a failed check.
hdr_setup_failed() {
	printf 'setup: %s\n' "$1" >&2
	printf 'setup: this is an environment failure, not a failed check (exit 99)\n' >&2
	exit 99
}

hdr_finish() {
	printf '%d passed, %d failed, %d skipped\n' "$PASS" "$FAIL" "$SKIP"
	[ "$FAIL" -le 76 ] || FAIL=76
	exit "$FAIL"
}

# hdr_setup NAME: scratch W, the libraries and the SDK tree in $W/sdk.
hdr_setup() {
	if [ ! -x "$CXX" ]; then
		echo "skip $CXX is missing; the header checks need a clang with the NVPTX target (21 or later; 23 is what the suites are written for)"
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
	W=$(mktemp -d "$SCRATCH/cuda-native-$1.XXXXXXXX") || {
		echo "setup: cannot make a scratch directory under $SCRATCH;" >&2
		exit 99
	}
	trap 'rm -rf "$W"' EXIT
	trap 'exit 130' INT
	trap 'exit 143' TERM
	sh "$CN/mklibs.sh" "$W/libs" >"$W/mklibs.out" 2>"$W/mklibs.err"
	rc=$?
	[ $rc -eq 0 ] || { sed -n 1,10p "$W/mklibs.err" >&2; hdr_setup_failed "mklibs.sh failed (rc=$rc); it builds the libraries the SDK tree carries"; }
	CUDA_NATIVE_LIBDIR=$W/libs
	export CUDA_NATIVE_LIBDIR
	# The SDK is built by the clang the suite compiles with, so the libdevice
	# at the SDK root is the one of its major (cuda-native-toolchain(7)).
	CUDA_NATIVE_CLANG=$CXX sh "$CN/mksdk.sh" "$W/sdk" >"$W/mksdk.out" 2>"$W/mksdk.err"
	rc=$?
	[ $rc -eq 0 ] || { sed -n 1,10p "$W/mksdk.err" >&2; hdr_setup_failed "mksdk.sh failed (rc=$rc); it builds the SDK tree"; }
	ok "mksdk.sh builds the SDK tree"
	SDK=$W/sdk
	HAVE_LLD=0
	if command -v ld.lld >/dev/null 2>&1 || [ -x "$LLVM/bin/ld.lld" ]; then
		HAVE_LLD=1
	else
		skip_check "ld.lld is missing; install lld; the host link uses -fuse-ld=lld"
	fi
}

# hdr_budget FILE...: a header is at most 400 lines.
hdr_budget() {
	for f in "$@"; do
		[ -f "$f" ] || { bad "$(basename "$f") is missing"; continue; }
		n=$(wc -l <"$f")
		if [ "$n" -le 400 ]; then
			ok "$(basename "$f") has $n lines (at most 400)"
		else
			bad "$(basename "$f") has $n lines (at most 400)"
		fi
	done
}

# hdr_provenance FILE...: our repository header, and no foreign copyright.
hdr_provenance() {
	for f in "$@"; do
		[ -f "$f" ] || { bad "$(basename "$f") is missing"; continue; }
		if grep -q 'Copyright (c) 2026 REVYTECH, Inc\.' "$f" &&
		    grep -q 'SPDX-License-Identifier: BSD-2-Clause' "$f" &&
		    ! grep -Eiq 'nvidia[[:space:]]+corp' "$f"; then
			ok "$(basename "$f") carries the REVYTECH header"
		else
			bad "$(basename "$f") lacks the REVYTECH header, or names an NVIDIA copyright"
		fi
	done
}

# hdr_c_guard HEADER: <HEADER> in a C file gives exactly one error.
hdr_c_guard() {
	if [ ! -x "$CC" ]; then
		skip_check "the C compile of $1 ($CC is missing)"
		return
	fi
	g=$(printf '%s' "$1" | tr '/.' '__')
	printf '#include <%s>\n' "$1" >"$W/c_$g.c"
	"$CC" -x c -fsyntax-only -I"$SDK/include" "$W/c_$g.c" >"$W/c_$g.log" 2>&1
	rc=$?
	nerr=$(grep -c 'error:' "$W/c_$g.log")
	if [ $rc -ne 0 ] && [ "$nerr" -eq 1 ]; then
		ok "$1 in a C file gives exactly one error (the guard)"
	else
		bad "$1 in a C file: rc=$rc, $nerr errors (want 1)"
		sed -n 1,10p "$W/c_$g.log"
	fi
}

# hdr_cxx_host ARGS...: the host compile every host step shares (hdr_host and
# hdr_refused); the SDK path is quoted, so a scratch path may have a blank.
hdr_cxx_host() {
	"$CXX" -Wno-unknown-cuda-version -std=c++17 -x cuda \
	    --cuda-path="$SDK" --cuda-gpu-arch="$ARCH" --cuda-host-only "$@"
}

# hdr_host NAME SRC [FLAGS]: compile for the host, link, run; every "ok" or
# "FAIL" line of the run counts.
hdr_host() {
	_n=$1 _s=$2
	shift 2
	if [ "$HAVE_LLD" -ne 1 ]; then
		skip_check "the $_n host compile and run (no lld)"
		return
	fi
	hdr_cxx_host -O2 -Werror "$@" \
	    "$_s" -L"$SDK/lib64" -Wl,-rpath,"$SDK/lib64" -lcudart \
	    -fuse-ld=lld -o "$W/$_n.host" >"$W/$_n.host.log" 2>&1
	rc=$?
	expect_rc "$_n compiles for the host" $rc 0
	[ $rc -eq 0 ] || { sed -n 1,20p "$W/$_n.host.log"; return; }
	"$W/$_n.host" >"$W/$_n.host.out" 2>&1
	rc=$?
	hpass=$(grep -c '^ok ' "$W/$_n.host.out")
	hfail=$(grep -c '^FAIL ' "$W/$_n.host.out")
	if [ $rc -eq 0 ] && [ "$hfail" -eq 0 ] && [ "$hpass" -gt 0 ]; then
		ok "the $_n host run passes every check ($hpass checks)"
	else
		bad "the $_n host run: $hpass passed, $hfail failed (exit $rc)"
		grep '^FAIL ' "$W/$_n.host.out" | sed -n 1,20p
	fi
}

# hdr_refused NAME SRC PATTERN [FLAGS]: a host compile of SRC must fail with a
# diagnostic matching PATTERN.  "It compiled" and "it failed for another
# reason" are told apart, and the second prints the first lines of the log.
hdr_refused() {
	_rn=$1 _rs=$2 _rp=$3
	shift 3
	hdr_cxx_host "$@" -fsyntax-only "$_rs" >"$W/$_rn.log" 2>&1
	rc=$?
	if [ $rc -eq 0 ]; then
		bad "$_rn compiled; it must be refused with /$_rp/"
	elif grep -q "$_rp" "$W/$_rn.log"; then
		ok "$_rn is refused with /$_rp/"
	else
		bad "$_rn failed for another reason (rc=$rc); wanted /$_rp/; the first lines of its log follow"
		sed -n 1,10p "$W/$_rn.log"
	fi
}

# hdr_unresolved NAME SRC SYMBOL: compile and link SRC against libcudart; the
# link must fail and the diagnostic must name SYMBOL as undefined.  A link
# that succeeds means the runtime now defines SYMBOL: the check is then
# obsolete, and the failure says so.
hdr_unresolved() {
	_un=$1 _us=$2 _uy=$3
	shift 3
	if [ "$HAVE_LLD" -ne 1 ]; then
		skip_check "the $_un link check (no lld)"
		return
	fi
	hdr_cxx_host -O2 "$@" "$_us" -L"$SDK/lib64" -Wl,-rpath,"$SDK/lib64" -lcudart \
	    -fuse-ld=lld -o "$W/$_un.host" >"$W/$_un.log" 2>&1
	rc=$?
	if [ $rc -eq 0 ]; then
		bad "$_un linked: libcudart defines $_uy now; replace this check with a test of its behaviour"
	elif grep -q "undefined symbol: $_uy" "$W/$_un.log"; then
		ok "$_un fails to link with an undefined symbol $_uy"
	else
		bad "$_un failed to link for another reason (rc=$rc); wanted an undefined symbol $_uy; the first lines of its log follow"
		sed -n 1,10p "$W/$_un.log"
	fi
}

# hdr_device_cc ARCH OUT SRC [FLAGS]: the device compile to PTX that hdr_ptx
# and hdr_ptx_refused share.
hdr_device_cc() {
	_ca=$1 _co=$2 _cs=$3
	shift 3
	"$CXX" -O2 -std=c++17 -x cuda --cuda-path="$SDK" --cuda-gpu-arch="$_ca" \
	    --cuda-device-only -S "$@" -o "$_co" "$_cs"
}

# hdr_ptx NAME SRC ARCH OUT [FLAGS]: the device compile to PTX.
hdr_ptx() {
	_pn=$1 _ps=$2 _pa=$3 _po=$4
	shift 4
	hdr_device_cc "$_pa" "$_po" "$_ps" "$@" >"$_po.log" 2>&1
	rc=$?
	expect_rc "$_pn compiles to PTX for $_pa" $rc 0
	[ $rc -eq 0 ] || sed -n 1,20p "$_po.log"
	return $rc
}

# hdr_ptx_refused NAME SRC ARCH PATTERN [FLAGS]: the device compile of SRC for
# ARCH must fail with a diagnostic matching PATTERN ("it compiled" and "it
# failed for another reason" are told apart, as in hdr_refused).
hdr_ptx_refused() {
	_dn=$1 _ds=$2 _da=$3 _dp=$4
	shift 4
	hdr_device_cc "$_da" "$W/$_dn.$_da.ptx" "$_ds" -Wno-unknown-cuda-version "$@" \
	    >"$W/$_dn.$_da.log" 2>&1
	rc=$?
	if [ $rc -eq 0 ]; then
		bad "$_dn compiled for $_da; it must be refused with /$_dp/"
	elif grep -q "$_dp" "$W/$_dn.$_da.log"; then
		ok "$_dn is refused for $_da with /$_dp/"
	else
		bad "$_dn failed for $_da for another reason (rc=$rc); wanted /$_dp/; the first lines of its log follow"
		sed -n 1,10p "$W/$_dn.$_da.log"
	fi
}

# hdr_kernel_ptx PTX KERNEL: the PTX of one kernel, from its .entry to the next.
hdr_kernel_ptx() {
	awk -v name="$2" '
	    /^\.visible \.entry / { in_k = (index($0, ".entry " name "(") > 0) }
	    in_k { print }
	' "$1"
}

# hdr_isa NAME SRC ARCH: every "// isa:" line holds, every "// isa-no:" line
# holds, and there is at least one of the first.
hdr_isa() {
	hdr_ptx "$1" "$2" "$3" "$W/$1.$3.ptx" || return
	for kind in isa isa-no; do
		grep "^// $kind: " "$2" | sed "s|^// $kind: ||" >"$W/$1.$kind"
		count=0
		nbad=0
		while IFS='|' read -r kname instr; do
			[ -n "$kname" ] || continue
			count=$((count + 1))
			hdr_kernel_ptx "$W/$1.$3.ptx" "$kname" >"$W/k.ptx"
			if [ ! -s "$W/k.ptx" ]; then
				bad "$kname: no .entry in the PTX"
				nbad=$((nbad + 1))
			elif [ "$kind" = isa ] && ! grep -qE -- "$instr" "$W/k.ptx"; then
				bad "$kname: expected an instruction matching /$instr/ (the // isa: line in $1)"
				sed -n 1,12p "$W/k.ptx"
				nbad=$((nbad + 1))
			elif [ "$kind" = isa-no ] && grep -qE -- "$instr" "$W/k.ptx"; then
				bad "$kname: contains /$instr/, which the // isa-no: line in $1 forbids"
				nbad=$((nbad + 1))
			fi
		done <"$W/$1.$kind"
		if [ "$kind" = isa ] && [ "$count" -eq 0 ]; then
			bad "no '// isa:' lines in $1, so no kernel was checked"
		elif [ "$count" -gt 0 ] && [ "$nbad" -eq 0 ]; then
			ok "every one of the $count $kind rows of $1 holds"
		fi
	done
}

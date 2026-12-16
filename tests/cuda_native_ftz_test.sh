#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_native_ftz_test.sh - the device link and the flush-to-zero mode
# (Track #2433).  libdevice.10.bc carries no nvvm-reflect-ftz module flag (the
# toolkit's does not either), so the mode of a compile is the one its own
# flags give: __nvvm_reflect("__CUDA_FTZ") is 1 with -use_fast_math and 0
# without, and a module that calls a libdevice function links in both modes.
# Before the fix libdevice carried the flag with the value 0, and the IR
# linker refused it next to the 1 of -fcuda-flush-denormals-to-zero.
#
# Run: sh tests/cuda_native_ftz_test.sh
# Exit status: the number of failures (at most 76), 77 when LLVM is missing,
# 99 when the setup failed.

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$HERE/cuda_native_hdr_lib.sh"
hdr_setup ftz

SRC=$K/ftz_reflect.cu
LIBDEVICE=$SDK/nvvm/libdevice/libdevice.10.bc

hdr_provenance "$HERE/cuda_native_ftz_test.sh" "$SRC"

# The bitcode names no reflect flag: its module flags would hold the string.
if [ ! -r "$LIBDEVICE" ]; then
	bad "libdevice.10.bc is not readable at $LIBDEVICE"
else
	grep -q 'nvvm-reflect-ftz' "$LIBDEVICE"
	rc=$?
	if [ $rc -eq 1 ]; then
		ok "libdevice.10.bc carries no nvvm-reflect-ftz module flag"
	else
		bad "libdevice.10.bc carries the nvvm-reflect-ftz module flag (grep rc=$rc)"
	fi
fi

# ftz_check NAME WANT: the PTX in $W/NAME.ptx stores WANT in k_ftz, and k_math
# has no external function (the libdevice calls resolved).
ftz_check() {
	hdr_kernel_ptx "$W/$1.ptx" k_ftz >"$W/$1.kftz"
	if grep -qE "st(\\.global)?\\.[bus]32[[:space:]]+\\[[^]]*\\], $2;" "$W/$1.kftz"; then
		ok "$1: __nvvm_reflect(\"__CUDA_FTZ\") is $2"
	else
		bad "$1: __nvvm_reflect(\"__CUDA_FTZ\") is not $2 in the PTX of k_ftz"
		sed -n 1,20p "$W/$1.kftz"
	fi
	if grep -q '^\.extern \.func' "$W/$1.ptx"; then
		bad "$1: the PTX declares an external function; libdevice did not resolve a call"
	else
		ok "$1: every libdevice call resolved (no external function)"
	fi
}

# Direct clang: the flag clang's own -fcuda-flush-denormals-to-zero sets.
if hdr_ptx ftz_plain "$SRC" "$ARCH" "$W/ftz_plain.ptx"; then
	ftz_check ftz_plain 0
fi
if hdr_ptx ftz_fast "$SRC" "$ARCH" "$W/ftz_fast.ptx" -fcuda-flush-denormals-to-zero; then
	ftz_check ftz_fast 1
fi

# nvcc: -use_fast_math is -ffast-math -fcuda-flush-denormals-to-zero.
for mode in plain fast; do
	if [ "$mode" = fast ]; then extra=-use_fast_math; want=1; else extra=; want=0; fi
	CUDA_NATIVE_CLANG=$CXX "$SDK/bin/nvcc" -ptx -arch="$ARCH" $extra \
	    -o "$W/nvcc_$mode.ptx" "$SRC" >"$W/nvcc_$mode.log" 2>&1
	rc=$?
	expect_rc "nvcc -ptx ${extra:-without -use_fast_math} links libdevice" $rc 0
	if [ $rc -eq 0 ]; then
		ftz_check "nvcc_$mode" $want
	else
		sed -n 1,10p "$W/nvcc_$mode.log"
	fi
done

hdr_finish

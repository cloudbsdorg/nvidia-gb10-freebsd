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
# What "__CUDA_ARCH" resolves to: the architecture number times ten, so sm_120
# and sm_120a are 1200.
ARCH_NUMBER=${ARCH#sm_}
ARCH_NUMBER=${ARCH_NUMBER%%[!0-9]*}
case $ARCH_NUMBER in
'') hdr_setup_failed "CUDA_NATIVE_HDR_ARCH=$ARCH must look like sm_120 (the architecture number is read from it)" ;;
esac
ARCH_NUMBER=${ARCH_NUMBER}0

hdr_provenance "$HERE/cuda_native_ftz_test.sh" "$SRC"

# The bitcode names no reflect flag.  The names of the module flags are plain
# bytes of the file's metadata strings; wchar_size is a module flag every
# clang module has, so finding it is the positive control that the search can
# see module flag names at all.
HINT="mksdk.sh builds libdevice.10.bc as plain C++ (-x c++, -DCN_LIBDEVICE_NEUTRAL); rebuild the SDK tree from lib/cuda-native"
if [ ! -r "$LIBDEVICE" ]; then
	bad "libdevice.10.bc is not readable at $LIBDEVICE"
elif ! grep -q 'wchar_size' "$LIBDEVICE"; then
	bad "libdevice.10.bc: the control module flag wchar_size is not found, so the flag search proves nothing; check that the file is raw bitcode ($HINT)"
elif grep -q 'nvvm-reflect-ftz' "$LIBDEVICE"; then
	bad "libdevice.10.bc carries the nvvm-reflect-ftz module flag ($HINT)"
else
	ok "libdevice.10.bc carries no nvvm-reflect-ftz module flag"
fi

# ftz_check NAME WANT: the PTX in $W/NAME.ptx stores WANT for the flush mode
# and the architecture number for "__CUDA_ARCH" in k_ftz, and has no external
# function: the two libdevice calls of k_math resolved, so libdevice was linked.
ftz_check() {
	hdr_kernel_ptx "$W/$1.ptx" k_ftz >"$W/$1.kftz"
	if grep -qE "st(\\.global)?\\.[bus]32[[:space:]]+\\[[^]]*\\], $2;" "$W/$1.kftz"; then
		ok "$1: __nvvm_reflect(\"__CUDA_FTZ\") is $2"
	else
		bad "$1: __nvvm_reflect(\"__CUDA_FTZ\") is not $2 in the PTX of k_ftz"
		sed -n 1,20p "$W/$1.kftz"
	fi
	if grep -qE "st(\\.global)?\\.[bus]32[[:space:]]+\\[[^]]*\\], $ARCH_NUMBER;" "$W/$1.kftz"; then
		ok "$1: __nvvm_reflect(\"__CUDA_ARCH\") is $ARCH_NUMBER (the reflect pass ran)"
	else
		bad "$1: __nvvm_reflect(\"__CUDA_ARCH\") is not $ARCH_NUMBER in the PTX of k_ftz"
		sed -n 1,20p "$W/$1.kftz"
	fi
	if grep -q '^\.extern \.func' "$W/$1.ptx"; then
		bad "$1: the PTX declares an external function; libdevice did not resolve a call ($HINT)"
		grep '^\.extern \.func' "$W/$1.ptx" | sed -n 1,5p
	else
		ok "$1: every libdevice call resolved (no external function)"
	fi
}

# One table of modes, for both drivers: -use_fast_math is nvcc's name for
# -ffast-math -fcuda-flush-denormals-to-zero, and clang's flag is the second.
for mode in plain fast; do
	if [ "$mode" = fast ]; then
		cflag=-fcuda-flush-denormals-to-zero
		nflag=-use_fast_math
		want=1
	else
		cflag=
		nflag=
		want=0
	fi
	# Direct clang.
	hdr_ptx "ftz_$mode" "$SRC" "$ARCH" "$W/ftz_$mode.ptx" $cflag &&
	    ftz_check "ftz_$mode" $want
	# nvcc.
	CUDA_NATIVE_CLANG=$CXX "$SDK/bin/nvcc" -ptx -arch="$ARCH" $nflag \
	    -o "$W/nvcc_$mode.ptx" "$SRC" >"$W/nvcc_$mode.log" 2>&1
	rc=$?
	expect_rc "nvcc -ptx ${nflag:-without -use_fast_math} links libdevice" $rc 0
	if [ $rc -eq 0 ]; then
		ftz_check "nvcc_$mode" $want
	else
		sed -n 1,10p "$W/nvcc_$mode.log"
	fi
done

hdr_finish

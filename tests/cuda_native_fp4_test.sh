#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_native_fp4_test.sh - cuda_fp4.h (Track #2433).
#
# Steps (the shared ones are in cuda_native_hdr_lib.sh):
# - mklibs.sh builds the libraries, mksdk.sh builds the SDK tree;
# - the size budget (at most 400 lines a header) and the provenance of every
#   file of this part;
# - a C compile of the public header: exactly one error, the guard;
# - the host path: tests/cuda-native/fp4_test.cu is compiled for the host,
#   linked against the stub libcudart and run; its checks compare the header
#   with a reference built apart from it (every code, every half and
#   bfloat16 value and a binary32 sweep in all four rounding modes, ties,
#   NaN, infinity, saturation, the subnormal, zero signs, lane order);
# - the device path: the same input is compiled to PTX for sm_120a (the
#   architecture-specific target that has the e2m1 instructions) and every
#   kernel is grepped for the instruction its "// isa:" line names;
# - the architecture floor: for plain sm_120 no e2m1x2 instruction appears
#   (the software path).
#
# Run: sh tests/cuda_native_fp4_test.sh
# Exit status: the number of failures (at most 76), 77 when LLVM 23 is
# missing, 99 when the setup failed.

CUDA_NATIVE_HDR_ARCH=${CUDA_NATIVE_HDR_ARCH:-sm_120a}
export CUDA_NATIVE_HDR_ARCH
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$HERE/cuda_native_hdr_lib.sh"
hdr_setup fp4

hdr_budget "$INC/cuda_fp4.h" "$INC"/cuda_native/fp4/*.h "$INC/cuda_native/int_ctors.h"
hdr_provenance "$INC/cuda_fp4.h" "$INC"/cuda_native/fp4/*.h \
    "$INC/cuda_native/int_ctors.h" "$HERE/cuda_native_hdr_lib.sh" \
    "$K/fp4_test.cu" "$HERE/cuda_native_fp4_test.sh"
hdr_c_guard cuda_fp4.h
hdr_host fp4_test "$K/fp4_test.cu" -I"$K"
hdr_isa fp4_test "$K/fp4_test.cu" "$ARCH"

# The floor: plain sm_120 has no e2m1 conversion instruction.
if hdr_ptx fp4_floor "$K/fp4_test.cu" sm_120 "$W/fp4.sm120.ptx"; then
	if grep -qE 'cvt\..*e2m1x2' "$W/fp4.sm120.ptx"; then
		bad "the sm_120 PTX of fp4_test.cu carries an e2m1 conversion instruction"
		grep -nE 'cvt\..*e2m1x2' "$W/fp4.sm120.ptx" | sed -n 1,5p
	else
		ok "the sm_120 PTX of fp4_test.cu carries no e2m1 conversion instruction"
	fi
fi

hdr_finish

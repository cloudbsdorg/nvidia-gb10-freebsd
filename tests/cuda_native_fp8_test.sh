#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_native_fp8_test.sh - cuda_fp8.h (Track #2433).
#
# Steps (the shared ones are in cuda_native_hdr_lib.sh):
# - mklibs.sh builds the libraries, mksdk.sh builds the SDK tree;
# - the size budget (at most 400 lines a header) and the provenance of every
#   file of this part;
# - a C compile of the public header: exactly one error, the guard;
# - the host path: tests/cuda-native/fp8_test.cu is compiled for the host,
#   linked against the stub libcudart and run; its checks compare the header
#   with a reference built apart from it (every code, every half and
#   bfloat16 value, a binary32 sweep, ties, NaN, infinity, saturation,
#   subnormals, lane order);
# - the device path: the same input is compiled to PTX for sm_120 and every
#   kernel is grepped for the instruction its "// isa:" line names;
# - the architecture floor: below sm_89 no e4m3x2 or e5m2x2 instruction
#   appears (the software path), from sm_89 the packed conversion does.
#
# Run: sh tests/cuda_native_fp8_test.sh
# Exit status: the number of failures (at most 76), 77 when LLVM 23 is
# missing, 99 when the setup failed.

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$HERE/cuda_native_hdr_lib.sh"
hdr_setup fp8

hdr_budget "$INC/cuda_fp8.h" "$INC"/cuda_native/fp8/*.h "$INC/cuda_native/int_ctors.h"
hdr_provenance "$INC/cuda_fp8.h" "$INC"/cuda_native/fp8/*.h \
    "$INC/cuda_native/int_ctors.h" "$HERE/cuda_native_hdr_lib.sh" \
    "$K/fp8_test.cu" "$K/e8m0_test.cu" "$HERE/cuda_native_fp8_test.sh"
hdr_c_guard cuda_fp8.h
hdr_host fp8_test "$K/fp8_test.cu" -I"$K"
hdr_isa fp8_test "$K/fp8_test.cu" "$ARCH"
# The E8M0 scale to bfloat16 conversion: all 256 codes against a reference.
hdr_host e8m0_test "$K/e8m0_test.cu" -I"$K"
hdr_isa e8m0_test "$K/e8m0_test.cu" "$ARCH"

# The floor: sm_80 has no fp8 conversion instruction; sm_89 has.
if hdr_ptx fp8_floor "$K/fp8_test.cu" sm_80 "$W/fp8.sm80.ptx"; then
	if grep -qE 'cvt\..*(e4m3|e5m2)x2' "$W/fp8.sm80.ptx"; then
		bad "the sm_80 PTX of fp8_test.cu carries an fp8 conversion instruction"
		grep -nE 'cvt\..*(e4m3|e5m2)x2' "$W/fp8.sm80.ptx" | sed -n 1,5p
	else
		ok "the sm_80 PTX of fp8_test.cu carries no fp8 conversion instruction"
	fi
fi
if hdr_ptx fp8_floor89 "$K/fp8_test.cu" sm_89 "$W/fp8.sm89.ptx"; then
	if grep -qE 'cvt\.rn\.satfinite\.e4m3x2\.f32' "$W/fp8.sm89.ptx"; then
		ok "the sm_89 PTX of fp8_test.cu carries the packed fp8 conversion"
	else
		bad "the sm_89 PTX of fp8_test.cu lost cvt.rn.satfinite.e4m3x2.f32"
	fi
fi

hdr_finish

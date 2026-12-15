#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_native_ggml_sdk_test.sh - the SDK names ggml-cuda needs beyond the
# first rounds (Track #2433): half, half2, nv_bfloat16 and make_half2.
# The shared steps are in cuda_native_hdr_lib.sh.
#
# Run: sh tests/cuda_native_ggml_sdk_test.sh
# Exit status: the number of failures (at most 76), 77 when LLVM is missing,
# 99 when the setup failed.

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$HERE/cuda_native_hdr_lib.sh"
hdr_setup ggml_sdk

hdr_provenance "$HERE/cuda_native_ggml_sdk_test.sh" "$K/half_alias_test.cu" \
    "$K/half_alias_negative.cu"

hdr_host half_alias_test "$K/half_alias_test.cu" -I"$K"
hdr_isa half_alias_test "$K/half_alias_test.cu" "$ARCH"

# refused NAME SRC PATTERN FLAGS...: a host compile of SRC must fail with a
# diagnostic matching PATTERN.  "It compiled" and "it failed for another
# reason" are told apart, and the second names the log.
refused() {
	_n=$1 _s=$2 _p=$3
	shift 3
	"$CXX" -std=c++17 -x cuda --cuda-path="$SDK" --cuda-gpu-arch="$ARCH" \
	    --cuda-host-only -Wno-unknown-cuda-version "$@" -fsyntax-only "$_s" \
	    >"$W/$_n.log" 2>&1
	rc=$?
	if [ $rc -eq 0 ]; then
		bad "$_n compiled; it must be refused with /$_p/"
	elif grep -q "$_p" "$W/$_n.log"; then
		ok "$_n is refused with /$_p/"
	else
		bad "$_n failed for another reason (rc=$rc); wanted /$_p/; the first lines of its log follow"
		sed -n 1,10p "$W/$_n.log"
	fi
}

# With the conversions opted out, make_half2 of floats is refused.
refused half_alias_negative "$K/half_alias_negative.cu" \
    'no matching function for call to .make_half2' -D__CUDA_NO_HALF_CONVERSIONS__

hdr_finish

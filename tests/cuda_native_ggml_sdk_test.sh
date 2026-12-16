#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_native_ggml_sdk_test.sh - the SDK names ggml-cuda needs beyond the
# first rounds (Track #2433): half, half2, nv_bfloat16 and make_half2, and
# __dp4a, __dp2a_lo and __dp2a_hi, the programmatic dependent launch calls,
# and the launch configuration (cudaLaunchConfig_t, cudaLaunchAttribute,
# cudaLaunchKernelEx), the error queries in the documented form, the
# default-stream handles, stream capture and the graph types and calls.
# The shared steps are in cuda_native_hdr_lib.sh.
#
# Run: sh tests/cuda_native_ggml_sdk_test.sh
# Exit status: the number of failures (at most 76), 77 when LLVM is missing,
# 99 when the setup failed.

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$HERE/cuda_native_hdr_lib.sh"
hdr_setup ggml_sdk

hdr_provenance "$HERE/cuda_native_ggml_sdk_test.sh" "$K/half_alias_test.cu" \
    "$K/half_alias_negative.cu" "$K/dp4a_test.cu" "$INC/cuda_native/dp4a.h" \
    "$K/launch_cfg_test.cu" "$K/launch_cfg_negative.cu" \
    "$K/error_string_test.cu" "$K/stream_graph_decl_test.cu" \
    "$K/graph_unimplemented_negative.cu" "$K/runtime_decls_test.cu" \
    "$K/declared_only_negative.cu" "$K/nanosleep_or_test.cu" \
    "$K/nanosleep_sm60_negative.cu" \
    "$K/pdl_test.cu" "$K/pdl_host_negative.cu" "$INC/cuda_native/pdl.h" "$INC/cuda_native/arch.h"
hdr_budget "$INC/cuda_native/dp4a.h" "$INC/cuda_native/pdl.h" "$INC/cuda_native/arch.h"

hdr_host half_alias_test "$K/half_alias_test.cu" -I"$K"
hdr_isa half_alias_test "$K/half_alias_test.cu" "$ARCH"

# __dp4a and __dp2a: the host run is the software path; the device lowers to
# the instructions from sm_61 and to none below.
hdr_host dp4a_test "$K/dp4a_test.cu" -I"$K"
hdr_isa dp4a_test "$K/dp4a_test.cu" "$ARCH"
if hdr_ptx dp4a_floor "$K/dp4a_test.cu" sm_60 "$W/dp4a.sm60.ptx"; then
	if grep -qE 'dp[24]a\.' "$W/dp4a.sm60.ptx"; then
		bad "the sm_60 PTX of dp4a_test.cu carries a dp4a or dp2a instruction"
		grep -nE 'dp[24]a\.' "$W/dp4a.sm60.ptx" | sed -n 1,5p
	else
		ok "the sm_60 PTX of dp4a_test.cu carries no dp4a or dp2a instruction (the software path)"
	fi
fi
# From sm_61 every one of the six forms is its instruction.
if hdr_ptx dp4a_floor61 "$K/dp4a_test.cu" sm_61 "$W/dp4a.sm61.ptx"; then
	for form in 'dp4a\.s32\.s32' 'dp4a\.u32\.u32' 'dp2a\.lo\.s32\.s32' \
	    'dp2a\.hi\.s32\.s32' 'dp2a\.lo\.u32\.u32' 'dp2a\.hi\.u32\.u32'; do
		if grep -qE "$form" "$W/dp4a.sm61.ptx"; then
			ok "the sm_61 PTX of dp4a_test.cu carries /$form/"
		else
			bad "the sm_61 PTX of dp4a_test.cu lost /$form/"
		fi
	done
fi
# CUDA_NATIVE_DP4A_SOFTWARE makes the device take the software sum: the
# architecture that has the instructions then has none, the six kernels are
# still there, and each kernel multiplies its lanes (four products for a dp4a,
# two for a dp2a; the kernels take no thread index, so no other multiply is in
# them).  The PTX is checked here, not run.
if hdr_ptx dp4a_soft "$K/dp4a_test.cu" "$ARCH" "$W/dp4a.soft.ptx" \
    -DCUDA_NATIVE_DP4A_SOFTWARE; then
	if grep -qE 'dp[24]a\.' "$W/dp4a.soft.ptx"; then
		bad "the $ARCH PTX of dp4a_test.cu with CUDA_NATIVE_DP4A_SOFTWARE still has a dp4a or dp2a instruction"
	else
		ok "the $ARCH PTX of dp4a_test.cu with CUDA_NATIVE_DP4A_SOFTWARE has no dp4a or dp2a instruction"
	fi
	for spec in k_dp4a_s:4 k_dp4a_u:4 k_dp2a_lo_s:2 k_dp2a_hi_s:2 \
	    k_dp2a_lo_u:2 k_dp2a_hi_u:2; do
		kname=${spec%:*}
		want=${spec#*:}
		got=$(hdr_kernel_ptx "$W/dp4a.soft.ptx" "$kname" | grep -cE '(mad|mul)\.lo\.')
		if [ "$got" -ge "$want" ]; then
			ok "$kname with CUDA_NATIVE_DP4A_SOFTWARE multiplies its lanes ($got multiplies, want at least $want)"
		else
			bad "$kname with CUDA_NATIVE_DP4A_SOFTWARE has $got multiplies, want at least $want; if the software sum now compiles without mul.lo or mad.lo, change this pattern"
		fi
	done
fi

# Programmatic dependent launch: griddepcontrol from sm_90, a no-op below it,
# and a host function may not call either.
hdr_isa pdl_test "$K/pdl_test.cu" "$ARCH"
if hdr_ptx pdl_sm80 "$K/pdl_test.cu" sm_80 "$W/pdl.sm80.ptx"; then
	nentry=$(grep -c '^\.visible \.entry k_pdl' "$W/pdl.sm80.ptx")
	if grep -q 'griddepcontrol' "$W/pdl.sm80.ptx"; then
		bad "the sm_80 PTX of pdl_test.cu carries griddepcontrol, which sm_80 does not have"
	elif [ "$nentry" -ne 3 ]; then
		bad "the sm_80 PTX of pdl_test.cu has $nentry kernels, want 3"
	else
		ok "the sm_80 PTX of pdl_test.cu has the three kernels and no griddepcontrol (the no-op)"
	fi
fi
# sm_90 is the first architecture with the instruction: every kernel there.
hdr_isa pdl_sm90 "$K/pdl_test.cu" sm_90
hdr_refused pdl_host_negative "$K/pdl_host_negative.cu" \
    'call to __device__ function from __host__ function'

# The launch configuration: the layout of the structures, and the template
# that hands the kernel's own parameters to the entry point.
hdr_host launch_cfg_test "$K/launch_cfg_test.cu" -I"$K"
hdr_refused launch_cfg_negative "$K/launch_cfg_negative.cu" \
    'cudaLaunchKernelEx: the number of arguments is not the number of parameters'

# The error queries, in the documented form (a string is the answer).
hdr_host error_string_test "$K/error_string_test.cu" -I"$K"

# The default-stream handles, stream capture, the graph types and the calls
# ggml-cuda makes with them: declarations, checked against the reference.
hdr_host stream_graph_decl_test "$K/stream_graph_decl_test.cu" -I"$K"
# A graph call libcudart does not define yet is a link error that names it.
hdr_unresolved graph_unimplemented_negative \
    "$K/graph_unimplemented_negative.cu" cudaGraphLaunch

# The declarations ggml-cuda needed after round 4: signatures, values and
# default arguments of the Runtime API reference (cudaStreamWaitEvent's flags,
# cudaHostAlloc, cudaMallocManaged, cudaDeviceGetPCIBusId, the graph node
# queries, cudaGraphExecUpdate, cudaGraphInstantiate in both forms).
hdr_host runtime_decls_test "$K/runtime_decls_test.cu" -I"$K"
# Every entry point libcudart does not define is on the list
# tests/data/declared_only.names (tests/libcudart_test.sh reads it
# too): a call is a link error that names the function.
DECLARED_ONLY_LIST=$REPO/tests/data/declared_only.names
if [ -s "$DECLARED_ONLY_LIST" ]; then
	ok "the declared-only list is readable and not empty"
	while read -r sym; do
		[ -n "$sym" ] || continue
		hdr_unresolved "declared_only_$sym" "$K/declared_only_negative.cu" "$sym" \
		    "-DCALL_$sym" -I"$K"
	done <"$DECLARED_ONLY_LIST"
else
	bad "the declared-only list $DECLARED_ONLY_LIST is missing or empty, so no link check ran"
fi
# __nanosleep (from sm_70) and atomicOr (device scope, three types); below
# sm_70 there is no nanosleep instruction, so the call is refused.
hdr_isa nanosleep_or_sm70 "$K/nanosleep_or_test.cu" sm_70
hdr_isa nanosleep_or_sm120 "$K/nanosleep_or_test.cu" sm_120
hdr_ptx_refused nanosleep_sm60_negative "$K/nanosleep_sm60_negative.cu" sm_60 \
    '__nanosleep needs sm_70 or later'

# With the conversions opted out, make_half2 of floats is refused.
hdr_refused half_alias_negative "$K/half_alias_negative.cu" \
    'no matching function for call to .make_half2' -D__CUDA_NO_HALF_CONVERSIONS__

hdr_finish

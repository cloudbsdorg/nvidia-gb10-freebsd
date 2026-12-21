#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_native_cublas_headers_test.sh - the cuBLAS headers of the SDK tree
# (Track #2433).  <cublas_v2.h>, <cublasLt.h> and <library_types.h> are the
# ones of lib/libcublas (Track #2432); the SDK tree carries them so that a
# CMake project that asks for CUDA::cublas, and ggml-cuda's vendors/cuda.h,
# find them next to cuda_runtime.h.  Steps:
# - mklibs.sh and mksdk.sh build the SDK tree;
# - the provenance of each header;
# - each header alone compiles as C and as CUDA (host and device);
# - the order ggml-cuda includes them in (cuda_runtime.h, cuda.h, cublas_v2.h,
#   cublasLt.h, the half-precision headers) compiles as CUDA.
#
# Run: sh tests/cuda_native_cublas_headers_test.sh
# Exit status: the number of failures (at most 76), 77 when LLVM is missing,
# 99 when the setup failed.

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$HERE/cuda_native_hdr_lib.sh"
hdr_setup cublas

hdr_provenance "$INC/cublas_v2.h" "$INC/cublasLt.h" \
    "$INC/cublas_solver_api.h" "$INC/cublas_transfer.h" "$INC/cublas_geam_api.h" \
    "$INC/cublas_trmm_api.h" \
    "$INC/cublas_vector_update_api.h" "$INC/cublas_ger_api.h" \
    "$INC/cublas_rankk_api.h" "$INC/library_types.h" \
    "$HERE/cuda_native_cublas_headers_test.sh"
hdr_budget "$INC/cublas_v2.h" "$INC/cublasLt.h" \
    "$INC/cublas_solver_api.h" "$INC/cublas_transfer.h" "$INC/cublas_geam_api.h" \
    "$INC/cublas_trmm_api.h" \
    "$INC/cublas_vector_update_api.h" "$INC/cublas_ger_api.h" \
    "$INC/cublas_rankk_api.h" "$INC/library_types.h"

for h in library_types.h cublas_v2.h cublasLt.h cublas_solver_api.h cublas_trmm_api.h cublas_transfer.h cublas_geam_api.h cublas_vector_update_api.h cublas_ger_api.h cublas_rankk_api.h; do
	printf '#include <%s>\n' "$h" >"$W/alone.c"
	"$CC" -x c -Werror -fsyntax-only -I"$SDK/include" "$W/alone.c" \
	    >"$W/alone.log" 2>&1
	rc=$?
	expect_rc "<$h> compiles alone as C" $rc 0
	[ $rc -eq 0 ] || sed -n 1,10p "$W/alone.log"
	for side in host device; do
		cp "$W/alone.c" "$W/alone.cu"
		"$CXX" -Werror -Wno-unknown-cuda-version -std=c++17 -x cuda \
		    --cuda-path="$SDK" --cuda-gpu-arch="$ARCH" --cuda-${side}-only \
		    -fsyntax-only "$W/alone.cu" >"$W/alone.log" 2>&1
		rc=$?
		expect_rc "<$h> compiles alone for the $side" $rc 0
		[ $rc -eq 0 ] || sed -n 1,10p "$W/alone.log"
	done
done

cat >"$W/ggml_order.cu" <<'CU'
#include <cuda_runtime.h>
#include <cuda.h>
#include <cublas_v2.h>
#include <cublasLt.h>
#include <cuda_bf16.h>
#include <cuda_fp16.h>
#include <cuda_fp8.h>
#include <cuda_fp4.h>
#include <cub/cub.cuh>

cublasStatus_t cn_probe(cublasHandle_t h, const float *a, const float *b, float *c)
{
	const float one = 1.0f, zero = 0.0f;

	return cublasSgemm(h, CUBLAS_OP_T, CUBLAS_OP_N, 4, 4, 4, &one, a, 4, b, 4,
	    &zero, c, 4);
}
CU
for side in host device; do
	"$CXX" -Werror -Wno-unknown-cuda-version -std=c++17 -x cuda \
	    --cuda-path="$SDK" --cuda-gpu-arch="$ARCH" --cuda-${side}-only \
	    -fsyntax-only "$W/ggml_order.cu" >"$W/ggml_order.log" 2>&1
	rc=$?
	expect_rc "the include order of ggml-cuda compiles for the $side" $rc 0
	[ $rc -eq 0 ] || sed -n 1,20p "$W/ggml_order.log"
done

hdr_finish

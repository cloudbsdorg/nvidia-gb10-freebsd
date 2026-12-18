/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The cuBLASLt calls the subset refuses.  The search finds no algorithm, so
 * a caller that asks it first (ggml does, for its FP8 path) falls back to
 * the plain GEMM; the matmul itself answers NOT_SUPPORTED and writes
 * nothing.
 */
#include "cublas_api_args.h"
#include "cublaslt_internal.h"

cublasStatus_t
cb_impl_cublasLtMatmulAlgoGetHeuristic(
    const struct cb_args_cublasLtMatmulAlgoGetHeuristic *a)
{
	if (!cblt_handle_valid(a->lightHandle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (a->returnAlgoCount == NULL)
		return (CUBLAS_STATUS_INVALID_VALUE);
	*a->returnAlgoCount = 0;
	return (CUBLAS_STATUS_NOT_SUPPORTED);
}

cublasStatus_t
cb_impl_cublasLtMatmul(const struct cb_args_cublasLtMatmul *a)
{
	if (!cblt_handle_valid(a->lightHandle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	return (CUBLAS_STATUS_NOT_SUPPORTED);
}

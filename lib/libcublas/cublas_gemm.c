/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The GEMM request: every exported GEMM form (the wrappers genapi.awk
 * writes) arrives here as one struct cb_gemm.
 */
#include "cublas_backend.h"
#include "cublas_internal.h"

cublasStatus_t
cb_gemm_run(const struct cb_gemm *g)
{
	if (!cb_handle_valid(g->h))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	return (CUBLAS_STATUS_NOT_SUPPORTED);
}

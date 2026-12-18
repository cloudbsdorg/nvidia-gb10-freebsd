/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The GEMM request: every exported GEMM form (the wrappers genapi.awk
 * writes) arrives here as one struct cb_gemm, is validated, and runs on the
 * backend of the handle.
 */
#include "cublas_backend.h"
#include "cublas_check.h"
#include "cublas_internal.h"

cublasStatus_t
cb_gemm_run(const struct cb_gemm *g)
{
	struct cb_job job;
	cublasStatus_t st = cb_gemm_check(g, &job);

	if (st != CUBLAS_STATUS_SUCCESS || job.empty)
		return (st);
	return (g->h->backend->gemm(&job));
}

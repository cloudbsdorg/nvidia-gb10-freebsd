/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The entry points the subset declares and does not implement: the batched
 * triangular solve.  A call answers CUBLAS_STATUS_NOT_SUPPORTED and writes
 * nothing, so a caller that checks the status never gets a wrong result.
 */
#include "cublas_api_args.h"
#include "cublas_internal.h"

cublasStatus_t
cb_impl_cublasStrsmBatched(const struct cb_args_cublasStrsmBatched *a)
{
	if (!cb_handle_valid(a->handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	return (CUBLAS_STATUS_NOT_SUPPORTED);
}

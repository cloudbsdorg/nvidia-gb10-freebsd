/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include "invalid_blas_enum.h"

#if defined(TRMM_ENTRY)
bool
test_trmm_invalid_enums(const struct cublas_enum_test_args *args)
{
	const cublasSideMode_t invalid_side =
	    (cublasSideMode_t)(CUBLAS_SIDE_RIGHT + 1);
	const cublasDiagType_t invalid_diag =
	    (cublasDiagType_t)(CUBLAS_DIAG_UNIT + 1);

	return (TRMM_ENTRY(args->handle, invalid_side, CUBLAS_FILL_MODE_UPPER,
	    CUBLAS_OP_N, CUBLAS_DIAG_NON_UNIT, args->m, args->n, args->alpha,
	    args->a, args->lda, args->b, args->ldb, args->c, args->ldc) == CUBLAS_STATUS_INVALID_VALUE &&
	    TRMM_ENTRY(args->handle, CUBLAS_SIDE_LEFT, CUBLAS_FILL_MODE_UPPER,
	    CUBLAS_OP_N, invalid_diag, args->m, args->n, args->alpha,
	    args->a, args->lda, args->b, args->ldb, args->c, args->ldc) == CUBLAS_STATUS_INVALID_VALUE);
}
#endif

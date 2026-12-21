/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_INVALID_BLAS_ENUM_H_
#define CUBLAS_INVALID_BLAS_ENUM_H_

#include <stdbool.h>
#include <cublas_v2.h>

#ifdef __cplusplus
extern "C" {
#endif

struct cublas_enum_test_args {
	cublasHandle_t handle;
	int m, n;
	const void *alpha, *a, *b;
	void *c;
	int lda, ldb, ldc;
};

bool test_trmm_invalid_enums(const struct cublas_enum_test_args *args);

#ifdef __cplusplus
}
#endif

#endif /* CUBLAS_INVALID_BLAS_ENUM_H_ */

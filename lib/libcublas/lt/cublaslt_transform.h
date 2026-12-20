/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLASLT_TRANSFORM_H_
#define CUBLASLT_TRANSFORM_H_

#include "../matrix_add_math.h"

#ifdef __cplusplus
extern "C" {
#endif
cublasStatus_t cblt_transform_device(const struct cb_matrix_add_job *,
    cudaStream_t);
#ifdef __cplusplus
}
#endif

#endif /* CUBLASLT_TRANSFORM_H_ */

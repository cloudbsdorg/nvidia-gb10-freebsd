/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CB_GEAM_H_
#define CB_GEAM_H_

#include "matrix_add_math.h"

#ifdef __cplusplus
extern "C" {
#endif
cublasStatus_t cb_device_geam(const struct cb_matrix_add_job *, cudaStream_t);
#ifdef __cplusplus
}
#endif

#endif /* CB_GEAM_H_ */

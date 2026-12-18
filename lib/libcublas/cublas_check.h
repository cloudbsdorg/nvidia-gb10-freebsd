/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cublas_check.h - the validation of a GEMM request.
 */
#ifndef CUBLAS_CHECK_H_
#define CUBLAS_CHECK_H_

#include "cublas_backend.h"

/* Validate a request and fill the job a backend runs.  Returns the status
 * the reference gives a bad request; on success job->empty says that the
 * product has nothing to do (an empty matrix or an empty batch), and the
 * request is answered with success without a backend. */
cublasStatus_t cb_gemm_check(const struct cb_gemm *g, struct cb_job *job);

#endif /* CUBLAS_CHECK_H_ */

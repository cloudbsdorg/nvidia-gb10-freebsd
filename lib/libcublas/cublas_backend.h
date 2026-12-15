/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cublas_backend.h - the backend a validated GEMM request is run on.  The
 * library validates every request the same way; a backend only runs a
 * request that is valid, with the types and scale factors already read.
 */
#ifndef CUBLAS_BACKEND_H_
#define CUBLAS_BACKEND_H_

#include "cb_gemm.h"

/* A validated request: the types of the matrices, the scale factors as
 * floats (a half alpha has been widened) and the stream of the handle. */
struct cb_job {
	const struct cb_gemm *g;
	int adt, bdt, cdt;
	float alpha, beta;
	cudaStream_t stream;
};

struct cb_backend {
	const char *name;
	cublasStatus_t (*gemm)(const struct cb_job *job);
};

/* The backend the environment names (the device when it names none), or
 * null when it names one the library does not have. */
const struct cb_backend *cb_backend_select(void);

extern const struct cb_backend cb_backend_device;

#endif /* CUBLAS_BACKEND_H_ */

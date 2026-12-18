/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cublas_backend.h - the backend a validated GEMM request is run on.  The
 * library validates every request the same way; a backend only runs a
 * request that is valid, with types and scalar locations resolved.
 */
#ifndef CUBLAS_BACKEND_H_
#define CUBLAS_BACKEND_H_

#include "cb_gemm.h"
#include "gemm_math.h"

/* Device scalar addresses are consumed by the kernel on the handle stream.
 * Host scalar mode leaves these addresses null. */
struct cb_device_scales {
	const void *alpha, *beta;
	enum cb_dtype dtype;
};

/* A validated request includes matrix types, host scalar values or device
 * scalar addresses, and the handle stream. */
struct cb_job {
	const struct cb_gemm *g;
	int empty;			/* nothing to run: an empty product */
	int adt, bdt, cdt;
	double alpha, beta;
	struct cb_device_scales device_scales;
	cudaStream_t stream;
};

struct cb_backend {
	const char *name;
	cublasStatus_t (*gemm)(const struct cb_job *job);
};

/* What one element needs to know, from a job: the one place that builds it,
 * so the host backend and the device kernels cannot disagree. */
static inline struct cb_dims
cb_job_dims(const struct cb_job *job)
{
	const struct cb_gemm *g = job->g;
	struct cb_dims d = { g->ta != CUBLAS_OP_N, g->tb != CUBLAS_OP_N, g->m,
	    g->n, g->k, g->lda, g->ldb, g->ldc, job->adt, job->bdt, job->cdt,
	    job->alpha, job->beta };

	return (d);
}

/* A device launch covers at most this many batch members (the limit of the
 * third grid dimension). */
#define CB_RUN_MAX 65535

/* The number of batch members of the run that starts at first: the rest of
 * the batch, or the longest run. */
static inline int
cb_run_count(int batch, int first)
{
	return (batch - first < CB_RUN_MAX ? batch - first : CB_RUN_MAX);
}

/* The backend the environment names (the device when it names none), or
 * null when it names one the library does not have. */
const struct cb_backend *cb_backend_select(void);

extern const struct cb_backend cb_backend_device;
extern const struct cb_backend cb_backend_host;

#endif /* CUBLAS_BACKEND_H_ */

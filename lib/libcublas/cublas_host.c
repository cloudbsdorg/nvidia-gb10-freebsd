/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The host backend: the arithmetic of gemm_math.h on host memory, one
 * element at a time.  It is what the conformance suite runs the library on
 * where there is no device, and the reference the device kernels are the
 * same arithmetic of; the matrices are host pointers.
 */
#include "cublas_backend.h"
#include "cublas_internal.h"
#include "gemm_math.h"

/* The address of a matrix of the batch: a member of a pointer array, or the
 * stride away from the first. */
static const void *
member(const struct cb_gemm *g, const void *base, const void *const *arr,
    long long stride, int index, int dt)
{
	if (g->form == CB_FORM_POINTERS)
		return (arr[index]);
	if (base == NULL)
		return (NULL);
	return ((const char *)base + (long long)index * stride *
	    cb_dtype_size(dt));
}

static void
run_member(const struct cb_dims *d, const void *A, const void *B, void *C)
{
	int i, j;

	for (j = 0; j < d->n; j++)
		for (i = 0; i < d->m; i++)
			cb_gemm_cell(d, A, B, C, i, j);
}

static cublasStatus_t
host_gemm(const struct cb_job *job)
{
	const struct cb_gemm *g = job->g;
	struct cb_dims d = cb_job_dims(job);
	int b;

	/* The host oracle cannot dereference a device address. */
	if (job->device_scales.alpha != NULL)
		return (CUBLAS_STATUS_NOT_SUPPORTED);
	for (b = 0; b < g->batch; b++)
		run_member(&d, member(g, g->A, g->Aarr, g->sa, b, job->adt),
		    member(g, g->B, g->Barr, g->sb, b, job->bdt),
		    g->form == CB_FORM_POINTERS ? g->Carr[b] :
		    (char *)g->C + (long long)b * g->sc * cb_dtype_size(job->cdt));
	return (CUBLAS_STATUS_SUCCESS);
}

const struct cb_backend cb_backend_host = {
	.name = CB_BACKEND_HOST,
	.gemm = host_gemm,
	.gemv = cb_host_gemv
};

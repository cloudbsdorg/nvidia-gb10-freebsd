/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include "cublas_api_args.h"
#include "cublas_backend.h"
#include "cublas_internal.h"
#include "cublas_trmm.h"
#include "matrix_memory_region.h"
#ifdef CB_HAVE_DEVICE
#include "matrix_add_runtime.h"
#endif

static bool
trmm_options_valid(const struct cb_trmm_job *job)
{
	return ((job->side == CUBLAS_SIDE_LEFT || job->side == CUBLAS_SIDE_RIGHT) &&
	    (job->uplo == CUBLAS_FILL_MODE_UPPER || job->uplo == CUBLAS_FILL_MODE_LOWER) &&
	    (job->trans == CUBLAS_OP_N || job->trans == CUBLAS_OP_T ||
	    job->trans == CUBLAS_OP_C) &&
	    (job->diag == CUBLAS_DIAG_UNIT || job->diag == CUBLAS_DIAG_NON_UNIT));
}

static bool
trmm_shape_valid(const struct cb_trmm_job *job)
{
	const int order = cb_trmm_order(job);
	const int min_a = order > 0 ? order : 1;
	const int min_output = job->m > 0 ? job->m : 1;

	return (job->m >= 0 && job->n >= 0 && job->lda >= min_a &&
	    job->ldb >= min_output && job->ldc >= min_output);
}

static struct cb_memory_region
trmm_region(const void *base, int rows, int cols, int ld, size_t width)
{
	return ((struct cb_memory_region){
	    .first = (uintptr_t)base, .width = (uint64_t)rows * width,
	    .step = (uint64_t)ld * width, .count = (uint64_t)cols
	});
}

static bool
trmm_bc_alias_valid(const struct cb_memory_region *b,
    const struct cb_memory_region *c)
{
	if (b->first == c->first)
		return (b->step == c->step || b->count == 1);
	return (!cb_memory_regions_overlap(b, c));
}

static bool
trmm_inputs_valid(const struct cb_trmm_job *job, const struct cb_memory_region *c,
    size_t width)
{
	const int order = cb_trmm_order(job);
	const struct cb_memory_region a = trmm_region(job->a, order, order,
	    job->lda, width);
	const struct cb_memory_region b = trmm_region(job->b, job->m, job->n,
	    job->ldb, width);

	return (cb_memory_region_fits(&a) && cb_memory_region_fits(&b) &&
	    !cb_memory_regions_overlap(&a, &b) &&
	    !cb_memory_regions_overlap(&a, c) && trmm_bc_alias_valid(&b, c));
}

#ifdef CB_HAVE_DEVICE
static cublasStatus_t
trmm_device_alpha(cublasHandle_t handle, struct cb_trmm_job *job,
    const struct cb_memory_region *alpha, const struct cb_memory_region *c,
    bool inputs_valid)
{
	if (cb_memory_regions_overlap(alpha, c))
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (inputs_valid) {
		job->alpha.device = (const void *)alpha->first;
		return (CUBLAS_STATUS_SUCCESS);
	}

	/* Missing or overlapping operands are acceptable only when unused. */
	const cublasStatus_t status = cb_matrix_read_device_scalar(
	    (const void *)alpha->first, job->type, handle->stream, &job->alpha.host);

	if (status == CUBLAS_STATUS_SUCCESS &&
	    !cb_matrix_add_scalar_zero(job->alpha.host))
		return (CUBLAS_STATUS_INVALID_VALUE);
	return (status);
}
#endif

static cublasStatus_t
trmm_submit(cublasHandle_t handle, const struct cb_trmm_job *job)
{
	if (handle->backend == &cb_backend_host) {
		const int lines = cb_trmm_independent_count(job);

		for (int line = 0; line < lines; line++)
			cb_trmm_line(job, job->alpha.host, line);
		return (CUBLAS_STATUS_SUCCESS);
	}
#ifdef CB_HAVE_DEVICE
	return (cb_device_trmm(job, handle->stream));
#else
	return (CUBLAS_STATUS_NOT_SUPPORTED);
#endif
}

static cublasStatus_t
trmm_execute(cublasHandle_t handle, struct cb_trmm_job *job,
    const struct cb_memory_region *alpha, const struct cb_memory_region *c,
    bool inputs_valid)
{
	if (handle->pointer_mode == CUBLAS_POINTER_MODE_HOST) {
		job->alpha.host = cb_vector_value_at((const void *)alpha->first,
		    job->type, 0);
		if (!inputs_valid && !cb_matrix_add_scalar_zero(job->alpha.host))
			return (CUBLAS_STATUS_INVALID_VALUE);
	} else {
#ifdef CB_HAVE_DEVICE
		if (handle->backend == &cb_backend_host)
			return (CUBLAS_STATUS_NOT_SUPPORTED);
		const cublasStatus_t status = trmm_device_alpha(handle, job, alpha,
		    c, inputs_valid);

		if (status != CUBLAS_STATUS_SUCCESS)
			return (status);
#else
		return (CUBLAS_STATUS_NOT_SUPPORTED);
#endif
	}
	return (trmm_submit(handle, job));
}

static cublasStatus_t
trmm(cublasHandle_t handle, const void *alpha, struct cb_trmm_job *job)
{
	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (!trmm_options_valid(job) || !trmm_shape_valid(job))
		return (CUBLAS_STATUS_INVALID_VALUE);
	const size_t width = cb_vector_width(job->type);
	const struct cb_memory_region factor = trmm_region(alpha, 1, 1, 1, width);

	if (!cb_memory_region_fits(&factor))
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (job->m == 0 || job->n == 0)
		return (CUBLAS_STATUS_SUCCESS);
	const struct cb_memory_region c = trmm_region(job->c, job->m,
	    job->n, job->ldc, width);

	if (!cb_memory_region_fits(&c))
		return (CUBLAS_STATUS_INVALID_VALUE);
	return (trmm_execute(handle, job, &factor, &c, trmm_inputs_valid(job, &c, width)));
}

#define CB_TRMM(NAME, TYPE)                                                 \
cublasStatus_t                                                               \
cb_impl_ ## NAME(const struct cb_args_ ## NAME *args)                        \
{                                                                            \
	struct cb_trmm_job job = {                                           \
		.a = args->A, .b = args->B, .c = args->C, .m = args->m,         \
		.n = args->n, .lda = args->lda, .ldb = args->ldb,              \
		.ldc = args->ldc, .type = TYPE, .side = args->side,            \
		.uplo = args->uplo, .trans = args->trans, .diag = args->diag   \
	};                                                                   \
                                                                             \
	return (trmm(args->handle, args->alpha, &job));                        \
}

CB_TRMM(cublasStrmm_v2, CUDA_R_32F)
CB_TRMM(cublasDtrmm_v2, CUDA_R_64F)
CB_TRMM(cublasCtrmm_v2, CUDA_C_32F)
CB_TRMM(cublasZtrmm_v2, CUDA_C_64F)
#undef CB_TRMM

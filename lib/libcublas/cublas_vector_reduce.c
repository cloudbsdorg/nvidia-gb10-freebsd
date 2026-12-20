/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stdbool.h>
#include <stdint.h>

#include "cublas_api_args.h"
#include "cublas_backend.h"
#include "cublas_internal.h"
#include "vector_reduce_math.h"

#ifdef CB_HAVE_DEVICE
cublasStatus_t cb_reduce_device(const struct cb_reduce_job *, void *,
    cudaStream_t, cublasPointerMode_t);
#endif

/* Validate the representable address span before either backend indexes it.
 * Widen before taking the magnitude so INT_MIN is representable.
 */
static bool
reduce_span_valid(const void *vector, int n, int stride, size_t width)
{
	const int64_t step = stride;
	const uint64_t magnitude = step < 0 ? -step : step;
	const uint64_t last = (uint64_t)(n - 1) * magnitude;

	return (vector != NULL && step != 0 && last < PTRDIFF_MAX / width &&
	    (uintptr_t)vector <= UINTPTR_MAX - (last + 1) * width);
}

static bool
reduce_inputs_valid(const struct cb_reduce_job *job)
{
	const size_t width = job->extended ? cb_vector_width(job->input) :
	    (job->type == CB_REDUCE_DOUBLE ? sizeof(double) : sizeof(float));

	return (reduce_span_valid(job->x, job->n, job->incx, width) &&
	    (job->op != CB_REDUCE_DOT ||
	    reduce_span_valid(job->y, job->n, job->incy, width)));
}

static cublasStatus_t
reduce(cublasHandle_t handle, struct cb_reduce_job job, void *result)
{
	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (result == NULL)
		return (CUBLAS_STATUS_INVALID_VALUE);

	const bool empty = job.n <= 0 ||
	    (job.op != CB_REDUCE_DOT && job.incx <= 0);

	if (!empty && !reduce_inputs_valid(&job))
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (empty) {
		job.n = 0;
		job.incx = job.incy = 0;
	}
	if (handle->pointer_mode == CUBLAS_POINTER_MODE_HOST &&
	    (empty || handle->backend == &cb_backend_host)) {
		cb_reduce_cell(&job, result);
		return (CUBLAS_STATUS_SUCCESS);
	}
#ifdef CB_HAVE_DEVICE
	if (handle->backend == &cb_backend_device)
		return (cb_reduce_device(&job, result, handle->stream,
		    handle->pointer_mode));
#endif
	return (CUBLAS_STATUS_NOT_SUPPORTED);
}

static struct cb_reduce_job
reduce_job(enum cb_reduce_op op, enum cb_reduce_type type, int n, const void *x,
    int incx, const void *y, int incy)
{
	return ((struct cb_reduce_job){
	    .op = op, .type = type, .n = n, .x = x, .incx = incx,
	    .y = y, .incy = incy
	});
}

/* Unary reductions share the same signature apart from their scalar types. */
#define CB_REDUCE_UNARY_EXPORT(NAME, INPUT, OUTPUT, OP, TYPE)                   \
	cublasStatus_t                                                         \
	NAME(cublasHandle_t handle, int n, const INPUT *x, int incx, OUTPUT *out) \
	{                                                                      \
		return (reduce(handle, reduce_job(OP, TYPE, n, x, incx, NULL, 0), \
		    out));                                                     \
	}

CB_REDUCE_UNARY_EXPORT(cublasIsamax_v2, float, int, CB_REDUCE_AMAX,
    CB_REDUCE_FLOAT)
CB_REDUCE_UNARY_EXPORT(cublasIdamax_v2, double, int, CB_REDUCE_AMAX,
    CB_REDUCE_DOUBLE)
CB_REDUCE_UNARY_EXPORT(cublasIsamin_v2, float, int, CB_REDUCE_AMIN,
    CB_REDUCE_FLOAT)
CB_REDUCE_UNARY_EXPORT(cublasIdamin_v2, double, int, CB_REDUCE_AMIN,
    CB_REDUCE_DOUBLE)
CB_REDUCE_UNARY_EXPORT(cublasSasum_v2, float, float, CB_REDUCE_ASUM,
    CB_REDUCE_FLOAT)
CB_REDUCE_UNARY_EXPORT(cublasDasum_v2, double, double, CB_REDUCE_ASUM,
    CB_REDUCE_DOUBLE)
CB_REDUCE_UNARY_EXPORT(cublasSnrm2_v2, float, float, CB_REDUCE_NORM,
    CB_REDUCE_FLOAT)
CB_REDUCE_UNARY_EXPORT(cublasDnrm2_v2, double, double, CB_REDUCE_NORM,
    CB_REDUCE_DOUBLE)

#undef CB_REDUCE_UNARY_EXPORT

/* Typed complex unary operations share the extended storage metadata. */
#define CB_COMPLEX_UNARY_EXPORT(NAME, COMPLEX, REAL, OP, INPUT, OUTPUT) \
cublasStatus_t                                                         \
NAME(cublasHandle_t handle, int n, const COMPLEX *x, int incx,          \
    REAL *result)                                                     \
{                                                                     \
	const enum cb_reduce_type type = cb_vector_wide(INPUT) ?       \
	    CB_REDUCE_DOUBLE : CB_REDUCE_FLOAT;                        \
	struct cb_reduce_job job = reduce_job(OP, type,                \
	    n, x, incx, NULL, 0);                                      \
	job.extended = true;                                          \
	job.input = INPUT;                                            \
	job.output = OUTPUT;                                          \
	return (reduce(handle, job, result));                         \
}

CB_COMPLEX_UNARY_EXPORT(cublasIcamax_v2, cuComplex, int,
    CB_REDUCE_AMAX, CUDA_C_32F, CUDA_R_32I)
CB_COMPLEX_UNARY_EXPORT(cublasIzamax_v2, cuDoubleComplex, int,
    CB_REDUCE_AMAX, CUDA_C_64F, CUDA_R_32I)
CB_COMPLEX_UNARY_EXPORT(cublasIcamin_v2, cuComplex, int,
    CB_REDUCE_AMIN, CUDA_C_32F, CUDA_R_32I)
CB_COMPLEX_UNARY_EXPORT(cublasIzamin_v2, cuDoubleComplex, int,
    CB_REDUCE_AMIN, CUDA_C_64F, CUDA_R_32I)
CB_COMPLEX_UNARY_EXPORT(cublasScasum_v2, cuComplex, float,
    CB_REDUCE_ASUM, CUDA_C_32F, CUDA_R_32F)
CB_COMPLEX_UNARY_EXPORT(cublasDzasum_v2, cuDoubleComplex, double,
    CB_REDUCE_ASUM, CUDA_C_64F, CUDA_R_64F)

#undef CB_COMPLEX_UNARY_EXPORT

cublasStatus_t
cublasSdot_v2(cublasHandle_t handle, int n, const float *x, int incx,
    const float *y, int incy, float *result)
{
	return (reduce(handle, reduce_job(CB_REDUCE_DOT, CB_REDUCE_FLOAT, n,
	    x, incx, y, incy), result));
}

cublasStatus_t
cublasDdot_v2(cublasHandle_t handle, int n, const double *x, int incx,
    const double *y, int incy, double *result)
{
	return (reduce(handle, reduce_job(CB_REDUCE_DOT, CB_REDUCE_DOUBLE, n,
	    x, incx, y, incy), result));
}

/* The typed complex dots use the same storage and execution types as DotEx. */
#define CB_COMPLEX_DOT_EXPORT(NAME, COMPLEX, TYPE, CONJUGATE)              \
	cublasStatus_t                                                    \
	NAME(cublasHandle_t handle, int n, const COMPLEX *x, int incx,       \
	    const COMPLEX *y, int incy, COMPLEX *out)                       \
	{                                                                  \
		struct cb_reduce_job job = reduce_job(CB_REDUCE_DOT,         \
		    CB_REDUCE_FLOAT, n, x, incx, y, incy);                    \
		job.extended = true;                                        \
		job.conjugate_x = CONJUGATE;                                 \
		job.input = job.output = TYPE;                              \
		return (reduce(handle, job, out));                           \
	}

CB_COMPLEX_DOT_EXPORT(cublasCdotu_v2, cuComplex, CUDA_C_32F, false)
CB_COMPLEX_DOT_EXPORT(cublasCdotc_v2, cuComplex, CUDA_C_32F, true)
CB_COMPLEX_DOT_EXPORT(cublasZdotu_v2, cuDoubleComplex, CUDA_C_64F, false)
CB_COMPLEX_DOT_EXPORT(cublasZdotc_v2, cuDoubleComplex, CUDA_C_64F, true)

#undef CB_COMPLEX_DOT_EXPORT

static cublasStatus_t
reduce_ex(cublasHandle_t handle, struct cb_reduce_job job, cudaDataType_t input,
    cudaDataType_t input_y, cudaDataType_t output, void *result,
    cudaDataType_t execution)
{
	cudaDataType_t result_type = input;
	cudaDataType_t compute_type = cb_vector_exec_type(input);

	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (cb_vector_width(input) == 0 || cb_vector_width(input_y) == 0 ||
	    cb_vector_width(output) == 0 || !cb_vector_exec_valid(execution))
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (job.op == CB_REDUCE_NORM && cb_vector_complex(input)) {
		result_type = cb_vector_wide(input) ? CUDA_R_64F : CUDA_R_32F;
		compute_type = result_type;
	}
	if (input != input_y || output != result_type || execution != compute_type)
		return (CUBLAS_STATUS_NOT_SUPPORTED);
	job.extended = true;
	job.input = input;
	job.output = output;
	return (reduce(handle, job, result));
}

/* A typed complex norm has the corresponding real result and computation. */
#define CB_COMPLEX_NORM_EXPORT(NAME, COMPLEX, REAL, INPUT, OUTPUT)             \
cublasStatus_t                                                               \
NAME(cublasHandle_t handle, int n, const COMPLEX *x, int incx, REAL *result)    \
{                                                                            \
	struct cb_reduce_job job = reduce_job(CB_REDUCE_NORM, CB_REDUCE_FLOAT, \
	    n, x, incx, NULL, 0);                                              \
	return (reduce_ex(handle, job, INPUT, INPUT, OUTPUT, result, OUTPUT)); \
}

CB_COMPLEX_NORM_EXPORT(cublasScnrm2_v2, cuComplex, float,
    CUDA_C_32F, CUDA_R_32F)
CB_COMPLEX_NORM_EXPORT(cublasDznrm2_v2, cuDoubleComplex, double,
    CUDA_C_64F, CUDA_R_64F)
#undef CB_COMPLEX_NORM_EXPORT

#define CB_DOT_EX_IMPL(NAME, CONJUGATE)                                    \
cublasStatus_t                                                             \
cb_impl_##NAME(const struct cb_args_##NAME *a)                             \
{                                                                          \
	struct cb_reduce_job job = reduce_job(CB_REDUCE_DOT, CB_REDUCE_FLOAT,\
	    a->n, a->x, a->incx, a->y, a->incy);                           \
                                                                           \
	job.conjugate_x = CONJUGATE;                                       \
	return (reduce_ex(a->handle, job, a->xType, a->yType, a->resultType,\
	    a->result, a->executionType));                                 \
}

CB_DOT_EX_IMPL(cublasDotEx, false)
CB_DOT_EX_IMPL(cublasDotcEx, true)
#undef CB_DOT_EX_IMPL

cublasStatus_t
cublasNrm2Ex(cublasHandle_t handle, int n, const void *x, cudaDataType_t xType,
    int incx, void *result, cudaDataType_t resultType, cudaDataType_t executionType)
{
	struct cb_reduce_job job = reduce_job(CB_REDUCE_NORM, CB_REDUCE_FLOAT, n,
	    x, incx, NULL, 0);

	return (reduce_ex(handle, job, xType, xType, resultType, result, executionType));
}

/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The validation of a GEMM request: the types and the algorithm of the
 * extended forms, the scale factors, the sizes, the operations and the
 * leading dimensions, and the pointers.  Every form is checked the same way,
 * in this order: handle, types and algorithm, scale factors, shape,
 * pointers.  A request that fails a check is answered with the status the
 * reference gives it and touches nothing.
 */
#include <stddef.h>
#include <stdint.h>

#include "cublas_backend.h"
#include "cublas_check.h"
#include "cublas_internal.h"
#include "gemm_math.h"

/* Storage compatibility classes. Both FP32 classes use FP32 accumulation. */
enum compute_class {
	COMPUTE_NONE, COMPUTE_16, COMPUTE_32, COMPUTE_32_FAST, COMPUTE_64, COMPUTE_INT32
};

static enum compute_class
compute_class_of(int compute)
{
	switch (compute) {
	case CUBLAS_COMPUTE_32F:
	case CUBLAS_COMPUTE_32F_PEDANTIC:
		return (COMPUTE_32);
	case CUBLAS_COMPUTE_32F_FAST_16F:
	case CUBLAS_COMPUTE_32F_FAST_16BF:
	case CUBLAS_COMPUTE_32F_FAST_TF32:
		return (COMPUTE_32_FAST);
	case CUBLAS_COMPUTE_64F:
		return (COMPUTE_64);
	case CUBLAS_COMPUTE_32I:
		return (COMPUTE_INT32);
	case CUBLAS_COMPUTE_16F:
	case CUBLAS_COMPUTE_16F_PEDANTIC:
		return (COMPUTE_16);
	default:
		return (COMPUTE_NONE);
	}
}

/* The element type of a data type, or -1 for one the library has no GEMM
 * for. */
static int
dtype_of(int type)
{
	switch (type) {
	case CUDA_R_8I:
		return (CB_I8);
	case CUDA_R_32I:
		return (CB_I32);
	case CUDA_C_32F:
		return (CB_C32);
	case CUDA_C_64F:
		return (CB_C64);
	case CUDA_R_64F:
		return (CB_F64);
	case CUDA_R_32F:
		return (CB_F32);
	case CUDA_R_16F:
		return (CB_F16);
	case CUDA_R_16BF:
		return (CB_BF16);
	default:
		return (-1);
	}
}

/* Supported A/B and C storage types. The FAST modes allow narrowing FP32
 * operands in a Tensor Core algorithm. The CUDA-core backend keeps FP32. */
typedef struct combo {
	int in, out;
	enum compute_class compute;
} combo;
static const combo combos[] = {
	{ CB_F32, CB_F32, COMPUTE_32 }, { CB_F16, CB_F16, COMPUTE_32 },
	{ CB_F16, CB_F32, COMPUTE_32 }, { CB_BF16, CB_BF16, COMPUTE_32 },
	{ CB_BF16, CB_F32, COMPUTE_32 }, { CB_F16, CB_F16, COMPUTE_16 },
	{ .in = CB_F32, .out = CB_F32, .compute = COMPUTE_32_FAST },
	{ .in = CB_F64, .out = CB_F64, .compute = COMPUTE_64 },
	{ .in = CB_C32, .out = CB_C32, .compute = COMPUTE_32 },
	{ .in = CB_C64, .out = CB_C64, .compute = COMPUTE_64 },
	{ .in = CB_I8, .out = CB_I32, .compute = COMPUTE_INT32 }
};
#define NCOMBOS ((int)(sizeof(combos) / sizeof(combos[0])))

static int
combo_known(int in, int out, enum compute_class cls)
{
	int i;

	for (i = 0; i < NCOMBOS; i++)
		if (combos[i].in == in && combos[i].out == out &&
		    combos[i].compute == cls)
			return (1);
	return (0);
}

/* The algorithms of the reference: the default, the numbered ones and the
 * tensor-op ones; the library runs one algorithm for all of them. */
static int
algo_valid(int algo)
{
	return (algo == CUBLAS_GEMM_DEFAULT ||
	    (algo >= CUBLAS_GEMM_ALGO0 && algo <= CUBLAS_GEMM_ALGO23) ||
	    algo == CUBLAS_GEMM_DEFAULT_TENSOR_OP ||
	    (algo >= CUBLAS_GEMM_ALGO0_TENSOR_OP &&
	    algo <= CUBLAS_GEMM_ALGO15_TENSOR_OP));
}

static cublasStatus_t
check_cgemmex_types(const struct cb_gemm *g, struct cb_job *job)
{
	if (g->at != g->bt || g->ct != CUDA_C_32F ||
	    (g->at != CUDA_C_8I && g->at != CUDA_C_32F))
		return (CUBLAS_STATUS_NOT_SUPPORTED);
	job->adt = job->bdt = g->at == CUDA_C_8I ? CB_C8I : CB_C32;
	job->cdt = CB_C32;
	return (CUBLAS_STATUS_SUCCESS);
}

/* Typed wrappers supply their own storage and compute types. */
static cublasStatus_t
check_types(const struct cb_gemm *g, struct cb_job *job, enum compute_class *cls)
{
	*cls = compute_class_of(g->compute);
	if (g->typed_cgemmex)
		return (check_cgemmex_types(g, job));
	/* The scalar Ex call has directly checkable INT8 operand alignment. */
	if (*cls == COMPUTE_NONE ||
	    (*cls == COMPUTE_INT32 && g->form != CB_FORM_SINGLE))
		return (CUBLAS_STATUS_NOT_SUPPORTED);
	if (g->ex && !algo_valid(g->algo))
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (g->ex && g->at == CUDA_C_64F)
		return (CUBLAS_STATUS_NOT_SUPPORTED);
	job->adt = dtype_of(g->at);
	job->bdt = dtype_of(g->bt);
	job->cdt = dtype_of(g->ct);
	if (job->adt < 0 || job->bdt < 0 || job->cdt < 0 ||
	    job->adt != job->bdt || !combo_known(job->adt, job->cdt, *cls))
		return (CUBLAS_STATUS_NOT_SUPPORTED);
	return (CUBLAS_STATUS_SUCCESS);
}

/* Widen host factors now. Keep device addresses for a stream-ordered load. */
static cublasStatus_t
read_scales(const struct cb_gemm *g, struct cb_job *job, enum compute_class cls)
{
	enum cb_dtype dtype = CB_F32;

	if (job->cdt == CB_C32 || job->cdt == CB_C64)
		dtype = job->cdt;
	else if (cls == COMPUTE_16)
		dtype = CB_F16;
	else if (cls == COMPUTE_64)
		dtype = CB_F64;
	else if (cls == COMPUTE_INT32)
		dtype = CB_I32;

	if (g->alpha == NULL || g->beta == NULL)
		return (CUBLAS_STATUS_INVALID_VALUE);
	job->device_scales = (struct cb_device_scales){ .dtype = dtype };
	if (g->h->pointer_mode == CUBLAS_POINTER_MODE_DEVICE) {
		job->device_scales.alpha = g->alpha;
		job->device_scales.beta = g->beta;
		job->alpha = job->beta = (union cb_gemm_scalar){ .c64 = {0, 0} };
	} else {
		job->alpha = cb_load_scalar(g->alpha, dtype);
		job->beta = cb_load_scalar(g->beta, dtype);
	}
	return (CUBLAS_STATUS_SUCCESS);
}

static int
op_valid(int op)
{
	return (op == CUBLAS_OP_N || op == CUBLAS_OP_T || op == CUBLAS_OP_C);
}

static int
max1(int v)
{
	return (v > 1 ? v : 1);
}

/* The sizes, the operations and the leading dimensions: op(A) is m by k and
 * is stored by columns, so a leading dimension holds its rows. */
static cublasStatus_t
check_shape(const struct cb_gemm *g)
{
	int rows_a = g->ta == CUBLAS_OP_N ? g->m : g->k;
	int rows_b = g->tb == CUBLAS_OP_N ? g->k : g->n;

	if (g->m < 0 || g->n < 0 || g->k < 0 || g->batch < 0)
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (!op_valid(g->ta) || !op_valid(g->tb))
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (g->lda < max1(rows_a) || g->ldb < max1(rows_b) ||
	    g->ldc < max1(g->m))
		return (CUBLAS_STATUS_INVALID_VALUE);
	return (CUBLAS_STATUS_SUCCESS);
}

/* Batch displacements for wide elements must fit in bytes. */
static bool
stride_fits(long long stride, int batch, int width)
{
	const long long last = batch > 1 ? batch - 1 : 1;
	const long long limit = PTRDIFF_MAX / (long long)width / last;

	return (stride != 0 && stride >= -limit && stride <= limit);
}

/* The largest element index a column-major operand can access. */
static long long
matrix_last(int rows, int cols, int ld)
{
	if (rows == 0 || cols == 0)
		return (0);
	return ((long long)(cols - 1) * ld + rows - 1);
}

/* The matrix footprint and positive batch displacement must fit together.
 * For negative strides, stride_fits() checks the lower end separately. */
static bool
matrix_extent_fits(long long last, long long stride, int batch, int width)
{
	const long long limit = PTRDIFF_MAX / (long long)width - 1;

	if (last > limit)
		return (false);
	return (batch <= 1 || stride <= 0 ||
	    stride <= (limit - last) / (batch - 1));
}

static bool
wide_layout_fits(const struct cb_gemm *g, int input_width, int output_width)
{
	const bool transpose_a = g->ta != CUBLAS_OP_N;
	const bool transpose_b = g->tb != CUBLAS_OP_N;
	const long long a = matrix_last(transpose_a ? g->k : g->m,
	    transpose_a ? g->m : g->k, g->lda);
	const long long b = matrix_last(transpose_b ? g->n : g->k,
	    transpose_b ? g->k : g->n, g->ldb);
	const long long c = matrix_last(g->m, g->n, g->ldc);

	if (g->form == CB_FORM_STRIDED &&
	    (!stride_fits(g->sa, g->batch, input_width) ||
	    !stride_fits(g->sb, g->batch, input_width) ||
	    !stride_fits(g->sc, g->batch, output_width)))
		return (false);
	return (matrix_extent_fits(a, g->sa, g->batch, input_width) &&
	    matrix_extent_fits(b, g->sb, g->batch, input_width) &&
	    matrix_extent_fits(c, g->sc, g->batch, output_width));
}

/* The public GemmEx INT8 contract requires four-byte aligned A/B and ld. */
static bool
int8_input_aligned(const void *operand, int ld)
{
	enum { GEMM_INT8_ALIGNMENT = 4 };

	return ((uintptr_t)operand % GEMM_INT8_ALIGNMENT == 0 &&
	    ld % GEMM_INT8_ALIGNMENT == 0);
}

static bool
int8_layout_valid(const struct cb_gemm *g)
{
	const long long c = matrix_last(g->m, g->n, g->ldc);

	return (int8_input_aligned(g->A, g->lda) &&
	    int8_input_aligned(g->B, g->ldb) &&
	    matrix_extent_fits(c, g->sc, g->batch, sizeof(int32_t)));
}

/* The pointers a request names, for a request that does work. */
static cublasStatus_t
check_pointers(const struct cb_gemm *g)
{
	if (g->at == CUDA_R_8I && !int8_layout_valid(g))
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (g->form == CB_FORM_POINTERS)
		return (g->Aarr != NULL && g->Barr != NULL && g->Carr != NULL ?
		    CUBLAS_STATUS_SUCCESS : CUBLAS_STATUS_INVALID_VALUE);
	if (g->C == NULL || (g->k > 0 && (g->A == NULL || g->B == NULL)))
		return (CUBLAS_STATUS_INVALID_VALUE);
	return (CUBLAS_STATUS_SUCCESS);
}

cublasStatus_t
cb_gemm_check(const struct cb_gemm *g, struct cb_job *job)
{
	cublasStatus_t st;
	enum compute_class cls;

	if (!cb_handle_valid(g->h))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	job->g = g;
	job->stream = g->h->stream;
	job->empty = 0;
	st = check_types(g, job, &cls);
	if (st == CUBLAS_STATUS_SUCCESS)
		st = read_scales(g, job, cls);
	if (st == CUBLAS_STATUS_SUCCESS)
		st = check_shape(g);
	if (st != CUBLAS_STATUS_SUCCESS)
		return (st);
	job->empty = g->m == 0 || g->n == 0 || g->batch == 0;
	if (job->empty)
		return (CUBLAS_STATUS_SUCCESS);
	if ((job->adt == CB_F64 || job->adt == CB_C32 || job->adt == CB_C64 ||
	    job->adt == CB_C8I) && !wide_layout_fits(g, cb_dtype_size(job->adt),
	    cb_dtype_size(job->cdt)))
		return (CUBLAS_STATUS_INVALID_VALUE);
	return (check_pointers(g));
}

/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CB_QR_FACTOR_MATH_H_
#define CB_QR_FACTOR_MATH_H_

#include <float.h>

#include "vector_reduce_math.h"

/* The column-major address at or below a reflector's diagonal. */
static inline CB_HD void *
cb_qr_cell(void *matrix, cudaDataType_t type, int ld, int row, int column)
{
	const size_t offset = (size_t)column * ld + row;

	return ((unsigned char *)matrix + offset * cb_vector_width(type));
}

struct cb_qr_norm {
	double scale, sumsq;
};

static inline CB_HD struct cb_qr_norm
cb_qr_tail_norm(cudaDataType_t type, const void *column, int rows)
{
	struct cb_qr_norm norm = {0, 1};

	for (int row = 1; row < rows; row++) {
		const struct cb_vector_value v = cb_vector_value_at(column, type,
		    row);

		if (!cb_norm_add_f64(v.re, &norm.scale, &norm.sumsq) ||
		    !cb_norm_add_f64(v.im, &norm.scale, &norm.sumsq))
			break;
	}
	return (norm);
}

static inline CB_HD double
cb_qr_column_length(struct cb_qr_norm norm, struct cb_vector_value head)
{
	if (!__builtin_isnan(norm.scale) &&
	    cb_norm_add_f64(head.re, &norm.scale, &norm.sumsq))
		(void)cb_norm_add_f64(head.im, &norm.scale, &norm.sumsq);
#ifdef __CUDA_ARCH__
	const double root = __nvvm_sqrt_rn_d(norm.sumsq);
#else
	const double root = __builtin_sqrt(norm.sumsq);
#endif

	return (norm.scale * root);
}

/* Divide the tail by alpha - beta using beta as a scale. All components
 * of the input divided by beta have magnitude at most one, and the real
 * part of the normalized divisor has magnitude at least one.
 */
static inline CB_HD void
cb_qr_normalize_tail(cudaDataType_t type, void *column, int rows, double beta,
    struct cb_vector_value divisor)
{
	const double square = divisor.re * divisor.re + divisor.im * divisor.im;

	for (int row = 1; row < rows; row++) {
		const struct cb_vector_value x = cb_vector_value_at(column, type,
		    row);
		const double re = x.re / beta, im = x.im / beta;
		const struct cb_vector_value normalized = {
			(re * divisor.re + im * divisor.im) / square,
			(im * divisor.re - re * divisor.im) / square
		};

		cb_vector_store_at(column, type, row, normalized);
	}
}

/* H = I - tau v v^H and H^H x = beta e_1, with real beta even for complex
 * input. Store beta at the diagonal and the tail below the implicit one. */
static inline CB_HD struct cb_vector_value
cb_qr_make_reflector(cudaDataType_t type, void *column, int rows)
{
	const struct cb_vector_value alpha = cb_vector_value_at(column, type, 0);
	const struct cb_qr_norm tail = cb_qr_tail_norm(type, column, rows);

	if (tail.scale == 0 && alpha.im == 0) {
		const struct cb_vector_value identity = {0, 0};

		return (identity);
	}

	const double beta = -__builtin_copysign(cb_qr_column_length(tail, alpha),
	    alpha.re);
	const struct cb_vector_value diagonal = {beta, 0};
	const struct cb_vector_value divisor = {alpha.re / beta - 1,
	    alpha.im / beta};
	struct cb_vector_value tau = {-divisor.re, -divisor.im};

	cb_qr_normalize_tail(type, column, rows, beta, divisor);
	cb_vector_store_at(column, type, 0, diagonal);
	if (!cb_vector_wide(type)) {
		tau.re = (float)tau.re;
		tau.im = (float)tau.im;
	}
	return (tau);
}

/* Leave headroom for summing an int-sized row count, complex arithmetic,
 * and the reflector coefficient while computing the overflow fallback. */
#define CB_QR_UPDATE_DOWNSCALE 0x1p-64
#define CB_QR_UPDATE_UPSCALE 0x1p64

static inline CB_HD struct cb_vector_value
cb_qr_scale_value(struct cb_vector_value x, double scale)
{
	const struct cb_vector_value scaled = {x.re * scale, x.im * scale};

	return (scaled);
}

static inline CB_HD struct cb_vector_value
cb_qr_reflector_delta(cudaDataType_t type, cudaDataType_t work_type,
    const void *packed_column, int rows, struct cb_vector_value tau,
    const void *target_column, double scale)
{
	struct cb_vector_value dot = cb_qr_scale_value(
	    cb_vector_value_at(target_column, type, 0), scale);

	for (int row = 1; row < rows; row++) {
		struct cb_vector_value v = cb_vector_value_at(packed_column, type,
		    row);
		const struct cb_vector_value x = cb_qr_scale_value(
		    cb_vector_value_at(target_column, type, row), scale);

		v.im = -v.im;
		dot = cb_vector_madd(v, x, dot, work_type);
	}
	const struct cb_vector_value negative_conj_tau = {-tau.re, tau.im};

	return (cb_vector_product(negative_conj_tau, dot, work_type));
}

/* Fusing the scale restoration with the sum avoids a wide correction
 * overflowing before it cancels against the original component. */
static inline CB_HD double
cb_qr_add_rescaled(double value, double scaled_correction)
{
	return (scaled_correction == 0 ? value :
	    __builtin_fma(scaled_correction, CB_QR_UPDATE_UPSCALE, value));
}

static inline CB_HD void
cb_qr_apply_rescaled(cudaDataType_t type, const void *packed_column, int rows,
    struct cb_vector_value scaled_delta, void *target_column)
{
	const struct cb_vector_value one = {1, 0};

	for (int row = 0; row < rows; row++) {
		const struct cb_vector_value v = row == 0 ? one :
		    cb_vector_value_at(packed_column, type, row);

		if (v.re == 0 && v.im == 0)
			continue;
		const struct cb_vector_value x = cb_vector_value_at(target_column,
		    type, row);
		const struct cb_vector_value correction = cb_vector_product(v,
		    scaled_delta, type);
		const struct cb_vector_value out = {
			cb_qr_add_rescaled(x.re, correction.re),
			cb_qr_add_rescaled(x.im, correction.im)
		};

		cb_vector_store_at(target_column, type, row, out);
	}
}

/* A complex tail correction sums two products. Leave room for both even
 * when the reflector delta itself is finite. */
static inline CB_HD bool
cb_qr_needs_rescale(struct cb_vector_value delta)
{
	const double component_limit = DBL_MAX / 2;

	return (!__builtin_isfinite(delta.re) || !__builtin_isfinite(delta.im) ||
	    __builtin_fabs(delta.re) > component_limit ||
	    __builtin_fabs(delta.im) > component_limit);
}

/* Apply H^H to a column, starting at the reflector's implicit leading one. */
static inline CB_HD void
cb_qr_apply_reflector(cudaDataType_t type, const void *packed_column, int rows,
    struct cb_vector_value tau, void *target_column)
{
	if (tau.re == 0 && tau.im == 0)
		return;

	const cudaDataType_t work_type = cb_vector_complex(type) ?
	    CUDA_C_64F : CUDA_R_64F;
	const struct cb_vector_value delta = cb_qr_reflector_delta(type, work_type,
	    packed_column, rows, tau, target_column, 1);

	if (cb_vector_wide(type) && cb_qr_needs_rescale(delta)) {
		const struct cb_vector_value scaled = cb_qr_reflector_delta(type,
		    work_type, packed_column, rows, tau, target_column,
		    CB_QR_UPDATE_DOWNSCALE);

		cb_qr_apply_rescaled(type, packed_column, rows, scaled, target_column);
		return;
	}

	const struct cb_vector_value first = cb_vector_value_at(target_column,
	    type, 0);
	const struct cb_vector_value head = {first.re + delta.re,
	    first.im + delta.im};

	cb_vector_store_at(target_column, type, 0, head);
	for (int row = 1; row < rows; row++) {
		const struct cb_vector_value v = cb_vector_value_at(packed_column,
		    type, row);
		const struct cb_vector_value x = cb_vector_value_at(target_column,
		    type, row);

		cb_vector_store_at(target_column, type, row,
		    cb_vector_madd(v, delta, x, work_type));
	}
}

#undef CB_QR_UPDATE_DOWNSCALE
#undef CB_QR_UPDATE_UPSCALE

/* Factor one column and apply its reflector to the trailing columns. The
 * caller can then apply the same reflector to RHS columns before continuing.
 */
static inline CB_HD struct cb_vector_value
cb_qr_factor_column(cudaDataType_t type, void *matrix, int m, int n, int lda,
    int k)
{
	void *column = cb_qr_cell(matrix, type, lda, k, k);
	const int rows = m - k;
	const struct cb_vector_value tau = cb_qr_make_reflector(type, column, rows);

	for (int j = k + 1; j < n; j++)
		cb_qr_apply_reflector(type, column, rows, tau,
		    cb_qr_cell(matrix, type, lda, k, j));
	return (tau);
}

#endif /* CB_QR_FACTOR_MATH_H_ */

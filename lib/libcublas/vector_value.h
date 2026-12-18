/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CB_VECTOR_VALUE_H_
#define CB_VECTOR_VALUE_H_

#include <stdbool.h>
#include <stddef.h>
#include <cublas_v2.h>

#include "gemm_math.h"

/* Two exact carriers for public complex storage. Loads and stores use byte
 * copies so the caller may use the public CUDA vector aliases or C++ complex. */
struct cb_vector_pair_f32 {
	float re, im;
};
struct cb_vector_value {
	double re, im;
};

static inline CB_HD size_t
cb_vector_width(cudaDataType_t type)
{
	switch (type) {
	case CUDA_R_16F:
	case CUDA_R_16BF:
		return (sizeof(uint16_t));
	case CUDA_R_32F:
		return (sizeof(float));
	case CUDA_R_64F:
		return (sizeof(double));
	case CUDA_C_32F:
		return (sizeof(struct cb_vector_pair_f32));
	case CUDA_C_64F:
		return (sizeof(struct cb_vector_value));
	default:
		return (0);
	}
}

static inline bool
cb_vector_exec_valid(cudaDataType_t type)
{
	return (type == CUDA_R_32F || type == CUDA_R_64F ||
	    type == CUDA_C_32F || type == CUDA_C_64F);
}

static inline CB_HD bool
cb_vector_complex(cudaDataType_t type)
{
	return (type == CUDA_C_32F || type == CUDA_C_64F);
}

static inline CB_HD bool
cb_vector_wide(cudaDataType_t type)
{
	return (type == CUDA_R_64F || type == CUDA_C_64F);
}

/* Half and bfloat16 have FP32 scalar and execution types. */
static inline CB_HD cudaDataType_t
cb_vector_exec_type(cudaDataType_t type)
{
	return (type == CUDA_R_16F || type == CUDA_R_16BF ? CUDA_R_32F : type);
}

static inline CB_HD struct cb_vector_value
cb_vector_value_at(const void *p, cudaDataType_t type, int64_t i)
{
	struct cb_vector_value value = {0, 0};

	switch (type) {
	case CUDA_R_16F:
		value.re = cb_load(p, CB_F16, i);
		break;
	case CUDA_R_16BF:
		value.re = cb_load(p, CB_BF16, i);
		break;
	case CUDA_R_64F:
		value.re = ((const double *)p)[i];
		break;
	case CUDA_C_32F: {
		struct cb_vector_pair_f32 stored;

		__builtin_memcpy(&stored, (const char *)p + i * sizeof(stored),
		    sizeof(stored));
		value.re = stored.re;
		value.im = stored.im;
		break;
	}
	case CUDA_C_64F:
		__builtin_memcpy(&value, (const char *)p + i * sizeof(value),
		    sizeof(value));
		break;
	default:
		value.re = cb_load(p, CB_F32, i);
		break;
	}
	return (value);
}

static inline CB_HD void
cb_vector_store_at(void *p, cudaDataType_t type, int64_t i,
    struct cb_vector_value value)
{
	switch (type) {
	case CUDA_R_16F:
		cb_store(p, CB_F16, i, (float)value.re);
		break;
	case CUDA_R_16BF:
		cb_store(p, CB_BF16, i, (float)value.re);
		break;
	case CUDA_R_64F:
		((double *)p)[i] = value.re;
		break;
	case CUDA_C_32F: {
		const struct cb_vector_pair_f32 stored = {
			(float)value.re, (float)value.im
		};

		__builtin_memcpy((char *)p + i * sizeof(stored), &stored, sizeof(stored));
		break;
	}
	case CUDA_C_64F:
		__builtin_memcpy((char *)p + i * sizeof(value), &value, sizeof(value));
		break;
	default:
		cb_store(p, CB_F32, i, (float)value.re);
		break;
	}
}

/* Run the arithmetic in the tuple's execution precision. The carrier widens
 * FP32 values only between operations. */
static inline CB_HD struct cb_vector_value
cb_vector_product(struct cb_vector_value a, struct cb_vector_value b,
    cudaDataType_t type)
{
	struct cb_vector_value product = {0, 0};
	bool has_imaginary = cb_vector_complex(type);

	if (cb_vector_wide(type)) {
		product.re = a.re * b.re;
		if (has_imaginary) {
			product.re -= a.im * b.im;
			product.im = a.re * b.im + a.im * b.re;
		}
	} else {
		const float ar = (float)a.re, ai = (float)a.im;
		const float br = (float)b.re, bi = (float)b.im;
		float real = ar * br;

		if (has_imaginary) {
			real -= ai * bi;
			product.im = ar * bi + ai * br;
		}
		product.re = real;
	}
	return (product);
}

static inline CB_HD struct cb_vector_value
cb_vector_madd(struct cb_vector_value a, struct cb_vector_value b,
    struct cb_vector_value addend, cudaDataType_t type)
{
	if (!cb_vector_complex(type)) {
		addend.re = cb_vector_wide(type) ? __builtin_fma(a.re, b.re, addend.re) :
		    __builtin_fmaf((float)a.re, (float)b.re, (float)addend.re);
		return (addend);
	}

	struct cb_vector_value product = cb_vector_product(a, b, type);

	if (cb_vector_wide(type)) {
		addend.re += product.re;
		addend.im += product.im;
	} else {
		addend.re = (float)addend.re + (float)product.re;
		addend.im = (float)addend.im + (float)product.im;
	}
	return (addend);
}

#endif /* CB_VECTOR_VALUE_H_ */

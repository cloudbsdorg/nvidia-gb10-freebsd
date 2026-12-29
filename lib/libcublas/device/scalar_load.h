/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CB_SCALAR_LOAD_H
#define CB_SCALAR_LOAD_H

#include "cuComplex.h"

/* Keep the global load separate from the by-value parameter. Otherwise
 * LLVM can select a mixed local/global pointer before loading the scalar. */
#if defined(__CUDA_ARCH__) && defined(CB_SCALAR_PTX)
static inline __device__ float
cb_scalar_load(const float *ptr)
{
	float value;
	asm("ld.global.f32 %0, [%1];" : "=f"(value) : "l"(ptr) : "memory");
	return (value);
}

static inline __device__ double
cb_scalar_load(const double *ptr)
{
	double value;
	asm("ld.global.f64 %0, [%1];" : "=d"(value) : "l"(ptr) : "memory");
	return (value);
}

static inline __device__ cuComplex
cb_scalar_load(const cuComplex *ptr)
{
	return (cuComplex{cb_scalar_load(&ptr->x), cb_scalar_load(&ptr->y)});
}

static inline __device__ cuDoubleComplex
cb_scalar_load(const cuDoubleComplex *ptr)
{
	return (cuDoubleComplex{cb_scalar_load(&ptr->x), cb_scalar_load(&ptr->y)});
}

#define CB_SCALAR_LOAD(TYPE, ptr) cb_scalar_load((const TYPE *)(ptr))
#else
#define CB_SCALAR_LOAD(TYPE, ptr) (*(const TYPE *)(ptr))
#endif

#endif

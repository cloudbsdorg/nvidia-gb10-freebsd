/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * CUDA complex storage for native library interfaces. The vector aliases
 * supply the two adjacent components and their CUDA ABI alignment in C
 * and C++.
 */
#ifndef CUDA_NATIVE_CUCOMPLEX_H_
#define CUDA_NATIVE_CUCOMPLEX_H_

#include <vector_types.h>

typedef float2 cuFloatComplex;
typedef cuFloatComplex cuComplex;
typedef double2 cuDoubleComplex;

#if defined(__CUDACC__)
#define CUDA_NATIVE_COMPLEX_HD __host__ __device__
#else
#define CUDA_NATIVE_COMPLEX_HD
#endif

/* Construct a complex float from its real and imaginary parts. */
static inline CUDA_NATIVE_COMPLEX_HD cuComplex
make_cuComplex(float real, float imag)
{
	const cuComplex result = {real, imag};

	return (result);
}

#undef CUDA_NATIVE_COMPLEX_HD
#endif /* CUDA_NATIVE_CUCOMPLEX_H_ */

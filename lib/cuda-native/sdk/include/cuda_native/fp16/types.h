/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/fp16/types.h> - cuda-native SDK (Track #2433).  The half
 * types __half, __half2 and their raw views, as the CUDA Math API names
 * them.  __half stores the IEEE 754 binary16 encoding in 16 bits; __half2
 * stores two of them, the low half (x) in the low 16 bits of the pair and
 * the high half (y) in the high 16 bits.  The storage is the shared
 * framework of cuda_native/base16.h; this part names the family and declares
 * its conversions.
 *
 * This part declares the types only.  The conversions, the arithmetic, the
 * comparisons and the math functions each live in their own part, so that
 * no header of this directory grows past the 400-line budget.
 */
#ifndef CUDA_NATIVE_FP16_TYPES_H_
#define CUDA_NATIVE_FP16_TYPES_H_

#if !defined(__cplusplus)
#error "cuda_fp16.h is C++: compile it as C++ (the types are classes), or keep these types out of C code"
#else

#include "../../host_defines.h"
#include "../base16.h"

/*
 * __half: 2 bytes, aligned to 2.  The default constructor is trivial, so an
 * array of __half in __shared__ memory needs no initialisation and a __half
 * may be a kernel parameter.  The framework's tag is the type itself, so
 * __half_raw is a distinct type from __nv_bfloat16_raw.  The conversions are
 * declared under __CUDA_NO_HALF_CONVERSIONS__, and defined in convert.h.
 */
struct __half;
typedef cuda_native::raw16<__half> __half_raw;
typedef cuda_native::raw16x2<__half> __half2_raw;

struct __align__(2) __half : cuda_native::scalar16<__half> {
	using cuda_native::scalar16<__half>::scalar16;
	__host__ __device__ __half() = default;
#if !defined(__CUDA_NO_HALF_CONVERSIONS__)
	CUDA_NATIVE_DECLARE_CONVERSIONS(__half)
#endif
};

/* __half2: 4 bytes, aligned to 4; x is the low half, y the high half. */
typedef cuda_native::pair16<__half> __half2;

/* The layout the CUDA Math API promises: 2/2 and 4/4. */
static_assert(sizeof(cuda_native::layout16<__half, __half2>) == 1,
    "the layout of __half and __half2 is checked");

#endif /* __cplusplus */

#endif /* CUDA_NATIVE_FP16_TYPES_H_ */

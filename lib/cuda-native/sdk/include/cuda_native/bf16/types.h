/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/bf16/types.h> - cuda-native SDK (Track #2433).  The bfloat16
 * types __nv_bfloat16, __nv_bfloat162 and their raw views, as the CUDA Math
 * API names them.  __nv_bfloat16 stores the bfloat16 encoding in 16 bits;
 * __nv_bfloat162 stores two of them, the low one (x) in the low 16 bits of
 * the pair and the high one (y) in the high 16 bits.  The storage is the
 * shared framework of cuda_native/base16.h; this part names the family and
 * declares its conversions.
 *
 * This part declares the types only.  The conversions, the arithmetic, the
 * comparisons and the math functions each live in their own part, so that
 * no header of this directory grows past the 400-line budget.
 */
#ifndef CUDA_NATIVE_BF16_TYPES_H_
#define CUDA_NATIVE_BF16_TYPES_H_

#if !defined(__cplusplus)
#error "cuda_bf16.h is C++: compile it as C++ (the types are classes), or keep these types out of C code"
#else

#include "../../host_defines.h"
#include "../base16.h"

/*
 * __nv_bfloat16: 2 bytes, aligned to 2.  The default constructor is trivial,
 * so an array of __nv_bfloat16 in __shared__ memory needs no initialisation
 * and a __nv_bfloat16 may be a kernel parameter.  The framework's tag is the
 * type itself, so __nv_bfloat16_raw is a distinct type from __half_raw.  The
 * conversions are declared under __CUDA_NO_BFLOAT16_CONVERSIONS__, and
 * defined in convert.h.
 */
struct __nv_bfloat16;
typedef cuda_native::raw16<__nv_bfloat16> __nv_bfloat16_raw;
typedef cuda_native::raw16x2<__nv_bfloat16> __nv_bfloat162_raw;

struct __align__(2) __nv_bfloat16 : cuda_native::scalar16<__nv_bfloat16> {
	using cuda_native::scalar16<__nv_bfloat16>::scalar16;
	__host__ __device__ __nv_bfloat16() = default;
#if !defined(__CUDA_NO_BFLOAT16_CONVERSIONS__)
	CUDA_NATIVE_DECLARE_CONVERSIONS(__nv_bfloat16)
#endif
};

/* __nv_bfloat162: 4 bytes, aligned to 4; x is the low half, y the high. */
typedef cuda_native::pair16<__nv_bfloat16> __nv_bfloat162;

/* The layout the CUDA Math API promises: 2/2 and 4/4. */
static_assert(sizeof(cuda_native::layout16<__nv_bfloat16, __nv_bfloat162>) == 1,
    "the layout of __nv_bfloat16 and __nv_bfloat162 is checked");

#endif /* __cplusplus */

#endif /* CUDA_NATIVE_BF16_TYPES_H_ */

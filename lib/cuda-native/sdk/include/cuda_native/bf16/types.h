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

#include "host_defines.h"
#include "cuda_native/base16.h"

/* The numeric conversions are declared unless the opt-out macro is set. */
#if !defined(__CUDA_NO_BFLOAT16_CONVERSIONS__)
#define CUDA_NATIVE_BF16_CONVERSIONS \
    CUDA_NATIVE_DECLARE_CONVERSIONS(__nv_bfloat16)
#else
#define CUDA_NATIVE_BF16_CONVERSIONS
#endif

/* __nv_bfloat16, its raw views, __nv_bfloat162 and the pair helpers, once. */
CUDA_NATIVE_FAMILY_TYPES(__nv_bfloat16, __nv_bfloat16_raw, __nv_bfloat162_raw,
    __nv_bfloat162, bf16, CUDA_NATIVE_BF16_CONVERSIONS)

/* The short names the CUDA Math API gives the two types. */
typedef __nv_bfloat16 nv_bfloat16;
typedef __nv_bfloat162 nv_bfloat162;

/* The encodings this family's parts share, named once. */
CUDA_NATIVE_ENCODINGS(bf16, BF16, 0x7F80u, 0x7FC0u, 0x3F80u, 0x3F803F80u)

#undef CUDA_NATIVE_BF16_CONVERSIONS

#endif /* __cplusplus */

#endif /* CUDA_NATIVE_BF16_TYPES_H_ */

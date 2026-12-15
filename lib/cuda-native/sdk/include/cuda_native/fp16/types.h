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

#include "host_defines.h"
#include "cuda_native/base16.h"

/* The numeric conversions are declared unless the opt-out macro is set. */
#if !defined(__CUDA_NO_HALF_CONVERSIONS__)
#define CUDA_NATIVE_FP16_CONVERSIONS CUDA_NATIVE_DECLARE_CONVERSIONS(__half)
#else
#define CUDA_NATIVE_FP16_CONVERSIONS
#endif

/* __half, its raw views, __half2 and the pair helpers, once. */
CUDA_NATIVE_FAMILY_TYPES(__half, __half_raw, __half2_raw, __half2, fp16,
    CUDA_NATIVE_FP16_CONVERSIONS)

/* The short names the CUDA Math API gives the two types: half and half2. */
typedef __half half;
typedef __half2 half2;

/* The encodings this family's parts share, named once. */
CUDA_NATIVE_ENCODINGS(fp16, F16, 0x7C00u, 0x7E00u, 0x3C00u, 0x3C003C00u)

#undef CUDA_NATIVE_FP16_CONVERSIONS

#endif /* __cplusplus */

#endif /* CUDA_NATIVE_FP16_TYPES_H_ */

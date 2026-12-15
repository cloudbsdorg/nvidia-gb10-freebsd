/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/fp4/types.h> - cuda-native SDK (Track #2433).  The names the
 * CUDA Math API gives the 4-bit floating-point format (the interpretation
 * enum and the storage types) and the constants of the format.  The format
 * is the OCP 4-bit floating point format E2M1 (CUDA Programming Guide, PTX
 * ISA "Floating-point formats"): 1 sign bit, 2 exponent bits (bias 1) and 1
 * mantissa bit.  It has no infinity and no NaN.  The eight magnitudes are
 *
 *   code   0    1    2    3    4    5    6    7
 *   value  0    0.5  1    1.5  2    3    4    6
 *
 * (code 1 is the one subnormal), and the sign is the top bit of the
 * nibble.  A pair holds two nibbles (the first in the low four bits), a quad
 * four (the first in the lowest four bits).
 */
#ifndef CUDA_NATIVE_FP4_TYPES_H_
#define CUDA_NATIVE_FP4_TYPES_H_

#if !defined(__cplusplus)
#error "cuda_fp4.h is C++: compile it as C++ (the types are classes), or keep these types out of C code"
#else

#include "host_defines.h"
#include "driver_types.h"

/* The format a code is read in; the API has one. */
typedef enum __nv_fp4_interpretation_t {
	__NV_E2M1
} __nv_fp4_interpretation_t;

/* One code and a pair of codes each take a byte; a quad takes two. */
typedef unsigned char __nv_fp4_storage_t;
typedef unsigned char __nv_fp4x2_storage_t;
typedef unsigned short __nv_fp4x4_storage_t;

namespace cuda_native {
namespace fp4 {

/* The bit layout of a code and of its packing. */
enum : unsigned int {
	NIBBLE_BITS = 4,
	NIBBLE_MASK = 0xFu,
	SIGN_BIT = 0x8u,
	MAGNITUDE_MASK = 0x7u,
	EXP_SHIFT = 1,			/* the mantissa is the low bit */
	MANTISSA_MASK = 0x1u,
	MAX_CODE = 0x7u,		/* 6.0 */
	BYTE_BITS = 8,
	BYTE_MASK = 0xFFu,
	HALF_BITS = 16,
	HALF_MASK = 0xFFFFu
};

/* Fields of the binary64 format the soft encode reads. */
enum : unsigned int {
	F64_SIGN_SHIFT = 63
};

} /* namespace fp4 */
} /* namespace cuda_native */

#endif /* __cplusplus */

#endif /* CUDA_NATIVE_FP4_TYPES_H_ */

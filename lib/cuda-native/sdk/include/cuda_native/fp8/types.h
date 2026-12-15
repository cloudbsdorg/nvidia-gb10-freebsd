/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/fp8/types.h> - cuda-native SDK (Track #2433).  The names the
 * CUDA Math API gives the 8-bit floating-point formats (the interpretation
 * and saturation enums and the storage types), and the description of each
 * format as data: the widths of its fields, its bias, whether it has an
 * infinity, and the codes at the top of its range.  The formats are the OCP
 * 8-bit floating point formats E4M3 and E5M2 (CUDA Programming Guide, PTX
 * ISA "Floating-point formats"):
 *
 *   e4m3  1 sign, 4 exponent (bias 7), 3 mantissa bits; no infinity; the
 *         only NaN codes are S.1111.111; the largest finite value is 448
 *   e5m2  1 sign, 5 exponent (bias 15), 2 mantissa bits; IEEE-like: the
 *         exponent field 11111 holds the infinities (mantissa 0) and the
 *         NaNs; the largest finite value is 57344
 *
 * The formats, the saturation modes and their codes are the whole contract of
 * the part: soft.h turns a double into a code and a code into a float with
 * them, convert.h picks the PTX instruction, classes.h names the C++ types.
 */
#ifndef CUDA_NATIVE_FP8_TYPES_H_
#define CUDA_NATIVE_FP8_TYPES_H_

#if !defined(__cplusplus)
#error "cuda_fp8.h is C++: compile it as C++ (the types are classes), or keep these types out of C code"
#else

#include "host_defines.h"

/* How a value outside the finite range of the format converts. */
typedef enum __nv_saturation_t {
	__NV_NOSAT,		/* e4m3: NaN; e5m2: infinity */
	__NV_SATFINITE		/* the largest finite value of the sign */
} __nv_saturation_t;

/* The format a code is read in. */
typedef enum __nv_fp8_interpretation_t {
	__NV_E4M3,
	__NV_E5M2
} __nv_fp8_interpretation_t;

/* One code, a pair of codes (the first in the low byte), four codes. */
typedef unsigned char __nv_fp8_storage_t;
typedef unsigned short __nv_fp8x2_storage_t;
typedef unsigned int __nv_fp8x4_storage_t;

namespace cuda_native {
namespace fp8 {

/* The bit layout every code shares: the sign is the top bit. */
enum : unsigned int {
	CODE_BITS = 8,
	SIGN_BIT = 0x80u,
	MAGNITUDE_MASK = 0x7Fu,
	BYTE_MASK = 0xFFu,
	/* The code a NaN input converts to: all magnitude bits set, the sign
	 * clear.  It is a NaN in both formats. */
	CANONICAL_NAN = 0x7Fu
};

/* A lane of a pair or of a quad is one byte; a lane of a half2 is 16 bits. */
enum : unsigned int {
	LANE_BITS = 8,
	HALF_BITS = 16,
	HALF_MASK = 0xFFFFu
};

/* What the code of one format is made of. */
struct format {
	unsigned int exp_bits;		/* width of the exponent field */
	unsigned int man_bits;		/* width of the mantissa field */
	int bias;			/* exponent bias */
	bool has_inf;			/* the top exponent holds infinities */
	unsigned int max_code;		/* the largest finite magnitude code */
	unsigned int top_code;		/* the magnitude of a non-finite result:
					 * the NaN of e4m3, the infinity of e5m2 */
};

/* format_of: the description of an interpretation. */
__host__ __device__ constexpr format format_of(__nv_fp8_interpretation_t i)
{
	return i == __NV_E4M3 ?
	    format{ 4u, 3u, 7, false, 0x7Eu, 0x7Fu } :
	    format{ 5u, 2u, 15, true, 0x7Bu, 0x7Cu };
}

/* The field widths of the binary32 and binary64 formats the soft paths use. */
enum : unsigned int {
	F32_MAN_BITS = 23,
	F32_EXP_MASK = 0xFFu,
	F32_EXP_BIAS = 127,
	F32_SIGN_SHIFT = 31,
	F32_QUIET_NAN = 0x7FC00000u,
	F32_INF = 0x7F800000u,
	F64_MAN_BITS = 52,
	F64_EXP_MASK = 0x7FFu,
	F64_EXP_BIAS = 1023,
	F64_SIGN_SHIFT = 63
};

} /* namespace fp8 */
} /* namespace cuda_native */

#endif /* __cplusplus */

#endif /* CUDA_NATIVE_FP8_TYPES_H_ */

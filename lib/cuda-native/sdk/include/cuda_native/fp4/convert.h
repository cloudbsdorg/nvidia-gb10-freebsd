/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/fp4/convert.h> - cuda-native SDK (Track #2433).  The
 * conversion functions of the CUDA Math API between the 4-bit format E2M1
 * and double, float, half and bfloat16, single and in pairs:
 *
 *   __nv_cvt_double_to_fp4, __nv_cvt_double2_to_fp4x2,
 *   __nv_cvt_float_to_fp4, __nv_cvt_float2_to_fp4x2,
 *   __nv_cvt_halfraw_to_fp4, __nv_cvt_halfraw2_to_fp4x2,
 *   __nv_cvt_bfloat16raw_to_fp4, __nv_cvt_bfloat162raw_to_fp4x2,
 *   __nv_cvt_fp4_to_halfraw, __nv_cvt_fp4x2_to_halfraw2
 *
 * Each takes the interpretation (__NV_E2M1, the only one) and, for the
 * conversions to fp4, a rounding mode.
 *
 * Every function has two paths.  On the architecture-specific targets that
 * have the conversion (sm_100a, sm_101a, sm_103a, sm_110a, sm_120a and
 * sm_121a, compiled with __CUDA_ARCH_FEAT_SMxxx_ALL defined) the
 * device path is the PTX instruction the name says: cvt.rn.satfinite.e2m1x2.f32
 * for round to nearest, and cvt.rn.f16x2.e2m1x2 back.  A single value uses
 * the pair instruction with a zero in the other lane.  PTX has no conversion
 * to e2m1 from half or bfloat16 or in another rounding, so those widen to
 * float first (exactly), or take the software path.  Everywhere else (the
 * host, a plain sm_120) the path is the exact software conversion of soft.h.
 * Both paths give the same code for every finite value; for a NaN the
 * software path gives the largest finite value and the PTX ISA does not say
 * what its instruction gives.
 */
#ifndef CUDA_NATIVE_FP4_CONVERT_H_
#define CUDA_NATIVE_FP4_CONVERT_H_

#include "cuda_fp16.h"
#include "cuda_bf16.h"
#include "vector_types.h"
#include "soft.h"

#if defined(__CUDA_ARCH__) && (defined(__CUDA_ARCH_FEAT_SM100_ALL) || \
    defined(__CUDA_ARCH_FEAT_SM101_ALL) || defined(__CUDA_ARCH_FEAT_SM103_ALL) || \
    defined(__CUDA_ARCH_FEAT_SM110_ALL) || defined(__CUDA_ARCH_FEAT_SM120_ALL) || \
    defined(__CUDA_ARCH_FEAT_SM121_ALL))
#define CUDA_NATIVE_FP4_HW 1
#endif

namespace cuda_native {
namespace fp4 {

/* pack_pair: two codes in one byte, the first in the low nibble. */
__host__ __device__ __forceinline__ unsigned int pack_pair(unsigned int first,
    unsigned int second)
{
	return (first & NIBBLE_MASK) | ((second & NIBBLE_MASK) << NIBBLE_BITS);
}

/* pair_lane: lane 0 is the low nibble of a byte, lane 1 the high one. */
__host__ __device__ __forceinline__ unsigned int pair_lane(unsigned int pair,
    unsigned int lane)
{
	return (pair >> (lane * NIBBLE_BITS)) & NIBBLE_MASK;
}

#if defined(CUDA_NATIVE_FP4_HW)
/* hw_pair_f32: two floats to a pair of codes; PTX puts the first operand in
 * the HIGH nibble, so the second lane of the pair comes first in the call. */
__device__ __forceinline__ unsigned int hw_pair_f32(float first, float second)
{
	unsigned short r;

	asm("{ .reg .b8 t; cvt.rn.satfinite.e2m1x2.f32 t, %1, %2; "
	    "cvt.u16.u8 %0, t; }" : "=h"(r) : "f"(second), "f"(first));
	return r;
}

/* hw_half2_of_pair: a pair of codes to a half2 word. */
__device__ __forceinline__ unsigned int hw_half2_of_pair(unsigned int pair)
{
	unsigned int r;

	asm("{ .reg .b8 t; cvt.u8.u16 t, %1; cvt.rn.f16x2.e2m1x2 %0, t; }" :
	    "=r"(r) : "h"((unsigned short)pair));
	return r;
}
#endif /* CUDA_NATIVE_FP4_HW */

/* pair_of_floats: two floats to a pair of codes, on the path of the build. */
__host__ __device__ __forceinline__ unsigned int pair_of_floats(float first,
    float second, enum cudaRoundMode mode)
{
#if defined(CUDA_NATIVE_FP4_HW)
	/* A NaN goes the software way: the PTX ISA leaves the NaN result of the
	 * instruction open, and the software one is +6 on every path. */
	if (mode == cudaRoundNearest && first == first && second == second)
		return hw_pair_f32(first, second);
#endif
	return pack_pair(encode_double(first, mode), encode_double(second, mode));
}

/* halves_of_pair: a pair of codes to a half2 word. */
__host__ __device__ __forceinline__ unsigned int halves_of_pair(
    unsigned int pair)
{
#if defined(CUDA_NATIVE_FP4_HW)
	return hw_half2_of_pair(pair);
#else
	const __half_raw lo = __float2half(decode_float(pair_lane(pair, 0u)));
	const __half_raw hi = __float2half(decode_float(pair_lane(pair, 1u)));

	return (unsigned int)lo.x | ((unsigned int)hi.x << HALF_BITS);
#endif
}

} /* namespace fp4 */
} /* namespace cuda_native */

/* ---- values, to codes ---------------------------------------------------- */
__host__ __device__ __forceinline__ __nv_fp4_storage_t __nv_cvt_double_to_fp4(
    const double x, const __nv_fp4_interpretation_t,
    const enum cudaRoundMode rounding)
{
	return (__nv_fp4_storage_t)cuda_native::fp4::encode_double(x, rounding);
}

__host__ __device__ __forceinline__ __nv_fp4x2_storage_t
__nv_cvt_double2_to_fp4x2(const double2 x, const __nv_fp4_interpretation_t,
    const enum cudaRoundMode rounding)
{
	using namespace cuda_native::fp4;

	return (__nv_fp4x2_storage_t)pack_pair(encode_double(x.x, rounding),
	    encode_double(x.y, rounding));
}

__host__ __device__ __forceinline__ __nv_fp4x2_storage_t
__nv_cvt_float2_to_fp4x2(const float2 x, const __nv_fp4_interpretation_t,
    const enum cudaRoundMode rounding)
{
	return (__nv_fp4x2_storage_t)cuda_native::fp4::pair_of_floats(x.x, x.y,
	    rounding);
}

__host__ __device__ __forceinline__ __nv_fp4_storage_t __nv_cvt_float_to_fp4(
    const float x, const __nv_fp4_interpretation_t,
    const enum cudaRoundMode rounding)
{
	return (__nv_fp4_storage_t)(cuda_native::fp4::pair_of_floats(x, 0.0f,
	    rounding) & cuda_native::fp4::NIBBLE_MASK);
}

__host__ __device__ __forceinline__ __nv_fp4_storage_t
__nv_cvt_halfraw_to_fp4(const __half_raw x,
    const __nv_fp4_interpretation_t interp, const enum cudaRoundMode rounding)
{
	return __nv_cvt_float_to_fp4(__half2float(__half(x)), interp, rounding);
}

__host__ __device__ __forceinline__ __nv_fp4x2_storage_t
__nv_cvt_halfraw2_to_fp4x2(const __half2_raw x,
    const __nv_fp4_interpretation_t interp, const enum cudaRoundMode rounding)
{
	return __nv_cvt_float2_to_fp4x2(__half22float2(__half2(x)), interp,
	    rounding);
}

__host__ __device__ __forceinline__ __nv_fp4_storage_t
__nv_cvt_bfloat16raw_to_fp4(const __nv_bfloat16_raw x,
    const __nv_fp4_interpretation_t interp, const enum cudaRoundMode rounding)
{
	return __nv_cvt_float_to_fp4(__bfloat162float(__nv_bfloat16(x)), interp,
	    rounding);
}

__host__ __device__ __forceinline__ __nv_fp4x2_storage_t
__nv_cvt_bfloat162raw_to_fp4x2(const __nv_bfloat162_raw x,
    const __nv_fp4_interpretation_t interp, const enum cudaRoundMode rounding)
{
	return __nv_cvt_float2_to_fp4x2(__bfloat1622float2(__nv_bfloat162(x)),
	    interp, rounding);
}

/* ---- codes, to half ------------------------------------------------------ */
__host__ __device__ __forceinline__ __half_raw __nv_cvt_fp4_to_halfraw(
    const __nv_fp4_storage_t x, const __nv_fp4_interpretation_t)
{
	return __half_raw{ (unsigned short)(cuda_native::fp4::halves_of_pair(x) &
	    cuda_native::fp4::HALF_MASK) };
}

__host__ __device__ __forceinline__ __half2_raw __nv_cvt_fp4x2_to_halfraw2(
    const __nv_fp4x2_storage_t x, const __nv_fp4_interpretation_t)
{
	return __half2_raw{ cuda_native::fp4::halves_of_pair(x) };
}

#endif /* CUDA_NATIVE_FP4_CONVERT_H_ */

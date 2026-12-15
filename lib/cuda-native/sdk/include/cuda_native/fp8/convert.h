/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/fp8/convert.h> - cuda-native SDK (Track #2433).  The
 * conversion functions of the CUDA Math API between the 8-bit formats and
 * double, float, half and bfloat16, single and in pairs:
 *
 *   __nv_cvt_double_to_fp8, __nv_cvt_double2_to_fp8x2,
 *   __nv_cvt_float_to_fp8, __nv_cvt_float2_to_fp8x2,
 *   __nv_cvt_halfraw_to_fp8, __nv_cvt_halfraw2_to_fp8x2,
 *   __nv_cvt_bfloat16raw_to_fp8, __nv_cvt_bfloat162raw_to_fp8x2,
 *   __nv_cvt_fp8_to_halfraw, __nv_cvt_fp8x2_to_halfraw2
 *
 * Every function has two paths.  From sm_89 the device path is the PTX
 * conversion the name says, for the saturating mode (PTX converts to the
 * 8-bit formats only with .satfinite): cvt.rn.satfinite.{e4m3x2,e5m2x2}.f32
 * and .f16x2, and cvt.rn.f16x2.{e4m3x2,e5m2x2} back.  A single value uses the
 * pair instruction with a zero in the other lane.  Everywhere else (the host,
 * a device below sm_89, __NV_NOSAT, and double, which no instruction takes)
 * the path is the exact software conversion of soft.h.  A bfloat16 widens to
 * float exactly, so it takes the float path.  Both paths round to nearest,
 * ties to even, and give the same code for every finite value; for a NaN the
 * software path gives the canonical NaN, and the PTX ISA does not say which
 * NaN its instruction produces, so the NaN codes may differ in the payload
 * and the sign.
 */
#ifndef CUDA_NATIVE_FP8_CONVERT_H_
#define CUDA_NATIVE_FP8_CONVERT_H_

#include "cuda_fp16.h"
#include "cuda_bf16.h"
#include "vector_types.h"
#include "soft.h"

/* The first architecture with the 8-bit conversion instructions. */
#define CUDA_NATIVE_FP8_HW_ARCH 890

#if defined(__CUDA_ARCH__) && __CUDA_ARCH__ >= CUDA_NATIVE_FP8_HW_ARCH
#define CUDA_NATIVE_FP8_HW 1
#endif

namespace cuda_native {
namespace fp8 {

/* pack_pair / pair_lane: a pair of codes, the first lane in the low byte. */
__host__ __device__ __forceinline__ unsigned short pack_pair(unsigned int first,
    unsigned int second)
{
	return (unsigned short)((first & BYTE_MASK) |
	    ((second & BYTE_MASK) << LANE_BITS));
}

__host__ __device__ __forceinline__ unsigned int pair_lane(unsigned int pair,
    unsigned int lane)
{
	return (pair >> (lane * LANE_BITS)) & BYTE_MASK;
}

/* half_lane: lane 0 is the low half of a half2 word, lane 1 the high one. */
__host__ __device__ __forceinline__ float half_lane(unsigned int word,
    unsigned int lane)
{
	return __half2float(__half(__half_raw{
	    (unsigned short)((word >> (lane * HALF_BITS)) & HALF_MASK) }));
}

/* half_bits: the bits of the half a code decodes to (exact). */
__host__ __device__ __forceinline__ unsigned int half_bits(float x)
{
	const __half_raw r = __float2half(x);

	return r.x;
}

#if defined(CUDA_NATIVE_FP8_HW)
/* hw_pair_f32: two floats to a pair of codes; PTX puts the first operand in
 * the HIGH byte, so the second lane of the pair comes first in the call. */
__device__ __forceinline__ unsigned short hw_pair_f32(float first, float second,
    __nv_fp8_interpretation_t interp)
{
	unsigned short r;

	if (interp == __NV_E4M3)
		asm("cvt.rn.satfinite.e4m3x2.f32 %0, %1, %2;" : "=h"(r) :
		    "f"(second), "f"(first));
	else
		asm("cvt.rn.satfinite.e5m2x2.f32 %0, %1, %2;" : "=h"(r) :
		    "f"(second), "f"(first));
	return r;
}

/* hw_pair_f16x2: a half2 word to a pair of codes. */
__device__ __forceinline__ unsigned short hw_pair_f16x2(unsigned int word,
    __nv_fp8_interpretation_t interp)
{
	unsigned short r;

	if (interp == __NV_E4M3)
		asm("cvt.rn.satfinite.e4m3x2.f16x2 %0, %1;" : "=h"(r) : "r"(word));
	else
		asm("cvt.rn.satfinite.e5m2x2.f16x2 %0, %1;" : "=h"(r) : "r"(word));
	return r;
}

/* hw_half2_of_pair: a pair of codes to a half2 word. */
__device__ __forceinline__ unsigned int hw_half2_of_pair(unsigned short pair,
    __nv_fp8_interpretation_t interp)
{
	unsigned int r;

	if (interp == __NV_E4M3)
		asm("cvt.rn.f16x2.e4m3x2 %0, %1;" : "=r"(r) : "h"(pair));
	else
		asm("cvt.rn.f16x2.e5m2x2 %0, %1;" : "=r"(r) : "h"(pair));
	return r;
}
#endif /* CUDA_NATIVE_FP8_HW */

/* pair_of_floats: two floats to a pair of codes, on the path of the build. */
__host__ __device__ __forceinline__ unsigned short pair_of_floats(float first,
    float second, __nv_saturation_t sat, __nv_fp8_interpretation_t interp)
{
#if defined(CUDA_NATIVE_FP8_HW)
	if (sat == __NV_SATFINITE)
		return hw_pair_f32(first, second, interp);
#endif
	return pack_pair(encode_double(first, sat, interp),
	    encode_double(second, sat, interp));
}

/* pair_of_halves: a half2 word to a pair of codes. */
__host__ __device__ __forceinline__ unsigned short pair_of_halves(
    unsigned int word, __nv_saturation_t sat, __nv_fp8_interpretation_t interp)
{
#if defined(CUDA_NATIVE_FP8_HW)
	if (sat == __NV_SATFINITE)
		return hw_pair_f16x2(word, interp);
#endif
	return pack_pair(encode_double(half_lane(word, 0u), sat, interp),
	    encode_double(half_lane(word, 1u), sat, interp));
}

/* halves_of_pair: a pair of codes to a half2 word. */
__host__ __device__ __forceinline__ unsigned int halves_of_pair(
    unsigned short pair, __nv_fp8_interpretation_t interp)
{
#if defined(CUDA_NATIVE_FP8_HW)
	return hw_half2_of_pair(pair, interp);
#else
	const unsigned int lo = half_bits(decode_float(pair_lane(pair, 0u),
	    interp));
	const unsigned int hi = half_bits(decode_float(pair_lane(pair, 1u),
	    interp));

	return lo | (hi << HALF_BITS);
#endif
}

} /* namespace fp8 */
} /* namespace cuda_native */

/* ---- one value, to a code ------------------------------------------------ */
__host__ __device__ __forceinline__ __nv_fp8_storage_t __nv_cvt_double_to_fp8(
    const double x, const __nv_saturation_t saturate,
    const __nv_fp8_interpretation_t fp8_interpretation)
{
	return (__nv_fp8_storage_t)cuda_native::fp8::encode_double(x, saturate,
	    fp8_interpretation);
}

__host__ __device__ __forceinline__ __nv_fp8x2_storage_t
__nv_cvt_double2_to_fp8x2(const double2 x, const __nv_saturation_t saturate,
    const __nv_fp8_interpretation_t fp8_interpretation)
{
	using namespace cuda_native::fp8;

	return pack_pair(encode_double(x.x, saturate, fp8_interpretation),
	    encode_double(x.y, saturate, fp8_interpretation));
}

__host__ __device__ __forceinline__ __nv_fp8x2_storage_t
__nv_cvt_float2_to_fp8x2(const float2 x, const __nv_saturation_t saturate,
    const __nv_fp8_interpretation_t fp8_interpretation)
{
	return cuda_native::fp8::pair_of_floats(x.x, x.y, saturate,
	    fp8_interpretation);
}

__host__ __device__ __forceinline__ __nv_fp8_storage_t __nv_cvt_float_to_fp8(
    const float x, const __nv_saturation_t saturate,
    const __nv_fp8_interpretation_t fp8_interpretation)
{
	return (__nv_fp8_storage_t)(cuda_native::fp8::pair_of_floats(x, 0.0f,
	    saturate, fp8_interpretation) & cuda_native::fp8::BYTE_MASK);
}

__host__ __device__ __forceinline__ __nv_fp8x2_storage_t
__nv_cvt_halfraw2_to_fp8x2(const __half2_raw x,
    const __nv_saturation_t saturate,
    const __nv_fp8_interpretation_t fp8_interpretation)
{
	return cuda_native::fp8::pair_of_halves(x.x, saturate,
	    fp8_interpretation);
}

__host__ __device__ __forceinline__ __nv_fp8_storage_t
__nv_cvt_halfraw_to_fp8(const __half_raw x, const __nv_saturation_t saturate,
    const __nv_fp8_interpretation_t fp8_interpretation)
{
	return (__nv_fp8_storage_t)(cuda_native::fp8::pair_of_halves(x.x,
	    saturate, fp8_interpretation) & cuda_native::fp8::BYTE_MASK);
}

__host__ __device__ __forceinline__ __nv_fp8_storage_t
__nv_cvt_bfloat16raw_to_fp8(const __nv_bfloat16_raw x,
    const __nv_saturation_t saturate,
    const __nv_fp8_interpretation_t fp8_interpretation)
{
	return __nv_cvt_float_to_fp8(__bfloat162float(__nv_bfloat16(x)),
	    saturate, fp8_interpretation);
}

__host__ __device__ __forceinline__ __nv_fp8x2_storage_t
__nv_cvt_bfloat162raw_to_fp8x2(const __nv_bfloat162_raw x,
    const __nv_saturation_t saturate,
    const __nv_fp8_interpretation_t fp8_interpretation)
{
	const __nv_bfloat162 pair = __nv_bfloat162(x);

	return __nv_cvt_float2_to_fp8x2(__bfloat1622float2(pair), saturate,
	    fp8_interpretation);
}

/* ---- a code, to half ----------------------------------------------------- */
__host__ __device__ __forceinline__ __half_raw __nv_cvt_fp8_to_halfraw(
    const __nv_fp8_storage_t x,
    const __nv_fp8_interpretation_t fp8_interpretation)
{
	return __half_raw{ (unsigned short)(cuda_native::fp8::halves_of_pair(
	    x, fp8_interpretation) & cuda_native::fp8::HALF_MASK) };
}

__host__ __device__ __forceinline__ __half2_raw __nv_cvt_fp8x2_to_halfraw2(
    const __nv_fp8x2_storage_t x,
    const __nv_fp8_interpretation_t fp8_interpretation)
{
	return __half2_raw{ cuda_native::fp8::halves_of_pair(x,
	    fp8_interpretation) };
}

#endif /* CUDA_NATIVE_FP8_CONVERT_H_ */

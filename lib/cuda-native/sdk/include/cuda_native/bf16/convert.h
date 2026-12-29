/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/bf16/convert.h> - cuda-native SDK.  The
 * conversions between float and __nv_bfloat16 / __nv_bfloat162, under the
 * names the CUDA Math API gives them.
 *
 * Every function has two paths, each compiled into its own half of one
 * translation unit: the device path (under __CUDA_ARCH__) is inline PTX, the
 * instruction the name says; the host path works on the bit patterns of
 * soft.h.  The two give the same bits for every finite value, for the zeros
 * and for the infinities.  For a NaN the host path keeps the sign and the
 * top seven bits of the payload, with the quiet bit set; the PTX ISA says
 * that the NaN of cvt.f32.bf16 is unspecified, so the payloads of the two
 * paths may differ.
 *
 * The pair functions are the shared ones of cuda_native/base16.h, invoked
 * with this family's types and names; this part does not repeat them.
 */
#ifndef CUDA_NATIVE_BF16_CONVERT_H_
#define CUDA_NATIVE_BF16_CONVERT_H_

#include "soft.h"
#include "types.h"
#include "vector_types.h"

/* Bit reinterpretation preserves even signalling NaN payloads. */
__host__ __device__ __forceinline__ unsigned short
__bfloat16_as_ushort(__nv_bfloat16 value)
{
	return value.__x;
}

__host__ __device__ __forceinline__ __nv_bfloat16
__ushort_as_bfloat16(unsigned short bits)
{
	return __nv_bfloat16(__nv_bfloat16_raw{ bits });
}

namespace cuda_native {
namespace bf16 {

/* bfloat16_of_float: the host path of one float to one bfloat16. */
__host__ __device__ __forceinline__ __nv_bfloat16 bfloat16_of_float(float a,
    enum fp16::round_mode mode)
{
	return __nv_bfloat16(__nv_bfloat16_raw{
		f32_bits_to_bf16(fp16::bits_of_float(a), mode) });
}

/* float_of_bfloat16: the host path of one bfloat16 to one float. */
__host__ __device__ __forceinline__ float float_of_bfloat16(
    __nv_bfloat16 a)
{
	return fp16::float_of_bits(bf16_bits_to_f32(a.__x));
}

/* cvt_rn_f32_bf16: one float to one bfloat16, round to nearest even. */
__host__ __device__ __forceinline__ __nv_bfloat16 cvt_rn_f32_bf16(float a)
{
#if defined(__CUDA_ARCH__) && __CUDA_ARCH__ >= 800
	__nv_bfloat16_raw r;

	asm("cvt.rn.bf16.f32 %0, %1;" : "=h"(r.x) : "f"(a));
	return __nv_bfloat16(r);
#else
	return bfloat16_of_float(a, fp16::ROUND_NEAREST_EVEN);
#endif
}

/* cvt_bf16_f32: one bfloat16 to one float, which is exact. */
__host__ __device__ __forceinline__ float cvt_bf16_f32(__nv_bfloat16 a)
{
#if defined(__CUDA_ARCH__) && __CUDA_ARCH__ >= 800
	float r;

	asm("cvt.f32.bf16 %0, %1;" : "=f"(r) : "h"(a.__x));
	return r;
#else
	return float_of_bfloat16(a);
#endif
}

/* cvt_rz_f32_bf16: one float to one bfloat16, toward zero. */
__host__ __device__ __forceinline__ __nv_bfloat16 cvt_rz_f32_bf16(float a)
{
#if defined(__CUDA_ARCH__) && __CUDA_ARCH__ >= 800
	__nv_bfloat16_raw r;

	asm("cvt.rz.bf16.f32 %0, %1;" : "=h"(r.x) : "f"(a));
	return __nv_bfloat16(r);
#else
	return bfloat16_of_float(a, fp16::ROUND_ZERO);
#endif
}

/*
 * cvt_rd_f32_bf16 and cvt_ru_f32_bf16: one float to one bfloat16 toward
 * minus and toward plus infinity.  PTX has no such form for bfloat16 (its
 * .frnd2 set is .rn and .rz only), so both paths round on the bits.
 */
__host__ __device__ __forceinline__ __nv_bfloat16 cvt_rd_f32_bf16(float a)
{
#if defined(__CUDA_ARCH__)
	unsigned int u;

	asm("mov.b32 %0, %1;" : "=r"(u) : "f"(a));
	return __nv_bfloat16(__nv_bfloat16_raw{
		f32_bits_to_bf16(u, fp16::ROUND_DOWN) });
#else
	return bfloat16_of_float(a, fp16::ROUND_DOWN);
#endif
}

__host__ __device__ __forceinline__ __nv_bfloat16 cvt_ru_f32_bf16(float a)
{
#if defined(__CUDA_ARCH__)
	unsigned int u;

	asm("mov.b32 %0, %1;" : "=r"(u) : "f"(a));
	return __nv_bfloat16(__nv_bfloat16_raw{
		f32_bits_to_bf16(u, fp16::ROUND_UP) });
#else
	return bfloat16_of_float(a, fp16::ROUND_UP);
#endif
}

/*
 * cvt_rn_f32x2_bf16x2: two floats to one packed pair, lo in the low 16 bits
 * and hi in the high 16.  PTX takes the operand of the high half first.
 */
__host__ __device__ __forceinline__ unsigned int cvt_rn_f32x2_bf16x2(
    float lo, float hi)
{
#if defined(__CUDA_ARCH__) && __CUDA_ARCH__ >= 800
	unsigned int r;

	asm("cvt.rn.bf16x2.f32 %0, %1, %2;" : "=r"(r) : "f"(hi), "f"(lo));
	return r;
#else
	return (unsigned int)bfloat16_of_float(lo,
	    fp16::ROUND_NEAREST_EVEN).__x |
	    ((unsigned int)bfloat16_of_float(hi,
	         fp16::ROUND_NEAREST_EVEN).__x << 16);
#endif
}

/* cvt_f64_bf16: one double to one bfloat16, in one rounding step. */
__host__ __device__ __forceinline__ __nv_bfloat16 cvt_f64_bf16(double d)
{
#if defined(__CUDA_ARCH__) && __CUDA_ARCH__ >= 900
	__nv_bfloat16_raw r;

	asm("cvt.rn.bf16.f64 %0, %1;" : "=h"(r.x) : "d"(d));
	return __nv_bfloat16(r);
#else
	return __nv_bfloat16(__nv_bfloat16_raw{
		f64_bits_to_bf16(fp16::bits_of_double(d),
		    fp16::ROUND_NEAREST_EVEN) });
#endif
}

/* cvt_s64_bf16 / cvt_u64_bf16: one integer to one bfloat16, one rounding. */
__host__ __device__ __forceinline__ __nv_bfloat16 cvt_s64_bf16(long long v)
{
#if defined(__CUDA_ARCH__) && __CUDA_ARCH__ >= 900
	__nv_bfloat16_raw r;

	asm("cvt.rn.bf16.s64 %0, %1;" : "=h"(r.x) : "l"(v));
	return __nv_bfloat16(r);
#else
	return __nv_bfloat16(__nv_bfloat16_raw{
		s64_to_bf16(v, fp16::ROUND_NEAREST_EVEN) });
#endif
}

__host__ __device__ __forceinline__ __nv_bfloat16 cvt_u64_bf16(
    unsigned long long v)
{
#if defined(__CUDA_ARCH__) && __CUDA_ARCH__ >= 900
	__nv_bfloat16_raw r;

	asm("cvt.rn.bf16.u64 %0, %1;" : "=h"(r.x) : "l"(v));
	return __nv_bfloat16(r);
#else
	return __nv_bfloat16(__nv_bfloat16_raw{
		u64_to_bf16(v, 0u, fp16::ROUND_NEAREST_EVEN) });
#endif
}

} /* namespace bf16 */
} /* namespace cuda_native */

/* ---- float to bfloat16, and back ----------------------------------------- */
__host__ __device__ __forceinline__ __nv_bfloat16 __float2bfloat16(float a)
{
	return cuda_native::bf16::cvt_rn_f32_bf16(a);
}

__host__ __device__ __forceinline__ __nv_bfloat16 __float2bfloat16_rn(float a)
{
	return cuda_native::bf16::cvt_rn_f32_bf16(a);
}

__host__ __device__ __forceinline__ __nv_bfloat16 __float2bfloat16_rz(float a)
{
	return cuda_native::bf16::cvt_rz_f32_bf16(a);
}

__host__ __device__ __forceinline__ __nv_bfloat16 __float2bfloat16_rd(float a)
{
	return cuda_native::bf16::cvt_rd_f32_bf16(a);
}

__host__ __device__ __forceinline__ __nv_bfloat16 __float2bfloat16_ru(float a)
{
	return cuda_native::bf16::cvt_ru_f32_bf16(a);
}

__host__ __device__ __forceinline__ float __bfloat162float(__nv_bfloat16 a)
{
	return cuda_native::bf16::cvt_bf16_f32(a);
}

/* ---- the halves of a pair ------------------------------------------------ */
CUDA_NATIVE_PAIR_API(__nv_bfloat16, __nv_bfloat162,
    __floats2bfloat162_rn, __float22bfloat162_rn, __halves2bfloat162,
    __bfloat162bfloat162, __low2bfloat16, __high2bfloat16,
    __bfloat1622float2, __lows2bfloat162, __highs2bfloat162,
    cuda_native::bf16::cvt_rn_f32x2_bf16x2, __bfloat162float)

__host__ __device__ __forceinline__ __nv_bfloat162 __float2bfloat162_rn(float value)
{
	return __floats2bfloat162_rn(value, value);
}

/* ---- the conversions the type itself offers ------------------------------ */
#if !defined(__CUDA_NO_BFLOAT16_CONVERSIONS__)
CUDA_NATIVE_CONVERSION_CTORS(__nv_bfloat16, __float2bfloat16,
    cuda_native::bf16::cvt_f64_bf16, cuda_native::bf16::cvt_s64_bf16,
    cuda_native::bf16::cvt_u64_bf16, __bfloat162float)
#endif /* !__CUDA_NO_BFLOAT16_CONVERSIONS__ */

#endif /* CUDA_NATIVE_BF16_CONVERT_H_ */

/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/fp16/convert.h> - cuda-native SDK.  The
 * conversions between float and __half / __half2, under the names the CUDA
 * Math API gives them.
 *
 * Every function has two paths, each compiled into its own half of one
 * translation unit: the device path (under __CUDA_ARCH__) is inline PTX, the
 * instruction the name says; the host path works on the bit patterns of
 * soft.h.  The two give the same bits for every finite value, for the zeros
 * and for the infinities.  For a NaN the host path keeps the sign and as
 * much of the payload as binary16 holds, with the quiet bit set, as IEEE 754
 * asks of a conversion; the PTX ISA does not say what cvt.f32.f16 and
 * cvt.rn.f16.f32 make of a NaN, so the payloads of the two paths may differ.
 *
 * Rounding: __float2half and __float2half_rn round to nearest even (cvt.rn),
 * __float2half_rz toward zero (cvt.rz), __float2half_rd toward minus infinity
 * (cvt.rm) and __float2half_ru toward plus infinity (cvt.rp).  A magnitude
 * too large for binary16 becomes an infinity when the rounding carries it
 * there and the largest finite value when the rounding cuts it off.
 *
 * The pair functions are the shared ones of cuda_native/base16.h, invoked
 * with this family's types and names; this part does not repeat them.
 */
#ifndef CUDA_NATIVE_FP16_CONVERT_H_
#define CUDA_NATIVE_FP16_CONVERT_H_

#include "soft.h"
#include "vector_types.h"

/* Bit reinterpretation preserves even signalling NaN payloads. */
__host__ __device__ __forceinline__ unsigned short
__half_as_ushort(__half value)
{
	return value.__x;
}

__host__ __device__ __forceinline__ __half
__ushort_as_half(unsigned short bits)
{
	return __half(__half_raw{ bits });
}

namespace cuda_native {
namespace fp16 {

/* half_of_float: the host path of one float to one half, in the mode given. */
inline __half half_of_float(float a, enum round_mode mode)
{
	return __half(__half_raw{ f32_bits_to_f16(bits_of_float(a), mode) });
}

/* float_of_half: the host path of one half to one float. */
inline float float_of_half(__half a)
{
	return float_of_bits(f16_bits_to_f32(a.__x));
}

/* cvt_f32_f16: one float to one half, with the PTX rounding of the mode. */
__host__ __device__ __forceinline__ __half cvt_f32_f16(float a,
    enum round_mode mode)
{
#if defined(__CUDA_ARCH__)
	__half_raw r;

	switch (mode) {
	case ROUND_NEAREST_EVEN:
		asm("cvt.rn.f16.f32 %0, %1;" : "=h"(r.x) : "f"(a));
		break;
	case ROUND_ZERO:
		asm("cvt.rz.f16.f32 %0, %1;" : "=h"(r.x) : "f"(a));
		break;
	case ROUND_DOWN:
		asm("cvt.rm.f16.f32 %0, %1;" : "=h"(r.x) : "f"(a));
		break;
	case ROUND_UP:
		asm("cvt.rp.f16.f32 %0, %1;" : "=h"(r.x) : "f"(a));
		break;
	}
	return __half(r);
#else
	return half_of_float(a, mode);
#endif
}

/*
 * cvt_f16_f32: one half to one float, which is exact.  PTX leaves the NaN of
 * cvt.f32.f16 unspecified.
 */
__host__ __device__ __forceinline__ float cvt_f16_f32(__half a)
{
#if defined(__CUDA_ARCH__)
	float r;

	asm("cvt.f32.f16 %0, %1;" : "=f"(r) : "h"(a.__x));
	return r;
#else
	return float_of_half(a);
#endif
}

/*
 * cvt_rn_f32x2_f16x2: two floats to one packed pair, lo in the low 16 bits
 * and hi in the high 16.  PTX takes the operand of the high half first, and
 * has the pair form for .rn and .rz only.
 */
__host__ __device__ __forceinline__ unsigned int cvt_rn_f32x2_f16x2(float lo,
    float hi)
{
#if defined(__CUDA_ARCH__)
	unsigned int r;

	asm("cvt.rn.f16x2.f32 %0, %1, %2;" : "=r"(r) : "f"(hi), "f"(lo));
	return r;
#else
	return (unsigned int)half_of_float(lo, ROUND_NEAREST_EVEN).__x |
	    ((unsigned int)half_of_float(hi, ROUND_NEAREST_EVEN).__x << 16);
#endif
}



/* cvt_f64_f16: one double to one half, in one rounding step. */
__host__ __device__ __forceinline__ __half cvt_f64_f16(double d)
{
#if defined(__CUDA_ARCH__)
	__half_raw r;

	asm("cvt.rn.f16.f64 %0, %1;" : "=h"(r.x) : "d"(d));
	return __half(r);
#else
	return __half(__half_raw{
		f64_bits_to_f16(bits_of_double(d), ROUND_NEAREST_EVEN) });
#endif
}

/* cvt_s64_f16 / cvt_u64_f16: one integer to one half, in one rounding step. */
__host__ __device__ __forceinline__ __half cvt_s64_f16(long long v)
{
#if defined(__CUDA_ARCH__)
	__half_raw r;

	asm("cvt.rn.f16.s64 %0, %1;" : "=h"(r.x) : "l"(v));
	return __half(r);
#else
	return __half(__half_raw{ s64_to_f16(v, ROUND_NEAREST_EVEN) });
#endif
}

__host__ __device__ __forceinline__ __half cvt_u64_f16(unsigned long long v)
{
#if defined(__CUDA_ARCH__)
	__half_raw r;

	asm("cvt.rn.f16.u64 %0, %1;" : "=h"(r.x) : "l"(v));
	return __half(r);
#else
	return __half(__half_raw{ u64_to_f16(v, 0u, ROUND_NEAREST_EVEN) });
#endif
}

} /* namespace fp16 */
} /* namespace cuda_native */

/* ---- float to half, and back --------------------------------------------- */
__host__ __device__ __forceinline__ __half __float2half(float a)
{
	using namespace cuda_native::fp16;

	return cvt_f32_f16(a, ROUND_NEAREST_EVEN);
}

__host__ __device__ __forceinline__ __half __float2half_rn(float a)
{
	using namespace cuda_native::fp16;

	return cvt_f32_f16(a, ROUND_NEAREST_EVEN);
}

__host__ __device__ __forceinline__ __half __float2half_rz(float a)
{
	using namespace cuda_native::fp16;

	return cvt_f32_f16(a, ROUND_ZERO);
}

__host__ __device__ __forceinline__ __half __float2half_rd(float a)
{
	using namespace cuda_native::fp16;

	return cvt_f32_f16(a, ROUND_DOWN);
}

__host__ __device__ __forceinline__ __half __float2half_ru(float a)
{
	using namespace cuda_native::fp16;

	return cvt_f32_f16(a, ROUND_UP);
}

__host__ __device__ __forceinline__ float __half2float(__half a)
{
	return cuda_native::fp16::cvt_f16_f32(a);
}

/* ---- the halves of a pair ------------------------------------------------ */
CUDA_NATIVE_PAIR_API(__half, __half2,
    __floats2half2_rn, __float22half2_rn, __halves2half2, __half2half2,
    __low2half, __high2half, __half22float2, __lows2half2, __highs2half2,
    cuda_native::fp16::cvt_rn_f32x2_f16x2, __half2float)

__host__ __device__ __forceinline__ __half2 __float2half2_rn(float value)
{
	return __floats2half2_rn(value, value);
}

/* make_half2: the pair of x (low lane) and y (high lane), the same as
 * __halves2half2.  A float or an int argument converts by the half
 * constructors, so the call takes what a __half takes. */
__host__ __device__ __forceinline__ __half2 make_half2(__half x, __half y)
{
	return __halves2half2(x, y);
}

/* ---- the conversions the type itself offers ------------------------------ */
#if !defined(__CUDA_NO_HALF_CONVERSIONS__)
CUDA_NATIVE_CONVERSION_CTORS(__half, __float2half,
    cuda_native::fp16::cvt_f64_f16, cuda_native::fp16::cvt_s64_f16,
    cuda_native::fp16::cvt_u64_f16, __half2float)
#endif /* !__CUDA_NO_HALF_CONVERSIONS__ */

#endif /* CUDA_NATIVE_FP16_CONVERT_H_ */

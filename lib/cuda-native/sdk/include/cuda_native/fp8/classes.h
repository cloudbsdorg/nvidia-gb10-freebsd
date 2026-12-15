/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/fp8/classes.h> - cuda-native SDK (Track #2433).  The C++
 * types of the CUDA Math API for the 8-bit formats:
 *
 *   __nv_fp8_e4m3    __nv_fp8x2_e4m3    __nv_fp8x4_e4m3
 *   __nv_fp8_e5m2    __nv_fp8x2_e5m2    __nv_fp8x4_e5m2
 *
 * A scalar is one byte (the public member __x holds the code), an x2 two
 * bytes and an x4 four, the first lane in the lowest byte.  They are
 * trivially copyable and trivially constructible, so they may be kernel
 * parameters, elements of __shared__ arrays and the target of a cast from a
 * pointer to the bytes.  Construction converts with round to nearest even
 * and __NV_SATFINITE (an overflow gives the largest finite value).  The
 * scalars convert to float, to __half_raw and to bool (nonzero or NaN); the
 * x2 convert to __half2 and float2, the x4 to float4.  The constructors take
 * __half, __nv_bfloat16, float, double and the integer types; a 64-bit
 * integer converts through double.
 *
 * The three classes of one format share their code in templates keyed by the
 * format, so that the two formats cannot drift apart.
 */
#ifndef CUDA_NATIVE_FP8_CLASSES_H_
#define CUDA_NATIVE_FP8_CLASSES_H_

#include "convert.h"

namespace cuda_native {
namespace fp8 {

/* The format tags: the interpretation of the class that names them. */
struct e4m3_tag {
	static constexpr __nv_fp8_interpretation_t interp = __NV_E4M3;
};
struct e5m2_tag {
	static constexpr __nv_fp8_interpretation_t interp = __NV_E5M2;
};

/* scalar<Tag>: one code. */
template <class Tag> struct scalar {
	__nv_fp8_storage_t __x;

	scalar() = default;
	__host__ __device__ scalar(const __half f)
	    : __x(__nv_cvt_halfraw_to_fp8(f, __NV_SATFINITE, Tag::interp)) {}
	__host__ __device__ scalar(const __nv_bfloat16 f)
	    : __x(__nv_cvt_bfloat16raw_to_fp8(f, __NV_SATFINITE, Tag::interp)) {}
	__host__ __device__ scalar(const float f)
	    : __x(__nv_cvt_float_to_fp8(f, __NV_SATFINITE, Tag::interp)) {}
	__host__ __device__ scalar(const double f)
	    : __x(__nv_cvt_double_to_fp8(f, __NV_SATFINITE, Tag::interp)) {}
	__host__ __device__ scalar(const short v) : scalar((double)v) {}
	__host__ __device__ scalar(const unsigned short v) : scalar((double)v) {}
	__host__ __device__ scalar(const int v) : scalar((double)v) {}
	__host__ __device__ scalar(const unsigned int v) : scalar((double)v) {}
	__host__ __device__ scalar(const long v) : scalar((double)v) {}
	__host__ __device__ scalar(const unsigned long v) : scalar((double)v) {}
	__host__ __device__ scalar(const long long v) : scalar((double)v) {}
	__host__ __device__ scalar(const unsigned long long v)
	    : scalar((double)v) {}

	__host__ __device__ operator __half_raw() const
	{
		return __nv_cvt_fp8_to_halfraw(__x, Tag::interp);
	}
	__host__ __device__ operator float() const
	{
		return __half2float(__half(__nv_cvt_fp8_to_halfraw(__x,
		    Tag::interp)));
	}
	__host__ __device__ explicit operator bool() const
	{
		/* Zero is the two codes with no magnitude; NaN is true. */
		return (__x & MAGNITUDE_MASK) != 0u;
	}
};

/* scalar2<Tag>: two codes, the first in the low byte. */
template <class Tag> struct scalar2 {
	__nv_fp8x2_storage_t __x;

	scalar2() = default;
	__host__ __device__ scalar2(const __half2 f)
	    : __x(__nv_cvt_halfraw2_to_fp8x2(f, __NV_SATFINITE, Tag::interp)) {}
	__host__ __device__ scalar2(const __nv_bfloat162 f)
	    : __x(__nv_cvt_bfloat162raw_to_fp8x2(f, __NV_SATFINITE,
	    Tag::interp)) {}
	__host__ __device__ scalar2(const float2 f)
	    : __x(__nv_cvt_float2_to_fp8x2(f, __NV_SATFINITE, Tag::interp)) {}
	__host__ __device__ scalar2(const double2 f)
	    : __x(__nv_cvt_double2_to_fp8x2(f, __NV_SATFINITE, Tag::interp)) {}

	__host__ __device__ operator __half2() const
	{
		return __half2(__nv_cvt_fp8x2_to_halfraw2(__x, Tag::interp));
	}
	__host__ __device__ operator float2() const
	{
		return __half22float2(__half2(__nv_cvt_fp8x2_to_halfraw2(__x,
		    Tag::interp)));
	}
};

/* scalar4<Tag>: four codes, the first in the lowest byte. */
template <class Tag> struct scalar4 {
	__nv_fp8x4_storage_t __x;

	scalar4() = default;
	__host__ __device__ scalar4(const __half2 low2, const __half2 high2)
	    : __x(__nv_cvt_halfraw2_to_fp8x2(low2, __NV_SATFINITE, Tag::interp) |
	    ((__nv_fp8x4_storage_t)__nv_cvt_halfraw2_to_fp8x2(high2,
	    __NV_SATFINITE, Tag::interp) << HALF_BITS)) {}
	__host__ __device__ scalar4(const __nv_bfloat162 low2,
	    const __nv_bfloat162 high2)
	    : __x(__nv_cvt_bfloat162raw_to_fp8x2(low2, __NV_SATFINITE,
	    Tag::interp) | ((__nv_fp8x4_storage_t)__nv_cvt_bfloat162raw_to_fp8x2(
	    high2, __NV_SATFINITE, Tag::interp) << HALF_BITS)) {}
	__host__ __device__ scalar4(const float4 f)
	    : __x(__nv_cvt_float2_to_fp8x2(float2{ f.x, f.y }, __NV_SATFINITE,
	    Tag::interp) | ((__nv_fp8x4_storage_t)__nv_cvt_float2_to_fp8x2(
	    float2{ f.z, f.w }, __NV_SATFINITE, Tag::interp) <<
	    HALF_BITS)) {}
	__host__ __device__ scalar4(const double4 f)
	    : __x(__nv_cvt_double2_to_fp8x2(double2{ f.x, f.y }, __NV_SATFINITE,
	    Tag::interp) | ((__nv_fp8x4_storage_t)__nv_cvt_double2_to_fp8x2(
	    double2{ f.z, f.w }, __NV_SATFINITE, Tag::interp) <<
	    HALF_BITS)) {}

	__host__ __device__ operator float4() const
	{
		const float2 lo = __half22float2(__half2(
		    __nv_cvt_fp8x2_to_halfraw2(
		    (__nv_fp8x2_storage_t)(__x & HALF_MASK), Tag::interp)));
		const float2 hi = __half22float2(__half2(
		    __nv_cvt_fp8x2_to_halfraw2(
		    (__nv_fp8x2_storage_t)(__x >> HALF_BITS), Tag::interp)));

		return float4{ lo.x, lo.y, hi.x, hi.y };
	}
};

} /* namespace fp8 */
} /* namespace cuda_native */

/* ---- the named types ------------------------------------------------------ */
struct __nv_fp8_e4m3 : cuda_native::fp8::scalar<cuda_native::fp8::e4m3_tag> {
	using scalar::scalar;
};
struct __nv_fp8x2_e4m3 : cuda_native::fp8::scalar2<cuda_native::fp8::e4m3_tag> {
	using scalar2::scalar2;
};
struct __nv_fp8x4_e4m3 : cuda_native::fp8::scalar4<cuda_native::fp8::e4m3_tag> {
	using scalar4::scalar4;
};
struct __nv_fp8_e5m2 : cuda_native::fp8::scalar<cuda_native::fp8::e5m2_tag> {
	using scalar::scalar;
};
struct __nv_fp8x2_e5m2 : cuda_native::fp8::scalar2<cuda_native::fp8::e5m2_tag> {
	using scalar2::scalar2;
};
struct __nv_fp8x4_e5m2 : cuda_native::fp8::scalar4<cuda_native::fp8::e5m2_tag> {
	using scalar4::scalar4;
};

#endif /* CUDA_NATIVE_FP8_CLASSES_H_ */

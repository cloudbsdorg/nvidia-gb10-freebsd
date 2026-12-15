/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/fp4/classes.h> - cuda-native SDK (Track #2433).  The C++
 * types of the CUDA Math API for the 4-bit format:
 *
 *   __nv_fp4_e2m1    __nv_fp4x2_e2m1    __nv_fp4x4_e2m1
 *
 * A scalar is one byte holding a nibble (the public member __x holds the
 * code in the low four bits), an x2 one byte holding two nibbles and an x4
 * two bytes holding four, the first lane in the lowest nibble.  They are
 * trivially copyable and trivially constructible, so they may be kernel
 * parameters, elements of __shared__ arrays and the target of a cast from a
 * pointer to the bytes.  Construction converts with round to nearest even and
 * saturates (a value beyond 6 gives 6).  The scalar converts to float, to
 * __half_raw and to bool (nonzero); the x2 converts to __half2 and float2, the
 * x4 to float4.  The constructors take __half, __nv_bfloat16, float, double
 * and the integer types; a 64-bit integer converts through double.
 */
#ifndef CUDA_NATIVE_FP4_CLASSES_H_
#define CUDA_NATIVE_FP4_CLASSES_H_

#include "convert.h"
#include "cuda_native/int_ctors.h"

/* __nv_fp4_e2m1: one code. */
struct __nv_fp4_e2m1 {
	__nv_fp4_storage_t __x;

	__nv_fp4_e2m1() = default;
	__host__ __device__ __nv_fp4_e2m1(const __half f)
	    : __x(__nv_cvt_halfraw_to_fp4(f, __NV_E2M1, cudaRoundNearest)) {}
	__host__ __device__ __nv_fp4_e2m1(const __nv_bfloat16 f)
	    : __x(__nv_cvt_bfloat16raw_to_fp4(f, __NV_E2M1, cudaRoundNearest)) {}
	__host__ __device__ __nv_fp4_e2m1(const float f)
	    : __x(__nv_cvt_float_to_fp4(f, __NV_E2M1, cudaRoundNearest)) {}
	__host__ __device__ __nv_fp4_e2m1(const double f)
	    : __x(__nv_cvt_double_to_fp4(f, __NV_E2M1, cudaRoundNearest)) {}
	CUDA_NATIVE_INTEGER_CTORS(__nv_fp4_e2m1)

	__host__ __device__ operator __half_raw() const
	{
		return __nv_cvt_fp4_to_halfraw(__x, __NV_E2M1);
	}
	__host__ __device__ operator float() const
	{
		return __half2float(__half(__nv_cvt_fp4_to_halfraw(__x,
		    __NV_E2M1)));
	}
	__host__ __device__ explicit operator bool() const
	{
		return (__x & cuda_native::fp4::MAGNITUDE_MASK) != 0u;
	}
};

/* __nv_fp4x2_e2m1: two codes, the first in the low nibble. */
struct __nv_fp4x2_e2m1 {
	__nv_fp4x2_storage_t __x;

	__nv_fp4x2_e2m1() = default;
	__host__ __device__ __nv_fp4x2_e2m1(const __half2 f)
	    : __x(__nv_cvt_halfraw2_to_fp4x2(f, __NV_E2M1, cudaRoundNearest)) {}
	__host__ __device__ __nv_fp4x2_e2m1(const __nv_bfloat162 f)
	    : __x(__nv_cvt_bfloat162raw_to_fp4x2(f, __NV_E2M1,
	    cudaRoundNearest)) {}
	__host__ __device__ __nv_fp4x2_e2m1(const float2 f)
	    : __x(__nv_cvt_float2_to_fp4x2(f, __NV_E2M1, cudaRoundNearest)) {}
	__host__ __device__ __nv_fp4x2_e2m1(const double2 f)
	    : __x(__nv_cvt_double2_to_fp4x2(f, __NV_E2M1, cudaRoundNearest)) {}

	__host__ __device__ operator __half2() const
	{
		return __half2(__nv_cvt_fp4x2_to_halfraw2(__x, __NV_E2M1));
	}
	__host__ __device__ operator float2() const
	{
		return __half22float2(__half2(__nv_cvt_fp4x2_to_halfraw2(__x,
		    __NV_E2M1)));
	}
};

/* __nv_fp4x4_e2m1: four codes, the first in the lowest nibble. */
struct __nv_fp4x4_e2m1 {
	__nv_fp4x4_storage_t __x;

	__nv_fp4x4_e2m1() = default;
	__host__ __device__ __nv_fp4x4_e2m1(const __half2 low2, const __half2 high2)
	    : __x((__nv_fp4x4_storage_t)(__nv_cvt_halfraw2_to_fp4x2(low2,
	    __NV_E2M1, cudaRoundNearest) | ((__nv_fp4x4_storage_t)
	    __nv_cvt_halfraw2_to_fp4x2(high2, __NV_E2M1, cudaRoundNearest) <<
	    cuda_native::fp4::BYTE_BITS))) {}
	__host__ __device__ __nv_fp4x4_e2m1(const __nv_bfloat162 low2,
	    const __nv_bfloat162 high2)
	    : __x((__nv_fp4x4_storage_t)(__nv_cvt_bfloat162raw_to_fp4x2(low2,
	    __NV_E2M1, cudaRoundNearest) | ((__nv_fp4x4_storage_t)
	    __nv_cvt_bfloat162raw_to_fp4x2(high2, __NV_E2M1, cudaRoundNearest) <<
	    cuda_native::fp4::BYTE_BITS))) {}
	__host__ __device__ __nv_fp4x4_e2m1(const float4 f)
	    : __x((__nv_fp4x4_storage_t)(__nv_cvt_float2_to_fp4x2(float2{ f.x, f.y },
	    __NV_E2M1, cudaRoundNearest) | ((__nv_fp4x4_storage_t)
	    __nv_cvt_float2_to_fp4x2(float2{ f.z, f.w }, __NV_E2M1,
	    cudaRoundNearest) << cuda_native::fp4::BYTE_BITS))) {}
	__host__ __device__ __nv_fp4x4_e2m1(const double4 f)
	    : __x((__nv_fp4x4_storage_t)(__nv_cvt_double2_to_fp4x2(
	    double2{ f.x, f.y }, __NV_E2M1, cudaRoundNearest) |
	    ((__nv_fp4x4_storage_t)__nv_cvt_double2_to_fp4x2(double2{ f.z, f.w },
	    __NV_E2M1, cudaRoundNearest) << cuda_native::fp4::BYTE_BITS))) {}

	__host__ __device__ operator float4() const
	{
		const float2 lo = __half22float2(__half2(__nv_cvt_fp4x2_to_halfraw2(
		    (__nv_fp4x2_storage_t)(__x & cuda_native::fp4::BYTE_MASK), __NV_E2M1)));
		const float2 hi = __half22float2(__half2(__nv_cvt_fp4x2_to_halfraw2(
		    (__nv_fp4x2_storage_t)(__x >> cuda_native::fp4::BYTE_BITS),
		    __NV_E2M1)));

		return float4{ lo.x, lo.y, hi.x, hi.y };
	}
};

#endif /* CUDA_NATIVE_FP4_CLASSES_H_ */

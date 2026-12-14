/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/arith16.h> - cuda-native SDK (Track #2433).  The arithmetic
 * API every 16-bit family publishes, written once so that the two families
 * cannot drift apart.  A family names its types and defines the overloaded
 * helpers (add, sub, mul, fma, div, neg, abs and their saturating forms, for
 * its scalar and for its pair), then invokes the macro with its namespace.
 *
 * The names are the CUDA Math API's: __hadd[2], __hadd[2]_rn, __hadd[2]_sat,
 * __hsub[2], __hsub[2]_rn, __hsub[2]_sat, __hmul[2], __hmul[2]_rn,
 * __hmul[2]_sat, __hfma[2], __hfma[2]_rn, __hfma[2]_sat, __hdiv, __h2div,
 * __hneg[2] and __habs[2].  The plain forms are the round-to-nearest-even
 * ones, as the Math API has them, and the _rn spellings are the same
 * operation.
 *
 * The saturating forms clamp to [0.0, 1.0] and flush a NaN result to +0.0,
 * as the Math API documents.
 */
#ifndef CUDA_NATIVE_ARITH16_H_
#define CUDA_NATIVE_ARITH16_H_

/*
 * CUDA_NATIVE_ARITH_API(NS, SCALAR, PAIR): the arithmetic functions of one
 * family.  NS is the family namespace (cuda_native::fp16 or
 * cuda_native::bf16), SCALAR its scalar type and PAIR its pair type.  NS
 * provides, overloaded for SCALAR and PAIR: add, add_sat, sub, sub_sat, mul,
 * mul_sat, fma, fma_sat, div, neg and abs.
 */
#define CUDA_NATIVE_ARITH_API(NS, SCALAR, PAIR) \
	__host__ __device__ __forceinline__ SCALAR __hadd(SCALAR a, SCALAR b) \
	{ \
		return NS::add(a, b); \
	} \
	__host__ __device__ __forceinline__ SCALAR __hadd_rn(SCALAR a, SCALAR b) \
	{ \
		return NS::add(a, b); \
	} \
	__host__ __device__ __forceinline__ SCALAR __hadd_sat(SCALAR a, SCALAR b) \
	{ \
		return NS::add_sat(a, b); \
	} \
	__host__ __device__ __forceinline__ SCALAR __hsub(SCALAR a, SCALAR b) \
	{ \
		return NS::sub(a, b); \
	} \
	__host__ __device__ __forceinline__ SCALAR __hsub_rn(SCALAR a, SCALAR b) \
	{ \
		return NS::sub(a, b); \
	} \
	__host__ __device__ __forceinline__ SCALAR __hsub_sat(SCALAR a, SCALAR b) \
	{ \
		return NS::sub_sat(a, b); \
	} \
	__host__ __device__ __forceinline__ SCALAR __hmul(SCALAR a, SCALAR b) \
	{ \
		return NS::mul(a, b); \
	} \
	__host__ __device__ __forceinline__ SCALAR __hmul_rn(SCALAR a, SCALAR b) \
	{ \
		return NS::mul(a, b); \
	} \
	__host__ __device__ __forceinline__ SCALAR __hmul_sat(SCALAR a, SCALAR b) \
	{ \
		return NS::mul_sat(a, b); \
	} \
	__host__ __device__ __forceinline__ SCALAR __hfma(SCALAR a, SCALAR b, \
	    SCALAR c) \
	{ \
		return NS::fma(a, b, c); \
	} \
	__host__ __device__ __forceinline__ SCALAR __hfma_rn(SCALAR a, SCALAR b, \
	    SCALAR c) \
	{ \
		return NS::fma(a, b, c); \
	} \
	__host__ __device__ __forceinline__ SCALAR __hfma_sat(SCALAR a, SCALAR b, \
	    SCALAR c) \
	{ \
		return NS::fma_sat(a, b, c); \
	} \
	__host__ __device__ __forceinline__ SCALAR __hdiv(SCALAR a, SCALAR b) \
	{ \
		return NS::div(a, b); \
	} \
	__host__ __device__ __forceinline__ SCALAR __hneg(SCALAR a) \
	{ \
		return NS::neg(a); \
	} \
	__host__ __device__ __forceinline__ SCALAR __habs(SCALAR a) \
	{ \
		return NS::abs(a); \
	} \
	__host__ __device__ __forceinline__ PAIR __hadd2(PAIR a, PAIR b) \
	{ \
		return NS::add(a, b); \
	} \
	__host__ __device__ __forceinline__ PAIR __hadd2_rn(PAIR a, PAIR b) \
	{ \
		return NS::add(a, b); \
	} \
	__host__ __device__ __forceinline__ PAIR __hadd2_sat(PAIR a, PAIR b) \
	{ \
		return NS::add_sat(a, b); \
	} \
	__host__ __device__ __forceinline__ PAIR __hsub2(PAIR a, PAIR b) \
	{ \
		return NS::sub(a, b); \
	} \
	__host__ __device__ __forceinline__ PAIR __hsub2_rn(PAIR a, PAIR b) \
	{ \
		return NS::sub(a, b); \
	} \
	__host__ __device__ __forceinline__ PAIR __hsub2_sat(PAIR a, PAIR b) \
	{ \
		return NS::sub_sat(a, b); \
	} \
	__host__ __device__ __forceinline__ PAIR __hmul2(PAIR a, PAIR b) \
	{ \
		return NS::mul(a, b); \
	} \
	__host__ __device__ __forceinline__ PAIR __hmul2_rn(PAIR a, PAIR b) \
	{ \
		return NS::mul(a, b); \
	} \
	__host__ __device__ __forceinline__ PAIR __hmul2_sat(PAIR a, PAIR b) \
	{ \
		return NS::mul_sat(a, b); \
	} \
	__host__ __device__ __forceinline__ PAIR __hfma2(PAIR a, PAIR b, PAIR c) \
	{ \
		return NS::fma(a, b, c); \
	} \
	__host__ __device__ __forceinline__ PAIR __hfma2_rn(PAIR a, PAIR b, \
	    PAIR c) \
	{ \
		return NS::fma(a, b, c); \
	} \
	__host__ __device__ __forceinline__ PAIR __hfma2_sat(PAIR a, PAIR b, \
	    PAIR c) \
	{ \
		return NS::fma_sat(a, b, c); \
	} \
	__host__ __device__ __forceinline__ PAIR __h2div(PAIR a, PAIR b) \
	{ \
		return NS::div(a, b); \
	} \
	__host__ __device__ __forceinline__ PAIR __hneg2(PAIR a) \
	{ \
		return NS::neg(a); \
	} \
	__host__ __device__ __forceinline__ PAIR __habs2(PAIR a) \
	{ \
		return NS::abs(a); \
	}

#endif /* CUDA_NATIVE_ARITH16_H_ */

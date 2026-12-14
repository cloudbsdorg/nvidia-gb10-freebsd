/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/sat16.h> - cuda-native SDK (Track #2433).  The saturating
 * machinery every 16-bit family's arithmetic shares, written once so that
 * the two families cannot drift apart: the clamp to [0.0, 1.0] on the
 * binary32 path, and the binary32 saturating add/sub/mul/fma that a format
 * whose PTX has no .sat forms (bfloat16) uses on the device too.
 *
 * The clamp flushes a NaN result to +0.0 and a result at or below 0.0 to
 * +0.0, as the CUDA Math API documents.  A family invokes these inside its
 * namespace, after its types and its conversions are known.
 */
#ifndef CUDA_NATIVE_SAT16_H_
#define CUDA_NATIVE_SAT16_H_

/*
 * CUDA_NATIVE_ARITH_HOST_SAT(SCALAR, PAIR, F2S, SAT_ONE): the saturating
 * clamp on the binary32 path, and the two helpers that build a scalar and a
 * pair from it.  SAT_ONE is the encoding of 1.0 in the family.
 */
#define CUDA_NATIVE_ARITH_HOST_SAT(SCALAR, PAIR, F2S, SAT_ONE) \
	__host__ __device__ __forceinline__ unsigned short sat_bits(float f) \
	{ \
		if (f != f || f <= 0.0f) \
			return 0x0000u; \
		if (f >= 1.0f) \
			return SAT_ONE; \
		return F2S(f).__x; \
	} \
	__host__ __device__ __forceinline__ SCALAR sat_host(float f) \
	{ \
		return SCALAR(SCALAR::raw_type{ sat_bits(f) }); \
	} \
	__host__ __device__ __forceinline__ PAIR sat_pair_host(float lo, \
	    float hi) \
	{ \
		return PAIR(PAIR::raw_type{ (unsigned int)sat_bits(lo) | \
		    ((unsigned int)sat_bits(hi) << 16) }); \
	}

/*
 * CUDA_NATIVE_ARITH_SAT_ADDSUB_FLOAT(SCALAR, PAIR, TOFLOAT): the saturating
 * add/sub/mul of a format whose PTX has no .sat forms (bfloat16), in
 * binary32.  sat_host and sat_pair_host come from
 * CUDA_NATIVE_ARITH_HOST_SAT, which the family invokes first.
 */
#define CUDA_NATIVE_ARITH_SAT_ADDSUB_FLOAT(SCALAR, PAIR, TOFLOAT) \
	__device__ __forceinline__ SCALAR add_sat(SCALAR a, SCALAR b) \
	{ \
		return sat_host(TOFLOAT(a) + TOFLOAT(b)); \
	} \
	__device__ __forceinline__ SCALAR sub_sat(SCALAR a, SCALAR b) \
	{ \
		return sat_host(TOFLOAT(a) - TOFLOAT(b)); \
	} \
	__device__ __forceinline__ SCALAR mul_sat(SCALAR a, SCALAR b) \
	{ \
		return sat_host(TOFLOAT(a) * TOFLOAT(b)); \
	} \
	__device__ __forceinline__ PAIR add_sat(PAIR a, PAIR b) \
	{ \
		return sat_pair_host(TOFLOAT(low(a)) + TOFLOAT(low(b)), \
		    TOFLOAT(high(a)) + TOFLOAT(high(b))); \
	} \
	__device__ __forceinline__ PAIR sub_sat(PAIR a, PAIR b) \
	{ \
		return sat_pair_host(TOFLOAT(low(a)) - TOFLOAT(low(b)), \
		    TOFLOAT(high(a)) - TOFLOAT(high(b))); \
	} \
	__device__ __forceinline__ PAIR mul_sat(PAIR a, PAIR b) \
	{ \
		return sat_pair_host(TOFLOAT(low(a)) * TOFLOAT(low(b)), \
		    TOFLOAT(high(a)) * TOFLOAT(high(b))); \
	}

/*
 * CUDA_NATIVE_ARITH_SAT_FMA_FLOAT(SCALAR, PAIR, TOFLOAT): the saturating
 * fused multiply-add of a format whose PTX has no .sat form (bfloat16), in
 * binary32.
 */
#define CUDA_NATIVE_ARITH_SAT_FMA_FLOAT(SCALAR, PAIR, TOFLOAT) \
	__device__ __forceinline__ SCALAR fma_sat(SCALAR a, SCALAR b, \
	    SCALAR addend) \
	{ \
		return sat_host(__builtin_fmaf(TOFLOAT(a), TOFLOAT(b), \
		    TOFLOAT(addend))); \
	} \
	__device__ __forceinline__ PAIR fma_sat(PAIR a, PAIR b, PAIR addend) \
	{ \
		return sat_pair_host(__builtin_fmaf(TOFLOAT(low(a)), \
		    TOFLOAT(low(b)), TOFLOAT(low(addend))), \
		    __builtin_fmaf(TOFLOAT(high(a)), TOFLOAT(high(b)), \
		    TOFLOAT(high(addend)))); \
	}

#endif /* CUDA_NATIVE_SAT16_H_ */

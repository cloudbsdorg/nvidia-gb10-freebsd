/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/compare_helpers16.h> - cuda-native SDK (Track #2433).  The
 * helpers of a 16-bit family's comparison part, written once so that the two
 * families cannot drift apart: the NaN and infinity tests, the one
 * instruction of a scalar comparison, the pair mask, and the max/min
 * functions of the device and of the host.  A family invokes these inside
 * its namespace, with its types and the instruction suffix of its format.
 */
#ifndef CUDA_NATIVE_COMPARE_HELPERS16_H_
#define CUDA_NATIVE_COMPARE_HELPERS16_H_

/*
 * CUDA_NATIVE_IS_INF(SCALAR, INF_BITS): -1 for -infinity, 1 for +infinity
 * and 0 otherwise.
 */
#define CUDA_NATIVE_IS_INF(SCALAR, INF_BITS) \
	__host__ __device__ __forceinline__ int is_inf(SCALAR a) \
	{ \
		unsigned short m = (unsigned short)(a.__x & 0x7FFFu); \
		if (m != INF_BITS) \
			return 0; \
		return (a.__x & 0x8000u) ? -1 : 1; \
	}

/*
 * CUDA_NATIVE_IS_NAN_DEVICE(SCALAR, SUFFIX) and
 * CUDA_NATIVE_IS_NAN_HOST(SCALAR, INF_BITS): the NaN test of each path.
 * SUFFIX is the PTX type of the family (f16 or bf16) and INF_BITS the
 * encoding of infinity.
 */
#define CUDA_NATIVE_IS_NAN_DEVICE(SCALAR, SUFFIX) \
	__device__ __forceinline__ bool is_nan(SCALAR a) \
	{ \
		unsigned short r; \
		asm("set.nan." SUFFIX "." SUFFIX " %0, %1, %1;" : "=h"(r) \
		    : "h"(a.__x)); \
		return r != 0; \
	}

#define CUDA_NATIVE_IS_NAN_HOST(SCALAR, INF_BITS) \
	__host__ __device__ __forceinline__ bool is_nan(SCALAR a) \
	{ \
		return (a.__x & 0x7FFFu) > INF_BITS; \
	}

/*
 * CUDA_NATIVE_CMP_DEVICE(SCALAR, NAME, INSTR) and
 * CUDA_NATIVE_CMP_HOST(SCALAR, NAME, EXPR): one scalar comparison, the
 * device instruction and the host expression over the binary32 values.
 */
#define CUDA_NATIVE_CMP_DEVICE(SCALAR, NAME, INSTR) \
	__device__ __forceinline__ bool NAME(SCALAR a, SCALAR b) \
	{ \
		unsigned short r; \
		asm(INSTR " %0, %1, %2;" : "=h"(r) : "h"(a.__x), \
		    "h"(b.__x)); \
		return r != 0; \
	}

#define CUDA_NATIVE_CMP_HOST(SCALAR, NAME, EXPR) \
	__host__ __device__ __forceinline__ bool NAME(SCALAR a, SCALAR b) \
	{ \
		return EXPR; \
	}

/*
 * CUDA_NATIVE_MASK_DEVICE(PAIR, NAME, INSTR) and
 * CUDA_NATIVE_MASK_HOST(PAIR, NAME, SCALAR_HELPER): the 16-bit-per-lane mask
 * of one pair comparison, 0xFFFF for true and 0x0000 for false.
 */
#define CUDA_NATIVE_MASK_DEVICE(PAIR, NAME, INSTR) \
	__device__ __forceinline__ unsigned int NAME(PAIR a, PAIR b) \
	{ \
		unsigned int r; \
		asm(INSTR " %0, %1, %2;" : "=r"(r) : "r"(packed(a)), \
		    "r"(packed(b))); \
		return r; \
	}

#define CUDA_NATIVE_MASK_HOST(PAIR, NAME, SCALAR_HELPER) \
	__host__ __device__ __forceinline__ unsigned int NAME(PAIR a, PAIR b) \
	{ \
		unsigned int r = 0; \
		if (SCALAR_HELPER(low(a), low(b))) \
			r |= 0xFFFFu; \
		if (SCALAR_HELPER(high(a), high(b))) \
			r |= 0xFFFF0000u; \
		return r; \
	}

/*
 * CUDA_NATIVE_IS_NAN_MASK(PAIR): the per-lane NaN mask, 0xFFFF for a NaN and
 * 0x0000 otherwise.  It calls the is_nan of the pass it is compiled in.
 */
#define CUDA_NATIVE_IS_NAN_MASK(PAIR) \
	__host__ __device__ __forceinline__ unsigned int is_nan_mask(PAIR a) \
	{ \
		unsigned int r = 0; \
		if (is_nan(low(a))) \
			r |= 0xFFFFu; \
		if (is_nan(high(a))) \
			r |= 0xFFFF0000u; \
		return r; \
	}

/*
 * CUDA_NATIVE_MAXMIN_DEVICE(SCALAR, RAW, PAIR, PRAW, SUFFIX, CANONICAL_NAN):
 * the max/min functions of the device path.  max/min.f16[x2] and
 * max/min.bf16[x2] return the other operand when one is a NaN; the _nan
 * forms test with is_nan and return the canonical NaN.
 */
#define CUDA_NATIVE_MAXMIN_DEVICE(SCALAR, RAW, PAIR, PRAW, SUFFIX, \
    CANONICAL_NAN) \
	__device__ __forceinline__ SCALAR max(SCALAR a, SCALAR b) \
	{ \
		RAW r; \
		asm("max." SUFFIX " %0, %1, %2;" : "=h"(r.x) : "h"(a.__x), \
		    "h"(b.__x)); \
		return SCALAR(r); \
	} \
	__device__ __forceinline__ SCALAR max_nan(SCALAR a, SCALAR b) \
	{ \
		if (is_nan(a) || is_nan(b)) \
			return SCALAR(RAW{ CANONICAL_NAN }); \
		return max(a, b); \
	} \
	__device__ __forceinline__ SCALAR min(SCALAR a, SCALAR b) \
	{ \
		RAW r; \
		asm("min." SUFFIX " %0, %1, %2;" : "=h"(r.x) : "h"(a.__x), \
		    "h"(b.__x)); \
		return SCALAR(r); \
	} \
	__device__ __forceinline__ SCALAR min_nan(SCALAR a, SCALAR b) \
	{ \
		if (is_nan(a) || is_nan(b)) \
			return SCALAR(RAW{ CANONICAL_NAN }); \
		return min(a, b); \
	} \
	__device__ __forceinline__ PAIR max(PAIR a, PAIR b) \
	{ \
		PRAW r; \
		asm("max." SUFFIX "x2 %0, %1, %2;" : "=r"(r.x) \
		    : "r"(packed(a)), "r"(packed(b))); \
		return PAIR(r); \
	} \
	__device__ __forceinline__ PAIR max_nan(PAIR a, PAIR b) \
	{ \
		return make(max_nan(low(a), low(b)), max_nan(high(a), \
		    high(b))); \
	} \
	__device__ __forceinline__ PAIR min(PAIR a, PAIR b) \
	{ \
		PRAW r; \
		asm("min." SUFFIX "x2 %0, %1, %2;" : "=r"(r.x) \
		    : "r"(packed(a)), "r"(packed(b))); \
		return PAIR(r); \
	} \
	__device__ __forceinline__ PAIR min_nan(PAIR a, PAIR b) \
	{ \
		return make(min_nan(low(a), low(b)), min_nan(high(a), \
		    high(b))); \
	}

/*
 * CUDA_NATIVE_MAXMIN_HOST(SCALAR, PAIR, CANONICAL_NAN, TOFLOAT): the same
 * functions on the binary32 path.  TOFLOAT is the family's scalar-to-float
 * conversion.  When the two values are equal and are signed zeros, max
 * returns +0 unless both are -0, and min returns -0 unless both are +0; the
 * device max/min instructions have the same rule, so the two paths agree.
 */
#define CUDA_NATIVE_MAXMIN_HOST(SCALAR, PAIR, CANONICAL_NAN, TOFLOAT) \
	__host__ __device__ __forceinline__ SCALAR max(SCALAR a, SCALAR b) \
	{ \
		if (is_nan(a) && is_nan(b)) \
			return SCALAR(SCALAR::raw_type{ CANONICAL_NAN }); \
		if (is_nan(a)) \
			return b; \
		if (is_nan(b)) \
			return a; \
		if (TOFLOAT(a) > TOFLOAT(b)) \
			return a; \
		if (TOFLOAT(a) < TOFLOAT(b)) \
			return b; \
		return (a.__x == 0x8000u) ? b : a; \
	} \
	__host__ __device__ __forceinline__ SCALAR max_nan(SCALAR a, SCALAR b) \
	{ \
		if (is_nan(a) || is_nan(b)) \
			return SCALAR(SCALAR::raw_type{ CANONICAL_NAN }); \
		if (TOFLOAT(a) > TOFLOAT(b)) \
			return a; \
		if (TOFLOAT(a) < TOFLOAT(b)) \
			return b; \
		return (a.__x == 0x8000u) ? b : a; \
	} \
	__host__ __device__ __forceinline__ SCALAR min(SCALAR a, SCALAR b) \
	{ \
		if (is_nan(a) && is_nan(b)) \
			return SCALAR(SCALAR::raw_type{ CANONICAL_NAN }); \
		if (is_nan(a)) \
			return b; \
		if (is_nan(b)) \
			return a; \
		if (TOFLOAT(a) < TOFLOAT(b)) \
			return a; \
		if (TOFLOAT(a) > TOFLOAT(b)) \
			return b; \
		return (a.__x == 0x0000u) ? b : a; \
	} \
	__host__ __device__ __forceinline__ SCALAR min_nan(SCALAR a, SCALAR b) \
	{ \
		if (is_nan(a) || is_nan(b)) \
			return SCALAR(SCALAR::raw_type{ CANONICAL_NAN }); \
		if (TOFLOAT(a) < TOFLOAT(b)) \
			return a; \
		if (TOFLOAT(a) > TOFLOAT(b)) \
			return b; \
		return (a.__x == 0x0000u) ? b : a; \
	} \
	__host__ __device__ __forceinline__ PAIR max(PAIR a, PAIR b) \
	{ \
		return make(max(low(a), low(b)), max(high(a), high(b))); \
	} \
	__host__ __device__ __forceinline__ PAIR max_nan(PAIR a, PAIR b) \
	{ \
		return make(max_nan(low(a), low(b)), max_nan(high(a), \
		    high(b))); \
	} \
	__host__ __device__ __forceinline__ PAIR min(PAIR a, PAIR b) \
	{ \
		return make(min(low(a), low(b)), min(high(a), high(b))); \
	} \
	__host__ __device__ __forceinline__ PAIR min_nan(PAIR a, PAIR b) \
	{ \
		return make(min_nan(low(a), low(b)), min_nan(high(a), \
		    high(b))); \
	}


/*
 * CUDA_NATIVE_COMPARE_DEVICE(SCALAR, RAW, PAIR, PRAW, SUFFIX,
 * CANONICAL_NAN): the whole device block of one family, built from the
 * macros above.  SUFFIX is the PTX type (f16 or bf16).
 */
#define CUDA_NATIVE_COMPARE_DEVICE(SCALAR, RAW, PAIR, PRAW, SUFFIX, \
    CANONICAL_NAN) \
	CUDA_NATIVE_IS_NAN_DEVICE(SCALAR, SUFFIX) \
	CUDA_NATIVE_CMP_DEVICE(SCALAR, cmp_eq, "set.eq." SUFFIX "." SUFFIX) \
	CUDA_NATIVE_CMP_DEVICE(SCALAR, cmp_ne, "set.ne." SUFFIX "." SUFFIX) \
	CUDA_NATIVE_CMP_DEVICE(SCALAR, cmp_lt, "set.lt." SUFFIX "." SUFFIX) \
	CUDA_NATIVE_CMP_DEVICE(SCALAR, cmp_le, "set.le." SUFFIX "." SUFFIX) \
	CUDA_NATIVE_CMP_DEVICE(SCALAR, cmp_gt, "set.gt." SUFFIX "." SUFFIX) \
	CUDA_NATIVE_CMP_DEVICE(SCALAR, cmp_ge, "set.ge." SUFFIX "." SUFFIX) \
	CUDA_NATIVE_CMP_DEVICE(SCALAR, cmp_equ, "set.equ." SUFFIX "." SUFFIX) \
	CUDA_NATIVE_CMP_DEVICE(SCALAR, cmp_neu, "set.neu." SUFFIX "." SUFFIX) \
	CUDA_NATIVE_CMP_DEVICE(SCALAR, cmp_ltu, "set.ltu." SUFFIX "." SUFFIX) \
	CUDA_NATIVE_CMP_DEVICE(SCALAR, cmp_leu, "set.leu." SUFFIX "." SUFFIX) \
	CUDA_NATIVE_CMP_DEVICE(SCALAR, cmp_gtu, "set.gtu." SUFFIX "." SUFFIX) \
	CUDA_NATIVE_CMP_DEVICE(SCALAR, cmp_geu, "set.geu." SUFFIX "." SUFFIX) \
	CUDA_NATIVE_MASK_DEVICE(PAIR, cmp_mask_eq, "set.eq.u32." SUFFIX "x2") \
	CUDA_NATIVE_MASK_DEVICE(PAIR, cmp_mask_ne, "set.ne.u32." SUFFIX "x2") \
	CUDA_NATIVE_MASK_DEVICE(PAIR, cmp_mask_lt, "set.lt.u32." SUFFIX "x2") \
	CUDA_NATIVE_MASK_DEVICE(PAIR, cmp_mask_le, "set.le.u32." SUFFIX "x2") \
	CUDA_NATIVE_MASK_DEVICE(PAIR, cmp_mask_gt, "set.gt.u32." SUFFIX "x2") \
	CUDA_NATIVE_MASK_DEVICE(PAIR, cmp_mask_ge, "set.ge.u32." SUFFIX "x2") \
	CUDA_NATIVE_MASK_DEVICE(PAIR, cmp_mask_equ, "set.equ.u32." SUFFIX "x2") \
	CUDA_NATIVE_MASK_DEVICE(PAIR, cmp_mask_neu, "set.neu.u32." SUFFIX "x2") \
	CUDA_NATIVE_MASK_DEVICE(PAIR, cmp_mask_ltu, "set.ltu.u32." SUFFIX "x2") \
	CUDA_NATIVE_MASK_DEVICE(PAIR, cmp_mask_leu, "set.leu.u32." SUFFIX "x2") \
	CUDA_NATIVE_MASK_DEVICE(PAIR, cmp_mask_gtu, "set.gtu.u32." SUFFIX "x2") \
	CUDA_NATIVE_MASK_DEVICE(PAIR, cmp_mask_geu, "set.geu.u32." SUFFIX "x2")

/*
 * CUDA_NATIVE_COMPARE_HOST(SCALAR, PAIR, TOFLOAT, INF_BITS,
 * CANONICAL_NAN): the whole binary32 block of one family, built from the
 * macros above.  TOFLOAT is the family's scalar-to-float conversion.
 */
#define CUDA_NATIVE_COMPARE_HOST(SCALAR, PAIR, TOFLOAT, INF_BITS, \
    CANONICAL_NAN) \
	CUDA_NATIVE_IS_NAN_HOST(SCALAR, INF_BITS) \
	CUDA_NATIVE_CMP_HOST(SCALAR, cmp_eq, TOFLOAT(a) == TOFLOAT(b)) \
	CUDA_NATIVE_CMP_HOST(SCALAR, cmp_ne, !is_nan(a) && !is_nan(b) && \
	    TOFLOAT(a) != TOFLOAT(b)) \
	CUDA_NATIVE_CMP_HOST(SCALAR, cmp_lt, TOFLOAT(a) < TOFLOAT(b)) \
	CUDA_NATIVE_CMP_HOST(SCALAR, cmp_le, TOFLOAT(a) <= TOFLOAT(b)) \
	CUDA_NATIVE_CMP_HOST(SCALAR, cmp_gt, TOFLOAT(a) > TOFLOAT(b)) \
	CUDA_NATIVE_CMP_HOST(SCALAR, cmp_ge, TOFLOAT(a) >= TOFLOAT(b)) \
	CUDA_NATIVE_CMP_HOST(SCALAR, cmp_equ, TOFLOAT(a) == TOFLOAT(b) || \
	    is_nan(a) || is_nan(b)) \
	CUDA_NATIVE_CMP_HOST(SCALAR, cmp_neu, TOFLOAT(a) != TOFLOAT(b) || \
	    is_nan(a) || is_nan(b)) \
	CUDA_NATIVE_CMP_HOST(SCALAR, cmp_ltu, TOFLOAT(a) < TOFLOAT(b) || \
	    is_nan(a) || is_nan(b)) \
	CUDA_NATIVE_CMP_HOST(SCALAR, cmp_leu, TOFLOAT(a) <= TOFLOAT(b) || \
	    is_nan(a) || is_nan(b)) \
	CUDA_NATIVE_CMP_HOST(SCALAR, cmp_gtu, TOFLOAT(a) > TOFLOAT(b) || \
	    is_nan(a) || is_nan(b)) \
	CUDA_NATIVE_CMP_HOST(SCALAR, cmp_geu, TOFLOAT(a) >= TOFLOAT(b) || \
	    is_nan(a) || is_nan(b)) \
	CUDA_NATIVE_MASK_HOST(PAIR, cmp_mask_eq, cmp_eq) \
	CUDA_NATIVE_MASK_HOST(PAIR, cmp_mask_ne, cmp_ne) \
	CUDA_NATIVE_MASK_HOST(PAIR, cmp_mask_lt, cmp_lt) \
	CUDA_NATIVE_MASK_HOST(PAIR, cmp_mask_le, cmp_le) \
	CUDA_NATIVE_MASK_HOST(PAIR, cmp_mask_gt, cmp_gt) \
	CUDA_NATIVE_MASK_HOST(PAIR, cmp_mask_ge, cmp_ge) \
	CUDA_NATIVE_MASK_HOST(PAIR, cmp_mask_equ, cmp_equ) \
	CUDA_NATIVE_MASK_HOST(PAIR, cmp_mask_neu, cmp_neu) \
	CUDA_NATIVE_MASK_HOST(PAIR, cmp_mask_ltu, cmp_ltu) \
	CUDA_NATIVE_MASK_HOST(PAIR, cmp_mask_leu, cmp_leu) \
	CUDA_NATIVE_MASK_HOST(PAIR, cmp_mask_gtu, cmp_gtu) \
	CUDA_NATIVE_MASK_HOST(PAIR, cmp_mask_geu, cmp_geu)

#endif /* CUDA_NATIVE_COMPARE_HELPERS16_H_ */

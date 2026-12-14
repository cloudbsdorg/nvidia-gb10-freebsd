/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/compare16.h> - cuda-native SDK (Track #2433).  The comparison,
 * NaN and infinity tests and the max/min functions every 16-bit family
 * publishes, written once so that the two families cannot drift apart.
 *
 * The ordered forms (__heq, __hne, __hlt, __hle, __hgt, __hge and their pair
 * forms) are false when either operand is a NaN.  The unordered forms
 * (__hequ, __hneu, __hltu, __hleu, __hgtu, __hgeu and their pair forms) are
 * true when either operand is a NaN.  The pair comparison functions write
 * 1.0 for true and 0.0 for false in each lane; the _mask forms write 0xFFFF
 * for true and 0x0000 for false in each lane; the bool pair forms
 * (__hbeq2, ...) are true only when both lanes are true.  __hmax and __hmin
 * return the other operand when one is a NaN and the canonical NaN when both
 * are; the _nan forms return the canonical NaN when either is a NaN.  All of
 * this is the CUDA Math API's documented behaviour.
 *
 * A family names its types and defines the helpers (cmp_eq, cmp_ne, ... for
 * the scalar and cmp_mask_eq, ... for the pair, isnan, isnan_mask, isinf,
 * max, max_nan, min, min_nan for both), then invokes the macro with its
 * namespace, its types and the packed encoding of 1.0 in its pair type.
 */
#ifndef CUDA_NATIVE_COMPARE16_H_
#define CUDA_NATIVE_COMPARE16_H_

/*
 * CUDA_NATIVE_COMPARE_API(NS, SCALAR, PAIR, PAIR_ONE): the comparison and
 * max/min functions of one family.  NS is the family namespace, SCALAR its
 * scalar type, PAIR its pair type, and PAIR_ONE the 32-bit word whose two
 * halves are the encoding of 1.0 in the family.
 */
#define CUDA_NATIVE_COMPARE_API(NS, SCALAR, PAIR, PAIR_ONE) \
	__host__ __device__ __forceinline__ bool __heq(SCALAR a, SCALAR b) \
	{ \
		return NS::cmp_eq(a, b); \
	} \
	__host__ __device__ __forceinline__ bool __hne(SCALAR a, SCALAR b) \
	{ \
		return NS::cmp_ne(a, b); \
	} \
	__host__ __device__ __forceinline__ bool __hlt(SCALAR a, SCALAR b) \
	{ \
		return NS::cmp_lt(a, b); \
	} \
	__host__ __device__ __forceinline__ bool __hle(SCALAR a, SCALAR b) \
	{ \
		return NS::cmp_le(a, b); \
	} \
	__host__ __device__ __forceinline__ bool __hgt(SCALAR a, SCALAR b) \
	{ \
		return NS::cmp_gt(a, b); \
	} \
	__host__ __device__ __forceinline__ bool __hge(SCALAR a, SCALAR b) \
	{ \
		return NS::cmp_ge(a, b); \
	} \
	__host__ __device__ __forceinline__ bool __hequ(SCALAR a, SCALAR b) \
	{ \
		return NS::cmp_equ(a, b); \
	} \
	__host__ __device__ __forceinline__ bool __hneu(SCALAR a, SCALAR b) \
	{ \
		return NS::cmp_neu(a, b); \
	} \
	__host__ __device__ __forceinline__ bool __hltu(SCALAR a, SCALAR b) \
	{ \
		return NS::cmp_ltu(a, b); \
	} \
	__host__ __device__ __forceinline__ bool __hleu(SCALAR a, SCALAR b) \
	{ \
		return NS::cmp_leu(a, b); \
	} \
	__host__ __device__ __forceinline__ bool __hgtu(SCALAR a, SCALAR b) \
	{ \
		return NS::cmp_gtu(a, b); \
	} \
	__host__ __device__ __forceinline__ bool __hgeu(SCALAR a, SCALAR b) \
	{ \
		return NS::cmp_geu(a, b); \
	} \
	__host__ __device__ __forceinline__ bool __hisnan(SCALAR a) \
	{ \
		return NS::is_nan(a); \
	} \
	__host__ __device__ __forceinline__ int __hisinf(SCALAR a) \
	{ \
		return NS::is_inf(a); \
	} \
	__host__ __device__ __forceinline__ PAIR __heq2(PAIR a, PAIR b) \
	{ \
		return PAIR(PAIR::raw_type{ NS::cmp_mask_eq(a, b) & PAIR_ONE }); \
	} \
	__host__ __device__ __forceinline__ PAIR __hne2(PAIR a, PAIR b) \
	{ \
		return PAIR(PAIR::raw_type{ NS::cmp_mask_ne(a, b) & PAIR_ONE }); \
	} \
	__host__ __device__ __forceinline__ PAIR __hlt2(PAIR a, PAIR b) \
	{ \
		return PAIR(PAIR::raw_type{ NS::cmp_mask_lt(a, b) & PAIR_ONE }); \
	} \
	__host__ __device__ __forceinline__ PAIR __hle2(PAIR a, PAIR b) \
	{ \
		return PAIR(PAIR::raw_type{ NS::cmp_mask_le(a, b) & PAIR_ONE }); \
	} \
	__host__ __device__ __forceinline__ PAIR __hgt2(PAIR a, PAIR b) \
	{ \
		return PAIR(PAIR::raw_type{ NS::cmp_mask_gt(a, b) & PAIR_ONE }); \
	} \
	__host__ __device__ __forceinline__ PAIR __hge2(PAIR a, PAIR b) \
	{ \
		return PAIR(PAIR::raw_type{ NS::cmp_mask_ge(a, b) & PAIR_ONE }); \
	} \
	__host__ __device__ __forceinline__ PAIR __hequ2(PAIR a, PAIR b) \
	{ \
		return PAIR(PAIR::raw_type{ NS::cmp_mask_equ(a, b) & PAIR_ONE }); \
	} \
	__host__ __device__ __forceinline__ PAIR __hneu2(PAIR a, PAIR b) \
	{ \
		return PAIR(PAIR::raw_type{ NS::cmp_mask_neu(a, b) & PAIR_ONE }); \
	} \
	__host__ __device__ __forceinline__ PAIR __hltu2(PAIR a, PAIR b) \
	{ \
		return PAIR(PAIR::raw_type{ NS::cmp_mask_ltu(a, b) & PAIR_ONE }); \
	} \
	__host__ __device__ __forceinline__ PAIR __hleu2(PAIR a, PAIR b) \
	{ \
		return PAIR(PAIR::raw_type{ NS::cmp_mask_leu(a, b) & PAIR_ONE }); \
	} \
	__host__ __device__ __forceinline__ PAIR __hgtu2(PAIR a, PAIR b) \
	{ \
		return PAIR(PAIR::raw_type{ NS::cmp_mask_gtu(a, b) & PAIR_ONE }); \
	} \
	__host__ __device__ __forceinline__ PAIR __hgeu2(PAIR a, PAIR b) \
	{ \
		return PAIR(PAIR::raw_type{ NS::cmp_mask_geu(a, b) & PAIR_ONE }); \
	} \
	__host__ __device__ __forceinline__ unsigned int __heq2_mask(PAIR a, \
	    PAIR b) \
	{ \
		return NS::cmp_mask_eq(a, b); \
	} \
	__host__ __device__ __forceinline__ unsigned int __hne2_mask(PAIR a, \
	    PAIR b) \
	{ \
		return NS::cmp_mask_ne(a, b); \
	} \
	__host__ __device__ __forceinline__ unsigned int __hlt2_mask(PAIR a, \
	    PAIR b) \
	{ \
		return NS::cmp_mask_lt(a, b); \
	} \
	__host__ __device__ __forceinline__ unsigned int __hle2_mask(PAIR a, \
	    PAIR b) \
	{ \
		return NS::cmp_mask_le(a, b); \
	} \
	__host__ __device__ __forceinline__ unsigned int __hgt2_mask(PAIR a, \
	    PAIR b) \
	{ \
		return NS::cmp_mask_gt(a, b); \
	} \
	__host__ __device__ __forceinline__ unsigned int __hge2_mask(PAIR a, \
	    PAIR b) \
	{ \
		return NS::cmp_mask_ge(a, b); \
	} \
	__host__ __device__ __forceinline__ unsigned int __hequ2_mask(PAIR a, \
	    PAIR b) \
	{ \
		return NS::cmp_mask_equ(a, b); \
	} \
	__host__ __device__ __forceinline__ unsigned int __hneu2_mask(PAIR a, \
	    PAIR b) \
	{ \
		return NS::cmp_mask_neu(a, b); \
	} \
	__host__ __device__ __forceinline__ unsigned int __hltu2_mask(PAIR a, \
	    PAIR b) \
	{ \
		return NS::cmp_mask_ltu(a, b); \
	} \
	__host__ __device__ __forceinline__ unsigned int __hleu2_mask(PAIR a, \
	    PAIR b) \
	{ \
		return NS::cmp_mask_leu(a, b); \
	} \
	__host__ __device__ __forceinline__ unsigned int __hgtu2_mask(PAIR a, \
	    PAIR b) \
	{ \
		return NS::cmp_mask_gtu(a, b); \
	} \
	__host__ __device__ __forceinline__ unsigned int __hgeu2_mask(PAIR a, \
	    PAIR b) \
	{ \
		return NS::cmp_mask_geu(a, b); \
	} \
	__host__ __device__ __forceinline__ bool __hbeq2(PAIR a, PAIR b) \
	{ \
		return NS::cmp_mask_eq(a, b) == 0xFFFFFFFFu; \
	} \
	__host__ __device__ __forceinline__ bool __hbne2(PAIR a, PAIR b) \
	{ \
		return NS::cmp_mask_ne(a, b) == 0xFFFFFFFFu; \
	} \
	__host__ __device__ __forceinline__ bool __hblt2(PAIR a, PAIR b) \
	{ \
		return NS::cmp_mask_lt(a, b) == 0xFFFFFFFFu; \
	} \
	__host__ __device__ __forceinline__ bool __hble2(PAIR a, PAIR b) \
	{ \
		return NS::cmp_mask_le(a, b) == 0xFFFFFFFFu; \
	} \
	__host__ __device__ __forceinline__ bool __hbgt2(PAIR a, PAIR b) \
	{ \
		return NS::cmp_mask_gt(a, b) == 0xFFFFFFFFu; \
	} \
	__host__ __device__ __forceinline__ bool __hbge2(PAIR a, PAIR b) \
	{ \
		return NS::cmp_mask_ge(a, b) == 0xFFFFFFFFu; \
	} \
	__host__ __device__ __forceinline__ bool __hbequ2(PAIR a, PAIR b) \
	{ \
		return NS::cmp_mask_equ(a, b) == 0xFFFFFFFFu; \
	} \
	__host__ __device__ __forceinline__ bool __hbneu2(PAIR a, PAIR b) \
	{ \
		return NS::cmp_mask_neu(a, b) == 0xFFFFFFFFu; \
	} \
	__host__ __device__ __forceinline__ bool __hbltu2(PAIR a, PAIR b) \
	{ \
		return NS::cmp_mask_ltu(a, b) == 0xFFFFFFFFu; \
	} \
	__host__ __device__ __forceinline__ bool __hbleu2(PAIR a, PAIR b) \
	{ \
		return NS::cmp_mask_leu(a, b) == 0xFFFFFFFFu; \
	} \
	__host__ __device__ __forceinline__ bool __hbgtu2(PAIR a, PAIR b) \
	{ \
		return NS::cmp_mask_gtu(a, b) == 0xFFFFFFFFu; \
	} \
	__host__ __device__ __forceinline__ bool __hbgeu2(PAIR a, PAIR b) \
	{ \
		return NS::cmp_mask_geu(a, b) == 0xFFFFFFFFu; \
	} \
	__host__ __device__ __forceinline__ PAIR __hisnan2(PAIR a) \
	{ \
		return PAIR(PAIR::raw_type{ NS::is_nan_mask(a) & PAIR_ONE }); \
	} \
	__host__ __device__ __forceinline__ SCALAR __hmax(SCALAR a, SCALAR b) \
	{ \
		return NS::max(a, b); \
	} \
	__host__ __device__ __forceinline__ SCALAR __hmax_nan(SCALAR a, \
	    SCALAR b) \
	{ \
		return NS::max_nan(a, b); \
	} \
	__host__ __device__ __forceinline__ SCALAR __hmin(SCALAR a, SCALAR b) \
	{ \
		return NS::min(a, b); \
	} \
	__host__ __device__ __forceinline__ SCALAR __hmin_nan(SCALAR a, \
	    SCALAR b) \
	{ \
		return NS::min_nan(a, b); \
	} \
	__host__ __device__ __forceinline__ PAIR __hmax2(PAIR a, PAIR b) \
	{ \
		return NS::max(a, b); \
	} \
	__host__ __device__ __forceinline__ PAIR __hmax2_nan(PAIR a, PAIR b) \
	{ \
		return NS::max_nan(a, b); \
	} \
	__host__ __device__ __forceinline__ PAIR __hmin2(PAIR a, PAIR b) \
	{ \
		return NS::min(a, b); \
	} \
	__host__ __device__ __forceinline__ PAIR __hmin2_nan(PAIR a, PAIR b) \
	{ \
		return NS::min_nan(a, b); \
	}

#endif /* CUDA_NATIVE_COMPARE16_H_ */

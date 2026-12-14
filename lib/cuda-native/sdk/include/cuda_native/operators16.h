/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/operators16.h> - cuda-native SDK (Track #2433).  The C++
 * operators every 16-bit family publishes, written once so that the two
 * families cannot drift apart.
 *
 * The scalar operators are the ones the CUDA Math API documents: unary + and
 * -, binary + - * /, the compound assignments, prefix and postfix ++ and --,
 * and the ordered comparisons == < <= > >= plus the unordered != (true when
 * either operand is a NaN).  The pair operators are unary + and -, binary
 * + - * /, their compound assignments, prefix and postfix ++ and --, the
 * ordered comparisons < <= > >= (true only when both lanes compare true), and
 * == and != over both lanes: == is true only when both lanes are equal, and
 * != is true only when both lanes differ or are unordered, so both can be
 * false for one pair.
 *
 * A family invokes the scalar macro with its type and the encoding of 1.0,
 * and the pair macro with its pair type and the encoding of a pair of 1.0.
 * Both families name their pair functions the same way (__hadd2, __hsub2,
 * __hmul2, __h2div, __hneg2, __hblt2 and the rest), and the pair type selects
 * the overload.
 */
#ifndef CUDA_NATIVE_OPERATORS16_H_
#define CUDA_NATIVE_OPERATORS16_H_

/*
 * CUDA_NATIVE_SCALAR_OPERATORS(SCALAR, ONE): the scalar operators of one
 * family.  ONE is the family's encoding of 1.0, used by ++ and --.
 */
#define CUDA_NATIVE_SCALAR_OPERATORS(SCALAR, ONE) \
	__host__ __device__ __forceinline__ SCALAR operator+(const SCALAR &h) \
	{ \
		return h; \
	} \
	__host__ __device__ __forceinline__ SCALAR operator-(const SCALAR &h) \
	{ \
		return __hneg(h); \
	} \
	__host__ __device__ __forceinline__ SCALAR operator+(const SCALAR &l, \
	    const SCALAR &r) \
	{ \
		return __hadd(l, r); \
	} \
	__host__ __device__ __forceinline__ SCALAR operator-(const SCALAR &l, \
	    const SCALAR &r) \
	{ \
		return __hsub(l, r); \
	} \
	__host__ __device__ __forceinline__ SCALAR operator*(const SCALAR &l, \
	    const SCALAR &r) \
	{ \
		return __hmul(l, r); \
	} \
	__host__ __device__ __forceinline__ SCALAR operator/(const SCALAR &l, \
	    const SCALAR &r) \
	{ \
		return __hdiv(l, r); \
	} \
	__host__ __device__ __forceinline__ SCALAR &operator+=(SCALAR &l, \
	    const SCALAR &r) \
	{ \
		l = __hadd(l, r); \
		return l; \
	} \
	__host__ __device__ __forceinline__ SCALAR &operator-=(SCALAR &l, \
	    const SCALAR &r) \
	{ \
		l = __hsub(l, r); \
		return l; \
	} \
	__host__ __device__ __forceinline__ SCALAR &operator*=(SCALAR &l, \
	    const SCALAR &r) \
	{ \
		l = __hmul(l, r); \
		return l; \
	} \
	__host__ __device__ __forceinline__ SCALAR &operator/=(SCALAR &l, \
	    const SCALAR &r) \
	{ \
		l = __hdiv(l, r); \
		return l; \
	} \
	__host__ __device__ __forceinline__ SCALAR &operator++(SCALAR &h) \
	{ \
		h = __hadd(h, SCALAR(SCALAR::raw_type{ ONE })); \
		return h; \
	} \
	__host__ __device__ __forceinline__ SCALAR operator++(SCALAR &h, int) \
	{ \
		SCALAR old = h; \
		++h; \
		return old; \
	} \
	__host__ __device__ __forceinline__ SCALAR &operator--(SCALAR &h) \
	{ \
		h = __hsub(h, SCALAR(SCALAR::raw_type{ ONE })); \
		return h; \
	} \
	__host__ __device__ __forceinline__ SCALAR operator--(SCALAR &h, int) \
	{ \
		SCALAR old = h; \
		--h; \
		return old; \
	} \
	__host__ __device__ __forceinline__ bool operator==(const SCALAR &l, \
	    const SCALAR &r) \
	{ \
		return __heq(l, r); \
	} \
	__host__ __device__ __forceinline__ bool operator!=(const SCALAR &l, \
	    const SCALAR &r) \
	{ \
		return __hneu(l, r); \
	} \
	__host__ __device__ __forceinline__ bool operator<(const SCALAR &l, \
	    const SCALAR &r) \
	{ \
		return __hlt(l, r); \
	} \
	__host__ __device__ __forceinline__ bool operator<=(const SCALAR &l, \
	    const SCALAR &r) \
	{ \
		return __hle(l, r); \
	} \
	__host__ __device__ __forceinline__ bool operator>(const SCALAR &l, \
	    const SCALAR &r) \
	{ \
		return __hgt(l, r); \
	} \
	__host__ __device__ __forceinline__ bool operator>=(const SCALAR &l, \
	    const SCALAR &r) \
	{ \
		return __hge(l, r); \
	}

/*
 * CUDA_NATIVE_PAIR_OPERATORS(PAIR, PAIR_ONE): the pair operators of one
 * family.  The pair functions are the overloaded __hadd2, __hsub2, __hmul2,
 * __h2div, __hneg2, __hblt2, __hble2, __hbgt2, __hbge2, __hbeq2 and
 * __hbneu2 of both families; PAIR selects them.  PAIR_ONE is the encoding of
 * a pair of 1.0, used by ++ and --.
 */
#define CUDA_NATIVE_PAIR_OPERATORS(PAIR, PAIR_ONE) \
	__host__ __device__ __forceinline__ PAIR operator+(const PAIR &h) \
	{ \
		return h; \
	} \
	__host__ __device__ __forceinline__ PAIR operator-(const PAIR &h) \
	{ \
		return __hneg2(h); \
	} \
	__host__ __device__ __forceinline__ PAIR operator+(const PAIR &l, \
	    const PAIR &r) \
	{ \
		return __hadd2(l, r); \
	} \
	__host__ __device__ __forceinline__ PAIR operator-(const PAIR &l, \
	    const PAIR &r) \
	{ \
		return __hsub2(l, r); \
	} \
	__host__ __device__ __forceinline__ PAIR operator*(const PAIR &l, \
	    const PAIR &r) \
	{ \
		return __hmul2(l, r); \
	} \
	__host__ __device__ __forceinline__ PAIR operator/(const PAIR &l, \
	    const PAIR &r) \
	{ \
		return __h2div(l, r); \
	} \
	__host__ __device__ __forceinline__ PAIR &operator+=(PAIR &l, \
	    const PAIR &r) \
	{ \
		l = __hadd2(l, r); \
		return l; \
	} \
	__host__ __device__ __forceinline__ PAIR &operator-=(PAIR &l, \
	    const PAIR &r) \
	{ \
		l = __hsub2(l, r); \
		return l; \
	} \
	__host__ __device__ __forceinline__ PAIR &operator*=(PAIR &l, \
	    const PAIR &r) \
	{ \
		l = __hmul2(l, r); \
		return l; \
	} \
	__host__ __device__ __forceinline__ PAIR &operator/=(PAIR &l, \
	    const PAIR &r) \
	{ \
		l = __h2div(l, r); \
		return l; \
	} \
	__host__ __device__ __forceinline__ PAIR &operator++(PAIR &h) \
	{ \
		h = __hadd2(h, PAIR(PAIR::raw_type{ PAIR_ONE })); \
		return h; \
	} \
	__host__ __device__ __forceinline__ PAIR operator++(PAIR &h, int) \
	{ \
		PAIR old = h; \
		++h; \
		return old; \
	} \
	__host__ __device__ __forceinline__ PAIR &operator--(PAIR &h) \
	{ \
		h = __hsub2(h, PAIR(PAIR::raw_type{ PAIR_ONE })); \
		return h; \
	} \
	__host__ __device__ __forceinline__ PAIR operator--(PAIR &h, int) \
	{ \
		PAIR old = h; \
		--h; \
		return old; \
	} \
	__host__ __device__ __forceinline__ bool operator<(const PAIR &l, \
	    const PAIR &r) \
	{ \
		return __hblt2(l, r); \
	} \
	__host__ __device__ __forceinline__ bool operator<=(const PAIR &l, \
	    const PAIR &r) \
	{ \
		return __hble2(l, r); \
	} \
	__host__ __device__ __forceinline__ bool operator>(const PAIR &l, \
	    const PAIR &r) \
	{ \
		return __hbgt2(l, r); \
	} \
	__host__ __device__ __forceinline__ bool operator>=(const PAIR &l, \
	    const PAIR &r) \
	{ \
		return __hbge2(l, r); \
	} \
	__host__ __device__ __forceinline__ bool operator==(const PAIR &l, \
	    const PAIR &r) \
	{ \
		return __hbeq2(l, r); \
	} \
	__host__ __device__ __forceinline__ bool operator!=(const PAIR &l, \
	    const PAIR &r) \
	{ \
		return __hbneu2(l, r); \
	}

#endif /* CUDA_NATIVE_OPERATORS16_H_ */

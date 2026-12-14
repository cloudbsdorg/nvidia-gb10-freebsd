/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/base16.h> - cuda-native SDK (Track #2433).  The framework the
 * two 16-bit floating-point families share: the raw views of one and of two
 * 16-bit encodings, the storage of a scalar (its bits, its size, its
 * constructors and its conversion to the raw view), the storage of a pair
 * (x in the low 16 bits, y in the high 16), the bit moves of a pair, the
 * layout every family promises, and the pair functions both families
 * publish.
 *
 * The families are the data: cuda_native/fp16/ and cuda_native/bf16/ each
 * name their own types on top of these templates, declare their own float
 * and integer conversions and invoke CUDA_NATIVE_PAIR_API with their names.
 * The framework is tagged with the scalar type itself, so the two families'
 * raw views are distinct types, as the CUDA Math API has them.  Nothing here
 * is a CUDA name, and no file of either family repeats what is here.
 */
#ifndef CUDA_NATIVE_BASE16_H_
#define CUDA_NATIVE_BASE16_H_

#include "../host_defines.h"

namespace cuda_native {

/* raw16<Tag> / raw16x2<Tag>: the bits of one and of two 16-bit encodings. */
template <class Tag> struct raw16 {
	unsigned short x;
};

template <class Tag> struct raw16x2 {
	unsigned int x;
};

/*
 * scalar16<Tag>: the storage of one 16-bit float.  A family's type derives
 * from it, so the type is 2 bytes, aligned to 2, trivially copyable and
 * trivially default constructible, and may be a kernel parameter or an
 * element of a __shared__ array.  The family adds its own conversions.
 */
template <class Tag> struct scalar16 {
	typedef raw16<Tag> raw_type;

	scalar16() = default;
	__host__ __device__ scalar16(const raw_type &r) : __x(r.x) {}
	__host__ __device__ operator raw_type() const
	{
		return raw_type{ __x };
	}
	unsigned short __x;
};

/*
 * pair16<T>: the storage of two 16-bit floats as one 32-bit word, the
 * low one in x and the high one in y.  4 bytes, aligned to 4, trivially
 * copyable: a family names its pair type as an alias of an instantiation.
 */
template <class T> struct __align__(4) pair16 {
	typedef raw16<T> scalar_raw;
	typedef raw16x2<T> raw_type;

	pair16() = default;
	__host__ __device__ pair16(T a, T b) : x(a), y(b) {}
	__host__ __device__ pair16(const raw_type &r)
	    : x(T(scalar_raw{ (unsigned short)(r.x & 0xFFFFu) })),
	      y(T(scalar_raw{ (unsigned short)(r.x >> 16) }))
	{
	}
	__host__ __device__ operator raw_type() const
	{
		return raw_type{ (unsigned int)x.__x | ((unsigned int)y.__x << 16) };
	}
	T x, y;
};

/*
 * layout16<T, P>: the layout every 16-bit family promises.  A family checks
 * it with one static_assert on an instantiation in its types.h, so the
 * assertions are written once and cannot drift between the families.
 */
template <class T, class P> struct layout16 {
	static_assert(sizeof(T) == 2 && alignof(T) == 2,
	    "the scalar type is 2 bytes, aligned to 2");
	static_assert(sizeof(P) == 4 && alignof(P) == 4,
	    "the pair type is 4 bytes, aligned to 4");
	static_assert(__is_trivially_copyable(T) && __is_trivially_copyable(P),
	    "the types may be kernel parameters and __shared__ array elements");
	static_assert(__is_trivially_constructible(T) &&
	    __is_trivially_constructible(P),
	    "a default-constructed value is uninitialised, not ill-formed");
};

/*
 * pack16 / unpack16: the bit moves of a pair.  PTX mov.b32 packs a low half
 * and b high, and unpacks the low one first; the host path is a shift and a
 * mask.
 */
__host__ __device__ __forceinline__ unsigned int pack16(unsigned short lo,
    unsigned short hi)
{
#if defined(__CUDA_ARCH__)
	unsigned int r;

	asm("mov.b32 %0, {%1, %2};" : "=r"(r) : "h"(lo), "h"(hi));
	return r;
#else
	return (unsigned int)lo | ((unsigned int)hi << 16);
#endif
}

__host__ __device__ __forceinline__ void unpack16(unsigned int v,
    unsigned short &lo, unsigned short &hi)
{
#if defined(__CUDA_ARCH__)
	asm("mov.b32 {%0, %1}, %2;" : "=h"(lo), "=h"(hi) : "r"(v));
#else
	lo = (unsigned short)(v & 0xFFFFu);
	hi = (unsigned short)(v >> 16);
#endif
}

/*
 * pair_ops<T, P>: what both families do with a pair, once.  T is the
 * scalar type and P the pair type; every operation is
 * the one instruction its name says, so that the PTX of a caller does not
 * depend on which family it uses.
 */
template <class T, class P> struct pair_ops {
	static __host__ __device__ __forceinline__ unsigned int packed(P a)
	{
		return pack16(a.x.__x, a.y.__x);
	}

	static __host__ __device__ __forceinline__ P make(T a, T b)
	{
		return P(raw16x2<T>{ pack16(a.__x, b.__x) });
	}

	static __host__ __device__ __forceinline__ T low(P a)
	{
		unsigned short lo, hi;

		unpack16(packed(a), lo, hi);
		return T(raw16<T>{ lo });
	}

	static __host__ __device__ __forceinline__ T high(P a)
	{
		unsigned short lo, hi;

		unpack16(packed(a), lo, hi);
		return T(raw16<T>{ hi });
	}

	static __host__ __device__ __forceinline__ P lows(P a, P b)
	{
		return make(low(a), low(b));
	}

	static __host__ __device__ __forceinline__ P highs(P a, P b)
	{
		return make(high(a), high(b));
	}
};

} /* namespace cuda_native */

/*
 * CUDA_NATIVE_PAIR_HELPERS(NS, SCALAR, PAIR): the pair helpers of one
 * family, defined once so that the two families cannot drift apart.  NS is
 * the family namespace, SCALAR its scalar type and PAIR its pair type.
 * packed is the pair's 32 bits, low and high its halves, and make a pair
 * from two scalars.
 */
#define CUDA_NATIVE_PAIR_HELPERS(NS, SCALAR, PAIR) \
	namespace cuda_native { \
	namespace NS { \
	__host__ __device__ __forceinline__ unsigned int packed(PAIR a) \
	{ \
		return pair_ops<SCALAR, PAIR>::packed(a); \
	} \
	__host__ __device__ __forceinline__ SCALAR low(PAIR a) \
	{ \
		return pair_ops<SCALAR, PAIR>::low(a); \
	} \
	__host__ __device__ __forceinline__ SCALAR high(PAIR a) \
	{ \
		return pair_ops<SCALAR, PAIR>::high(a); \
	} \
	__host__ __device__ __forceinline__ PAIR make(SCALAR a, SCALAR b) \
	{ \
		return pair_ops<SCALAR, PAIR>::make(a, b); \
	} \
	} \
	}

/*
 * CUDA_NATIVE_DECLARE_CONVERSIONS(NAME): the conversions a family's scalar
 * type offers, declared once so that the two families cannot drift apart.
 */
#define CUDA_NATIVE_DECLARE_CONVERSIONS(NAME) \
	__host__ __device__ NAME(float f); \
	__host__ __device__ NAME(double d); \
	__host__ __device__ NAME(short v); \
	__host__ __device__ NAME(unsigned short v); \
	__host__ __device__ NAME(int v); \
	__host__ __device__ NAME(unsigned int v); \
	__host__ __device__ NAME(long v); \
	__host__ __device__ NAME(unsigned long v); \
	__host__ __device__ NAME(long long v); \
	__host__ __device__ NAME(unsigned long long v); \
	__host__ __device__ operator float() const;

/*
 * CUDA_NATIVE_CONVERSION_CTORS(NAME, F32TO16, F64TO16, S64TO16, U64TO16, TOF):
 * those conversions, defined once.  NAME is the scalar type, F32TO16 /
 * F64TO16 / S64TO16 / U64TO16 its float, double, signed-integer and
 * unsigned-integer conversions, and TOF its 16-bit-to-float conversion.
 * Each conversion rounds once: the float directly, the double and the
 * integers through the family's 64-bit conversions, which carry the dropped
 * bits into the rounding.
 */
#define CUDA_NATIVE_CONVERSION_CTORS(NAME, F32TO16, F64TO16, S64TO16, U64TO16, TOF) \
	__host__ __device__ __forceinline__ NAME::NAME(float f) \
	{ \
		__x = F32TO16(f).__x; \
	} \
	__host__ __device__ __forceinline__ NAME::NAME(double d) \
	{ \
		__x = F64TO16(d).__x; \
	} \
	__host__ __device__ __forceinline__ NAME::NAME(short v) \
	{ \
		__x = S64TO16((long long)v).__x; \
	} \
	__host__ __device__ __forceinline__ NAME::NAME(unsigned short v) \
	{ \
		__x = U64TO16((unsigned long long)v).__x; \
	} \
	__host__ __device__ __forceinline__ NAME::NAME(int v) \
	{ \
		__x = S64TO16((long long)v).__x; \
	} \
	__host__ __device__ __forceinline__ NAME::NAME(unsigned int v) \
	{ \
		__x = U64TO16((unsigned long long)v).__x; \
	} \
	__host__ __device__ __forceinline__ NAME::NAME(long v) \
	{ \
		__x = S64TO16((long long)v).__x; \
	} \
	__host__ __device__ __forceinline__ NAME::NAME(unsigned long v) \
	{ \
		__x = U64TO16((unsigned long long)v).__x; \
	} \
	__host__ __device__ __forceinline__ NAME::NAME(long long v) \
	{ \
		__x = S64TO16(v).__x; \
	} \
	__host__ __device__ __forceinline__ NAME::NAME(unsigned long long v) \
	{ \
		__x = U64TO16(v).__x; \
	} \
	__host__ __device__ __forceinline__ NAME::operator float() const \
	{ \
		return TOF(*this); \
	}

/*
 * CUDA_NATIVE_PAIR_API: the pair functions every 16-bit family publishes,
 * written once so that the two families cannot drift apart.  The parameters,
 * in order:
 *   SCALAR     the family's scalar type
 *   PAIR       the family's pair type
 *   F2PAIR     two floats to a pair (__floats2half2_rn, __floats2bfloat162_rn)
 *   F2X2PAIR   a float2 to a pair (__float22half2_rn, __float22bfloat162_rn)
 *   H2PAIR     two scalars to a pair (__halves2half2, __halves2bfloat162)
 *   DUP2PAIR   one scalar to a pair (__half2half2, __bfloat162bfloat162)
 *   LOW2       the low scalar of a pair (__low2half, __low2bfloat16)
 *   HIGH2      the high scalar of a pair (__high2half, __high2bfloat16)
 *   PAIR2F2    a pair to a float2 (__half22float2, __bfloat1622float2)
 *   LOWS2      the low scalars of two pairs (__lows2half2, __lows2bfloat162)
 *   HIGHS2     the high scalars of two pairs (__highs2half2, __highs2bfloat162)
 *   F32X2      the family's two-floats-to-pair conversion
 *   WIDEN      the family's scalar-to-float conversion
 * __low2float and __high2float are overloads, one per family, and take their
 * family's pair.
 */
#define CUDA_NATIVE_PAIR_API(SCALAR, PAIR, F2PAIR, F2X2PAIR, \
    H2PAIR, DUP2PAIR, LOW2, HIGH2, PAIR2F2, LOWS2, HIGHS2, F32X2, WIDEN) \
	__host__ __device__ __forceinline__ PAIR F2PAIR(float a, float b) \
	{ \
		return PAIR(PAIR::raw_type{ F32X2(a, b) }); \
	} \
	__host__ __device__ __forceinline__ PAIR F2X2PAIR(float2 v) \
	{ \
		return F2PAIR(v.x, v.y); \
	} \
	__host__ __device__ __forceinline__ PAIR H2PAIR(SCALAR a, SCALAR b) \
	{ \
		return cuda_native::pair_ops<SCALAR, PAIR>::make(a, b); \
	} \
	__host__ __device__ __forceinline__ PAIR DUP2PAIR(SCALAR a) \
	{ \
		return H2PAIR(a, a); \
	} \
	__host__ __device__ __forceinline__ SCALAR LOW2(PAIR a) \
	{ \
		return cuda_native::pair_ops<SCALAR, PAIR>::low(a); \
	} \
	__host__ __device__ __forceinline__ SCALAR HIGH2(PAIR a) \
	{ \
		return cuda_native::pair_ops<SCALAR, PAIR>::high(a); \
	} \
	__host__ __device__ __forceinline__ float __low2float(PAIR a) \
	{ \
		return WIDEN(LOW2(a)); \
	} \
	__host__ __device__ __forceinline__ float __high2float(PAIR a) \
	{ \
		return WIDEN(HIGH2(a)); \
	} \
	__host__ __device__ __forceinline__ float2 PAIR2F2(PAIR a) \
	{ \
		float2 r; \
		r.x = __low2float(a); \
		r.y = __high2float(a); \
		return r; \
	} \
	__host__ __device__ __forceinline__ PAIR LOWS2(PAIR a, PAIR b) \
	{ \
		return cuda_native::pair_ops<SCALAR, PAIR>::lows(a, b); \
	} \
	__host__ __device__ __forceinline__ PAIR HIGHS2(PAIR a, PAIR b) \
	{ \
		return cuda_native::pair_ops<SCALAR, PAIR>::highs(a, b); \
	}

/*
 * CUDA_NATIVE_FAMILY_TYPES(SCALAR, RAW, PRAW, PAIR, NS, CONVERSIONS): the
 * type block of one family, written once so that the two families cannot
 * drift apart.  SCALAR is the scalar type, RAW and PRAW its raw views, PAIR
 * its pair type, NS the family namespace, and CONVERSIONS the declaration
 * macro to expand inside the scalar (empty when the opt-out macro is set).
 * The scalar is 2 bytes and aligned to 2, the pair 4 bytes and aligned to 4;
 * the layout the CUDA Math API promises (2/2 and 4/4) is asserted here.
 */
#define CUDA_NATIVE_FAMILY_TYPES(SCALAR, RAW, PRAW, PAIR, NS, CONVERSIONS) \
	struct SCALAR; \
	typedef cuda_native::raw16<SCALAR> RAW; \
	typedef cuda_native::raw16x2<SCALAR> PRAW; \
	struct __align__(2) SCALAR : cuda_native::scalar16<SCALAR> { \
		using cuda_native::scalar16<SCALAR>::scalar16; \
		__host__ __device__ SCALAR() = default; \
		CONVERSIONS \
	}; \
	typedef cuda_native::pair16<SCALAR> PAIR; \
	CUDA_NATIVE_PAIR_HELPERS(NS, SCALAR, PAIR) \
	static_assert(sizeof(cuda_native::layout16<SCALAR, PAIR>) == 1, \
	    "the layout of the family's scalar and pair is checked");

/*
 * CUDA_NATIVE_ENCODINGS(NS, PREFIX, INF_BITS, CANONICAL_NAN, ONE, PAIR_ONE):
 * the encodings one family's parts share, named once in the family
 * namespace.  PREFIX is the family's constant prefix (F16, BF16); PAIR_ONE is
 * the 32-bit word whose two halves are ONE, and that identity is asserted.
 */
#define CUDA_NATIVE_ENCODINGS(NS, PREFIX, INF_BITS, CANONICAL_NAN, ONE, \
    PAIR_ONE) \
	namespace cuda_native { \
	namespace NS { \
	const unsigned short PREFIX##_INF_BITS = INF_BITS; \
	const unsigned short PREFIX##_CANONICAL_NAN = CANONICAL_NAN; \
	const unsigned short PREFIX##_ONE = ONE; \
	const unsigned int PREFIX##_PAIR_ONE = PAIR_ONE; \
	static_assert(PREFIX##_PAIR_ONE == \
	    ((unsigned int)PREFIX##_ONE | ((unsigned int)PREFIX##_ONE << 16)), \
	    "the pair 1.0 is two 1.0 scalars"); \
	} \
	}

#endif /* CUDA_NATIVE_BASE16_H_ */

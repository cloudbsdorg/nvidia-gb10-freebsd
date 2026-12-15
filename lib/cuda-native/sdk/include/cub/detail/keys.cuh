/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cub/detail/keys.cuh> - cuda-native SDK (Track #2433).  How a sort key is
 * read as an unsigned integer whose natural order is the order of the keys:
 * the radix sort looks at the bits of that integer, a digit at a time.
 *
 *   unsigned integers   the key itself
 *   signed integers     the key with its sign bit flipped
 *   float and double    a negative value has every bit flipped, a
 *                       non-negative one only its sign bit, so the integers
 *                       order the values; -0.0 sorts before +0.0, and a NaN
 *                       by its bits (a negative NaN first, a positive one
 *                       last)
 *
 * begin_bit and end_bit of the sort API count bits of that integer.
 */
#ifndef CUB_NATIVE_DETAIL_KEYS_CUH_
#define CUB_NATIVE_DETAIL_KEYS_CUH_

#include "runtime.cuh"

namespace cub {
namespace detail {

/* unsigned_of<N>: the unsigned integer of N bytes. */
template <size_t N> struct unsigned_of;
template <> struct unsigned_of<1> { typedef unsigned char type; };
template <> struct unsigned_of<2> { typedef unsigned short type; };
template <> struct unsigned_of<4> { typedef unsigned int type; };
template <> struct unsigned_of<8> { typedef unsigned long long type; };

/* radix_traits<K>: the ordered integer of a key of type K. */
template <class K, bool IsFloat = std::is_floating_point<K>::value,
    bool IsSigned = std::is_signed<K>::value>
struct radix_traits;

template <class K> struct radix_traits<K, false, false> {
	typedef typename unsigned_of<sizeof(K)>::type bits_type;
	enum : int { KEY_BITS = 8 * (int)sizeof(K) };
	__host__ __device__ static bits_type to_ordered(K key)
	{
		return (bits_type)key;
	}
};

template <class K> struct radix_traits<K, false, true> {
	typedef typename unsigned_of<sizeof(K)>::type bits_type;
	enum : int { KEY_BITS = 8 * (int)sizeof(K) };
	__host__ __device__ static bits_type to_ordered(K key)
	{
		const bits_type sign = (bits_type)1 << (KEY_BITS - 1);

		return (bits_type)key ^ sign;
	}
};

template <class K> struct radix_traits<K, true, true> {
	typedef typename unsigned_of<sizeof(K)>::type bits_type;
	enum : int { KEY_BITS = 8 * (int)sizeof(K) };
	__host__ __device__ static bits_type to_ordered(K key)
	{
		const bits_type sign = (bits_type)1 << (KEY_BITS - 1);
		bits_type u;

		__builtin_memcpy(&u, &key, sizeof u);
		return (u & sign) != 0 ? (bits_type)~u : (bits_type)(u | sign);
	}
};

} /* namespace detail */
} /* namespace cub */

#endif /* CUB_NATIVE_DETAIL_KEYS_CUH_ */

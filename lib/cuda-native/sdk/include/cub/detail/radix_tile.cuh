/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cub/detail/radix_tile.cuh> - cuda-native SDK (Track #2433).  The block-wide
 * steps of one pass of the least-significant-digit radix sort: a block takes
 * a chunk of up to RADIX_TILE consecutive items, each thread owning
 * RADIX_ITEMS of them in order, and either counts the digits or places the
 * items in the output.
 *
 * A digit is RADIX_BITS bits of the key's ordered integer (keys.cuh); a pass
 * sorts by one digit and is STABLE, so the passes from the lowest digit to the
 * highest sort by the whole key.  The place of an item is
 *
 *   base[digit] + (items of the lower threads with this digit)
 *               + (earlier items of this thread with this digit)
 *
 * which is what makes the pass stable.  The per-thread counts of every digit
 * live in shared memory, [digit][thread], and a prefix sum along the threads
 * of one digit gives the second term.
 */
#ifndef CUB_NATIVE_DETAIL_RADIX_TILE_CUH_
#define CUB_NATIVE_DETAIL_RADIX_TILE_CUH_

#include "keys.cuh"

namespace cub {
namespace detail {

enum : int {
	RADIX_BITS = 4,				/* bits of a digit */
	RADIX_BINS = 1 << RADIX_BITS,		/* values of a digit */
	RADIX_THREADS = 128,			/* threads of a block of the sort */
	RADIX_ITEMS = 8,			/* items one thread owns in a chunk */
	RADIX_TILE = RADIX_THREADS * RADIX_ITEMS
};

/* radix_digit: which bits a pass looks at, and in which direction. */
struct radix_digit {
	int shift;		/* the lowest bit of the digit */
	unsigned int mask;	/* the width of the digit, as a mask */
	bool descending;	/* the order is reversed: the digit is inverted */
};

template <class K>
__device__ __forceinline__ unsigned int digit_of(K key, radix_digit dg)
{
	typedef radix_traits<K> traits;
	typename traits::bits_type u = traits::to_ordered(key);

	if (dg.descending)
		u = (typename traits::bits_type)~u;
	return (unsigned int)((u >> dg.shift) & dg.mask);
}

/* The shared memory of a chunk: the per-thread counts and the chunk totals. */
struct radix_storage {
	unsigned int counts[RADIX_BINS][RADIX_THREADS];
	unsigned int totals[RADIX_BINS];
};

/* The items one thread holds of a chunk, and its count of each digit. */
template <class K, class V> struct radix_items {
	K key[RADIX_ITEMS];
	V val[RADIX_ITEMS];
	unsigned int digit[RADIX_ITEMS];
	unsigned int local[RADIX_BINS];
	int live;			/* the leading items that exist */
};

/* radix_load: the thread's items of the chunk that starts at lo and has
 * count items.  The values are read only when WithValues. */
template <bool WithValues, class K, class V>
__device__ __forceinline__ void radix_load(radix_items<K, V> &it,
    const K *keys, const V *vals, size_t lo, size_t count, radix_digit dg)
{
	const size_t first = (size_t)threadIdx.x * RADIX_ITEMS;

	it.live = first >= count ? 0 : (count - first > RADIX_ITEMS ?
	    (int)RADIX_ITEMS : (int)(count - first));
	for (int d = 0; d < RADIX_BINS; d++)
		it.local[d] = 0;
	for (int j = 0; j < it.live; j++) {
		it.key[j] = keys[lo + first + j];
		if (WithValues)
			it.val[j] = vals[lo + first + j];
		it.digit[j] = digit_of(it.key[j], dg);
		it.local[it.digit[j]]++;
	}
}

/* radix_totals: afterwards st.totals[d] is the count of digit d in the whole
 * chunk, for every thread (a barrier has passed). */
template <class K, class V>
__device__ __forceinline__ void radix_totals(radix_storage &st,
    const radix_items<K, V> &it)
{
	const int t = (int)threadIdx.x;

	for (int d = 0; d < RADIX_BINS; d++)
		st.counts[d][t] = it.local[d];
	__syncthreads();
	if (t < RADIX_BINS) {
		unsigned int sum = 0;

		for (int u = 0; u < RADIX_THREADS; u++)
			sum += st.counts[t][u];
		st.totals[t] = sum;
	}
	__syncthreads();
}

/* radix_ranks: afterwards st.counts[d][t] is the count of digit d in threads
 * 0 to t (inclusive), and st.totals[d] the count in the chunk. */
template <class K, class V>
__device__ __forceinline__ void radix_ranks(radix_storage &st,
    const radix_items<K, V> &it)
{
	const int t = (int)threadIdx.x;

	for (int d = 0; d < RADIX_BINS; d++)
		st.counts[d][t] = it.local[d];
	__syncthreads();
	for (int distance = 1; distance < RADIX_THREADS; distance <<= 1) {
		unsigned int partner[RADIX_BINS];

		for (int d = 0; d < RADIX_BINS; d++)
			partner[d] = t >= distance ? st.counts[d][t - distance] : 0u;
		__syncthreads();
		for (int d = 0; d < RADIX_BINS; d++)
			if (t >= distance)
				st.counts[d][t] += partner[d];
		__syncthreads();
	}
	if (t < RADIX_BINS)
		st.totals[t] = st.counts[t][RADIX_THREADS - 1];
	__syncthreads();
}

/* radix_place: write the thread's items to out + base[digit] + rank; the
 * ranks were made by radix_ranks. */
template <class K, class V>
__device__ __forceinline__ void radix_place(const radix_storage &st,
    const radix_items<K, V> &it, const unsigned int *base, K *keys_out,
    V *vals_out)
{
	const int t = (int)threadIdx.x;
	unsigned int seen[RADIX_BINS];

	for (int d = 0; d < RADIX_BINS; d++)
		seen[d] = 0;
	for (int j = 0; j < it.live; j++) {
		const unsigned int d = it.digit[j];
		const size_t at = (size_t)base[d] +
		    (st.counts[d][t] - it.local[d]) + seen[d]++;

		keys_out[at] = it.key[j];
		vals_out[at] = it.val[j];
	}
}

} /* namespace detail */
} /* namespace cub */

#endif /* CUB_NATIVE_DETAIL_RADIX_TILE_CUH_ */

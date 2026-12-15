/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cub/detail/radix_sort.cuh> - cuda-native SDK (Track #2433).  The key-value
 * radix sorts of the device API, by passes of radix_tile.cuh, from the digit
 * at begin_bit up to the digit that ends at end_bit.  Each pass is stable, so
 * equal keys keep their input order.  The last pass writes the output array:
 * the passes alternate between the output and a scratch array, ending in the
 * output (a sort over no bits is one pass that copies).
 *
 *   radix_sort_pairs       one sort of n items, by three kernels a pass:
 *                          radix_histogram (the digit counts of every tile),
 *                          a scan of those counts (scan.cuh), radix_scatter
 *   radix_sort_segments    many sorts, each of the items begin[s] to end[s],
 *                          one block per segment in radix_segment_pass
 *
 * The caller checks the sizes; the temporary storage holds the scratch arrays
 * and the counts.  Time: O(passes * n).  Space: n keys and n values of
 * scratch, and 16 counts a tile.
 */
#ifndef CUB_NATIVE_DETAIL_RADIX_SORT_CUH_
#define CUB_NATIVE_DETAIL_RADIX_SORT_CUH_

#include "radix_tile.cuh"
#include "scan.cuh"

namespace cub {
namespace detail {

enum : int { RADIX_SEGMENT_MAX_BLOCKS = 1024 };	/* blocks of the segmented pass at most */

/* radix_pass_count: the passes for the bits [begin_bit, end_bit): at least one. */
inline int radix_pass_count(int begin_bit, int end_bit)
{
	const int bits = end_bit - begin_bit;

	return bits <= 0 ? 1 : (int)ceil_div(bits, (int)RADIX_BITS);
}

/* radix_digit_of_pass: the digit of pass p, within the key of KEY_BITS bits. */
inline radix_digit radix_digit_of_pass(int p, int begin_bit, int end_bit,
    int key_bits, bool descending)
{
	const int shift = begin_bit + p * (int)RADIX_BITS;
	const int width = end_bit - shift < (int)RADIX_BITS ?
	    end_bit - shift : (int)RADIX_BITS;
	radix_digit dg;

	dg.shift = shift < key_bits ? shift : key_bits - 1;
	dg.mask = width <= 0 ? 0u : (1u << width) - 1u;
	dg.descending = descending;
	return dg;
}

/*
 * The passes alternate between the output and a scratch array, the last one
 * writing the output.  radix_to_output says where pass p writes; the pass
 * after reads what the one before wrote, and the first reads the input.
 */
inline bool radix_to_output(int p, int passes)
{
	return (passes - 1 - p) % 2 == 0;
}

template <class T>
inline const T *radix_source(int p, int passes, const T *in, T *out,
    T *scratch)
{
	if (p == 0)
		return in;
	return radix_to_output(p - 1, passes) ? out : scratch;
}

/* radix_range_valid: 0 <= begin_bit <= end_bit; end_bit is one past the last bit. */
inline bool radix_range_valid(int begin_bit, int end_bit)
{
	return begin_bit >= 0 && begin_bit <= end_bit;
}

template <class K>
__global__ void radix_histogram(const K *keys, size_t n, radix_digit dg,
    unsigned int *counts, size_t tiles)
{
	__shared__ radix_storage st;
	const size_t lo = (size_t)blockIdx.x * RADIX_TILE;
	const size_t count = n - lo < (size_t)RADIX_TILE ? n - lo :
	    (size_t)RADIX_TILE;
	radix_items<K, unsigned char> it;

	radix_load<false>(it, keys, (const unsigned char *)NULL, lo, count, dg);
	radix_totals(st, it);
	if (threadIdx.x < RADIX_BINS)
		counts[threadIdx.x * tiles + blockIdx.x] = st.totals[threadIdx.x];
}

template <class K, class V>
__global__ void radix_scatter(const K *keys_in, const V *vals_in, K *keys_out,
    V *vals_out, size_t n, radix_digit dg, const unsigned int *offsets,
    size_t tiles)
{
	__shared__ radix_storage st;
	__shared__ unsigned int base[RADIX_BINS];
	const size_t lo = (size_t)blockIdx.x * RADIX_TILE;
	const size_t count = n - lo < (size_t)RADIX_TILE ? n - lo :
	    (size_t)RADIX_TILE;
	radix_items<K, V> it;

	if (threadIdx.x < RADIX_BINS)
		base[threadIdx.x] = offsets[threadIdx.x * tiles + blockIdx.x];
	radix_load<true>(it, keys_in, vals_in, lo, count, dg);
	radix_ranks(st, it);	/* its barriers also publish base */
	radix_place(st, it, base, keys_out, vals_out);
}

/* One block sorts one segment per turn of its loop, by this pass's digit. */
template <class K, class V, class BeginIt, class EndIt>
__global__ void radix_segment_pass(const K *keys_in, const V *vals_in,
    K *keys_out, V *vals_out, BeginIt begins, EndIt ends, size_t segments,
    radix_digit dg)
{
	__shared__ radix_storage st;
	__shared__ unsigned int base[RADIX_BINS];
	const int t = (int)threadIdx.x;
	radix_items<K, V> it;

	for (size_t s = blockIdx.x; s < segments; s += gridDim.x) {
		const size_t lo = (size_t)begins[s];
		const size_t hi = (size_t)ends[s];
		const size_t m = hi > lo ? hi - lo : 0;

		if (m == 0)
			continue;
		if (t < RADIX_BINS)
			base[t] = 0;
		__syncthreads();
		/* The digit counts of the whole segment, a chunk at a time. */
		for (size_t c = 0; c < m; c += RADIX_TILE) {
			radix_load<false>(it, keys_in, vals_in, lo + c,
			    m - c < (size_t)RADIX_TILE ? m - c :
			    (size_t)RADIX_TILE, dg);
			radix_totals(st, it);
			if (t < RADIX_BINS)
				base[t] += st.totals[t];
			__syncthreads();
		}
		/* The first place of each digit: an exclusive prefix of the counts. */
		if (t == 0) {
			unsigned int run = 0;

			for (int d = 0; d < RADIX_BINS; d++) {
				const unsigned int count = base[d];

				base[d] = run;
				run += count;
			}
		}
		__syncthreads();
		for (size_t c = 0; c < m; c += RADIX_TILE) {
			radix_load<true>(it, keys_in, vals_in, lo + c,
			    m - c < (size_t)RADIX_TILE ? m - c :
			    (size_t)RADIX_TILE, dg);
			radix_ranks(st, it);
			radix_place(st, it, base, keys_out + lo, vals_out + lo);
			__syncthreads();	/* every thread has read base */
			if (t < RADIX_BINS)
				base[t] += st.totals[t];
			__syncthreads();
		}
	}
}

/*
 * radix_sort_pairs: sort n key-value pairs; a null temp sets bytes only.
 */
template <class K, class V>
cudaError_t radix_sort_pairs(void *temp, size_t &bytes, const K *keys_in,
    K *keys_out, const V *vals_in, V *vals_out, size_t n, int begin_bit,
    int end_bit, bool descending, cudaStream_t stream)
{
	typedef radix_traits<K> traits;
	const int key_bits = traits::KEY_BITS;
	const int last = end_bit < key_bits ? end_bit : key_bits;
	const int passes = radix_pass_count(begin_bit, last);
	const size_t tiles = ceil_div(n, (size_t)RADIX_TILE);
	const size_t bins = (size_t)RADIX_BINS * tiles;
	size_t scan_bytes = 0;
	temp_layout layout(temp);
	K *scratch_keys = layout.take<K>(n);
	V *scratch_vals = layout.take<V>(n);
	unsigned int *counts = layout.take<unsigned int>(bins);
	cudaError_t status;
	unsigned char *scan_temp;

	if (!radix_range_valid(begin_bit, end_bit))
		return cudaErrorInvalidValue;
	status = scan_sums<unsigned int, true>(NULL, scan_bytes, counts, counts,
	    bins, stream);
	if (status != cudaSuccess)
		return status;
	scan_temp = layout.take<unsigned char>(scan_bytes);
	if (temp == NULL) {
		bytes = layout.bytes();
		return cudaSuccess;
	}
	if (layout.too_small(bytes))
		return cudaErrorInvalidValue;
	if (n == 0)
		return cudaSuccess;
	for (int p = 0; p < passes; p++) {
		const radix_digit dg = radix_digit_of_pass(p, begin_bit, last,
		    key_bits, descending);
		const bool to_output = radix_to_output(p, passes);
		const K *src_keys = radix_source(p, passes, keys_in, keys_out,
		    scratch_keys);
		const V *src_vals = radix_source(p, passes, vals_in, vals_out,
		    scratch_vals);
		K *dst_keys = to_output ? keys_out : scratch_keys;
		V *dst_vals = to_output ? vals_out : scratch_vals;

		status = launch(radix_histogram<K>, (unsigned int)tiles,
		    RADIX_THREADS, stream, src_keys, n, dg, counts, tiles);
		if (status != cudaSuccess)
			return status;
		scan_bytes = bytes - (size_t)(scan_temp - (unsigned char *)temp);
		status = scan_sums<unsigned int, true>(scan_temp, scan_bytes,
		    counts, counts, bins, stream);
		if (status != cudaSuccess)
			return status;
		status = launch(radix_scatter<K, V>, (unsigned int)tiles,
		    RADIX_THREADS, stream, src_keys, src_vals, dst_keys,
		    dst_vals, n, dg, (const unsigned int *)counts, tiles);
		if (status != cudaSuccess)
			return status;
	}
	return cudaSuccess;
}

/*
 * radix_sort_segments: sort the items of every segment [begins[s], ends[s]),
 * in place of the output; a null temp sets bytes only.
 */
template <class K, class V, class BeginIt, class EndIt>
cudaError_t radix_sort_segments(void *temp, size_t &bytes, const K *keys_in,
    K *keys_out, const V *vals_in, V *vals_out, size_t n, size_t segments,
    BeginIt begins, EndIt ends, int begin_bit, int end_bit,
    bool descending, cudaStream_t stream)
{
	typedef radix_traits<K> traits;
	const int key_bits = traits::KEY_BITS;
	const int last = end_bit < key_bits ? end_bit : key_bits;
	const int passes = radix_pass_count(begin_bit, last);
	const size_t blocks = segments < (size_t)RADIX_SEGMENT_MAX_BLOCKS ?
	    segments : (size_t)RADIX_SEGMENT_MAX_BLOCKS;
	temp_layout layout(temp);
	K *scratch_keys = layout.take<K>(n);
	V *scratch_vals = layout.take<V>(n);
	cudaError_t status;

	if (!radix_range_valid(begin_bit, end_bit))
		return cudaErrorInvalidValue;
	if (temp == NULL) {
		bytes = layout.bytes();
		return cudaSuccess;
	}
	if (layout.too_small(bytes))
		return cudaErrorInvalidValue;
	if (n == 0 || segments == 0)
		return cudaSuccess;
	for (int p = 0; p < passes; p++) {
		const radix_digit dg = radix_digit_of_pass(p, begin_bit, last,
		    key_bits, descending);
		const bool to_output = radix_to_output(p, passes);
		const K *src_keys = radix_source(p, passes, keys_in, keys_out,
		    scratch_keys);
		const V *src_vals = radix_source(p, passes, vals_in, vals_out,
		    scratch_vals);

		status = launch(radix_segment_pass<K, V, BeginIt, EndIt>,
		    (unsigned int)blocks, RADIX_THREADS, stream, src_keys,
		    src_vals, to_output ? keys_out : scratch_keys,
		    to_output ? vals_out : scratch_vals, begins, ends, segments,
		    dg);
		if (status != cudaSuccess)
			return status;
	}
	return cudaSuccess;
}

} /* namespace detail */
} /* namespace cub */

#endif /* CUB_NATIVE_DETAIL_RADIX_SORT_CUH_ */

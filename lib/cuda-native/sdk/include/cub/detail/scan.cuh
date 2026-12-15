/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cub/detail/scan.cuh> - cuda-native SDK (Track #2433).  The device-wide
 * prefix sum the scan, and the radix sort's offsets, are built on: three
 * kernels over tiles of SCAN_TILE items.
 *
 *   1. tile_sums     block b adds up tile b into sums[b]
 *   2. tile_offsets  one block turns sums[0..tiles) into exclusive prefixes
 *   3. tile_apply    block b scans its tile and adds the offset of its tile
 *
 * Inside a tile a thread owns ITEMS_PER_THREAD consecutive items, adds them
 * in order and the threads' totals are scanned by the block.  The order of
 * the additions depends on the number of items only, so a run gives the same
 * sums as the one before it.  The input and the output may be the same
 * array (a thread reads its items before it writes them).
 * Time: O(n) work, O(log tile) steps per tile.  Space: one T per tile.
 */
#ifndef CUB_NATIVE_DETAIL_SCAN_CUH_
#define CUB_NATIVE_DETAIL_SCAN_CUH_

#include "scan_core.cuh"

namespace cub {
namespace detail {

enum : int { SCAN_TILE = BLOCK_THREADS * ITEMS_PER_THREAD };

template <typename T, typename InputIt>
__global__ void scan_tile_sums(InputIt in, size_t n, T *sums)
{
	__shared__ T slot[BLOCK_THREADS];
	const size_t base = (size_t)blockIdx.x * SCAN_TILE;
	const int t = (int)threadIdx.x;
	T thread_sum = T();

	for (int j = 0; j < ITEMS_PER_THREAD; j++) {
		const size_t idx = base + (size_t)t * ITEMS_PER_THREAD + j;

		if (idx < n)
			thread_sum = thread_sum + (T)in[idx];
	}
	block_scan_slots<T, BLOCK_THREADS>(slot, thread_sum);
	if (t == 0)
		sums[blockIdx.x] = slot[BLOCK_THREADS - 1];
}

/* One block; each thread owns a run of the tile sums. */
template <typename T>
__global__ void scan_tile_offsets(T *sums, size_t tiles)
{
	__shared__ T slot[BLOCK_THREADS];
	const int t = (int)threadIdx.x;
	const size_t run = ceil_div(tiles, (size_t)BLOCK_THREADS);
	const size_t lo = (size_t)t * run;
	const size_t hi = lo + run < tiles ? lo + run : tiles;
	T thread_sum = T();
	T before;

	for (size_t i = lo; i < hi; i++)
		thread_sum = thread_sum + sums[i];
	block_scan_slots<T, BLOCK_THREADS>(slot, thread_sum);
	before = slots_before(slot, t);
	for (size_t i = lo; i < hi; i++) {
		const T value = sums[i];

		sums[i] = before;
		before = before + value;
	}
}

template <typename T, bool Exclusive, typename InputIt, typename OutputIt>
__global__ void scan_tile_apply(InputIt in, OutputIt out, size_t n,
    const T *offsets)
{
	__shared__ T slot[BLOCK_THREADS];
	const size_t base = (size_t)blockIdx.x * SCAN_TILE;
	const int t = (int)threadIdx.x;
	T items[ITEMS_PER_THREAD];
	T thread_sum = T();
	T before;

	for (int j = 0; j < ITEMS_PER_THREAD; j++) {
		const size_t idx = base + (size_t)t * ITEMS_PER_THREAD + j;

		items[j] = idx < n ? (T)in[idx] : T();
		thread_sum = thread_sum + items[j];
	}
	block_scan_slots<T, BLOCK_THREADS>(slot, thread_sum);
	before = offsets[blockIdx.x] + slots_before(slot, t);
	for (int j = 0; j < ITEMS_PER_THREAD; j++) {
		const size_t idx = base + (size_t)t * ITEMS_PER_THREAD + j;
		const T value = items[j];

		if (!Exclusive)
			before = before + value;
		if (idx < n)
			out[idx] = before;
		if (Exclusive)
			before = before + value;
	}
}

/*
 * scan_sums: the prefix sums of in[0..n) into out, inclusive or exclusive.
 * With a null temporary storage it sets bytes and does nothing else.
 */
template <typename T, bool Exclusive, typename InputIt, typename OutputIt>
cudaError_t scan_sums(void *temp, size_t &bytes, InputIt in, OutputIt out,
    size_t n, cudaStream_t stream)
{
	const size_t tiles = ceil_div(n, (size_t)SCAN_TILE);
	temp_layout layout(temp);
	T *sums = layout.take<T>(tiles);
	cudaError_t status;

	if (temp == NULL) {
		bytes = layout.bytes();
		return cudaSuccess;
	}
	if (layout.too_small(bytes))
		return cudaErrorInvalidValue;
	if (n == 0)
		return cudaSuccess;
	status = launch(scan_tile_sums<T, InputIt>, (unsigned int)tiles,
	    BLOCK_THREADS, stream, in, n, sums);
	if (status != cudaSuccess)
		return status;
	status = launch(scan_tile_offsets<T>, 1u, BLOCK_THREADS, stream, sums,
	    tiles);
	if (status != cudaSuccess)
		return status;
	return launch(scan_tile_apply<T, Exclusive, InputIt, OutputIt>,
	    (unsigned int)tiles, BLOCK_THREADS, stream, in, out, n,
	    (const T *)sums);
}

} /* namespace detail */
} /* namespace cub */

#endif /* CUB_NATIVE_DETAIL_SCAN_CUH_ */

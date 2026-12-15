/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cub/detail/reduce.cuh> - cuda-native SDK (Track #2433).  The device-wide
 * sum in two kernels:
 *
 *   1. reduce_partials  each block adds up a strided share of the input
 *                       (thread t of block b takes items b*TILE + j*BLOCK + t
 *                       of every tile, so a warp's reads are contiguous)
 *                       into partials[b]
 *   2. reduce_final     one block adds up the partials into the output
 *
 * The order of the additions depends on the number of items only.
 * Time: O(n) work, O(log BLOCK) steps.  Space: one T per block.
 */
#ifndef CUB_NATIVE_DETAIL_REDUCE_CUH_
#define CUB_NATIVE_DETAIL_REDUCE_CUH_

#include "runtime.cuh"

namespace cub {
namespace detail {

enum : int {
	REDUCE_TILE = BLOCK_THREADS * ITEMS_PER_THREAD,
	REDUCE_MAX_BLOCKS = 1024	/* blocks of the first kernel at most */
};

/* block_tree_sum: the sum of one value per thread, in slot[0], for thread 0. */
template <typename T>
__device__ __forceinline__ T block_tree_sum(T *slot, T value)
{
	const int t = (int)threadIdx.x;

	slot[t] = value;
	__syncthreads();
	for (int half = BLOCK_THREADS / 2; half > 0; half >>= 1) {
		if (t < half)
			slot[t] = slot[t] + slot[t + half];
		__syncthreads();
	}
	return slot[0];
}

template <typename T, typename InputIt>
__global__ void reduce_partials(InputIt in, size_t n, T *partials)
{
	__shared__ T slot[BLOCK_THREADS];
	const int t = (int)threadIdx.x;
	T sum = T();

	for (size_t tile = blockIdx.x; tile * REDUCE_TILE < n;
	    tile += gridDim.x)
		for (int j = 0; j < ITEMS_PER_THREAD; j++) {
			const size_t idx = tile * REDUCE_TILE +
			    (size_t)j * BLOCK_THREADS + t;

			if (idx < n)
				sum = sum + (T)in[idx];
		}
	sum = block_tree_sum(slot, sum);
	if (t == 0)
		partials[blockIdx.x] = sum;
}

template <typename T, typename OutputIt>
__global__ void reduce_final(const T *partials, size_t count, OutputIt out)
{
	__shared__ T slot[BLOCK_THREADS];
	const int t = (int)threadIdx.x;
	T sum = T();

	for (size_t i = t; i < count; i += BLOCK_THREADS)
		sum = sum + partials[i];
	sum = block_tree_sum(slot, sum);
	if (t == 0)
		*out = sum;
}

/* reduce_sum: out[0] = the sum of in[0..n); a null temp sets bytes only. */
template <typename T, typename InputIt, typename OutputIt>
cudaError_t reduce_sum(void *temp, size_t &bytes, InputIt in, OutputIt out,
    size_t n, cudaStream_t stream)
{
	const size_t tiles = ceil_div(n, (size_t)REDUCE_TILE);
	const size_t blocks = tiles < (size_t)REDUCE_MAX_BLOCKS ? tiles :
	    (size_t)REDUCE_MAX_BLOCKS;
	temp_layout layout(temp);
	T *partials = layout.take<T>(blocks);
	cudaError_t status;

	if (temp == NULL) {
		bytes = layout.bytes();
		return cudaSuccess;
	}
	if (layout.too_small(bytes))
		return cudaErrorInvalidValue;
	if (blocks > 0) {
		status = launch(reduce_partials<T, InputIt>,
		    (unsigned int)blocks, BLOCK_THREADS, stream, in, n,
		    partials);
		if (status != cudaSuccess)
			return status;
	}
	return launch(reduce_final<T, OutputIt>, 1u, BLOCK_THREADS, stream,
	    (const T *)partials, blocks, out);
}

} /* namespace detail */
} /* namespace cub */

#endif /* CUB_NATIVE_DETAIL_REDUCE_CUH_ */

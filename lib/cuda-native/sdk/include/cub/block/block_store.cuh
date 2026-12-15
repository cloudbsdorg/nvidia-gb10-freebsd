/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cub/block/block_store.cuh> - cuda-native SDK (Track #2433).  cub::BlockStore,
 * the subset ggml-cuda calls: the inverse of BlockLoad.  A block of
 * BLOCK_DIM_X threads stores the registers of its threads, in the BLOCKED
 * arrangement (thread t holds the items from t * ITEMS_PER_THREAD on), as a
 * tile of BLOCK_DIM_X * ITEMS_PER_THREAD consecutive items.
 *
 *   using Store = cub::BlockStore<float, 128, 4, cub::BLOCK_STORE_WARP_TRANSPOSE>;
 *   __shared__ typename Store::TempStorage temp;
 *   Store(temp).Store(dst, items);
 *
 * There is no default constructor: the caller gives the TempStorage, as with the
 * real class.  Every algorithm gives the same tile; BLOCK_STORE_DIRECT writes each
 * thread's items itself, the others (BLOCK_STORE_VECTORIZE,
 * BLOCK_STORE_TRANSPOSE, BLOCK_STORE_WARP_TRANSPOSE and
 * BLOCK_STORE_WARP_TRANSPOSE_TIMESLICED) transpose a warp's tile through
 * shared memory so that a warp's writes are contiguous, and need BLOCK_DIM_X
 * to be a multiple of 32.  Not provided: the forms with a count of valid
 * items, and the striped arrangement.
 */
#ifndef CUB_NATIVE_BLOCK_BLOCK_STORE_CUH_
#define CUB_NATIVE_BLOCK_BLOCK_STORE_CUH_

#include "block_load.cuh"

namespace cub {

enum BlockStoreAlgorithm {
	BLOCK_STORE_DIRECT,
	BLOCK_STORE_STRIPED,
	BLOCK_STORE_VECTORIZE,
	BLOCK_STORE_TRANSPOSE,
	BLOCK_STORE_WARP_TRANSPOSE,
	BLOCK_STORE_WARP_TRANSPOSE_TIMESLICED
};

template <typename T, int BLOCK_DIM_X, int ITEMS_PER_THREAD,
    BlockStoreAlgorithm ALGORITHM = BLOCK_STORE_DIRECT, int BLOCK_DIM_Y = 1,
    int BLOCK_DIM_Z = 1>
class BlockStore {
	static_assert(BLOCK_DIM_Y == 1 && BLOCK_DIM_Z == 1,
	    "the cuda-native BlockStore is one-dimensional");
	static_assert(ALGORITHM == BLOCK_STORE_DIRECT ||
	    BLOCK_DIM_X % detail::WARP_LANES == 0,
	    "a transposing store needs a block of whole warps");
	static_assert(ALGORITHM != BLOCK_STORE_STRIPED,
	    "the striped arrangement is not provided: use BLOCK_STORE_DIRECT or BLOCK_STORE_WARP_TRANSPOSE");

	enum : int { WARPS = (BLOCK_DIM_X + detail::WARP_LANES - 1) /
	    detail::WARP_LANES };
	enum : bool { TRANSPOSED = ALGORITHM != BLOCK_STORE_DIRECT };

public:
	struct TempStorage {
		detail::tile_staging<T, TRANSPOSED ? WARPS : 1,
		    TRANSPOSED ? ITEMS_PER_THREAD : 1> staging;
	};

	__device__ __forceinline__ BlockStore(TempStorage &temp_storage)
	    : ts_(temp_storage) {}

	/* Store: the tile that starts at block_dst_it, from the blocked items. */
	template <typename OutputIteratorT>
	__device__ __forceinline__ void Store(OutputIteratorT block_dst_it,
	    T (&items)[ITEMS_PER_THREAD])
	{
		const int t = (int)threadIdx.x;

		if (!TRANSPOSED) {
			for (int i = 0; i < ITEMS_PER_THREAD; i++)
				block_dst_it[t * ITEMS_PER_THREAD + i] = items[i];
			return;
		}
		stage_and_write(block_dst_it, items, t);
	}

private:
	/* Each thread puts its items in its warp's tile; the warp then writes the
	 * tile with lane l on items l, l + 32, ... */
	template <typename OutputIteratorT>
	__device__ __forceinline__ void stage_and_write(OutputIteratorT dst,
	    T (&items)[ITEMS_PER_THREAD], int t)
	{
		const int warp = t / detail::WARP_LANES;
		const int lane = t % detail::WARP_LANES;
		const int base = warp * detail::WARP_LANES * ITEMS_PER_THREAD;

		for (int i = 0; i < ITEMS_PER_THREAD; i++)
			ts_.staging.tile[warp][lane * ITEMS_PER_THREAD + i] = items[i];
		__syncthreads();
		for (int i = 0; i < ITEMS_PER_THREAD; i++)
			dst[base + i * detail::WARP_LANES + lane] =
			    ts_.staging.tile[warp][i * detail::WARP_LANES + lane];
	}

	TempStorage &ts_;
};

} /* namespace cub */

#endif /* CUB_NATIVE_BLOCK_BLOCK_STORE_CUH_ */

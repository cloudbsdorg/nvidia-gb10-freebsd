/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cub/block/block_load.cuh> - cuda-native SDK (Track #2433).  cub::BlockLoad,
 * the subset ggml-cuda calls: a block of BLOCK_DIM_X threads loads a tile of
 * BLOCK_DIM_X * ITEMS_PER_THREAD consecutive items into the registers of its
 * threads in the BLOCKED arrangement: thread t holds the items from
 * t * ITEMS_PER_THREAD on, in order.
 *
 *   using Load = cub::BlockLoad<float, 128, 4, cub::BLOCK_LOAD_WARP_TRANSPOSE>;
 *   __shared__ typename Load::TempStorage temp;
 *   float items[4];
 *   Load(temp).Load(src, items);
 *
 * There is no default constructor: the caller gives the TempStorage, as with the
 * real class.  Every algorithm gives the same arrangement; they differ in how the memory
 * is read.  BLOCK_LOAD_DIRECT reads each thread's items itself.  The others
 * (BLOCK_LOAD_VECTORIZE, BLOCK_LOAD_TRANSPOSE, BLOCK_LOAD_WARP_TRANSPOSE and
 * BLOCK_LOAD_WARP_TRANSPOSE_TIMESLICED) read a warp's tile with the lanes on
 * consecutive items and transpose it through shared memory, so a warp's reads
 * are contiguous; they need BLOCK_DIM_X to be a multiple of 32.  Not
 * provided: the forms with a count of valid items, and the striped
 * arrangement.
 */
#ifndef CUB_NATIVE_BLOCK_BLOCK_LOAD_CUH_
#define CUB_NATIVE_BLOCK_BLOCK_LOAD_CUH_

#include "cub/detail/runtime.cuh"

namespace cub {

enum BlockLoadAlgorithm {
	BLOCK_LOAD_DIRECT,
	BLOCK_LOAD_STRIPED,
	BLOCK_LOAD_VECTORIZE,
	BLOCK_LOAD_TRANSPOSE,
	BLOCK_LOAD_WARP_TRANSPOSE,
	BLOCK_LOAD_WARP_TRANSPOSE_TIMESLICED
};

namespace detail {
/* The lanes of a warp, and the shared-memory tile of one warp. */
enum : int { WARP_LANES = 32 };

/* tile_staging<T, WARPS, ITEMS>: one warp's tile per warp, in shared memory. */
template <typename T, int WARPS, int ITEMS> struct tile_staging {
	T tile[WARPS][WARP_LANES * ITEMS];
};
} /* namespace detail */

template <typename T, int BLOCK_DIM_X, int ITEMS_PER_THREAD,
    BlockLoadAlgorithm ALGORITHM = BLOCK_LOAD_DIRECT, int BLOCK_DIM_Y = 1,
    int BLOCK_DIM_Z = 1>
class BlockLoad {
	static_assert(BLOCK_DIM_Y == 1 && BLOCK_DIM_Z == 1,
	    "the cuda-native BlockLoad is one-dimensional");
	static_assert(ALGORITHM == BLOCK_LOAD_DIRECT ||
	    BLOCK_DIM_X % detail::WARP_LANES == 0,
	    "a transposing load needs a block of whole warps");
	static_assert(ALGORITHM != BLOCK_LOAD_STRIPED,
	    "the striped arrangement is not provided: use BLOCK_LOAD_DIRECT or BLOCK_LOAD_WARP_TRANSPOSE");

	enum : int { WARPS = (BLOCK_DIM_X + detail::WARP_LANES - 1) /
	    detail::WARP_LANES };
	enum : bool { TRANSPOSED = ALGORITHM != BLOCK_LOAD_DIRECT };

public:
	struct TempStorage {
		detail::tile_staging<T, TRANSPOSED ? WARPS : 1,
		    TRANSPOSED ? ITEMS_PER_THREAD : 1> staging;
	};

	__device__ __forceinline__ BlockLoad(TempStorage &temp_storage)
	    : ts_(temp_storage) {}

	/* Load: the tile that starts at block_src_it, in the blocked arrangement. */
	template <typename InputIteratorT>
	__device__ __forceinline__ void Load(InputIteratorT block_src_it,
	    T (&items)[ITEMS_PER_THREAD])
	{
		const int t = (int)threadIdx.x;

		if (!TRANSPOSED) {
			for (int i = 0; i < ITEMS_PER_THREAD; i++)
				items[i] = block_src_it[t * ITEMS_PER_THREAD + i];
			return;
		}
		stage_and_read(block_src_it, items, t);
	}

private:
	/* A warp reads its tile with lane l on items l, l + 32, ... and each thread
	 * then takes the items l * ITEMS_PER_THREAD on, out of shared memory. */
	template <typename InputIteratorT>
	__device__ __forceinline__ void stage_and_read(InputIteratorT src,
	    T (&items)[ITEMS_PER_THREAD], int t)
	{
		const int warp = t / detail::WARP_LANES;
		const int lane = t % detail::WARP_LANES;
		const int base = warp * detail::WARP_LANES * ITEMS_PER_THREAD;

		for (int i = 0; i < ITEMS_PER_THREAD; i++)
			ts_.staging.tile[warp][i * detail::WARP_LANES + lane] =
			    src[base + i * detail::WARP_LANES + lane];
		__syncthreads();
		for (int i = 0; i < ITEMS_PER_THREAD; i++)
			items[i] = ts_.staging.tile[warp][lane * ITEMS_PER_THREAD + i];
	}

	TempStorage &ts_;
};

} /* namespace cub */

#endif /* CUB_NATIVE_BLOCK_BLOCK_LOAD_CUH_ */

/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cub/block/block_scan.cuh> - cuda-native SDK (Track #2433).  cub::BlockScan,
 * the subset ggml-cuda calls: the inclusive prefix sum of one value per
 * thread of a block, with and without the block's total.
 *
 *   using Scan = cub::BlockScan<float, 128>;
 *   __shared__ typename Scan::TempStorage temp;
 *   float inclusive, total;
 *   Scan(temp).InclusiveSum(value, inclusive, total);
 *
 * There is no default constructor: the caller gives the TempStorage, as with the
 * real class.  BLOCK_DIM_X threads, one-dimensional (the Y and Z extents are 1).  The
 * algorithm is one shared-memory step per doubling of the distance, two
 * barriers each; the algorithm argument of the real class is accepted and the
 * one algorithm is used.  Every thread of the block calls it, with the same
 * temporary storage; the storage may be reused after a __syncthreads(), as in
 * the real class.  Not provided: ExclusiveSum, InclusiveScan, ExclusiveScan,
 * the scan operators and the multi-item forms.
 */
#ifndef CUB_NATIVE_BLOCK_BLOCK_SCAN_CUH_
#define CUB_NATIVE_BLOCK_BLOCK_SCAN_CUH_

#include "cub/detail/scan_core.cuh"

namespace cub {

enum BlockScanAlgorithm {
	BLOCK_SCAN_RAKING,
	BLOCK_SCAN_RAKING_MEMOIZE,
	BLOCK_SCAN_WARP_SCANS
};

template <typename T, int BLOCK_DIM_X,
    BlockScanAlgorithm ALGORITHM = BLOCK_SCAN_RAKING, int BLOCK_DIM_Y = 1,
    int BLOCK_DIM_Z = 1>
class BlockScan {
	static_assert(BLOCK_DIM_Y == 1 && BLOCK_DIM_Z == 1,
	    "the cuda-native BlockScan is one-dimensional");
	static_assert(BLOCK_DIM_X > 0, "a block has threads");

public:
	struct TempStorage {
		T slot[BLOCK_DIM_X];
	};

	__device__ __forceinline__ BlockScan(TempStorage &temp_storage)
	    : ts_(temp_storage) {}

	/* InclusiveSum: out is the sum of the values of threads 0 to this one. */
	__device__ __forceinline__ void InclusiveSum(T input, T &output)
	{
		T total;

		InclusiveSum(input, output, total);
	}

	/* The same, and block_aggregate is the sum of all the values. */
	__device__ __forceinline__ void InclusiveSum(T input, T &output,
	    T &block_aggregate)
	{
		const int t = (int)threadIdx.x;

		detail::block_scan_slots<T, BLOCK_DIM_X>(ts_.slot, input);
		output = ts_.slot[t];
		block_aggregate = ts_.slot[BLOCK_DIM_X - 1];
	}

private:
	TempStorage &ts_;
};

} /* namespace cub */

#endif /* CUB_NATIVE_BLOCK_BLOCK_SCAN_CUH_ */

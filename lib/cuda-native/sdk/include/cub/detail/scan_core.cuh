/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cub/detail/scan_core.cuh> - cuda-native SDK (Track #2433).  The block-wide
 * prefix sum the block primitive and the device algorithms share: one value
 * per thread of a block, in shared memory, one step per doubling of the
 * distance.
 */
#ifndef CUB_NATIVE_DETAIL_SCAN_CORE_CUH_
#define CUB_NATIVE_DETAIL_SCAN_CORE_CUH_

#include "runtime.cuh"

namespace cub {
namespace detail {

/*
 * block_scan_slots: every thread of a block of N threads passes its value;
 * afterwards slot[t] holds the sum of the values of threads 0 to t, for every
 * thread, and the caller may read any slot after the call (a barrier has
 * passed).  The slots are N entries of shared memory.  Every step reads the
 * partner before any thread writes, so the order of the additions is the
 * same on every run.  Time: O(log N) steps.  Space: N entries.
 */
template <typename T, int N>
__device__ __forceinline__ void block_scan_slots(T *slot, T value)
{
	const int t = (int)threadIdx.x;

	slot[t] = value;
	__syncthreads();
	for (int distance = 1; distance < N; distance <<= 1) {
		T partner = T();

		if (t >= distance)
			partner = slot[t - distance];
		__syncthreads();
		if (t >= distance)
			slot[t] = slot[t] + partner;
		__syncthreads();
	}
}

/* slots_before: the sum of the values of the threads before this one (the
 * value-initialised T for thread 0), after block_scan_slots. */
template <typename T>
__device__ __forceinline__ T slots_before(const T *slot, int t)
{
	return t > 0 ? slot[t - 1] : T();
}

} /* namespace detail */
} /* namespace cub */

#endif /* CUB_NATIVE_DETAIL_SCAN_CORE_CUH_ */

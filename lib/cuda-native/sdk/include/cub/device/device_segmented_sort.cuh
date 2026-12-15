/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cub/device/device_segmented_sort.cuh> - cuda-native SDK (Track #2433).
 * cub::DeviceSegmentedSort, the subset ggml-cuda calls: sort key-value pairs
 * within each segment of one array by the whole key, ascending or descending.
 * The segments are as for DeviceSegmentedRadixSort, and so is the algorithm
 * (the arrays must not overlap and every segment must lie within
 * [0, num_items); the offsets are not validated on the device; a stable radix sort over every bit of the key: the real class picks among
 * several algorithms by the size of a segment, which only changes the speed).
 *
 *   // two segments, [0, 10) and [10, 25): begins = {0, 10}, ends = {10, 25}
 *   cub::DeviceSegmentedSort::SortPairs(temp, bytes, keys_in, keys_out,
 *       values_in, values_out, n, 2, begins, ends, stream);
 *
 * With a null d_temp_storage the call only sets temp_storage_bytes.  Not
 * provided: SortKeys and the DoubleBuffer forms.
 */
#ifndef CUB_NATIVE_DEVICE_DEVICE_SEGMENTED_SORT_CUH_
#define CUB_NATIVE_DEVICE_DEVICE_SEGMENTED_SORT_CUH_

#include "cub/detail/radix_sort.cuh"

namespace cub {

struct DeviceSegmentedSort {
	template <typename KeyT, typename ValueT, typename BeginOffsetIteratorT,
	    typename EndOffsetIteratorT, typename NumItemsT>
	static cudaError_t SortPairs(void *d_temp_storage,
	    size_t &temp_storage_bytes, const KeyT *d_keys_in, KeyT *d_keys_out,
	    const ValueT *d_values_in, ValueT *d_values_out, NumItemsT num_items,
	    int num_segments, BeginOffsetIteratorT d_begin_offsets,
	    EndOffsetIteratorT d_end_offsets, cudaStream_t stream = 0)
	{
		size_t n;

		if (!detail::checked_count(num_items, n) || num_segments < 0)
			return cudaErrorInvalidValue;
		return detail::radix_sort_segments(d_temp_storage,
		    temp_storage_bytes, d_keys_in, d_keys_out, d_values_in,
		    d_values_out, n, (size_t)num_segments, d_begin_offsets,
		    d_end_offsets, 0, (int)sizeof(KeyT) * 8, false, stream);
	}

	template <typename KeyT, typename ValueT, typename BeginOffsetIteratorT,
	    typename EndOffsetIteratorT, typename NumItemsT>
	static cudaError_t SortPairsDescending(void *d_temp_storage,
	    size_t &temp_storage_bytes, const KeyT *d_keys_in, KeyT *d_keys_out,
	    const ValueT *d_values_in, ValueT *d_values_out, NumItemsT num_items,
	    int num_segments, BeginOffsetIteratorT d_begin_offsets,
	    EndOffsetIteratorT d_end_offsets, cudaStream_t stream = 0)
	{
		size_t n;

		if (!detail::checked_count(num_items, n) || num_segments < 0)
			return cudaErrorInvalidValue;
		return detail::radix_sort_segments(d_temp_storage,
		    temp_storage_bytes, d_keys_in, d_keys_out, d_values_in,
		    d_values_out, n, (size_t)num_segments, d_begin_offsets,
		    d_end_offsets, 0, (int)sizeof(KeyT) * 8, true, stream);
	}
};

} /* namespace cub */

#endif /* CUB_NATIVE_DEVICE_DEVICE_SEGMENTED_SORT_CUH_ */

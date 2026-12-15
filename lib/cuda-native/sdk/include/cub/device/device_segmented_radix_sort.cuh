/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cub/device/device_segmented_radix_sort.cuh> - cuda-native SDK (Track #2433).
 * cub::DeviceSegmentedRadixSort, the subset ggml-cuda calls: sort key-value
 * pairs within each of a set of segments of one array, ascending or
 * descending.  Segment s is the items d_begin_offsets[s] up to (not
 * including) d_end_offsets[s] of the input; the sorted segment is written to
 * the same positions of the output, and items outside every segment are not
 * touched.  A segment may be empty.  The input and output arrays must not overlap,
 * and every segment must lie within [0, num_items); a negative count gives
 * cudaErrorInvalidValue.  The offsets are not validated on the device.  begin_bit and end_bit select the bits of
 * the key to sort by, as for DeviceRadixSort; the sort is stable.
 *
 *   // two segments, [0, 10) and [10, 25): begins = {0, 10}, ends = {10, 25}
 *   cub::DeviceSegmentedRadixSort::SortPairs(temp, bytes, keys_in, keys_out,
 *       values_in, values_out, n, 2, begins, ends, 0, 32, stream);
 *
 * (ggml-cuda gives "begins + 1" as the ends, which reads the begin of the next
 * segment as the end of this one; any two arrays do.)
 *
 * With a null d_temp_storage the call only sets temp_storage_bytes.  The
 * offset iterators are read on the device: a pointer, or an iterator with
 * operator[].  Not provided: SortKeys, the DoubleBuffer forms.
 */
#ifndef CUB_NATIVE_DEVICE_DEVICE_SEGMENTED_RADIX_SORT_CUH_
#define CUB_NATIVE_DEVICE_DEVICE_SEGMENTED_RADIX_SORT_CUH_

#include "cub/detail/radix_sort.cuh"

namespace cub {

struct DeviceSegmentedRadixSort {
	template <typename KeyT, typename ValueT, typename BeginOffsetIteratorT,
	    typename EndOffsetIteratorT, typename NumItemsT>
	static cudaError_t SortPairs(void *d_temp_storage,
	    size_t &temp_storage_bytes, const KeyT *d_keys_in, KeyT *d_keys_out,
	    const ValueT *d_values_in, ValueT *d_values_out, NumItemsT num_items,
	    int num_segments, BeginOffsetIteratorT d_begin_offsets,
	    EndOffsetIteratorT d_end_offsets, int begin_bit = 0,
	    int end_bit = sizeof(KeyT) * 8, cudaStream_t stream = 0)
	{
		size_t n;

		if (!detail::checked_count(num_items, n) || num_segments < 0)
			return cudaErrorInvalidValue;
		return detail::radix_sort_segments(d_temp_storage,
		    temp_storage_bytes, d_keys_in, d_keys_out, d_values_in,
		    d_values_out, n, (size_t)num_segments, d_begin_offsets,
		    d_end_offsets, begin_bit, end_bit, false, stream);
	}

	template <typename KeyT, typename ValueT, typename BeginOffsetIteratorT,
	    typename EndOffsetIteratorT, typename NumItemsT>
	static cudaError_t SortPairsDescending(void *d_temp_storage,
	    size_t &temp_storage_bytes, const KeyT *d_keys_in, KeyT *d_keys_out,
	    const ValueT *d_values_in, ValueT *d_values_out, NumItemsT num_items,
	    int num_segments, BeginOffsetIteratorT d_begin_offsets,
	    EndOffsetIteratorT d_end_offsets, int begin_bit = 0,
	    int end_bit = sizeof(KeyT) * 8, cudaStream_t stream = 0)
	{
		size_t n;

		if (!detail::checked_count(num_items, n) || num_segments < 0)
			return cudaErrorInvalidValue;
		return detail::radix_sort_segments(d_temp_storage,
		    temp_storage_bytes, d_keys_in, d_keys_out, d_values_in,
		    d_values_out, n, (size_t)num_segments, d_begin_offsets,
		    d_end_offsets, begin_bit, end_bit, true, stream);
	}
};

} /* namespace cub */

#endif /* CUB_NATIVE_DEVICE_DEVICE_SEGMENTED_RADIX_SORT_CUH_ */

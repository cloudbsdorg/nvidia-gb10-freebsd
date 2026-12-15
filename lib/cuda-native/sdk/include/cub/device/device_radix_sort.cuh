/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cub/device/device_radix_sort.cuh> - cuda-native SDK (Track #2433).
 * cub::DeviceRadixSort, the subset ggml-cuda calls: sort key-value pairs on the
 * device, ascending or descending.
 *
 *   size_t bytes = 0;
 *   cub::DeviceRadixSort::SortPairs(nullptr, bytes, keys_in, keys_out,
 *       values_in, values_out, n, 0, sizeof(float) * 8, stream);
 *   // allocate bytes, then the same call with the storage
 *
 * With a null d_temp_storage the call only sets temp_storage_bytes.  begin_bit
 * and end_bit select the bits of the key to sort by (keys.cuh says how a key is
 * read as an integer); the range is [begin_bit, end_bit), end_bit one past the
 * last bit, and 0 <= begin_bit <= end_bit is required; the sort is stable.  A
 * negative count or an invalid range gives cudaErrorInvalidValue, as does a
 * storage smaller than the query answered (temp_storage_bytes is then set to
 * the size needed, so the call can be repeated).  The input and output arrays must
 * not overlap.  The keys are the integer types and float and double.  Not
 * provided: SortKeys, the DoubleBuffer forms and the stream-ordered
 * environment forms.
 */
#ifndef CUB_NATIVE_DEVICE_DEVICE_RADIX_SORT_CUH_
#define CUB_NATIVE_DEVICE_DEVICE_RADIX_SORT_CUH_

#include "cub/detail/radix_sort.cuh"

namespace cub {

struct DeviceRadixSort {
	template <typename KeyT, typename ValueT, typename NumItemsT>
	static cudaError_t SortPairs(void *d_temp_storage,
	    size_t &temp_storage_bytes, const KeyT *d_keys_in, KeyT *d_keys_out,
	    const ValueT *d_values_in, ValueT *d_values_out, NumItemsT num_items,
	    int begin_bit = 0, int end_bit = sizeof(KeyT) * 8,
	    cudaStream_t stream = 0)
	{
		size_t n;

		if (!detail::checked_count(num_items, n))
			return cudaErrorInvalidValue;
		return detail::radix_sort_pairs(d_temp_storage,
		    temp_storage_bytes, d_keys_in, d_keys_out, d_values_in,
		    d_values_out, n, begin_bit, end_bit, false, stream);
	}

	template <typename KeyT, typename ValueT, typename NumItemsT>
	static cudaError_t SortPairsDescending(void *d_temp_storage,
	    size_t &temp_storage_bytes, const KeyT *d_keys_in, KeyT *d_keys_out,
	    const ValueT *d_values_in, ValueT *d_values_out, NumItemsT num_items,
	    int begin_bit = 0, int end_bit = sizeof(KeyT) * 8,
	    cudaStream_t stream = 0)
	{
		size_t n;

		if (!detail::checked_count(num_items, n))
			return cudaErrorInvalidValue;
		return detail::radix_sort_pairs(d_temp_storage,
		    temp_storage_bytes, d_keys_in, d_keys_out, d_values_in,
		    d_values_out, n, begin_bit, end_bit, true, stream);
	}
};

} /* namespace cub */

#endif /* CUB_NATIVE_DEVICE_DEVICE_RADIX_SORT_CUH_ */

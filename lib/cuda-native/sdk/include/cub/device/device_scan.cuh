/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cub/device/device_scan.cuh> - cuda-native SDK (Track #2433).
 * cub::DeviceScan, the subset ggml-cuda calls: the inclusive prefix sum of an
 * array on the device.
 *
 *   size_t bytes = 0;
 *   cub::DeviceScan::InclusiveSum(nullptr, bytes, in, out, n, stream);
 *   // allocate bytes, then
 *   cub::DeviceScan::InclusiveSum(temp, bytes, in, out, n, stream);
 *
 * With a null d_temp_storage the call only sets temp_storage_bytes.  The
 * accumulator is the value type of the input.  in and out may be the same
 * array.  A negative count and a too small storage are refused as for
 * DeviceReduce.  ExclusiveSum is provided too (the radix sort needs it).  Not provided: InclusiveScan,
 * ExclusiveScan, the scan by key and the operators other than +.
 */
#ifndef CUB_NATIVE_DEVICE_DEVICE_SCAN_CUH_
#define CUB_NATIVE_DEVICE_DEVICE_SCAN_CUH_

#include "cub/detail/scan.cuh"

namespace cub {

struct DeviceScan {
	template <typename InputIteratorT, typename OutputIteratorT,
	    typename NumItemsT>
	static cudaError_t InclusiveSum(void *d_temp_storage,
	    size_t &temp_storage_bytes, InputIteratorT d_in,
	    OutputIteratorT d_out, NumItemsT num_items, cudaStream_t stream = 0)
	{
		typedef typename std::remove_cv<typename
		    std::iterator_traits<InputIteratorT>::value_type>::type T;

		size_t n;

		if (!detail::checked_count(num_items, n))
			return cudaErrorInvalidValue;
		return detail::scan_sums<T, false>(d_temp_storage,
		    temp_storage_bytes, d_in, d_out, n, stream);
	}

	/* ExclusiveSum: out[i] is the sum of the items before item i. */
	template <typename InputIteratorT, typename OutputIteratorT,
	    typename NumItemsT>
	static cudaError_t ExclusiveSum(void *d_temp_storage,
	    size_t &temp_storage_bytes, InputIteratorT d_in,
	    OutputIteratorT d_out, NumItemsT num_items, cudaStream_t stream = 0)
	{
		typedef typename std::remove_cv<typename
		    std::iterator_traits<InputIteratorT>::value_type>::type T;

		size_t n;

		if (!detail::checked_count(num_items, n))
			return cudaErrorInvalidValue;
		return detail::scan_sums<T, true>(d_temp_storage,
		    temp_storage_bytes, d_in, d_out, n, stream);
	}
};

} /* namespace cub */

#endif /* CUB_NATIVE_DEVICE_DEVICE_SCAN_CUH_ */

/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cub/device/device_reduce.cuh> - cuda-native SDK (Track #2433).
 * cub::DeviceReduce, the subset ggml-cuda calls: the sum of an array on the
 * device.
 *
 *   size_t bytes = 0;
 *   cub::DeviceReduce::Sum(nullptr, bytes, in, out, n, stream);
 *   // allocate bytes, then
 *   cub::DeviceReduce::Sum(temp, bytes, in, out, n, stream);
 *
 * With a null d_temp_storage the call only sets temp_storage_bytes.  The
 * accumulator is the value type of the input; the sum of no items is the
 * value-initialised T.  A negative count and a storage smaller than the query
 * answered are refused with cudaErrorInvalidValue; with a storage too small,
 * temp_storage_bytes is set to the size needed, so the call can be repeated.  Not provided: Reduce, Min, Max, ArgMin, ArgMax and
 * the reduce by key.
 */
#ifndef CUB_NATIVE_DEVICE_DEVICE_REDUCE_CUH_
#define CUB_NATIVE_DEVICE_DEVICE_REDUCE_CUH_

#include "cub/detail/reduce.cuh"

namespace cub {

struct DeviceReduce {
	template <typename InputIteratorT, typename OutputIteratorT,
	    typename NumItemsT>
	static cudaError_t Sum(void *d_temp_storage, size_t &temp_storage_bytes,
	    InputIteratorT d_in, OutputIteratorT d_out, NumItemsT num_items,
	    cudaStream_t stream = 0)
	{
		typedef typename std::remove_cv<typename
		    std::iterator_traits<InputIteratorT>::value_type>::type T;

		size_t n;

		if (!detail::checked_count(num_items, n))
			return cudaErrorInvalidValue;
		return detail::reduce_sum<T>(d_temp_storage, temp_storage_bytes,
		    d_in, d_out, n, stream);
	}
};

} /* namespace cub */

#endif /* CUB_NATIVE_DEVICE_DEVICE_REDUCE_CUH_ */

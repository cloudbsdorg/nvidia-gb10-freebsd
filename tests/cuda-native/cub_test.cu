// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// cub_test.cu - cuda-native SDK test input (Track #2433): <cub/cub.cuh>
// compiled as CUDA, host side and device side.  Nothing runs: the file
// instantiates every call of the subset the way ggml-cuda makes it, so that
// the headers compile as C++17 with -Werror, and the device compile emits
// every kernel of the subset.  The run of the algorithms is
// cub_host_test.cpp.
//
// Device side: three kernels written with the block primitives, each
// preceded by lines
//
//	// isa: KERNEL|REGEX
//
// which name the PTX the kernel must contain (a barrier and shared memory
// for BlockScan, shared memory both ways for the transposing load and store).

#include <cub/cub.cuh>

enum { BLOCK = 128, ITEMS = 4 };

// isa: k_block_scan|bar\.sync
// isa: k_block_scan|st\.shared
// isa: k_block_scan|ld\.shared
extern "C" __global__ void k_block_scan(const float *in, float *out,
    float *total)
{
	typedef cub::BlockScan<float, BLOCK> Scan;
	__shared__ typename Scan::TempStorage temp;
	float inclusive, aggregate;

	Scan(temp).InclusiveSum(in[threadIdx.x], inclusive, aggregate);
	out[threadIdx.x] = inclusive;
	if (threadIdx.x == 0)
		*total = aggregate;
}

// isa: k_block_load_store|st\.shared
// isa: k_block_load_store|ld\.shared
// isa: k_block_load_store|ld\.global
// isa: k_block_load_store|st\.global
extern "C" __global__ void k_block_load_store(const float *in, float *out)
{
	typedef cub::BlockLoad<float, BLOCK, ITEMS, cub::BLOCK_LOAD_WARP_TRANSPOSE> Load;
	typedef cub::BlockStore<float, BLOCK, ITEMS, cub::BLOCK_STORE_WARP_TRANSPOSE> Store;
	__shared__ union {
		typename Load::TempStorage load;
		typename Store::TempStorage store;
	} temp;
	float items[ITEMS];

	Load(temp.load).Load(in, items);
	__syncthreads();
	Store(temp.store).Store(out, items);
}

// The direct algorithms read and write global memory only.
// isa: k_block_direct|ld\.global
// isa-no: k_block_direct|ld\.shared
extern "C" __global__ void k_block_direct(const float *in, float *out)
{
	typedef cub::BlockLoad<float, BLOCK, ITEMS, cub::BLOCK_LOAD_DIRECT> Load;
	typedef cub::BlockStore<float, BLOCK, ITEMS, cub::BLOCK_STORE_DIRECT> Store;
	__shared__ typename Load::TempStorage load_temp;
	__shared__ typename Store::TempStorage store_temp;
	float items[ITEMS];

	Load(load_temp).Load(in, items);
	Store(store_temp).Store(out, items);
}

// Every call of the subset, with the argument types ggml-cuda gives it.
cudaError_t cub_native_instantiate(float *keys, float *keys_out, int *vals,
    int *vals_out, float *scalar, int n, int rows, int *offsets,
    cudaStream_t stream)
{
	size_t bytes = 0;
	void *temp = NULL;
	cudaError_t status;

	status = cub::DeviceReduce::Sum(NULL, bytes, keys, scalar, n, stream);
	status = cub::DeviceReduce::Sum(temp, bytes, keys, scalar, n, stream);
	status = cub::DeviceScan::InclusiveSum(NULL, bytes, keys, keys_out, n, stream);
	status = cub::DeviceScan::InclusiveSum(temp, bytes, keys, keys_out, (long)n, stream);
	status = cub::DeviceScan::ExclusiveSum(temp, bytes, vals, vals_out, n, stream);
	status = cub::DeviceRadixSort::SortPairs(temp, bytes, keys, keys_out, vals,
	    vals_out, n, 0, sizeof(float) * 8, stream);
	status = cub::DeviceRadixSort::SortPairsDescending(temp, bytes, keys,
	    keys_out, vals, vals_out, n, 0, sizeof(float) * 8, stream);
	status = cub::DeviceSegmentedRadixSort::SortPairs(temp, bytes, keys,
	    keys_out, vals, vals_out, n * rows, rows, offsets, offsets + 1, 0,
	    sizeof(float) * 8, stream);
	status = cub::DeviceSegmentedRadixSort::SortPairsDescending(temp, bytes,
	    keys, keys_out, vals, vals_out, n * rows, rows, offsets, offsets + 1,
	    0, sizeof(float) * 8, stream);
	status = cub::DeviceSegmentedSort::SortPairs(temp, bytes, keys, keys_out,
	    vals, vals_out, n * rows, rows, offsets, offsets + 1, stream);
	status = cub::DeviceSegmentedSort::SortPairsDescending(temp, bytes, keys,
	    keys_out, vals, vals_out, n * rows, rows, offsets, offsets + 1, stream);
	return status;
}

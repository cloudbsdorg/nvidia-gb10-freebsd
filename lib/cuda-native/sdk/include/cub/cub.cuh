/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cub/cub.cuh> - cuda-native SDK (Track #2433).  The subset of CUB (the
 * block-wide and device-wide primitives of the CUDA C++ Core Libraries) that
 * the llama.cpp CUDA backend uses, written from the public documentation:
 *
 *   cub::BlockScan        InclusiveSum
 *   cub::BlockLoad        Load, in the blocked arrangement
 *   cub::BlockStore       Store, in the blocked arrangement
 *   cub::DeviceReduce     Sum
 *   cub::DeviceScan       InclusiveSum, ExclusiveSum
 *   cub::DeviceRadixSort  SortPairs, SortPairsDescending
 *   cub::DeviceSegmentedRadixSort   SortPairs, SortPairsDescending
 *   cub::DeviceSegmentedSort        SortPairs, SortPairsDescending
 *
 * This is a SUBSET and says so: each header lists what it does not provide,
 * and a call outside the subset fails to compile.  The CCCL version macros
 * (CCCL_MAJOR_VERSION and the others) are not defined, so code that picks
 * newer algorithms by version (DeviceTopK, the strided iterators of
 * <cuda/iterator>) takes its older path.
 */
#ifndef CUB_NATIVE_CUB_CUH_
#define CUB_NATIVE_CUB_CUH_

#include "block/block_load.cuh"
#include "block/block_scan.cuh"
#include "block/block_store.cuh"
#include "device/device_radix_sort.cuh"
#include "device/device_reduce.cuh"
#include "device/device_scan.cuh"
#include "device/device_segmented_radix_sort.cuh"
#include "device/device_segmented_sort.cuh"

#endif /* CUB_NATIVE_CUB_CUH_ */

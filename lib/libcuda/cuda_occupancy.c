/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The occupancy of a kernel: how many blocks of it a multiprocessor holds at
 * once.  The answer is the least of what the threads, the blocks, the
 * registers and the shared memory of the multiprocessor allow, taken from
 * what the kernel says about itself (cuda_func_attr.c) and from the limits
 * of the compute capability of the device, which the provider reports.  A
 * kernel with no compiled code has no register count: the registers do not
 * limit it.
 */
#include <stdbool.h>
#include <stddef.h>

#include "cuda_internal.h"
#include "cuda_kernel_internal.h"

/* The registers of a warp are given in this unit, and the shared memory in
 * the unit of the table. */
#define REGISTER_UNIT		256U
/* The compute capabilities the table knows, by the number the device
 * attributes give: major * 10 + minor. */
#define SHARED_UNIT_PRE_AMPERE	256U
#define SHARED_UNIT_AMPERE	128U
#define SHARED_RESERVED_AMPERE	1024U
#define KIB(n)			((n) * 1024U)

struct sm_row {
	unsigned capability;
	cuda_sm_limits limits;
};

/* The limits of a multiprocessor by compute capability, as the technical
 * specifications of the public programming guide give them. */
static const struct sm_row sm_rows[] = {
	{ 75, { 1024, 16, 65536, 65536, KIB(64), KIB(64), SHARED_UNIT_PRE_AMPERE, 0 } },
	{ 80, { 2048, 32, 65536, 65536, KIB(164), KIB(163), SHARED_UNIT_AMPERE, SHARED_RESERVED_AMPERE } },
	{ 86, { 1536, 16, 65536, 65536, KIB(100), KIB(99), SHARED_UNIT_AMPERE, SHARED_RESERVED_AMPERE } },
	{ 87, { 1536, 16, 65536, 65536, KIB(164), KIB(163), SHARED_UNIT_AMPERE, SHARED_RESERVED_AMPERE } },
	{ 89, { 1536, 24, 65536, 65536, KIB(100), KIB(99), SHARED_UNIT_AMPERE, SHARED_RESERVED_AMPERE } },
	{ 90, { 2048, 32, 65536, 65536, KIB(228), KIB(227), SHARED_UNIT_AMPERE, SHARED_RESERVED_AMPERE } },
	{ 100, { 2048, 32, 65536, 65536, KIB(228), KIB(227), SHARED_UNIT_AMPERE, SHARED_RESERVED_AMPERE } },
	{ 120, { 1536, 24, 65536, 65536, KIB(100), KIB(99), SHARED_UNIT_AMPERE, SHARED_RESERVED_AMPERE } },
	{ 121, { 1536, 24, 65536, 65536, KIB(100), KIB(99), SHARED_UNIT_AMPERE, SHARED_RESERVED_AMPERE } }
};

CUresult
cuda_sm_limits_get(const struct CUctx_st *context, cuda_sm_limits *limits)
{
	const cuda_provider *provider = context->device->provider;
	unsigned index = context->device->physical_index, i;
	int major = 0, minor = 0;
	CUresult result;

	result = provider->attribute(index,
	    CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR, &major);
	if (result == CUDA_SUCCESS)
		result = provider->attribute(index,
		    CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR, &minor);
	if (result != CUDA_SUCCESS) {
		cuda_reason_set("the compute capability of the device is not "
		    "known, so what a multiprocessor holds is not either");
		return (result);
	}
	/* Time: O(rows); Space: O(1). */
	for (i = 0; i < sizeof(sm_rows) / sizeof(sm_rows[0]); i++)
		if (sm_rows[i].capability == (unsigned)(major * 10 + minor)) {
			*limits = sm_rows[i].limits;
			return (CUDA_SUCCESS);
		}
	cuda_reason_set("what a multiprocessor of this compute capability "
	    "holds is not in the table of this library");
	return (CUDA_ERROR_NOT_SUPPORTED);
}

static unsigned
round_up(unsigned value, unsigned unit)
{
	return ((value + unit - 1) / unit * unit);
}

unsigned
cuda_register_warp(unsigned gprs)
{
	return (round_up(gprs * CUDA_WARP_SIZE, REGISTER_UNIT));
}

unsigned
cuda_occupancy_blocks(const cuda_sm_limits *limits,
    const cuda_function_info *info, unsigned block_size, size_t dynamic)
{
	unsigned warps = round_up(block_size, CUDA_WARP_SIZE) / CUDA_WARP_SIZE;
	unsigned blocks = limits->blocks, by, shared, registers;
	unsigned request;

	/* The request is compared before it is added: a size that is huge
	 * does not wrap into one that fits. */
	if (block_size == 0 || info->static_shared > limits->block_shared ||
	    dynamic > limits->block_shared - info->static_shared)
		return (0);
	request = info->static_shared + (unsigned)dynamic;
	by = limits->threads / CUDA_WARP_SIZE / warps;
	if (by < blocks)
		blocks = by;
	shared = round_up(request, limits->shared_unit) +
	    limits->shared_reserved;
	if (shared != 0) {
		by = limits->shared / shared;
		if (by < blocks)
			blocks = by;
	}
	if (info->have_code && info->gprs != 0) {
		registers = cuda_register_warp(info->gprs) * warps;
		if (registers > limits->block_registers)
			return (0);
		by = limits->registers / registers;
		if (by < blocks)
			blocks = by;
	}
	return (blocks);
}

/* The kernel and the limits of the device, for a call that names a kernel
 * in the current context. */
static CUresult
occupancy_enter(CUfunction function, cuda_function_info *info,
    cuda_sm_limits *limits)
{
	CUresult result = cuda_function_info_get(function, info);

	if (result != CUDA_SUCCESS)
		return (result);
	return (cuda_sm_limits_get(info->context, limits));
}

CUresult
cuOccupancyAvailableDynamicSMemPerBlock(size_t *dynamicSmemSize,
    CUfunction func, int numBlocks, int blockSize)
{
	cuda_function_info info;
	cuda_sm_limits limits;
	unsigned budget;
	CUresult result;

	if (dynamicSmemSize == NULL || numBlocks <= 0 || blockSize <= 0)
		return (CUDA_ERROR_INVALID_VALUE);
	result = occupancy_enter(func, &info, &limits);
	if (result != CUDA_SUCCESS)
		return (result);
	/* A zero-byte request first checks every other residency constraint,
	 * including the static allocation and the per-block reserve. */
	if ((unsigned)blockSize > cuda_function_max_threads(info.context, &info,
	    &limits) || cuda_occupancy_blocks(&limits, &info, (unsigned)blockSize,
	    0) < (unsigned)numBlocks) {
		*dynamicSmemSize = 0;
		return (CUDA_SUCCESS);
	}
	budget = limits.shared / (unsigned)numBlocks - limits.shared_reserved;
	budget -= budget % limits.shared_unit;
	if (budget > limits.block_shared)
		budget = limits.block_shared;
	*dynamicSmemSize = budget - info.static_shared;
	return (CUDA_SUCCESS);
}

CUresult
cuOccupancyMaxActiveBlocksPerMultiprocessorWithFlags(int *numBlocks,
    CUfunction func, int blockSize, size_t dynamicSMemSize, unsigned int flags)
{
	cuda_function_info info;
	cuda_sm_limits limits;
	CUresult result;

	if (numBlocks == NULL) {
		cuda_reason_set("the block count output pointer is null");
		return (CUDA_ERROR_INVALID_VALUE);
	}
	if (blockSize <= 0 || (flags & ~(unsigned)CU_OCCUPANCY_DISABLE_CACHING_OVERRIDE) != 0) {
		cuda_reason_set("the block size is not positive, or the flags "
		    "are not ones the occupancy calls know");
		return (CUDA_ERROR_INVALID_VALUE);
	}
	result = occupancy_enter(func, &info, &limits);
	if (result != CUDA_SUCCESS)
		return (result);
	/* A block bigger than the kernel allows runs nowhere: no block is
	 * resident. */
	if ((unsigned)blockSize > cuda_function_max_threads(info.context, &info,
	    &limits))
		*numBlocks = 0;
	else
		*numBlocks = (int)cuda_occupancy_blocks(&limits, &info,
		    (unsigned)blockSize, dynamicSMemSize);
	return (CUDA_SUCCESS);
}

CUresult
cuOccupancyMaxActiveBlocksPerMultiprocessor(int *numBlocks, CUfunction func,
    int blockSize, size_t dynamicSMemSize)
{
	return (cuOccupancyMaxActiveBlocksPerMultiprocessorWithFlags(numBlocks,
	    func, blockSize, dynamicSMemSize, CU_OCCUPANCY_DEFAULT));
}

struct potential_callback {
	cudaNativeOccupancySizeFn size_for_block;
	void *user;
	bool count_warps;
};

/* Search the largest allowed block and then each smaller whole warp.
 * Visiting large candidates first breaks ties in favor of fewer blocks. */
static void
potential_search(const cuda_function_info *info, const cuda_sm_limits *limits,
    unsigned largest, const struct potential_callback *callback,
    unsigned *best_size, unsigned *best_blocks)
{
	unsigned size, blocks, resident, best_resident = 0;
	size_t dynamic;

	*best_size = 0;
	*best_blocks = 0;
	for (size = round_up(largest, CUDA_WARP_SIZE); size >= CUDA_WARP_SIZE;
	    size -= CUDA_WARP_SIZE) {
		unsigned tried = size < largest ? size : largest;

		dynamic = callback->size_for_block((int)tried, callback->user);
		blocks = cuda_occupancy_blocks(limits, info, tried, dynamic);
		resident = blocks * (callback->count_warps ?
		    size / CUDA_WARP_SIZE : tried);
		if (resident > best_resident) {
			best_resident = resident;
			*best_size = tried;
			*best_blocks = blocks;
		}
	}
}

static CUresult
potential_occupancy(int *minGridSize, int *blockSize, CUfunction func,
    const struct potential_callback *callback, int blockSizeLimit,
    unsigned int flags)
{
	cuda_function_info info;
	cuda_sm_limits limits;
	unsigned largest, best_size, best_blocks;
	int sms = 0;
	CUresult result;

	if (minGridSize == NULL || blockSize == NULL) {
		cuda_reason_set("an output pointer of the block size is null");
		return (CUDA_ERROR_INVALID_VALUE);
	}
	if (blockSizeLimit < 0 ||
	    (flags & ~(unsigned)CU_OCCUPANCY_DISABLE_CACHING_OVERRIDE) != 0) {
		cuda_reason_set("the block size limit is negative, or the flags "
		    "are not ones the occupancy calls know");
		return (CUDA_ERROR_INVALID_VALUE);
	}
	result = occupancy_enter(func, &info, &limits);
	if (result != CUDA_SUCCESS)
		return (result);
	result = info.context->device->provider->attribute(
	    info.context->device->physical_index,
	    CU_DEVICE_ATTRIBUTE_MULTIPROCESSOR_COUNT, &sms);
	if (result != CUDA_SUCCESS)
		return (result);
	largest = cuda_function_max_threads(info.context, &info, &limits);
	if (blockSizeLimit != 0 && (unsigned)blockSizeLimit < largest)
		largest = (unsigned)blockSizeLimit;
	potential_search(&info, &limits, largest, callback, &best_size,
	    &best_blocks);
	*blockSize = (int)best_size;
	*minGridSize = (int)(best_blocks * (unsigned)sms);
	return (CUDA_SUCCESS);
}

struct driver_size {
	CUoccupancyB2DSize by_block;
	size_t fixed;
};

static size_t
driver_size_for_block(int blockSize, void *user)
{
	const struct driver_size *size = user;

	return (size->by_block != NULL ? size->by_block(blockSize) : size->fixed);
}

CUresult
cuOccupancyMaxPotentialBlockSizeWithFlags(int *minGridSize, int *blockSize,
    CUfunction func, CUoccupancyB2DSize blockSizeToDynamicSMemSize,
    size_t dynamicSMemSize, int blockSizeLimit, unsigned int flags)
{
	struct driver_size size = {
		.by_block = blockSizeToDynamicSMemSize,
		.fixed = dynamicSMemSize,
	};
	const struct potential_callback callback = {
		.size_for_block = driver_size_for_block,
		.user = &size,
		.count_warps = false,
	};

	return (potential_occupancy(minGridSize, blockSize, func, &callback,
	    blockSizeLimit, flags));
}

CUresult
cudaNativeDriverOccupancyVariableSMem(int *minGridSize, int *blockSize,
    CUfunction func, cudaNativeOccupancySizeFn sizeForBlock, void *user,
    int blockSizeLimit)
{
	const struct potential_callback callback = {
		.size_for_block = sizeForBlock,
		.user = user,
		.count_warps = true,
	};

	if (sizeForBlock == NULL) {
		cuda_reason_set("the shared-memory callback is null");
		return (CUDA_ERROR_INVALID_VALUE);
	}
	return (potential_occupancy(minGridSize, blockSize, func, &callback,
	    blockSizeLimit, CU_OCCUPANCY_DEFAULT));
}

CUresult
cuOccupancyMaxPotentialBlockSize(int *minGridSize, int *blockSize,
    CUfunction func, CUoccupancyB2DSize blockSizeToDynamicSMemSize,
    size_t dynamicSMemSize, int blockSizeLimit)
{
	return (cuOccupancyMaxPotentialBlockSizeWithFlags(minGridSize, blockSize,
	    func, blockSizeToDynamicSMemSize, dynamicSMemSize, blockSizeLimit,
	    CU_OCCUPANCY_DEFAULT));
}

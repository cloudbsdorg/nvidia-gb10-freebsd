/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include <limits.h>
#include "t.h"

/* The two fake devices have 100 KiB per SM, a 1 KiB per-block reserve
 * and 128-byte allocation units. The kernel declares a 256-byte array. */
enum { WARP = 32, BLOCKS = 3, KIB = 1024, SM_BYTES = 100 * KIB,
    RESERVED = KIB, UNIT = 128, STATIC_BYTES = 256 };

static void
check_limit(CUfunction function)
{
	size_t limit = 0;
	int blocks = 0;

	CHECK_EQ(cuOccupancyAvailableDynamicSMemPerBlock(&limit, function,
	    BLOCKS, WARP), CUDA_SUCCESS);
	CHECK_EQ(limit, (SM_BYTES / BLOCKS - RESERVED) / UNIT * UNIT - STATIC_BYTES);
	CHECK_EQ(cuOccupancyMaxActiveBlocksPerMultiprocessor(&blocks, function,
	    WARP, limit), CUDA_SUCCESS);
	CHECK_EQ(blocks, BLOCKS);
	CHECK_EQ(cuOccupancyMaxActiveBlocksPerMultiprocessor(&blocks, function,
	    WARP, limit + 1), CUDA_SUCCESS);
	CHECK(blocks < BLOCKS);
}

int
main(void)
{
	static const char image[] = ".version 7.8\n.target sm_80\n.address_size 64\n"
	    ".visible .entry shared_kernel()\n{\n"
	    ".shared .align 4 .b8 scratch[256];\n ret;\n}\n";
	CUcontext ctx, other;
	CUfunction f = NULL;
	CUmodule mod = NULL;
	size_t limit = SIZE_MAX;

	CHECK_EQ(cuOccupancyAvailableDynamicSMemPerBlock(&limit, f, BLOCKS,
	    WARP), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuOccupancyAvailableDynamicSMemPerBlock(&limit, f, BLOCKS,
	    WARP), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxCreate(&ctx, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuModuleLoadData(&mod, image), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&f, mod, "shared_kernel"), CUDA_SUCCESS);
	CHECK_EQ(cuOccupancyAvailableDynamicSMemPerBlock(NULL, f, BLOCKS, WARP),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuOccupancyAvailableDynamicSMemPerBlock(&limit, f, 0, WARP),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuOccupancyAvailableDynamicSMemPerBlock(&limit, f, BLOCKS, 0),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuOccupancyAvailableDynamicSMemPerBlock(&limit, NULL, BLOCKS,
	    WARP), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuCtxCreate(&other, CU_CTX_SCHED_AUTO, 1), CUDA_SUCCESS);
	CHECK_EQ(cuOccupancyAvailableDynamicSMemPerBlock(&limit, f, BLOCKS,
	    WARP), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(limit, SIZE_MAX);
	CHECK_EQ(cuCtxDestroy(other), CUDA_SUCCESS);
	check_limit(f);
	CHECK_EQ(cuOccupancyAvailableDynamicSMemPerBlock(&limit, f, INT_MAX,
	    WARP), CUDA_SUCCESS);
	CHECK_EQ(limit, 0);
	limit = SIZE_MAX;
	CHECK_EQ(cuOccupancyAvailableDynamicSMemPerBlock(&limit, f, BLOCKS,
	    INT_MAX), CUDA_SUCCESS);
	CHECK_EQ(limit, 0);
	CHECK_EQ(cuModuleUnload(mod), CUDA_SUCCESS);
	CHECK_EQ(cuOccupancyAvailableDynamicSMemPerBlock(&limit, f, BLOCKS,
	    WARP), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	return (t_done("Shared memory at requested occupancy"));
}

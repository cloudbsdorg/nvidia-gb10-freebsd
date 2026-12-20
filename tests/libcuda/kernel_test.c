/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * kernel_test.c - the attributes of a kernel, the occupancy of a kernel and
 * the launch with attributes, on the fake backend: the contract of each
 * call and every error path of it.  The fake profile is the default one, a
 * GB206 of compute capability 12.0 with 36 multiprocessors.
 *
 * Usage: kernel_test preinit | main
 * "preinit" runs in a process of its own: it needs a library that was never
 * initialized.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cuda.h>
#include "cuda_internal.h"
#include "cuda_kernel_internal.h"
#include "t.h"

/* The limits of a multiprocessor of compute capability 12.0 and of the
 * block the fake device allows, as the public tables give them. */
#define SM_COUNT		36
#define SM_THREADS		1536
#define SM_BLOCKS		24
#define BLOCK_THREADS		1024
#define BLOCK_SHARED_OPTIN	(99 * 1024)
#define SHARED_STATIC		1024
#define CAPPED_THREADS		128
#define EXACT_THREADS		128
#define BINARY_VERSION_GB206	120
#define PTX_VERSION_TEST	78
/* A pointer that names no function. */
#define BOGUS_FUNCTION		((CUfunction)(void *)(uintptr_t)0x1000)
#define BOGUS_STREAM		((CUstream)(void *)(uintptr_t)0x1000)

static const char kernels_ptx[] =
    ".version 7.8\n.target sm_80\n.address_size 64\n"
    ".visible .entry plain()\n{\n\tret;\n}\n"
    ".visible .entry shared_k()\n{\n\t.shared .align 4 .b8 buf[1024];\n"
    "\tret;\n}\n"
    ".visible .entry capped()\n.maxntid 128, 1, 1\n{\n\tret;\n}\n"
    ".visible .entry exact()\n.reqntid 64, 2, 1\n{\n\tret;\n}\n";

static CUcontext ctx, ctx2;
static CUfunction plain, shared_k, capped, exact, elsewhere;

/* What the fake executor saw of the last launch. */
static struct {
	unsigned grid[3], block[3], shared;
} seen;

static CUresult
executor(const cuda_launch_request *request, void *user)
{
	(void)user;
	memcpy(seen.grid, request->grid, sizeof(seen.grid));
	memcpy(seen.block, request->block, sizeof(seen.block));
	seen.shared = request->shared_bytes;
	return (CUDA_SUCCESS);
}

static size_t
by_block(int block)
{
	return ((size_t)block * 64);
}

static size_t
too_much(int block)
{
	(void)block;
	return (60000);
}

static void
check_all_refuse(CUresult want)
{
	CUlaunchConfig config;
	CUfunction f = BOGUS_FUNCTION;
	int value = 0, a = 0, b = 0;

	memset(&config, 0, sizeof(config));
	CHECK_EQ(cuFuncGetAttribute(&value, CU_FUNC_ATTRIBUTE_NUM_REGS, f), want);
	CHECK_EQ(cuFuncSetAttribute(f, CU_FUNC_ATTRIBUTE_MAX_DYNAMIC_SHARED_SIZE_BYTES, 0),
	    want);
	CHECK_EQ(cuOccupancyMaxActiveBlocksPerMultiprocessor(&a, f, 32, 0), want);
	CHECK_EQ(cuOccupancyMaxActiveBlocksPerMultiprocessorWithFlags(&a, f, 32, 0, 0),
	    want);
	CHECK_EQ(cuOccupancyMaxPotentialBlockSize(&a, &b, f, NULL, 0, 0), want);
	CHECK_EQ(cuOccupancyMaxPotentialBlockSizeWithFlags(&a, &b, f, NULL, 0, 0, 0),
	    want);
	CHECK_EQ(cuLaunchKernelEx(&config, f, NULL, NULL), want);
}

static void
check_layout(void)
{
	CHECK_EQ(sizeof(CUlaunchAttribute), 72);
	CHECK_EQ(sizeof(CUlaunchAttributeValue), 64);
	CHECK_EQ(sizeof(CUlaunchConfig), 56);
	CHECK_EQ(CU_FUNC_ATTRIBUTE_PREFERRED_SHARED_MEMORY_CARVEOUT, 9);
	CHECK_EQ(CU_LAUNCH_ATTRIBUTE_PRIORITY, 8);
	CHECK_EQ(CU_OCCUPANCY_DISABLE_CACHING_OVERRIDE, 1);
	CHECK_EQ(CU_SHAREDMEM_CARVEOUT_DEFAULT, -1);
}

static int
attribute_of(CUfunction f, CUfunction_attribute attribute)
{
	int value = -12345;

	CHECK_EQ(cuFuncGetAttribute(&value, attribute, f), CUDA_SUCCESS);
	return (value);
}

static void
check_get_values(void)
{
	CHECK_EQ(attribute_of(plain, CU_FUNC_ATTRIBUTE_MAX_THREADS_PER_BLOCK),
	    BLOCK_THREADS);
	CHECK_EQ(attribute_of(capped, CU_FUNC_ATTRIBUTE_MAX_THREADS_PER_BLOCK),
	    CAPPED_THREADS);
	CHECK_EQ(attribute_of(exact, CU_FUNC_ATTRIBUTE_MAX_THREADS_PER_BLOCK),
	    EXACT_THREADS);
	CHECK_EQ(attribute_of(plain, CU_FUNC_ATTRIBUTE_SHARED_SIZE_BYTES), 0);
	CHECK_EQ(attribute_of(shared_k, CU_FUNC_ATTRIBUTE_SHARED_SIZE_BYTES),
	    SHARED_STATIC);
	CHECK_EQ(attribute_of(plain, CU_FUNC_ATTRIBUTE_CONST_SIZE_BYTES), 0);
	CHECK_EQ(attribute_of(plain, CU_FUNC_ATTRIBUTE_LOCAL_SIZE_BYTES), 0);
	CHECK_EQ(attribute_of(plain, CU_FUNC_ATTRIBUTE_NUM_REGS), 0);
	CHECK_EQ(attribute_of(plain, CU_FUNC_ATTRIBUTE_CACHE_MODE_CA), 0);
	CHECK_EQ(attribute_of(plain, CU_FUNC_ATTRIBUTE_PTX_VERSION),
	    PTX_VERSION_TEST);
	CHECK_EQ(attribute_of(plain, CU_FUNC_ATTRIBUTE_BINARY_VERSION),
	    BINARY_VERSION_GB206);
	CHECK_EQ(attribute_of(plain,
	    CU_FUNC_ATTRIBUTE_MAX_DYNAMIC_SHARED_SIZE_BYTES), 0);
	CHECK_EQ(attribute_of(plain,
	    CU_FUNC_ATTRIBUTE_PREFERRED_SHARED_MEMORY_CARVEOUT),
	    CU_SHAREDMEM_CARVEOUT_DEFAULT);
}

static void
check_get_errors(void)
{
	int value = 7;

	CHECK_EQ(cuFuncGetAttribute(NULL, CU_FUNC_ATTRIBUTE_NUM_REGS, plain),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuFuncGetAttribute(&value, CU_FUNC_ATTRIBUTE_NUM_REGS, NULL),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuFuncGetAttribute(&value, CU_FUNC_ATTRIBUTE_NUM_REGS,
	    BOGUS_FUNCTION), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuFuncGetAttribute(&value, CU_FUNC_ATTRIBUTE_NUM_REGS, elsewhere),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuFuncGetAttribute(&value, (CUfunction_attribute)-1, plain),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuFuncGetAttribute(&value, (CUfunction_attribute)99, plain),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuFuncGetAttribute(&value,
	    CU_FUNC_ATTRIBUTE_CLUSTER_SIZE_MUST_BE_SET, plain),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK(strstr(cudaNativeFailureReason(), "clusters") != NULL);
	CHECK_EQ(cuFuncGetAttribute(&value,
	    CU_FUNC_ATTRIBUTE_CLUSTER_SCHEDULING_POLICY_PREFERENCE, plain),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(value, 7);
}

static void
check_set(void)
{
	CUfunction_attribute dynamic =
	    CU_FUNC_ATTRIBUTE_MAX_DYNAMIC_SHARED_SIZE_BYTES;
	CUfunction_attribute carveout =
	    CU_FUNC_ATTRIBUTE_PREFERRED_SHARED_MEMORY_CARVEOUT;

	CHECK_EQ(cuFuncSetAttribute(NULL, dynamic, 0), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuFuncSetAttribute(BOGUS_FUNCTION, dynamic, 0),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuFuncSetAttribute(elsewhere, dynamic, 0),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuFuncSetAttribute(plain, dynamic, -1), CUDA_ERROR_INVALID_VALUE);
	/* The static and the dynamic shared memory of a block are the limit
	 * of the device together. */
	CHECK_EQ(cuFuncSetAttribute(shared_k, dynamic,
	    BLOCK_SHARED_OPTIN - SHARED_STATIC + 1), CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "static shared") != NULL);
	CHECK_EQ(attribute_of(shared_k, dynamic), 0);
	CHECK_EQ(cuFuncSetAttribute(shared_k, dynamic,
	    BLOCK_SHARED_OPTIN - SHARED_STATIC), CUDA_SUCCESS);
	CHECK_EQ(attribute_of(shared_k, dynamic), BLOCK_SHARED_OPTIN - SHARED_STATIC);
	CHECK_EQ(cuFuncSetAttribute(plain, dynamic, 4096), CUDA_SUCCESS);
	CHECK_EQ(attribute_of(plain, dynamic), 4096);
	CHECK_EQ(attribute_of(capped, dynamic), 0);
	CHECK_EQ(cuFuncSetAttribute(plain, carveout, -2), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuFuncSetAttribute(plain, carveout, 101), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuFuncSetAttribute(plain, carveout, 50), CUDA_SUCCESS);
	CHECK_EQ(attribute_of(plain, carveout), 50);
	/* One does not undo the other. */
	CHECK_EQ(attribute_of(plain, dynamic), 4096);
	CHECK_EQ(cuFuncSetAttribute(plain, carveout, CU_SHAREDMEM_CARVEOUT_MAX_L1),
	    CUDA_SUCCESS);
	CHECK_EQ(attribute_of(plain, carveout), 0);
	CHECK_EQ(cuFuncSetAttribute(plain, carveout,
	    CU_SHAREDMEM_CARVEOUT_MAX_SHARED), CUDA_SUCCESS);
	CHECK_EQ(cuFuncSetAttribute(plain, carveout,
	    CU_SHAREDMEM_CARVEOUT_DEFAULT), CUDA_SUCCESS);
	CHECK_EQ(attribute_of(plain, carveout), CU_SHAREDMEM_CARVEOUT_DEFAULT);
	CHECK_EQ(attribute_of(plain, dynamic), 4096);
	/* The attributes a kernel reports and the caller does not set. */
	CHECK_EQ(cuFuncSetAttribute(plain, CU_FUNC_ATTRIBUTE_NUM_REGS, 1),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "read only") != NULL);
	CHECK_EQ(cuFuncSetAttribute(plain, CU_FUNC_ATTRIBUTE_MAX_THREADS_PER_BLOCK, 1),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuFuncSetAttribute(plain, CU_FUNC_ATTRIBUTE_CACHE_MODE_CA, 1),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuFuncSetAttribute(plain, CU_FUNC_ATTRIBUTE_REQUIRED_CLUSTER_WIDTH, 2),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(cuFuncSetAttribute(plain, (CUfunction_attribute)77, 1),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuFuncSetAttribute(plain, (CUfunction_attribute)-3, 1),
	    CUDA_ERROR_INVALID_VALUE);
}

static int
blocks_of(CUfunction f, int block, size_t dynamic)
{
	int blocks = -1;

	CHECK_EQ(cuOccupancyMaxActiveBlocksPerMultiprocessor(&blocks, f, block,
	    dynamic), CUDA_SUCCESS);
	return (blocks);
}

static void
check_occupancy(void)
{
	int blocks = -1;

	CHECK_EQ(blocks_of(plain, 32, 0), SM_BLOCKS);
	CHECK_EQ(blocks_of(plain, 33, 0), SM_BLOCKS);
	CHECK_EQ(blocks_of(plain, 128, 0), SM_THREADS / 128);
	CHECK_EQ(blocks_of(plain, 1024, 0), 1);
	CHECK_EQ(blocks_of(plain, 768, 0), 2);
	/* Shared memory: what a block asks of the multiprocessor, in its
	 * unit and with what the system takes of each block. */
	CHECK_EQ(blocks_of(plain, 256, 48 * 1024), 2);
	CHECK_EQ(blocks_of(plain, 256, 100000), 1);
	CHECK_EQ(blocks_of(plain, 256, BLOCK_SHARED_OPTIN + 1), 0);
	CHECK_EQ(blocks_of(shared_k, 32, 0), SM_BLOCKS);
	CHECK_EQ(blocks_of(shared_k, 256, 48 * 1024 - 1), 2);
	/* A block the kernel does not allow is resident nowhere. */
	CHECK_EQ(blocks_of(capped, 128, 0), SM_BLOCKS / 2);
	CHECK_EQ(blocks_of(capped, 129, 0), 0);
	CHECK_EQ(blocks_of(exact, 128, 0), SM_BLOCKS / 2);
	CHECK_EQ(blocks_of(plain, 1025, 0), 0);
	/* The flags of the call take the one flag they know. */
	CHECK_EQ(cuOccupancyMaxActiveBlocksPerMultiprocessorWithFlags(&blocks,
	    plain, 128, 0, CU_OCCUPANCY_DISABLE_CACHING_OVERRIDE), CUDA_SUCCESS);
	CHECK_EQ(blocks, SM_THREADS / 128);
	CHECK_EQ(cuOccupancyMaxActiveBlocksPerMultiprocessorWithFlags(&blocks,
	    plain, 128, 0, 2), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuOccupancyMaxActiveBlocksPerMultiprocessor(NULL, plain, 128, 0),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuOccupancyMaxActiveBlocksPerMultiprocessor(&blocks, plain, 0, 0),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuOccupancyMaxActiveBlocksPerMultiprocessor(&blocks, plain, -32,
	    0), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuOccupancyMaxActiveBlocksPerMultiprocessor(&blocks, NULL, 32, 0),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuOccupancyMaxActiveBlocksPerMultiprocessor(&blocks,
	    BOGUS_FUNCTION, 32, 0), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuOccupancyMaxActiveBlocksPerMultiprocessor(&blocks, elsewhere,
	    32, 0), CUDA_ERROR_INVALID_CONTEXT);
}

static void
check_potential(void)
{
	int grid = 0, block = 0;

	/* The most resident threads: 768 threads twice fill the 1536 of the
	 * multiprocessor, and 1024 fills only 1024. */
	CHECK_EQ(cuOccupancyMaxPotentialBlockSize(&grid, &block, plain, NULL, 0, 0),
	    CUDA_SUCCESS);
	CHECK_EQ(block, 768);
	CHECK_EQ(grid, 2 * SM_COUNT);
	CHECK_EQ(cuOccupancyMaxPotentialBlockSize(&grid, &block, capped, NULL, 0,
	    0), CUDA_SUCCESS);
	CHECK_EQ(block, CAPPED_THREADS);
	CHECK_EQ(grid, (SM_THREADS / CAPPED_THREADS) * SM_COUNT);
	/* The limit of the caller. */
	CHECK_EQ(cuOccupancyMaxPotentialBlockSize(&grid, &block, plain, NULL, 0,
	    64), CUDA_SUCCESS);
	CHECK_EQ(block, 64);
	CHECK_EQ(grid, SM_BLOCKS * SM_COUNT);
	CHECK_EQ(cuOccupancyMaxPotentialBlockSize(&grid, &block, plain, NULL, 0,
	    16), CUDA_SUCCESS);
	CHECK_EQ(block, 16);
	/* The shared memory of a block: fixed, or from the block size. */
	CHECK_EQ(cuOccupancyMaxPotentialBlockSize(&grid, &block, plain, NULL,
	    60000, 0), CUDA_SUCCESS);
	CHECK_EQ(block, BLOCK_THREADS);
	CHECK_EQ(grid, SM_COUNT);
	CHECK_EQ(cuOccupancyMaxPotentialBlockSize(&grid, &block, plain, too_much,
	    0, 0), CUDA_SUCCESS);
	CHECK_EQ(block, BLOCK_THREADS);
	CHECK_EQ(cuOccupancyMaxPotentialBlockSize(&grid, &block, plain, by_block,
	    0, 0), CUDA_SUCCESS);
	CHECK_EQ(block, 768);
	CHECK_EQ(cuOccupancyMaxPotentialBlockSizeWithFlags(&grid, &block, plain,
	    NULL, 0, 0, CU_OCCUPANCY_DISABLE_CACHING_OVERRIDE), CUDA_SUCCESS);
	CHECK_EQ(block, 768);
	CHECK_EQ(cuOccupancyMaxPotentialBlockSizeWithFlags(&grid, &block, plain,
	    NULL, 0, 0, 2), CUDA_ERROR_INVALID_VALUE);
	/* A kernel no block of which fits: no block size. */
	CHECK_EQ(cuOccupancyMaxPotentialBlockSize(&grid, &block, plain, NULL,
	    BLOCK_SHARED_OPTIN + 1, 0), CUDA_SUCCESS);
	CHECK_EQ(block, 0);
	CHECK_EQ(grid, 0);
	CHECK_EQ(cuOccupancyMaxPotentialBlockSize(NULL, &block, plain, NULL, 0, 0),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuOccupancyMaxPotentialBlockSize(&grid, NULL, plain, NULL, 0, 0),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuOccupancyMaxPotentialBlockSize(&grid, &block, plain, NULL, 0, -1),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuOccupancyMaxPotentialBlockSize(&grid, &block, NULL, NULL, 0, 0),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuOccupancyMaxPotentialBlockSize(&grid, &block, elsewhere, NULL,
	    0, 0), CUDA_ERROR_INVALID_CONTEXT);
}

static CUlaunchConfig
config_make(CUlaunchAttribute *attrs, unsigned count)
{
	CUlaunchConfig config;

	memset(&config, 0, sizeof(config));
	config.gridDimX = 3;
	config.gridDimY = 2;
	config.gridDimZ = 1;
	config.blockDimX = 64;
	config.blockDimY = 1;
	config.blockDimZ = 1;
	config.sharedMemBytes = 256;
	config.attrs = attrs;
	config.numAttrs = count;
	return (config);
}

static CUlaunchAttribute
attribute_make(CUlaunchAttributeID id)
{
	CUlaunchAttribute attribute;

	memset(&attribute, 0, sizeof(attribute));
	attribute.id = id;
	return (attribute);
}

/* A huge dynamic size does not wrap into one that fits, and a kernel with 65
 * registers a thread holds 896 threads of a block, not 992, whichever of the
 * two rules is asked. */
static void
check_limits(void)
{
	cuda_function_info info;
	cuda_sm_limits limits;
	CUcontext current = NULL;
	int blocks = -1;

	CHECK_EQ(blocks_of(shared_k, 32, SIZE_MAX), 0);
	CHECK_EQ(blocks_of(plain, 32, SIZE_MAX), 0);
	CHECK_EQ(cuOccupancyMaxActiveBlocksPerMultiprocessor(&blocks, shared_k,
	    32, SIZE_MAX - SHARED_STATIC + 1), CUDA_SUCCESS);
	CHECK_EQ(blocks, 0);
	CHECK_EQ(cuCtxGetCurrent(&current), CUDA_SUCCESS);
	memset(&info, 0, sizeof(info));
	info.context = current;
	info.have_code = 1;
	info.gprs = 65;
	CHECK_EQ(cuda_sm_limits_get(current, &limits), CUDA_SUCCESS);
	CHECK_EQ(cuda_function_max_threads(current, &info, &limits), 896);
	CHECK_EQ(cuda_occupancy_blocks(&limits, &info, 896, 0), 1);
	CHECK_EQ(cuda_occupancy_blocks(&limits, &info, 928, 0), 0);
	/* No shared memory on a multiprocessor that gives none away: no
	 * division by nothing. */
	limits.shared_unit = 256;
	limits.shared_reserved = 0;
	info.gprs = 0;
	CHECK_EQ(cuda_occupancy_blocks(&limits, &info, 128, 0),
	    limits.threads / 128);
}

static void
check_launch_ex(void)
{
	CUlaunchAttribute list[4];
	CUlaunchConfig config = config_make(NULL, 0);
	unsigned before = cuda_fake_launch_count();
	CUstream s = NULL;

	cuda_fake_set_executor(executor, NULL);
	CHECK_EQ(cuLaunchKernelEx(NULL, plain, NULL, NULL), CUDA_ERROR_INVALID_VALUE);
	config.numAttrs = 1;
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	config.numAttrs = 0;
	CHECK_EQ(cuda_fake_launch_count(), before);
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL), CUDA_SUCCESS);
	CHECK_EQ(cuda_fake_launch_count(), before + 1);
	CHECK_EQ(seen.grid[0], 3);
	CHECK_EQ(seen.grid[1], 2);
	CHECK_EQ(seen.block[0], 64);
	CHECK_EQ(seen.shared, 256);
	/* The advice that changes nothing is taken, and the launch is made. */
	list[0] = attribute_make(CU_LAUNCH_ATTRIBUTE_IGNORE);
	list[1] = attribute_make(CU_LAUNCH_ATTRIBUTE_PRIORITY);
	list[1].value.priority = -1;
	list[2] = attribute_make(CU_LAUNCH_ATTRIBUTE_CLUSTER_DIMENSION);
	list[2].value.clusterDim.x = 1;
	list[2].value.clusterDim.y = 1;
	list[2].value.clusterDim.z = 1;
	list[3] = attribute_make(CU_LAUNCH_ATTRIBUTE_COOPERATIVE);
	config = config_make(list, 4);
	before = cuda_fake_launch_count();
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL), CUDA_SUCCESS);
	CHECK_EQ(cuda_fake_launch_count(), before + 1);
	list[0] = attribute_make(CU_LAUNCH_ATTRIBUTE_ACCESS_POLICY_WINDOW);
	list[1] = attribute_make(CU_LAUNCH_ATTRIBUTE_SYNCHRONIZATION_POLICY);
	list[2] = attribute_make(CU_LAUNCH_ATTRIBUTE_PROGRAMMATIC_STREAM_SERIALIZATION);
	list[3] = attribute_make(CU_LAUNCH_ATTRIBUTE_MEM_SYNC_DOMAIN);
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL), CUDA_SUCCESS);
	list[0] = attribute_make(CU_LAUNCH_ATTRIBUTE_PREFERRED_SHARED_MEMORY_CARVEOUT);
	list[1] = attribute_make(CU_LAUNCH_ATTRIBUTE_MEM_SYNC_DOMAIN_MAP);
	list[2] = attribute_make(CU_LAUNCH_ATTRIBUTE_CLUSTER_SCHEDULING_POLICY_PREFERENCE);
	list[3] = attribute_make(CU_LAUNCH_ATTRIBUTE_PREFERRED_CLUSTER_DIMENSION);
	list[3].value.clusterDim.x = 1;
	list[3].value.clusterDim.y = 1;
	list[3].value.clusterDim.z = 1;
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL), CUDA_SUCCESS);
	/* What the launch cannot do is refused, by name, and nothing runs. */
	before = cuda_fake_launch_count();
	list[0] = attribute_make(CU_LAUNCH_ATTRIBUTE_COOPERATIVE);
	list[0].value.cooperative = 1;
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK(strstr(cudaNativeFailureReason(), "cooperative") != NULL);
	list[0] = attribute_make(CU_LAUNCH_ATTRIBUTE_CLUSTER_DIMENSION);
	list[0].value.clusterDim.x = 2;
	list[0].value.clusterDim.y = 1;
	list[0].value.clusterDim.z = 1;
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL),
	    CUDA_ERROR_NOT_SUPPORTED);
	list[3].value.clusterDim.z = 2;
	list[0] = attribute_make(CU_LAUNCH_ATTRIBUTE_IGNORE);
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL),
	    CUDA_ERROR_NOT_SUPPORTED);
	list[0] = attribute_make(CU_LAUNCH_ATTRIBUTE_PROGRAMMATIC_EVENT);
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK(strstr(cudaNativeFailureReason(), "event") != NULL);
	list[0] = attribute_make(CU_LAUNCH_ATTRIBUTE_LAUNCH_COMPLETION_EVENT);
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL),
	    CUDA_ERROR_NOT_SUPPORTED);
	list[0] = attribute_make(CU_LAUNCH_ATTRIBUTE_DEVICE_UPDATABLE_KERNEL_NODE);
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL),
	    CUDA_ERROR_NOT_SUPPORTED);
	list[0] = attribute_make((CUlaunchAttributeID)99);
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuda_fake_launch_count(), before);
	/* The launch itself is the launch of cuLaunchKernel. */
	config = config_make(NULL, 0);
	CHECK_EQ(cuLaunchKernelEx(&config, NULL, NULL, NULL),
	    CUDA_ERROR_INVALID_HANDLE);
	config.hStream = BOGUS_STREAM;
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL),
	    CUDA_ERROR_INVALID_HANDLE);
	config.hStream = NULL;
	config.blockDimX = 0;
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	config.blockDimX = 64;
	config.sharedMemBytes = BLOCK_SHARED_OPTIN + 1;
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL),
	    CUDA_ERROR_LAUNCH_OUT_OF_RESOURCES);
	config.sharedMemBytes = 0;
	CHECK_EQ(cuStreamCreate(&s, 0), CUDA_SUCCESS);
	config.hStream = s;
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(s), CUDA_SUCCESS);
	cuda_fake_set_executor(NULL, NULL);
}

/* Two contexts, and the kernels of the test in each: the function of the
 * second is the one of another context. */
static void
setup(CUmodule *module, CUmodule *other)
{
	CUcontext made[2];

	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&made[0], 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&made[1], 0, 0), CUDA_SUCCESS);
	/* Restore the first binding before testing an empty stack. */
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	ctx = made[0];
	ctx2 = made[1];
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	check_all_refuse(CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxSetCurrent(ctx2), CUDA_SUCCESS);
	CHECK_EQ(cuModuleLoadData(other, kernels_ptx), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&elsewhere, *other, "plain"), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuModuleLoadData(module, kernels_ptx), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&plain, *module, "plain"), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&shared_k, *module, "shared_k"),
	    CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&capped, *module, "capped"), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&exact, *module, "exact"), CUDA_SUCCESS);
}

static int
mode_main(void)
{
	CUmodule module = NULL, other = NULL;
	int value = 0;

	setup(&module, &other);
	check_layout();
	check_get_values();
	check_get_errors();
	check_set();
	check_occupancy();
	check_potential();
	check_limits();
	check_launch_ex();
	CHECK_EQ(cuModuleUnload(module), CUDA_SUCCESS);
	CHECK_EQ(cuFuncGetAttribute(&value, CU_FUNC_ATTRIBUTE_NUM_REGS, plain),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuModuleUnload(other), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(ctx2), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	return (t_done("kernel_test"));
}

int
main(int argc, char **argv)
{
	if (argc >= 2 && strcmp(argv[1], "preinit") == 0) {
		check_all_refuse(CUDA_ERROR_NOT_INITIALIZED);
		return (t_done("kernel_test preinit"));
	}
	if (argc >= 2 && strcmp(argv[1], "main") == 0)
		return (mode_main());
	fprintf(stderr, "usage: kernel_test preinit|main\n");
	return (2);
}

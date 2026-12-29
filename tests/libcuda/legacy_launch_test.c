/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <limits.h>
#include <string.h>
#include "cuda_module_internal.h"
#include "cuda_sync_internal.h"
#include "t.h"

enum { WIDTH = 3, HEIGHT = 2, THREADS = 8, SHARED = 64, VALUE = 37,
    EXPECTED_CALLS = 3, TOO_WIDE = 1025 };
static unsigned grid_x, grid_y, calls;

static void *
fail_alloc(size_t count, size_t bytes)
{
	(void)count;
	(void)bytes;
	return (NULL);
}
static unsigned char received[sizeof(unsigned)];

static CUresult
reject(const cuda_launch_request *request, void *user)
{
	(void)request;
	(void)user;
	return (CUDA_ERROR_LAUNCH_FAILED);
}

static CUresult
observe(const cuda_launch_request *request, void *user)
{
	(void)user;
	calls++;
	grid_x = request->grid[0];
	grid_y = request->grid[1];
	CHECK_EQ(request->grid[2], 1);
	CHECK_EQ(request->block[0], THREADS);
	CHECK_EQ(request->block[1], 1);
	CHECK_EQ(request->block[2], 1);
	CHECK_EQ(request->shared_bytes, SHARED);
	CHECK_EQ(request->param_bytes, sizeof(received));
	memcpy(received, request->params, sizeof(received));
	return (CUDA_SUCCESS);
}

static CUresult
reject_default(void *context, void *stream)
{
	(void)context;
	CHECK(stream == NULL);
	return (CUDA_ERROR_NOT_READY);
}

static void
check_default_stream(CUcontext ctx, CUfunction f)
{
	const cuda_provider *saved = ctx->device->provider;
	cuda_provider provider = *saved;
	cuda_sync_ops sync = *saved->sync;

	sync.stream_synchronize = reject_default;
	provider.sync = &sync;
	ctx->device->provider = &provider;
	CHECK_EQ(cuLaunch(f), CUDA_ERROR_NOT_READY);
	CHECK_EQ(cuLaunchGrid(f, WIDTH, HEIGHT), CUDA_ERROR_NOT_READY);
	ctx->device->provider = saved;
}

static void
check_opt_in(CUfunction f)
{
	int ordinary = 0;

	CHECK_EQ(cuDeviceGetAttribute(&ordinary,
	    CU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK, 0), CUDA_SUCCESS);
	CHECK_EQ(cuFuncSetSharedSize(f, ordinary + 1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuFuncSetAttribute(f, CU_FUNC_ATTRIBUTE_MAX_DYNAMIC_SHARED_SIZE_BYTES,
	    ordinary + 1), CUDA_SUCCESS);
	CHECK_EQ(cuFuncSetSharedSize(f, ordinary + 1), CUDA_SUCCESS);
	CHECK_EQ(cuFuncSetBlockShape(f, THREADS, 1, 1), CUDA_SUCCESS);
}

static void
check_no_arguments(CUmodule module)
{
	CUfunction empty;

	CHECK_EQ(cuModuleGetFunction(&empty, module, "empty"), CUDA_SUCCESS);
	CHECK_EQ(cuFuncSetBlockShape(empty, 1, 1, 1), CUDA_SUCCESS);
	CHECK_EQ(cuFuncSetSharedSize(empty, 0), CUDA_SUCCESS);
	CHECK_EQ(cuParamSetSize(empty, 0), CUDA_SUCCESS);
	CHECK_EQ(cuLaunch(empty), CUDA_SUCCESS);
	CHECK_EQ(cuLaunchGrid(empty, WIDTH, HEIGHT), CUDA_SUCCESS);
}

static void
check_initialization(CUcontext *ctx)
{
	CHECK_EQ(cuParamSetSize(NULL, 0), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuLaunch(NULL), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuLaunchGrid(NULL, 1, 1), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuLaunch(NULL), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuLaunchGrid(NULL, 1, 1), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuParamSetSize(NULL, 0), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxCreate(ctx, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuLaunch(NULL), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuLaunchGrid(NULL, 1, 1), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuFuncSetSharedSize(NULL, 0), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuFuncSetBlockShape(NULL, 1, 1, 1), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuParamSeti(NULL, 0, VALUE), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuParamSetSize(NULL, 0), CUDA_ERROR_INVALID_HANDLE);
}

int
main(void)
{
	static const char image[] = ".version 7.8\n.target sm_80\n.address_size 64\n"
	    ".visible .entry empty()\n{\n ret;\n}\n"
	    ".visible .entry one(.param .u32 n)\n{\n ret;\n}\n";
	CUcontext ctx, other;
	CUmodule module;
	CUfunction f;
	unsigned value = VALUE;
	float scalar = 1.0f;
	void *args[] = { &value };

	check_initialization(&ctx);
	CHECK_EQ(cuModuleLoadData(&module, image), CUDA_SUCCESS);
	check_no_arguments(module);
	CHECK_EQ(cuModuleGetFunction(&f, module, "one"), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&other, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuLaunch(f), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuParamSetSize(f, 0), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxDestroy(other), CUDA_SUCCESS);
	CHECK_EQ(cuLaunch(f), CUDA_ERROR_INVALID_VALUE);
	check_opt_in(f);
	CHECK_EQ(cuFuncSetBlockShape(f, 0, 1, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuFuncSetBlockShape(f, TOO_WIDE, 1, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuFuncSetBlockShape(f, THREADS, 1, 1), CUDA_SUCCESS);
	CHECK_EQ(cuFuncSetAttribute(f, CU_FUNC_ATTRIBUTE_MAX_DYNAMIC_SHARED_SIZE_BYTES,
	    SHARED), CUDA_SUCCESS);
	CHECK_EQ(cuFuncSetSharedSize(f, SHARED), CUDA_SUCCESS);
	CHECK_EQ(cuFuncSetSharedSize(f, SHARED + 1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuFuncSetSharedSize(f, UINT_MAX), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuParamSetSize(f, UINT_MAX), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuParamSetv(f, INT_MAX, &value, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuda_legacy_copy(f, 0, &value, sizeof(value), fail_alloc),
	    CUDA_ERROR_OUT_OF_MEMORY);
	CHECK_EQ(cuParamSetSize(f, sizeof(value) - 1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuParamSetv(f, 0, NULL, sizeof(value)), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuParamSeti(f, -1, value), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuParamSetf(f, 1, scalar), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuParamSetv(f, sizeof(value), &value, 0), CUDA_SUCCESS);
	CHECK_EQ(cuParamSeti(f, 0, value), CUDA_SUCCESS);
	CHECK_EQ(cuLaunch(f), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuParamSetSize(f, sizeof(value)), CUDA_SUCCESS);
	check_default_stream(ctx, f);
	CHECK_EQ(cuLaunchGrid(f, -1, HEIGHT), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuLaunchGrid(f, WIDTH, 0), CUDA_ERROR_INVALID_VALUE);
	cuda_fake_set_executor(reject, NULL);
	CHECK_EQ(cuLaunch(f), CUDA_ERROR_LAUNCH_FAILED);
	CHECK_EQ(cuParamSetSize(f, sizeof(value) + 1), CUDA_SUCCESS);
	CHECK_EQ(cuFuncSetAttribute(f, CU_FUNC_ATTRIBUTE_MAX_DYNAMIC_SHARED_SIZE_BYTES,
	    SHARED - 1), CUDA_SUCCESS);
	CHECK_EQ(cuLaunch(f), CUDA_ERROR_LAUNCH_OUT_OF_RESOURCES);
	CHECK_EQ(cuFuncSetAttribute(f, CU_FUNC_ATTRIBUTE_MAX_DYNAMIC_SHARED_SIZE_BYTES,
	    SHARED), CUDA_SUCCESS);
	cuda_fake_set_executor(observe, NULL);
	CHECK_EQ(cuLaunch(f), CUDA_SUCCESS);
	CHECK_EQ(grid_x, 1);
	CHECK_EQ(grid_y, 1);
	CHECK_EQ(memcmp(received, &value, sizeof(value)), 0);
	CHECK_EQ(cuParamSetf(f, 0, scalar), CUDA_SUCCESS);
	CHECK_EQ(cuLaunchGrid(f, WIDTH, HEIGHT), CUDA_SUCCESS);
	CHECK_EQ(grid_x, WIDTH);
	CHECK_EQ(grid_y, HEIGHT);
	CHECK_EQ(memcmp(received, &scalar, sizeof(scalar)), 0);
	/* Replace the floating-point payload in two separate writes. */
	const int split = sizeof(value) / 2;
	unsigned char *bytes = (unsigned char *)&value;
	CHECK_EQ(cuParamSetv(f, 0, bytes, split), CUDA_SUCCESS);
	CHECK_EQ(cuParamSetv(f, split, bytes + split, sizeof(value) - split),
	    CUDA_SUCCESS);
	CHECK_EQ(cuLaunchKernel(f, 0, 1, 1, 1, 1, 1, 0, NULL, args, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuLaunch(f), CUDA_SUCCESS);
	CHECK_EQ(memcmp(received, &value, sizeof(value)), 0);
	CHECK_EQ(calls, EXPECTED_CALLS);
	/* Provider failure occurs after dispatch. Reconfigure before reuse. */
	cuda_fake_set_executor(reject, NULL);
	CHECK_EQ(cuLaunchKernel(f, 1, 1, 1, 1, 1, 1, 0, NULL, args, NULL),
	    CUDA_ERROR_LAUNCH_FAILED);
	CHECK_EQ(cuLaunch(f), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuFuncSetBlockShape(f, THREADS, 1, 1), CUDA_SUCCESS);
	CHECK_EQ(cuParamSetSize(f, sizeof(value)), CUDA_SUCCESS);
	/* Size alone does not provide the required kernel argument. */
	CHECK_EQ(cuLaunch(f), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuParamSeti(f, 0, value), CUDA_SUCCESS);
	cuda_fake_set_executor(NULL, NULL);
	CHECK_EQ(cuLaunchKernel(f, 1, 1, 1, 1, 1, 1, 0, NULL, args, NULL),
	    CUDA_SUCCESS);
	CHECK_EQ(cuLaunch(f), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuModuleUnload(module), CUDA_SUCCESS);
	CHECK_EQ(cuLaunch(f), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuParamSetSize(f, 0), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	return (t_done("legacy launch state"));
}

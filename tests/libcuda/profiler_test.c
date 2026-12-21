/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <limits.h>
#include <pthread.h>
#include "cuda_internal.h"
#include "t.h"

static CUresult
reject_submission(const cuda_launch_request *request, void *user)
{
	(void)request;
	(void)user;
	return (CUDA_ERROR_LAUNCH_FAILED);
}

static void
check_count(unsigned long long expected)
{
	unsigned long long launches = 0;

	CHECK_EQ(cudaNativeProfileLaunchCount(&launches), CUDA_SUCCESS);
	CHECK_EQ(launches, expected);
}

/* Reset leaves the primary bound while it drops the old provider state. */
static void
check_reset_in_progress(CUcontext primary)
{
	enum { UNCHANGED = 47 };
	unsigned long long count = UNCHANGED;

	primary->device->closing = true;
	CHECK_EQ(cuProfilerStart(), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(primary->profiling, false);
	CHECK_EQ(cudaNativeProfileLaunchCount(&count), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(count, UNCHANGED);
	CHECK_EQ(cuProfilerStop(), CUDA_ERROR_INVALID_CONTEXT);
	primary->device->closing = false;
}

static void
submit(CUfunction function)
{
	CHECK_EQ(cuLaunchKernel(function, 1, 1, 1, 1, 1, 1, 0, NULL, NULL,
	    NULL), CUDA_SUCCESS);
}

static const char image[] = ".version 7.8\n.target sm_80\n.address_size 64\n"
	    ".visible .entry noop()\n{\n ret;\n}\n";

static void *
profile_worker(void *unused)
{
	CUcontext other;
	CUmodule module;
	CUfunction function;

	(void)unused;
	CHECK_EQ(cuProfilerStart(), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxCreate(&other, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	check_count(0);
	CHECK_EQ(cuModuleLoadData(&module, image), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&function, module, "noop"), CUDA_SUCCESS);
	CHECK_EQ(cuProfilerStart(), CUDA_SUCCESS);
	submit(function);
	check_count(1);
	CHECK_EQ(cuProfilerStop(), CUDA_SUCCESS);
	CHECK_EQ(cuModuleUnload(module), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(other), CUDA_SUCCESS);
	return (NULL);
}

int
main(void)
{
	pthread_t worker;
	int error;
	CUcontext ctx;
	CUmodule module;
	CUfunction function;
	unsigned long long count = 0;
	enum { BOTH_LAUNCHES = 2 };

	CHECK_EQ(cudaNativeProfileLaunchCount(NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuProfilerStart(), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuProfilerStop(), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cudaNativeProfileLaunchCount(&count), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cudaNativeProfileLaunchCount(NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuProfilerStart(), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuProfilerStop(), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cudaNativeProfileLaunchCount(&count), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxCreate(&ctx, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cudaNativeProfileLaunchCount(NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuModuleLoadData(&module, image), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&function, module, "noop"), CUDA_SUCCESS);
	submit(function);
	check_count(0);
	CHECK_EQ(cuProfilerStart(), CUDA_SUCCESS);
	submit(function);
	CHECK_EQ(cuProfilerStart(), CUDA_SUCCESS);
	check_count(1);
	/* Only one thread uses the test counters at a time. */
	error = pthread_create(&worker, NULL, profile_worker, NULL);
	if (error == 0)
		error = pthread_join(worker, NULL);
	if (error != 0)
		return (1);
	check_count(1);
	submit(function);
	CHECK_EQ(cuProfilerStop(), CUDA_SUCCESS);
	CHECK_EQ(cuProfilerStop(), CUDA_SUCCESS);
	submit(function);
	check_count(BOTH_LAUNCHES);
	CHECK_EQ(cuProfilerStart(), CUDA_SUCCESS);
	CHECK_EQ(cuLaunchKernel(function, 0, 1, 1, 1, 1, 1, 0, NULL, NULL,
	    NULL), CUDA_ERROR_INVALID_VALUE);
	check_count(BOTH_LAUNCHES);
	cuda_fake_set_executor(reject_submission, NULL);
	CHECK_EQ(cuLaunchKernel(function, 1, 1, 1, 1, 1, 1, 0, NULL, NULL,
	    NULL), CUDA_ERROR_LAUNCH_FAILED);
	cuda_fake_set_executor(NULL, NULL);
	check_count(BOTH_LAUNCHES + 1);
	ctx->profile_launches = ULLONG_MAX;
	submit(function);
	check_count(ULLONG_MAX);
	CHECK_EQ(cuModuleUnload(module), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuDevicePrimaryCtxRetain(&ctx, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuProfilerStart(), CUDA_SUCCESS);
	CHECK_EQ(cuModuleLoadData(&module, image), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&function, module, "noop"), CUDA_SUCCESS);
	submit(function);
	check_count(1);
	CHECK_EQ(cuDevicePrimaryCtxReset(0), CUDA_SUCCESS);
	check_count(0);
	check_reset_in_progress(ctx);
	CHECK_EQ(ctx->profiling, false);
	CHECK_EQ(cuProfilerStart(), CUDA_SUCCESS);
	CHECK_EQ(cuDevicePrimaryCtxRelease(0), CUDA_SUCCESS);
	CHECK_EQ(cuDevicePrimaryCtxRetain(&ctx, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuModuleLoadData(&module, image), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&function, module, "noop"), CUDA_SUCCESS);
	submit(function);
	check_count(0);
	CHECK_EQ(cuModuleUnload(module), CUDA_SUCCESS);
	CHECK_EQ(cuDevicePrimaryCtxRelease(0), CUDA_SUCCESS);
	return (t_done("context profiler controls"));
}

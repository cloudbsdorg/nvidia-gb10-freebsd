/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * launch_test_concurrency.c - a launch in flight: a long kernel blocks no
 * other module call, and the unload of its module waits for it.
 */
#include <pthread.h>
#include <time.h>

#include "cuda_internal.h"
#include "t_shared.h"
#include "launch_test_internal.h"

static struct {
	pthread_mutex_t lock;
	pthread_cond_t cond;
	int entered, released, unloaded;
	CUcontext ctx;
	CUmodule module;
	CUfunction function;
	CUresult launch_result;
} fl = { PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, 0, 0, 0, NULL,
    NULL, NULL, CUDA_ERROR_UNKNOWN };

/* The executor of a kernel that runs until the test lets it go. */
static CUresult
blocking_executor(const cuda_launch_request *r, void *user)
{
	(void)r;
	(void)user;
	pthread_mutex_lock(&fl.lock);
	fl.entered = 1;
	pthread_cond_broadcast(&fl.cond);
	while (!fl.released)
		pthread_cond_wait(&fl.cond, &fl.lock);
	pthread_mutex_unlock(&fl.lock);
	return (CUDA_SUCCESS);
}

static void *
launch_thread(void *arg)
{
	(void)arg;
	cuCtxSetCurrent(fl.ctx);
	fl.launch_result = OK_LAUNCH(fl.function, NULL);
	return (NULL);
}

static void *
unload_thread(void *arg)
{
	(void)arg;
	cuModuleUnload(fl.module);
	pthread_mutex_lock(&fl.lock);
	fl.unloaded = 1;
	pthread_cond_broadcast(&fl.cond);
	pthread_mutex_unlock(&fl.lock);
	return (NULL);
}

/* A long kernel blocks no other module call, and the unload of its module
 * waits for it. */
void
check_launch_in_flight(void)
{
	pthread_t launcher, unloader;
	struct timespec pause = { 0, 200 * 1000 * 1000 };
	CUfunction other = NULL;
	CUdeviceptr g = 0;
	int unloaded_early;

	LAUNCH_TEST_T_DONE_IS_USED();
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&fl.ctx, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(fl.ctx), CUDA_SUCCESS);
	fl.module = load(vecadd_ptx);
	CHECK_EQ(cuModuleGetFunction(&fl.function, fl.module, "noargs"),
	    CUDA_SUCCESS);
	cuda_fake_set_executor(blocking_executor, NULL);
	CHECK_EQ(pthread_create(&launcher, NULL, launch_thread, NULL), 0);
	pthread_mutex_lock(&fl.lock);
	while (!fl.entered)
		pthread_cond_wait(&fl.cond, &fl.lock);
	pthread_mutex_unlock(&fl.lock);
	/* the kernel is running: other module calls do not wait for it */
	CHECK_EQ(cuModuleGetFunction(&other, fl.module, "vecadd"), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetGlobal(&g, NULL, fl.module, "counter"), CUDA_SUCCESS);
	CHECK_EQ(pthread_create(&unloader, NULL, unload_thread, NULL), 0);
	nanosleep(&pause, NULL);
	pthread_mutex_lock(&fl.lock);
	unloaded_early = fl.unloaded;
	fl.released = 1;
	pthread_cond_broadcast(&fl.cond);
	pthread_mutex_unlock(&fl.lock);
	CHECK_EQ(unloaded_early, 0);	/* the unload waited for the launch */
	pthread_join(launcher, NULL);
	pthread_join(unloader, NULL);
	CHECK_EQ(fl.launch_result, CUDA_SUCCESS);
	CHECK_EQ(fl.unloaded, 1);
	CHECK_EQ(cuModuleGetFunction(&other, fl.module, "vecadd"),
	    CUDA_ERROR_INVALID_HANDLE);
	cuda_fake_set_executor(NULL, NULL);
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(fl.ctx), CUDA_SUCCESS);
}

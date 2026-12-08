/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
/* api_test_threads.c - the threads mode of the api_test program: the
 * contexts of two devices across two threads.
 */
#include <string.h>

#include <cuda.h>
#include <pthread.h>
#include "t_shared.h"
#include "api_test_internal.h"

struct thread_case {
	CUdevice dev;
	CUcontext expected;
	CUresult retain_result;
	CUresult set_result;
	CUresult get_result;
	CUresult release_result;
	CUcontext retained;
	CUdevice from_ctx;
	int initial_was_null;
};

static void *
context_thread(void *arg)
{
	struct thread_case *tc = arg;
	CUcontext current = (CUcontext)&current;

	tc->initial_was_null = 0;
	if (cuCtxGetCurrent(&current) == CUDA_SUCCESS && current == NULL)
		tc->initial_was_null = 1;
	tc->retain_result = cuDevicePrimaryCtxRetain(&tc->retained, tc->dev);
	tc->set_result = cuCtxSetCurrent(tc->retained);
	tc->get_result = cuCtxGetDevice(&tc->from_ctx);
	tc->release_result = cuDevicePrimaryCtxRelease(tc->dev);
	return (NULL);
}

int
threads_test(void)
{
	struct thread_case a, b;
	CUcontext c0 = NULL, c1 = NULL, current = NULL;
	CUdevice dev = -1;
	pthread_t thread;
	int count = 0;

	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuDeviceGetCount(&count), CUDA_SUCCESS);
	CHECK_EQ(count, 2);
	CHECK_EQ(cuDevicePrimaryCtxRetain(&c0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuDevicePrimaryCtxRetain(&c1, 1), CUDA_SUCCESS);
	CHECK(c0 != NULL && c1 != NULL && c0 != c1);
	CHECK_EQ(cuCtxSetCurrent(c0), CUDA_SUCCESS);

	memset(&a, 0, sizeof(a));
	a.dev = 1;
	a.expected = c1;
	a.from_ctx = -1;
	CHECK_EQ(pthread_create(&thread, NULL, context_thread, &a), 0);
	CHECK_EQ(pthread_join(thread, NULL), 0);
	CHECK_EQ(a.initial_was_null, 1);
	CHECK_EQ(a.retain_result, CUDA_SUCCESS);
	CHECK(a.retained == a.expected);
	CHECK_EQ(a.set_result, CUDA_SUCCESS);
	CHECK_EQ(a.get_result, CUDA_SUCCESS);
	CHECK_EQ(a.from_ctx, 1);
	CHECK_EQ(a.release_result, CUDA_SUCCESS);
	CHECK_EQ(cuCtxGetCurrent(&current), CUDA_SUCCESS);
	CHECK(current == c0);
	CHECK_EQ(cuCtxGetDevice(&dev), CUDA_SUCCESS);
	CHECK_EQ(dev, 0);

	memset(&b, 0, sizeof(b));
	b.dev = 0;
	b.expected = c0;
	b.from_ctx = -1;
	CHECK_EQ(pthread_create(&thread, NULL, context_thread, &b), 0);
	CHECK_EQ(pthread_join(thread, NULL), 0);
	CHECK_EQ(b.initial_was_null, 1);
	CHECK_EQ(b.retain_result, CUDA_SUCCESS);
	CHECK(b.retained == b.expected);
	CHECK_EQ(b.set_result, CUDA_SUCCESS);
	CHECK_EQ(b.get_result, CUDA_SUCCESS);
	CHECK_EQ(b.from_ctx, 0);
	CHECK_EQ(b.release_result, CUDA_SUCCESS);
	CHECK_EQ(cuCtxGetCurrent(&current), CUDA_SUCCESS);
	CHECK(current == c0);
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	CHECK_EQ(cuDevicePrimaryCtxRelease(0), CUDA_SUCCESS);
	CHECK_EQ(cuDevicePrimaryCtxRelease(1), CUDA_SUCCESS);
	return (t_done("api contexts across two threads"));
}

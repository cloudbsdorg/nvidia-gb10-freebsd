/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include <pthread.h>
#include "t.h"

#ifdef CUDA_NATIVE_TESTING
void cuda_test_context_stack_oom(void);
#endif

enum { FIRST_DEVICE = 0, BAD_DEVICE = -1 };

static void
expect_current(CUcontext expected)
{
	CUcontext current = NULL;

	CHECK_EQ(cuCtxGetCurrent(&current), CUDA_SUCCESS);
	CHECK(current == expected);
}

/* The parent waits throughout, so the test counters are never shared
 * concurrently. Leave one frame for the thread destructor. */
static void *
other_thread(void *arg)
{
	expect_current(NULL);
	CHECK_EQ(cuCtxPushCurrent(arg), CUDA_SUCCESS);
	CHECK_EQ(cuCtxPushCurrent(arg), CUDA_SUCCESS);
	expect_current(arg);
	return (NULL);
}

/* The registry can reuse a primary handle. A saved binding from the
 * released generation must not reappear after another thread retains it. */
static void *
replace_primary(void *arg)
{
	CUcontext *replacement = arg;

	CHECK_EQ(cuDevicePrimaryCtxRelease(FIRST_DEVICE), CUDA_SUCCESS);
	CHECK_EQ(cuDevicePrimaryCtxRetain(replacement, FIRST_DEVICE), CUDA_SUCCESS);
	return (NULL);
}

int
main(void)
{
	CUcontext first = NULL, second = NULL, popped = NULL;
	const unsigned int incompatible = CU_CTX_SCHED_SPIN | CU_CTX_SCHED_YIELD;
	const char *name = NULL;
	pthread_t thread;
	int error;

	CHECK_EQ(cuCtxPushCurrent((CUcontext)&first), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuCtxPopCurrent(&popped), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuDevicePrimaryCtxSetFlags(FIRST_DEVICE, CU_CTX_SCHED_AUTO),
	    CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	CHECK_EQ(cuDevicePrimaryCtxSetFlags(BAD_DEVICE, CU_CTX_SCHED_AUTO),
	    CUDA_ERROR_INVALID_DEVICE);
	CHECK_EQ(cuDevicePrimaryCtxSetFlags(FIRST_DEVICE, incompatible),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuDevicePrimaryCtxSetFlags(FIRST_DEVICE,
	    CU_CTX_SCHED_SPIN | CU_CTX_SCHED_BLOCKING_SYNC),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuDevicePrimaryCtxSetFlags(FIRST_DEVICE, ~0U),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuDevicePrimaryCtxSetFlags(FIRST_DEVICE, CU_CTX_SCHED_SPIN),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(cuDevicePrimaryCtxSetFlags(FIRST_DEVICE, CU_CTX_MAP_HOST),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(cuDevicePrimaryCtxSetFlags(FIRST_DEVICE, CU_CTX_SCHED_AUTO),
	    CUDA_SUCCESS);
	CHECK_EQ(cuDevicePrimaryCtxRetain(&first, FIRST_DEVICE), CUDA_SUCCESS);
	CHECK_EQ(cuDevicePrimaryCtxSetFlags(FIRST_DEVICE, CU_CTX_SCHED_AUTO),
	    CUDA_ERROR_PRIMARY_CONTEXT_ACTIVE);
	CHECK_EQ(cuGetErrorName(CUDA_ERROR_PRIMARY_CONTEXT_ACTIVE, &name),
	    CUDA_SUCCESS);
	CHECK_STR(name, "CUDA_ERROR_PRIMARY_CONTEXT_ACTIVE");
	CHECK_EQ(cuCtxPopCurrent(&popped), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxPushCurrent(NULL), CUDA_ERROR_INVALID_CONTEXT);
#ifdef CUDA_NATIVE_TESTING
	cuda_test_context_stack_oom();
	CHECK_EQ(cuCtxPushCurrent(first), CUDA_ERROR_OUT_OF_MEMORY);
	expect_current(NULL);
#endif
	CHECK_EQ(cuCtxPushCurrent(first), CUDA_SUCCESS);
#ifdef CUDA_NATIVE_TESTING
	cuda_test_context_stack_oom();
	CHECK_EQ(cuCtxPushCurrent(first), CUDA_ERROR_OUT_OF_MEMORY);
	expect_current(first);
#endif
	CHECK_EQ(cuCtxPushCurrent((CUcontext)&second), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxPopCurrent(NULL), CUDA_ERROR_INVALID_VALUE);
	expect_current(first);
#ifdef CUDA_NATIVE_TESTING
	cuda_test_context_stack_oom();
	CHECK_EQ(cuCtxCreate(&second, CU_CTX_SCHED_AUTO, FIRST_DEVICE),
	    CUDA_ERROR_OUT_OF_MEMORY);
	CHECK(second == NULL);
	expect_current(first);
#endif
	CHECK_EQ(cuCtxCreate(&second, CU_CTX_SCHED_AUTO, FIRST_DEVICE), CUDA_SUCCESS);
	expect_current(second);
	CHECK_EQ(cuCtxPopCurrent(&popped), CUDA_SUCCESS);
	CHECK(popped == second);
	expect_current(first);
	CHECK_EQ(cuCtxSetCurrent(second), CUDA_SUCCESS);
	CHECK_EQ(cuCtxPushCurrent(first), CUDA_SUCCESS);
	CHECK_EQ(cuCtxPushCurrent(second), CUDA_SUCCESS);
	CHECK_EQ(cuCtxPopCurrent(&popped), CUDA_SUCCESS);
	CHECK(popped == second);
	expect_current(first);
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	expect_current(second);
	error = pthread_create(&thread, NULL, other_thread, first);
	CHECK_EQ(error, 0);
	if (error == 0)
		CHECK_EQ(pthread_join(thread, NULL), 0);
	expect_current(second);
	CHECK_EQ(cuCtxPushCurrent(second), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(first), CUDA_SUCCESS);
	CHECK_EQ(cuCtxPopCurrent(&popped), CUDA_SUCCESS);
	CHECK(popped == first);
	expect_current(second);
	CHECK_EQ(cuCtxPushCurrent(first), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(second), CUDA_SUCCESS);
	CHECK_EQ(cuCtxPushCurrent(second), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxPopCurrent(&popped), CUDA_SUCCESS);
	CHECK(popped == first);
	expect_current(NULL);
	CHECK_EQ(cuCtxPopCurrent(&popped), CUDA_ERROR_INVALID_CONTEXT);
	CHECK(popped == first);
	CHECK_EQ(cuCtxSetCurrent(first), CUDA_SUCCESS);
	CHECK_EQ(cuCtxPushCurrent(first), CUDA_SUCCESS);
	error = pthread_create(&thread, NULL, replace_primary, &first);
	CHECK_EQ(error, 0);
	if (error == 0)
		CHECK_EQ(pthread_join(thread, NULL), 0);
	expect_current(NULL);
	CHECK_EQ(cuCtxPopCurrent(&popped), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxSetCurrent(first), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	CHECK_EQ(cuDevicePrimaryCtxRelease(FIRST_DEVICE), CUDA_SUCCESS);
	CHECK_EQ(cuDevicePrimaryCtxSetFlags(FIRST_DEVICE, CU_CTX_SCHED_AUTO),
	    CUDA_SUCCESS);
	return (t_done("context stack"));
}

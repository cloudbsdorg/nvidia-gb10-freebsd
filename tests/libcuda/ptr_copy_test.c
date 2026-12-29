/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * ptr_copy_test.c - the copies and the fills on a stream: the arguments of
 * the calls, what they carry and the order a copy on a stream keeps.
 *
 * The file is part of the translation unit of ptr_test.c, which includes it
 * after the fixtures it shares with it: it is not a program of its own and
 * it does not compile alone.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cuda.h>
#include "cuda_internal.h"
#include "cuda_sync_internal.h"
#include "stream_waiter.h"
#include "t.h"

/* The memory the waiter copies, on the stream it names. */
static CUdeviceptr waiter_device;
static unsigned char waiter_byte;

static int
call_copy_async(struct waiter *w)
{
	return ((int)cuMemcpyHtoDAsync(waiter_device, &waiter_byte, 1, w->stream));
}

static void
check_async_arguments(void)
{
	CUdeviceptr d = 0;
	CUstream dead = NULL, other = NULL;
	unsigned char byte = PATTERN;

	CHECK_EQ(cuMemAlloc(&d, BYTES), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx2), CUDA_SUCCESS);
	CHECK_EQ(cuStreamCreate(&other, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuStreamCreate(&dead, 0), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(dead), CUDA_SUCCESS);
	async_calls(d, dead, CUDA_ERROR_INVALID_HANDLE);
	async_calls(d, BOGUS_STREAM, CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuMemcpyHtoDAsync(d, &byte, 1, other), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuMemsetD8Async(d, 0, 1, other), CUDA_ERROR_INVALID_CONTEXT);
	/* The arguments of the call without a stream are the ones of the
	 * call with one. */
	CHECK_EQ(cuMemcpyHtoDAsync(d, NULL, 1, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyDtoHAsync(NULL, d, 1, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyHtoDAsync(BOGUS_ADDRESS, &byte, 1, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyDtoHAsync(&byte, BOGUS_ADDRESS, 1, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyDtoDAsync(d, BOGUS_ADDRESS, 1, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyDtoDAsync(d, d + BYTES - 1, 2, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemsetD8Async(BOGUS_ADDRESS, 0, 1, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemsetD8Async(d, 0, BYTES + 1, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemsetD32Async(d, 0, BYTES, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyAsync(BOGUS_ADDRESS, (CUdeviceptr)(uintptr_t)&byte, 1,
	    NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "cuMemHostRegister") != NULL);
	CHECK_EQ(cuMemcpyAsync(0, d, 1, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyAsync(d, 0, 1, NULL), CUDA_ERROR_INVALID_VALUE);
	/* A count of nothing is nothing. */
	CHECK_EQ(cuMemcpyHtoDAsync(d, &byte, 0, NULL), CUDA_SUCCESS);
	CHECK_EQ(cuMemsetD8Async(d, 0, 0, NULL), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx2), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(other), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(d), CUDA_SUCCESS);
	/* A freed device address names nothing: no copy. */
	CHECK_EQ(cuMemcpyAsync(d, d, 1, NULL), CUDA_ERROR_INVALID_VALUE);
}

static void
check_async_data(void)
{
	unsigned char *host = malloc(BYTES), *back = malloc(BYTES);
	unsigned char *other = malloc(BYTES);
	CUdeviceptr a = 0, b = 0;
	CUstream s = NULL;
	unsigned int word = 0;

	memset(host, PATTERN, BYTES);
	memset(other, 0, BYTES);
	CHECK_EQ(cuMemAlloc(&a, BYTES), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&b, BYTES), CUDA_SUCCESS);
	CHECK_EQ(cuStreamCreate(&s, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyHtoDAsync(a, host, BYTES, s), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoDAsync(b, a, BYTES, s), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoHAsync(back, b, BYTES, s), CUDA_SUCCESS);
	CHECK_EQ(memcmp(host, back, BYTES), 0);
	CHECK_EQ(cuMemsetD8Async(a, 0, BYTES, NULL), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoH(back, a, BYTES), CUDA_SUCCESS);
	CHECK_EQ(memcmp(other, back, BYTES), 0);
	CHECK_EQ(cuMemsetD32Async(a, FILL32, BYTES / sizeof(word), s),
	    CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoH(&word, a + 8, sizeof(word)), CUDA_SUCCESS);
	CHECK_EQ(word, FILL32);
	/* The generic copy takes the direction from the addresses. */
	CHECK_EQ(cuMemcpyAsync(a, (CUdeviceptr)(uintptr_t)host, BYTES, s),
	    CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyAsync((CUdeviceptr)(uintptr_t)back, a, BYTES, s),
	    CUDA_SUCCESS);
	CHECK_EQ(memcmp(host, back, BYTES), 0);
	CHECK_EQ(cuMemcpyAsync(b, a, BYTES, NULL), CUDA_SUCCESS);
	memset(back, 0, BYTES);
	/* Two addresses of the program's own are no copy of the library's; one
	 * of them registered is. */
	CHECK_EQ(cuMemcpyAsync((CUdeviceptr)(uintptr_t)back,
	    (CUdeviceptr)(uintptr_t)host, BYTES, s), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemHostRegister(host, BYTES, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyAsync((CUdeviceptr)(uintptr_t)back,
	    (CUdeviceptr)(uintptr_t)host, BYTES, s), CUDA_SUCCESS);
	CHECK_EQ(memcmp(host, back, BYTES), 0);
	CHECK_EQ(cuMemHostUnregister(host), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(s), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(a), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(b), CUDA_SUCCESS);
	free(other);
	free(back);
	free(host);
}

/* A copy on a stream waits for the work queued on the stream before it. */
static void
check_async_order(void)
{
	struct waiter w = { .context = ctx };
	CUstream s = NULL;
	CUevent e = NULL;
	unsigned char byte = 0;

	CHECK_EQ(cuMemAlloc(&waiter_device, BYTES), CUDA_SUCCESS);
	CHECK_EQ(cuStreamCreate(&s, 0), CUDA_SUCCESS);
	CHECK_EQ(cuEventCreate(&e, 0), CUDA_SUCCESS);
	waiter_byte = PATTERN;
	cuda_fake_sync_hold(1);
	CHECK_EQ(cuEventRecord(e, NULL), CUDA_SUCCESS);
	cuda_fake_sync_hold(0);
	CHECK_EQ(cuStreamWaitEvent(s, e, 0), CUDA_SUCCESS);
	w.stream = s;
	waiter_start(&w, call_copy_async);
	settle();
	CHECK_EQ(waiter_through(&w), 0);
	CHECK_EQ(cuMemcpyDtoH(&byte, waiter_device, 1), CUDA_SUCCESS);
	CHECK_EQ(byte, 0);
	cuda_fake_sync_release();
	waiter_join(&w);
	CHECK_EQ(w.result, CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoH(&byte, waiter_device, 1), CUDA_SUCCESS);
	CHECK_EQ(byte, PATTERN);
	CHECK_EQ(cuEventDestroy(e), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(s), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(waiter_device), CUDA_SUCCESS);
}

/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * stream_test.c - the streams and the events of libcuda on the fake
 * backend: the contract of each call and every error path of it.  The
 * ordering, the time of an event, the threads and the teardown are in
 * stream_order_test.c.
 *
 * Usage: stream_test preinit | main
 * "preinit" runs in a process of its own: it needs a library that was never
 * initialized.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cuda.h>
#include "cuda_internal.h"
#include "cuda_sync_internal.h"
#include "t.h"

/* A pointer that names no stream and no event of the library. */
#define BOGUS_HANDLE ((void *)(uintptr_t)0x1000)
/* A flag bit no stream and no event knows. */
#define UNKNOWN_FLAG 0x80U

static CUcontext ctx, ctx2;

/* Every call that needs a context, with none usable: the library was never
 * initialized (CUDA_ERROR_NOT_INITIALIZED) or the thread has no context
 * (CUDA_ERROR_INVALID_CONTEXT). */
static void
check_all_refuse(CUresult want)
{
	CUstream s = NULL;
	CUevent e = NULL;
	float ms;
	int lo, hi;

	CHECK_EQ(cuStreamCreate(&s, 0), want);
	CHECK_EQ(cuStreamCreateWithPriority(&s, 0, 0), want);
	CHECK_EQ(cuStreamDestroy(BOGUS_HANDLE), want);
	CHECK_EQ(cuStreamSynchronize(NULL), want);
	CHECK_EQ(cuStreamQuery(NULL), want);
	CHECK_EQ(cuStreamWaitEvent(NULL, BOGUS_HANDLE, 0), want);
	CHECK_EQ(cuCtxGetStreamPriorityRange(&lo, &hi), want);
	CHECK_EQ(cuEventCreate(&e, 0), want);
	CHECK_EQ(cuEventDestroy(BOGUS_HANDLE), want);
	CHECK_EQ(cuEventRecord(BOGUS_HANDLE, NULL), want);
	CHECK_EQ(cuEventSynchronize(BOGUS_HANDLE), want);
	CHECK_EQ(cuEventQuery(BOGUS_HANDLE), want);
	CHECK_EQ(cuEventElapsedTime(&ms, BOGUS_HANDLE, BOGUS_HANDLE), want);
}

static void
check_no_context(void)
{
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	check_all_refuse(CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
}

static void
check_stream_create(void)
{
	CUstream s = NULL, t = NULL;
	int lo = 99, hi = 99;

	CHECK_EQ(cuStreamCreate(NULL, 0), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuStreamCreateWithPriority(NULL, 0, 0),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuStreamCreate(&s, UNKNOWN_FLAG), CUDA_ERROR_INVALID_VALUE);
	CHECK(s == NULL);
	CHECK(strstr(cudaNativeFailureReason(), "CU_STREAM_NON_BLOCKING") != NULL);
	CHECK_EQ(cuStreamCreate(&s, CU_STREAM_DEFAULT), CUDA_SUCCESS);
	CHECK(s != NULL);
	CHECK_EQ(cuStreamCreate(&t, CU_STREAM_NON_BLOCKING), CUDA_SUCCESS);
	CHECK(t != NULL && t != s);
	CHECK_EQ(cuStreamDestroy(s), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(t), CUDA_SUCCESS);
	/* The range: a lower number is a higher priority. */
	CHECK_EQ(cuCtxGetStreamPriorityRange(&lo, &hi), CUDA_SUCCESS);
	CHECK_EQ(lo, CU_STREAM_PRIORITY_LEAST);
	CHECK_EQ(hi, CU_STREAM_PRIORITY_GREATEST);
	CHECK(hi < lo);
	CHECK_EQ(cuCtxGetStreamPriorityRange(NULL, NULL), CUDA_SUCCESS);
	/* A priority outside the range is taken into it. */
	CHECK_EQ(cuStreamCreateWithPriority(&s, 0, hi), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(s), CUDA_SUCCESS);
	CHECK_EQ(cuStreamCreateWithPriority(&s, 0, hi - 100), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(s), CUDA_SUCCESS);
	CHECK_EQ(cuStreamCreateWithPriority(&s, 0, lo + 100), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(s), CUDA_SUCCESS);
	CHECK_EQ(cuStreamCreateWithPriority(&s, UNKNOWN_FLAG, 0),
	    CUDA_ERROR_INVALID_VALUE);
}

static void
check_stream_handles(void)
{
	CUstream s = NULL;

	CHECK_EQ(cuStreamCreate(&s, 0), CUDA_SUCCESS);
	CHECK_EQ(cuStreamSynchronize(s), CUDA_SUCCESS);
	CHECK_EQ(cuStreamQuery(s), CUDA_SUCCESS);
	/* The default stream: waited for and queried, never destroyed. */
	CHECK_EQ(cuStreamSynchronize(NULL), CUDA_SUCCESS);
	CHECK_EQ(cuStreamQuery(NULL), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(NULL), CUDA_ERROR_INVALID_HANDLE);
	CHECK(strstr(cudaNativeFailureReason(), "default stream") != NULL);
	/* A handle that is not a live stream. */
	CHECK_EQ(cuStreamSynchronize(BOGUS_HANDLE), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuStreamQuery(BOGUS_HANDLE), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuStreamDestroy(BOGUS_HANDLE), CUDA_ERROR_INVALID_HANDLE);
	/* A destroyed stream is not a live stream: every call refuses it, a second destroy
	 * included. */
	CHECK_EQ(cuStreamDestroy(s), CUDA_SUCCESS);
	CHECK_EQ(cuStreamSynchronize(s), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuStreamQuery(s), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuStreamDestroy(s), CUDA_ERROR_INVALID_HANDLE);
	CHECK(strstr(cudaNativeFailureReason(), "destroyed") != NULL);
	CHECK_EQ(cuStreamWaitEvent(s, BOGUS_HANDLE, 0),
	    CUDA_ERROR_INVALID_HANDLE);
}

static void
check_event_create(void)
{
	CUevent e = NULL, f = NULL;

	CHECK_EQ(cuEventCreate(NULL, 0), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuEventCreate(&e, UNKNOWN_FLAG), CUDA_ERROR_INVALID_VALUE);
	CHECK(e == NULL);
	CHECK(strstr(cudaNativeFailureReason(), "CU_EVENT_DISABLE_TIMING") != NULL);
	CHECK_EQ(cuEventCreate(&e, CU_EVENT_INTERPROCESS),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK(strstr(cudaNativeFailureReason(), "drop CU_EVENT_INTERPROCESS") != NULL);
	CHECK_EQ(cuEventCreate(&e, CU_EVENT_DEFAULT), CUDA_SUCCESS);
	CHECK_EQ(cuEventCreate(&f, CU_EVENT_BLOCKING_SYNC |
	    CU_EVENT_DISABLE_TIMING), CUDA_SUCCESS);
	CHECK(e != NULL && f != NULL && e != f);
	CHECK_EQ(cuEventDestroy(e), CUDA_SUCCESS);
	CHECK_EQ(cuEventDestroy(f), CUDA_SUCCESS);
}

static void
check_event_handles(void)
{
	CUevent e = NULL;
	CUstream s = NULL;
	float ms = 0;

	CHECK_EQ(cuEventCreate(&e, 0), CUDA_SUCCESS);
	CHECK_EQ(cuStreamCreate(&s, 0), CUDA_SUCCESS);
	/* Null and bogus handles. */
	CHECK_EQ(cuEventDestroy(NULL), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuEventDestroy(BOGUS_HANDLE), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuEventRecord(NULL, NULL), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuEventRecord(BOGUS_HANDLE, NULL), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuEventRecord(e, BOGUS_HANDLE), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuEventSynchronize(NULL), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuEventSynchronize(BOGUS_HANDLE), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuEventQuery(NULL), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuEventQuery(BOGUS_HANDLE), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuEventElapsedTime(NULL, e, e), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuEventElapsedTime(&ms, NULL, e), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuEventElapsedTime(&ms, e, NULL), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuEventElapsedTime(&ms, BOGUS_HANDLE, e),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuEventElapsedTime(&ms, e, BOGUS_HANDLE),
	    CUDA_ERROR_INVALID_HANDLE);
	/* A stream that is destroyed cannot be recorded on. */
	CHECK_EQ(cuStreamDestroy(s), CUDA_SUCCESS);
	CHECK_EQ(cuEventRecord(e, s), CUDA_ERROR_INVALID_HANDLE);
	/* A destroyed event is not a live event: a second destroy included. */
	CHECK_EQ(cuEventDestroy(e), CUDA_SUCCESS);
	CHECK_EQ(cuEventDestroy(e), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuEventRecord(e, NULL), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuEventSynchronize(e), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuEventQuery(e), CUDA_ERROR_INVALID_HANDLE);
	CHECK(strstr(cudaNativeFailureReason(), "destroyed") != NULL);
}

/* An event that was never recorded is reached at once, as in the
 * reference; it has no time. */
static void
check_unrecorded(void)
{
	CUevent e = NULL, f = NULL;
	CUstream s = NULL;
	float ms = 7.0f;

	CHECK_EQ(cuEventCreate(&e, 0), CUDA_SUCCESS);
	CHECK_EQ(cuEventCreate(&f, 0), CUDA_SUCCESS);
	CHECK_EQ(cuStreamCreate(&s, 0), CUDA_SUCCESS);
	CHECK_EQ(cuEventQuery(e), CUDA_SUCCESS);
	CHECK_EQ(cuEventSynchronize(e), CUDA_SUCCESS);
	CHECK_EQ(cuStreamWaitEvent(s, e, 0), CUDA_SUCCESS);
	CHECK_EQ(cuEventElapsedTime(&ms, e, f), CUDA_ERROR_INVALID_HANDLE);
	CHECK(strstr(cudaNativeFailureReason(), "record it with cuEventRecord") != NULL);
	CHECK_EQ(cuEventRecord(e, s), CUDA_SUCCESS);
	CHECK_EQ(cuEventElapsedTime(&ms, e, f), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuEventElapsedTime(&ms, f, e), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuEventDestroy(e), CUDA_SUCCESS);
	CHECK_EQ(cuEventDestroy(f), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(s), CUDA_SUCCESS);
}

static void
check_wait_event_arguments(void)
{
	CUevent e = NULL;
	CUstream s = NULL;

	CHECK_EQ(cuEventCreate(&e, 0), CUDA_SUCCESS);
	CHECK_EQ(cuStreamCreate(&s, 0), CUDA_SUCCESS);
	CHECK_EQ(cuStreamWaitEvent(s, e, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "wait flags") != NULL);
	CHECK(strstr(cudaNativeFailureReason(), "pass 0") != NULL);
	CHECK_EQ(cuStreamWaitEvent(s, NULL, 0), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuStreamWaitEvent(s, BOGUS_HANDLE, 0),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuStreamWaitEvent(BOGUS_HANDLE, e, 0),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuEventRecord(e, NULL), CUDA_SUCCESS);
	CHECK_EQ(cuStreamWaitEvent(s, e, CU_EVENT_WAIT_DEFAULT), CUDA_SUCCESS);
	CHECK_EQ(cuStreamWaitEvent(NULL, e, 0), CUDA_SUCCESS);
	CHECK_EQ(cuStreamSynchronize(s), CUDA_SUCCESS);
	CHECK_EQ(cuEventDestroy(e), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(s), CUDA_SUCCESS);
}

static void
check_names(void)
{
	const char *name = NULL, *text = NULL;

	CHECK_EQ(cuGetErrorName(CUDA_ERROR_NOT_READY, &name), CUDA_SUCCESS);
	CHECK_STR(name, "CUDA_ERROR_NOT_READY");
	CHECK_EQ(cuGetErrorString(CUDA_ERROR_NOT_READY, &text), CUDA_SUCCESS);
	CHECK(text != NULL && *text != '\0');
	CHECK_EQ(CUDA_ERROR_NOT_READY, 600);
}

int
main(int argc, char **argv)
{
	if (argc < 2) {
		fprintf(stderr, "usage: stream_test preinit|main\n");
		return (2);
	}
	if (strcmp(argv[1], "preinit") == 0) {
		check_all_refuse(CUDA_ERROR_NOT_INITIALIZED);
		return (t_done("stream_test preinit"));
	}
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&ctx, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&ctx2, 0, 0), CUDA_SUCCESS);
	/* Restore the first binding before testing an empty stack. */
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	check_no_context();
	check_stream_create();
	check_stream_handles();
	check_event_create();
	check_event_handles();
	check_unrecorded();
	check_wait_event_arguments();
	check_names();
	CHECK_EQ(cuda_fake_sync_live(), 0);
	CHECK_EQ(cuCtxDestroy(ctx2), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	return (t_done("stream_test"));
}

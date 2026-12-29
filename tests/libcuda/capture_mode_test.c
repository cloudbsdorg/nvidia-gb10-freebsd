/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include <limits.h>
#include <pthread.h>
#include "t.h"

static void *
child(void *arg)
{
	CUstreamCaptureMode mode = CU_STREAM_CAPTURE_MODE_RELAXED;

	(void)arg;
	CHECK_EQ(cuThreadExchangeStreamCaptureMode(&mode), CUDA_SUCCESS);
	CHECK_EQ(mode, CU_STREAM_CAPTURE_MODE_GLOBAL);
	return (NULL);
}

static void
check_modes(void)
{
	CUstreamCaptureMode mode = CU_STREAM_CAPTURE_MODE_THREAD_LOCAL;
	pthread_t thread;
	int error;

	CHECK_EQ(cuThreadExchangeStreamCaptureMode(NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuThreadExchangeStreamCaptureMode(&mode), CUDA_SUCCESS);
	CHECK_EQ(mode, CU_STREAM_CAPTURE_MODE_GLOBAL);
	error = pthread_create(&thread, NULL, child, NULL);
	CHECK_EQ(error, 0);
	if (error == 0)
		CHECK_EQ(pthread_join(thread, NULL), 0);
	mode = (CUstreamCaptureMode)UINT_MAX;
	CHECK_EQ(cuThreadExchangeStreamCaptureMode(&mode), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(mode, (CUstreamCaptureMode)UINT_MAX);
	mode = CU_STREAM_CAPTURE_MODE_RELAXED;
	CHECK_EQ(cuThreadExchangeStreamCaptureMode(&mode), CUDA_SUCCESS);
	CHECK_EQ(mode, CU_STREAM_CAPTURE_MODE_THREAD_LOCAL);
	mode = CU_STREAM_CAPTURE_MODE_GLOBAL;
	CHECK_EQ(cuThreadExchangeStreamCaptureMode(&mode), CUDA_SUCCESS);
	CHECK_EQ(mode, CU_STREAM_CAPTURE_MODE_RELAXED);
}

int
main(void)
{
	CUstreamCaptureMode mode = CU_STREAM_CAPTURE_MODE_GLOBAL;
	CUcontext ctx;
	CUstream stream;
	CUevent event;

	CHECK_EQ(cuThreadExchangeStreamCaptureMode(&mode), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuEventRecordWithFlags(NULL, NULL, CU_EVENT_RECORD_DEFAULT),
	    CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	check_modes();
	CHECK_EQ(cuEventRecordWithFlags(NULL, NULL, CU_EVENT_RECORD_DEFAULT),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxCreate(&ctx, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuStreamCreate(&stream, CU_STREAM_DEFAULT), CUDA_SUCCESS);
	CHECK_EQ(cuEventCreate(&event, CU_EVENT_DEFAULT), CUDA_SUCCESS);
	CHECK_EQ(cuEventRecordWithFlags(NULL, stream, CU_EVENT_RECORD_DEFAULT),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuEventRecordWithFlags(event, stream, UINT_MAX),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuEventRecordWithFlags(event, stream, CU_EVENT_RECORD_DEFAULT),
	    CUDA_SUCCESS);
	CHECK_EQ(cuEventSynchronize(event), CUDA_SUCCESS);
	CHECK_EQ(cuEventRecordWithFlags(event, NULL, CU_EVENT_RECORD_EXTERNAL),
	    CUDA_SUCCESS);
	CHECK_EQ(cuEventQuery(event), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(stream), CUDA_SUCCESS);
	CHECK_EQ(cuEventRecordWithFlags(event, stream, CU_EVENT_RECORD_EXTERNAL),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuEventDestroy(event), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	return (t_done("Capture mode and event flags"));
}

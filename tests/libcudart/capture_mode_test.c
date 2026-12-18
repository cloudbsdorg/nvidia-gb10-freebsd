/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Capture interaction mode is thread-local and can be changed without a GPU.
 */
#include <pthread.h>
#include <stddef.h>

#include <cuda_runtime_api.h>

#include "../libcuda/t.h"

struct exchange {
	enum cudaStreamCaptureMode mode;
	cudaError_t result;
};

static void *
exchange_worker(void *argument)
{
	struct exchange *exchange = argument;

	exchange->result = cudaThreadExchangeStreamCaptureMode(&exchange->mode);
	return (NULL);
}

int
main(void)
{
	const enum cudaStreamCaptureMode invalid_mode =
	    (enum cudaStreamCaptureMode)(cudaStreamCaptureModeRelaxed + 1);
	enum cudaStreamCaptureMode mode = cudaStreamCaptureModeThreadLocal;
	struct exchange exchange = { .mode = cudaStreamCaptureModeRelaxed };
	pthread_t worker;
	int result;

	CHECK_EQ(cudaThreadExchangeStreamCaptureMode(&mode), cudaSuccess);
	CHECK_EQ(mode, cudaStreamCaptureModeGlobal);
	CHECK_EQ(cudaThreadExchangeStreamCaptureMode(NULL), cudaErrorInvalidValue);
	CHECK_EQ(cudaGetLastError(), cudaErrorInvalidValue);
	mode = cudaStreamCaptureModeThreadLocal;
	CHECK_EQ(cudaThreadExchangeStreamCaptureMode(&mode), cudaSuccess);
	CHECK_EQ(mode, cudaStreamCaptureModeThreadLocal);

	mode = invalid_mode;
	CHECK_EQ(cudaThreadExchangeStreamCaptureMode(&mode), cudaErrorInvalidValue);
	CHECK_EQ(mode, invalid_mode);
	CHECK_EQ(cudaGetLastError(), cudaErrorInvalidValue);

	/* The invalid enum leaves the selected mode in place. */
	mode = cudaStreamCaptureModeRelaxed;
	CHECK_EQ(cudaThreadExchangeStreamCaptureMode(&mode), cudaSuccess);
	CHECK_EQ(mode, cudaStreamCaptureModeThreadLocal);
	CHECK_EQ(cudaThreadExchangeStreamCaptureMode(&mode), cudaSuccess);
	CHECK_EQ(mode, cudaStreamCaptureModeRelaxed);

	/* The worker starts at Global and leaves its own mode at Relaxed. */
	result = pthread_create(&worker, NULL, exchange_worker, &exchange);
	CHECK_EQ(result, 0);
	if (result != 0)
		return (t_done("thread capture mode"));
	result = pthread_join(worker, NULL);
	CHECK_EQ(result, 0);
	if (result != 0)
		return (t_done("thread capture mode"));
	CHECK_EQ(exchange.result, cudaSuccess);
	CHECK_EQ(exchange.mode, cudaStreamCaptureModeGlobal);
	mode = cudaStreamCaptureModeGlobal;
	CHECK_EQ(cudaThreadExchangeStreamCaptureMode(&mode), cudaSuccess);
	CHECK_EQ(mode, cudaStreamCaptureModeThreadLocal);
	CHECK_EQ(cudaGetLastError(), cudaSuccess);
	return (t_done("thread capture mode"));
}

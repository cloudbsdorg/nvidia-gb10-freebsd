/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 * The stream capture interaction mode of the calling thread.
 */
#include "cudart_internal.h"

static _Thread_local enum cudaStreamCaptureMode capture_mode =
    cudaStreamCaptureModeGlobal;

cudaError_t
cudaThreadExchangeStreamCaptureMode(enum cudaStreamCaptureMode *mode)
{
	enum cudaStreamCaptureMode requested;

	if (mode == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the capture interaction mode pointer is null"));
	requested = *mode;
	switch (requested) {
	case cudaStreamCaptureModeGlobal:
	case cudaStreamCaptureModeThreadLocal:
	case cudaStreamCaptureModeRelaxed:
		*mode = capture_mode;
		capture_mode = requested;
		return (cudaSuccess);
	default:
		return (cudart_fail(cudaErrorInvalidValue,
		    "the requested capture interaction mode is invalid"));
	}
}

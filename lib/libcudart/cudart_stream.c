/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The streams and the events of the runtime.  A stream and an event of the
 * runtime are the stream and the event of the driver: the handle the driver
 * makes is the handle the program holds, so the driver's own checks (a
 * destroyed handle, a handle of another context, a time between events that
 * are not recorded) are the checks of the runtime, and the runtime only
 * names them in its own codes.  The one wait of the device,
 * cudaDeviceSynchronize, is answered here too.
 *
 * A call that asks whether work is done (cudaStreamQuery, cudaEventQuery,
 * and the time of events not reached) answers cudaErrorNotReady without
 * recording it as the error of the thread: not being ready is an answer,
 * not a failure.
 */
#include <stddef.h>

#include "cudart_internal.h"

/* The flags the runtime knows.  The driver checks the same sets; the
 * runtime checks first so that a flag it does not know is refused before
 * the driver is asked to start. */
#define STREAM_FLAGS_KNOWN ((unsigned int)cudaStreamNonBlocking)
#define EVENT_FLAGS_KNOWN						\
	((unsigned int)(cudaEventBlockingSync | cudaEventDisableTiming | \
	    cudaEventInterprocess))

/* The priority of a stream made without one: the least priority. */
#define STREAM_PRIORITY_DEFAULT 0

/* The result of a call of the driver that waits or asks: success, not
 * ready (an answer), or a failure with its reason. */
static cudaError_t
poll_result(CUresult result, const char *what)
{
	if (result == CUDA_SUCCESS)
		return (cudaSuccess);
	if (result == CUDA_ERROR_NOT_READY)
		return (cudaErrorNotReady);
	return (cudart_driver_fail(result, what));
}

/* The driver ready and the context of the thread's device current. */
static cudaError_t
stream_ready(void)
{
	cudaError_t status;

	status = cudart_driver_ready();
	if (status != cudaSuccess)
		return (status);
	return (cudart_context_ensure(NULL));
}

cudaError_t
cudaStreamCreateWithPriority(cudaStream_t *stream, unsigned int flags,
    int priority)
{
	cudaError_t status;

	if (stream == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the stream output pointer is null"));
	if ((flags & ~STREAM_FLAGS_KNOWN) != 0)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the stream flags are not ones the runtime knows"));
	status = stream_ready();
	if (status != cudaSuccess)
		return (status);
	return (poll_result(cuStreamCreateWithPriority(stream, flags,
	    priority), "the driver could not create the stream"));
}

cudaError_t
cudaStreamCreateWithFlags(cudaStream_t *stream, unsigned int flags)
{
	return (cudaStreamCreateWithPriority(stream, flags,
	    STREAM_PRIORITY_DEFAULT));
}

cudaError_t
cudaStreamCreate(cudaStream_t *stream)
{
	return (cudaStreamCreateWithPriority(stream, cudaStreamDefault,
	    STREAM_PRIORITY_DEFAULT));
}

cudaError_t
cudaDeviceGetStreamPriorityRange(int *leastPriority, int *greatestPriority)
{
	cudaError_t status;
	int least = 0, greatest = 0;

	status = stream_ready();
	if (status != cudaSuccess)
		return (status);
	status = poll_result(cuCtxGetStreamPriorityRange(&least, &greatest),
	    "the driver did not report the range of the stream priorities");
	if (status != cudaSuccess)
		return (status);
	if (leastPriority != NULL)
		*leastPriority = least;
	if (greatestPriority != NULL)
		*greatestPriority = greatest;
	return (cudaSuccess);
}

/* The Driver API uses a null handle for the legacy default stream. */
static CUstream
legacy_stream_handle(cudaStream_t stream)
{
	return (stream == cudaStreamLegacy ? NULL : stream);
}

cudaError_t
cudaStreamDestroy(cudaStream_t stream)
{
	cudaError_t status;

	status = stream_ready();
	if (status != cudaSuccess)
		return (status);
	return (poll_result(cuStreamDestroy(legacy_stream_handle(stream)),
	    "the driver refused to destroy the stream"));
}

cudaError_t
cudaStreamSynchronize(cudaStream_t stream)
{
	cudaError_t status;

	status = stream_ready();
	if (status != cudaSuccess)
		return (status);
	return (poll_result(cuStreamSynchronize(legacy_stream_handle(stream)),
	    "the driver could not wait for the stream"));
}

cudaError_t
cudaStreamQuery(cudaStream_t stream)
{
	cudaError_t status;

	status = stream_ready();
	if (status != cudaSuccess)
		return (status);
	return (poll_result(cuStreamQuery(legacy_stream_handle(stream)),
	    "the driver could not ask the stream for its state"));
}

cudaError_t
cudaStreamWaitEvent(cudaStream_t stream, cudaEvent_t event,
    unsigned int flags)
{
	cudaError_t status;

	if (flags != cudaEventWaitDefault)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the wait flags are not ones the runtime knows: pass "
		    "cudaEventWaitDefault"));
	status = stream_ready();
	if (status != cudaSuccess)
		return (status);
	return (poll_result(cuStreamWaitEvent(legacy_stream_handle(stream),
	    event, flags),
	    "the driver refused to make the stream wait for the event"));
}

cudaError_t
cudaEventCreateWithFlags(cudaEvent_t *event, unsigned int flags)
{
	cudaError_t status;

	if (event == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the event output pointer is null"));
	if ((flags & ~EVENT_FLAGS_KNOWN) != 0)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the event flags are not ones the runtime knows"));
	if ((flags & cudaEventInterprocess) != 0 &&
	    (flags & cudaEventDisableTiming) == 0)
		return (cudart_fail(cudaErrorInvalidValue,
		    "cudaEventInterprocess requires cudaEventDisableTiming"));
	status = stream_ready();
	if (status != cudaSuccess)
		return (status);
	return (poll_result(cuEventCreate(event, flags),
	    "the driver could not create the event"));
}

cudaError_t
cudaEventCreate(cudaEvent_t *event)
{
	return (cudaEventCreateWithFlags(event, cudaEventDefault));
}

cudaError_t
cudaEventDestroy(cudaEvent_t event)
{
	cudaError_t status;

	status = stream_ready();
	if (status != cudaSuccess)
		return (status);
	return (poll_result(cuEventDestroy(event),
	    "the driver refused to destroy the event"));
}

cudaError_t
cudaEventRecord(cudaEvent_t event, cudaStream_t stream)
{
	cudaError_t status;

	status = stream_ready();
	if (status != cudaSuccess)
		return (status);
	return (poll_result(cuEventRecord(event, legacy_stream_handle(stream)),
	    "the driver refused to record the event"));
}

cudaError_t
cudaEventSynchronize(cudaEvent_t event)
{
	cudaError_t status;

	status = stream_ready();
	if (status != cudaSuccess)
		return (status);
	return (poll_result(cuEventSynchronize(event),
	    "the driver could not wait for the event"));
}

cudaError_t
cudaEventQuery(cudaEvent_t event)
{
	cudaError_t status;

	status = stream_ready();
	if (status != cudaSuccess)
		return (status);
	return (poll_result(cuEventQuery(event),
	    "the driver could not ask the event for its state"));
}

cudaError_t
cudaEventElapsedTime(float *ms, cudaEvent_t start, cudaEvent_t end)
{
	cudaError_t status;

	if (ms == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the time output pointer is null"));
	status = stream_ready();
	if (status != cudaSuccess)
		return (status);
	return (poll_result(cuEventElapsedTime(ms, start, end),
	    "the driver could not give the time between the events"));
}

cudaError_t
cudaDeviceSynchronize(void)
{
	cudaError_t status;

	/* The driver runs a launch and a copy to its end before the call
	 * returns, so the work of the device that can be outstanding is what
	 * its streams hold: an event not reached, a wait for one.  The call
	 * waits for it, makes the context of the device current, and reports
	 * the error of an earlier launch that failed. */
	status = stream_ready();
	if (status != cudaSuccess)
		return (status);
	return (poll_result(cuCtxSynchronize(),
	    "the driver could not wait for the work of the device"));
}

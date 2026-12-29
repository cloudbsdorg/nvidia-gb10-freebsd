/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The error state of the runtime: the error of the calling thread, the
 * reason of it, and the names and texts of the error codes.
 */
#include <stddef.h>
#include <string.h>

#include "cudart_internal.h"

/* The error of the calling thread.  It is per thread: a failure of one
 * thread is never the error of another. */
static _Thread_local cudaError_t thread_error = cudaSuccess;
/* The reason of the last failure of the calling thread.  It names what the
 * runtime could not do.  The text is copied into the thread's own buffer:
 * a reason the runtime builds on the stack lives only as long as the call
 * that built it. */
static _Thread_local char reason_buffer[1024];
static _Thread_local const char *thread_reason;

/* The sticky error of the process.  A launch that failed on the device, or
 * that touched memory the device does not own, leaves the context unusable:
 * every call that needs the device reports the same error until the device
 * is reset.  The error is of the process, not of a thread, because the
 * context is. */
static _Atomic int sticky_error = cudaSuccess;

typedef struct error_text {
	cudaError_t code;
	const char *name;
	const char *text;
} error_text;

/* The codes the runtime returns.  The values are the ones the public CUDA
 * Runtime API reference documents. */
/* CPD-OFF -- the names and texts of the runtime API codes: a table of data, not logic; the driver has its own table of other codes and other texts, and only the shape of a row repeats */
static const error_text errors[] = {
	{ cudaSuccess, "cudaSuccess", "no error" },
	{ cudaErrorInvalidValue, "cudaErrorInvalidValue",
	    "an argument has an invalid value" },
	{ cudaErrorMemoryAllocation, "cudaErrorMemoryAllocation",
	    "the runtime could not allocate enough memory" },
	{ cudaErrorInitializationError, "cudaErrorInitializationError",
	    "the driver did not initialize" },
	{ cudaErrorInvalidConfiguration, "cudaErrorInvalidConfiguration",
	    "the launch configuration is not valid" },
	{ cudaErrorInvalidMemcpyDirection, "cudaErrorInvalidMemcpyDirection",
	    "the copy kind does not fit the pointers" },
	{ cudaErrorInvalidDeviceFunction, "cudaErrorInvalidDeviceFunction",
	    "no kernel is registered under this host function" },
	{ cudaErrorInvalidKernelImage, "cudaErrorInvalidKernelImage",
	    "the kernel image is not valid" },
	{ cudaErrorNoKernelImageForDevice, "cudaErrorNoKernelImageForDevice",
	    "the fat binary holds no image the device can load" },
	{ cudaErrorInvalidPtx, "cudaErrorInvalidPtx",
	    "the PTX of the kernel is not valid" },
	{ cudaErrorJitCompilerNotFound, "cudaErrorJitCompilerNotFound",
	    "the compiler of the PTX is not installed" },
	{ cudaErrorInvalidSymbol, "cudaErrorInvalidSymbol",
	    "the symbol is not a variable of a registered module" },
	{ cudaErrorSymbolNotFound, "cudaErrorSymbolNotFound",
	    "the module holds no kernel of this name" },
	{ cudaErrorPeerAccessUnsupported, "cudaErrorPeerAccessUnsupported",
	    "the runtime does not implement access between the two devices" },
	{ cudaErrorPeerAccessAlreadyEnabled, "cudaErrorPeerAccessAlreadyEnabled",
	    "the peer access is already enabled" },
	{ cudaErrorPeerAccessNotEnabled, "cudaErrorPeerAccessNotEnabled",
	    "the peer access is not enabled" },
	{ cudaErrorHostMemoryNotRegistered, "cudaErrorHostMemoryNotRegistered",
	    "the host memory is not registered" },
	{ cudaErrorLaunchOutOfResources, "cudaErrorLaunchOutOfResources",
	    "the launch needs more resources than the device has" },
	{ cudaErrorNoDevice, "cudaErrorNoDevice",
	    "no usable compute device is available" },
	{ cudaErrorInvalidDevice, "cudaErrorInvalidDevice",
	    "the device ordinal is not valid" },
	{ cudaErrorInvalidResourceHandle, "cudaErrorInvalidResourceHandle",
	    "the handle is not one the runtime holds" },
	{ cudaErrorNotReady, "cudaErrorNotReady",
	    "the operation is not ready" },
	{ cudaErrorIllegalAddress, "cudaErrorIllegalAddress",
	    "an address is outside the memory of the device" },
	{ cudaErrorInvalidPitchValue, "cudaErrorInvalidPitchValue",
	    "the pitch of the memory is invalid" },
	{ cudaErrorLaunchTimeout, "cudaErrorLaunchTimeout",
	    "the launch did not finish in time" },
	{ cudaErrorLaunchFailure, "cudaErrorLaunchFailure",
	    "the launch failed" },
	{ cudaErrorNotSupported, "cudaErrorNotSupported",
	    "the operation is not supported by the driver" },
	{ cudaErrorGraphExecUpdateFailure, "cudaErrorGraphExecUpdateFailure",
	    "the executable graph could not be updated from the graph" },
	{ cudaErrorHostMemoryAlreadyRegistered, "cudaErrorHostMemoryAlreadyRegistered",
	    "the runtime reports: host memory already registered" },
	{ cudaErrorUnknown, "cudaErrorUnknown",
	    "the driver reported an unknown error" }
};
/* CPD-ON */

/* CPD-OFF -- the lookup and the two getters of a table of codes, once for the driver API and once for the runtime API: the types and the success values differ, and a shared version would be a macro that hides the code */
static const error_text *
error_find(cudaError_t code)
{
	size_t i;

	/* Time: O(number of codes); Space: O(1). */
	for (i = 0; i < sizeof(errors) / sizeof(errors[0]); i++)
		if (errors[i].code == code)
			return (&errors[i]);
	return (NULL);
}
/* CPD-ON */

int
cudart_error_is_sticky(cudaError_t error)
{
	return (error == cudaErrorLaunchFailure ||
	    error == cudaErrorLaunchTimeout || error == cudaErrorIllegalAddress);
}

cudaError_t
cudart_sticky_get(void)
{
	return ((cudaError_t)sticky_error);
}

void
cudart_sticky_clear(void)
{
	sticky_error = cudaSuccess;
}

void
cudart_error_set(cudaError_t error, const char *reason)
{
	size_t length;

	if (cudart_error_is_sticky(error))
		sticky_error = (int)error;
	thread_error = error;
	if (reason == NULL) {
		thread_reason = NULL;
		return;
	}
	/* The reason is copied into the thread's own buffer.  A reason
	 * longer than the buffer is cut short; every reason the runtime
	 * builds is far shorter. */
	length = strlen(reason);
	if (length >= sizeof(reason_buffer))
		length = sizeof(reason_buffer) - 1;
	memcpy(reason_buffer, reason, length);
	reason_buffer[length] = '\0';
	thread_reason = reason_buffer;
}

cudaError_t
cudart_error_last(void)
{
	cudaError_t error = thread_error;

	/* A sticky error the device was reset after is gone. */
	if (cudart_error_is_sticky(error) && cudart_sticky_get() == cudaSuccess)
		error = cudaSuccess;

	/* The read clears the error: the next read reports no error until
	 * the thread fails again.  A sticky error is not cleared by a read:
	 * it is reported again until the device is reset. */
	thread_error = cudaSuccess;
	thread_reason = NULL;
	if (cudart_sticky_get() != cudaSuccess)
		return (cudart_sticky_get());
	return (error);
}

cudaError_t
cudart_error_peek(void)
{
	if (cudart_sticky_get() != cudaSuccess)
		return (cudart_sticky_get());
	if (cudart_error_is_sticky(thread_error))
		return (cudaSuccess);
	return (thread_error);
}

const char *
cudart_error_reason(void)
{
	return (thread_reason);
}

cudaError_t
cudaGetLastError(void)
{
	return (cudart_error_last());
}

cudaError_t
cudaPeekAtLastError(void)
{
	return (cudart_error_peek());
}

/*
 * The two error queries answer about a code; they are not an operation, so
 * they leave the error state of the thread alone.  A thread that asks for
 * the name of a code it does not know still has the error it had.
 */
/* CPD-OFF -- the lookup and the two getters of a table of codes, once for the driver API and once for the runtime API: the types and the success values differ, and a shared version would be a macro that hides the code */
/* The answer for a code the table does not hold, as the reference says. */
static const char unrecognized_text[] = "unrecognized error code";

const char *
cudaGetErrorName(cudaError_t error)
{
	const error_text *entry = error_find(error);

	return (entry != NULL ? entry->name : unrecognized_text);
}

const char *
cudaGetErrorString(cudaError_t error)
{
	const error_text *entry = error_find(error);

	return (entry != NULL ? entry->text : unrecognized_text);
}
/* CPD-ON */

const char *
cudaNativeLastFailureReason(void)
{
	return (cudart_error_reason());
}

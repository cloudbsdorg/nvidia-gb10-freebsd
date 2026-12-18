/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stddef.h>
#include <stdio.h>

#include "cuda_internal.h"

typedef struct error_text {
	CUresult result;
	const char *name;
	const char *description;
} error_text;

/* CPD-OFF -- the names and texts of the driver API codes: a table of data, not logic; the runtime has its own table of other codes and other texts, and only the shape of a row repeats */
static const error_text errors[] = {
	{ CUDA_SUCCESS, "CUDA_SUCCESS", "The operation completed successfully." },
	{ CUDA_ERROR_INVALID_VALUE, "CUDA_ERROR_INVALID_VALUE",
	    "An argument or option has an invalid value." },
	{ CUDA_ERROR_OUT_OF_MEMORY, "CUDA_ERROR_OUT_OF_MEMORY",
	    "The operation could not allocate enough memory." },
	{ CUDA_ERROR_NOT_INITIALIZED, "CUDA_ERROR_NOT_INITIALIZED",
	    "The driver has not been initialized with cuInit." },
	{ CUDA_ERROR_DEINITIALIZED, "CUDA_ERROR_DEINITIALIZED",
	    "The driver is shutting down." },
	{ CUDA_ERROR_NO_DEVICE, "CUDA_ERROR_NO_DEVICE",
	    "No usable compute device is available." },
	{ CUDA_ERROR_INVALID_DEVICE, "CUDA_ERROR_INVALID_DEVICE",
	    "The device ordinal or handle is not valid." },
	{ CUDA_ERROR_INVALID_CONTEXT, "CUDA_ERROR_INVALID_CONTEXT",
	    "The context is absent, inactive, or not valid." },
	{ CUDA_ERROR_ALREADY_MAPPED, "CUDA_ERROR_ALREADY_MAPPED",
	    "Part of the range is mapped already." },
	{ CUDA_ERROR_NOT_MAPPED, "CUDA_ERROR_NOT_MAPPED",
	    "No memory is mapped in the range." },
	{ CUDA_ERROR_NOT_FOUND, "CUDA_ERROR_NOT_FOUND",
	    "The requested symbol or object was not found." },
	{ CUDA_ERROR_NOT_SUPPORTED, "CUDA_ERROR_NOT_SUPPORTED",
	    "The requested operation is not supported by this provider." },
	{ CUDA_ERROR_INVALID_IMAGE, "CUDA_ERROR_INVALID_IMAGE",
	    "The module image is not valid." },
	{ CUDA_ERROR_INVALID_PTX, "CUDA_ERROR_INVALID_PTX",
	    "The PTX text is not valid." },
	{ CUDA_ERROR_JIT_COMPILER_NOT_FOUND, "CUDA_ERROR_JIT_COMPILER_NOT_FOUND",
	    "The PTX compiler is not installed: install it or set CUDA_NATIVE_PTX_COMPILER." },
	{ CUDA_ERROR_INVALID_HANDLE, "CUDA_ERROR_INVALID_HANDLE",
	    "The handle is not valid." },
	{ CUDA_ERROR_NOT_READY, "CUDA_ERROR_NOT_READY",
	    "The asynchronous work is not complete yet." },
	{ CUDA_ERROR_LAUNCH_OUT_OF_RESOURCES, "CUDA_ERROR_LAUNCH_OUT_OF_RESOURCES",
	    "The launch asks for more resources than the device has." },
	{ CUDA_ERROR_LAUNCH_TIMEOUT, "CUDA_ERROR_LAUNCH_TIMEOUT",
	    "The launch did not finish in time." },
	{ CUDA_ERROR_PRIMARY_CONTEXT_ACTIVE, "CUDA_ERROR_PRIMARY_CONTEXT_ACTIVE",
	    "The primary context is already active." },
	{ CUDA_ERROR_HOST_MEMORY_ALREADY_REGISTERED,
	    "CUDA_ERROR_HOST_MEMORY_ALREADY_REGISTERED",
	    "Part of the host memory is registered already." },
	{ CUDA_ERROR_HOST_MEMORY_NOT_REGISTERED,
	    "CUDA_ERROR_HOST_MEMORY_NOT_REGISTERED",
	    "The host memory is not registered." },
	{ CUDA_ERROR_LAUNCH_FAILED, "CUDA_ERROR_LAUNCH_FAILED",
	    "The launch failed." },
	{ CUDA_ERROR_UNKNOWN, "CUDA_ERROR_UNKNOWN",
	    "The driver reported an unknown error." }
};
/* CPD-ON */

/* CPD-OFF -- the lookup and the two getters of a table of codes, once for the driver API and once for the runtime API: the types and the success values differ, and a shared version would be a macro that hides the code */
static const error_text *
find_error(CUresult result)
{
	size_t i;

	for (i = 0; i < sizeof(errors) / sizeof(errors[0]); i++)
		if (errors[i].result == result)
			return (&errors[i]);
	return (NULL);
}

CUresult
cuGetErrorName(CUresult error, const char **pStr)
{
	const error_text *entry;

	if (pStr == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	entry = find_error(error);
	if (entry == NULL) {
		*pStr = NULL;
		return (CUDA_ERROR_INVALID_VALUE);
	}
	*pStr = entry->name;
	return (CUDA_SUCCESS);
}

CUresult
cuGetErrorString(CUresult error, const char **pStr)
{
	const error_text *entry;

	if (pStr == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	entry = find_error(error);
	if (entry == NULL) {
		*pStr = NULL;
		return (CUDA_ERROR_INVALID_VALUE);
	}
	*pStr = entry->description;
	return (CUDA_SUCCESS);
}
/* CPD-ON */

/* The reason of the last failure of the calling thread.  It is per thread:
 * a failure in one thread never names the failure of another one, and a
 * thread that never failed has no reason. */
static __thread char failure_reason[256];

void
cuda_reason_set(const char *text)
{
	if (text == NULL) {
		failure_reason[0] = '\0';
		return;
	}
	snprintf(failure_reason, sizeof(failure_reason), "%s", text);
}

void
cuda_reason_clear(void)
{
	failure_reason[0] = '\0';
}

const char *
cudaNativeFailureReason(void)
{
	return (failure_reason);
}

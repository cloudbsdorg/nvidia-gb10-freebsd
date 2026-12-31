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

#define RESULT_TEXT(symbol, code, message) { symbol, #symbol, message },
static const error_text errors[] = {
	CUDA_NATIVE_DRIVER_RESULTS(RESULT_TEXT)
};
#undef RESULT_TEXT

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
static __thread char failure_reason[CUDA_REASON_MAX];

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

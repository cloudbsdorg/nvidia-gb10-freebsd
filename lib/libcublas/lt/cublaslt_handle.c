/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The cuBLASLt handle: ggml creates one per device and destroys it at exit;
 * nothing else of cuBLASLt keeps state in it. Also reports library versions.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <cuda_runtime_api.h>

#include "../cublas_internal.h"
#include "../cublas_version.h"
#include "cublaslt_internal.h"

enum cblt_backend
cblt_backend_select(void)
{
	const char *backend = getenv(CB_BACKEND_ENV);

	if (backend != NULL && strcmp(backend, CB_BACKEND_HOST) == 0)
		return (CBLT_HOST);
#ifdef CB_HAVE_DEVICE
	if (backend == NULL || *backend == '\0' ||
	    strcmp(backend, CB_BACKEND_DEVICE) == 0)
		return (CBLT_DEVICE);
#endif
	return (CBLT_UNAVAILABLE);
}

int
cblt_handle_valid(cublasLtHandle_t h)
{
	return (h != NULL && h->magic == CBLT_HANDLE_MAGIC);
}

size_t
cublasLtGetVersion(void)
{
	return (CUBLAS_VERSION);
}

size_t
cublasLtGetCudartVersion(void)
{
	return (CUDART_VERSION);
}

cublasStatus_t
cublasLtGetProperty(libraryPropertyType type, int *value)
{
	return (cb_version_property(type, value));
}

cublasStatus_t
cublasLtCreate(cublasLtHandle_t *lightHandle)
{
	cublasLtHandle_t h;

	if (lightHandle == NULL)
		return (CUBLAS_STATUS_INVALID_VALUE);
	*lightHandle = NULL;
	h = calloc(1, sizeof(*h));
	if (h == NULL)
		return (CUBLAS_STATUS_ALLOC_FAILED);
	h->magic = CBLT_HANDLE_MAGIC;
	*lightHandle = h;
	return (CUBLAS_STATUS_SUCCESS);
}

cublasStatus_t
cublasLtDestroy(cublasLtHandle_t lightHandle)
{
	if (!cblt_handle_valid(lightHandle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	lightHandle->magic = 0;
	free(lightHandle);
	return (CUBLAS_STATUS_SUCCESS);
}

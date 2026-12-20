/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The handle of libcublas: create, destroy, the stream, the math mode, the
 * workspace and the version.  A handle is used by one thread at a time, as
 * the reference asks.
 */
#include <stdlib.h>

#include <cuda_runtime_api.h>

#include "cublas_backend.h"
#include "cublas_internal.h"
#include "cublas_version.h"

int
cb_handle_valid(cublasHandle_t h)
{
	return (h != NULL && h->magic == CB_HANDLE_MAGIC);
}

int
cb_math_valid(int mode)
{
	int base = mode & ~CUBLAS_MATH_DISALLOW_REDUCED_PRECISION_REDUCTION;

	return (base >= CUBLAS_DEFAULT_MATH && base <= CUBLAS_TF32_TENSOR_OP_MATH);
}

cublasStatus_t
cublasCreate_v2(cublasHandle_t *handle)
{
	const struct cb_backend *backend = cb_backend_select();
	cublasHandle_t h;

	if (handle == NULL)
		return (CUBLAS_STATUS_INVALID_VALUE);
	*handle = NULL;
	if (backend == NULL)
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	h = calloc(1, sizeof(*h));
	if (h == NULL)
		return (CUBLAS_STATUS_ALLOC_FAILED);
	h->magic = CB_HANDLE_MAGIC;
	h->math = CUBLAS_DEFAULT_MATH;
	h->sm_count_target = CB_SM_TARGET_DEFAULT;
	h->pointer_mode = CUBLAS_POINTER_MODE_HOST;
	h->atomics_mode = CUBLAS_ATOMICS_NOT_ALLOWED;
	h->backend = backend;
	*handle = h;
	return (CUBLAS_STATUS_SUCCESS);
}

cublasStatus_t
cublasDestroy_v2(cublasHandle_t handle)
{
	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	handle->magic = 0;
	free(handle);
	return (CUBLAS_STATUS_SUCCESS);
}

cublasStatus_t
cublasGetVersion_v2(cublasHandle_t handle, int *version)
{
	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (version == NULL)
		return (CUBLAS_STATUS_INVALID_VALUE);
	*version = CUBLAS_VERSION;
	return (CUBLAS_STATUS_SUCCESS);
}

void
cublasNativeGetVersion(int *major, int *minor, int *patch)
{
	if (major != NULL)
		*major = CUBLAS_VER_MAJOR;
	if (minor != NULL)
		*minor = CUBLAS_VER_MINOR;
	if (patch != NULL)
		*patch = CUBLAS_VER_PATCH;
}

size_t
cublasGetCudartVersion(void)
{
	return (CUDART_VERSION);
}

cublasStatus_t
cublasGetProperty(libraryPropertyType type, int *value)
{
	return (cb_version_property(type, value));
}

cublasStatus_t
cublasGetStream_v2(cublasHandle_t handle, cudaStream_t *stream)
{
	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (stream == NULL)
		return (CUBLAS_STATUS_INVALID_VALUE);
	*stream = handle->stream;
	return (CUBLAS_STATUS_SUCCESS);
}

cublasStatus_t
cublasSetStream_v2(cublasHandle_t handle, cudaStream_t stream)
{
	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	handle->stream = stream;
	return (CUBLAS_STATUS_SUCCESS);
}

cublasStatus_t
cublasGetPointerMode_v2(cublasHandle_t handle, cublasPointerMode_t *mode)
{
	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (mode == NULL)
		return (CUBLAS_STATUS_INVALID_VALUE);
	*mode = handle->pointer_mode;
	return (CUBLAS_STATUS_SUCCESS);
}

cublasStatus_t
cublasSetPointerMode_v2(cublasHandle_t handle, cublasPointerMode_t mode)
{
	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (mode != CUBLAS_POINTER_MODE_HOST && mode != CUBLAS_POINTER_MODE_DEVICE)
		return (CUBLAS_STATUS_INVALID_VALUE);
	handle->pointer_mode = mode;
	return (CUBLAS_STATUS_SUCCESS);
}

cublasStatus_t
cublasSetAtomicsMode(cublasHandle_t handle, cublasAtomicsMode_t mode)
{
	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (mode != CUBLAS_ATOMICS_NOT_ALLOWED && mode != CUBLAS_ATOMICS_ALLOWED)
		return (CUBLAS_STATUS_INVALID_VALUE);
	handle->atomics_mode = mode;
	return (CUBLAS_STATUS_SUCCESS);
}

cublasStatus_t
cublasGetAtomicsMode(cublasHandle_t handle, cublasAtomicsMode_t *mode)
{
	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (mode == NULL)
		return (CUBLAS_STATUS_INVALID_VALUE);
	*mode = handle->atomics_mode;
	return (CUBLAS_STATUS_SUCCESS);
}

static cublasStatus_t
check_sm_target(cublasHandle_t handle, int target)
{
	if (target < CB_SM_TARGET_DEFAULT)
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (target == CB_SM_TARGET_DEFAULT)
		return (CUBLAS_STATUS_SUCCESS);
#ifdef CB_HAVE_DEVICE
	int device, limit;

	if (handle->backend == &cb_backend_device) {
		if (cudaGetDevice(&device) != cudaSuccess ||
		    cudaDeviceGetAttribute(&limit, cudaDevAttrMultiProcessorCount,
		    device) != cudaSuccess)
			return (CUBLAS_STATUS_NOT_INITIALIZED);
		return (target <= limit ? CUBLAS_STATUS_SUCCESS :
		    CUBLAS_STATUS_INVALID_VALUE);
	}
#else
	(void)handle;
#endif
	return (CUBLAS_STATUS_NOT_SUPPORTED);
}

cublasStatus_t
cublasSetSmCountTarget(cublasHandle_t handle, int target)
{
	cublasStatus_t status;

	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	status = check_sm_target(handle, target);
	if (status == CUBLAS_STATUS_SUCCESS)
		handle->sm_count_target = target;
	return (status);
}

cublasStatus_t
cublasGetSmCountTarget(cublasHandle_t handle, int *target)
{
	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (target == NULL)
		return (CUBLAS_STATUS_INVALID_VALUE);
	*target = handle->sm_count_target;
	return (CUBLAS_STATUS_SUCCESS);
}

cublasStatus_t
cublasGetMathMode(cublasHandle_t handle, cublasMath_t *mode)
{
	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (mode == NULL)
		return (CUBLAS_STATUS_INVALID_VALUE);
	*mode = handle->math;
	return (CUBLAS_STATUS_SUCCESS);
}

cublasStatus_t
cublasSetMathMode(cublasHandle_t handle, cublasMath_t mode)
{
	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (!cb_math_valid((int)mode))
		return (CUBLAS_STATUS_INVALID_VALUE);
	handle->math = mode;
	return (CUBLAS_STATUS_SUCCESS);
}

cublasStatus_t
cublasSetWorkspace_v2(cublasHandle_t handle, void *workspace, size_t size)
{
	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (workspace == NULL && size != 0)
		return (CUBLAS_STATUS_INVALID_VALUE);
	handle->workspace = workspace;
	handle->workspace_size = size;
	return (CUBLAS_STATUS_SUCCESS);
}

/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Persistent launch settings for the deprecated driver interface.
 */
#include <stdlib.h>
#include <string.h>

#include "cuda_module_internal.h"
#include "cuda_kernel_internal.h"

/* Success leaves the module lock held for the caller. */
static CUresult
lock_function(CUfunction handle, CUfunction *out)
{
	CUcontext context;
	CUfunction f;
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	context = cuda_current_context();
	if (context == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	pthread_mutex_lock(&cuda_module_lock);
	f = cuda_module_function_find_locked(handle);
	if (f == NULL)
		result = CUDA_ERROR_INVALID_HANDLE;
	else if (f->module->context != context)
		result = CUDA_ERROR_INVALID_CONTEXT;
	else {
		*out = f;
		return (CUDA_SUCCESS);
	}
	pthread_mutex_unlock(&cuda_module_lock);
	return (result);
}

CUresult
cuParamSetSize(CUfunction handle, unsigned int bytes)
{
	CUfunction f;
	CUresult result = lock_function(handle, &f);

	if (result != CUDA_SUCCESS)
		return (result);
	if (bytes < f->entry->param_bytes ||
	    bytes > CUDA_PTX_PARAM_BYTES_MAX)
		result = CUDA_ERROR_INVALID_VALUE;
	else
		f->legacy.size = bytes;
	pthread_mutex_unlock(&cuda_module_lock);
	return (result);
}

CUresult
cuda_legacy_copy(CUfunction handle, int offset, void *src, unsigned bytes,
    void *(*allocate)(size_t, size_t))
{
	CUfunction f;
	size_t limit;
	CUresult result = lock_function(handle, &f);

	if (result != CUDA_SUCCESS)
		return (result);
	/* Setters may precede cuParamSetSize. Never allocate caller padding. */
	limit = f->entry->param_bytes;
	if (src == NULL || offset < 0 || (size_t)offset > limit ||
	    bytes > limit - (size_t)offset)
		result = CUDA_ERROR_INVALID_VALUE;
	else if (bytes != 0) {
		if (f->legacy.params == NULL)
			f->legacy.params = allocate(1, limit);
		if (f->legacy.params == NULL)
			result = CUDA_ERROR_OUT_OF_MEMORY;
		else
			memcpy(f->legacy.params + offset, src, bytes);
	}
	pthread_mutex_unlock(&cuda_module_lock);
	return (result);
}

CUresult
cuParamSetv(CUfunction handle, int offset, void *src, unsigned int bytes)
{
	return (cuda_legacy_copy(handle, offset, src, bytes, calloc));
}

CUresult
cuParamSeti(CUfunction f, int offset, unsigned int value)
{
	return (cuParamSetv(f, offset, &value, sizeof(value)));
}

CUresult
cuParamSetf(CUfunction f, int offset, float value)
{
	return (cuParamSetv(f, offset, &value, sizeof(value)));
}

CUresult
cuFuncSetBlockShape(CUfunction handle, int x, int y, int z)
{
	CUfunction f;
	CUresult result = lock_function(handle, &f);

	if (result != CUDA_SUCCESS)
		return (result);
	CUDA_KERNEL_NODE_PARAMS cfg = {
		.gridDimX = 1, .gridDimY = 1, .gridDimZ = 1,
		.blockDimX = x, .blockDimY = y, .blockDimZ = z,
		.sharedMemBytes = f->legacy.shared
	};
	result = cuda_graph_check_launch(f->module->context, f->entry, &cfg);
	if (result == CUDA_SUCCESS) {
		f->legacy.x = x;
		f->legacy.y = y;
		f->legacy.z = z;
	}
	pthread_mutex_unlock(&cuda_module_lock);
	return (result);
}

/* The attribute setter already checked static plus dynamic bytes against
 * the opt-in limit. Without an override use the ordinary block limit. */
bool
cuda_legacy_shared_fits(CUfunction f, unsigned bytes)
{
	if (f->max_dynamic_shared > 0)
		return (bytes <= (unsigned)f->max_dynamic_shared);
	int limit = cuda_device_limit(f->module->context,
	    CU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK,
	    CUDA_DEFAULT_MAX_SHARED);

	return ((uint64_t)bytes + f->entry->static_shared <= (uint64_t)limit);
}

CUresult
cuFuncSetSharedSize(CUfunction handle, unsigned int bytes)
{
	CUfunction f;
	CUresult result = lock_function(handle, &f);

	if (result != CUDA_SUCCESS)
		return (result);
	if (!cuda_legacy_shared_fits(f, bytes))
		result = CUDA_ERROR_INVALID_VALUE;
	else
		f->legacy.shared = bytes;
	pthread_mutex_unlock(&cuda_module_lock);
	return (result);
}

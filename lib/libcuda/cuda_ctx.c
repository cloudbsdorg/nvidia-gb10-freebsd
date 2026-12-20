/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The contexts the caller creates.  A context owns the device memory the
 * caller allocates in it, and the provider opens what the context needs: an
 * RM client and a device for the native provider, a synthetic model for the
 * fake one.
 */
#include "cuda_internal.h"
#include "cuda_registry_internal.h"
#include "cuda_sync_internal.h"

/* Mutually exclusive scheduling modes of the Driver API. */
#define SCHEDULE_MODES (CU_CTX_SCHED_SPIN | CU_CTX_SCHED_YIELD | \
    CU_CTX_SCHED_BLOCKING_SYNC)
/* Other public bits in CUctx_flags. */
#define CONTEXT_FLAGS (SCHEDULE_MODES | CU_CTX_MAP_HOST | \
    CU_CTX_LMEM_RESIZE_TO_MAX | CU_CTX_COREDUMP_ENABLE | CU_CTX_SYNC_MEMOPS)

static int
context_flags_valid(unsigned int flags)
{
	unsigned int mode = flags & SCHEDULE_MODES;

	return ((flags & ~(unsigned)CONTEXT_FLAGS) == 0 &&
	    (mode == CU_CTX_SCHED_AUTO || mode == CU_CTX_SCHED_SPIN ||
	    mode == CU_CTX_SCHED_YIELD || mode == CU_CTX_SCHED_BLOCKING_SYNC));
}

CUresult
cuCtxSetFlags(unsigned int flags)
{
	unsigned int current;
	CUresult result = cuCtxGetFlags(&current);

	if (result != CUDA_SUCCESS)
		return (result);
	if (!context_flags_valid(flags))
		return (CUDA_ERROR_INVALID_VALUE);
	if (flags != current)
		return (CUDA_ERROR_NOT_SUPPORTED);
	return (CUDA_SUCCESS);
}

CUresult
cuDevicePrimaryCtxSetFlags(CUdevice dev, unsigned int flags)
{
	cuda_device *device;
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	device = cuda_registry_get(dev);
	if (device == NULL)
		return (CUDA_ERROR_INVALID_DEVICE);
	if (!context_flags_valid(flags))
		return (CUDA_ERROR_INVALID_VALUE);
	/* The only implemented policy is the default. Serialize its selection
	 * with the first retain, so an active context cannot be reconfigured. */
	pthread_mutex_lock(&cuda_registry_lock);
	if (device->primary_state.references != 0)
		result = CUDA_ERROR_PRIMARY_CONTEXT_ACTIVE;
	else if (flags != CU_CTX_SCHED_AUTO) {
		cuda_reason_set("primary contexts support CU_CTX_SCHED_AUTO only");
		result = CUDA_ERROR_NOT_SUPPORTED;
	}
	pthread_mutex_unlock(&cuda_registry_lock);
	return (result);
}

CUresult
cuDevicePrimaryCtxGetState(CUdevice dev, unsigned int *flags, int *active)
{
	cuda_device *device;
	CUresult result;

	if (flags == NULL || active == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuda_registry_result();
	if (result != CUDA_SUCCESS)
		return (result);
	device = cuda_registry_get(dev);
	if (device == NULL)
		return (CUDA_ERROR_INVALID_DEVICE);
	pthread_mutex_lock(&cuda_registry_lock);
	*flags = CU_CTX_SCHED_AUTO;
	*active = device->primary_state.references != 0;
	pthread_mutex_unlock(&cuda_registry_lock);
	return (CUDA_SUCCESS);
}

CUresult
cuCtxGetFlags(unsigned int *flags)
{
	CUcontext current;
	CUresult result;

	if (flags == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuCtxGetCurrent(&current);
	if (result != CUDA_SUCCESS)
		return (result);
	if (current == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	/* Both creation paths accept only automatic scheduling. */
	*flags = CU_CTX_SCHED_AUTO;
	return (CUDA_SUCCESS);
}

CUresult
cuCtxCreate(CUcontext *pctx, unsigned int flags, CUdevice dev)
{
	cuda_device *device;
	void *provider_context = NULL;
	CUresult result;

	if (pctx == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	/* No work is submitted, so a schedule has nothing to schedule and a
	 * host mapping has nothing to map: only the automatic schedule is
	 * implemented. */
	if (flags != CU_CTX_SCHED_AUTO) {
		cuda_reason_set("only the automatic schedule is implemented: "
		    "this library submits no work to the GPU");
		return (CUDA_ERROR_NOT_SUPPORTED);
	}
	result = cuda_registry_result();
	if (result != CUDA_SUCCESS)
		return (result);
	device = cuda_registry_get(dev);
	if (device == NULL)
		return (CUDA_ERROR_INVALID_DEVICE);
	/* The context gets its own RM client and its own device: the
	 * provider opens what the context needs. */
	if (device->provider->mem != NULL) {
		result = device->provider->mem->context_create(
		    device->physical_index, &provider_context);
		if (result != CUDA_SUCCESS)
			return (result);
	}
	result = cuda_registry_context_create(device, provider_context, pctx);
	if (result != CUDA_SUCCESS) {
		if (provider_context != NULL && device->provider->mem != NULL)
			(void)device->provider->mem->context_destroy(
			    provider_context);
		return (result);
	}
	return (CUDA_SUCCESS);
}

CUresult
cuCtxDestroy(CUcontext ctx)
{
	CUresult result;

	if (ctx == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuda_registry_result();
	if (result != CUDA_SUCCESS)
		return (result);
	return (cuda_registry_context_destroy(ctx));
}

/*
 * A launch of this library is synchronous (the provider returns when the
 * kernel has completed), so the work that can be outstanding is what the
 * streams hold: an event that is not reached, a wait of a stream for one.
 * The call waits for it, through the provider, on the default stream of the
 * context (which orders after every stream of it).  A provider with no
 * stream backend holds nothing, and the call only checks that the calling
 * thread has a context.
 */
CUresult
cuCtxSynchronize(void)
{
	struct CUctx_st *context;
	CUresult result;

	result = cuda_registry_result();
	if (result != CUDA_SUCCESS)
		return (result);
	context = cuda_current_context();
	if (context == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	if (context->device->provider->sync == NULL)
		return (CUDA_SUCCESS);
	return (context->device->provider->sync->stream_synchronize(
	    context->provider_context, NULL));
}

CUresult
cuCtxGetCacheConfig(CUfunc_cache *pconfig)
{
	CUcontext ctx;
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	if (pconfig == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	pthread_mutex_lock(&cuda_registry_lock);
	ctx = cuda_current_context_locked();
	if (ctx == NULL)
		result = CUDA_ERROR_INVALID_CONTEXT;
	else
		*pconfig = ctx->cache_preference;
	pthread_mutex_unlock(&cuda_registry_lock);
	return (result);
}

CUresult
cuCtxSetCacheConfig(CUfunc_cache config)
{
	CUcontext ctx;
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	if (config != CU_FUNC_CACHE_PREFER_NONE &&
	    config != CU_FUNC_CACHE_PREFER_SHARED &&
	    config != CU_FUNC_CACHE_PREFER_L1 &&
	    config != CU_FUNC_CACHE_PREFER_EQUAL)
		return (CUDA_ERROR_INVALID_VALUE);
	pthread_mutex_lock(&cuda_registry_lock);
	ctx = cuda_current_context_locked();
	if (ctx == NULL)
		result = CUDA_ERROR_INVALID_CONTEXT;
	else
		ctx->cache_preference = config;
	pthread_mutex_unlock(&cuda_registry_lock);
	return (result);
}

/* Both providers give the context the entire visible device. Neither
 * can reserve a subset of multiprocessors for one context. */
CUresult
cuDeviceGetExecAffinitySupport(int *supported, CUexecAffinityType type,
    CUdevice dev)
{
	CUresult result;

	if (supported == NULL || type != CU_EXEC_AFFINITY_TYPE_SM_COUNT)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuda_registry_result();
	if (result != CUDA_SUCCESS)
		return (result);
	if (cuda_registry_get(dev) == NULL)
		return (CUDA_ERROR_INVALID_DEVICE);
	*supported = 0;
	return (CUDA_SUCCESS);
}

CUresult
cuCtxGetExecAffinity(CUexecAffinityParam *affinity, CUexecAffinityType type)
{
	CUdevice dev;
	CUresult result;
	int count;

	if (affinity == NULL || type != CU_EXEC_AFFINITY_TYPE_SM_COUNT)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuCtxGetDevice(&dev);
	if (result != CUDA_SUCCESS)
		return (result);
	result = cuDeviceGetAttribute(&count,
	    CU_DEVICE_ATTRIBUTE_MULTIPROCESSOR_COUNT, dev);
	if (result != CUDA_SUCCESS)
		return (result);
	affinity->type = type;
	affinity->param.smCount.val = (unsigned int)count;
	return (CUDA_SUCCESS);
}

CUresult
cuCtxCreate_v3(CUcontext *pctx, CUexecAffinityParam *params, int count,
    unsigned int flags, CUdevice dev)
{
	int supported;
	CUresult result;

	if (pctx == NULL || count < 0 || (count != 0 && params == NULL))
		return (CUDA_ERROR_INVALID_VALUE);
	if (count == 0)
		return (cuCtxCreate(pctx, flags, dev));
	for (int i = 0; i < count; i++) {
		result = cuDeviceGetExecAffinitySupport(&supported,
		    params[i].type, dev);
		if (result != CUDA_SUCCESS)
			return (result);
	}
	/* Do not silently create an unrestricted context. */
	return (CUDA_ERROR_UNSUPPORTED_EXEC_AFFINITY);
}

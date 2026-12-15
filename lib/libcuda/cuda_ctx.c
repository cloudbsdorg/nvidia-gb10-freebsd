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
#include "cuda_sync_internal.h"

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

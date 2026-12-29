/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 * Translate synchronous Runtime volume copies to the native Driver transfer.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "cudart_internal.h"

static cudaError_t
check_endpoints(const struct cudaMemcpy3DParms *p)
{
	if ((p->srcPtr.ptr != NULL) == (p->srcArray != NULL))
		return (cudart_fail(cudaErrorInvalidValue,
		    "the source must specify exactly one of srcPtr.ptr and srcArray"));
	if ((p->dstPtr.ptr != NULL) == (p->dstArray != NULL))
		return (cudart_fail(cudaErrorInvalidValue,
		    "the destination must specify exactly one of dstPtr.ptr and dstArray"));
	if (p->kind < cudaMemcpyHostToHost || p->kind > cudaMemcpyDefault)
		return (cudart_fail(cudaErrorInvalidMemcpyDirection,
		    "use cudaMemcpyHostToHost, cudaMemcpyHostToDevice, cudaMemcpyDeviceToHost, "
		    "cudaMemcpyDeviceToDevice or cudaMemcpyDefault"));
	if (p->srcArray != NULL || p->dstArray != NULL)
		return (cudart_fail(cudaErrorNotSupported,
		    "CUDA array volume copies are unavailable. Use pitched linear srcPtr and dstPtr"));
	return (cudaSuccess);
}

static cudaError_t
layout_error(cudaError_t code, const char *endpoint, const char *problem)
{
	/* Room for the endpoint name and its layout error. */
	enum { LAYOUT_REASON_BYTES = 96 };
	char reason[LAYOUT_REASON_BYTES];

	(void)snprintf(reason, sizeof(reason), "%s %s", endpoint, problem);
	return (cudart_fail(code, reason));
}

static cudaError_t
check_layout(const struct cudaPitchedPtr *ptr, const struct cudaPos *pos,
    const struct cudaExtent *extent, const char *endpoint)
{
	if (ptr->xsize > ptr->pitch)
		return (layout_error(cudaErrorInvalidPitchValue, endpoint,
		    "xsize exceeds pitch"));
	if (pos->x > ptr->pitch || extent->width > ptr->pitch - pos->x)
		return (layout_error(cudaErrorInvalidPitchValue, endpoint,
		    "region exceeds pitch"));
	if (pos->x > ptr->xsize || extent->width > ptr->xsize - pos->x)
		return (layout_error(cudaErrorInvalidValue, endpoint,
		    "region exceeds xsize"));
	if (pos->y > ptr->ysize || extent->height > ptr->ysize - pos->y)
		return (layout_error(cudaErrorInvalidValue, endpoint,
		    "region exceeds ysize"));
	return (cudaSuccess);
}

static cudaMemcpyKind
copy_kind(bool src_device, bool dst_device)
{
	if (src_device)
		return (dst_device ? cudaMemcpyDeviceToDevice : cudaMemcpyDeviceToHost);
	return (dst_device ? cudaMemcpyHostToDevice : cudaMemcpyHostToHost);
}

static cudaError_t
direction_error(cudaMemcpyKind requested, cudaMemcpyKind actual)
{
	static const char *const names[] = {
		[cudaMemcpyHostToHost] = "cudaMemcpyHostToHost",
		[cudaMemcpyHostToDevice] = "cudaMemcpyHostToDevice",
		[cudaMemcpyDeviceToHost] = "cudaMemcpyDeviceToHost",
		[cudaMemcpyDeviceToDevice] = "cudaMemcpyDeviceToDevice"
	};
	/* Room for both direction names and instructions in the Runtime error. */
	enum { DIRECTION_REASON_BYTES = 160 };
	char reason[DIRECTION_REASON_BYTES];

	(void)snprintf(reason, sizeof(reason),
	    "%s disagrees with the pointer types. Use %s or cudaMemcpyDefault",
	    names[requested], names[actual]);
	return (cudart_fail(cudaErrorInvalidMemcpyDirection, reason));
}

static cudaError_t
transfer(const struct cudaMemcpy3DParms *p, bool src_device, bool dst_device)
{
	CUDA_MEMCPY3D copy = {
		.srcXInBytes = p->srcPos.x, .srcY = p->srcPos.y, .srcZ = p->srcPos.z,
		.srcMemoryType = src_device ? CU_MEMORYTYPE_DEVICE : CU_MEMORYTYPE_HOST,
		.srcPitch = p->srcPtr.pitch, .srcHeight = p->srcPtr.ysize,
		.dstXInBytes = p->dstPos.x, .dstY = p->dstPos.y, .dstZ = p->dstPos.z,
		.dstMemoryType = dst_device ? CU_MEMORYTYPE_DEVICE : CU_MEMORYTYPE_HOST,
		.dstPitch = p->dstPtr.pitch, .dstHeight = p->dstPtr.ysize,
		.WidthInBytes = p->extent.width, .Height = p->extent.height,
		.Depth = p->extent.depth
	};
	CUresult result;

	if (src_device)
		copy.srcDevice = (CUdeviceptr)(uintptr_t)p->srcPtr.ptr;
	else
		copy.srcHost = p->srcPtr.ptr;
	if (dst_device)
		copy.dstDevice = (CUdeviceptr)(uintptr_t)p->dstPtr.ptr;
	else
		copy.dstHost = p->dstPtr.ptr;
	/* The Driver checks slice arithmetic and tracked allocation bounds. */
	result = cudart_driver_api.cuMemcpy3DAsync(&copy, NULL);
	if (result != CUDA_SUCCESS)
		return (cudart_driver_fail(result, "the driver refused the volume copy"));
	/* The required synchronization macro dispatches through the Driver table. */
	result = cuStreamSynchronize(NULL);
	if (result != CUDA_SUCCESS)
		return (cudart_driver_fail(result,
		    "the driver could not complete the volume copy"));
	return (cudaSuccess);
}

static cudaError_t
copy_volume(const struct cudaMemcpy3DParms *p)
{
	struct cudaPointerAttributes src, dst;
	cudaError_t status;
	bool src_device, dst_device;
	cudaMemcpyKind actual;
	int device;

	status = cudart_context_ensure(&device);
	if (status != cudaSuccess)
		return (status);
	status = cudaPointerGetAttributes(&src, p->srcPtr.ptr);
	if (status != cudaSuccess)
		return (status);
	status = cudaPointerGetAttributes(&dst, p->dstPtr.ptr);
	if (status != cudaSuccess)
		return (status);
	src_device = src.type == cudaMemoryTypeDevice;
	dst_device = dst.type == cudaMemoryTypeDevice;
	/* Pinned host memory named by its device address is device memory
	 * for the copy: its host address is another one. */
	if (src.type == cudaMemoryTypeHost && src.hostPointer != NULL &&
	    src.hostPointer != p->srcPtr.ptr)
		src_device = true;
	if (dst.type == cudaMemoryTypeHost && dst.hostPointer != NULL &&
	    dst.hostPointer != p->dstPtr.ptr)
		dst_device = true;
	if ((src_device && src.device != device) ||
	    (dst_device && dst.device != device))
		return (cudart_fail(cudaErrorNotSupported,
		    "cross-device volume copies are unavailable. "
		    "Use the current device or stage through host memory"));
	actual = copy_kind(src_device, dst_device);
	if (p->kind != cudaMemcpyDefault && p->kind != actual)
		return (direction_error(p->kind, actual));
	return (transfer(p, src_device, dst_device));
}

cudaError_t
cudaMemcpy3D(const struct cudaMemcpy3DParms *p)
{
	cudaError_t status;

	if (p == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the volume copy descriptor is null"));
	status = check_endpoints(p);
	if (status != cudaSuccess)
		return (status);
	status = check_layout(&p->srcPtr, &p->srcPos, &p->extent, "source");
	if (status != cudaSuccess)
		return (status);
	status = check_layout(&p->dstPtr, &p->dstPos, &p->extent, "destination");
	if (status != cudaSuccess)
		return (status);
	if (p->extent.width == 0 || p->extent.height == 0 || p->extent.depth == 0)
		return (cudaSuccess);
	status = cudart_driver_ready();
	if (status != cudaSuccess)
		return (status);
	if (cudart_driver_api.cuMemcpy3DAsync == NULL)
		return (cudart_fail(cudaErrorNotSupported,
		    "cuMemcpy3DAsync is unavailable. Copy each slice with cudaMemcpy2D"));
	return (copy_volume(p));
}

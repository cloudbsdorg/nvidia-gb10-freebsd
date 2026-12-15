/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copies between two devices, and the peer access of the reference.  The
 * memory of a device is addressed by the contexts of that device only, so a
 * copy between two devices goes through the host: a chunk is read with the
 * context of the source current and written with the context of the
 * destination current.  No device addresses the memory of another, so no
 * peer access can be enabled: cudaDeviceCanAccessPeer answers 0 and
 * cudaDeviceEnablePeerAccess refuses with the code of the reference for a
 * pair that cannot.
 */
#include <stdlib.h>

#include "cudart_internal.h"

/* The host buffer a copy between two devices goes through. */
#define PEER_CHUNK_BYTES ((size_t)1 << 20)

/* The device ordinals of a peer call, checked against the devices the
 * driver exposes. */
static cudaError_t
peer_devices(int first, int second)
{
	cudaError_t status;
	int count = 0;

	status = cudart_device_count(&count);
	if (status != cudaSuccess)
		return (status);
	if (first < 0 || first >= count || second < 0 || second >= count)
		return (cudart_fail(cudaErrorInvalidDevice,
		    "the device ordinal is outside the devices the driver "
		    "exposes"));
	return (cudaSuccess);
}

cudaError_t
cudaDeviceCanAccessPeer(int *canAccessPeer, int device, int peerDevice)
{
	cudaError_t status;

	if (canAccessPeer == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the peer output pointer is null"));
	status = peer_devices(device, peerDevice);
	if (status != cudaSuccess)
		return (status);
	/* A device cannot be its own peer, and no device addresses the
	 * memory of another. */
	*canAccessPeer = 0;
	return (cudaSuccess);
}

/* The two devices of a peer-access call: the thread's device and the peer;
 * the peer must be another device. */
static cudaError_t
peer_access_check(int peerDevice)
{
	cudaError_t status;
	int device = 0;

	status = cudaGetDevice(&device);
	if (status != cudaSuccess)
		return (status);
	status = peer_devices(device, peerDevice);
	if (status != cudaSuccess)
		return (status);
	if (peerDevice == device)
		return (cudart_fail(cudaErrorInvalidDevice,
		    "a device is not its own peer"));
	return (cudaSuccess);
}

cudaError_t
cudaDeviceEnablePeerAccess(int peerDevice, unsigned int flags)
{
	cudaError_t status;

	if (flags != 0)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the peer access flags must be zero"));
	status = peer_access_check(peerDevice);
	if (status != cudaSuccess)
		return (status);
	return (cudart_fail(cudaErrorPeerAccessUnsupported,
	    "this runtime does not implement direct peer access: it moves "
	    "memory between devices through the host; use cudaMemcpyPeer"));
}

cudaError_t
cudaDeviceDisablePeerAccess(int peerDevice)
{
	cudaError_t status;

	status = peer_access_check(peerDevice);
	if (status != cudaSuccess)
		return (status);
	return (cudart_fail(cudaErrorPeerAccessNotEnabled,
	    "the peer access was never enabled: this runtime does not "
	    "implement it; use cudaMemcpyPeer"));
}

/* Copy count bytes from the memory of the source device to the memory of
 * the destination device, one chunk at a time through the host.  The
 * thread's device is the one it was when the call began. */
static cudaError_t
peer_copy_staged(void *dst, int dstDevice, const void *src, int srcDevice,
    size_t count)
{
	cudaError_t status, restore;
	CUresult result;
	size_t done = 0, chunk;
	char *buffer;
	int origin = 0;

	buffer = malloc(count < PEER_CHUNK_BYTES ? count : PEER_CHUNK_BYTES);
	if (buffer == NULL)
		return (cudart_fail(cudaErrorMemoryAllocation,
		    "the host buffer of a copy between devices could not be "
		    "allocated"));
	status = cudaGetDevice(&origin);
	while (status == cudaSuccess && done < count) {
		chunk = count - done < PEER_CHUNK_BYTES ? count - done :
		    PEER_CHUNK_BYTES;
		status = cudaSetDevice(srcDevice);
		if (status != cudaSuccess)
			break;
		result = cuMemcpyDtoH(buffer,
		    (CUdeviceptr)((uintptr_t)src + done), chunk);
		if (result != CUDA_SUCCESS) {
			status = cudart_driver_fail(result,
			    "the driver could not read the source device");
			break;
		}
		status = cudaSetDevice(dstDevice);
		if (status != cudaSuccess)
			break;
		result = cuMemcpyHtoD((CUdeviceptr)((uintptr_t)dst + done),
		    buffer, chunk);
		if (result != CUDA_SUCCESS) {
			status = cudart_driver_fail(result,
			    "the driver could not write the destination "
			    "device");
			break;
		}
		done += chunk;
	}
	free(buffer);
	restore = cudaSetDevice(origin);
	return (status != cudaSuccess ? status : restore);
}

cudaError_t
cudaMemcpyPeerAsync(void *dst, int dstDevice, const void *src, int srcDevice,
    size_t count, cudaStream_t stream)
{
	cudaError_t status;

	if (dst == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the destination pointer is null"));
	if (src == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the source pointer is null"));
	status = peer_devices(dstDevice, srcDevice);
	if (status != cudaSuccess)
		return (status);
	/* The copy is made a chunk at a time, and each chunk is checked by the
	 * driver alone: the whole range must lie in one allocation on each
	 * side, or a chunk could land in the allocation next to it. */
	if (count > cudart_allocation_span(dst) ||
	    count > cudart_allocation_span(src))
		return (cudart_fail(cudaErrorInvalidValue,
		    "the range of the copy leaves the device allocation that "
		    "holds its start"));
	status = cudart_stream_order(stream);
	if (status != cudaSuccess)
		return (status);
	if (count == 0)
		return (cudaSuccess);
	return (peer_copy_staged(dst, dstDevice, src, srcDevice, count));
}

cudaError_t
cudaMemcpyPeer(void *dst, int dstDevice, const void *src, int srcDevice,
    size_t count)
{
	return (cudaMemcpyPeerAsync(dst, dstDevice, src, srcDevice, count,
	    NULL));
}

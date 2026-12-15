/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The copies and the fills on a stream.  The copies of this library are made
 * by the CPU when they are asked for, so a copy on a stream is the copy of
 * the call without a stream, made after the work queued on the stream is
 * done: the one order the stream promises.  The call returns when the copy
 * is done.
 */
#include <stdint.h>
#include <string.h>

#include "cuda_internal.h"
#include "cuda_mem_internal.h"
#include "cuda_pointer_internal.h"
#include "cuda_sync_internal.h"

/* The stream of a copy or a fill, checked and waited for; the calling
 * thread's context comes back.  The stream stays alive until
 * cuda_stream_release(). */
static CUresult
async_begin(CUstream stream, struct CUstream_st **held)
{
	struct CUctx_st *context;
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	context = cuda_current_context();
	if (context == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	return (cuda_stream_run_begin(stream, context, held));
}

CUresult
cuMemcpyHtoDAsync(CUdeviceptr dstDevice, const void *srcHost, size_t ByteCount,
    CUstream hStream)
{
	struct CUstream_st *held = NULL;
	CUresult result = async_begin(hStream, &held);

	if (result != CUDA_SUCCESS)
		return (result);
	result = cuMemcpyHtoD(dstDevice, srcHost, ByteCount);
	cuda_stream_release(held);
	return (result);
}

CUresult
cuMemcpyDtoHAsync(void *dstHost, CUdeviceptr srcDevice, size_t ByteCount,
    CUstream hStream)
{
	struct CUstream_st *held = NULL;
	CUresult result = async_begin(hStream, &held);

	if (result != CUDA_SUCCESS)
		return (result);
	result = cuMemcpyDtoH(dstHost, srcDevice, ByteCount);
	cuda_stream_release(held);
	return (result);
}

CUresult
cuMemcpyDtoDAsync(CUdeviceptr dstDevice, CUdeviceptr srcDevice,
    size_t ByteCount, CUstream hStream)
{
	struct CUstream_st *held = NULL;
	CUresult result = async_begin(hStream, &held);

	if (result != CUDA_SUCCESS)
		return (result);
	result = cuMemcpyDtoD(dstDevice, srcDevice, ByteCount);
	cuda_stream_release(held);
	return (result);
}

/* What an address of a generic copy is: device memory of the library (a
 * device allocation, a mapping or the device address of host memory), host
 * memory the library knows (registered or made by cuMemHostAlloc), or an
 * address it does not know. */
enum side { SIDE_UNKNOWN, SIDE_DEVICE, SIDE_HOST };

static enum side
side_of(uint64_t address)
{
	cuda_pointer_info info;

	if (!cuda_registry_describe(address, &info))
		return (SIDE_UNKNOWN);
	return (info.by_host_address ? SIDE_HOST : SIDE_DEVICE);
}

CUresult
cuMemcpyAsync(CUdeviceptr dst, CUdeviceptr src, size_t ByteCount,
    CUstream hStream)
{
	struct CUstream_st *held = NULL;
	enum side to, from;
	CUresult result = async_begin(hStream, &held);

	if (result != CUDA_SUCCESS)
		return (result);
	/* The direction is the one the addresses name: the call of the
	 * Driver API takes unified addresses and finds it out.  The other side
	 * of a copy with a device is the program's own memory; a copy of which
	 * neither side is known is a copy of nothing the library can check. */
	to = side_of(dst);
	from = side_of(src);
	if (to == SIDE_DEVICE && from == SIDE_DEVICE)
		result = cuMemcpyDtoD(dst, src, ByteCount);
	else if (to == SIDE_DEVICE)
		result = cuMemcpyHtoD(dst, (const void *)(uintptr_t)src,
		    ByteCount);
	else if (from == SIDE_DEVICE)
		result = cuMemcpyDtoH((void *)(uintptr_t)dst, src, ByteCount);
	else if (to == SIDE_UNKNOWN && from == SIDE_UNKNOWN)
		result = cuda_mem_refuse(CUDA_ERROR_INVALID_VALUE, "neither "
		    "address of the copy is memory of the library: register "
		    "the host memory with cuMemHostRegister, or name device "
		    "memory");
	else {
		memmove((void *)(uintptr_t)dst, (const void *)(uintptr_t)src,
		    ByteCount);
		result = CUDA_SUCCESS;
	}
	cuda_stream_release(held);
	return (result);
}

CUresult
cuMemsetD8Async(CUdeviceptr dstDevice, unsigned char uc, size_t N,
    CUstream hStream)
{
	struct CUstream_st *held = NULL;
	CUresult result = async_begin(hStream, &held);

	if (result != CUDA_SUCCESS)
		return (result);
	result = cuMemsetD8(dstDevice, uc, N);
	cuda_stream_release(held);
	return (result);
}

CUresult
cuMemsetD32Async(CUdeviceptr dstDevice, unsigned int ui, size_t N,
    CUstream hStream)
{
	struct CUstream_st *held = NULL;
	CUresult result = async_begin(hStream, &held);

	if (result != CUDA_SUCCESS)
		return (result);
	result = cuMemsetD32(dstDevice, ui, N);
	cuda_stream_release(held);
	return (result);
}

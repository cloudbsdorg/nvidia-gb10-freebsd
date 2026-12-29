/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Linear regions of pitched memory. Order the entire copy once, check
 * both extents before the first write, then move the rows with every device
 * allocation held until the last one: a free that starts in between waits.
 */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "cuda_mem_internal.h"
#include "cuda_pointer_internal.h"
#include "cuda_sync_internal.h"

struct region {
	CUmemorytype type;
	CUdeviceptr base;
	size_t x, y, z, pitch, rows;
	size_t first, plane, end;
	bool host;
	cuda_allocation *held;
};

/* Compute the byte position without wrapping a coordinate or stride. */
static bool
position(const struct region *r, size_t y, size_t z, size_t *offset)
{
	size_t row, slice;

	return (!__builtin_mul_overflow(y, r->pitch, &row) &&
	    !__builtin_mul_overflow(z, r->plane, &slice) &&
	    !__builtin_add_overflow(slice, row, offset) &&
	    !__builtin_add_overflow(*offset, r->x, offset));
}

static CUresult
extent(struct region *r, const CUDA_MEMCPY3D *copy, size_t *end)
{
	size_t last_y, last_z;

	if (r->base == 0 || r->x > r->pitch ||
	    copy->WidthInBytes > r->pitch - r->x ||
	    __builtin_add_overflow(r->y, copy->Height - 1, &last_y) ||
	    __builtin_add_overflow(r->z, copy->Depth - 1, &last_z))
		return (CUDA_ERROR_INVALID_VALUE);
	if (r->rows != 0 && last_y >= r->rows)
		return (CUDA_ERROR_INVALID_VALUE);
	if (last_z != 0 && (last_y >= r->rows ||
	    __builtin_mul_overflow(r->rows, r->pitch, &r->plane)))
		return (CUDA_ERROR_INVALID_VALUE);
	if (!position(r, r->y, r->z, &r->first) ||
	    !position(r, last_y, last_z, end) ||
	    __builtin_add_overflow(*end, copy->WidthInBytes, end) ||
	    *end > UINTPTR_MAX - r->base)
		return (CUDA_ERROR_INVALID_VALUE);
	return (CUDA_SUCCESS);
}

static CUresult
check_address(struct region *r, size_t end)
{
	cuda_pointer_info info;
	bool known = cuda_registry_describe(r->base, &info);

	r->host = r->type == CU_MEMORYTYPE_HOST ||
	    (r->type == CU_MEMORYTYPE_UNIFIED && known && info.by_host_address);
	if (!known)
		return (r->host ? CUDA_SUCCESS : CUDA_ERROR_INVALID_VALUE);
	if (r->host != !!info.by_host_address ||
	    end > info.bytes - (r->base - info.base))
		return (CUDA_ERROR_INVALID_VALUE);
	if (!r->host && info.context != cuda_current_context())
		return (CUDA_ERROR_INVALID_CONTEXT);
	/* Keep a registered buffer alive between successive row copies. */
	if (r->host) {
		r->held = cuda_registry_acquire_host((void *)(uintptr_t)r->base,
		    end);
		if (r->held == NULL)
			return (CUDA_ERROR_INVALID_VALUE);
	}
	return (CUDA_SUCCESS);
}

static CUresult
validate(struct region *r, const CUDA_MEMCPY3D *copy)
{
	size_t end;
	CUresult result;

	switch (r->type) {
	case CU_MEMORYTYPE_HOST:
	case CU_MEMORYTYPE_DEVICE:
	case CU_MEMORYTYPE_UNIFIED:
		result = extent(r, copy, &end);
		r->end = end;
		return (result == CUDA_SUCCESS ? check_address(r, end) : result);
	case CU_MEMORYTYPE_ARRAY:
		return (cuda_mem_not_supported("array copies require CUDA arrays"));
	default:
		return (CUDA_ERROR_INVALID_VALUE);
	}
}

static struct cuda_mem_box
box_of(const struct region *r)
{
	return ((struct cuda_mem_box){
		.base = r->base, .context = cuda_current_context(),
		.first = r->first, .end = r->end, .pitch = r->pitch,
		.plane = r->plane, .host = r->host
	});
}

static void
copy_host_rows(const struct region *dst, const struct region *src,
    const CUDA_MEMCPY3D *c)
{
	/* Both last-byte positions were checked above. */
	for (size_t z = 0; z < c->Depth; z++)
		for (size_t y = 0; y < c->Height; y++)
			memmove((void *)(uintptr_t)(dst->base + dst->first +
			    y * dst->pitch + z * dst->plane),
			    (const void *)(uintptr_t)(src->base + src->first +
			    y * src->pitch + z * src->plane), c->WidthInBytes);
}

static CUresult
copy_rows(const struct region *dst, const struct region *src,
    const CUDA_MEMCPY3D *c)
{
	if (src->host && dst->host) {
		copy_host_rows(dst, src, c);
		return (CUDA_SUCCESS);
	}
	return (cuda_mem_copy_boxes(box_of(dst), box_of(src), c));
}

CUresult
cuda_mem_volume(const CUDA_MEMCPY3D *c, enum cuda_mem_operation op)
{
	CUresult result;

	if (c == NULL || c->srcLOD != 0 || c->dstLOD != 0 ||
	    c->reserved0 != NULL || c->reserved1 != NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	if (c->WidthInBytes == 0 || c->Height == 0 || c->Depth == 0)
		return (CUDA_SUCCESS);
	struct region src = {
		.type = c->srcMemoryType, .pitch = c->srcPitch, .rows = c->srcHeight,
		.x = c->srcXInBytes, .y = c->srcY, .z = c->srcZ,
		.base = c->srcMemoryType == CU_MEMORYTYPE_HOST ?
		    (uintptr_t)c->srcHost : c->srcDevice
	};
	struct region dst = {
		.type = c->dstMemoryType, .pitch = c->dstPitch, .rows = c->dstHeight,
		.x = c->dstXInBytes, .y = c->dstY, .z = c->dstZ,
		.base = c->dstMemoryType == CU_MEMORYTYPE_HOST ?
		    (uintptr_t)c->dstHost : c->dstDevice
	};
	result = validate(&src, c);
	if (result == CUDA_SUCCESS)
		result = validate(&dst, c);
	if (result == CUDA_SUCCESS && op == CUDA_MEM_EXECUTE)
		result = copy_rows(&dst, &src, c);
	if (dst.held != NULL)
		cuda_registry_release(dst.held);
	if (src.held != NULL)
		cuda_registry_release(src.held);
	return (result);
}

CUresult
cuMemcpy3DAsync(const CUDA_MEMCPY3D *pCopy, CUstream hStream)
{
	struct CUstream_st *held = NULL;
	struct CUctx_st *ctx;
	CUresult result = cuda_registry_result();
	int old;

	if (result != CUDA_SUCCESS)
		return (result);
	ctx = cuda_current_context();
	if (ctx == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	old = cuda_mem_cancel_off();
	result = cuda_stream_run_begin(hStream, ctx, &held);
	if (result == CUDA_SUCCESS) {
		result = cuda_mem_volume(pCopy, CUDA_MEM_EXECUTE);
		cuda_stream_release(held);
	}
	cuda_mem_cancel_restore(old);
	return (result);
}

CUresult
cuMemcpy2DAsync(const CUDA_MEMCPY2D *p, CUstream hStream)
{
	if (p == NULL)
		return (cuMemcpy3DAsync(NULL, hStream));
	CUDA_MEMCPY3D volume = {
		.srcXInBytes = p->srcXInBytes, .srcY = p->srcY,
		.srcMemoryType = p->srcMemoryType, .srcPitch = p->srcPitch,
		.dstXInBytes = p->dstXInBytes, .dstY = p->dstY,
		.dstMemoryType = p->dstMemoryType, .dstPitch = p->dstPitch,
		.WidthInBytes = p->WidthInBytes, .Height = p->Height, .Depth = 1
	};
	if (p->srcMemoryType == CU_MEMORYTYPE_HOST)
		volume.srcHost = p->srcHost;
	else if (p->srcMemoryType != CU_MEMORYTYPE_ARRAY)
		volume.srcDevice = p->srcDevice;
	if (p->dstMemoryType == CU_MEMORYTYPE_HOST)
		volume.dstHost = p->dstHost;
	else if (p->dstMemoryType != CU_MEMORYTYPE_ARRAY)
		volume.dstDevice = p->dstDevice;
	return (cuMemcpy3DAsync(&volume, hStream));
}

/* The native row copier finishes on the CPU and takes arbitrary byte
 * pitches. Synchronous copies use the default stream's ordering. */
CUresult
cuMemcpy2D(const CUDA_MEMCPY2D *pCopy)
{
	return (cuMemcpy2DAsync(pCopy, NULL));
}

CUresult
cuMemcpy2DUnaligned(const CUDA_MEMCPY2D *pCopy)
{
	return (cuMemcpy2D(pCopy));
}

CUresult
cuMemcpy3D(const CUDA_MEMCPY3D *pCopy)
{
	return (cuMemcpy3DAsync(pCopy, NULL));
}

static CUresult
peer_box(struct region *region, const CUDA_MEMCPY3D *volume,
    struct cuda_mem_box *box)
{
	CUresult result;

	if (region->type == CU_MEMORYTYPE_ARRAY || region->type == CU_MEMORYTYPE_HOST)
		return (CUDA_ERROR_NOT_SUPPORTED);
	if (region->type != CU_MEMORYTYPE_DEVICE &&
	    region->type != CU_MEMORYTYPE_UNIFIED)
		return (CUDA_ERROR_INVALID_VALUE);
	result = extent(region, volume, &box->end);
	if (result == CUDA_SUCCESS) {
		box->base = region->base;
		box->first = region->first;
		box->pitch = region->pitch;
		box->plane = region->plane;
	}
	return (result);
}

static CUresult
peer_volume(const CUDA_MEMCPY3D_PEER *p)
{
	CUDA_MEMCPY3D volume = {
		.WidthInBytes = p->WidthInBytes, .Height = p->Height, .Depth = p->Depth
	};
	struct region src = {
		.type = p->srcMemoryType, .pitch = p->srcPitch, .rows = p->srcHeight,
		.x = p->srcXInBytes, .y = p->srcY, .z = p->srcZ, .base = p->srcDevice
	};
	struct region dst = {
		.type = p->dstMemoryType, .pitch = p->dstPitch, .rows = p->dstHeight,
		.x = p->dstXInBytes, .y = p->dstY, .z = p->dstZ, .base = p->dstDevice
	};
	struct cuda_mem_box from = { .context = p->srcContext };
	struct cuda_mem_box to = { .context = p->dstContext };
	CUresult result;

	if (p->srcLOD != 0 || p->dstLOD != 0)
		return (CUDA_ERROR_INVALID_VALUE);
	if (p->WidthInBytes == 0 || p->Height == 0 || p->Depth == 0)
		return (CUDA_SUCCESS);
	result = peer_box(&src, &volume, &from);
	if (result == CUDA_SUCCESS)
		result = peer_box(&dst, &volume, &to);
	if (result != CUDA_SUCCESS)
		return (result);
	return (cuda_mem_copy_boxes(to, from, &volume));
}

CUresult
cuMemcpy3DPeerAsync(const CUDA_MEMCPY3D_PEER *pCopy, CUstream stream)
{
	struct CUstream_st *held = NULL;
	int old;
	CUresult result;

	if (pCopy == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	old = cuda_mem_cancel_off();
	result = cuda_mem_peer_begin(pCopy->srcContext, pCopy->dstContext,
	    stream, &held);
	if (result == CUDA_SUCCESS) {
		result = peer_volume(pCopy);
		cuda_stream_release(held);
	}
	cuda_mem_cancel_restore(old);
	return (result);
}

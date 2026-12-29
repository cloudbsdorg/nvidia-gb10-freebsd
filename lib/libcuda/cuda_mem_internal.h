/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * What the files of the memory API share: the memory backend of the device
 * of a context and the cancellation guard of a call that holds a
 * reference.  The concerns are one file each: cuda_mem.c (the memory the
 * library hands out), cuda_ctx.c (the contexts the caller creates) and
 * cuda_mem_copy.c (the copies and the fills).
 */
#ifndef CUDA_NATIVE_CUDA_MEM_INTERNAL_H_
#define CUDA_NATIVE_CUDA_MEM_INTERNAL_H_

#include <pthread.h>

#include "cuda_internal.h"

#ifdef CUDA_NATIVE_TESTING
void cuda_test_copy_oom(void);
#endif

/* Fill on an already ordered stream, with cancellation disabled. */
CUresult cuda_mem_fill16(CUdeviceptr dst, unsigned short value, size_t count);

/* Checked extents relative to each base. The copy holds every device
 * allocation before it moves any row. A host box is a plain address the
 * caller keeps alive; at least one box of a copy is a device box. */
struct cuda_mem_box {
	CUdeviceptr base;
	CUcontext context;
	size_t first, end, pitch, plane;
	cuda_allocation *held;
	bool host;
};
CUresult cuda_mem_copy_boxes(struct cuda_mem_box dst, struct cuda_mem_box src,
    const CUDA_MEMCPY3D *volume);
CUresult cuda_mem_peer_begin(CUcontext srcContext, CUcontext dstContext,
    CUstream stream, struct CUstream_st **held);

enum cuda_mem_operation { CUDA_MEM_VALIDATE, CUDA_MEM_EXECUTE };
CUresult cuda_mem_volume(const CUDA_MEMCPY3D *copy, enum cuda_mem_operation op);

/* An ordered pitched fill with a null value only validates the region. */
CUresult cuda_mem_fill_rows(CUdeviceptr dst, size_t pitch, const void *value,
    size_t size, size_t width, size_t height);

/* The memory backend of the device of a context, or null. */
static inline const cuda_mem_ops *
cuda_mem_backend(const struct CUctx_st *context)
{
	if (context == NULL || context->device == NULL)
		return (NULL);
	return (context->device->provider->mem);
}

/* The reason a memory call gives when the provider of the device cannot
 * make it. */
#define CUDA_MEM_NO_BACKEND_REASON \
	"the provider of this device has no memory backend"

/* The failure of a memory call the provider of the device cannot make:
 * the reason is set and the result is returned. */
static inline CUresult
cuda_mem_not_supported(const char *reason)
{
	cuda_reason_set(reason);
	return (CUDA_ERROR_NOT_SUPPORTED);
}

/* The failure of a memory call whose argument does not hold: the reason is
 * set and the result is returned. */
static inline CUresult
cuda_mem_refuse(CUresult result, const char *reason)
{
	cuda_reason_set(reason);
	return (result);
}

/* A call that holds a reference on an allocation, or has one out of the
 * registry, is not cancelled half way: the cancellation waits until the call
 * is done, so a reference is never lost and an allocation never stranded.
 * The old state of the cancellation comes back with the restore. */
static inline int
cuda_mem_cancel_off(void)
{
	int old;

	(void)pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &old);
	return (old);
}

static inline void
cuda_mem_cancel_restore(int old)
{
	int ignored;

	(void)pthread_setcancelstate(old, &ignored);
}

#endif

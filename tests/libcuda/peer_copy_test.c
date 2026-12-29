/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Stream-ordered transfers between two independent address spaces.
 */
#include <cuda.h>
#include "cuda_registry_internal.h"
#include "cuda_mem_internal.h"
#include "cuda_sync_internal.h"
#include "stream_waiter.h"

static const char payload[] = "peer transfer";
enum { SOURCE_DEVICE = 0, DESTINATION_DEVICE = 1 };

/* Independent RM clients can assign the same VA to different storage.
 * Reproduce that layout in the single-threaded fake fixture. */
static void
check_alias(CUcontext from, CUdeviceptr src, CUcontext to, CUdeviceptr dst)
{
	cuda_allocation *entry;
	char bytes[sizeof(payload)] = { 0 };
	CUresult result;

	entry = cuda_registry_acquire_at(dst, to, &result);
	CHECK(entry != NULL);
	if (entry == NULL)
		return;
	entry->device_ptr = src;
	CHECK_EQ(cuMemcpyPeerAsync(src, to, src, from, sizeof(bytes), NULL),
	    CUDA_SUCCESS);
	entry->device_ptr = dst;
	cuda_registry_release(entry);
	CHECK_EQ(cuMemcpyDtoH(bytes, dst, sizeof(bytes)), CUDA_SUCCESS);
	CHECK(memcmp(bytes, payload, sizeof(bytes)) == 0);
}

struct transfer {
	struct waiter waiter;
	CUcontext from;
	CUdeviceptr src, dst;
};

static int
run_transfer(struct waiter *waiter)
{
	struct transfer *copy = (struct transfer *)waiter;

	return (cuMemcpyPeerAsync(copy->dst, waiter->context, copy->src,
	    copy->from, sizeof(payload), waiter->stream));
}

static void
check_order(struct transfer *copy)
{
	struct waiter *w = &copy->waiter;
	CUevent event = NULL;
	char first = 0;

	CHECK_EQ(cuEventCreate(&event, CU_EVENT_DEFAULT), CUDA_SUCCESS);
	cuda_fake_sync_hold(1);
	CHECK_EQ(cuEventRecord(event, NULL), CUDA_SUCCESS);
	cuda_fake_sync_hold(0);
	CHECK_EQ(cuStreamWaitEvent(w->stream, event, 0), CUDA_SUCCESS);
	waiter_start(w, run_transfer);
	settle();
	CHECK_EQ(waiter_through(w), 0);
	CHECK_EQ(cuMemcpyDtoH(&first, copy->dst, sizeof(first)), CUDA_SUCCESS);
	CHECK_EQ(first, 0);
	cuda_fake_sync_release();
	waiter_join(w);
	CHECK_EQ(w->result, CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoH(&first, copy->dst, sizeof(first)), CUDA_SUCCESS);
	CHECK_EQ(first, payload[0]);
	CHECK_EQ(cuEventDestroy(event), CUDA_SUCCESS);
}

/* The fake provider rejects a missing backing object on read or write. */
static void
check_backend_failure(struct transfer *copy, CUcontext owner, CUdeviceptr ptr)
{
	cuda_allocation *entry;
	void *object;
	CUresult result;

	entry = cuda_registry_acquire_at(ptr, owner, &result);
	CHECK(entry != NULL);
	if (entry == NULL)
		return;
	object = entry->object;
	entry->object = NULL;
	CHECK_EQ(run_transfer(&copy->waiter), CUDA_ERROR_INVALID_VALUE);
	entry->object = object;
	CHECK_EQ(entry->busy, 1);
	cuda_registry_release(entry);
}

static void
check_refusals(CUcontext from, CUdeviceptr src, CUcontext to, CUdeviceptr dst,
    CUstream stream)
{
	char bytes[sizeof(payload)];
	const size_t n = sizeof(bytes);

	CHECK_EQ(cuMemcpyPeerAsync(dst, NULL, src, from, n, stream),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuMemcpyPeerAsync(dst, to, src, NULL, n, stream),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuMemcpyPeerAsync(dst, from, src, from, n, stream),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuMemcpyPeerAsync(dst, to, src, to, n, stream),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuMemcpyPeerAsync(dst, to, 0, from, n, stream),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyPeerAsync(0, to, src, from, n, stream),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyPeerAsync(dst, to, src + 1, from, n, stream),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyPeerAsync(dst + 1, to, src, from, n, stream),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyPeerAsync(dst, to, src, from, SIZE_MAX, stream),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyDtoH(bytes, dst, n), CUDA_SUCCESS);
	CHECK(memcmp(bytes, (char[sizeof(bytes)]){ 0 }, n) == 0);
}

int
main(void)
{
	CUcontext from = NULL, to = NULL, current = NULL;
	CUdeviceptr src = 0, dst = 0;
	CUstream stream = NULL;
	char bytes[sizeof(payload)] = { 0 };
	const size_t n = sizeof(bytes);

	CHECK_EQ(cuMemcpyPeerAsync(0, NULL, 0, NULL, 0, NULL),
	    CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyPeerAsync(0, NULL, 0, NULL, 0, NULL),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxCreate(&from, CU_CTX_SCHED_AUTO, SOURCE_DEVICE), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&src, n), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyHtoD(src, payload, n), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&to, CU_CTX_SCHED_AUTO, DESTINATION_DEVICE), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&dst, n), CUDA_SUCCESS);
	CHECK_EQ(cuMemsetD8(dst, 0, n), CUDA_SUCCESS);
	CHECK_EQ(cuStreamCreate(&stream, CU_STREAM_NON_BLOCKING), CUDA_SUCCESS);
	struct transfer copy = { .waiter = { .context = to, .stream = stream },
	    .from = from, .src = src, .dst = dst };

	cuda_test_copy_oom();
	CHECK_EQ(run_transfer(&copy.waiter), CUDA_ERROR_OUT_OF_MEMORY);
	check_backend_failure(&copy, from, src);
	check_backend_failure(&copy, to, dst);
	check_refusals(from, src, to, dst, stream);
	check_order(&copy);
	CHECK_EQ(cuMemsetD8(dst, 0, n), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyPeerAsync(0, to, 0, from, 0, stream), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyPeerAsync(dst + 1, to, src + 1, from, n - 1, stream),
	    CUDA_SUCCESS);
	CHECK_EQ(cuStreamSynchronize(stream), CUDA_SUCCESS);
	CHECK_EQ(cuCtxGetCurrent(&current), CUDA_SUCCESS);
	CHECK(current == to);
	CHECK_EQ(cuMemcpyDtoH(bytes, dst, n), CUDA_SUCCESS);
	CHECK_EQ(bytes[0], 0);
	CHECK(memcmp(bytes + 1, payload + 1, n - 1) == 0);
	CHECK_EQ(cuMemsetD8(dst, 0, n), CUDA_SUCCESS);
	check_alias(from, src, to, dst);
	CHECK_EQ(cuCtxSetCurrent(from), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyPeerAsync(dst, to, src, from, n, stream),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxSetCurrent(to), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(stream), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyPeerAsync(dst, to, src, from, n, stream),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuCtxDestroy(from), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyPeerAsync(dst, to, src, from, n, NULL),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxDestroy(to), CUDA_SUCCESS);
	return (t_done("peer_copy_test"));
}

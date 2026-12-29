/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Runtime event creation, flag validation and provider failure tests.
 */
#include "stream_waiter.h"

static CUresult
no_event_memory(void *context, void **event)
{
	(void)context;
	(void)event;
	return (CUDA_ERROR_OUT_OF_MEMORY);
}

static void
check_creation_failures(void)
{
	struct CUctx_st *context = cuda_current_context();
	cudaEvent_t event = NULL;
	const cuda_provider *saved;
	cuda_provider provider;
	cuda_sync_ops sync;

	CHECK(context != NULL);
	if (context == NULL)
		return;
	saved = context->device->provider;
	provider = *saved;
	sync = *saved->sync;
	sync.event_create = no_event_memory;
	provider.sync = &sync;
	context->device->provider = &provider;

	FAILS(cudaEventCreate(&event), cudaErrorMemoryAllocation);
	FAILS(cudaEventCreateWithFlags(&event, cudaEventBlockingSync),
	    cudaErrorMemoryAllocation);
	CHECK_EQ(event, NULL);
	provider.sync = NULL;
	FAILS(cudaEventCreate(&event), cudaErrorNotSupported);
	FAILS(cudaEventCreateWithFlags(&event, cudaEventDisableTiming),
	    cudaErrorNotSupported);
	CHECK_EQ(event, NULL);
	context->device->provider = saved;
}

int
main(void)
{
	const unsigned int flags = cudaEventBlockingSync | cudaEventDisableTiming;
	const unsigned live = cuda_fake_sync_live();
	cudaEvent_t event = NULL;

	CHECK_EQ(cudaEventCreate(&event), cudaSuccess);
	CHECK(event != NULL);
	if (event != NULL) {
		CHECK_EQ(event->base.flags, cudaEventDefault);
		CHECK_EQ(cudaEventDestroy(event), cudaSuccess);
	}
	event = NULL;
	CHECK_EQ(cudaEventCreateWithFlags(&event, flags), cudaSuccess);
	CHECK(event != NULL);
	if (event != NULL) {
		CHECK_EQ(event->base.flags, flags);
		CHECK_EQ(cudaEventQuery(event), cudaSuccess);
		CHECK_EQ(cudaEventDestroy(event), cudaSuccess);
	}
	event = NULL;
	FAILS(cudaEventCreate(NULL), cudaErrorInvalidValue);
	FAILS(cudaEventCreateWithFlags(NULL, cudaEventDefault),
	    cudaErrorInvalidValue);
	FAILS(cudaEventCreateWithFlags(&event, UNKNOWN_FLAG),
	    cudaErrorInvalidValue);

	FAILS(cudaEventCreateWithFlags(&event, cudaEventInterprocess),
	    cudaErrorInvalidValue);
	FAILS(cudaEventCreateWithFlags(&event, cudaEventInterprocess |
	    cudaEventDisableTiming), cudaErrorNotSupported);
	CHECK_EQ(event, NULL);

	check_creation_failures();
	CHECK_EQ(cuda_fake_sync_live(), live);
	return (t_done("event creation"));
}

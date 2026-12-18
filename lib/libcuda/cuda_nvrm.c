/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The NVRM provider: the real GPU, through libnvrm.  It opens the resource
 * manager once, reports what the RM says about every device, and answers
 * the memory calls with the RM's own memory: video memory for the device,
 * system memory for the host.  The concerns live in their own files:
 * cuda_nvrm_calls.c (the library), cuda_nvrm_device.c (the devices),
 * cuda_nvrm_memory.c (the memory) and cuda_nvrm_launch.c (the kernels);
 * this file holds the provider table and the test hooks.
 */
#include <pthread.h>
#include <stdlib.h>

#include "cuda_internal.h"
#include "cuda_nvrm.h"
#include "cuda_nvrm_internal.h"
#include "cuda_sync_internal.h"
#include "cuda_vmm_internal.h"

#ifdef CUDA_NATIVE_TESTING
static void
test_client_close(nvrm_client *cl)
{
	(void)cl;
}

/* A context with no RM client behind it, for the tests that drive the
 * launch path through a scripted compute interface. */
CUresult
cuda_nvrm_test_context(void **context)
{
	nvrm_context *created = calloc(1, sizeof(*created));

	if (created == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	pthread_mutex_init(&created->queue_lock, NULL);
	*context = created;
	return (CUDA_SUCCESS);
}

/* Destroy a context of the test the way the library does: the compute queue
 * closes, then the RM client (a no-op here). */
CUresult
cuda_nvrm_test_destroy(void *context)
{
	static const cuda_nvrm_api api = { .client_close = test_client_close };

	if (!cuda_nvrm_calls_ready)
		cudaNvrmBindApi(&api);
	return (cuda_nvrm_context_destroy(context));
}

const cuda_launch_ops *
cuda_nvrm_test_launch_ops(void)
{
	return (&cuda_nvrm_launch_ops);
}

const cuda_sync_ops *
cuda_nvrm_test_sync_ops(void)
{
	return (&cuda_nvrm_sync_ops);
}

const cuda_vmm_ops *
cuda_nvrm_test_vmm_ops(void)
{
	return (&cuda_nvrm_vmm_ops);
}
#endif

/* This provider is the native kind: it takes no fake profile, and it
 * discovers the devices through the resource manager. */
const cuda_provider cuda_nvrm_provider = {
	.backend = "nvrm",
	.kind = CUDA_PROVIDER_NATIVE,
	/* The memory backend of the provider: the RM's own memory. */
	.mem = &cuda_nvrm_mem_ops,
	.launch = &cuda_nvrm_launch_ops,
	/* The stream and event backend: the compute queue and the
	 * semaphores of libnvrm. */
	.sync = &cuda_nvrm_sync_ops,
	/* The virtual memory backend: the address space of the RM client and
	 * the page tables of the GPU. */
	.vmm = &cuda_nvrm_vmm_ops,
	.enumerate = cuda_nvrm_provider_enumerate,
	.name = cuda_nvrm_provider_name,
	.uuid = cuda_nvrm_provider_uuid,
	.memory = cuda_nvrm_provider_memory,
	.attribute = cuda_nvrm_provider_attribute,
	.pci_location = cuda_nvrm_provider_pci_location,
};

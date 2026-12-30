/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * What the files of the nvrm provider share: the table of calls of libnvrm,
 * the state of the enumeration, the context and the allocation, and the
 * failure translation.  The concerns are one file each: cuda_nvrm_calls.c
 * (the library), cuda_nvrm_device.c (the devices), cuda_nvrm_memory.c (the
 * memory), cuda_nvrm_launch.c (the kernels) and cuda_nvrm.c (the provider).
 */
#ifndef CUDA_NATIVE_CUDA_NVRM_INTERNAL_H_
#define CUDA_NATIVE_CUDA_NVRM_INTERNAL_H_

#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "cuda_internal.h"
#include "cuda_nvrm.h"
#include "cuda_nvrm_compute.h"
#include "cuda_nvrm_sem.h"

/* The library the provider talks to. */
#define NVRM_LIBRARY "libnvrm.so.1"

/* What the provider holds after the enumeration. */
struct cuda_nvrm_device_state {
	nvrm_ctx *ctx;
	nvrm_device *device[NVRM_MAX_GPUS];
	unsigned count;
};

/* One context: the RM client and the device it belongs to. */
typedef struct nvrm_context {
	nvrm_device *device;
	nvrm_client *client;
	/* The compute queue of the context, opened by the first module: the
	 * modules of a context load from any thread, and the queue is opened
	 * once (queue_lock). */
	pthread_mutex_t queue_lock;
	nvrm_compute *compute;
	/* The semaphore pool of the context, made by the first event: one
	 * slot for each event (queue_lock). */
	nvrm_sem_pool *sem_pool;
	/* The allocations the client refused to unmap for the GPU: the memory
	 * and its addresses are still the client's, and the unmap is asked
	 * again at the next allocation, at a free and at the teardown
	 * (pending_lock). */
	pthread_mutex_t pending_lock;
	struct nvrm_object *pending;
	unsigned pending_count;
} nvrm_context;

/* The number of allocations waiting for the client to unmap them at which
 * new allocations stop until the client has taken some.  It is a threshold
 * for allocating, not a limit of the list: a free always puts its object on
 * the list when the client refuses (the memory is gone for the caller), so
 * the list can pass the threshold by the allocations that were live when the
 * refusals began. */
#define NVRM_PENDING_THRESHOLD	64

/* One allocation: the RM's memory object and the address the GPU knows it
 * by. */
typedef struct nvrm_object {
	nvrm_client *client;
	nvrm_mem *memory;
	uint64_t va;
	size_t bytes;
	nvrm_context *owner;		/* the context that made it */
	struct nvrm_object *next;	/* the list of pending clean-ups */
} nvrm_object;

/* The calls of libnvrm (cuda_nvrm_calls.c); filled when the provider is
 * first used. */
extern cuda_nvrm_api cuda_nvrm_calls;
extern int cuda_nvrm_calls_ready;
/* The enumeration (cuda_nvrm_device.c). */
extern struct cuda_nvrm_device_state cuda_nvrm_state;

/* The library the provider loads. */
const char *cuda_nvrm_library_name(void);
/* Load libnvrm for one interface and bind its calls (cuda_nvrm_calls.c). */
int cuda_nvrm_load_interface(int *ready, int (*bind)(void *handle),
    void (*clear)(void), const char *missing);
/* The calls are ready: either the library was loaded or the test bound
 * them.  0 when ready. */
int cuda_nvrm_ready(void);
/* The result of a call of libnvrm, as a CUDA result. */
CUresult cuda_nvrm_result(int rc, const char *message);
/* Close the compute queue of a context, if it opened one
 * (cuda_nvrm_launch.c). */
CUresult cuda_nvrm_compute_close(nvrm_context *model);
/* Wait for the compute queue of a context to be idle; a context with no
 * queue has nothing to wait for (cuda_nvrm_launch.c). */
CUresult cuda_nvrm_compute_wait_idle(nvrm_context *model);
/* Destroy the semaphore pool of a context, if it made one
 * (cuda_nvrm_sync.c). */
void cuda_nvrm_sync_context_close(nvrm_context *model);
/* The device information of one GPU, or null. */
const nvrm_device_info *cuda_nvrm_device_info(unsigned index);
/* The capacity of the device memory; the free part is cuda_nvrm_memory.c's. */
CUresult cuda_nvrm_total_bytes(const nvrm_device_info *info, size_t *total);
/* Destroy a context: its compute queue, then its RM client. */
CUresult cuda_nvrm_context_destroy(void *context);

/* The device calls of the provider table (cuda_nvrm_device.c). */
CUresult cuda_nvrm_provider_enumerate(unsigned *count);
CUresult cuda_nvrm_provider_name(unsigned index, char *name, int len);
CUresult cuda_nvrm_provider_pci(unsigned index, struct cuda_pci *id);
CUresult cuda_nvrm_provider_uuid(unsigned index, CUuuid *uuid);
CUresult cuda_nvrm_provider_memory(unsigned index, size_t *bytes);
CUresult cuda_nvrm_provider_attribute(unsigned index,
    CUdevice_attribute attribute, int *value);

/* Whether the GPU exposes the page size used for native VMM allocations. */
bool cuda_nvrm_vmm_page_supported(const nvrm_list *pages);

/* The memory and launch backends of the provider table. */
extern const cuda_mem_ops cuda_nvrm_mem_ops;
extern const cuda_launch_ops cuda_nvrm_launch_ops;

#endif

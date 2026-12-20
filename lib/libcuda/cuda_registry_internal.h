/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * What the files of the registry share: the table of the devices, the
 * contexts and the allocations, and the one lock that guards them.  The
 * concerns are one file each: cuda_registry_provider.c (the providers),
 * cuda_registry_device.c (the devices), cuda_registry_context.c (the
 * contexts) and cuda_registry_alloc.c (the allocations); cuda_registry.c
 * holds the state itself.
 */
#ifndef CUDA_NATIVE_CUDA_REGISTRY_INTERNAL_H_
#define CUDA_NATIVE_CUDA_REGISTRY_INTERNAL_H_

#include <pthread.h>

#include "cuda_internal.h"

extern struct cuda_registry_table {
	CUresult result;
	const cuda_provider *provider;
	cuda_device physical[CUDA_NATIVE_MAX_PHYSICAL_DEVICES];
	unsigned physical_count;
	/* The visible list holds more pointers than the library exposes, so the
	 * exposed-device limit is a policy limit and not a buffer bound. */
	cuda_device *visible[CUDA_NATIVE_MAX_PHYSICAL_DEVICES];
	unsigned visible_count;
	/* The contexts the caller created with cuCtxCreate. */
	cuda_context *created;
	/* Monotonic across primary releases and created-context teardown. */
	unsigned long long last_context_id;
	unsigned long long last_stream_id;
	/* The allocations of every context.  The registry owns them, so it
	 * knows which context they belong to and frees them when that
	 * context goes away. */
	cuda_allocation *allocations;
} registry;

/* The lock of the registry.  The condition is signalled, under the lock,
 * when an allocation has no call using it, or when the teardown of a primary
 * context is done. */
extern pthread_mutex_t cuda_registry_lock;
extern pthread_cond_t cuda_registry_idle;

/* A wait with the lock of the registry held is not a point where the thread
 * may be cancelled. */
void cuda_registry_wait_nocancel(pthread_cond_t *cond, pthread_mutex_t *lock);

/* These calls require the registry lock. */
CUcontext cuda_current_context_locked(void);
cuda_device *cuda_context_lookup_locked(const void *context);
CUresult cuda_context_push_locked(CUcontext context);
void cuda_context_unbind_locked(CUcontext context);

#ifdef CUDA_NATIVE_TESTING
void cuda_test_context_stack_oom(void);
#endif

/* The providers (cuda_registry_provider.c). */
const cuda_provider *cuda_registry_provider_find(const char *backend);
int cuda_registry_provider_takes_profiles(const cuda_provider *provider);
/* Publish the provider the registry selected, for the readers that ask which
 * provider is in use. */
void cuda_registry_provider_publish(const cuda_provider *provider);

/* Free every allocation of a context that is going away
 * (cuda_registry_alloc.c). */
void cuda_registry_release_allocations(struct CUctx_st *context);

#endif

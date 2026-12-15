/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda_nvrm_sem.h - the semaphore calls the nvrm provider makes for its
 * events, in one table like cuda_nvrm_compute.h.
 *
 * The types and the calls are libnvrm's own (nvrm/nvrm_sem.h, symbol version
 * NVRM_2.3): the provider resolves the calls with dlsym by the "nvrm_" names
 * in the comments, and a test binds a scripted copy.  A libnvrm without them
 * makes an event answer CUDA_ERROR_NOT_SUPPORTED with a reason.
 */
#ifndef CUDA_NATIVE_CUDA_NVRM_SEM_H_
#define CUDA_NATIVE_CUDA_NVRM_SEM_H_

#include <stddef.h>
#include <stdint.h>

#include <nvrm/nvrm.h>
#include <nvrm/nvrm_sem.h>

typedef struct cuda_nvrm_sem_api {
	/* nvrm_sem_pool_create */
	int	(*pool_create)(nvrm_client *cl, const nvrm_sem_pool_params *p,
		    nvrm_sem_pool **poolp);
	/* nvrm_sem_pool_destroy */
	void	(*pool_destroy)(nvrm_sem_pool *pool);
	/* nvrm_sem_pool_alloc */
	int	(*pool_alloc)(nvrm_sem_pool *pool, nvrm_sem_slot **slotp);
	/* nvrm_sem_pool_free */
	int	(*pool_free)(nvrm_sem_pool *pool, nvrm_sem_slot *slot);
	/* nvrm_sem_pool_read */
	int	(*pool_read)(nvrm_sem_pool *pool, nvrm_sem_slot *slot,
		    uint64_t *value);
	/* nvrm_sem_wait: until the slot has reached the value, or the
	 * deadline (nanoseconds from now; UINT64_MAX is none) */
	int	(*wait)(nvrm_sem_pool *pool, nvrm_sem_slot *slot,
		    uint64_t value, uint64_t timeout_ns);
	/* nvrm_sem_signal: the CPU releases the slot to the value */
	int	(*signal)(nvrm_sem_pool *pool, nvrm_sem_slot *slot,
		    uint64_t value);
} cuda_nvrm_sem_api;

/* Bind the calls of the semaphore interface.  A test binds a scripted copy;
 * the provider otherwise resolves them from libnvrm when it first needs
 * them. */
void cudaNvrmBindSemApi(const cuda_nvrm_sem_api *api);

#endif

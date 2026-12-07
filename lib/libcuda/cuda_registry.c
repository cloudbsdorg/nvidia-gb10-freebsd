/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The registry, the shared state: the table of the devices, the contexts and
 * the allocations, and the one lock that guards them.  The concerns are one
 * file each: cuda_registry_provider.c, cuda_registry_device.c,
 * cuda_registry_context.c and cuda_registry_alloc.c.
 */
#include <pthread.h>

#include "cuda_internal.h"
#include "cuda_registry_internal.h"

struct cuda_registry_table registry;

pthread_mutex_t cuda_registry_lock = PTHREAD_MUTEX_INITIALIZER;
/* Signalled, under the lock, when an allocation has no call using it, or
 * when the teardown of a primary context is done. */
pthread_cond_t cuda_registry_idle = PTHREAD_COND_INITIALIZER;

/* A wait with the lock of the registry held is not a point where the thread
 * may be cancelled: a cancelled thread would leave with the lock, or with an
 * allocation that is out of the list and owned by nobody. */
void
cuda_registry_wait_nocancel(pthread_cond_t *cond, pthread_mutex_t *lock)
{
	int old;

	(void)pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &old);
	pthread_cond_wait(cond, lock);
	(void)pthread_setcancelstate(old, &old);
}

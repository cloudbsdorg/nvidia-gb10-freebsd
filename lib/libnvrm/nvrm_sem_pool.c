/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_sem_pool.c - the semaphore pool: the table of slots, create, destroy
 *   and the slots handed out.
 */

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "nvrm_sem_priv.h"
#include "nvrm_va_limit.h"

/* The pools that are alive: see nvrm_live in nvrm_internal.h.  A call that
 * names a pool that was destroyed (or whose client was closed) is refused
 * with NVRM_E_INVAL, and writes nothing, since no client is left to say so. */
nvrm_live_set nvrm_sem_live_pools = NVRM_LIVE_SET_INIT;
_Static_assert(offsetof(nvrm_sem_pool, live) == 0,
    "the live link is the first member: the pointer of the pool is the link");

/* The table of a pool: one place for every slot, each knowing its index. */
nvrm_sem_slot *
nvrm_sem_nvrm_sem_table(unsigned slots)
{
	nvrm_sem_slot *tab = NVRM_CALLOC(slots, sizeof(*tab));
	unsigned i;

	if (tab != NULL)
		for (i = 0; i < slots; i++)
			tab[i].index = i;
	return (tab);
}

/* The pool joins the client's list and the set of live pools.  The list is
 * the client's own: it is changed under the client's lock, like the other
 * lists of the client, so that several threads of one client may make and
 * destroy pools. */
void
nvrm_sem_pool_link(nvrm_sem_pool *pool)
{
	nvrm_client *cl = pool->cl;

	(void)pthread_mutex_lock(&cl->errlock);
	pool->next = cl->pools;
	cl->pools = pool;
	(void)pthread_mutex_unlock(&cl->errlock);
	nvrm_live_add(&nvrm_sem_live_pools, &pool->live);
}

/* Release what the pool holds: the event, the mapping, the memory, the
 * address space and the table of the slots.
 * Time: O(1).  Space: O(1). */
void
nvrm_sem_pool_release_one(nvrm_sem_pool *pool)
{
	if (pool->event != NULL)
		(void)nvrm_event_close(pool->event);
	if (pool->cpu != NULL)
		(void)nvrm_mem_unmap_cpu(pool->mem);
	if (pool->mem != NULL)
		nvrm_mem_free(pool->mem);
	if (pool->va != 0)
		(void)nvrm_va_release(pool->cl, pool->va);
	free(pool->tab);
	free(pool);
}

/* The end of the addresses a semaphore of this device may have: the host
 * class releases it and a launch of the compute class reports to it, and the
 * narrower field decides. */
static uint64_t
nvrm_sem_pool_limit(const nvrm_client *cl)
{
	uint64_t host = nvrm_va_limit_of_use(cl->va_class,
	    NVRM_VA_USE_HOST_SEMAPHORE);
	uint64_t report = nvrm_va_limit_of_use(cl->va_class,
	    NVRM_VA_USE_REPORT_SEMAPHORE);

	return (report < host ? report : host);
}

/* The pool's memory: its VA below the narrowest semaphore field, the system
 * memory, the mappings for the GPU and the CPU, zeroed. */
static int
nvrm_sem_pool_memory(nvrm_client *cl, nvrm_sem_pool *pool, uint64_t mapbytes)
{
	nvrm_va_params vp;
	nvrm_mem_params mp;
	nvrm_gpu_map_params gp;
	int rc;

	/* a semaphore is released by the host class and reported by a launch:
	 * the address goes into the narrower of the two fields, and a pool the
	 * RM placed above it would release to a cut address (a wait that never
	 * ends, or a write into foreign memory) */
	vp = (nvrm_va_params){ .bytes = mapbytes };
	rc = nvrm_va_reserve_below(cl, &vp, nvrm_sem_pool_limit(cl),
	    &pool->va);
	if (rc != NVRM_OK)
		return (rc);
	mp = (nvrm_mem_params){ .kind = NVRM_MEM_SYSMEM, .bytes = mapbytes };
	rc = nvrm_mem_alloc(cl, &mp, &pool->mem);
	if (rc != NVRM_OK)
		return (rc);
	gp = (nvrm_gpu_map_params){ .va = pool->va, .length = mapbytes };
	rc = nvrm_mem_map_gpu(pool->mem, &gp);
	if (rc != NVRM_OK)
		return (rc);
	rc = nvrm_mem_map_cpu(pool->mem, NVRM_CPU_READ | NVRM_CPU_WRITE,
	    &pool->cpu);
	if (rc != NVRM_OK)
		return (rc);
	memset(pool->cpu, 0, mapbytes);
	return (NVRM_OK);
}

/* The call's arguments: the refusals, and the slots of the pool. */
static int
nvrm_sem_pool_check(nvrm_client *cl, const nvrm_sem_pool_params *p,
    nvrm_sem_pool **poolp, unsigned *slots)
{
	if (p == NULL || poolp == NULL)
		return (nvrm_client_fail(cl, NVRM_E_INVAL, "a semaphore pool "
		    "needs its parameters and somewhere to be returned"));
	*poolp = NULL;
	if (!nvrm_size_ok(p->size, sizeof(*p)))
		return (nvrm_client_fail(cl, NVRM_E_INVAL, "nvrm_sem_pool_"
		    "params.size must be 0 or sizeof(nvrm_sem_pool_params)"));
	if (p->flags != 0 || p->reserved != 0)
		return (nvrm_client_fail(cl, NVRM_E_INVAL, "unknown semaphore "
		    "pool flags"));
	if (!nvrm_owner_is_me(&cl->owner))
		return (nvrm_client_fail(cl, NVRM_E_DENIED, "this process did "
		    "not open the client: it may only release what it holds"));
	if (!cl->allow_map)
		return (nvrm_client_fail(cl, NVRM_E_DENIED, "open the client "
		    "with NVRM_OPEN_ALLOW_MAP to make a semaphore pool"));
	*slots = p->slots != 0 ? p->slots : NVRM_SEM_SLOTS_DEFAULT;
	if (*slots > NVRM_SEM_SLOTS_MAX)
		return (nvrm_client_fail(cl, NVRM_E_INVAL, "a semaphore pool "
		    "holds at most %u slots", NVRM_SEM_SLOTS_MAX));
	return (NVRM_OK);
}

int
nvrm_sem_pool_create(nvrm_client *cl, const nvrm_sem_pool_params *p,
    nvrm_sem_pool **poolp)
{
	nvrm_sem_pool *pool;
	uint64_t bytes, mapbytes;
	unsigned slots;
	int rc;

	if (!nvrm_client_is_live(cl))
		return (NVRM_E_INVAL);
	rc = nvrm_sem_pool_check(cl, p, poolp, &slots);
	if (rc != NVRM_OK)
		return (rc);
	bytes = (uint64_t)slots * NVRM_SEM_SLOT_BYTES;
	/* The reservation and the mapping are in whole pages; the slots
	 * that are left over are not used. */
	mapbytes = (bytes + NVRM_SEM_PAGE - 1) & ~(NVRM_SEM_PAGE - 1);
	pool = NVRM_CALLOC(1, sizeof(*pool));
	if (pool == NULL)
		return (nvrm_client_fail(cl, NVRM_E_NOMEM, "out of memory"));
	pool->cl = cl;
	pool->nslots = slots;
	pool->bytes = bytes;
	pool->tab = nvrm_sem_nvrm_sem_table(slots);
	if (pool->tab == NULL) {
		free(pool);
		return (nvrm_client_fail(cl, NVRM_E_NOMEM, "out of memory"));
	}
	rc = nvrm_sem_pool_memory(cl, pool, mapbytes);
	if (rc != NVRM_OK)
		goto bad;
	if (cl->ops->event != NULL) {
		rc = nvrm_event_open(cl, &pool->event);
		if (rc != NVRM_OK)
			goto bad;
	}
	nvrm_sem_pool_link(pool);
	*poolp = pool;
	return (NVRM_OK);

bad:
	nvrm_sem_pool_release_one(pool);
	return (rc);
}

void
nvrm_sem_pool_destroy(nvrm_sem_pool *pool)
{
	nvrm_sem_pool **pp;

	if (pool == NULL || !nvrm_live_has(&nvrm_sem_live_pools, pool))
		return;
	(void)nvrm_live_del(&nvrm_sem_live_pools, pool);
	/* The pool leaves the client's list before it goes: the list is
	 * what the client close walks, and a pool that is still on it must
	 * not be freed twice. */
	(void)pthread_mutex_lock(&pool->cl->errlock);
	for (pp = &pool->cl->pools; *pp != pool; pp = &(*pp)->next)
		;
	*pp = pool->next;
	(void)pthread_mutex_unlock(&pool->cl->errlock);
	nvrm_sem_pool_release_one(pool);
}

/* Destroy every pool of a client that is still live: the client is
 * closing, and it frees the memory and the event the pools hold. */
void
nvrm_sem_pool_release(nvrm_client *cl)
{
	while (cl->pools != NULL)
		nvrm_sem_pool_destroy(cl->pools);
}

int
nvrm_sem_pool_alloc(nvrm_sem_pool *pool, nvrm_sem_slot **slotp)
{
	unsigned i;

	if (!nvrm_live_has(&nvrm_sem_live_pools, pool))
		return (NVRM_E_INVAL);
	if (slotp == NULL)
		return (nvrm_client_fail(pool->cl, NVRM_E_INVAL, "a slot needs "
		    "somewhere to be returned"));
	*slotp = NULL;
	for (i = 0; i < pool->nslots; i++)
		if (!pool->tab[i].used)
			break;
	if (i == pool->nslots)
		return (nvrm_client_fail(pool->cl, NVRM_E_NOSLOT, "the "
		    "semaphore pool has no free slot"));
	pool->tab[i].used = 1;
	*slotp = &pool->tab[i];
	return (NVRM_OK);
}

/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_sem_slot.c - the slots of a pool: the checks, the address, the read,
 *   the signal, export and import.
 */

#include <stdint.h>
#include <stdlib.h>

#include "nvrm_sem_priv.h"

/* Is the pointer one of the places of the table?  The pointer is only
 * compared with the table, never dereferenced. */
static int
slot_in_table(const nvrm_sem_pool *pool, const nvrm_sem_slot *slot)
{
	uintptr_t first = (uintptr_t)pool->tab;
	uintptr_t at = (uintptr_t)slot;

	if (at < first ||
	    at >= first + (uintptr_t)pool->nslots * sizeof(*pool->tab))
		return (0);
	return ((at - first) % sizeof(*pool->tab) == 0);
}

/* The pool must be alive (a destroyed pool, and the pool of a closed
 * client, have no client left to say so: the call returns NVRM_E_INVAL and
 * writes nothing), and the slot must be one of its own that was handed out
 * and not given back. */
int
nvrm_sem_slot_check(nvrm_sem_pool *pool, nvrm_sem_slot *slot)
{
	if (!nvrm_live_has(&nvrm_sem_live_pools, pool))
		return (NVRM_E_INVAL);
	if (!slot_in_table(pool, slot))
		return (nvrm_client_fail(pool->cl, NVRM_E_INVAL,
		    "the slot does "
		    "not belong to this semaphore pool"));
	if (!slot->used)
		return (nvrm_client_fail(pool->cl, NVRM_E_INVAL, "the slot is "
		    "not in use: it was given back"));
	return (NVRM_OK);
}

int
nvrm_sem_pool_free(nvrm_sem_pool *pool, nvrm_sem_slot *slot)
{
	int rc = nvrm_sem_slot_check(pool, slot);

	if (rc != NVRM_OK)
		return (rc);
	slot->used = 0;
	return (NVRM_OK);
}

int
nvrm_sem_pool_slot_va(nvrm_sem_pool *pool, nvrm_sem_slot *slot, uint64_t *va)
{
	int rc = nvrm_sem_slot_check(pool, slot);

	if (rc != NVRM_OK)
		return (rc);
	if (va == NULL)
		return (nvrm_client_fail(pool->cl, NVRM_E_INVAL, "the address "
		    "needs somewhere to be returned"));
	if (pool->imported)
		return (nvrm_client_fail(pool->cl, NVRM_E_NOTSUP, "an "
		    "imported pool has no GPU mapping of its own"));
	*va = pool->va + (uint64_t)slot->index * NVRM_SEM_SLOT_BYTES;
	return (NVRM_OK);
}

int
nvrm_sem_pool_read(nvrm_sem_pool *pool, nvrm_sem_slot *slot, uint64_t *value)
{
	int rc = nvrm_sem_slot_check(pool, slot);

	if (rc != NVRM_OK)
		return (rc);
	if (value == NULL)
		return (nvrm_client_fail(pool->cl, NVRM_E_INVAL, "the value "
		    "needs somewhere to be returned"));
	*value = nvrm_sem_slot_read(pool, slot->index);
	return (NVRM_OK);
}

int
nvrm_sem_signal(nvrm_sem_pool *pool, nvrm_sem_slot *slot, uint64_t value)
{
	int rc = nvrm_sem_slot_check(pool, slot);

	if (rc != NVRM_OK)
		return (rc);
	nvrm_sem_slot_write(pool, slot->index, value);
	if (pool->event == NULL)
		return (nvrm_client_fail(pool->cl, NVRM_E_NOTSUP, "the backend "
		    "has no OS event: the wake could not be raised"));
	return (nvrm_event_trigger(pool->event));
}

int
nvrm_sem_export(nvrm_sem_pool *pool, nvrm_sem_slot *slot, int *fd,
    nvrm_sem_ext *ext)
{
	int rc = nvrm_sem_slot_check(pool, slot);

	if (rc != NVRM_OK)
		return (rc);
	if (pool->imported)
		return (nvrm_client_fail(pool->cl, NVRM_E_NOTSUP, "an imported "
		    "pool cannot be exported again"));
	if (fd == NULL || ext == NULL)
		return (nvrm_client_fail(pool->cl, NVRM_E_INVAL, "the export "
		    "needs somewhere to return the descriptor and the "
		    "external semaphore descriptor"));
	rc = nvrm_mem_export_fd(pool->mem, fd);
	if (rc != NVRM_OK)
		return (rc);
	ext->magic = NVRM_SEM_EXT_MAGIC;
	ext->version = NVRM_SEM_EXT_VERSION;
	ext->slot = slot->index;
	ext->slot_bytes = NVRM_SEM_SLOT_BYTES;
	ext->reserved = 0;
	ext->pool_bytes = pool->bytes;
	return (NVRM_OK);
}

int
nvrm_sem_import(nvrm_client *cl, int fd, const nvrm_sem_ext *ext,
    nvrm_sem_pool **poolp, nvrm_sem_slot **slotp)
{
	nvrm_sem_pool *pool;
	nvrm_mem *mem = NULL;
	uint64_t held;
	unsigned slots;
	int rc;

	if (!nvrm_client_is_live(cl))
		return (NVRM_E_INVAL);
	if (ext == NULL || poolp == NULL || slotp == NULL)
		return (nvrm_client_fail(cl, NVRM_E_INVAL, "the import needs "
		    "the external semaphore descriptor and somewhere to return "
		    "the pool and the slot"));
	*poolp = NULL;
	*slotp = NULL;
	if (ext->magic != NVRM_SEM_EXT_MAGIC ||
	    ext->version != NVRM_SEM_EXT_VERSION)
		return (nvrm_client_fail(cl, NVRM_E_INVAL, "the external "
		    "semaphore descriptor is not one of ours"));
	if (ext->slot_bytes != NVRM_SEM_SLOT_BYTES || ext->reserved != 0)
		return (nvrm_client_fail(cl, NVRM_E_INVAL, "the external "
		    "semaphore descriptor has another slot size"));
	if (ext->pool_bytes == 0 ||
	    ext->pool_bytes % NVRM_SEM_SLOT_BYTES != 0)
		return (nvrm_client_fail(cl, NVRM_E_INVAL, "the external "
		    "semaphore descriptor has another pool size"));
	/* The descriptor is a peer's word: its size is bounded like a pool
	 * of our own before anything is derived from it (a 64-bit size is
	 * not cut to a 32-bit count), and then by the memory that was
	 * imported. */
	if (ext->pool_bytes > (uint64_t)NVRM_SEM_SLOTS_MAX *
	    NVRM_SEM_SLOT_BYTES)
		return (nvrm_client_fail(cl, NVRM_E_INVAL, "the external "
		    "semaphore descriptor has another pool size: more than %u "
		    "slots", NVRM_SEM_SLOTS_MAX));
	slots = (unsigned)(ext->pool_bytes / NVRM_SEM_SLOT_BYTES);
	if (ext->slot >= slots)
		return (nvrm_client_fail(cl, NVRM_E_INVAL, "the external "
		    "semaphore descriptor names a slot outside the pool"));
	rc = nvrm_mem_import_fd(cl, fd, &mem);
	if (rc != NVRM_OK)
		return (rc);
	held = mem->bytes;
	if (ext->pool_bytes > held) {
		nvrm_mem_free(mem);
		return (nvrm_client_fail(cl, NVRM_E_INVAL, "the external "
		    "semaphore descriptor has another pool size: the imported "
		    "memory holds %ju bytes, the descriptor claims %ju",
		    (uintmax_t)held, (uintmax_t)ext->pool_bytes));
	}
	pool = NVRM_CALLOC(1, sizeof(*pool));
	if (pool == NULL) {
		nvrm_mem_free(mem);
		return (nvrm_client_fail(cl, NVRM_E_NOMEM, "out of memory"));
	}
	pool->cl = cl;
	pool->mem = mem;
	pool->bytes = ext->pool_bytes;
	pool->nslots = slots;
	pool->imported = 1;
	pool->tab = nvrm_sem_nvrm_sem_table(slots);
	if (pool->tab == NULL) {
		nvrm_mem_free(mem);
		free(pool);
		return (nvrm_client_fail(cl, NVRM_E_NOMEM, "out of memory"));
	}
	rc = nvrm_mem_map_cpu(mem, NVRM_CPU_READ | NVRM_CPU_WRITE, &pool->cpu);
	if (rc != NVRM_OK)
		goto bad;
	if (cl->ops->event != NULL) {
		rc = nvrm_event_open(cl, &pool->event);
		if (rc != NVRM_OK)
			goto bad;
	}
	pool->tab[ext->slot].used = 1;
	nvrm_sem_pool_link(pool);
	*poolp = pool;
	*slotp = &pool->tab[ext->slot];
	return (NVRM_OK);

bad:
	nvrm_sem_pool_release_one(pool);
	return (rc);
}

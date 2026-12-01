/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_sem.c - the semaphore pool of a device: 64-bit slots in system
 * memory, the CPU wait on them and the CPU signal.
 *
 * The pool is one object of system memory, mapped for the GPU and for the
 * CPU.  It is never a mapping of the device's own memory: a CPU wait reads
 * the value of a slot constantly, and device memory is not memory the CPU
 * may read that way.
 *
 * The wait is a bounded spin and then a wait on the OS event of the client:
 * the waiter reads the values, drains the event, reads them again and only
 * then sleeps, so a wake that arrives between the first read and the sleep
 * is not lost.  Every round checks the deadline and the health of the
 * device.
 */
#include <sys/types.h>

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "nvrm_internal.h"

/* The bounded spin before a waiter sleeps: the number of times it reads
 * the values.  A test sets it to 0. */
uint64_t nvrm_sem_spin_iters = NVRM_SEM_SPIN_ITERS;

/* The granularity of a reservation: the pool is reserved and mapped in
 * whole pages, and the slots that are left over are not used. */
#define NVRM_SEM_PAGE	4096ULL

/* The pause of a spin loop. */
static inline void
sem_relax(void)
{
#if defined(__aarch64__)
	__asm__ __volatile__("yield" ::: "memory");
#elif defined(__amd64__)
	__asm__ __volatile__("pause" ::: "memory");
#else
	__atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}

struct nvrm_sem_pool {
	nvrm_client	*cl;
	nvrm_mem	*mem;
	nvrm_event	*event;		/* NULL when the backend has none */
	uint64_t	va;		/* the GPU address of the pool */
	void		*cpu;		/* the CPU mapping */
	uint64_t	bytes;
	unsigned	nslots;
	unsigned char	*used;		/* one byte per slot: in use */
	int		imported;	/* the memory came from a peer */
	struct nvrm_sem_pool *next;	/* the next pool of the client */
};

struct nvrm_sem_slot {
	nvrm_sem_pool	*pool;
	unsigned	index;
};

/* The value of a slot, read with the order the GPU's write needs. */
static uint64_t
slot_read(const nvrm_sem_pool *pool, unsigned index)
{
	const uint64_t *p = (const uint64_t *)((const char *)pool->cpu +
	    (uint64_t)index * NVRM_SEM_SLOT_BYTES);

	return (__atomic_load_n(p, __ATOMIC_ACQUIRE));
}

/* The value of a slot, written with the order a reader needs. */
static void
slot_write(nvrm_sem_pool *pool, unsigned index, uint64_t value)
{
	uint64_t *p = (uint64_t *)((char *)pool->cpu +
	    (uint64_t)index * NVRM_SEM_SLOT_BYTES);

	__atomic_store_n(p, value, __ATOMIC_RELEASE);
}

/*
 * The compare the GPU acquire uses: the value has reached the one wanted
 * when the difference is not negative.  It is a circular compare, so the
 * two sides agree on the values that are far apart.
 */
static int
slot_reached(uint64_t current, uint64_t wanted)
{
	return ((int64_t)(current - wanted) >= 0);
}

/* Is one of the wanted values reached?  Then which one. */
static int
wait_reached(nvrm_sem_pool *pool, const nvrm_sem_wait_req *reqs, unsigned n,
    unsigned *which)
{
	unsigned i;

	for (i = 0; i < n; i++) {
		if (slot_reached(slot_read(pool, reqs[i].slot->index),
		    reqs[i].value)) {
			if (which != NULL)
				*which = i;
			return (1);
		}
	}
	return (0);
}

/* How long to wait for a wake: a slice, but never past the deadline. */
static int
poll_ms(uint64_t deadline)
{
	uint64_t ms = nvrm_chan_slice_ns / 1000000ULL;

	if (deadline != UINT64_MAX) {
		uint64_t left = deadline - nvrm_now_ns();
		uint64_t leftms = left / 1000000ULL;

		if (leftms < ms)
			ms = leftms;
	}
	return ((int)ms + 1);
}

/* The pause of a stale readiness: the descriptor said it was readable and
 * had nothing to say. */
static void
short_sleep(void)
{
	struct timespec ts = { .tv_sec = 0, .tv_nsec = 1000000L };

	(void)nanosleep(&ts, NULL);
}

/*
 * The device is lost when a channel of the client is dead: a timeline
 * semaphore is not bound to one channel, so the waiter asks every channel
 * of the client for its status, and the status call refreshes it.
 */
static int
client_lost(nvrm_client *cl)
{
	nvrm_chan *it;

	for (it = cl->channels; it != NULL; it = it->next) {
		nvrm_chan_status st = { .size = sizeof(st) };

		(void)nvrm_chan_status_get(it, &st);
		if (st.state != NVRM_CHAN_ALIVE)
			return (1);
	}
	return (0);
}

/* The wait itself: the bounded spin, then the rounds of the event. */
static int
sem_wait(nvrm_sem_pool *pool, const nvrm_sem_wait_req *reqs, unsigned n,
    unsigned *which, uint64_t timeout_ns)
{
	uint64_t deadline;
	unsigned i;

	if (pool->event == NULL)
		return (nvrm_client_fail(pool->cl, NVRM_E_NOTSUP, "the backend "
		    "has no OS event: a CPU wait needs one"));
	deadline = nvrm_make_deadline(timeout_ns);
	for (i = 0; i < nvrm_sem_spin_iters; i++) {
		if (wait_reached(pool, reqs, n, which))
			return (NVRM_OK);
		sem_relax();
	}
	for (;;) {
		int nbytes, rc;

		if (wait_reached(pool, reqs, n, which))
			return (NVRM_OK);
		if (client_lost(pool->cl))
			return (nvrm_client_fail(pool->cl, NVRM_E_LOST, "the "
			    "device is lost: a channel of the client is dead"));
		if (nvrm_deadline_reached(deadline))
			return (nvrm_client_fail(pool->cl, NVRM_E_TIMEOUT,
			    "timed out waiting for a semaphore value"));
		nbytes = nvrm_event_drain(pool->event);
		if (nbytes < 0)
			return (nvrm_client_fail(pool->cl, NVRM_E_IO, "the "
			    "event of the client could not be drained"));
		if (wait_reached(pool, reqs, n, which))
			return (NVRM_OK);
		rc = nvrm_event_poll(pool->event, poll_ms(deadline));
		if (rc < 0) {
			if (errno == EINTR)
				continue;
			return (nvrm_client_fail(pool->cl, NVRM_E_IO, "the "
			    "event of the client could not be waited for: %s",
			    strerror(errno)));
		}
		if (rc > 0) {
			if (wait_reached(pool, reqs, n, which))
				return (NVRM_OK);
			short_sleep();
		}
	}
}

/* Release what the pool holds: the event, the mapping, the memory and the
 * address space. */
static void
pool_release(nvrm_sem_pool *pool)
{
	if (pool->event != NULL)
		nvrm_event_close(pool->event);
	if (pool->cpu != NULL)
		(void)nvrm_mem_unmap_cpu(pool->mem);
	if (pool->mem != NULL)
		nvrm_mem_free(pool->mem);
	if (pool->va != 0)
		(void)nvrm_va_release(pool->cl, pool->va);
	free(pool->used);
	free(pool);
}

int
nvrm_sem_pool_create(nvrm_client *cl, const nvrm_sem_pool_params *p,
    nvrm_sem_pool **poolp)
{
	nvrm_sem_pool *pool;
	nvrm_va_params vp;
	nvrm_mem_params mp;
	nvrm_gpu_map_params gp;
	uint64_t bytes, mapbytes;
	unsigned slots;
	int rc;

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
	slots = p->slots != 0 ? p->slots : NVRM_SEM_SLOTS_DEFAULT;
	if (slots > NVRM_SEM_SLOTS_MAX)
		return (nvrm_client_fail(cl, NVRM_E_INVAL, "a semaphore pool "
		    "holds at most %u slots", NVRM_SEM_SLOTS_MAX));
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
	pool->used = NVRM_CALLOC(slots, sizeof(*pool->used));
	if (pool->used == NULL) {
		free(pool);
		return (nvrm_client_fail(cl, NVRM_E_NOMEM, "out of memory"));
	}
	vp = (nvrm_va_params){ .bytes = mapbytes };
	rc = nvrm_va_reserve(cl, &vp, &pool->va);
	if (rc != NVRM_OK)
		goto bad;
	mp = (nvrm_mem_params){ .kind = NVRM_MEM_SYSMEM, .bytes = mapbytes };
	rc = nvrm_mem_alloc(cl, &mp, &pool->mem);
	if (rc != NVRM_OK)
		goto bad;
	gp = (nvrm_gpu_map_params){ .va = pool->va, .length = mapbytes };
	rc = nvrm_mem_map_gpu(pool->mem, &gp);
	if (rc != NVRM_OK)
		goto bad;
	rc = nvrm_mem_map_cpu(pool->mem, NVRM_CPU_READ | NVRM_CPU_WRITE,
	    &pool->cpu);
	if (rc != NVRM_OK)
		goto bad;
	memset(pool->cpu, 0, mapbytes);
	if (cl->ops->event != NULL) {
		rc = nvrm_event_open(cl, &pool->event);
		if (rc != NVRM_OK)
			goto bad;
	}
	pool->next = cl->pools;
	cl->pools = pool;
	*poolp = pool;
	return (NVRM_OK);

bad:
	pool_release(pool);
	return (rc);
}

void
nvrm_sem_pool_destroy(nvrm_sem_pool *pool)
{
	nvrm_sem_pool **pp;

	if (pool == NULL)
		return;
	/* The pool leaves the client's list before it goes: the list is
	 * what the client close walks, and a pool that is still on it must
	 * not be freed twice. */
	for (pp = &pool->cl->pools; *pp != pool; pp = &(*pp)->next)
		;
	*pp = pool->next;
	pool_release(pool);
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
	nvrm_sem_slot *slot;
	unsigned i;

	*slotp = NULL;
	for (i = 0; i < pool->nslots; i++)
		if (pool->used[i] == 0)
			break;
	if (i == pool->nslots)
		return (nvrm_client_fail(pool->cl, NVRM_E_NOSLOT, "the "
		    "semaphore pool has no free slot"));
	slot = NVRM_CALLOC(1, sizeof(*slot));
	if (slot == NULL)
		return (nvrm_client_fail(pool->cl, NVRM_E_NOMEM, "out of "
		    "memory"));
	slot->pool = pool;
	slot->index = i;
	pool->used[i] = 1;
	*slotp = slot;
	return (NVRM_OK);
}

/* The slot must be one of this pool's. */
static int
slot_check(nvrm_sem_pool *pool, nvrm_sem_slot *slot)
{
	if (slot == NULL || slot->pool != pool)
		return (nvrm_client_fail(pool->cl, NVRM_E_INVAL, "the slot does "
		    "not belong to this semaphore pool"));
	return (NVRM_OK);
}

int
nvrm_sem_pool_free(nvrm_sem_pool *pool, nvrm_sem_slot *slot)
{
	int rc = slot_check(pool, slot);

	if (rc != NVRM_OK)
		return (rc);
	pool->used[slot->index] = 0;
	free(slot);
	return (NVRM_OK);
}

int
nvrm_sem_pool_slot_va(nvrm_sem_pool *pool, nvrm_sem_slot *slot, uint64_t *va)
{
	int rc = slot_check(pool, slot);

	if (rc != NVRM_OK)
		return (rc);
	if (pool->imported)
		return (nvrm_client_fail(pool->cl, NVRM_E_NOTSUP, "an "
		    "imported pool has no GPU mapping of its own"));
	*va = pool->va + (uint64_t)slot->index * NVRM_SEM_SLOT_BYTES;
	return (NVRM_OK);
}

int
nvrm_sem_pool_read(nvrm_sem_pool *pool, nvrm_sem_slot *slot, uint64_t *value)
{
	int rc = slot_check(pool, slot);

	if (rc != NVRM_OK)
		return (rc);
	*value = slot_read(pool, slot->index);
	return (NVRM_OK);
}

int
nvrm_sem_wait(nvrm_sem_pool *pool, nvrm_sem_slot *slot, uint64_t value,
    uint64_t timeout_ns)
{
	nvrm_sem_wait_req req;
	int rc = slot_check(pool, slot);

	if (rc != NVRM_OK)
		return (rc);
	req.slot = slot;
	req.value = value;
	return (sem_wait(pool, &req, 1, NULL, timeout_ns));
}

int
nvrm_sem_wait_any(nvrm_sem_pool *pool, const nvrm_sem_wait_req *reqs,
    unsigned n, unsigned *which, uint64_t timeout_ns)
{
	unsigned i;

	if (reqs == NULL || n == 0)
		return (nvrm_client_fail(pool->cl, NVRM_E_INVAL, "a wait needs "
		    "at least one slot"));
	for (i = 0; i < n; i++) {
		int rc = slot_check(pool, reqs[i].slot);

		if (rc != NVRM_OK)
			return (rc);
	}
	return (sem_wait(pool, reqs, n, which, timeout_ns));
}

int
nvrm_sem_signal(nvrm_sem_pool *pool, nvrm_sem_slot *slot, uint64_t value)
{
	int rc = slot_check(pool, slot);

	if (rc != NVRM_OK)
		return (rc);
	slot_write(pool, slot->index, value);
	if (pool->event == NULL)
		return (nvrm_client_fail(pool->cl, NVRM_E_NOTSUP, "the backend "
		    "has no OS event: the wake could not be raised"));
	return (nvrm_event_trigger(pool->event));
}

int
nvrm_sem_export(nvrm_sem_pool *pool, nvrm_sem_slot *slot, int *fd,
    nvrm_sem_ext *ext)
{
	int rc = slot_check(pool, slot);

	if (rc != NVRM_OK)
		return (rc);
	if (pool->imported)
		return (nvrm_client_fail(pool->cl, NVRM_E_NOTSUP, "an imported "
		    "pool cannot be exported again"));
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
	nvrm_sem_slot *slot;
	nvrm_mem *mem = NULL;
	unsigned slots;
	int rc;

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
	slots = (unsigned)(ext->pool_bytes / NVRM_SEM_SLOT_BYTES);
	if (ext->slot >= slots)
		return (nvrm_client_fail(cl, NVRM_E_INVAL, "the external "
		    "semaphore descriptor names a slot outside the pool"));
	rc = nvrm_mem_import_fd(cl, fd, &mem);
	if (rc != NVRM_OK)
		return (rc);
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
	pool->used = NVRM_CALLOC(slots, sizeof(*pool->used));
	if (pool->used == NULL) {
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
	slot = NVRM_CALLOC(1, sizeof(*slot));
	if (slot == NULL) {
		rc = nvrm_client_fail(cl, NVRM_E_NOMEM, "out of memory");
		goto bad;
	}
	slot->pool = pool;
	slot->index = ext->slot;
	pool->used[ext->slot] = 1;
	pool->next = cl->pools;
	cl->pools = pool;
	*poolp = pool;
	*slotp = slot;
	return (NVRM_OK);

bad:
	pool_release(pool);
	return (rc);
}

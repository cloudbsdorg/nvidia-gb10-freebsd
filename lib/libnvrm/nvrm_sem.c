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
#include <stddef.h>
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
	nvrm_live	live;		/* first: the set of live pools */
	nvrm_client	*cl;
	nvrm_mem	*mem;
	nvrm_event	*event;		/* NULL when the backend has none */
	uint64_t	va;		/* the GPU address of the pool */
	void		*cpu;		/* the CPU mapping */
	uint64_t	bytes;
	unsigned	nslots;
	nvrm_sem_slot	*tab;		/* the slots of the pool, by index */
	int		imported;	/* the memory came from a peer */
	struct nvrm_sem_pool *next;	/* the next pool of the client */
};

/* The pools that are alive: see nvrm_live in nvrm_internal.h.  A call that
 * names a pool that was destroyed (or whose client was closed) is refused
 * with NVRM_E_INVAL, and writes nothing, since no client is left to say so. */
static nvrm_live_set live_pools = NVRM_LIVE_SET_INIT;
_Static_assert(offsetof(nvrm_sem_pool, live) == 0,
    "the live link is the first member: the pointer of the pool is the link");

/*
 * A slot is a place in the table of its pool, never a separate allocation:
 * a slot that was given back is still memory of the pool, so a stale handle
 * is refused by comparing its address with the table, and nothing a stale
 * handle names is ever freed.  The handle is valid again when the same place
 * is handed out again.
 */
struct nvrm_sem_slot {
	unsigned	index;
	int		used;		/* handed out and not given back */
};

/* The value of a slot, read with the order the GPU's write needs.  The index
 * is below the slot count of the pool and the slot count is within the
 * memory of the pool: slot_check() and the import ensure both. */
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

/* Is one of the wanted values reached?  Then which one.  Every request was
 * through slot_check() before the wait (nvrm_sem_wait_any()), so each slot
 * is a place of the table and its index is below the slot count of the pool,
 * which is within the pool's memory; n is only the length of the caller's
 * array and bounds nothing else.  A later change that reads a request this
 * function was not given through slot_check() must check the index itself. */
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
	uint64_t ms = nvrm_chan_slice_ns / NVRM_NSEC_PER_MSEC;

	if (deadline != UINT64_MAX) {
		uint64_t left = deadline - nvrm_now_ns();
		uint64_t leftms = left / NVRM_NSEC_PER_MSEC;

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
	struct timespec ts = { .tv_sec = 0, .tv_nsec = (long)NVRM_NSEC_PER_MSEC };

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

/* The wait timed out: the message names the point (the slot and the value
 * wanted), the value the slot held at the deadline and the deadline. */
static int
wait_timeout(nvrm_sem_pool *pool, const nvrm_sem_wait_req *reqs, unsigned n,
    uint64_t timeout_ns)
{
	return (nvrm_client_fail(pool->cl, NVRM_E_TIMEOUT, "timed out after "
	    "%ju ns waiting for point %ju of slot %u (the first of %u): the "
	    "slot holds %ju", (uintmax_t)timeout_ns, (uintmax_t)reqs[0].value,
	    reqs[0].slot->index, n,
	    (uintmax_t)slot_read(pool, reqs[0].slot->index)));
}

/* A wait that went on with poll(2) says so: the client's message holds the
 * reason the event gave the kqueue up. */
static void
wait_note(nvrm_sem_pool *pool)
{
	const char *note = nvrm_event_note(pool->event);

	if (note[0] != '\0')
		(void)nvrm_client_fail(pool->cl, NVRM_OK, "the wait used "
		    "poll(2): %s", note);
}

/* The event could not be waited for.  A wait reaches poll(2) only after the
 * event gave the kqueue up, so the note always holds the kevent reason: the
 * message names it and the errno of the poll(2) that failed too. */
static int
wait_failed(nvrm_sem_pool *pool)
{
	return (nvrm_client_fail(pool->cl, NVRM_E_IO, "the event of the client "
	    "could not be waited for: %s, and then poll(2) failed too: %s",
	    nvrm_event_note(pool->event), strerror(errno)));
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

		if (wait_reached(pool, reqs, n, which)) {
			wait_note(pool);
			return (NVRM_OK);
		}
		if (client_lost(pool->cl))
			return (nvrm_client_fail(pool->cl, NVRM_E_LOST, "the "
			    "device is lost: a channel of the client is dead"));
		if (nvrm_deadline_reached(deadline))
			return (wait_timeout(pool, reqs, n, timeout_ns));
		nbytes = nvrm_event_drain(pool->event);
		if (nbytes < 0)
			return (nvrm_client_fail(pool->cl, NVRM_E_IO, "the "
			    "event of the client could not be drained"));
		if (wait_reached(pool, reqs, n, which)) {
			wait_note(pool);
			return (NVRM_OK);
		}
		rc = nvrm_event_poll(pool->event, poll_ms(deadline));
		if (rc < 0) {
			if (errno == EINTR)
				continue;
			return (wait_failed(pool));
		}
		if (rc > 0) {
			if (wait_reached(pool, reqs, n, which)) {
				wait_note(pool);
				return (NVRM_OK);
			}
			short_sleep();
		}
	}
}

/* The table of a pool: one place for every slot, each knowing its index. */
static nvrm_sem_slot *
nvrm_sem_table(unsigned slots)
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
static void
pool_link(nvrm_sem_pool *pool)
{
	nvrm_client *cl = pool->cl;

	(void)pthread_mutex_lock(&cl->errlock);
	pool->next = cl->pools;
	cl->pools = pool;
	(void)pthread_mutex_unlock(&cl->errlock);
	nvrm_live_add(&live_pools, &pool->live);
}

/* Release what the pool holds: the event, the mapping, the memory, the
 * address space and the table of the slots.
 * Time: O(1).  Space: O(1). */
static void
pool_release(nvrm_sem_pool *pool)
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

	if (!nvrm_client_is_live(cl))
		return (NVRM_E_INVAL);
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
	pool->tab = nvrm_sem_table(slots);
	if (pool->tab == NULL) {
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
	pool_link(pool);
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

	if (pool == NULL || !nvrm_live_has(&live_pools, pool))
		return;
	(void)nvrm_live_del(&live_pools, pool);
	/* The pool leaves the client's list before it goes: the list is
	 * what the client close walks, and a pool that is still on it must
	 * not be freed twice. */
	(void)pthread_mutex_lock(&pool->cl->errlock);
	for (pp = &pool->cl->pools; *pp != pool; pp = &(*pp)->next)
		;
	*pp = pool->next;
	(void)pthread_mutex_unlock(&pool->cl->errlock);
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
	unsigned i;

	if (!nvrm_live_has(&live_pools, pool))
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
static int
slot_check(nvrm_sem_pool *pool, nvrm_sem_slot *slot)
{
	if (!nvrm_live_has(&live_pools, pool))
		return (NVRM_E_INVAL);
	if (!slot_in_table(pool, slot))
		return (nvrm_client_fail(pool->cl, NVRM_E_INVAL, "the slot does "
		    "not belong to this semaphore pool"));
	if (!slot->used)
		return (nvrm_client_fail(pool->cl, NVRM_E_INVAL, "the slot is "
		    "not in use: it was given back"));
	return (NVRM_OK);
}

int
nvrm_sem_pool_free(nvrm_sem_pool *pool, nvrm_sem_slot *slot)
{
	int rc = slot_check(pool, slot);

	if (rc != NVRM_OK)
		return (rc);
	slot->used = 0;
	return (NVRM_OK);
}

int
nvrm_sem_pool_slot_va(nvrm_sem_pool *pool, nvrm_sem_slot *slot, uint64_t *va)
{
	int rc = slot_check(pool, slot);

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
	int rc = slot_check(pool, slot);

	if (rc != NVRM_OK)
		return (rc);
	if (value == NULL)
		return (nvrm_client_fail(pool->cl, NVRM_E_INVAL, "the value "
		    "needs somewhere to be returned"));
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

	if (!nvrm_live_has(&live_pools, pool))
		return (NVRM_E_INVAL);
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
	pool->tab = nvrm_sem_table(slots);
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
	pool_link(pool);
	*poolp = pool;
	*slotp = &pool->tab[ext->slot];
	return (NVRM_OK);

bad:
	pool_release(pool);
	return (rc);
}

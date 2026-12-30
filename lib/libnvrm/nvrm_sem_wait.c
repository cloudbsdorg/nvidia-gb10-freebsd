/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_sem_wait.c - the CPU wait on the slots of a pool: the spin, the rounds
 *   of the event and the deadline.
 */

#include <errno.h>
#include <stdint.h>
#include <string.h>

#include "nvrm_chan_priv.h"
#include "nvrm_sem_priv.h"

/* The bounded spin before a waiter sleeps: the number of times it reads
 * the values.  A test sets it to 0. */
uint64_t nvrm_sem_spin_iters = NVRM_SEM_SPIN_ITERS;

/* The value of a slot, read with the order the GPU's write needs.  The index
 * is below the slot count of the pool and the slot count is within the
 * memory of the pool: slot_check() and the import ensure both. */
uint64_t
nvrm_sem_slot_read(const nvrm_sem_pool *pool, unsigned index)
{
	const uint64_t *p = (const uint64_t *)((const char *)pool->cpu +
	    (uint64_t)index * NVRM_SEM_SLOT_BYTES);

	return (__atomic_load_n(p, __ATOMIC_ACQUIRE));
}

/* The value of a slot, written with the order a reader needs. */
void
nvrm_sem_slot_write(nvrm_sem_pool *pool, unsigned index, uint64_t value)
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
		if (slot_reached(nvrm_sem_slot_read(pool, reqs[i].slot->index),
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
	struct timespec ts = { .tv_sec = 0,
	    .tv_nsec = (long)NVRM_NSEC_PER_MSEC };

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
	nvrm_chan **v;
	unsigned n, i;
	int lost = 0;

	/* no memory to look: not lost for this poll; the wait polls again */
	if (nvrm_chan_pin_all(cl, &v, &n) != NVRM_OK)
		return (0);
	for (i = 0; i < n; i++) {
		nvrm_chan_status st = { .size = sizeof(st) };

		(void)nvrm_chan_status_get(v[i], &st);
		if (st.state != NVRM_CHAN_ALIVE) {
			lost = 1;
			break;
		}
	}
	nvrm_chan_unpin_all(v, n);
	return (lost);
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
	    (uintmax_t)nvrm_sem_slot_read(pool, reqs[0].slot->index)));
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

int
nvrm_sem_wait(nvrm_sem_pool *pool, nvrm_sem_slot *slot, uint64_t value,
    uint64_t timeout_ns)
{
	nvrm_sem_wait_req req;
	int rc = nvrm_sem_slot_check(pool, slot);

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

	if (!nvrm_live_has(&nvrm_sem_live_pools, pool))
		return (NVRM_E_INVAL);
	if (reqs == NULL || n == 0)
		return (nvrm_client_fail(pool->cl, NVRM_E_INVAL, "a wait needs "
		    "at least one slot"));
	for (i = 0; i < n; i++) {
		int rc = nvrm_sem_slot_check(pool, reqs[i].slot);

		if (rc != NVRM_OK)
			return (rc);
	}
	return (sem_wait(pool, reqs, n, which, timeout_ns));
}

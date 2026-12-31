/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_chan_submit.c - the ring, submit, kick and wait: what a caller does
 *   with a live channel.
 */

#include <stdint.h>

#include "nvrm_internal.h"
#include "nvrm_barrier.h"
#include "nvrm_methods.h"

#include "nvrm_chan_priv.h"

/*
 * The ring slots a batch may use from GP_PUT, and the point of the batch that
 * holds the first slot that is not free (0 when the whole ring is free).
 *
 * A ring slot is free again when the batch that wrote it has run: the GPU
 * fetches the entries of a batch in order and runs the release segment that
 * ends the batch, so a release that ran means every entry of that batch is
 * fetched and its pushbuffer executed.  The room is counted from the progress
 * semaphore alone and never from GP_GET: why is in nvrm_chan(3).
 *
 * One slot always stays empty: a put that catches up with the slot the GPU
 * fetches next reads as an empty ring, so a batch never takes the slot in
 * front of the oldest slot that is still held.
 */
static unsigned
ring_slots(nvrm_chan *ch, uint64_t *holder)
{
	unsigned run, slot;

	*holder = 0;
	for (run = 0; run < ch->entries - 1; run++) {
		slot = (ch->gp_put + run) & (ch->entries - 1);
		if (ch->slot_point[slot] > ch->completed) {
			*holder = ch->slot_point[slot];
			return (run - (run != 0));
		}
	}
	return (run);
}

/*
 * The caller entries a batch may place: a batch of n entries also writes its
 * release, so n entries need n + 1 free slots and the count is the free run
 * less one (0 when no slot is free).  The slots are at most entries - 1, so the
 * count is at most entries - 2, the most one batch can carry.
 */
static unsigned
space_locked(nvrm_chan *ch)
{
	uint64_t holder;
	unsigned run;

	run = ring_slots(ch, &holder);
	return (run - (run != 0));
}

static int
check_submit_opts(nvrm_chan *ch, const nvrm_submit_opts *o, uint32_t *flags,
    uint64_t *timeout)
{
	if (o == NULL) {
		*flags = 0;
		*timeout = UINT64_MAX;
		return (NVRM_OK);
	}
	if (!nvrm_chan_size_ok(o->size, sizeof(*o)))
		return (nvrm_client_fail(ch->cl, NVRM_E_INVAL,
		    "nvrm_submit_opts.size "
		    "must be 0 or sizeof(nvrm_submit_opts)"));
	if ((o->flags & ~NVRM_SUBMIT_NO_KICK) != 0)
		return (nvrm_client_fail(ch->cl, NVRM_E_INVAL,
	"unknown submit flags"));
	*flags = o->flags;
	*timeout = o->timeout_ns;
	return (NVRM_OK);
}

/* The length of the indivisible unit that starts at pos: an INCOMPLETE run
 * and its terminator. */
static unsigned
unit_len(const nvrm_gp_entry *e, unsigned n, unsigned pos)
{
	unsigned len = 1;

	while (pos + len < n &&
	    (e[pos + len - 1].flags & NVRM_GP_INCOMPLETE) != 0)
		len++;
	return (len);
}

static int
check_elements(nvrm_chan *ch, const nvrm_gp_entry *e, unsigned n)
{
	unsigned i, run;

	if (n == 0)
		return (nvrm_client_fail(ch->cl, NVRM_E_INVAL,
		    "a submit needs at least "
		    "one element"));
	for (i = 0; i < n; i++) {
		if (e[i].va == 0 || (e[i].va & 3) != 0 ||
		    e[i].va >= (1ULL << NVRM_GP_ENTRY_VA_BITS))
			return (nvrm_client_fail(ch->cl, NVRM_E_INVAL,
			    "element %u has "
			    "an invalid GPU address", i));
		if (e[i].dwords == 0 || e[i].dwords >= (1U << 21))
			return (nvrm_client_fail(ch->cl, NVRM_E_INVAL,
			    "element %u has "
			    "an invalid dword count", i));
		if ((e[i].flags & ~NVRM_GP_KNOWN) != 0)
			return (nvrm_client_fail(ch->cl, NVRM_E_INVAL,
			    "element %u has "
			    "unknown flags", i));
	}
	if ((e[n - 1].flags & NVRM_GP_INCOMPLETE) != 0)
		return (nvrm_client_fail(ch->cl, NVRM_E_INVAL,
		    "element %u is INCOMPLETE "
		    "without a terminator", n - 1));
	for (i = 0; i < n; i += run) {
		run = unit_len(e, n, i);
		if (run > ch->entries - 2)
			return (nvrm_client_fail(ch->cl, NVRM_E_INVAL,
			    "the INCOMPLETE "
			    "run starting at element %u needs %u slots; at "
			    "most %u fit in a batch", i, run, ch->entries - 2));
	}
	return (NVRM_OK);
}

static unsigned
batch_len(const nvrm_gp_entry *e, unsigned n, unsigned pos, unsigned limit)
{
	unsigned len = 0, unit;

	while (pos + len < n) {
		unit = unit_len(e, n, pos + len);
		if (len + unit > limit)
			break;
		len += unit;
	}
	return (len);
}

/* Publish one batch.  Its last ring entry runs the host release segment. */
static void
place_batch(nvrm_chan *ch, const nvrm_gp_entry *e, unsigned n,
    uint32_t flags, nvrm_submit_result *r)
{
	uint32_t *ring = (uint32_t *)((char *)ch->cpu +
	    NVRM_CHAN_RING_OFF(ch->entries));
	uint32_t idx, put;
	uint64_t point, seg_va;
	unsigned i, dwords;

	/* Every slot of the batch carries the point of the batch: the slot is
	 * free again when that point has been reached (the release at the end
	 * of the batch has run), and not before. */
	point = ++ch->submitted;
	for (i = 0; i < n; i++) {
		idx = (ch->gp_put + i) & (ch->entries - 1);
		ring[idx * 2] = nvrm_gp_entry0(e[i].va);
		ring[idx * 2 + 1] = nvrm_gp_entry1(e[i].va, e[i].dwords,
		    (e[i].flags & NVRM_GP_SYNC_WAIT) != 0);
		ch->slot_point[idx] = point;
	}
	idx = (ch->gp_put + n) & (ch->entries - 1);
	put = (idx + 1) & (ch->entries - 1);
	dwords = nvrm_release_segment((uint32_t *)((char *)ch->cpu +
	    NVRM_CHAN_SEG_OFF(ch->entries, idx)), ch->sem_va, point);
	seg_va = ch->ring_va + NVRM_CHAN_SEG_OFF(ch->entries, idx);
	ring[idx * 2] = nvrm_gp_entry0(seg_va);
	ring[idx * 2 + 1] = nvrm_gp_entry1(seg_va, dwords, 0);
	ch->slot_point[idx] = point;
	ch->gp_put = put;
	nvrm_barrier_normal();
	ch->cl->ops->chan->gp_put(ch->b, put);
	nvrm_barrier_device();
	if ((flags & NVRM_SUBMIT_NO_KICK) != 0)
		ch->kick_pending = 1;
	else {
		ch->cl->ops->chan->doorbell(ch->b);
		ch->kick_pending = 0;
	}
	r->accepted += n;
	r->point = point;
	nvrm_chan_refresh_all(ch);
}

/* Ring the doorbell for work published without one. */
static void
kick_locked(nvrm_chan *ch)
{
	nvrm_barrier_device();
	ch->cl->ops->chan->doorbell(ch->b);
	ch->kick_pending = 0;
}

/* The state of one submit call, under the channel lock. */
typedef struct submit_ctx {
	nvrm_chan_waiter w;
	const nvrm_gp_entry *e;
	nvrm_submit_result *r;
	uint64_t	deadline;
	uint64_t	gen;		/* hold_gen when the call began */
	unsigned	n, pos;
	uint32_t	flags;
} submit_ctx;

enum { STEP_DONE, STEP_AGAIN, STEP_SLEEP };

/* One pass of a submit: place what fits when this call heads the queue.
 * STEP_DONE ends the call with *rc; STEP_SLEEP waits for progress. */
static int
submit_step(nvrm_chan *ch, submit_ctx *sc, int *rc)
{
	unsigned count, space, limit, run, need;
	uint64_t holder;

	if (nvrm_chan_is_dead(ch)) {
		*rc = nvrm_chan_lost(ch);
		return (STEP_DONE);
	}
	/* a call that began before a drain took the channel is refused too,
	 * whenever it wakes: it may place its work after the memory is gone */
	if (sc->pos != sc->n && (ch->hold != 0 || ch->hold_gen != sc->gen)) {
		*rc = nvrm_client_fail(ch->cl, NVRM_E_BUSY,
		    "the channel is held while its work is drained before "
		    "memory is released: submit again when that call returns");
		return (STEP_DONE);
	}
	if (ch->q_head != &sc->w) {
		*rc = nvrm_chan_wait_turn(ch, sc->deadline);
		return (*rc == NVRM_OK ? STEP_AGAIN : STEP_DONE);
	}
	*rc = NVRM_OK;
	if (sc->pos == sc->n)
		return (STEP_DONE);
	space = space_locked(ch);
	limit = space < ch->entries - 2 ? space : ch->entries - 2;
	count = batch_len(sc->e, sc->n, sc->pos, limit);
	if (count != 0) {
		place_batch(ch, sc->e + sc->pos, count, sc->flags, sc->r);
		sc->pos += count;
		return (STEP_AGAIN);
	}
	if (ch->kick_pending) {
		/* Work published without a doorbell is what holds the ring:
		 * ring it before waiting, or nothing will ever drain it. */
		kick_locked(ch);
		return (STEP_AGAIN);
	}
	if (!nvrm_chan_deadline_reached(sc->deadline))
		return (STEP_SLEEP);
	run = ring_slots(ch, &holder);
	need = unit_len(sc->e, sc->n, sc->pos) + 1;
	*rc = nvrm_client_fail(ch->cl, NVRM_E_TIMEOUT,
	    "timed out waiting for GPFIFO "
	    "ring space: need %u slots, %u free; full until point %ju "
	    "(progress %ju): wait for it, or check the GPU runs", need, run,
	    (uintmax_t)holder, (uintmax_t)ch->completed);
	return (STEP_DONE);
}

int
nvrm_chan_submit(nvrm_chan *ch, const nvrm_gp_entry *e, unsigned n,
    const nvrm_submit_opts *o, nvrm_submit_result *r)
{
	submit_ctx sc = { .e = e, .n = n, .r = r };
	uint64_t timeout, gen;
	int rc, step;

	nvrm_client_clear_err(ch->cl);
	rc = nvrm_chan_owner_check(ch->cl);
	if (rc != NVRM_OK)
		return (rc);
	rc = check_submit_opts(ch, o, &sc.flags, &timeout);
	if (rc != NVRM_OK)
		return (rc);
	if (!nvrm_chan_size_ok(r->size, sizeof(*r)))
		return (nvrm_client_fail(ch->cl, NVRM_E_INVAL,
		    "nvrm_submit_result.size "
		    "must be 0 or sizeof(nvrm_submit_result)"));
	r->size = sizeof(*r);
	r->accepted = 0;
	r->point = 0;
	rc = check_elements(ch, e, n);
	if (rc != NVRM_OK)
		return (rc);
	sc.deadline = nvrm_chan_make_deadline(timeout);
	(void)pthread_mutex_lock(&ch->lock);
	sc.gen = ch->hold_gen;
	nvrm_chan_queue_join(ch, &sc.w);
	do {
		gen = ch->cl->ops->chan->progress_gen(ch->cl->bc);
		nvrm_chan_refresh_all(ch);
		step = submit_step(ch, &sc, &rc);
		if (step == STEP_SLEEP)
			nvrm_chan_sleep_for_progress(ch, gen, sc.deadline);
	} while (step != STEP_DONE);
	nvrm_chan_queue_leave(ch, &sc.w);
	(void)pthread_mutex_unlock(&ch->lock);
	return (rc);
}

int
nvrm_chan_kick(nvrm_chan *ch)
{
	int rc;

	nvrm_client_clear_err(ch->cl);
	rc = nvrm_chan_owner_check(ch->cl);
	if (rc != NVRM_OK)
		return (rc);
	(void)pthread_mutex_lock(&ch->lock);
	nvrm_chan_refresh_all(ch);
	if (nvrm_chan_is_dead(ch))
		rc = nvrm_chan_lost(ch);
	else {
		rc = NVRM_OK;
		if (ch->kick_pending) {
			kick_locked(ch);
			nvrm_chan_refresh_all(ch);
		}
	}
	(void)pthread_mutex_unlock(&ch->lock);
	return (rc);
}

int
nvrm_chan_gp_space(nvrm_chan *ch, unsigned *n)
{
	int rc = NVRM_OK;

	nvrm_client_clear_err(ch->cl);
	(void)pthread_mutex_lock(&ch->lock);
	nvrm_chan_refresh_all(ch);
	if (nvrm_chan_is_dead(ch))
		rc = nvrm_chan_lost(ch);
	else
		*n = space_locked(ch);
	(void)pthread_mutex_unlock(&ch->lock);
	return (rc);
}

/* The checks of a wait that is not already satisfied, in order: a fork child
 * may not wait, a dead channel is lost, a point never submitted is invalid. */
static int
wait_check(nvrm_chan *ch, uint64_t point)
{
	if (!nvrm_owner_is_me(&ch->cl->owner))
		return (nvrm_chan_owner_check(ch->cl));
	if (nvrm_chan_is_dead(ch))
		return (nvrm_chan_lost(ch));
	if (point > ch->submitted)
		return (nvrm_client_fail(ch->cl, NVRM_E_INVAL,
		    "point %ju exceeds "
		    "submitted point %ju", (uintmax_t)point, ch->submitted));
	return (NVRM_OK);
}

static int
wait_loop(nvrm_chan *ch, uint64_t point, uint64_t deadline)
{
	uint64_t gen;

	for (;;) {
		gen = ch->cl->ops->chan->progress_gen(ch->cl->bc);
		nvrm_chan_refresh_all(ch);
		if (point <= ch->completed)
			return (NVRM_OK);
		if (nvrm_chan_is_dead(ch))
			return (nvrm_chan_lost(ch));
		if (nvrm_chan_deadline_reached(deadline))
			return (nvrm_client_fail(ch->cl, NVRM_E_TIMEOUT,
			    "timed out "
			    "waiting for progress point %ju: the semaphore "
			    "0x%jx holds %ju, the put is %u and the get is %u",
			    (uintmax_t)point, (uintmax_t)ch->sem_va,
			    (uintmax_t)ch->completed, ch->gp_put,
			    __atomic_load_n(&ch->gp_get, __ATOMIC_ACQUIRE)));
		nvrm_chan_sleep_for_progress(ch, gen, deadline);
	}
}

int
nvrm_chan_wait(nvrm_chan *ch, uint64_t point, uint64_t timeout_ns)
{
	uint64_t deadline = nvrm_chan_make_deadline(nvrm_chan_wait_timeout(timeout_ns));
	int rc = NVRM_OK;

	nvrm_client_clear_err(ch->cl);
	(void)pthread_mutex_lock(&ch->lock);
	nvrm_chan_refresh_all(ch);
	if (point != 0 && point > ch->completed) {
		rc = wait_check(ch, point);
		if (rc == NVRM_OK)
			rc = wait_loop(ch, point, deadline);
	}
	(void)pthread_mutex_unlock(&ch->lock);
	return (rc);
}

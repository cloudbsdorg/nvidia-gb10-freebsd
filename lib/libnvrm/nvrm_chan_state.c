/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_chan_state.c - the channel's state: deadlines, the turn queue, the
 *   progress refresh and the dead state.
 */

#include <stdlib.h>
#include <stdint.h>
#include <stdio.h>

#include "nvrm_internal.h"
#include "nvrm_barrier.h"
#include "nvrm_methods.h"

#include "nvrm_chan_priv.h"

void (*nvrm_barrier_hook)(int);
void (*nvrm_chan_presleep_hook)(void);
uint64_t nvrm_chan_slice_ns = NVRM_CHAN_SLICE_DEFAULT_NS;
uint64_t nvrm_chan_wait_default_ns = NVRM_CHAN_WAIT_DEFAULT_NS;

/*
 * The client's message belongs to its most recent call.  Channel calls on
 * several threads may all clear and write it, so every clear and write goes
 * through the client's errlock (nvrm_client_fail() and
 * nvrm_client_clear_err(), in nvrm_internal.h).  The *_locked form is for
 * code that already holds it (create and destroy hold it for the whole
 * call, because the memory calls they make write the message).  Lock order:
 * a channel's lock, then the client's errlock, and never the reverse:
 * create, destroy and nvrm_client_close() hold the errlock and take no
 * channel's lock (see the lock order in nvrm_internal.h).  A walk of the
 * client's channel list that calls channel calls (the status of each) holds
 * no lock of the client meanwhile: it holds the channels with
 * nvrm_chan_pin_all().
 */
int
nvrm_chan_fail_locked(nvrm_client *cl, int rc, const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(cl->errmsg, sizeof(cl->errmsg), fmt, ap);
	va_end(ap);
	return (rc);
}

int
nvrm_chan_size_ok(uint32_t size, size_t want)
{
	return (nvrm_size_ok(size, want));
}

#define DENIED_FMT "this process did not open the client (it is a fork() " \
	"child): it may only release what it holds and close the client"

int
nvrm_chan_owner_check(nvrm_client *cl)
{
	if (nvrm_owner_is_me(&cl->owner))
		return (NVRM_OK);
	return (nvrm_client_fail(cl, NVRM_E_DENIED, DENIED_FMT));
}

int
nvrm_chan_owner_check_locked(nvrm_client *cl)
{
	if (nvrm_owner_is_me(&cl->owner))
		return (NVRM_OK);
	return (nvrm_chan_fail_locked(cl, NVRM_E_DENIED, DENIED_FMT));
}

static uint64_t
now_ns(void)
{
	return (nvrm_now_ns());
}

uint64_t
nvrm_chan_make_deadline(uint64_t timeout_ns)
{
	return (nvrm_make_deadline(timeout_ns));
}

int
nvrm_chan_deadline_reached(uint64_t deadline)
{
	return (nvrm_deadline_reached(deadline));
}

/*
 * The timeout a wait takes: the caller's, the library's default when the
 * caller names none, and no limit when the caller asks for one.  A wait
 * that names none still has a deadline: the default.
 */
uint64_t
nvrm_chan_wait_timeout(uint64_t timeout_ns)
{
	if (timeout_ns == 0)
		return (nvrm_chan_wait_default_ns);
	return (timeout_ns);
}

/* The turn condition runs on the monotonic clock, like every deadline here. */
void
nvrm_chan_init_turn(nvrm_chan *ch)
{
	pthread_condattr_t attr;

	(void)pthread_condattr_init(&attr);
	(void)pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
	(void)pthread_cond_init(&ch->turn, &attr);
	(void)pthread_condattr_destroy(&attr);
}

void
nvrm_chan_queue_join(nvrm_chan *ch, nvrm_chan_waiter *w)
{
	w->next = NULL;
	if (ch->q_tail == NULL)
		ch->q_head = w;
	else
		ch->q_tail->next = w;
	ch->q_tail = w;
}

/* Remove a record wherever it stands and wake every queued submitter. */
void
nvrm_chan_queue_leave(nvrm_chan *ch, nvrm_chan_waiter *w)
{
	nvrm_chan_waiter *prev = NULL, *it;

	for (it = ch->q_head; it != w; it = it->next)
		prev = it;
	if (prev == NULL)
		ch->q_head = w->next;
	else
		prev->next = w->next;
	if (ch->q_tail == w)
		ch->q_tail = prev;
	(void)pthread_cond_broadcast(&ch->turn);
}

/* The submit gate of a drain.  A submit that finds the channel held ends with
 * NVRM_E_BUSY and places nothing, so the point read here is the last one
 * until the hold is given back.  A dead channel runs nothing and is not held. */
int
nvrm_chan_hold(nvrm_chan *ch, uint64_t *point)
{
	int live;

	(void)pthread_mutex_lock(&ch->lock);
	nvrm_chan_refresh_all(ch);
	live = !nvrm_chan_is_dead(ch);
	if (live) {
		ch->hold++;
		ch->hold_gen++;
	}
	*point = live ? ch->submitted : 0;
	/* the submitters that wait for their turn learn of it */
	(void)pthread_cond_broadcast(&ch->turn);
	(void)pthread_mutex_unlock(&ch->lock);
	return (live);
}

void
nvrm_chan_unhold(nvrm_chan *ch, unsigned holds)
{
	(void)pthread_mutex_lock(&ch->lock);
	ch->hold -= holds;
	(void)pthread_cond_broadcast(&ch->turn);
	(void)pthread_mutex_unlock(&ch->lock);
}

/* A queued submitter waits on the turn condition up to its own deadline. */
int
nvrm_chan_wait_turn(nvrm_chan *ch, uint64_t deadline)
{
	struct timespec ts;

	if (nvrm_chan_deadline_reached(deadline))
		return (nvrm_client_fail(ch->cl, NVRM_E_TIMEOUT,
		    "timed out waiting for "
		    "earlier submits on the channel"));
	if (deadline == UINT64_MAX)
		(void)pthread_cond_wait(&ch->turn, &ch->lock);
	else {
		ts.tv_sec = (time_t)(deadline / NVRM_NSEC_PER_SEC);
		ts.tv_nsec = (long)(deadline % NVRM_NSEC_PER_SEC);
		(void)pthread_cond_timedwait(&ch->turn, &ch->lock, &ts);
	}
	return (NVRM_OK);
}

/* How long to sleep: a slice, but never past a finite deadline. */
static uint64_t
sleep_ns(uint64_t deadline)
{
	uint64_t now, left;

	if (deadline == UINT64_MAX)
		return (nvrm_chan_slice_ns);
	now = now_ns();
	/* zero when the deadline has passed since the caller looked */
	left = (deadline - now) & -(uint64_t)(now < deadline);
	return (left < nvrm_chan_slice_ns ? left : nvrm_chan_slice_ns);
}

/* Sleep until progress or the slice ends.  gen is the backend's progress
 * count as read before the caller's check: a change since then returns at
 * once, so a wakeup between the check and the sleep is not lost. */
void
nvrm_chan_sleep_for_progress(nvrm_chan *ch, uint64_t gen, uint64_t deadline)
{
	(void)pthread_mutex_unlock(&ch->lock);
	if (nvrm_chan_presleep_hook != NULL)
		nvrm_chan_presleep_hook();
	(void)ch->cl->ops->chan->wait(ch->cl->bc, sleep_ns(deadline), gen);
	(void)pthread_mutex_lock(&ch->lock);
}

static uint64_t
sem_read(const nvrm_chan *ch)
{
	const uint64_t *p = (const uint64_t *)((const char *)ch->cpu +
	    NVRM_CHAN_SEM_OFF(ch->entries));

	return (__atomic_load_n(p, __ATOMIC_ACQUIRE));
}

/* The first error wins; the state follows it. */
static void
mark_dead(nvrm_chan *ch, uint32_t error)
{
	uint32_t none = 0;

	if (__atomic_compare_exchange_n(&ch->error, &none, error, 0,
	    __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
		__atomic_store_n(&ch->state, NVRM_CHAN_DEAD, __ATOMIC_RELEASE);
}

/* Refresh a live channel.  Peer refreshes use atomics because each channel's
 * own calls are serialized by its own mutex, not by the caller's mutex. */
static void
refresh(nvrm_chan *ch)
{
	const nvrm_chan_ops *ops = ch->cl->ops->chan;
	uint32_t error;

	if (__atomic_load_n(&ch->state, __ATOMIC_ACQUIRE) != NVRM_CHAN_ALIVE)
		return;
	__atomic_store_n(&ch->gp_get, ops->gp_get(ch->b), __ATOMIC_RELEASE);
	error = ops->error(ch->b);
	if (error != 0)
		mark_dead(ch, error);
}

/* The progress semaphore is GPU-writable: a value above the submitted point
 * or below the completed one cannot be progress, and kills the channel. */
static void
sem_update(nvrm_chan *ch)
{
	uint64_t value = sem_read(ch);

	if (value == ch->completed)
		return;
	if (value > ch->submitted || value < ch->completed)
		mark_dead(ch, NVRM_CHAN_ERR_SEMAPHORE);
	else
		ch->completed = value;
}

/* A fork child keeps the state it has: it makes no backend call and reads no
 * mapping of the parent's. */
void
nvrm_chan_refresh_all(nvrm_chan *ch)
{
	nvrm_chan *it;

	if (!nvrm_owner_is_me(&ch->cl->owner))
		return;
	(void)pthread_rwlock_rdlock(&ch->cl->chanlist);
	for (it = ch->cl->channels; it != NULL; it = it->next)
		refresh(it);
	(void)pthread_rwlock_unlock(&ch->cl->chanlist);
	sem_update(ch);
}

/* The channels this thread holds (a thread that holds a channel and destroys
 * one would wait for itself: nvrm_chan_destroy refuses it). */
static __thread unsigned pins_here;

unsigned
nvrm_chan_pins_here(void)
{
	return (pins_here);
}

int
nvrm_chan_pin_all(nvrm_client *cl, nvrm_chan ***vp, unsigned *np)
{
	nvrm_chan **v;
	nvrm_chan *it;
	unsigned n = 0;

	*vp = NULL;
	*np = 0;
	(void)pthread_rwlock_rdlock(&cl->chanlist);
	for (it = cl->channels; it != NULL; it = it->next)
		n++;
	v = NVRM_CALLOC(n + 1, sizeof(*v));
	if (v != NULL)
		for (it = cl->channels; it != NULL; it = it->next) {
			__atomic_add_fetch(&it->pins, 1, __ATOMIC_ACQ_REL);
			v[(*np)++] = it;
		}
	(void)pthread_rwlock_unlock(&cl->chanlist);
	if (v == NULL)
		return (NVRM_E_NOMEM);
	pins_here += n;
	*vp = v;
	return (NVRM_OK);
}

void
nvrm_chan_unpin_all(nvrm_chan **v, unsigned n)
{
	unsigned i;

	for (i = 0; i < n; i++)
		__atomic_sub_fetch(&v[i]->pins, 1, __ATOMIC_ACQ_REL);
	pins_here -= n;
	free(v);
}

int
nvrm_chan_is_dead(nvrm_chan *ch)
{
	return (__atomic_load_n(&ch->state, __ATOMIC_ACQUIRE) ==
	    NVRM_CHAN_DEAD);
}

int
nvrm_chan_lost(nvrm_chan *ch)
{
	return (nvrm_client_fail(ch->cl, NVRM_E_LOST,
	    "the channel is dead (error "
	    "notifier %u): destroy it and create a new channel",
	    __atomic_load_n(&ch->error, __ATOMIC_ACQUIRE)));
}

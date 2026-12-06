/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_fake_chan.c - the fake channel engine: create, destroy, the doorbell,
 *   the test controls and the operations table.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nvrm_fake_chan_priv.h"

pthread_mutex_t nvrm_fake_chan_lock = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t nvrm_fake_chan_cond = PTHREAD_COND_INITIALIZER;
nvrm_bchan *nvrm_fake_chan_list;
unsigned nvrm_fake_chan_next_index;
int nvrm_fake_chan_is_manual, nvrm_fake_chan_is_lag;
uint32_t nvrm_fake_chan_compute_cls;	/* test seam: the compute class granted (0: the default) */
unsigned nvrm_fake_chan_read_fails;
int nvrm_fake_chan_quiesce_fails;
uint64_t nvrm_fake_chan_progress_count;
void (*nvrm_fake_chan_event_hook)(int);

/* Progress is announced with fake_lock held. */
void
nvrm_fake_chan_progress(void)
{
	nvrm_fake_chan_progress_count++;
	pthread_cond_broadcast(&nvrm_fake_chan_cond);
}

static void
trace(int event)
{
	if (nvrm_fake_chan_event_hook != NULL)
		nvrm_fake_chan_event_hook(event);
}

void
nvrm_fake_chan_raise_fault(nvrm_bchan *b, uint32_t code)
{
	if (b->error == 0) {
		b->error = code;
		nvrm_fake_chan_progress();
	}
}

int
nvrm_fake_chan_gpu_read(nvrm_bchan *b, uint64_t va, void *buf, size_t len)
{
	if (nvrm_fake_chan_read_fails != 0) {
		nvrm_fake_chan_read_fails--;
		return (-1);
	}
	if (nvrm_fake_gpu_access(b->core->cl, va, buf, len, 0) == 0)
		return (0);
	nvrm_fake_chan_raise_fault(b, NVRM_FAKE_CHAN_ERR_MMU);
	return (-1);
}

int
nvrm_fake_chan_gpu_write(nvrm_bchan *b, uint64_t va, const void *buf,
    size_t len)
{
	if (nvrm_fake_gpu_access(b->core->cl, va, (void *)buf, len, 1) == 0)
		return (0);
	nvrm_fake_chan_raise_fault(b, NVRM_FAKE_CHAN_ERR_MMU);
	return (-1);
}

static int
fake_create(nvrm_bclient *bc, const nvrm_bchan_cfg *cfg, nvrm_bchan **bp,
    nvrm_bchan_info *out, char *err, size_t errlen)
{
	nvrm_bchan *b;
	const char *fail;

	*bp = NULL;
	/* The injected failure: the create is refused with a message of its
	 * own, so a caller that reads the reason of the refusal sees it
	 * (and not the message of a later call). */
	fail = getenv("NVRM_FAKE_FAIL");
	if (fail != NULL && strcmp(fail, "chancreate") == 0) {
		snprintf(err, errlen, "fake backend: the channel create "
		    "failed (injected)");
		return (NVRM_E_RM);
	}
	/* The injected refusal of a copy object on a graphics channel: what
	 * the RM backend answers today (a channel of the graphics engines
	 * cannot bind the copy class), so a caller that has a fallback can
	 * be tested against it. */
	if (fail != NULL && strcmp(fail, "nocopygraphics") == 0 &&
	    (cfg->engines & NVRM_ENG_COPY) != 0 &&
	    (cfg->engines & ~NVRM_ENG_COPY) != 0) {
		snprintf(err, errlen, "fake backend: the copy class cannot be "
		    "bound on a graphics channel (injected)");
		return (NVRM_E_NOTSUP);
	}
	b = NVRM_CALLOC(1, sizeof(*b));
	if (b == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	/* The stall, per channel: the second doorbell of this channel does
	 * not start the engine, so the work published for it is not
	 * answered.  The next doorbell (of any channel) runs the engine as
	 * usual, and the engine picks the stalled work up with it. */
	b->stall = (fail != NULL && strcmp(fail, "stall") == 0);
	memset(out, 0, sizeof(*out));
	out->cls_gpfifo = NVRM_FAKE_CLASS_GPFIFO;
	if ((cfg->engines & NVRM_ENG_3D) != 0)
		out->subch_class[0] = NVRM_FAKE_CLASS_3D;
	if ((cfg->engines & NVRM_ENG_COMPUTE) != 0)
		out->subch_class[1] = nvrm_fake_chan_compute_cls != 0 ? nvrm_fake_chan_compute_cls :
		    NVRM_FAKE_CLASS_COMPUTE;
	if ((cfg->engines & NVRM_ENG_I2M) != 0)
		out->subch_class[NVRM_FAKE_SUBCH_I2M] = NVRM_FAKE_CLASS_I2M;
	if ((cfg->engines & NVRM_ENG_2D) != 0)
		out->subch_class[NVRM_FAKE_SUBCH_2D] = NVRM_FAKE_CLASS_2D;
	if ((cfg->engines & NVRM_ENG_COPY) != 0)
		out->subch_class[NVRM_FAKE_SUBCH_COPY] = NVRM_FAKE_CLASS_COPY;
	memcpy(b->granted, out->subch_class, sizeof(b->granted));
	b->core = cfg->core;
	b->ring_va = cfg->ring_va;
	b->entries = cfg->entries;
	pthread_mutex_lock(&nvrm_fake_chan_lock);
	b->index = nvrm_fake_chan_next_index++;
	b->next = nvrm_fake_chan_list;
	nvrm_fake_chan_list = b;
	pthread_mutex_unlock(&nvrm_fake_chan_lock);
	*bp = b;
	return (NVRM_OK);
}

static void
fake_forget(nvrm_bchan *b)
{
	nvrm_bchan **pp;

	pthread_mutex_lock(&nvrm_fake_chan_lock);
	for (pp = &nvrm_fake_chan_list; *pp != b; pp = &(*pp)->next)
		;
	*pp = b->next;
	free(b->pb);
	b->pb = NULL;
	nvrm_fake_chan_progress();
	pthread_mutex_unlock(&nvrm_fake_chan_lock);
	free(b);
}

static int
fake_destroy(nvrm_bchan *b, char *err, size_t errlen)
{
	fake_forget(b);
	return (NVRM_OK);
}

/*
 * The device side of a channel whose destroy was refused: the fake tries
 * again to stop the channel.  It succeeds unless the test seam says the
 * device refuses, which leaves the ring in use.
 */
static int
fake_quiesce(nvrm_bchan *b, char *err, size_t errlen)
{
	int refuse;

	pthread_mutex_lock(&nvrm_fake_chan_lock);
	refuse = nvrm_fake_chan_quiesce_fails;
	pthread_mutex_unlock(&nvrm_fake_chan_lock);
	if (refuse) {
		snprintf(err, errlen, "fake backend: the device refused to "
		    "stop the channel");
		return (NVRM_E_RM);
	}
	return (NVRM_OK);
}

static uint32_t
fake_gp_get(nvrm_bchan *b)
{
	uint32_t get;

	pthread_mutex_lock(&nvrm_fake_chan_lock);
	get = b->gp_get;
	pthread_mutex_unlock(&nvrm_fake_chan_lock);
	return (get);
}

static void
fake_gp_put(nvrm_bchan *b, uint32_t put)
{
	pthread_mutex_lock(&nvrm_fake_chan_lock);
	trace(NVRM_CHAN_EV_GP_PUT);
	b->gp_put = put;
	pthread_mutex_unlock(&nvrm_fake_chan_lock);
}

static uint32_t
fake_error(nvrm_bchan *b)
{
	uint32_t error;

	pthread_mutex_lock(&nvrm_fake_chan_lock);
	error = b->error;
	pthread_mutex_unlock(&nvrm_fake_chan_lock);
	return (error);
}

static uint64_t
fake_progress_gen(nvrm_bclient *bc)
{
	uint64_t gen;

	pthread_mutex_lock(&nvrm_fake_chan_lock);
	gen = nvrm_fake_chan_progress_count;
	pthread_mutex_unlock(&nvrm_fake_chan_lock);
	return (gen);
}

static int
fake_wait(nvrm_bclient *bc, uint64_t slice_ns, uint64_t gen)
{
	struct timespec ts;

	(void)clock_gettime(CLOCK_REALTIME, &ts);
	ts.tv_sec += (time_t)(slice_ns / NVRM_NSEC_PER_SEC);
	ts.tv_nsec += (long)(slice_ns % NVRM_NSEC_PER_SEC);
	if (ts.tv_nsec >= (long)NVRM_NSEC_PER_SEC) {
		ts.tv_sec++;
		ts.tv_nsec -= (long)NVRM_NSEC_PER_SEC;
	}
	pthread_mutex_lock(&nvrm_fake_chan_lock);
	if (nvrm_fake_chan_progress_count == gen)
		(void)pthread_cond_timedwait(&nvrm_fake_chan_cond,
		    &nvrm_fake_chan_lock, &ts);
	pthread_mutex_unlock(&nvrm_fake_chan_lock);
	return (0);
}

static void
fake_doorbell(nvrm_bchan *b)
{
	pthread_mutex_lock(&nvrm_fake_chan_lock);
	trace(NVRM_CHAN_EV_DOORBELL);
	b->counts.doorbells++;
	if (b->stall && b->counts.doorbells == NVRM_FAKE_STALL_DOORBELL) {
		/* The injected stall: the engine does not start for this
		 * doorbell, so the work published for it is not answered. */
	} else if (!nvrm_fake_chan_is_manual) {
		nvrm_fake_chan_run_auto();
	}
	pthread_mutex_unlock(&nvrm_fake_chan_lock);
}

void
nvrm_fake_chan_manual(int on)
{
	pthread_mutex_lock(&nvrm_fake_chan_lock);
	nvrm_fake_chan_is_manual = on;
	pthread_mutex_unlock(&nvrm_fake_chan_lock);
}

void
nvrm_fake_chan_lag(int on)
{
	pthread_mutex_lock(&nvrm_fake_chan_lock);
	nvrm_fake_chan_is_lag = on;
	pthread_mutex_unlock(&nvrm_fake_chan_lock);
}

int
nvrm_fake_chan_step(nvrm_chan *ch, unsigned max_entries)
{
	int rc;

	pthread_mutex_lock(&nvrm_fake_chan_lock);
	rc = nvrm_fake_chan_run_entries(ch->b, max_entries);
	pthread_mutex_unlock(&nvrm_fake_chan_lock);
	return (rc);
}

/* Make the next nth GPU reads fail (0 disarms it).  A read error is not a
 * fault: the channel stays alive and the work is read again. */
void
nvrm_fake_chan_read_fail(unsigned nth)
{
	pthread_mutex_lock(&nvrm_fake_chan_lock);
	nvrm_fake_chan_read_fails = nth;
	pthread_mutex_unlock(&nvrm_fake_chan_lock);
}

/* The fake device refuses to stop a channel whose destroy was refused
 * (0 disarms it): the ring stays in use until the client closes. */
void
nvrm_fake_chan_quiesce_fail(int on)
{
	pthread_mutex_lock(&nvrm_fake_chan_lock);
	nvrm_fake_chan_quiesce_fails = on;
	pthread_mutex_unlock(&nvrm_fake_chan_lock);
}

/* How many channels the fake backend holds (tests). */
unsigned
nvrm_fake_chan_count(void)
{
	nvrm_bchan *b;
	unsigned n;

	pthread_mutex_lock(&nvrm_fake_chan_lock);
	for (n = 0, b = nvrm_fake_chan_list; b != NULL; b = b->next)
		n++;
	pthread_mutex_unlock(&nvrm_fake_chan_lock);
	return (n);
}

void
nvrm_fake_chan_fault(nvrm_chan *ch, uint32_t code)
{
	pthread_mutex_lock(&nvrm_fake_chan_lock);
	nvrm_fake_chan_raise_fault(ch->b, code);
	pthread_mutex_unlock(&nvrm_fake_chan_lock);
}

void
nvrm_fake_chan_compute_class(uint32_t cls)
{
	nvrm_fake_chan_compute_cls = cls;
}

nvrm_fake_chan_counts_t
nvrm_fake_chan_counts(nvrm_chan *ch)
{
	nvrm_fake_chan_counts_t counts;

	pthread_mutex_lock(&nvrm_fake_chan_lock);
	counts = ch->b->counts;
	pthread_mutex_unlock(&nvrm_fake_chan_lock);
	return (counts);
}

/*
 * The fake backend talks to no RM: it has no parameters of a channel
 * allocation to report, and says so.  The caller's structure is left
 * alone: there is nothing to report.
 */
static int
fake_alloc_get(nvrm_bclient *bc, nvrm_chan_alloc *out)
{
	(void)bc;
	(void)out;
	return (NVRM_E_NOTSUP);
}

nvrm_chan_ops nvrm_fake_chan_ops = {
	.copy_on_graphics = 1,
	.create = fake_create,
	.destroy = fake_destroy,
	.quiesce = fake_quiesce,
	.forget = fake_forget,
	.gp_get = fake_gp_get,
	.gp_put = fake_gp_put,
	.doorbell = fake_doorbell,
	.error = fake_error,
	.progress_gen = fake_progress_gen,
	.wait = fake_wait,
	.alloc_get = fake_alloc_get,
};

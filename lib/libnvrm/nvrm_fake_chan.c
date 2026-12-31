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
#include <time.h>

#include "nvrm_fake_chan_priv.h"
#include "nvrm_fake_priv.h"
#include "nvrm_fake_mem_priv.h"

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


/* The family of an engine: the low byte of every class number of it (a
 * class of the same family has the same methods on the next generation). */
enum fake_family {
	FAKE_FAMILY_3D = 0x97, FAKE_FAMILY_COMPUTE = 0xc0,
	FAKE_FAMILY_I2M = 0x40, FAKE_FAMILY_2D = 0x2d,
	FAKE_FAMILY_COPY = 0xb5, FAKE_FAMILY_GPFIFO = 0x6f,
	FAKE_FAMILY_MASK = 0xff
};

/* The class a profile grants an engine of a family: the class of that family
 * in the class list of the profile, none when the list has none (the
 * engine is not there).  A profile that has no list (it answers the query
 * with a failure, or has no table) grants the generic class `fallback`. */
static uint32_t
fake_class_for(const fake_profile *p, enum fake_family family, uint32_t fallback)
{
	unsigned i;

	if (p->classes == NULL || p->nclasses == 0)
		return (fallback);
	for (i = 0; i < p->nclasses; i++)
		if ((p->classes[i] & FAKE_FAMILY_MASK) == (uint32_t)family &&
		    p->classes[i] > FAKE_FAMILY_MASK)
			return (p->classes[i]);
	return (0);
}

int
nvrm_fake_chan_lmem_size(nvrm_bchan *b, uint32_t per_thread, nvrm_lmem_size *sz)
{
	const fake_profile *p = &nvrm_fake_profiles[b->bc->dev->id &
	    FAKE_GPU_ID_PROFILE_MASK];
	uint32_t tpcs = 0;
	unsigned i;

	for (i = 0; i < NVRM_MAX_GPCS; i++)
		tpcs += (uint32_t)__builtin_popcountll(p->tpc_mask[i]);
	/* a number the profile does not give is 0 and gives no size */
	return (nvrm_lmem_size_for(per_thread, NVRM_LMEM_CRS_BYTES,
	    (uint32_t)p->val[NVRM_P_MAX_WARPS_PER_MP],
	    (uint32_t)p->val[NVRM_P_SM_PER_TPC], tpcs, sz));
}

static const fake_profile *
fake_profile_of(nvrm_bclient *bc)
{
	return (&nvrm_fake_profiles[bc->dev->id & FAKE_GPU_ID_PROFILE_MASK]);
}

/* As the RM backend: an engine the channel asks for whose class is not in the
 * class list of the device refuses the create. */
static unsigned max_channels_limit(void);

static unsigned
live_channels(void)
{
	const nvrm_bchan *b;
	unsigned n = 0;

	pthread_mutex_lock(&nvrm_fake_chan_lock);
	for (b = nvrm_fake_chan_list; b != NULL; b = b->next)
		n++;
	pthread_mutex_unlock(&nvrm_fake_chan_lock);
	return (n);
}

static int
missing_engine_class(const nvrm_bchan_cfg *cfg, const nvrm_bchan_info *out,
    char *err, size_t errlen)
{
	static const struct { uint32_t mask; unsigned slot; const char *name; } tab[] = {
		{ NVRM_ENG_3D, 0, "3d" },
		{ NVRM_ENG_COMPUTE, 1, "compute" },
		{ NVRM_ENG_I2M, NVRM_FAKE_SUBCH_I2M, "i2m" },
		{ NVRM_ENG_2D, NVRM_FAKE_SUBCH_2D, "2d" },
		{ NVRM_ENG_COPY, NVRM_FAKE_SUBCH_COPY, "copy" },
	};
	unsigned i;

	for (i = 0; i < sizeof(tab) / sizeof(tab[0]); i++)
		if ((cfg->engines & tab[i].mask) != 0 &&
		    out->subch_class[tab[i].slot] == 0) {
			snprintf(err, errlen, "class for %s not in the class "
			    "list", tab[i].name);
			return (-1);
		}
	return (0);
}

static int
fake_create(nvrm_bclient *bc, const nvrm_bchan_cfg *cfg, nvrm_bchan **bp,
    nvrm_bchan_info *out, char *err, size_t errlen)
{
	nvrm_bchan *b;
	const fake_profile *prof;

	*bp = NULL;
	/* The injected failure: the create is refused with a message of its
	 * own, so a caller that reads the reason of the refusal sees it
	 * (and not the message of a later call). */
	if (nvrm_fake_fail("chancreate")) {
		snprintf(err, errlen, "fake backend: the channel create "
		    "failed (injected)");
		return (NVRM_E_RM);
	}
	/* The injected refusal of a copy object on a graphics channel: what
	 * the RM backend answers today (a channel of the graphics engines
	 * cannot bind the copy class), so a caller that has a fallback can
	 * be tested against it. */
	if (nvrm_fake_fail_asked("nocopygraphics") &&
	    (cfg->engines & NVRM_ENG_COPY) != 0 &&
	    (cfg->engines & ~NVRM_ENG_COPY) != 0) {
		(void)nvrm_fake_fail("nocopygraphics");
		snprintf(err, errlen, "fake backend: the copy class cannot be "
		    "bound on a graphics channel (injected)");
		return (NVRM_E_NOTSUP);
	}
	if (max_channels_limit() != 0 && live_channels() >= max_channels_limit()) {
		snprintf(err, errlen, "fake backend: no channel left (NVRM_FAKE_MAX_CHANNELS=%u)",
		    max_channels_limit());
		return (NVRM_E_NOMEM);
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
	b->stall = nvrm_fake_fail_asked("stall");
	b->fail_submit = nvrm_fake_fail_asked("submit");
	memset(out, 0, sizeof(*out));
	prof = fake_profile_of(bc);
	out->cls_gpfifo = fake_class_for(prof, FAKE_FAMILY_GPFIFO,
	    NVRM_FAKE_CLASS_GPFIFO);
	if (out->cls_gpfifo == 0) {
		free(b);
		snprintf(err, errlen, "class for gpfifo not in the class list");
		return (NVRM_E_NOTSUP);
	}
	if ((cfg->engines & NVRM_ENG_3D) != 0)
		out->subch_class[0] = fake_class_for(prof, FAKE_FAMILY_3D,
		    NVRM_FAKE_CLASS_3D);
	if ((cfg->engines & NVRM_ENG_COMPUTE) != 0)
		out->subch_class[1] = nvrm_fake_chan_compute_cls != 0 ? nvrm_fake_chan_compute_cls :
		    fake_class_for(prof, FAKE_FAMILY_COMPUTE, NVRM_FAKE_CLASS_COMPUTE);
	if ((cfg->engines & NVRM_ENG_I2M) != 0)
		out->subch_class[NVRM_FAKE_SUBCH_I2M] = fake_class_for(prof,
		    FAKE_FAMILY_I2M, NVRM_FAKE_CLASS_I2M);
	if ((cfg->engines & NVRM_ENG_2D) != 0)
		out->subch_class[NVRM_FAKE_SUBCH_2D] = fake_class_for(prof,
		    FAKE_FAMILY_2D, NVRM_FAKE_CLASS_2D);
	if ((cfg->engines & NVRM_ENG_COPY) != 0)
		out->subch_class[NVRM_FAKE_SUBCH_COPY] = fake_class_for(prof,
		    FAKE_FAMILY_COPY, NVRM_FAKE_CLASS_COPY);
	if (missing_engine_class(cfg, out, err, errlen) != 0) {
		free(b);
		return (NVRM_E_NOTSUP);
	}
	memcpy(b->granted, out->subch_class, sizeof(b->granted));
	b->core = cfg->core;
	b->bc = bc;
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

/*
 * NVRM_FAKE_PROGRESS=thread[:MICROSECONDS] (default tick 200): the engine is
 * a thread of its own that runs one ring entry of each channel for every
 * tick, so work submitted completes while the program goes on (a copy that
 * finishes while the next kernel runs).  Without it the doorbell runs
 * everything at once.  Any other value refuses the open (nvrm_fake_progress_check).
 */
enum { PROGRESS_TICK_DEFAULT_US = 200, NS_PER_US = 1000 };
static int progress_thread_on;
static int progress_mode;		/* NVRM_FAKE_PROGRESS read once, at open */
static int progress_stop;		/* the thread leaves when it sees this */
static pthread_t progress_tid;

/* The engine thread reads the mode under the channel lock: it is written
 * under it too. */
static void
set_progress_mode(int on)
{
	pthread_mutex_lock(&nvrm_fake_chan_lock);
	progress_mode = on;
	pthread_mutex_unlock(&nvrm_fake_chan_lock);
}

static int
progress_wanted(void)
{
	return (progress_mode);
}
static unsigned progress_tick_us = PROGRESS_TICK_DEFAULT_US;

static int progress_check_value(char *err, size_t errlen);

static void *
progress_thread(void *arg)
{
	struct timespec ts;
	nvrm_bchan *b;

	(void)arg;
	for (;;) {
		pthread_mutex_lock(&nvrm_fake_chan_lock);
		if (progress_stop) {
			pthread_mutex_unlock(&nvrm_fake_chan_lock);
			return (NULL);
		}
		if (progress_wanted() && !nvrm_fake_chan_is_manual)
			for (b = nvrm_fake_chan_list; b != NULL; b = b->next)
				(void)nvrm_fake_chan_run_entries(b, 1);
		pthread_mutex_unlock(&nvrm_fake_chan_lock);
		ts.tv_sec = progress_tick_us / 1000000U;
		ts.tv_nsec = (long)(progress_tick_us % 1000000U) * NS_PER_US;
		nanosleep(&ts, NULL);
	}
}

/* NVRM_FAKE_MAX_CHANNELS=N: the most live channels the fake gives (default:
 * no limit; the RM's own limit is a property of the board that the tree does
 * not know, so a program can only be told what a limit would do). */
static unsigned max_channels_limit(void)
{
	const char *v = getenv("NVRM_FAKE_MAX_CHANNELS");

	return (v != NULL && *v != '\0' ? (unsigned)strtoul(v, NULL, 10) : 0);
}

static int
max_channels_check(char *err, size_t errlen)
{
	const char *v = getenv("NVRM_FAKE_MAX_CHANNELS");
	char *end;
	unsigned long n;

	if (v == NULL || *v == '\0')
		return (NVRM_OK);
	n = strtoul(v, &end, 10);
	if (end == v || *end != '\0' || n == 0 || n > 65536) {
		snprintf(err, errlen, "fake backend: NVRM_FAKE_MAX_CHANNELS is "
		    "\"%s\"; it takes a number from 1 to 65536", v);
		fprintf(stderr, "nvrm fake: %s\n", err);
		return (NVRM_E_INVAL);
	}
	return (NVRM_OK);
}

int
nvrm_fake_progress_check(char *err, size_t errlen)
{
	if (max_channels_check(err, errlen) != NVRM_OK)
		return (NVRM_E_INVAL);
	return (progress_check_value(err, errlen));
}

static int
progress_check_value(char *err, size_t errlen)
{
	const char *v = getenv("NVRM_FAKE_PROGRESS");
	char *end;
	unsigned long us;

	set_progress_mode(0);
	if (v == NULL || *v == '\0')
		return (NVRM_OK);
	if (strncmp(v, "thread", 6) != 0 || (v[6] != '\0' && v[6] != ':')) {
		snprintf(err, errlen, "fake backend: NVRM_FAKE_PROGRESS is "
		    "\"%s\"; it takes thread or thread:MICROSECONDS", v);
		fprintf(stderr, "nvrm fake: %s\n", err);
		return (NVRM_E_INVAL);
	}
	if (v[6] == ':') {
		us = strtoul(v + 7, &end, 10);
		if (end == v + 7 || *end != '\0' || us == 0 || us > 10000000UL) {
			snprintf(err, errlen, "fake backend: NVRM_FAKE_PROGRESS "
			    "tick \"%s\" is not 1..10000000 microseconds", v + 7);
			fprintf(stderr, "nvrm fake: %s\n", err);
			return (NVRM_E_INVAL);
		}
		progress_tick_us = (unsigned)us;
	}
	if (!progress_thread_on) {
		progress_stop = 0;
		if (pthread_create(&progress_tid, NULL, progress_thread, NULL) != 0) {
			snprintf(err, errlen, "fake backend: the engine thread "
			    "cannot start");
			return (NVRM_E_IO);
		}
		progress_thread_on = 1;
	}
	set_progress_mode(1);
	return (NVRM_OK);
}

static void
fake_doorbell(nvrm_bchan *b)
{
	pthread_mutex_lock(&nvrm_fake_chan_lock);
	trace(NVRM_CHAN_EV_DOORBELL);
	b->counts.doorbells++;
	if (b->fail_submit) {
		(void)nvrm_fake_fail("submit");
		/* The injected failure of a submit: the work is published and
		 * its point recorded, then the channel faults at the doorbell
		 * (as a real channel can), so the call reports the loss. */
		nvrm_fake_chan_raise_fault(b, NVRM_FAKE_CHAN_ERR_MMU);
	} else if (b->stall && b->counts.doorbells == NVRM_FAKE_STALL_DOORBELL) {
		/* The injected stall: the engine does not start for this
		 * doorbell, so the work published for it is not answered. */
		(void)nvrm_fake_fail("stall");
	} else if (!nvrm_fake_chan_is_manual && !progress_wanted()) {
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

void
nvrm_fake_chan_bind_copy(nvrm_chan *ch)
{
	pthread_mutex_lock(&nvrm_fake_chan_lock);
	ch->b->bound[NVRM_FAKE_SUBCH_COPY] = ch->b->granted[NVRM_FAKE_SUBCH_COPY];
	pthread_mutex_unlock(&nvrm_fake_chan_lock);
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
	/* as the RM backend: a graphics-runlist channel cannot bind the copy
	 * class; a test that wants the other asks for it */
	.copy_on_graphics = 0,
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

/*
 * A free, an unmap or a release of address space while a live channel of the
 * same client still has an unfinished point: libnvrm drains before it
 * releases, so the fake sees one only when something bypasses the drain.  It
 * is counted always (nvrm_fake_busy_releases), and refused with NVRM_E_BUSY
 * when NVRM_FAKE_FAIL=freebusy asks, so the caller's path runs.
 */
static uint64_t busy_releases;

uint64_t
nvrm_fake_busy_releases(void)
{
	return (busy_releases);
}

int
nvrm_fake_chan_busy_release(nvrm_bclient *bc, const char *what, char *err,
    size_t errlen)
{
	nvrm_bchan *b;
	int busy = 0;

	pthread_mutex_lock(&nvrm_fake_chan_lock);
	for (b = nvrm_fake_chan_list; b != NULL; b = b->next)
		if (b->bc == bc && (b->gp_get != b->gp_put || b->fetched != 0))
			busy = 1;
	pthread_mutex_unlock(&nvrm_fake_chan_lock);
	if (!busy)
		return (NVRM_OK);
	busy_releases++;
	if (nvrm_fake_fail("freebusy")) {
		snprintf(err, errlen, "fake backend: %s while a live channel "
		    "still has an unfinished point (injected)", what);
		return (NVRM_E_BUSY);
	}
	return (NVRM_OK);
}

/* The last backend closed: the engine thread is stopped and joined (it holds
 * no lock when it leaves), so no thread outlives the library state it reads. */
void
nvrm_fake_progress_stop(void)
{
	if (!progress_thread_on)
		return;
	pthread_mutex_lock(&nvrm_fake_chan_lock);
	progress_stop = 1;
	pthread_mutex_unlock(&nvrm_fake_chan_lock);
	pthread_join(progress_tid, NULL);
	progress_thread_on = 0;
	set_progress_mode(0);
}

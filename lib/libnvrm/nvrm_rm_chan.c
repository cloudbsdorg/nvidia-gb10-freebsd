/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_rm_chan.c - the RM backend's channel operations: create, destroy, the
 *   ring, the doorbell, errors.
 */

#include <alloc/alloc_channel.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nvrm_rm_priv.h"

#include "nvrm_rm_chan_priv.h"

/* ---- the operations ------------------------------------------------------ */

static int
rm_create(nvrm_bclient *bc, const nvrm_bchan_cfg *cfg, nvrm_bchan **bp,
    nvrm_bchan_info *out, char *err, size_t errlen)
{
	nvrm_bchan *b;
	char scratch[128];
	uint32_t engine;
	int made, rc;

	*bp = NULL;
	memset(out, 0, sizeof(*out));
	b = NVRM_CALLOC(1, sizeof(*b));
	if (b == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	b->c = bc;
	b->userd.fd = -1;
	b->notif.fd = -1;
	made = (bc->usermode == 0);
	engine = nvrm_rm_chan_engine_type(cfg->runlist);
	rc = nvrm_rm_chan_client_init(bc, err, errlen);
	if (rc == NVRM_OK)
		rc = nvrm_rm_chan_pick_class(b, cfg, out, err, errlen);
	if (rc == NVRM_OK)
		rc = nvrm_rm_chan_alloc_page(b, &b->userd,
		    NVRM_CPU_READ | NVRM_CPU_WRITE,
		    "USERD", err, errlen);
	if (rc == NVRM_OK)
		rc = nvrm_rm_chan_alloc_page(b, &b->notif, NVRM_CPU_READ,
		    "NOTIFIER", err,
		    errlen);
	if (rc == NVRM_OK)
		rc = nvrm_rm_chan_alloc_tsg(b, engine, err, errlen);
	if (rc == NVRM_OK)
		rc = nvrm_rm_chan_alloc_channel(b, cfg, engine, err, errlen);
	if (rc == NVRM_OK)
		rc = nvrm_rm_chan_alloc_engines(b, cfg, err, errlen);
	if (rc == NVRM_OK)
		rc = nvrm_rm_chan_get_token(b, err, errlen);
	if (rc == NVRM_OK)
		rc = nvrm_rm_chan_schedule(b, err, errlen);
	if (rc != NVRM_OK) {
		(void)nvrm_rm_chan_chan_unwind(b, scratch, sizeof(scratch));
		if (made)
			nvrm_rm_chan_client_release(bc);
		free(b);
		return (rc);
	}
	*bp = b;
	return (NVRM_OK);
}

static int
rm_destroy(nvrm_bchan *b, char *err, size_t errlen)
{
	int rc;

	rc = nvrm_rm_chan_chan_unwind(b, err, errlen);
	if (rc != NVRM_OK)
		return (rc);
	free(b);
	return (NVRM_OK);
}

/* The device side of a channel whose destroy was refused: the unwind is
 * made again, and every object it frees is forgotten, so a second try
 * starts where the first one stopped.  NVRM_OK means the RM holds nothing
 * of the channel; the backend record stays for rm_forget(). */
static int
rm_quiesce(nvrm_bchan *b, char *err, size_t errlen)
{
	return (nvrm_rm_chan_chan_unwind(b, err, errlen));
}

/* The channel is gone from the core's point of view: the record goes
 * too, and nothing is given back to the RM. */
static void
rm_forget(nvrm_bchan *b)
{
	free(b);
}

/*
 * The get offset of the channel: the RM's word in the userd page.  A change
 * is progress, and the client's progress count follows it.  The word is not
 * there on every class (see nvrm_chan(3)): where it is absent the value read
 * stays what the page holds.
 */
static uint32_t
rm_gp_get(nvrm_bchan *b)
{
	const volatile uint32_t *p;
	uint32_t get;

	p = (const volatile uint32_t *)((const char *)b->userd.cpu + GP_GET_OFF);
	get = *p;
	if (get != b->last_get) {
		b->last_get = get;
		b->c->progress++;
	}
	return (get);
}

/* The put offset of the channel: the CPU publishes the work it wrote. */
static void
rm_gp_put(nvrm_bchan *b, uint32_t put)
{
	volatile uint32_t *p;

	p = (volatile uint32_t *)((char *)b->userd.cpu + GP_PUT_OFF);
	*p = put;
}

/*
 * The work submit token the channel is waiting for: the value the doorbell
 * rings with.  The RM hands out one token per submission and the current
 * one is in the channel's error notifier, in the notification slot the RM
 * names NV_CHANNELGPFIFO_NOTIFICATION_TYPE_WORK_SUBMIT_TOKEN: the RM
 * writes the token it issues there, and NVIDIA's own clients read it back
 * from that slot before every kickoff (open-gpu-kernel-modules 580.178.04:
 * nv_gpu_ops.c, nvGpuOpsGetWorkSubmissionInfo, which points
 * channel->pWorkSubmissionToken at errorNotifier +
 * WORK_SUBMIT_TOKEN * sizeof(NvNotification) +
 * offsetof(NvNotification, info32); and the push library of the same tree,
 * nvidia-push.c, which writes pTokenNotifier->info32 to the doorbell).
 *
 * The token the RM returned when the channel was made is the first one
 * only: a doorbell rung with a token the RM has already spent does not
 * start new work, so the second submission of a channel would never be
 * picked up.  The notifier's slot is read instead, every time.
 */
static uint32_t
rm_token(nvrm_bchan *b)
{
	const volatile NvNotification *n;

	n = (const volatile NvNotification *)((char *)b->notif.cpu +
	    (size_t)NV_CHANNELGPFIFO_NOTIFICATION_TYPE_WORK_SUBMIT_TOKEN *
	    sizeof(NvNotification));
	return ((uint32_t)n->info32);
}

/* The doorbell: one aligned store of the token in the usermode page. */
static void
rm_doorbell(nvrm_bchan *b)
{
	volatile uint32_t *p;

	p = (volatile uint32_t *)((char *)b->c->usermode_cpu +
	    NVC361_NOTIFY_CHANNEL_PENDING);
	*p = rm_token(b);
}

/* The error of the channel: the first notification of the notifier page.  Zero status means alive.  The RM fills a notification in the
 * order time stamp, info32, info16, status (nvgputypes.h) and posts it with status IN_PROGRESS | VALUE 0xFFFF
 * (kernel_channel.c, kchannelNotifyWorkSubmitToken: the same word for every notification), so the status of an error is 0xFFFF
 * and the error itself is in info32 (the Xid 31 of a page fault).  A notifier that has a status and no info32 reports its status. */
static uint32_t
rm_error(nvrm_bchan *b)
{
	const volatile NvNotification *n;
	uint32_t status, info;

	n = (const volatile NvNotification *)b->notif.cpu;
	status = (uint32_t)n->status;
	if (status == 0)
		return (0);
	info = (uint32_t)n->info32;
	return (info != 0 ? info : status);
}

/* The progress count of the client: it changes when any of its channels
 * made progress. */
static uint64_t
rm_progress_gen(nvrm_bclient *bc)
{
	return (bc->progress);
}

/* The sleep of the polling wait: this backend polls (nothing wakes the sleeper: no RM event is registered for the channel), so a
 * sleep of the caller's whole slice would add up to a slice to every wait that did not find the work done at its first look (100 ms on
 * the GA106M on 2026-12-29).  0 is the spin.  The state is the client's, read and written with atomics: the channels of a client wait
 * from several threads, and a race only picks another step of the same schedule. */
uint64_t
nvrm_rm_poll_step(nvrm_bclient *bc, uint64_t gen)
{
	uint64_t next, cur, sum;

	if (__atomic_exchange_n(&bc->poll_gen, gen, __ATOMIC_RELAXED) != gen) {
		__atomic_store_n(&bc->poll_ns, NVRM_RM_POLL_FIRST_NS, __ATOMIC_RELAXED);
		__atomic_store_n(&bc->poll_sum, 0, __ATOMIC_RELAXED);
		return (0);
	}
	cur = __atomic_load_n(&bc->poll_ns, __ATOMIC_RELAXED);
	if (cur == 0)
		cur = NVRM_RM_POLL_FIRST_NS;
	sum = __atomic_load_n(&bc->poll_sum, __ATOMIC_RELAXED) + cur;
	__atomic_store_n(&bc->poll_sum, sum, __ATOMIC_RELAXED);
	/* the sleeps hold at the first length until the hold has been slept, then double up to the ceiling */
	next = sum < NVRM_RM_POLL_HOLD_NS ? cur :
	    (cur * 2 > NVRM_RM_POLL_CEILING_NS ? NVRM_RM_POLL_CEILING_NS : cur * 2);
	__atomic_store_n(&bc->poll_ns, next, __ATOMIC_RELAXED);
	return (cur);
}

/* Wait for progress of the client: the schedule above, never longer than the caller's slice.  An RM completion event can replace this
 * polling delay. */
static int
rm_wait(nvrm_bclient *bc, uint64_t slice_ns, uint64_t gen)
{
	struct timespec ts;
	uint64_t ns, start;

	ns = nvrm_rm_poll_step(bc, gen);
	if (ns == 0) {
		/* the spin: look again after NVRM_RM_SPIN_NS without a system call that sleeps */
		(void)clock_gettime(CLOCK_MONOTONIC, &ts);
		start = (uint64_t)ts.tv_sec * NVRM_NSEC_PER_SEC + (uint64_t)ts.tv_nsec;
		do {
			(void)clock_gettime(CLOCK_MONOTONIC, &ts);
		} while ((uint64_t)ts.tv_sec * NVRM_NSEC_PER_SEC + (uint64_t)ts.tv_nsec - start <
		    (NVRM_RM_SPIN_NS < slice_ns ? NVRM_RM_SPIN_NS : slice_ns));
		return (0);
	}
	if (ns > slice_ns)
		ns = slice_ns;
	ts.tv_sec = (time_t)(ns / NVRM_NSEC_PER_SEC);
	ts.tv_nsec = (long)(ns % NVRM_NSEC_PER_SEC);
	(void)clock_nanosleep(CLOCK_MONOTONIC, 0, &ts, NULL);
	return (0);
}

/* The client closes: its own objects go back to the RM.  A child of a
 * fork owns no RM object: it drops its records and the parent's session
 * stays as it is. */
void
nvrm_rm_chan_client_close(nvrm_bclient *c)
{
	if (!nvrm_rm_owner(c->s)) {
		c->usermode = 0;
		c->usermode_cpu = NULL;
		c->subdevice = 0;
		return;
	}
	nvrm_rm_chan_client_release(c);
}

/* The parameters of the last channel allocation this client submitted to
 * the RM, whether the RM took them or refused them.  A client that
 * submitted none has no parameters: the call is told so (NVRM_E_NOENT) and
 * the caller's structure is left alone. */
static int
rm_alloc_get(nvrm_bclient *bc, nvrm_chan_alloc *out)
{
	if (!bc->have_last_alloc)
		return (NVRM_E_NOENT);
	*out = bc->last_alloc;
	return (NVRM_OK);
}

const nvrm_chan_ops nvrm_rm_chan_ops = {
	.copy_on_graphics = 0,
	.create = rm_create,
	.destroy = rm_destroy,
	.quiesce = rm_quiesce,
	.forget = rm_forget,
	.gp_get = rm_gp_get,
	.gp_put = rm_gp_put,
	.doorbell = rm_doorbell,
	.error = rm_error,
	.progress_gen = rm_progress_gen,
	.wait = rm_wait,
	.alloc_get = rm_alloc_get,
};

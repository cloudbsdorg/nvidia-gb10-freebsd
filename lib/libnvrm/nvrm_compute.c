/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_compute.c - the compute queue: its message, open and close, its memory
 *   and channel.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nvrm_compute_priv.h"

/* ---- the queue ----------------------------------------------------------- */

/*
 * The queue's message: its own line, the most recent call's.  The queue's
 * calls may run on several threads at once (nvrm_compute(3)), so every clear
 * and every write of the line is made under the queue's lock.  The *_locked
 * form is for code that already holds the lock (launch_slot holds it for the
 * whole launch).  The lock is never held across a call that takes the
 * queue's lock again: it is not recursive.
 */
void
nvrm_compute_msg_clear(nvrm_compute *c)
{
	(void)pthread_mutex_lock(&c->lock);
	c->errmsg[0] = '\0';
	(void)pthread_mutex_unlock(&c->lock);
	nvrm_client_clear_err(c->cl);
}

/* Say why in the queue's line (and the client's) and return rc. */
int
nvrm_compute_cfail(nvrm_compute *c, int rc, const char *fmt, ...)
{
	char line[sizeof(c->errmsg)];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);
	(void)pthread_mutex_lock(&c->lock);
	memcpy(c->errmsg, line, sizeof(line));
	(void)pthread_mutex_unlock(&c->lock);
	return (nvrm_client_fail(c->cl, rc, "%s", line));
}

/* The call failed with rc: the queue's line is the client's message, which
 * the library below wrote.  The caller holds the queue's lock. */
int
nvrm_compute_cpass_locked(nvrm_compute *c, int rc)
{
	const char *m;

	if (rc == NVRM_OK)
		return (rc);
	m = nvrm_client_errmsg(c->cl);
	if (rc == NVRM_E_LOST)
		snprintf(c->errmsg, sizeof(c->errmsg), "the queue's channel is "
		    "dead: close the queue with nvrm_compute_close() and open "
		    "another (%s)", m);
	else
		snprintf(c->errmsg, sizeof(c->errmsg), "%s", m);
	return (rc);
}

int
nvrm_compute_cpass(nvrm_compute *c, int rc)
{
	if (rc == NVRM_OK)
		return (rc);
	(void)pthread_mutex_lock(&c->lock);
	(void)nvrm_compute_cpass_locked(c, rc);
	(void)pthread_mutex_unlock(&c->lock);
	return (rc);
}

/* The line is copied under the queue's lock into a buffer of the calling
 * thread (nvrm_client_errmsg() does the same for the client's line). */
const char *
nvrm_compute_errmsg(const nvrm_compute *c)
{
	nvrm_compute *q = (nvrm_compute *)(uintptr_t)c;

	if (c == NULL)
		return ("");
	_Static_assert(sizeof(c->errmsg) == NVRM_THREAD_MSG_BYTES,
	    "a message is as long as a thread's copy of it");
	return (nvrm_thread_msg(c, &q->lock, c->errmsg));
}

/* ---- the queue's memory and channel ---------------------------------------- */

void
nvrm_compute_kernel_release(nvrm_compute_kernel *k)
{
	if (k->mem != NULL) {
		nvrm_mem_free(k->mem);
		k->mem = NULL;
	}
	if (k->va != 0) {
		(void)nvrm_va_release(k->c->cl, k->va);
		k->va = 0;
	}
}

/* Give back the queue's channel and memory.  The channel goes first: it is
 * what stops the GPU reading the launch area, so nothing is freed under a
 * GPU that may still fetch from it. */
static void
release(nvrm_compute *c)
{
	if (c->ch != NULL) {
		nvrm_chan_destroy(c->ch);
		c->ch = NULL;
	}
	nvrm_compute_lmem_free(c);
	if (c->mem != NULL) {
		nvrm_mem_free(c->mem);
		c->mem = NULL;
	}
	if (c->va != 0) {
		(void)nvrm_va_release(c->cl, c->va);
		c->va = 0;
	}
}

int
nvrm_compute_open(nvrm_client *cl, const nvrm_device *dev, nvrm_compute **cp)
{
	nvrm_va_params vp = { .bytes = AREA_BYTES };
	nvrm_mem_params mp = { 0, NVRM_MEM_SYSMEM, 0, 0, AREA_BYTES, 0, 0, 0,
	    0 };
	nvrm_gpu_map_params gp = { 0 };
	nvrm_chan_params chp = { 0, NVRM_ENG_COMPUTE, 0, 0 };
	nvrm_chan_info info = { 0 };
	const nvrm_cs_class *row;
	nvrm_compute *c;
	char why[160];
	void *cpu;
	int rc;

	if (cl == NULL || cp == NULL)
		return (NVRM_E_INVAL);
	*cp = NULL;
	nvrm_client_clear_err(cl);
	c = NVRM_CALLOC(1, sizeof(*c));
	if (c == NULL)
		return (nvrm_client_fail(cl, NVRM_E_NOMEM,
		    "no memory for the compute "
		    "queue"));
	c->cl = cl;
	(void)pthread_mutex_init(&c->lock, NULL);
	/* the QMD address goes into a 40-bit field: ask for the area below it */
	_Static_assert(AREA_BYTES <= NVRM_VA_WINDOW_AREA_BYTES,
	    "the launch area must fit the share of the low window");
	rc = nvrm_va_reserve_below(cl, &vp, 1ULL << QMD_VA_BITS, &c->va);
	if (rc != NVRM_OK)
		goto bad;
	rc = nvrm_chan_create(cl, &chp, &c->ch);
	if (rc != NVRM_OK)
		goto bad;
	/* the info structure's size is 0: the call cannot refuse it */
	(void)nvrm_chan_info_get(c->ch, &info);
	c->cls = info.subch_class[NVRM_SUBCH_COMPUTE];
	row = nvrm_cs_class_find(c->cls);
	if (row == NULL) {
		char known[64];

		rc = NVRM_E_NOTSUP;
		nvrm_cs_class_list(known, sizeof(known));
		snprintf(why, sizeof(why), "the QMD layout of compute class "
		    "0x%04x is not implemented: the library knows the classes "
		    "%s", c->cls, known);
		goto bad_msg;
	}
	c->row = row;
	if (nvrm_compute_in_windows(row, c->va, AREA_BYTES)) {
		rc = NVRM_E_RANGE;
		snprintf(why, sizeof(why), "the launch area at 0x%jx is inside "
		    "the local and shared memory windows (0x%jx to 0x%jx): "
		    "open the queue again", (uintmax_t)c->va,
		    (uintmax_t)window_begin(row), (uintmax_t)window_end(row));
		goto bad_msg;
	}
	rc = nvrm_mem_alloc(cl, &mp, &c->mem);
	gp.va = c->va;
	if (rc == NVRM_OK)
		rc = nvrm_mem_map_gpu(c->mem, &gp);
	if (rc == NVRM_OK)
		rc = nvrm_mem_map_cpu(c->mem, NVRM_CPU_READ | NVRM_CPU_WRITE,
		    &cpu);
	if (rc != NVRM_OK)
		goto bad;
	*cp = c;
	return (NVRM_OK);
bad:
	/* the reason of the library below, kept across the cleanup (which
	 * clears it) */
	snprintf(why, sizeof(why), "%s", nvrm_client_errmsg(cl));
bad_msg:
	release(c);
	(void)pthread_mutex_destroy(&c->lock);
	free(c);
	return (nvrm_client_fail(cl, rc, "%s", why));
}

int
nvrm_compute_close(nvrm_compute *c)
{
	unsigned i;
	int rc, first = NVRM_OK;

	if (c == NULL)
		return (NVRM_OK);
	/* what is in flight must finish before its memory goes; a wait that
	 * does not finish is reported, and the queue is closed all the same:
	 * the channel is destroyed before its memory is freed */
	/* Time: O(slots).  Space: O(1). */
	for (i = 0; i < NVRM_COMPUTE_SLOTS; i++) {
		if (c->slot_point[i] == 0)
			continue;
		rc = nvrm_chan_wait(c->ch, c->slot_point[i],
		    NVRM_CHAN_WAIT_DEFAULT_NS);
		if (rc != NVRM_OK && first == NVRM_OK)
			first = rc;
	}
	release(c);
	/* the channel is gone: the code of the kernels that were kept can go */
	while (c->kept != NULL) {
		nvrm_compute_kernel *k = c->kept;

		c->kept = k->next;
		nvrm_compute_kernel_release(k);
		free(k);
	}
	(void)pthread_mutex_destroy(&c->lock);
	free(c);
	return (first);
}

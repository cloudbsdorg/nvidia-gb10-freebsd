/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_compute.c - compute launches on a GPFIFO channel (Track #2437).
 *
 * The code here is backend-neutral and names no chip: a launch is a
 * pushbuffer and a QMD in memory the GPU reads, submitted through
 * nvrm_chan_submit().  The compute engine object itself is the channel's
 * (nvrm_rm_chan.c allocates one of the class the device lists, under the
 * channel).  What this file does is validate the kernel and place a launch in
 * a slot of the launch area; the QMD of the kernel and the launch sequence
 * (the subchannel binding, the compute state the class needs, the launch
 * method) come from the row of the class in the chips' launch rows (nvrm_cs.c).
 *
 * The launch area is system memory the GPU reads: NVRM_COMPUTE_SLOTS slots, each
 * a QMD (384 bytes, at the slot's 256-byte aligned start), the 128 bytes of
 * its pushbuffer, and its constant buffer 0 (nvrm_compute_abi.h).  A slot is
 * reused only after the point of the launch that used it has been reached.
 */
#include <sys/param.h>

#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <nvrm/nvrm.h>
#include <nvrm/nvrm_chan.h>
#include <nvrm/nvrm_compute.h>
#include <nvrm/nvrm_compute_abi.h>

#include "nvrm_cs.h"
#include "nvrm_internal.h"

/* A slot: the QMD and the pushbuffer of a launch (512 bytes), then the
 * constant buffer 0 of the launch, which holds the kernel's parameters. */
#define SLOT_HEAD_BYTES	512U
#define SLOT_QMD_OFF	0U
#define SLOT_PB_OFF	384U
#define SLOT_CBUF_OFF	SLOT_HEAD_BYTES
/* constant buffer 0: the header of nvrm_compute_abi.h and the parameters,
 * rounded up so that the next slot's QMD stays 256-byte aligned */
#define CB0_MAX_BYTES	(NVRM_CB0_HEADER_BYTES + NVRM_COMPUTE_PARAM_MAX)
#define SLOT_CBUF_BYTES	((CB0_MAX_BYTES + 255U) & ~255U)
#define SLOT_BYTES	(SLOT_HEAD_BYTES + SLOT_CBUF_BYTES)
#define AREA_BYTES	((uint64_t)((NVRM_COMPUTE_SLOTS * SLOT_BYTES + 4095U) & \
			    ~4095U))
#define PB_MAX_DWORDS	((SLOT_HEAD_BYTES - SLOT_PB_OFF) / 4)
_Static_assert(NVRM_COMPUTE_SLOTS * SLOT_BYTES <= AREA_BYTES,
    "the slots must fit the launch area");
_Static_assert(SLOT_CBUF_OFF % NVRM_COMPUTE_CBUF_ALIGN == 0,
    "a slot's constant buffer must be 64-byte aligned");
_Static_assert(SLOT_QMD_OFF + NVRM_CS_QMD_MAX_BYTES <= SLOT_PB_OFF,
    "the QMD must end before its pushbuffer");
_Static_assert(NVRM_CS_MAX_WORDS <= PB_MAX_DWORDS,
    "a launch must fit its pushbuffer");
_Static_assert(SLOT_BYTES % NVRM_CS_QMD_ALIGN == 0,
    "every slot's QMD must be 256-byte aligned");

/* The addresses the QMD and the launch methods can name. */
#define VA_BITS		49

/* The most the hardware options allow (the numbers NAK's QMD code uses). */
#define MAX_GPRS	255
#define MAX_BARRIERS	16
#define MAX_WARPS_LIMIT	64
#define MAX_BLOCKS_LIMIT	32
#define MAX_BLOCK_XY	1024
#define MAX_BLOCK_Z	64
#define MAX_GRID_YZ	65535


/* ---- messages ------------------------------------------------------------ */

/* Say why in err (when there is one) and return rc. */
static int
refuse(char *err, size_t errlen, int rc, const char *fmt, ...)
{
	va_list ap;

	if (err != NULL && errlen != 0) {
		va_start(ap, fmt);
		vsnprintf(err, errlen, fmt, ap);
		va_end(ap);
	}
	return (rc);
}

/* ---- the kernel ---------------------------------------------------------- */

/* The window the launch refuses (nvrm_compute.h) is the window the launch sets
 * (nvrm_methods.h): the local window begins where the refused range begins and
 * the shared window, 4 GiB long, ends where it ends. */
_Static_assert(NVRM_WINDOW_BEGIN == NVRM_LOCAL_WINDOW_BASE,
    "the refused range must begin at the local memory window");
_Static_assert(NVRM_WINDOW_END == NVRM_SHARED_WINDOW_BASE + (1ULL << 32),
    "the refused range must end where the shared memory window ends");

/* Is any byte of [va, va + bytes) inside the compute windows? */
static int
in_windows(uint64_t va, uint64_t bytes)
{
	return (va < NVRM_WINDOW_END && va + bytes > NVRM_WINDOW_BEGIN);
}

/* The checks of the description, in pieces; each says which field and why.
 * A piece returns NVRM_OK or the code of its refusal. */

/* A size member: 0 or the structure's size. */
static int
size_ok(uint32_t size, size_t want)
{
	return (size == 0 || size == want);
}

static int
check_head(const nvrm_compute_desc *k, char *err, size_t errlen)
{
	if (k == NULL)
		return (refuse(err, errlen, NVRM_E_INVAL, "the launch "
		    "description is NULL"));
	if (!size_ok(k->size, sizeof(*k)))
		return (refuse(err, errlen, NVRM_E_INVAL,
		    "nvrm_compute_desc.size must be 0 or "
		    "sizeof(nvrm_compute_desc)"));
	if (k->flags != 0)
		return (refuse(err, errlen, NVRM_E_INVAL,
		    "nvrm_compute_desc.flags must be 0, it is 0x%x", k->flags));
	if (k->code_va == 0 || (k->code_va % NVRM_COMPUTE_CODE_ALIGN) != 0 ||
	    (k->code_va >> VA_BITS) != 0)
		return (refuse(err, errlen, NVRM_E_RANGE, "code_va 0x%jx is "
		    "not a nonzero multiple of %u below 2^%u",
		    (uintmax_t)k->code_va, NVRM_COMPUTE_CODE_ALIGN, VA_BITS));
	if (in_windows(k->code_va, NVRM_COMPUTE_CODE_ALIGN))
		return (refuse(err, errlen, NVRM_E_RANGE, "code_va 0x%jx is "
		    "inside the local and shared memory windows (0x%jx to "
		    "0x%jx): place the code elsewhere", (uintmax_t)k->code_va,
		    (uintmax_t)NVRM_WINDOW_BEGIN, (uintmax_t)NVRM_WINDOW_END));
	return (NVRM_OK);
}

static int
check_resources(const nvrm_compute_desc *k, char *err, size_t errlen)
{
	if (k->num_gprs < 1 || k->num_gprs > MAX_GPRS)
		return (refuse(err, errlen, NVRM_E_RANGE, "num_gprs %u is not "
		    "in 1..%u", k->num_gprs, MAX_GPRS));
	if (k->barriers > MAX_BARRIERS)
		return (refuse(err, errlen, NVRM_E_RANGE, "barriers %u is "
		    "above %u", k->barriers, MAX_BARRIERS));
	if (k->max_warps_per_mp > MAX_WARPS_LIMIT ||
	    k->max_blocks_per_mp > MAX_BLOCKS_LIMIT)
		return (refuse(err, errlen, NVRM_E_RANGE, "max_warps_per_mp %u "
		    "and max_blocks_per_mp %u are above %u and %u",
		    k->max_warps_per_mp, k->max_blocks_per_mp, MAX_WARPS_LIMIT,
		    MAX_BLOCKS_LIMIT));
	if (k->smem_bytes > NVRM_COMPUTE_MAX_SMEM)
		return (refuse(err, errlen, NVRM_E_RANGE, "smem_bytes %u is "
		    "above %u", k->smem_bytes, NVRM_COMPUTE_MAX_SMEM));
	if (k->lmem_bytes != 0)
		return (refuse(err, errlen, NVRM_E_NOTSUP, "lmem_bytes %u: the "
		    "library does not set up the local memory area yet",
		    k->lmem_bytes));
	return (NVRM_OK);
}

static int
check_block(const nvrm_compute_desc *k, char *err, size_t errlen)
{
	uint64_t threads;

	if (k->block[0] == 0 || k->block[1] == 0 || k->block[2] == 0)
		return (refuse(err, errlen, NVRM_E_RANGE, "block %ux%ux%u has "
		    "a zero dimension", k->block[0], k->block[1], k->block[2]));
	if (k->block[0] > MAX_BLOCK_XY || k->block[1] > MAX_BLOCK_XY ||
	    k->block[2] > MAX_BLOCK_Z)
		return (refuse(err, errlen, NVRM_E_RANGE, "block %ux%ux%u is "
		    "above %ux%ux%u", k->block[0], k->block[1], k->block[2],
		    MAX_BLOCK_XY, MAX_BLOCK_XY, MAX_BLOCK_Z));
	threads = (uint64_t)k->block[0] * k->block[1] * k->block[2];
	if (threads > NVRM_COMPUTE_MAX_THREADS)
		return (refuse(err, errlen, NVRM_E_RANGE, "block %ux%ux%u has "
		    "%ju threads, the most is %u", k->block[0], k->block[1],
		    k->block[2], (uintmax_t)threads, NVRM_COMPUTE_MAX_THREADS));
	return (NVRM_OK);
}

static int
check_grid(const nvrm_compute_desc *k, char *err, size_t errlen)
{
	if (k->grid[0] == 0 || k->grid[1] == 0 || k->grid[2] == 0)
		return (refuse(err, errlen, NVRM_E_RANGE, "grid %ux%ux%u has a "
		    "zero dimension", k->grid[0], k->grid[1], k->grid[2]));
	if (k->grid[1] > MAX_GRID_YZ || k->grid[2] > MAX_GRID_YZ)
		return (refuse(err, errlen, NVRM_E_RANGE, "grid %ux%ux%u: y and "
		    "z are at most %u", k->grid[0], k->grid[1], k->grid[2],
		    MAX_GRID_YZ));
	return (NVRM_OK);
}

/* One constant buffer: its index (not seen before), size and address. */
static int
check_cbuf(const nvrm_compute_cbuf *c, unsigned i, unsigned *seen, char *err,
    size_t errlen)
{
	if (c->index >= NVRM_COMPUTE_MAX_CBUFS)
		return (refuse(err, errlen, NVRM_E_RANGE, "cbufs[%u] index %u "
		    "is not below %u", i, c->index, NVRM_COMPUTE_MAX_CBUFS));
	if ((*seen & (1U << c->index)) != 0)
		return (refuse(err, errlen, NVRM_E_INVAL, "cbufs[%u] index %u "
		    "is named twice", i, c->index));
	*seen |= 1U << c->index;
	if (c->size < NVRM_COMPUTE_CBUF_UNIT ||
	    c->size > NVRM_COMPUTE_CBUF_MAX ||
	    (c->size % NVRM_COMPUTE_CBUF_UNIT) != 0)
		return (refuse(err, errlen, NVRM_E_RANGE, "cbufs[%u] size %u "
		    "is not a multiple of %u in %u..%u", i, c->size,
		    NVRM_COMPUTE_CBUF_UNIT, NVRM_COMPUTE_CBUF_UNIT,
		    NVRM_COMPUTE_CBUF_MAX));
	if (c->va == 0 || (c->va % NVRM_COMPUTE_CBUF_ALIGN) != 0 ||
	    (c->va >> VA_BITS) != 0)
		return (refuse(err, errlen, NVRM_E_RANGE, "cbufs[%u] va 0x%jx "
		    "is not a nonzero multiple of %u below 2^%u", i,
		    (uintmax_t)c->va, NVRM_COMPUTE_CBUF_ALIGN, VA_BITS));
	if (in_windows(c->va, c->size))
		return (refuse(err, errlen, NVRM_E_RANGE, "cbufs[%u] va 0x%jx "
		    "is inside the local and shared memory windows (0x%jx to "
		    "0x%jx): place the buffer elsewhere", i, (uintmax_t)c->va,
		    (uintmax_t)NVRM_WINDOW_BEGIN, (uintmax_t)NVRM_WINDOW_END));
	return (NVRM_OK);
}

/* Validate the description: every refusal names the field. */
static int
check_desc(const nvrm_compute_desc *k, char *err, size_t errlen)
{
	unsigned i, seen = 0;
	int rc;

	rc = check_head(k, err, errlen);
	if (rc == NVRM_OK)
		rc = check_resources(k, err, errlen);
	if (rc == NVRM_OK)
		rc = check_block(k, err, errlen);
	if (rc == NVRM_OK)
		rc = check_grid(k, err, errlen);
	if (rc == NVRM_OK && k->ncbufs > NVRM_COMPUTE_MAX_CBUFS)
		rc = refuse(err, errlen, NVRM_E_RANGE, "ncbufs %u is above %u",
		    k->ncbufs, NVRM_COMPUTE_MAX_CBUFS);
	/* Time: O(ncbufs).  Space: O(1). */
	for (i = 0; rc == NVRM_OK && i < k->ncbufs; i++)
		rc = check_cbuf(&k->cbufs[i], i, &seen, err, errlen);
	return (rc);
}

int
nvrm_compute_qmd_build(uint32_t cls_compute, const nvrm_compute_desc *k,
    void *qmd, size_t qmd_size, char *err, size_t errlen)
{
	uint32_t q[NVRM_CS_QMD_MAX_DWORDS];
	const nvrm_cs_class *row;
	int rc;

	if (err != NULL && errlen != 0)
		err[0] = '\0';
	if (qmd == NULL)
		return (refuse(err, errlen, NVRM_E_INVAL, "the QMD buffer is "
		    "NULL"));
	row = nvrm_cs_class_find(cls_compute);
	if (row == NULL) {
		char known[64];

		nvrm_cs_class_list(known, sizeof(known));
		return (refuse(err, errlen, NVRM_E_NOTSUP, "the QMD layout of "
		    "compute class 0x%04x is not implemented: the library "
		    "knows the classes %s", cls_compute, known));
	}
	if (qmd_size < row->qmd_bytes)
		return (refuse(err, errlen, NVRM_E_INVAL, "the QMD buffer "
		    "holds %zu bytes, the QMD needs %u", qmd_size,
		    row->qmd_bytes));
	rc = check_desc(k, err, errlen);
	if (rc != NVRM_OK)
		return (rc);
	memset(q, 0, sizeof(q));
	row->build_qmd(k, q);
	memcpy(qmd, q, row->qmd_bytes);
	return (NVRM_OK);
}

/* ---- the queue ----------------------------------------------------------- */

/*
 * The queue's message: its own line, the most recent call's.  The queue's
 * calls may run on several threads at once (nvrm_compute(3)), so every clear
 * and every write of the line is made under the queue's lock.  The *_locked
 * form is for code that already holds the lock (launch_slot holds it for the
 * whole launch).  The lock is never held across a call that takes the
 * queue's lock again: it is not recursive.
 */
static void
msg_clear(nvrm_compute *c)
{
	(void)pthread_mutex_lock(&c->lock);
	c->errmsg[0] = '\0';
	(void)pthread_mutex_unlock(&c->lock);
	nvrm_client_clear_err(c->cl);
}

/* Say why in the queue's line (and the client's) and return rc. */
static int
cfail(nvrm_compute *c, int rc, const char *fmt, ...)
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
static int
cpass_locked(nvrm_compute *c, int rc)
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

static int
cpass(nvrm_compute *c, int rc)
{
	if (rc == NVRM_OK)
		return (rc);
	(void)pthread_mutex_lock(&c->lock);
	(void)cpass_locked(c, rc);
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

/* ---- the launch ---------------------------------------------------------- */

/*
 * One launch under the queue's lock: choose the slot (waiting for its
 * previous launch), write the QMD, the parameters and the pushbuffer into
 * it, submit.  With cb0 the constant buffer 0 of the launch is the slot's
 * own and holds the grid, the block and the parameters (nvrm_compute_abi.h);
 * the description's cbufs[0] is replaced.  The flags are the launch sequence's
 * (NVRM_CS_LAUNCH_NEW_CODE).
 */
static int
launch_slot(nvrm_compute *c, const nvrm_compute_desc *d,
    const nvrm_submit_opts *o, int cb0, const void *params, size_t nparams,
    unsigned flags, nvrm_compute_launch_result *r)
{
	nvrm_compute_desc dd;
	uint8_t qmd[NVRM_CS_QMD_MAX_BYTES], pbuf[CB0_MAX_BYTES];
	uint32_t pb[PB_MAX_DWORDS];
	nvrm_gp_entry e;
	nvrm_submit_result sr = { 0 };
	char err[160];
	uint64_t base, wait_ns;
	unsigned slot, n;
	size_t csize;
	int rc;

	dd = *d;
	/* what the description leaves to the device is the device's */
	if (dd.max_warps_per_mp == 0)
		dd.max_warps_per_mp = c->cl->max_warps_per_mp;
	if (dd.max_blocks_per_mp == 0)
		dd.max_blocks_per_mp = c->cl->max_blocks_per_mp;
	/* a device that reports more than the hardware fields hold is held to
	 * what the description check allows */
	if (dd.max_warps_per_mp > MAX_WARPS_LIMIT)
		dd.max_warps_per_mp = MAX_WARPS_LIMIT;
	if (dd.max_blocks_per_mp > MAX_BLOCKS_LIMIT)
		dd.max_blocks_per_mp = MAX_BLOCKS_LIMIT;
	/* the buffer: the header, the parameters, up to the cbuf unit */
	csize = (NVRM_CB0_HEADER_BYTES + nparams + NVRM_COMPUTE_CBUF_UNIT - 1) &
	    ~(size_t)(NVRM_COMPUTE_CBUF_UNIT - 1);
	(void)pthread_mutex_lock(&c->lock);
	slot = c->next % NVRM_COMPUTE_SLOTS;
	/* A slot in use by a launch the GPU has not finished is not ours yet. */
	if (c->slot_point[slot] != 0) {
		wait_ns = o != NULL && o->timeout_ns != 0 ? o->timeout_ns :
		    NVRM_CHAN_WAIT_DEFAULT_NS;
		rc = nvrm_chan_wait(c->ch, c->slot_point[slot], wait_ns);
		if (rc != NVRM_OK) {
			(void)cpass_locked(c, rc);
			(void)pthread_mutex_unlock(&c->lock);
			return (rc);
		}
	}
	base = c->va + (uint64_t)slot * SLOT_BYTES;
	if (cb0) {
		dd.ncbufs = 1;
		dd.cbufs[0].index = 0;
		dd.cbufs[0].size = (uint32_t)csize;
		dd.cbufs[0].va = base + SLOT_CBUF_OFF;
		memset(pbuf, 0, csize);
		nvrm_cb0_fill(pbuf, dd.grid, dd.block, params, nparams);
	}
	/* the callers have checked the description: the build cannot refuse
	 * it (the class is the queue's own) */
	(void)nvrm_compute_qmd_build(c->cls, &dd, qmd, sizeof(qmd), err,
	    sizeof(err));
	memset(pb, 0, sizeof(pb));
	n = c->row->launch_words(c->cls, NVRM_SUBCH_COMPUTE,
	    base + SLOT_QMD_OFF, flags, pb);
	rc = NVRM_OK;
	if (cb0)
		rc = nvrm_mem_write(c->mem, (uint64_t)slot * SLOT_BYTES +
		    SLOT_CBUF_OFF, pbuf, csize);
	if (rc == NVRM_OK)
		rc = nvrm_mem_write(c->mem, (uint64_t)slot * SLOT_BYTES +
		    SLOT_QMD_OFF, qmd, c->row->qmd_bytes);
	if (rc == NVRM_OK)
		rc = nvrm_mem_write(c->mem, (uint64_t)slot * SLOT_BYTES +
		    SLOT_PB_OFF, pb, n * sizeof(pb[0]));
	if (rc != NVRM_OK) {
		(void)cpass_locked(c, rc);
		(void)pthread_mutex_unlock(&c->lock);
		return (rc);
	}
	memset(&e, 0, sizeof(e));
	e.va = base + SLOT_PB_OFF;
	e.dwords = n;
	rc = nvrm_chan_submit(c->ch, &e, 1, o, &sr);
	/* a submit that succeeds has taken the one entry and has a point */
	if (rc == NVRM_OK) {
		c->slot_point[slot] = sr.point;
		c->last_point = sr.point;
		c->next++;
		if (r != NULL) {
			r->size = sizeof(*r);
			r->slot = slot;
			r->point = sr.point;
			r->qmd_va = base + SLOT_QMD_OFF;
		}
	}
	(void)cpass_locked(c, rc);
	(void)pthread_mutex_unlock(&c->lock);
	return (rc);
}

int
nvrm_compute_launch_desc(nvrm_compute *c, const nvrm_compute_desc *d,
    const nvrm_submit_opts *o, nvrm_compute_launch_result *r)
{
	char err[160];
	int rc;

	if (c == NULL)
		return (NVRM_E_INVAL);
	msg_clear(c);
	if (r != NULL && !size_ok(r->size, sizeof(*r)))
		return (cfail(c, NVRM_E_INVAL, "nvrm_compute_launch_result."
		    "size must be 0 or sizeof(nvrm_compute_launch_result)"));
	if (o != NULL && (o->flags & NVRM_SUBMIT_NO_KICK) != 0)
		return (cfail(c, NVRM_E_INVAL, "a compute queue has no kick: "
		    "NVRM_SUBMIT_NO_KICK would leave the launch unrung"));
	/* the same refusals as the build makes, before the queue is touched */
	rc = check_desc(d, err, sizeof(err));
	if (rc != NVRM_OK)
		return (cfail(c, rc, "%s", err));
	/* the code is the caller's: it may be new at every launch */
	return (launch_slot(c, d, o, 0, NULL, 0, NVRM_CS_LAUNCH_NEW_CODE, r));
}

int
nvrm_compute_launch(nvrm_compute *c, nvrm_compute_kernel *k,
    const nvrm_compute_launch_params *p)
{
	nvrm_compute_desc d;
	char err[160];
	int rc;

	if (c == NULL)
		return (NVRM_E_INVAL);
	msg_clear(c);
	if (k == NULL || p == NULL)
		return (cfail(c, NVRM_E_INVAL, "nvrm_compute_launch() wants a "
		    "kernel and launch parameters"));
	if (k->c != c)
		return (cfail(c, NVRM_E_INVAL, "the kernel \"%s\" belongs to "
		    "another queue", k->name));
	if (!size_ok(p->size, sizeof(*p)))
		return (cfail(c, NVRM_E_INVAL, "nvrm_compute_launch_params."
		    "size must be 0 or sizeof(nvrm_compute_launch_params)"));
	if (p->param_bytes != k->param_bytes)
		return (cfail(c, NVRM_E_INVAL, "the launch has %zu bytes of "
		    "parameters, the kernel \"%s\" takes %u", p->param_bytes,
		    k->name, k->param_bytes));
	if (p->param_bytes != 0 && p->params == NULL)
		return (cfail(c, NVRM_E_INVAL, "the launch names %zu bytes of "
		    "parameters and no buffer", p->param_bytes));
	if ((uint64_t)k->shared_bytes + p->shared_bytes >
	    NVRM_COMPUTE_MAX_SMEM)
		return (cfail(c, NVRM_E_RANGE, "shared memory %u + %u bytes is "
		    "above %u", k->shared_bytes, p->shared_bytes,
		    NVRM_COMPUTE_MAX_SMEM));
	memset(&d, 0, sizeof(d));
	d.code_va = k->va;
	d.num_gprs = k->gprs;
	d.barriers = MAX_BARRIERS;	/* the compiler's count is not given */
	d.smem_bytes = k->shared_bytes + p->shared_bytes;
	memcpy(d.block, p->block, sizeof(d.block));
	memcpy(d.grid, p->grid, sizeof(d.grid));
	/* the checks of the description, with a constant buffer 0 in place
	 * (the queue's area and the kernel's code were kept out of the
	 * windows when they were made) */
	d.ncbufs = 1;
	d.cbufs[0].size = NVRM_CB0_HEADER_BYTES;
	d.cbufs[0].va = c->va + SLOT_CBUF_OFF;
	rc = check_desc(&d, err, sizeof(err));
	if (rc != NVRM_OK)
		return (cfail(c, rc, "%s", err));
	/* the instruction cache is dropped until a launch of this code has
	 * been submitted; a launch that failed leaves the flag alone */
	rc = launch_slot(c, &d, NULL, 1, p->params, p->param_bytes,
	    __atomic_load_n(&k->launched, __ATOMIC_ACQUIRE) ? 0 :
	    NVRM_CS_LAUNCH_NEW_CODE, NULL);
	if (rc == NVRM_OK)
		__atomic_store_n(&k->launched, 1, __ATOMIC_RELEASE);
	return (rc);
}

int
nvrm_compute_wait_point(nvrm_compute *c, uint64_t point, uint64_t timeout_ns)
{
	if (c == NULL)
		return (NVRM_E_INVAL);
	msg_clear(c);
	return (cpass(c, nvrm_chan_wait(c->ch, point, timeout_ns)));
}

int
nvrm_compute_wait(nvrm_compute *c, uint64_t timeout_ns)
{
	uint64_t point;

	if (c == NULL)
		return (NVRM_E_INVAL);
	msg_clear(c);
	(void)pthread_mutex_lock(&c->lock);
	point = c->last_point;
	(void)pthread_mutex_unlock(&c->lock);
	return (cpass(c, nvrm_chan_wait(c->ch, point, timeout_ns == 0 ?
	    NVRM_CHAN_WAIT_DEFAULT_NS : timeout_ns)));
}

int
nvrm_compute_info_get(const nvrm_compute *c, nvrm_compute_info *info)
{
	nvrm_chan_info ci = { 0 };

	if (c == NULL || info == NULL)
		return (NVRM_E_INVAL);
	nvrm_client_clear_err(c->cl);
	if (!size_ok(info->size, sizeof(*info)))
		return (nvrm_client_fail(c->cl, NVRM_E_INVAL, "nvrm_compute_info.size must "
		    "be 0 or sizeof(nvrm_compute_info)"));
	/* the info structure's size is 0: the call cannot refuse it */
	(void)nvrm_chan_info_get(c->ch, &ci);
	info->size = sizeof(*info);
	info->cls_compute = c->cls;
	info->subch = NVRM_SUBCH_COMPUTE;
	info->qmd_major = c->row->qmd_major;
	info->qmd_minor = c->row->qmd_minor;
	info->qmd_bytes = c->row->qmd_bytes;
	info->slots = NVRM_COMPUTE_SLOTS;
	info->cls_gpfifo = ci.cls_gpfifo;
	memcpy(info->subch_class, ci.subch_class, sizeof(info->subch_class));
	info->slot_bytes = SLOT_BYTES;
	info->cb0_offset = SLOT_CBUF_OFF;
	info->barriers = MAX_BARRIERS;
	info->reserved = 0;
	info->area_va = c->va;
	info->sem_va = ci.sem_va;
	return (NVRM_OK);
}

int
nvrm_compute_status_get(nvrm_compute *c, nvrm_chan_status *st)
{
	if (c == NULL)
		return (NVRM_E_INVAL);
	msg_clear(c);
	return (cpass(c, nvrm_chan_status_get(c->ch, st)));
}

/* ---- the queue's memory and channel ---------------------------------------- */

static void
kernel_release(nvrm_compute_kernel *k)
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
	nvrm_va_params vp = { 0, 0, AREA_BYTES, 0, 0 };
	nvrm_mem_params mp = { 0, NVRM_MEM_SYSMEM, 0, 0, AREA_BYTES, 0, 0, 0, 0 };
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
		return (nvrm_client_fail(cl, NVRM_E_NOMEM, "no memory for the compute "
		    "queue"));
	c->cl = cl;
	(void)pthread_mutex_init(&c->lock, NULL);
	rc = nvrm_va_reserve(cl, &vp, &c->va);
	if (rc != NVRM_OK)
		goto bad;
	if (in_windows(c->va, AREA_BYTES)) {
		rc = NVRM_E_RANGE;
		snprintf(why, sizeof(why), "the launch area at 0x%jx is inside "
		    "the local and shared memory windows (0x%jx to 0x%jx): "
		    "open the queue again", (uintmax_t)c->va,
		    (uintmax_t)NVRM_WINDOW_BEGIN, (uintmax_t)NVRM_WINDOW_END);
		goto bad_msg;
	}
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
		kernel_release(k);
		free(k);
	}
	(void)pthread_mutex_destroy(&c->lock);
	free(c);
	return (first);
}

/* ---- kernels --------------------------------------------------------------- */

#define VRAM_BYTES	(2ULL << 20)
#define CODE_PAD	4096U	/* zero bytes after the code: the fetch reads ahead */
static const uint8_t code_pad[CODE_PAD];

/* The checks of a kernel's parameters: each refusal says which field. */
static int
check_kernel_params(nvrm_compute *c, uint32_t kind,
    const nvrm_compute_kernel_params *p)
{
	if (p == NULL || p->code == NULL || p->code_bytes == 0)
		return (cfail(c, NVRM_E_INVAL, "a kernel needs its code and "
		    "the code's size"));
	if (!size_ok(p->size, sizeof(*p)))
		return (cfail(c, NVRM_E_INVAL, "nvrm_compute_kernel_params."
		    "size must be 0 or sizeof(nvrm_compute_kernel_params)"));
	if (p->reserved != 0)
		return (cfail(c, NVRM_E_INVAL, "nvrm_compute_kernel_params."
		    "reserved must be 0"));
	if (kind != NVRM_MEM_SYSMEM && kind != NVRM_MEM_VRAM)
		return (cfail(c, NVRM_E_INVAL, "the kernel's memory is "
		    "system or video memory, not kind %u", kind));
	if (p->gprs < 1 || p->gprs > MAX_GPRS)
		return (cfail(c, NVRM_E_RANGE, "gprs %u is not in 1..%u",
		    p->gprs, MAX_GPRS));
	if (p->shared_bytes > NVRM_COMPUTE_MAX_SMEM)
		return (cfail(c, NVRM_E_RANGE, "shared_bytes %u is above %u",
		    p->shared_bytes, NVRM_COMPUTE_MAX_SMEM));
	if (p->local_bytes != 0)
		return (cfail(c, NVRM_E_NOTSUP, "local_bytes %u: the library "
		    "does not set up the local memory area yet",
		    p->local_bytes));
	if (p->param_bytes > NVRM_COMPUTE_PARAM_MAX)
		return (cfail(c, NVRM_E_RANGE, "param_bytes %u is above %u",
		    p->param_bytes, NVRM_COMPUTE_PARAM_MAX));
	if (p->code_bytes > NVRM_COMPUTE_CODE_MAX)
		return (cfail(c, NVRM_E_RANGE, "the code is %zu bytes, the "
		    "most is %u", p->code_bytes, NVRM_COMPUTE_CODE_MAX));
	return (NVRM_OK);
}

int
nvrm_compute_kernel_create_in(nvrm_compute *c, uint32_t kind,
    const nvrm_compute_kernel_params *p, nvrm_compute_kernel **kp)
{
	nvrm_va_params vp = { 0, 0, 0, 0, 0 };
	nvrm_mem_params mp = { 0, kind, 0, 0, 0, 0, 0, 0, 0 };
	nvrm_gpu_map_params gp = { 0 };
	nvrm_compute_kernel *k;
	uint64_t bytes, align = 0;
	char why[160];
	void *cpu;
	int rc;

	if (c == NULL || kp == NULL)
		return (NVRM_E_INVAL);
	*kp = NULL;
	msg_clear(c);
	rc = check_kernel_params(c, kind, p);
	if (rc != NVRM_OK)
		return (rc);
	k = NVRM_CALLOC(1, sizeof(*k));
	if (k == NULL)
		return (cfail(c, NVRM_E_NOMEM, "no memory for the kernel"));
	k->c = c;
	snprintf(k->name, sizeof(k->name), "%s", p->name != NULL ? p->name :
	    "");
	k->gprs = p->gprs;
	k->shared_bytes = p->shared_bytes;
	k->param_bytes = p->param_bytes;
	bytes = ((uint64_t)p->code_bytes + CODE_PAD + 4095U) & ~4095ULL;
	/* video memory is placed as the memory probe proved it: 2 MiB, at a
	 * 2 MiB boundary (the code, at most 1 MiB and its padding, is smaller) */
	if (kind == NVRM_MEM_VRAM) {
		align = VRAM_BYTES;
		bytes = VRAM_BYTES;
	}
	vp.bytes = bytes;
	vp.alignment = align;
	mp.bytes = bytes;
	/* one chain: a step runs only when the ones before it succeeded */
	rc = nvrm_va_reserve(c->cl, &vp, &k->va);
	if (rc == NVRM_OK && in_windows(k->va, bytes)) {
		rc = NVRM_E_RANGE;
		snprintf(why, sizeof(why), "the code's address 0x%jx is inside "
		    "the local and shared memory windows (0x%jx to 0x%jx): "
		    "create the kernel again", (uintmax_t)k->va,
		    (uintmax_t)NVRM_WINDOW_BEGIN, (uintmax_t)NVRM_WINDOW_END);
		kernel_release(k);
		free(k);
		return (cfail(c, rc, "%s", why));
	}
	if (rc == NVRM_OK)
		rc = nvrm_mem_alloc(c->cl, &mp, &k->mem);
	gp.va = k->va;
	if (rc == NVRM_OK)
		rc = nvrm_mem_map_gpu(k->mem, &gp);
	if (rc == NVRM_OK)
		rc = nvrm_mem_map_cpu(k->mem, NVRM_CPU_READ | NVRM_CPU_WRITE,
		    &cpu);
	if (rc == NVRM_OK)
		rc = nvrm_mem_write(k->mem, 0, p->code, p->code_bytes);
	/* the fetch reads ahead of the last instruction: zeros, not what the
	 * memory held before */
	if (rc == NVRM_OK)
		rc = nvrm_mem_write(k->mem, p->code_bytes, code_pad,
		    sizeof(code_pad));
	if (rc != NVRM_OK)
		goto bad;
	*kp = k;
	return (NVRM_OK);
bad:
	snprintf(why, sizeof(why), "%s", nvrm_client_errmsg(c->cl));
	kernel_release(k);
	free(k);
	return (cfail(c, rc, "%s", why));
}

int
nvrm_compute_kernel_create(nvrm_compute *c, const nvrm_compute_kernel_params *p,
    nvrm_compute_kernel **kp)
{
	return (nvrm_compute_kernel_create_in(c, NVRM_MEM_SYSMEM, p, kp));
}

uint64_t
nvrm_compute_kernel_code_va(const nvrm_compute_kernel *k)
{
	return (k == NULL ? 0 : k->va);
}

int
nvrm_compute_kernel_destroy(nvrm_compute_kernel *k)
{
	nvrm_compute *c;
	uint64_t point;
	int rc;

	if (k == NULL)
		return (NVRM_OK);
	c = k->c;
	/* a launch in flight is reading the code */
	(void)pthread_mutex_lock(&c->lock);
	point = c->last_point;
	(void)pthread_mutex_unlock(&c->lock);
	rc = nvrm_chan_wait(c->ch, point, NVRM_CHAN_WAIT_DEFAULT_NS);
	/* A wait that did not finish leaves the GPU possibly still fetching:
	 * the kernel is kept, code mapped, on the queue's list, and given back
	 * when the queue is closed and its channel is gone. */
	if (rc == NVRM_OK) {
		kernel_release(k);
		free(k);
		return (NVRM_OK);
	}
	(void)pthread_mutex_lock(&c->lock);
	k->next = c->kept;
	c->kept = k;
	c->leaked++;
	(void)pthread_mutex_unlock(&c->lock);
	return (rc);
}
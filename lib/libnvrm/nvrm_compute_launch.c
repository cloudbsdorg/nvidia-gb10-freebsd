/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_compute_launch.c - a launch: a slot of the launch area, the QMD and
 *   pushbuffer placed in it, the wait.
 */

#include <stdint.h>
#include <string.h>

#include "nvrm_compute_priv.h"

/* ---- the launch ---------------------------------------------------------- */

/* What constant buffer 0 of a launch holds after the grid and the block. */
struct launch_cb0 {
	const void *params;
	size_t nparams;
	uint64_t moddata;	/* the address of the module data region, or 0 */
};

/* What the description leaves to the device is the device's, held to what
 * the description check allows. */
static void
desc_device_limits(const nvrm_compute *c, nvrm_compute_desc *dd)
{
	if (dd->max_warps_per_mp == 0)
		dd->max_warps_per_mp = c->cl->max_warps_per_mp;
	if (dd->max_blocks_per_mp == 0)
		dd->max_blocks_per_mp = c->cl->max_blocks_per_mp;
	if (dd->max_warps_per_mp > MAX_WARPS_LIMIT)
		dd->max_warps_per_mp = MAX_WARPS_LIMIT;
	if (dd->max_blocks_per_mp > MAX_BLOCKS_LIMIT)
		dd->max_blocks_per_mp = MAX_BLOCKS_LIMIT;
}

/* A slot in use by a launch the GPU has not finished is not ours yet (lock
 * held; the failure is the queue's message). */
static int
slot_wait(nvrm_compute *c, unsigned slot, uint64_t wait_ns)
{
	int rc;

	if (c->slot_point[slot] == 0)
		return (NVRM_OK);
	rc = nvrm_chan_wait(c->ch, c->slot_point[slot], wait_ns);
	if (rc != NVRM_OK)
		(void)nvrm_compute_cpass_locked(c, rc);
	return (rc);
}

/* The parameters of the launch are the kernel's: as many bytes as it takes,
 * and a buffer for them. */
static int
launch_params_ok(nvrm_compute *c, const nvrm_compute_kernel *k,
    const nvrm_compute_launch_params *p)
{
	if (p->param_bytes != k->param_bytes)
		return (nvrm_compute_cfail(c, NVRM_E_INVAL,
		    "the launch has %zu bytes of "
		    "parameters, the kernel \"%s\" takes %u", p->param_bytes,
		    k->name, k->param_bytes));
	if (p->param_bytes != 0 && p->params == NULL)
		return (nvrm_compute_cfail(c, NVRM_E_INVAL,
		    "the launch names %zu bytes of "
		    "parameters and no buffer", p->param_bytes));
	return (NVRM_OK);
}

/* The stack of a thread the launch asks for beyond the kernel's own local
 * memory (the structure of the older size has none), and the refusal of a sum
 * above what a thread may have. */
static int
launch_stack(nvrm_compute *c, const nvrm_compute_kernel *k,
    const nvrm_compute_launch_params *p, uint32_t *stack)
{
	/* only the structure of the size that has the member is read for it: a
	 * size of 0 and the older size mean the layout before it, and the
	 * bytes after that layout are not the caller's */
	*stack = p->size == sizeof(*p) ? p->stack_bytes : 0;
	if ((uint64_t)k->local_bytes + *stack > NVRM_COMPUTE_MAX_LMEM)
		return (nvrm_compute_cfail(c, NVRM_E_RANGE, "local memory "
		    "%u + stack %u bytes is above %u", k->local_bytes, *stack,
		    NVRM_COMPUTE_MAX_LMEM));
	return (NVRM_OK);
}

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
    const nvrm_submit_opts *o, const struct launch_cb0 *cb0, unsigned flags,
    nvrm_compute_launch_result *r)
{
	nvrm_compute_desc dd;
	uint8_t qmd[NVRM_CS_QMD_MAX_BYTES], pbuf[CB0_MAX_BYTES];
	uint32_t pb[PB_MAX_DWORDS];
	nvrm_gp_entry e;
	nvrm_submit_result sr = { 0 };
	char err[160];
	uint64_t base, wait_ns;
	unsigned slot, n;
	size_t csize, nparams;
	int rc;

	dd = *d;
	desc_device_limits(c, &dd);
	/* the buffer: the header, the parameters, up to the cbuf unit */
	nparams = cb0 != NULL ? cb0->nparams : 0;
	csize = (NVRM_CB0_HEADER_BYTES + nparams + NVRM_COMPUTE_CBUF_UNIT - 1) &
	    ~(size_t)(NVRM_COMPUTE_CBUF_UNIT - 1);
	(void)pthread_mutex_lock(&c->lock);
	slot = c->next % NVRM_COMPUTE_SLOTS;
	wait_ns = o != NULL && o->timeout_ns != 0 ? o->timeout_ns :
	    NVRM_CHAN_WAIT_DEFAULT_NS;
	rc = slot_wait(c, slot, wait_ns);
	if (rc != NVRM_OK) {
		(void)pthread_mutex_unlock(&c->lock);
		return (rc);
	}
	/* local memory: the area holds what this kernel asks, before the launch
	 * is built (the queue is idle when it grows) */
	rc = nvrm_compute_lmem_ensure(c, dd.lmem_bytes, wait_ns);
	if (rc != NVRM_OK) {
		(void)pthread_mutex_unlock(&c->lock);
		return (rc);
	}
	base = c->va + (uint64_t)slot * SLOT_BYTES;
	if (cb0 != NULL) {
		/* the buffers after the first are the description's own (the
		 * caller named buffer 0 among them) */
		dd.cbufs[0].index = 0;
		dd.cbufs[0].size = (uint32_t)csize;
		dd.cbufs[0].va = base + SLOT_CBUF_OFF;
		memset(pbuf, 0, csize);
		nvrm_cb0_fill(pbuf, dd.grid, dd.block, cb0->params, nparams);
		nvrm_cb0_set_moddata(pbuf, cb0->moddata);
	}
	/* the callers have checked the description: the build cannot refuse
	 * it (the class is the queue's own) */
	(void)nvrm_compute_qmd_build(c->cls, &dd, qmd, sizeof(qmd), err,
	    sizeof(err));
	memset(pb, 0, sizeof(pb));
	n = c->row->launch_words(c->cls, NVRM_SUBCH_COMPUTE,
	    base + SLOT_QMD_OFF, flags, dd.lmem_bytes != 0 ? &c->lmem : NULL, pb);
	rc = NVRM_OK;
	if (cb0 != NULL)
		rc = nvrm_mem_write(c->mem, (uint64_t)slot * SLOT_BYTES +
		    SLOT_CBUF_OFF, pbuf, csize);
	if (rc == NVRM_OK)
		rc = nvrm_mem_write(c->mem, (uint64_t)slot * SLOT_BYTES +
		    SLOT_QMD_OFF, qmd, c->row->qmd_bytes);
	if (rc == NVRM_OK)
		rc = nvrm_mem_write(c->mem, (uint64_t)slot * SLOT_BYTES +
		    SLOT_PB_OFF, pb, n * sizeof(pb[0]));
	if (rc != NVRM_OK) {
		(void)nvrm_compute_cpass_locked(c, rc);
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
	(void)nvrm_compute_cpass_locked(c, rc);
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
	nvrm_compute_msg_clear(c);
	if (r != NULL && !nvrm_compute_size_ok(r->size, sizeof(*r)))
		return (nvrm_compute_cfail(c, NVRM_E_INVAL,
		    "nvrm_compute_launch_result."
		    "size must be 0 or sizeof(nvrm_compute_launch_result)"));
	if (o != NULL && (o->flags & NVRM_SUBMIT_NO_KICK) != 0)
		return (nvrm_compute_cfail(c, NVRM_E_INVAL,
		    "a compute queue has no kick: "
		    "NVRM_SUBMIT_NO_KICK would leave the launch unrung"));
	/* the same refusals as the build makes, before the queue is touched */
	rc = nvrm_compute_check_desc(c->cls, d, err, sizeof(err));
	if (rc != NVRM_OK)
		return (nvrm_compute_cfail(c, rc, "%s", err));
	/* the code is the caller's: it may be new at every launch */
	return (launch_slot(c, d, o, NULL, NVRM_CS_LAUNCH_NEW_CODE, r));
}

int
nvrm_compute_launch(nvrm_compute *c, nvrm_compute_kernel *k,
    const nvrm_compute_launch_params *p)
{
	nvrm_compute_desc d;
	struct launch_cb0 cb0;
	char err[160];
	uint32_t stack;
	int rc;

	if (c == NULL)
		return (NVRM_E_INVAL);
	nvrm_compute_msg_clear(c);
	if (k == NULL || p == NULL)
		return (nvrm_compute_cfail(c, NVRM_E_INVAL,
		    "nvrm_compute_launch() wants a "
		    "kernel and launch parameters"));
	if (k->c != c)
		return (nvrm_compute_cfail(c, NVRM_E_INVAL,
		    "the kernel \"%s\" belongs to "
		    "another queue", k->name));
	if (!nvrm_compute_size_ok(p->size, sizeof(*p)) &&
	    p->size != NVRM_COMPUTE_LAUNCH_PARAMS_SIZE_BASE)
		return (nvrm_compute_cfail(c, NVRM_E_INVAL,
		    "nvrm_compute_launch_params."
		    "size must be 0, the size before stack_bytes or "
		    "sizeof(nvrm_compute_launch_params)"));
	rc = launch_stack(c, k, p, &stack);
	if (rc != NVRM_OK)
		return (rc);
	rc = launch_params_ok(c, k, p);
	if (rc != NVRM_OK)
		return (rc);
	if ((uint64_t)k->shared_bytes + p->shared_bytes >
	    NVRM_COMPUTE_MAX_SMEM)
		return (nvrm_compute_cfail(c, NVRM_E_RANGE,
		    "shared memory %u + %u bytes is "
		    "above %u", k->shared_bytes, p->shared_bytes,
		    NVRM_COMPUTE_MAX_SMEM));
	memset(&d, 0, sizeof(d));
	d.code_va = k->va;
	d.num_gprs = k->gprs;
	d.barriers = MAX_BARRIERS;	/* the compiler's count is not given */
	d.smem_bytes = k->shared_bytes + p->shared_bytes;
	d.lmem_bytes = k->local_bytes + stack;
	memcpy(d.block, p->block, sizeof(d.block));
	memcpy(d.grid, p->grid, sizeof(d.grid));
	/* the checks of the description, with a constant buffer 0 in place
	 * (the queue's area and the kernel's code were kept out of the
	 * windows when they were made) */
	d.ncbufs = 1;
	d.cbufs[0].size = NVRM_CB0_HEADER_BYTES;
	d.cbufs[0].va = c->va + SLOT_CBUF_OFF;
	/* the constant data of the module is constant buffer 1 */
	if (k->const_size != 0) {
		d.ncbufs = 2;
		d.cbufs[1].index = 1;
		d.cbufs[1].size = k->const_size;
		d.cbufs[1].va = k->const_va;
	}
	rc = nvrm_compute_check_desc(c->cls, &d, err, sizeof(err));
	if (rc != NVRM_OK)
		return (nvrm_compute_cfail(c, rc, "%s", err));
	/* the instruction cache is dropped until a launch of this code has
	 * been submitted; a launch that failed leaves the flag alone */
	cb0.params = p->params;
	cb0.nparams = p->param_bytes;
	cb0.moddata = p->module_data_va;
	rc = launch_slot(c, &d, NULL, &cb0,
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
	nvrm_compute_msg_clear(c);
	return (nvrm_compute_cpass(c, nvrm_chan_wait(c->ch, point,
	    timeout_ns)));
}

int
nvrm_compute_wait(nvrm_compute *c, uint64_t timeout_ns)
{
	uint64_t point;

	if (c == NULL)
		return (NVRM_E_INVAL);
	nvrm_compute_msg_clear(c);
	(void)pthread_mutex_lock(&c->lock);
	point = c->last_point;
	(void)pthread_mutex_unlock(&c->lock);
	return (nvrm_compute_cpass(c, nvrm_chan_wait(c->ch, point,
	    timeout_ns == 0 ?
	    NVRM_CHAN_WAIT_DEFAULT_NS : timeout_ns)));
}

int
nvrm_compute_info_get(const nvrm_compute *c, nvrm_compute_info *info)
{
	nvrm_chan_info ci = { 0 };

	if (c == NULL || info == NULL)
		return (NVRM_E_INVAL);
	nvrm_client_clear_err(c->cl);
	if (!nvrm_compute_size_ok(info->size, sizeof(*info)))
		return (nvrm_client_fail(c->cl, NVRM_E_INVAL,
		    "nvrm_compute_info.size must "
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
	nvrm_compute_msg_clear(c);
	return (nvrm_compute_cpass(c, nvrm_chan_status_get(c->ch, st)));
}

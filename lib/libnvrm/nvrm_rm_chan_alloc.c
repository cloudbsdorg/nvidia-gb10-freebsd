/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_rm_chan_alloc.c - the RM objects of one channel: the group, the pages,
 *   the channel, the engines, the token.
 */

#include <alloc/alloc_channel.h>

#include <nvstatus.h>
#include <nvtypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "nvrm_rm_priv.h"

#include "nvrm_rm_chan_priv.h"

/* ---- the channel --------------------------------------------------------- */

/* The engine the group is for: the runlist's own engine. */
uint32_t
nvrm_rm_chan_engine_type(uint32_t runlist)
{
	return (runlist == NVRM_RUNLIST_COPY ? NV2080_ENGINE_TYPE_COPY0 :
	    NV2080_ENGINE_TYPE_GRAPHICS);
}

/* The classes the mask asks for: the first candidate of each slot the
 * device lists.  An engine the device has no class for is refused. */
int
nvrm_rm_chan_pick_class(nvrm_bchan *b, const nvrm_bchan_cfg *cfg,
    nvrm_bchan_info *out,
    char *err, size_t errlen)
{
	unsigned i;
	uint32_t cls;

	cls = nvrm_rm_chan_class(b->c, NVRM_RM_CLS_GPFIFO);
	if (cls == 0) {
		snprintf(err, errlen, "class for gpfifo not in the class list");
		return (NVRM_E_NOTSUP);
	}
	out->cls_gpfifo = cls;
	/* Time: O(the engines the mask asks for).  Space: O(1). */
	for (i = 0; i < nitems(engine_tab); i++) {
		if ((cfg->engines & engine_tab[i].mask) == 0)
			continue;
		cls = nvrm_rm_chan_class(b->c, engine_tab[i].slot);
		if (cls == 0) {
			snprintf(err, errlen, "class for %s not in the class "
			    "list", engine_tab[i].name);
			return (NVRM_E_NOTSUP);
		}
		out->subch_class[engine_tab[i].slot] = cls;
	}
	return (NVRM_OK);
}

/* A page of system memory the GPU reads: the userd page of the channel or
 * the error notifier.  The page is mapped on a descriptor of its own, a
 * control-device one: the RM associates a system-memory mapping with the
 * control device.  The name of the page is in front of every failure of
 * the step, so the next boot says which page it was. */
int
nvrm_rm_chan_alloc_page(nvrm_bchan *b, struct bpage *pg, unsigned prot,
    const char *name,
    char *err, size_t errlen)
{
	nvrm_balloc a;
	nvrm_bmem_info bi;
	char what[32], detail[128];
	int fd, rc;

	memset(&a, 0, sizeof(a));
	a.kind = NVRM_MEM_SYSMEM;
	a.place = NVRM_PLACE_SYSMEM;
	a.bytes = PAGE_BYTES;
	a.page_size = PAGE_BYTES;
	/* no page kind and no compression of its own: set, not left to the
	 * zero fill, so that the request says what it asks for */
	a.pte_kind = NVRM_PTE_KIND_DEFAULT;
	a.compress = NVRM_COMPRESS_NONE;
	rc = nvrm_rm_mem_ops.mem_alloc(b->c, &a, &pg->m, &bi, detail,
	    sizeof(detail));
	if (rc != NVRM_OK) {
		snprintf(what, sizeof(what), "allocate %s", name);
		return (nvrm_rm_chan_named_fail(rc, err, errlen, what, detail));
	}
	snprintf(what, sizeof(what), "map %s", name);
	rc = nvrm_rm_mem_ops.desc_open(b->c, NVRM_DESC_MAP_CTL, &fd, detail,
	    sizeof(detail));
	if (rc != NVRM_OK)
		return (nvrm_rm_chan_named_fail(rc, err, errlen, what, detail));
	rc = nvrm_rm_mem_ops.map_cpu(pg->m, fd, prot, 0, &pg->cpu, &pg->cookie,
	    detail, sizeof(detail));
	if (rc != NVRM_OK) {
		close(fd);
		return (nvrm_rm_chan_named_fail(rc, err, errlen, what, detail));
	}
	pg->fd = fd;
	return (NVRM_OK);
}
/* The channel group: one per channel, the parent of the channel. */
int
nvrm_rm_chan_alloc_tsg(nvrm_bchan *b, uint32_t engine, char *err, size_t errlen)
{
	NV_CHANNEL_GROUP_ALLOCATION_PARAMETERS p;
	NvU32 st;

	memset(&p, 0, sizeof(p));
	p.hObjectError = nvrm_rmm_handle(b->notif.m);
	p.hObjectEccError = 0;
	p.hVASpace = b->c->vaspace;
	p.engineType = engine;
	b->tsg = nvrm_rm_new_handle(b->c->s);
	st = nvrm_rm_alloc(b->c->s, b->c->device, &b->tsg,
	    nvrm_rm_chan_group_class(), &p, sizeof(p));
	if (st != NV_OK) {
		b->tsg = 0;
		return (nvrm_rmm_status_fail(err, errlen,
		    "the channel group allocation", st));
	}
	return (NVRM_OK);
}

/*
 * The parameters the RM may still refuse, and where the RM says so.
 *
 * The MIT sources cannot decide the rows below for this board: they
 * depend on whether the RM that answers is the one on the GPU, and the
 * tree cannot say what this board's GPU answers (the tree's own
 * rmconfig.h has RMCFG_FEATURE_PLATFORM_GSP 0 and
 * RMCFG_FEATURE_GSP_CLIENT_RM 1, so the RM is told at run time, by
 * IS_GSP_CLIENT(pGpu)).  The channel create therefore tries none of
 * them: it makes one attempt with the parameters the sources support,
 * and the next boot says what the RM was given (the parameters do not
 * say which field the RM refused: only the status of the allocation
 * does, and the caller keeps it).
 *
 *   hObjectError        On a GSP platform the driver does not look the
 *                       client's notifier up (kernel_channel.c:529) and
 *                       refuses the channel when it cannot resolve the
 *                       notifier's descriptor (kernel_channel.c:583).
 *                       The notifier may also have to be in video memory
 *                       on such a platform (kernel_channel.c:1914).
 *   instanceMem,        A GSP client describes the instance memory, the
 *   ramfcMem,           method buffer and the userd itself
 *   mthdbufMem,         (kernel_channel.c:2417): these fields are zero
 *   userdMem            here.
 *   hUserdMemory[0]     The userd must be a memory object of the client
 *                       (kernel_channel_gv100.c:190), not protected
 *                       (kernel_channel_gv100.c:201), and its address
 *                       and its alignment must fit the hardware's userd
 *                       (kernel_channel_gv100.c:219, 257).
 *   engineType          The engine of a channel must be the engine of its
 *                       group (kernel_channel.c:761).
 *   gpFifoOffset        The receiving end (the channel HAL of this chip
 *                       and the RM on the GPU) is not in the MIT tree, so
 *                       what it wants of the GP FIFO's address (its
 *                       alignment, its size, the memory it is in) cannot
 *                       be read.  The value is the GPU address of the
 *                       ring, the same kind of value the RM's own kernel
 *                       client passes (nv_gpu_ops.c:5950).
 */

/* Keep the parameters the RM was given: when the RM refuses them, the
 * caller prints them, so the boot log says what the RM was given. */
static void
remember_alloc(nvrm_bclient *c, const NV_CHANNEL_ALLOC_PARAMS *p)
{
	nvrm_chan_alloc *a = &c->last_alloc;
	unsigned i;

	_Static_assert(NVRM_CHAN_ALLOC_USERDS == NV_MAX_SUBDEVICES,
	    "the public struct must hold every userd the RM's struct has");
	memset(a, 0, sizeof(*a));
	a->size = sizeof(*a);
	a->h_object_error = p->hObjectError;
	a->h_object_ecc_error = p->hObjectEccError;
	a->h_object_buffer = p->hObjectBuffer;
	a->gp_fifo_offset = p->gpFifoOffset;
	a->gp_fifo_entries = p->gpFifoEntries;
	a->flags = p->flags;
	a->h_context_share = p->hContextShare;
	a->h_vaspace = p->hVASpace;
	for (i = 0; i < NVRM_CHAN_ALLOC_USERDS; i++) {
		a->h_userd_memory[i] = p->hUserdMemory[i];
		a->userd_offset[i] = p->userdOffset[i];
	}
	a->engine_type = p->engineType;
	a->cid = p->cid;
	a->sub_device_id = p->subDeviceId;
	a->internal_flags = p->internalFlags;
	c->have_last_alloc = 1;
}

/* The channel itself: the GPFIFO object under the group, with the ring
 * the core mapped for the GPU and the userd page it reads.
 *
 * One field of the parameters is not what the name suggests:
 *
 *   hVASpace      The channel does not name a VA space: the group names
 *                 it (the RM reads the VA space of a channel from its
 *                 channel group), and a channel under a group that names
 *                 one is refused with NV_ERR_INVALID_ARGUMENT ("TSG
 *                 channels can't use an explicit vaspace",
 *                 kernel_channel.c:428).  The boot of 2026-11-26 was
 *                 refused with exactly that: that boot's own kernel log
 *                 says "NVRM: kchannelConstruct_IMPL: TSG channels can't
 *                 use an explicit vaspace" and "Assertion failed: status
 *                 == NV_OK @ kernel_channel.c:433".  The RM's own kernel
 *                 client names no VA space either (nv_gpu_ops.c:6021).
 */
int
nvrm_rm_chan_alloc_channel(nvrm_bchan *b, const nvrm_bchan_cfg *cfg,
    uint32_t engine,
    char *err, size_t errlen)
{
	NV_CHANNEL_ALLOC_PARAMS p;
	NvU32 st;

	memset(&p, 0, sizeof(p));
	p.hObjectError = nvrm_rmm_handle(b->notif.m);
	p.gpFifoOffset = cfg->ring_va;	/* the GPU address of the ring */
	p.gpFifoEntries = cfg->entries;
	p.hVASpace = 0;
	p.hUserdMemory[0] = nvrm_rmm_handle(b->userd.m);
	p.userdOffset[0] = 0;
	p.engineType = engine;
	b->chan = nvrm_rm_new_handle(b->c->s);
	/* The parameters are remembered only when the RM is given them: a
	 * request that never reached the RM is not the last one, and a
	 * request the RM refused is (the RM saw it). */
	remember_alloc(b->c, &p);
	st = nvrm_rm_alloc(b->c->s, b->tsg, &b->chan,
	    nvrm_rm_chan_class(b->c, NVRM_RM_CLS_GPFIFO), &p, sizeof(p));
	if (st != NV_OK) {
		b->chan = 0;
		return (nvrm_rmm_status_fail(err, errlen,
		    "the channel allocation", st));
	}
	return (NVRM_OK);
}

/* The engine objects: one per engine the mask asks for, under the
 * channel.  Their own parameters are not in the headers this library
 * uses, so they are allocated without any. */
int
nvrm_rm_chan_alloc_engines(nvrm_bchan *b, const nvrm_bchan_cfg *cfg, char *err,
    size_t errlen)
{
	unsigned i;
	NvU32 st;

	/* Time: O(the engines the mask asks for).  Space: O(1). */
	for (i = 0; i < nitems(engine_tab); i++) {
		if ((cfg->engines & engine_tab[i].mask) == 0)
			continue;
		b->eng[engine_tab[i].slot] = nvrm_rm_new_handle(b->c->s);
		st = nvrm_rm_alloc(b->c->s, b->chan,
		    &b->eng[engine_tab[i].slot],
		    nvrm_rm_chan_class(b->c, engine_tab[i].slot), NULL, 0);
		if (st != NV_OK) {
			b->eng[engine_tab[i].slot] = 0;
			return (nvrm_rmm_status_fail(err, errlen,
			    "the engine object allocation", st));
		}
	}
	return (NVRM_OK);
}

/* The work submit token of the channel: the value the doorbell rings
 * with.  The RM must be asked for it after the channel is allocated (the
 * push library of open-gpu-kernel-modules says so: "This isn't actually
 * used for anything but RM needs it to be called after the channel has
 * been allocated, for reasons").  It is the first token only: the current
 * one is in the notifier, and rm_token() reads it there. */
int
nvrm_rm_chan_get_token(nvrm_bchan *b, char *err, size_t errlen)
{
	NVC36F_CTRL_CMD_GPFIFO_GET_WORK_SUBMIT_TOKEN_PARAMS p;
	NvU32 st;

	memset(&p, 0, sizeof(p));
	st = nvrm_rm_control(b->c->s, b->chan,
	    NVC36F_CTRL_CMD_GPFIFO_GET_WORK_SUBMIT_TOKEN, &p, sizeof(p));
	if (st != NV_OK)
		return (nvrm_rmm_status_fail(err, errlen,
		    "NVC36F_CTRL_CMD_GPFIFO_GET_WORK_SUBMIT_TOKEN", st));
	b->token = p.workSubmitToken;
	return (NVRM_OK);
}

/* Enable the group: the RM starts the channel's engines on it. */
int
nvrm_rm_chan_schedule(nvrm_bchan *b, char *err, size_t errlen)
{
	NVA06C_CTRL_GPFIFO_SCHEDULE_PARAMS p;
	NvU32 st;

	memset(&p, 0, sizeof(p));
	p.bEnable = NV_TRUE;
	st = nvrm_rm_control(b->c->s, b->tsg, NVA06C_CTRL_CMD_GPFIFO_SCHEDULE,
	    &p,
	    sizeof(p));
	if (st != NV_OK)
		return (nvrm_rmm_status_fail(err, errlen,
		    "NVA06C_CTRL_CMD_GPFIFO_SCHEDULE", st));
	return (NVRM_OK);
}

/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_rm_chan.c - the RM backend's channel operations (Track #2437).  It
 * talks to the RM and nothing else: no DRM, no interface of another
 * operating system.
 *
 * One channel is:
 *
 *   a channel group (one per channel, the parent of the channel) that
 *   names the engine of the runlist,
 *   the channel itself, of the GPFIFO class, with the ring the core
 *   allocated and mapped for the GPU,
 *   one engine object per engine the mask asks for, under the channel,
 *   a userd page in system memory (4 KiB) that the GPU reads and the CPU
 *   writes: the GPFIFO control words (the get and the put offsets) are in
 *   it,
 *   an error notifier page in system memory, read-only for the CPU: the
 *   RM writes the channel's error there.
 *
 * The usermode object of the client (under a subdevice of the device) is
 * the only device mapping the backend makes: the doorbell is one aligned
 * 32-bit store of the work submit token in it.
 *
 * The class of every part is the first of its candidates the device lists
 * (nvrm_rm.c holds the classes; this file names no chip).  The client asks
 * for the class list once and keeps it.
 */
#include <sys/param.h>

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <nvtypes.h>
#include <nvstatus.h>
#include <nvos.h>
#include <nvgputypes.h>
#include <alloc/alloc_channel.h>
#include <class/cl2080_notification.h>
#include <class/clc361.h>
#include <ctrl/ctrl0080/ctrl0080gpu.h>
#include <ctrl/ctrlc36f.h>
#include <ctrl/ctrla06c.h>

#include "nvrm_internal.h"
#include "nvrm_rm_priv.h"

/* The GPFIFO control words of the channel, in the userd page: the get and
 * the put offsets.  The control structure of the GPFIFO class has them at
 * these offsets (the same in both classes the backend binds). */
#define GP_GET_OFF	0x88
#define GP_PUT_OFF	0x8c

/* A page of system memory: the userd page and the error notifier. */
#define PAGE_BYTES	4096ULL

/* The engines the mask asks for, and the class slot of each: the slots
 * are the subchannels in the RM's own order. */
static const struct {
	uint32_t	mask;	/* NVRM_ENG_* */
	unsigned	slot;	/* NVRM_RM_CLS_* */
	const char	*name;
} engine_tab[] = {
	{ NVRM_ENG_3D, NVRM_RM_CLS_3D, "3D" },
	{ NVRM_ENG_COMPUTE, NVRM_RM_CLS_COMPUTE, "compute" },
	{ NVRM_ENG_I2M, NVRM_RM_CLS_I2M, "I2M" },
	{ NVRM_ENG_2D, NVRM_RM_CLS_2D, "2D" },
	{ NVRM_ENG_COPY, NVRM_RM_CLS_COPY, "copy" }
};

/* A page of system memory the backend mapped for the CPU: the object, the
 * descriptor of its mapping, the address and the RM's cookie for it. */
struct bpage {
	nvrm_bmem	*m;
	int		fd;
	void		*cpu;
	uint64_t	cookie;
	int		stuck;	/* the RM refused the free: it keeps the object */
};

/* What the backend holds of one channel. */
struct nvrm_bchan {
	nvrm_bclient	*c;
	NvHandle	tsg, chan;	/* the group and the channel */
	NvHandle	eng[8];		/* one per engine slot */
	struct bpage	userd, notif;
	uint32_t	token, last_get;
};

/* ---- the client ---------------------------------------------------------- */

/* The classes the device lists: the RM's answer, asked once per client.
 * The list is taken whole: the storage is as long as the RM's own control
 * (NVIDIA's number), and an RM that claims more classes than that is
 * refused by name, with both numbers, never cut. */
static int
fetch_classes(nvrm_bclient *c, char *err, size_t errlen)
{
	NV0080_CTRL_GPU_GET_CLASSLIST_V2_PARAMS p;
	unsigned i;
	NvU32 st;

	memset(&p, 0, sizeof(p));
	st = nvrm_rm_control(c->s, c->device,
	    NV0080_CTRL_CMD_GPU_GET_CLASSLIST_V2, &p, sizeof(p));
	if (st != NV_OK)
		return (nvrm_rmm_status_fail(err, errlen,
		    "NV0080_CTRL_CMD_GPU_GET_CLASSLIST_V2", st));
	if (p.numClasses > nitems(c->classes)) {
		snprintf(err, errlen, "the device lists %u classes, the most "
		    "the library holds is %zu", p.numClasses,
		    nitems(c->classes));
		return (NVRM_E_NOTSUP);
	}
	c->nclasses = p.numClasses;
	/* Time: O(the classes the device lists).  Space: O(1). */
	for (i = 0; i < c->nclasses; i++)
		c->classes[i] = p.classList[i];
	return (NVRM_OK);
}

/* A step that failed: the object it was doing named in front of the RM's
 * own words, so the next boot says which call failed. */
static int
named_fail(int rc, char *err, size_t errlen, const char *what,
    const char *detail)
{
	snprintf(err, errlen, "%s: %s", what, detail);
	return (rc);
}

/* The usermode page: the only device mapping the backend makes.  The
 * doorbell is one aligned store in it.  The page is in the GPU's BAR (it is
 * device memory, like video memory), so the mapping is made on the GPU's
 * own device node: the RM maps device memory through the BAR aperture and
 * refuses a mapping of it named on the control device
 * (NV_ERR_INVALID_ARGUMENT).  Only system memory is mapped on the control
 * device. */
static int
map_usermode(nvrm_bclient *c, char *err, size_t errlen)
{
	struct nvrm_rm_map map;
	char what[32], detail[128];
	int rc;

	snprintf(what, sizeof(what), "map USERMODE 0x%04x",
	    nvrm_rm_usermode_class());
	c->usermode_fd = -1;
	rc = nvrm_rm_mem_ops.desc_open(c, NVRM_DESC_MAP, &c->usermode_fd,
	    detail, sizeof(detail));
	if (rc != NVRM_OK)
		return (named_fail(rc, err, errlen, what, detail));
	const struct nvrm_rm_map_req req = {
		.h = c->usermode, .bytes = NVC361_NV_USERMODE__SIZE,
		.prot = NVRM_CPU_READ | NVRM_CPU_WRITE, .fd = c->usermode_fd,
	};

	rc = nvrm_rmm_map_handle(c, &req, &map, detail, sizeof(detail));
	if (rc != NVRM_OK)
		return (named_fail(rc, err, errlen, what, detail));
	c->usermode_cpu = map.addr;
	c->usermode_cookie = map.cookie;
	return (NVRM_OK);
}

/* What the client needs before the first channel: the class list of the
 * device, a subdevice of it and the usermode object under that. */
static int
client_init(nvrm_bclient *c, char *err, size_t errlen)
{
	int rc;

	if (!c->have_classes) {
		rc = fetch_classes(c, err, errlen);
		if (rc != NVRM_OK)
			return (rc);
		c->have_classes = 1;
	}
	if (c->usermode != 0)
		return (NVRM_OK);
	rc = nvrm_rm_usermode_alloc(c, err, errlen);
	if (rc != NVRM_OK)
		return (rc);
	rc = map_usermode(c, err, errlen);
	if (rc != NVRM_OK)
		return (rc);
	return (NVRM_OK);
}

/* ---- the channel --------------------------------------------------------- */

/* The engine the group is for: the runlist's own engine. */
static uint32_t
engine_type(uint32_t runlist)
{
	return (runlist == NVRM_RUNLIST_COPY ? NV2080_ENGINE_TYPE_COPY0 :
	    NV2080_ENGINE_TYPE_GRAPHICS);
}

/* The classes the mask asks for: the first candidate of each slot the
 * device lists.  An engine the device has no class for is refused. */
static int
pick_class(nvrm_bchan *b, const nvrm_bchan_cfg *cfg, nvrm_bchan_info *out,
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
static int
alloc_page(nvrm_bchan *b, struct bpage *pg, unsigned prot, const char *name,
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
		return (named_fail(rc, err, errlen, what, detail));
	}
	snprintf(what, sizeof(what), "map %s", name);
	rc = nvrm_rm_mem_ops.desc_open(b->c, NVRM_DESC_MAP_CTL, &fd, detail,
	    sizeof(detail));
	if (rc != NVRM_OK)
		return (named_fail(rc, err, errlen, what, detail));
	rc = nvrm_rm_mem_ops.map_cpu(pg->m, fd, prot, 0, &pg->cpu, &pg->cookie,
	    detail, sizeof(detail));
	if (rc != NVRM_OK) {
		close(fd);
		return (named_fail(rc, err, errlen, what, detail));
	}
	pg->fd = fd;
	return (NVRM_OK);
}
/* The channel group: one per channel, the parent of the channel. */
static int
alloc_tsg(nvrm_bchan *b, uint32_t engine, char *err, size_t errlen)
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
static int
alloc_channel(nvrm_bchan *b, const nvrm_bchan_cfg *cfg, uint32_t engine,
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
static int
alloc_engines(nvrm_bchan *b, const nvrm_bchan_cfg *cfg, char *err,
    size_t errlen)
{
	unsigned i;
	NvU32 st;

	/* Time: O(the engines the mask asks for).  Space: O(1). */
	for (i = 0; i < nitems(engine_tab); i++) {
		if ((cfg->engines & engine_tab[i].mask) == 0)
			continue;
		b->eng[engine_tab[i].slot] = nvrm_rm_new_handle(b->c->s);
		st = nvrm_rm_alloc(b->c->s, b->chan, &b->eng[engine_tab[i].slot],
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
static int
get_token(nvrm_bchan *b, char *err, size_t errlen)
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
static int
schedule(nvrm_bchan *b, char *err, size_t errlen)
{
	NVA06C_CTRL_GPFIFO_SCHEDULE_PARAMS p;
	NvU32 st;

	memset(&p, 0, sizeof(p));
	p.bEnable = NV_TRUE;
	st = nvrm_rm_control(b->c->s, b->tsg, NVA06C_CTRL_CMD_GPFIFO_SCHEDULE, &p,
	    sizeof(p));
	if (st != NV_OK)
		return (nvrm_rmm_status_fail(err, errlen,
		    "NVA06C_CTRL_CMD_GPFIFO_SCHEDULE", st));
	return (NVRM_OK);
}

/* ---- giving things back -------------------------------------------------- */

/* Free one RM object. */
static int
rm_free(nvrm_bclient *c, NvHandle h, NvHandle parent, const char *what,
    char *err, size_t errlen)
{
	NvU32 st;

	st = nvrm_rm_free(c->s, parent, h);
	if (st != NV_OK)
		return (nvrm_rmm_status_fail(err, errlen, what, st));
	return (NVRM_OK);
}

/* Close the descriptor a page was mapped on, when it has one. */
static void
page_close_fd(struct bpage *pg)
{
	if (pg->fd >= 0)
		close(pg->fd);
	pg->fd = -1;
}

/* Give back a page the backend mapped: the mapping first, then the
 * object.  A page that was never mapped (the descriptor could not be
 * opened) has no mapping to give back.  Each step names itself: a refused
 * unmap and a refused free are different calls, and the message must say
 * which one the RM refused. */
static int
free_page(struct bpage *pg, const char *name, char *err, size_t errlen)
{
	nvrm_bmem *m = pg->m;
	char what[32], detail[128];
	int rc;

	/* The RM refused the free once: the backend record went with that
	 * call and the RM keeps the object until the client closes, so a
	 * retry cannot free it and says so. */
	if (pg->stuck) {
		snprintf(err, errlen, "free %s: the RM refused it before and "
		    "keeps the object until the client closes", name);
		return (NVRM_E_RM);
	}
	if (m == NULL)
		return (NVRM_OK);
	snprintf(what, sizeof(what), "unmap %s", name);
	if (pg->cpu != NULL) {
		rc = nvrm_rm_mem_ops.unmap_cpu(m, pg->cpu, pg->cookie, 1,
		    detail, sizeof(detail));
		if (rc != NVRM_OK)
			return (named_fail(rc, err, errlen, what, detail));
		/* The mapping is given back: a retry after a refused free
		 * (the quiesce of a held channel) must not unmap it twice. */
		pg->cpu = NULL;
	}
	snprintf(what, sizeof(what), "free %s", name);
	rc = nvrm_rm_mem_ops.mem_free(m, 1, detail, sizeof(detail));
	if (rc != NVRM_OK) {
		/* The record is gone whatever the RM said (rmm_mem_free). */
		pg->m = NULL;
		pg->stuck = 1;
		page_close_fd(pg);
		return (named_fail(rc, err, errlen, what, detail));
	}
	page_close_fd(pg);
	pg->m = NULL;
	pg->cpu = NULL;
	return (NVRM_OK);
}

/* Give back what the record holds, in the order the RM wants: the engine
 * objects, the channel, the group, the notifier, the userd page.  The
 * first refusal stops the unwind and leaves the record alone; the core
 * keeps it until the client closes. */
static int
chan_unwind(nvrm_bchan *b, char *err, size_t errlen)
{
	unsigned i;
	int rc;

	/* Time: O(the engine slots and the objects of the record).  Space:
	 * O(1). */
	for (i = 0; i < nitems(b->eng); i++) {
		if (b->eng[i] == 0)
			continue;
		rc = rm_free(b->c, b->eng[i], b->chan, "the engine object", err,
		    errlen);
		if (rc != NVRM_OK)
			return (rc);
		b->eng[i] = 0;
	}
	if (b->chan != 0) {
		rc = rm_free(b->c, b->chan, b->tsg, "the channel", err, errlen);
		if (rc != NVRM_OK)
			return (rc);
		b->chan = 0;
	}
	if (b->tsg != 0) {
		rc = rm_free(b->c, b->tsg, b->c->device, "the channel group", err,
		    errlen);
		if (rc != NVRM_OK)
			return (rc);
		b->tsg = 0;
	}
	rc = free_page(&b->notif, "NOTIFIER", err, errlen);
	if (rc != NVRM_OK)
		return (rc);
	return (free_page(&b->userd, "USERD", err, errlen));
}

/* The client's own objects go back to the RM: the usermode object, then
 * the subdevice under it. */
static void
client_release(nvrm_bclient *c)
{
	char err[64];

	if (c->usermode != 0) {
		/* The mapping is given back only when it came about. */
		if (c->usermode_cpu != NULL)
			(void)nvrm_rmm_unmap_handle(c, c->usermode,
			    c->usermode_cookie, c->usermode_cpu,
			    NVC361_NV_USERMODE__SIZE, err, sizeof(err));
		if (c->usermode_fd >= 0)
			close(c->usermode_fd);
		(void)rm_free(c, c->usermode, c->subdevice,
		    "the usermode object", err, sizeof(err));
		c->usermode = 0;
		c->usermode_cpu = NULL;
	}
	if (c->subdevice != 0) {
		(void)rm_free(c, c->subdevice, c->device, "the subdevice", err,
		    sizeof(err));
		c->subdevice = 0;
	}
}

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
	engine = engine_type(cfg->runlist);
	rc = client_init(bc, err, errlen);
	if (rc == NVRM_OK)
		rc = pick_class(b, cfg, out, err, errlen);
	if (rc == NVRM_OK)
		rc = alloc_page(b, &b->userd, NVRM_CPU_READ | NVRM_CPU_WRITE,
		    "USERD", err, errlen);
	if (rc == NVRM_OK)
		rc = alloc_page(b, &b->notif, NVRM_CPU_READ, "NOTIFIER", err,
		    errlen);
	if (rc == NVRM_OK)
		rc = alloc_tsg(b, engine, err, errlen);
	if (rc == NVRM_OK)
		rc = alloc_channel(b, cfg, engine, err, errlen);
	if (rc == NVRM_OK)
		rc = alloc_engines(b, cfg, err, errlen);
	if (rc == NVRM_OK)
		rc = get_token(b, err, errlen);
	if (rc == NVRM_OK)
		rc = schedule(b, err, errlen);
	if (rc != NVRM_OK) {
		(void)chan_unwind(b, scratch, sizeof(scratch));
		if (made)
			client_release(bc);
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

	rc = chan_unwind(b, err, errlen);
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
	return (chan_unwind(b, err, errlen));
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

/* The error of the channel: the status of the first notification of the
 * notifier page.  Zero means alive. */
static uint32_t
rm_error(nvrm_bchan *b)
{
	const volatile NvNotification *n;

	n = (const volatile NvNotification *)b->notif.cpu;
	return ((uint32_t)n->status);
}

/* The progress count of the client: it changes when any of its channels
 * made progress. */
static uint64_t
rm_progress_gen(nvrm_bclient *bc)
{
	return (bc->progress);
}

/* Sleep for a slice: the RM's own event replaces this (TODO #2438). */
static int
rm_wait(nvrm_bclient *bc, uint64_t slice_ns, uint64_t gen)
{
	struct timespec ts;

	(void)bc;
	(void)gen;
	ts.tv_sec = (time_t)(slice_ns / NVRM_NSEC_PER_SEC);
	ts.tv_nsec = (long)(slice_ns % NVRM_NSEC_PER_SEC);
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
	client_release(c);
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

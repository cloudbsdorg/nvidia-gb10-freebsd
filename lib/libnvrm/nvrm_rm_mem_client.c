/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_rm_mem_client.c - the RM memory backend's client: attach, device, VA
 *   space, spare descriptors.
 */
#include <sys/param.h>
#include <sys/ioctl.h>

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <nv-unix-nvos-params-wrappers.h>
#include <class/cl0080.h>
#include <class/cl90f1.h>
#include <ctrl/ctrl0000/ctrl0000gpu.h>
#include <ctrl/ctrl0080/ctrl0080dma.h>

#include "nvrm_rm_priv.h"

#include "nvrm_rm_mem_priv.h"

/* A record joins the client's list. */
void
nvrm_rmm_res_link(nvrm_bclient *c, nvrm_bres *r)
{
	r->next = c->res;
	if (c->res != NULL)
		c->res->pprev = &r->next;
	r->pprev = &c->res;
	c->res = r;
}

/* A record leaves the list it is in; one that is in none (the client closed
 * and let go of its list) is left as it is.  No walk: what points at the
 * record is known, so a record that is not listed cannot be searched for. */
void
nvrm_rmm_res_unlink(nvrm_bres *r)
{
	if (r->pprev == NULL)
		return;
	*r->pprev = r->next;
	if (r->next != NULL)
		r->next->pprev = r->pprev;
	r->next = NULL;
	r->pprev = NULL;
}

/* Say what failed: an RM status, or the system call. */
int
nvrm_rmm_status_fail(char *err, size_t errlen, const char *what, NvU32 st)
{
	if (st == IOCTL_FAILED) {
		snprintf(err, errlen, "%s: the system call failed: %s", what,
		    strerror(errno));
		return (NVRM_E_IO);
	}
	snprintf(err, errlen, "%s failed (RM status 0x%x)", what,
	    (unsigned)st);
	return (NVRM_E_RM);
}

/* ---- client -------------------------------------------------------------- */

static int
attach_one(nvrm_backend *s, uint32_t id, char *err, size_t errlen)
{
	NV0000_CTRL_GPU_ATTACH_IDS_PARAMS a;
	NvU32 ids[1] = { id };
	unsigned i;
	NvU32 st;

	if (nvrm_rmm_sys()->ioctl(s->fd, IOC_ATTACH(1), ids) != 0) {
		snprintf(err, errlen, "NV_ESC_ATTACH_GPUS_TO_FD failed: %s",
		    strerror(errno));
		return (NVRM_E_IO);
	}
	memset(&a, 0, sizeof(a));
	for (i = 0; i < NV0000_CTRL_GPU_MAX_PROBED_GPUS; i++)
		a.gpuIds[i] = NV0000_CTRL_GPU_INVALID_ID;
	a.gpuIds[0] = id;
	st = nvrm_rm_control(s, s->client, NV0000_CTRL_CMD_GPU_ATTACH_IDS, &a,
	    sizeof(a));
	return (st == NV_OK ? NVRM_OK : nvrm_rmm_status_fail(err, errlen,
	    "NV0000_CTRL_CMD_GPU_ATTACH_IDS", st));
}

/* The fallback when the RM does not say: the largest page size of the cards. */
#define VA_GRANULE_FALLBACK	(2ULL * 1024 * 1024)

/*
 * The alignment of a fixed reservation, as the RM computes it
 * (gvaspaceApplyDefaultAlignment, gpu_vaspace.c): the larger of the big page
 * size and the compression page size of the VA space, which
 * NV0080_CTRL_CMD_DMA_ADV_SCHED_GET_VA_CAPS reports (dma.c, the control of
 * deviceCtrlCmdDmaAdvSchedGetVaCaps).  A reservation of our own that is given
 * this alignment and a size that is a multiple of it is one the RM takes at
 * the address it is given.  Not known (the control failed, or answered a
 * number that is no power of two): 2 MiB, which holds every page size a
 * reservation without a page size attribute can raise to.
 */
static uint64_t
va_granule(nvrm_bclient *c)
{
	NV0080_CTRL_DMA_ADV_SCHED_GET_VA_CAPS_PARAMS p;
	uint64_t g;

	memset(&p, 0, sizeof(p));
	p.hVASpace = c->vaspace;
	if (nvrm_rm_control(c->s, c->device,
	    NV0080_CTRL_CMD_DMA_ADV_SCHED_GET_VA_CAPS, &p, sizeof(p)) != NV_OK)
		return (VA_GRANULE_FALLBACK);
	g = p.bigPageSize > p.compressionPageSize ? p.bigPageSize :
	    p.compressionPageSize;
	if (g < 4096 || (g & (g - 1)) != 0)
		return (VA_GRANULE_FALLBACK);
	return (g);
}

static int
alloc_device_and_vaspace(nvrm_bclient *c, uint32_t id, nvrm_vainfo *va,
    char *err, size_t errlen)
{
	NV0000_CTRL_GPU_GET_ID_INFO_V2_PARAMS info;
	NV0080_ALLOC_PARAMETERS dp;
	NV_VASPACE_ALLOCATION_PARAMETERS vp;
	nvrm_backend *s = c->s;
	NvU32 st;

	memset(&info, 0, sizeof(info));
	info.gpuId = id;
	st = nvrm_rm_control(s, s->client, NV0000_CTRL_CMD_GPU_GET_ID_INFO_V2,
	    &info, sizeof(info));
	if (st != NV_OK)
		return (nvrm_rmm_status_fail(err, errlen,
		    "NV0000_CTRL_CMD_GPU_GET_ID_INFO_V2", st));
	memset(&dp, 0, sizeof(dp));
	dp.deviceId = info.deviceInstance;
	dp.vaMode = NV_DEVICE_ALLOCATION_VAMODE_MULTIPLE_VASPACES;
	c->device = nvrm_rm_new_handle(s);
	st = nvrm_rm_alloc(s, s->client, &c->device, NV01_DEVICE_0, &dp,
	    sizeof(dp));
	if (st != NV_OK)
		return (nvrm_rmm_status_fail(err, errlen,
		    "NV01_DEVICE_0 allocation",
		    st));
	memset(&vp, 0, sizeof(vp));
	vp.index = NV_VASPACE_ALLOCATION_INDEX_GPU_NEW;
	vp.flags = NV_VASPACE_ALLOCATION_FLAGS_NONE;
	c->vaspace = nvrm_rm_new_handle(s);
	st = nvrm_rm_alloc(s, c->device, &c->vaspace, FERMI_VASPACE_A, &vp,
	    sizeof(vp));
	if (st != NV_OK)
		return (nvrm_rmm_status_fail(err, errlen,
		    "FERMI_VASPACE_A allocation",
		    st));
	/* On output vaSize is the VA limit plus one, not a length: nvos.h,
	 * NV_VASPACE_ALLOCATION_PARAMETERS, "This corresponds to the
	 * VA_LIMIT + 1, so the usable size is (vaSize - vaBase)". */
	if (vp.vaSize == 0 || vp.vaBase >= vp.vaSize) {
		snprintf(err, errlen, "the RM reported an empty VA space");
		return (NVRM_E_RM);
	}
	va->base = vp.vaBase;
	va->end = vp.vaSize;
	va->granule = va_granule(c);
	c->va_base = vp.vaBase;
	c->va_end = vp.vaSize;
	return (NVRM_OK);
}

/* The calls a client needs after the limit: one list, the CPU mapping
 * escapes last (SESSION_CPU_MAP of them), kept only with the opt-in.  A new
 * escape goes above them, and both kinds of client get it. */
#define SESSION_CPU_MAP	2
static const unsigned long session_ioctls[] = {
	IOC_RM_ALLOC, IOC_RM_CONTROL, IOC_RM_FREE, IOC_MAP_DMA, IOC_UNMAP_DMA,
	/* CPU mapping: */
	IOC_MAP_MEMORY, IOC_UNMAP_MEMORY
};

static int
limit_session(nvrm_backend *s, int allow_map)
{
	return (nvrm_cap_limit_fd(s->fd, session_ioctls,
	    nitems(session_ioctls) - (allow_map ? 0 : SESSION_CPU_MAP)));
}

int
nvrm_rmm_client_open(nvrm_backend *be, nvrm_gpu *g, const nvrm_open_cfg *cfg,
    nvrm_bclient **bcp, nvrm_vainfo *va, char *err, size_t errlen)
{
	nvrm_bclient *c;
	int rc;

	(void)be;
	if (cfg->allow_map && !g->have_card) {
		snprintf(err, errlen, "the OS layer did not report the "
		    "device node of this GPU, so nothing can be mapped by the "
		    "CPU; open without NVRM_OPEN_ALLOW_MAP to use GPU mappings "
		    "only");
		return (NVRM_E_NOTSUP);
	}
	c = NVRM_CALLOC(1, sizeof(*c));
	if (c == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	rc = nvrm_rm_open(&c->s, err, errlen);
	if (rc != NVRM_OK) {
		free(c);
		return (rc);
	}
	c->have_minor = g->have_card;
	c->minor = g->card.minor_number;
	rc = attach_one(c->s, g->id, err, errlen);
	if (rc == NVRM_OK)
		rc = alloc_device_and_vaspace(c, g->id, va, err, errlen);
	if (rc == NVRM_OK && limit_session(c->s, cfg->allow_map) != NVRM_OK) {
		snprintf(err, errlen, "cannot limit the descriptors for "
		    "capability mode");
		rc = NVRM_E_CAPSICUM;
	}
	if (rc != NVRM_OK) {
		nvrm_rm_close(c->s);
		free(c);
		return (rc);
	}
	*bcp = c;
	return (NVRM_OK);
}

void
nvrm_rmm_client_close(nvrm_bclient *c)
{
	/* The channel backend's own objects (the subdevice and the usermode
	 * object) go back to the RM first. */
	nvrm_rm_chan_client_close(c);
	/* The reservation records are the core's to forget: it forgets the
	 * ones it released, the ones the RM refused and the one it deferred
	 * to this close.  The RM objects themselves go with the client.  The
	 * records that are left let go of the list, which is about to go: a
	 * forget after the close must not write into it. */
	while (c->res != NULL) {
		nvrm_bres *r = c->res;

		nvrm_rmm_res_unlink(r);
		r->c = NULL;
	}
	nvrm_rm_close(c->s);
	free(c);
}

/* The spare descriptors: a mapping one is /dev/nvidiaN, a control-device
 * mapping one is another /dev/nvidiactl, an export one is another
 * /dev/nvidiactl.  Each is limited at once to what it is for. */
int
nvrm_rmm_desc_open(nvrm_bclient *c, int kind, int *fd, char *err, size_t errlen)
{
	char path[32];
	const char *p = NVRM_CTL_PATH;

	if (kind == NVRM_DESC_MAP) {
		snprintf(path, sizeof(path), DEVICE_PATH_FMT, c->minor);
		p = path;
	}
	*fd = nvrm_rmm_sys()->open(p, O_RDWR | O_CLOEXEC);
	if (*fd < 0) {
		snprintf(err, errlen, "cannot open %s: %s", p, strerror(errno));
		return (NVRM_E_OPEN);
	}
	if (nvrm_cap_limit_desc(*fd, kind) != NVRM_OK) {
		nvrm_rmm_sys()->close(*fd);
		snprintf(err, errlen, "cannot limit %s for capability mode", p);
		return (NVRM_E_CAPSICUM);
	}
	return (NVRM_OK);
}

/* Free an RM object, or only acknowledge the child's local record release. */
int
nvrm_rmm_free_object(nvrm_bclient *c, NvHandle h, int owner, const char *what,
    char *err, size_t errlen)
{
	NvU32 st;

	if (!owner)
		return (NVRM_OK);
	st = nvrm_rm_free(c->s, c->device, h);
	return (st == NV_OK ? NVRM_OK : nvrm_rmm_status_fail(err, errlen,
	    what, st));
}

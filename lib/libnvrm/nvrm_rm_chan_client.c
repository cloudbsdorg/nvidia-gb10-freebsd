/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_rm_chan_client.c - the RM backend's channel client: the class list, the
 *   usermode page, and what goes back to the RM.
 */

#include <alloc/alloc_channel.h>

#include <nvstatus.h>
#include <nvtypes.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "nvrm_rm_priv.h"

#include "nvrm_rm_chan_priv.h"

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
int
nvrm_rm_chan_named_fail(int rc, char *err, size_t errlen, const char *what,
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
	    nvrm_rm_usermode_class(c));
	c->usermode_fd = -1;
	rc = nvrm_rm_mem_ops.desc_open(c, NVRM_DESC_MAP, &c->usermode_fd,
	    detail, sizeof(detail));
	if (rc != NVRM_OK)
		return (nvrm_rm_chan_named_fail(rc, err, errlen, what, detail));
	const struct nvrm_rm_map_req req = {
		.h = c->usermode, .bytes = NVC361_NV_USERMODE__SIZE,
		.prot = NVRM_CPU_READ | NVRM_CPU_WRITE, .fd = c->usermode_fd,
	};

	rc = nvrm_rmm_map_handle(c, &req, &map, detail, sizeof(detail));
	if (rc != NVRM_OK)
		return (nvrm_rm_chan_named_fail(rc, err, errlen, what, detail));
	c->usermode_cpu = map.addr;
	c->usermode_cookie = map.cookie;
	return (NVRM_OK);
}

/* What the client needs before the first channel: the class list of the
 * device, a subdevice of it and the usermode object under that. */
int
nvrm_rm_chan_client_init(nvrm_bclient *c, char *err, size_t errlen)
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
			return (nvrm_rm_chan_named_fail(rc, err, errlen, what,
			    detail));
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
		return (nvrm_rm_chan_named_fail(rc, err, errlen, what, detail));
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
int
nvrm_rm_chan_chan_unwind(nvrm_bchan *b, char *err, size_t errlen)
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
		rc = rm_free(b->c, b->tsg, b->c->device, "the channel group",
		    err,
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
void
nvrm_rm_chan_client_release(nvrm_bclient *c)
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
	/* One whose free the RM refuses is still the device's, and a device has
	 * one at a time: it stays the client's, for the next channel. */
	if (c->subdevice != 0 && rm_free(c, c->subdevice, c->device,
	    "the subdevice", err, sizeof(err)) == NVRM_OK)
		c->subdevice = 0;
}

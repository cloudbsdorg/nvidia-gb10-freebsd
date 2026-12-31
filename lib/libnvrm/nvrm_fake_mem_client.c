/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_fake_mem_client.c - the fake memory model's client.
 */
#include <sys/capsicum.h>
#include <sys/mman.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nvrm_fake_mem_priv.h"

int
nvrm_fake_client_open(nvrm_backend *be, nvrm_gpu *g, const nvrm_open_cfg *cfg,
    nvrm_bclient **bcp, nvrm_vainfo *va, char *err, size_t errlen)
{
	nvrm_bclient *c;
	int rc;

	INJECT(NVRM_FAKE_OP_CLIENT_OPEN, err, errlen);
	c = NVRM_CALLOC(1, sizeof(*c));
	if (c == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	c->dev = nvrm_fake_mem_dev_get(g, &rc, err, errlen);
	if (c->dev == NULL) {
		free(c);
		return (rc);
	}
	nvrm_fake_mem_st.live_clients++;
	va->base = FAKE_VA_BASE;
	va->end = c->dev->va_end;
	va->granule = nvrm_fake_va_granule_now(c->dev->va_granule);
	c->high_next = c->dev->va_end;
	*bcp = c;
	return (NVRM_OK);
}

void
nvrm_fake_client_close(nvrm_bclient *c)
{
	nvrm_bmem *m;
	fake_map *g;
	fake_res *r;
	unsigned i;

	/* The objects the wrappers of this client hold die with the client:
	 * the RM frees everything in the client too.  The wrappers themselves
	 * are the core's: it forgets the one it still holds. */
	for (m = c->wrappers; m != NULL; m = m->next)
		if (m->o != NULL)
			nvrm_fake_mem_obj_unref(m->o);
	/* What refused releases left behind goes with the client, as with the
	 * RM, where freeing the client frees everything in it. */
	nvrm_fake_mem_lock();
	while ((g = c->maps) != NULL) {
		c->maps = g->next;
		nvrm_fake_mem_st.live_maps--;
		free(g);
	}
	while ((r = c->res) != NULL) {
		c->res = r->next;
		nvrm_fake_mem_st.live_res--;
		free(r);
	}
	nvrm_fake_mem_unlock();
	while ((m = c->held) != NULL) {
		c->held = m->held_next;
		free(m);
	}
	for (i = 0; i < c->nexports; i++)
		nvrm_fake_mem_obj_unref(c->exports[i]);
	free(c->exports);
	nvrm_fake_mem_st.live_clients--;
	nvrm_fake_mem_dev_put(c->dev);
	free(c);
}

/* An export spare before its record is written: no mapping right.  Returns
 * 0, or nonzero on failure (the caller treats any nonzero as the limit
 * failing). */
static int
export_spare_limit(int fd)
{
	cap_rights_t rights;

	cap_rights_init(&rights, CAP_READ, CAP_PREAD, CAP_PWRITE, CAP_FSTAT);
	return (cap_rights_limit(fd, &rights));
}

int
nvrm_fake_desc_open(nvrm_bclient *c, int kind, int *fd, char *err,
    size_t errlen)
{
	int rc;

	INJECT(NVRM_FAKE_OP_DESC, err, errlen);
	/* A mapping descriptor is the software GPU's own node, whichever kind
	 * it is: the fake GPU has one node for both. */
	if (kind == NVRM_DESC_MAP || kind == NVRM_DESC_MAP_CTL)
		*fd = dup(c->dev->fd);
	else
		*fd = shm_open(SHM_ANON, O_RDWR, 0600);
	if (*fd < 0) {
		snprintf(err, errlen, "fake backend: cannot make a spare "
		    "descriptor: %s", strerror(errno));
		return (NVRM_E_IO);
	}
	rc = kind == NVRM_DESC_EXPORT ? ftruncate(*fd, 64) : 0;
	if (nvrm_fake_mem_injected(NVRM_FAKE_OP_DESC_SIZE))
		rc = -1;
	if (rc != 0) {
		snprintf(err, errlen, "fake backend: cannot size a spare "
		    "descriptor: %s", strerror(errno));
		close(*fd);
		return (NVRM_E_IO);
	}
	rc = kind == NVRM_DESC_EXPORT ? export_spare_limit(*fd) :
	    nvrm_cap_limit_desc(*fd, kind);
	if (nvrm_fake_mem_injected(NVRM_FAKE_OP_LIMIT))
		rc = NVRM_E_CAPSICUM;
	if (rc != NVRM_OK) {
		snprintf(err, errlen, "fake backend: cannot limit a spare "
		    "descriptor");
		close(*fd);
		return (NVRM_E_CAPSICUM);
	}
	return (NVRM_OK);
}

/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_fake_mem_dev.c - the fake memory model's devices and objects.
 */
#include <sys/mman.h>

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nvrm_fake_mem_priv.h"

/* ---- devices ------------------------------------------------------------- */

/* The GPU's aperture, made on first use; *rc says why when NULL. */
fake_dev *
nvrm_fake_mem_dev_get(const nvrm_gpu *g, int *rc_out, char *err, size_t errlen)
{
	fake_dev *d;
	uint64_t vram;
	uint32_t id = nvrm_fake_gpu_id(g);
	int rc;

	for (d = nvrm_fake_mem_st.devs; d != NULL; d = d->next)
		if (d->id == id) {
			d->nclients++;
			return (d);
		}
	*rc_out = NVRM_E_NOMEM;
	d = NVRM_CALLOC(1, sizeof(*d));
	if (d == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NULL);
	}
	vram = nvrm_fake_gpu_vram_kb(g) * 1024;
	d->vram_bytes = vram < FAKE_VRAM_MAX ? vram : FAKE_VRAM_MAX;
	d->fd = shm_open(SHM_ANON, O_RDWR, 0600);
	if (d->fd < 0) {
		snprintf(err, errlen, "fake backend: cannot make the "
		    "aperture: %s", strerror(errno));
		free(d);
		*rc_out = NVRM_E_IO;
		return (NULL);
	}
	rc = ftruncate(d->fd, d->vram_bytes + FAKE_SYS_BYTES);
	if (nvrm_fake_mem_injected(NVRM_FAKE_OP_APERTURE_SIZE))
		rc = -1;
	if (rc != 0) {
		snprintf(err, errlen, "fake backend: cannot size the "
		    "aperture: %s", strerror(errno));
		close(d->fd);
		free(d);
		*rc_out = NVRM_E_IO;
		return (NULL);
	}
	d->id = id;
	d->region[1] = nvrm_va_new(d->vram_bytes,
	    d->vram_bytes + FAKE_SYS_BYTES);
	if (d->vram_bytes != 0)
		d->region[0] = nvrm_va_new(0, d->vram_bytes);
	if (d->region[1] == NULL || (d->vram_bytes != 0 &&
	    d->region[0] == NULL)) {
		snprintf(err, errlen, "out of memory");
		nvrm_va_destroy(d->region[0]);
		nvrm_va_destroy(d->region[1]);
		close(d->fd);
		free(d);
		return (NULL);
	}
	d->nclients = 1;
	d->next = nvrm_fake_mem_st.devs;
	nvrm_fake_mem_st.devs = d;
	return (d);
}

void
nvrm_fake_mem_dev_put(fake_dev *d)
{
	fake_dev **pp;
	fake_obj *o;

	if (--d->nclients != 0)
		return;
	for (pp = &nvrm_fake_mem_st.devs; *pp != d; pp = &(*pp)->next)
		;
	*pp = d->next;
	/* A fork child frees its backend records but not the parent's objects.
	 * The in-process owner-hook test relies on the last client sweep. */
	while ((o = d->objs) != NULL) {
		d->objs = o->next;
		/* Counted clean only when every reference it still holds is a
		 * wrapper a child released; anything else is a leak. */
		nvrm_fake_mem_st.live_objects--;
		nvrm_fake_mem_st.leaked_objects += o->orphans < o->refs;
		free(o);
	}
	nvrm_va_destroy(d->region[0]);
	nvrm_va_destroy(d->region[1]);
	close(d->fd);
	free(d);
}

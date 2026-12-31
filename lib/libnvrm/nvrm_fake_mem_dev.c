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
#include "nvrm_fake_priv.h"

/* ---- devices ------------------------------------------------------------- */

enum fake_pool { FAKE_POOL_VIDEO, FAKE_POOL_SYSTEM };

/* The profile reports framebuffer size in KiB.  The backing is a sparse
 * file: a page costs host memory only when something writes it, so the
 * limit is the size of the profile and not a cap of the fake. */
static uint64_t
fake_video_bytes(const nvrm_gpu *g)
{
	return (FAKE_KIB(nvrm_fake_gpu_vram_kb(g)));
}

/* The shared pool: the system memory the profile names, or the small pool. */
static uint64_t
fake_system_bytes(const nvrm_gpu *g)
{
	uint64_t bytes = nvrm_fake_gpu_system_bytes(g);

	return (bytes != 0 ? bytes : FAKE_SYS_BYTES);
}

static fake_dev *
find_fake_device(uint32_t id)
{
	fake_dev *device;

	for (device = nvrm_fake_mem_st.devs; device != NULL; device = device->next)
		if (device->id == id)
			return (device);
	return (NULL);
}

int
nvrm_fake_gpu_memory(nvrm_gpu *g, bool shared, uint64_t *free_bytes,
    uint64_t *total_bytes)
{
	const fake_dev *device = find_fake_device(nvrm_fake_gpu_id(g));
	enum fake_pool pool = shared ? FAKE_POOL_SYSTEM : FAKE_POOL_VIDEO;
	const nvrm_va *region = device == NULL ? NULL : device->region[pool];

	/* The pool is fully free until its first client opens the aperture. */
	*total_bytes = shared ? fake_system_bytes(g) : fake_video_bytes(g);
	*free_bytes = region == NULL ? *total_bytes : nvrm_va_free_bytes(region);
	return (NVRM_OK);
}

/* The GPU's aperture, made on first use; *rc says why when NULL. */
fake_dev *
nvrm_fake_mem_dev_get(const nvrm_gpu *g, int *rc_out, char *err, size_t errlen)
{
	fake_dev *d;
	uint32_t id = nvrm_fake_gpu_id(g);
	int rc;

	d = find_fake_device(id);
	if (d != NULL) {
		d->nclients++;
		return (d);
	}
	*rc_out = NVRM_E_NOMEM;
	d = NVRM_CALLOC(1, sizeof(*d));
	if (d == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NULL);
	}
	d->vram_bytes = fake_video_bytes(g);
	d->fd = shm_open(SHM_ANON, O_RDWR, 0600);
	if (d->fd < 0) {
		snprintf(err, errlen, "fake backend: cannot make the "
		    "aperture: %s", strerror(errno));
		free(d);
		*rc_out = NVRM_E_IO;
		return (NULL);
	}
	d->system_bytes = fake_system_bytes(g);
	d->va_end = 1ULL << nvrm_fake_gpu_va_bits(g);
	d->va_granule = nvrm_fake_gpu_va_granule(g);
	d->va_big = nvrm_fake_gpu_va_big_page(g);
	rc = ftruncate(d->fd, d->vram_bytes + d->system_bytes);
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
	d->region[FAKE_POOL_SYSTEM] = nvrm_va_new(d->vram_bytes,
	    d->vram_bytes + d->system_bytes);
	if (d->vram_bytes != 0)
		d->region[FAKE_POOL_VIDEO] = nvrm_va_new(0, d->vram_bytes);
	if (d->region[FAKE_POOL_SYSTEM] == NULL || (d->vram_bytes != 0 &&
	    d->region[FAKE_POOL_VIDEO] == NULL)) {
		snprintf(err, errlen, "out of memory");
		nvrm_va_destroy(d->region[FAKE_POOL_VIDEO]);
		nvrm_va_destroy(d->region[FAKE_POOL_SYSTEM]);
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
	nvrm_fake_mem_lock();
	while ((o = d->objs) != NULL) {
		d->objs = o->next;
		/* Counted clean only when every reference it still holds is a
		 * wrapper a child released; anything else is a leak. */
		nvrm_fake_mem_st.live_objects--;
		nvrm_fake_mem_st.leaked_objects += o->orphans < o->refs;
		free(o);
	}
	nvrm_fake_mem_unlock();
	nvrm_va_destroy(d->region[FAKE_POOL_VIDEO]);
	nvrm_va_destroy(d->region[FAKE_POOL_SYSTEM]);
	close(d->fd);
	free(d);
}

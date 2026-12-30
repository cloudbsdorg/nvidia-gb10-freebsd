/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_fake_mem_gpu.c - the software GPU of the fake memory model.
 */

#include <stdint.h>
#include <pthread.h>
#include <string.h>
#include <unistd.h>

#include "nvrm_fake_mem_priv.h"

static pthread_mutex_t fake_mem_mutex = PTHREAD_MUTEX_INITIALIZER;

void
nvrm_fake_mem_lock(void)
{
	pthread_mutex_lock(&fake_mem_mutex);
}

void
nvrm_fake_mem_unlock(void)
{
	pthread_mutex_unlock(&fake_mem_mutex);
}

/* ---- the software GPU ------------------------------------------------------ */

static const fake_res *
res_at(const nvrm_bclient *c, uint64_t va)
{
	const fake_res *r;

	for (r = c->res; r != NULL; r = r->next)
		if (va >= r->va && va - r->va < r->bytes)
			return (r);
	return (NULL);
}

static const fake_map *
map_at(const nvrm_bclient *c, uint64_t va)
{
	const fake_map *g;

	for (g = c->maps; g != NULL; g = g->next)
		if (va >= g->va && va - g->va < g->length)
			return (g);
	return (NULL);
}

/* The next address after va where something starts: a mapping of the
 * reservation, or its end. */
static uint64_t
next_boundary(const nvrm_bclient *c, const fake_res *r, uint64_t va)
{
	const fake_map *g;
	uint64_t b = r->va + r->bytes;

	for (g = c->maps; g != NULL; g = g->next)
		if (g->va > va && g->va < b)
			b = g->va;
	return (b);
}

static void
gpu_copy(const nvrm_bclient *c, const fake_map *g, uint64_t va, void *buf,
    size_t n, int write)
{
	uint64_t off = g->offset + (va - g->va);

	if (g->user != NULL) {
		if (write)
			memcpy((char *)g->user + off, buf, n);
		else
			memcpy(buf, (char *)g->user + off, n);
	} else if (write)
		(void)pwrite(c->dev->fd, buf, n, (off_t)(g->o->off + off));
	else
		(void)pread(c->dev->fd, buf, n, (off_t)(g->o->off + off));
}

static int gpu_access_locked(nvrm_client *cl, uint64_t va, void *buf, size_t len,
    int write);

/* The engine thread reads the lists here: under the memory lock, a leaf
 * below the channel lock (nvrm_fake_mem_priv.h). */
int
nvrm_fake_gpu_access(nvrm_client *cl, uint64_t va, void *buf, size_t len,
    int write)
{
	int rc;

	nvrm_fake_mem_lock();
	rc = gpu_access_locked(cl, va, buf, len, write);
	nvrm_fake_mem_unlock();
	return (rc);
}

static int
gpu_access_locked(nvrm_client *cl, uint64_t va, void *buf, size_t len,
    int write)
{
	const nvrm_bclient *c = cl->bc;
	const fake_res *r;
	const fake_map *g;
	char *p = buf;
	uint64_t n;

	while (len > 0) {
		r = res_at(c, va);
		if (r == NULL)
			return (NVRM_FAKE_FAULT_UNMAPPED);
		g = map_at(c, va);
		if (g == NULL) {
			if (!r->sparse)
				return (NVRM_FAKE_FAULT_UNMAPPED);
			n = next_boundary(c, r, va) - va;
			if (n > len)
				n = len;
			if (!write)
				memset(p, 0, n);	/* sparse: zeros */
		} else {
			if (write && g->read_only)
				return (NVRM_FAKE_FAULT_READONLY);
			n = g->length - (va - g->va);
			if (n > len)
				n = len;
			gpu_copy(c, g, va, p, n, write);
		}
		va += n;
		p += n;
		len -= n;
	}
	return (0);
}

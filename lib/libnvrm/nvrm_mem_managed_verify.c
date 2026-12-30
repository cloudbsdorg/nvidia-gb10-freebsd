/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_mem_managed_verify.c - the page-directory handover check.  Registering
 *   a client's VA space with UVM hands the page directory over; code, buffers
 *   and queues the client made before must be as they were.  The client's
 *   channels must be idle (a running queue changes what it writes), so a
 *   snapshot of the first bytes of every CPU-visible object and of every
 *   channel's counters compares exactly.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nvrm_chan_priv.h"
#include "nvrm_managed_priv.h"

/* How much of an object the snapshot compares: its first bytes, up to this
 * many, read a chunk at a time. */
#define SNAP_CAP_BYTES		65536ULL
#define SNAP_CHUNK_BYTES	4096U
/* FNV-1a, 64 bits (the offset basis and the prime, in decimal). */
#define DIGEST_SEED		14695981039346656037ULL
#define DIGEST_PRIME		1099511628211ULL

typedef struct snap_mem {
	nvrm_mem	*mem;
	int		have;		/* the bytes were read */
	uint64_t	digest;
} snap_mem;

typedef struct snap_chan {
	nvrm_chan	*ch;
	nvrm_chan_status st;
} snap_chan;

struct nvrm_managed_snap {
	unsigned	nmem, nchan;
	int		busy;
	snap_mem	*mem;
	snap_chan	*chan;
};

void
nvrm_managed_snap_free(nvrm_managed_snap *s)
{
	if (s == NULL)
		return;
	free(s->mem);
	free(s->chan);
	free(s);
}

int
nvrm_managed_snap_busy(const nvrm_managed_snap *s)
{
	return (s->busy);
}

/* A digest of the first bytes of an object, from the CPU's view of it; 1 when
 * all of them were read. */
static int
mem_digest(nvrm_mem *m, uint64_t *digest)
{
	uint8_t buf[SNAP_CHUNK_BYTES];
	uint64_t off, left, h = DIGEST_SEED;
	size_t n, i;
	int ok = 1;

	left = m->bytes < SNAP_CAP_BYTES ? m->bytes : SNAP_CAP_BYTES;
	for (off = 0; off < left; off += n) {
		n = left - off < sizeof(buf) ? (size_t)(left - off) :
		    sizeof(buf);
		memset(buf, 0, n);
		ok &= nvrm_mem_read(m, off, buf, n) == NVRM_OK;
		for (i = 0; i < n; i++)
			h = (h ^ buf[i]) * DIGEST_PRIME;
	}
	*digest = h;
	return (ok);
}

/* The client's lock is held.  Only an object the CPU maps and that holds the
 * bytes is read. */
static void
snap_fill_mem(nvrm_managed_snap *s, nvrm_client *cl)
{
	nvrm_mem *m;
	unsigned i = 0;

	for (m = cl->mems; m != NULL; m = m->next)
		if (m->cmaps != NULL) {
			s->mem[i].mem = m;
			s->mem[i].have = mem_digest(m, &s->mem[i].digest);
			i++;
		}
	s->nmem = i;
}

/* No lock of the client is held: a channel's status takes the channel's lock,
 * and that one comes before the client's lock (a submit holds the channel's
 * lock and takes the client's message lock).  The channels are held with
 * nvrm_chan_pin_all(), so none goes while it is read. */
static int
snap_fill_chan(nvrm_managed_snap *s, nvrm_client *cl)
{
	nvrm_chan **v;
	unsigned n, k;

	if (nvrm_chan_pin_all(cl, &v, &n) != NVRM_OK)
		return (NVRM_E_NOMEM);
	s->chan = NVRM_CALLOC(n + 1, sizeof(*s->chan));
	if (s->chan == NULL) {
		nvrm_chan_unpin_all(v, n);
		return (NVRM_E_NOMEM);
	}
	for (k = 0; k < n; k++) {
		s->chan[k].ch = v[k];
		(void)nvrm_chan_status_get(v[k], &s->chan[k].st);
		/* a dead channel never completes: it is not work in flight */
		s->busy |= (s->chan[k].st.state == NVRM_CHAN_ALIVE) &
		    (s->chan[k].st.completed != s->chan[k].st.submitted);
	}
	s->nchan = n;
	nvrm_chan_unpin_all(v, n);
	return (NVRM_OK);
}

nvrm_managed_snap *
nvrm_managed_snap_take(nvrm_client *cl)
{
	nvrm_managed_snap *s;
	nvrm_mem *m;
	unsigned nm = 0;

	lock_client(cl);
	for (m = cl->mems; m != NULL; m = m->next)
		nm++;
	s = NVRM_CALLOC(1, sizeof(*s));
	if (s != NULL)
		s->mem = NVRM_CALLOC(nm + 1, sizeof(*s->mem));
	if (s != NULL && s->mem != NULL)
		snap_fill_mem(s, cl);
	unlock_client(cl);
	if (s == NULL || s->mem == NULL || snap_fill_chan(s, cl) != NVRM_OK) {
		nvrm_managed_snap_free(s);
		return (NULL);
	}
	return (s);
}

int
nvrm_managed_snap_same(nvrm_managed_snap *s, char *why, size_t whylen)
{
	nvrm_chan_status st;
	uint64_t digest;
	unsigned i;
	int rd;

	for (i = 0; i < s->nmem; i++) {
		rd = mem_digest(s->mem[i].mem, &digest);
		/* an object that could not be read before is not compared;
		 * the others must read the same bytes */
		if (s->mem[i].have & (!rd | (digest != s->mem[i].digest))) {
			snprintf(why, whylen, "object %u (handle %#jx) holds "
			    "other bytes", i, (uintmax_t)s->mem[i].mem->handle);
			return (NVRM_E_IO);
		}
	}
	for (i = 0; i < s->nchan; i++) {
		memset(&st, 0, sizeof(st));
		(void)nvrm_chan_status_get(s->chan[i].ch, &st);
		if ((st.state ^ s->chan[i].st.state) |
		    (st.error ^ s->chan[i].st.error) |
		    (st.submitted ^ s->chan[i].st.submitted) |
		    (st.completed ^ s->chan[i].st.completed)) {
			snprintf(why, whylen, "channel %u changed state", i);
			return (NVRM_E_IO);
		}
	}
	return (NVRM_OK);
}
